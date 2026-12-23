#include "settings.hpp"

#include <array>
#include <atomic>
#include <cstring>

#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"

namespace settings {
namespace {

const char *TAG = "settings";
constexpr const char *kNamespace = "cfg";
constexpr const char *kSessNamespace = "sess";   // not part of the backup
constexpr const char *kPwSalt = "pw_salt";
constexpr const char *kPwHash = "pw_hash";
constexpr int kPwRounds = 10000;
std::atomic<uint32_t> g_generation{0};

class Handle {
public:
    explicit Handle(nvs_open_mode_t mode, const char *ns = kNamespace) { err_ = nvs_open(ns, mode, &h_); }
    ~Handle() { if (err_ == ESP_OK) nvs_close(h_); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    bool ok() const { return err_ == ESP_OK; }
    esp_err_t err() const { return err_; }
    nvs_handle_t get() const { return h_; }
private:
    nvs_handle_t h_ = 0;
    esp_err_t err_;
};

// Iterated SHA-256 over salt and password. Slows down guessing if the flash was read out.
bool hash_password(const std::string &pw, const uint8_t salt[16], uint8_t out[32])
{
    std::string buf(reinterpret_cast<const char *>(salt), 16);
    buf += pw;
    size_t n = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>(buf.data()), buf.size(),
                         out, 32, &n) != PSA_SUCCESS) {
        return false;
    }
    uint8_t round[48];
    memcpy(round, salt, 16);
    for (int i = 1; i < kPwRounds; i++) {
        memcpy(round + 16, out, 32);
        if (psa_hash_compute(PSA_ALG_SHA_256, round, sizeof(round), out, 32, &n) != PSA_SUCCESS) {
            return false;
        }
    }
    return true;
}

}  // namespace

esp_err_t init()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS unusable (%s), creating it again", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

std::string printer_key(const char *key, int i) { return i == 0 ? std::string(key) : key + std::to_string(i + 1); }

std::string get_str(const char *key, const char *fallback)
{
    Handle h(NVS_READONLY);
    if (!h.ok()) {
        return fallback;
    }
    size_t len = 0;
    if (nvs_get_str(h.get(), key, nullptr, &len) != ESP_OK || len == 0) {
        return fallback;
    }
    std::string value(len, '\0');
    if (nvs_get_str(h.get(), key, value.data(), &len) != ESP_OK) {
        return fallback;
    }
    value.resize(len - 1);  // terminating null
    return value;
}

esp_err_t set_str(const char *key, const std::string &value)
{
    Handle h(NVS_READWRITE);
    if (!h.ok()) {
        return h.err();
    }
    esp_err_t err = nvs_set_str(h.get(), key, value.c_str());
    err = err == ESP_OK ? nvs_commit(h.get()) : err;
    if (err == ESP_OK) g_generation++;
    return err;
}

bool get_blob(const char *key, void *out, size_t len)
{
    Handle h(NVS_READONLY);
    size_t got = len;
    return h.ok() && nvs_get_blob(h.get(), key, out, &got) == ESP_OK && got == len;
}

esp_err_t set_blob(const char *key, const void *data, size_t len)
{
    Handle h(NVS_READWRITE);
    if (!h.ok()) {
        return h.err();
    }
    esp_err_t err = nvs_set_blob(h.get(), key, data, len);
    err = err == ESP_OK ? nvs_commit(h.get()) : err;
    if (err == ESP_OK) g_generation++;
    return err;
}

esp_err_t erase(const char *key)
{
    Handle h(NVS_READWRITE);
    if (!h.ok()) {
        return h.err();
    }
    esp_err_t err = nvs_erase_key(h.get(), key);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    err = err == ESP_OK ? nvs_commit(h.get()) : err;
    if (err == ESP_OK) g_generation++;
    return err;
}

esp_err_t erase_all()
{
    // The whole partition, not value by value: ESP-IDF only marks deleted and replaced values as
    // deleted, and passwords and keys would stay readable in the flash (tests/settings).
    const esp_err_t err = nvs_flash_erase();
    if (err == ESP_OK) {
        g_generation++;
    } else {
        ESP_LOGE(TAG, "Settings not erased (%s)", esp_err_to_name(err));
    }
    return err;
}

bool load_private(const char *key, void *out, size_t len)
{
    Handle h(NVS_READONLY, kSessNamespace);
    size_t got = len;
    return h.ok() && nvs_get_blob(h.get(), key, out, &got) == ESP_OK && got == len;
}

esp_err_t store_private(const char *key, const void *data, size_t len)
{
    Handle h(NVS_READWRITE, kSessNamespace);
    if (!h.ok()) return h.err();
    esp_err_t err = nvs_set_blob(h.get(), key, data, len);
    return err == ESP_OK ? nvs_commit(h.get()) : err;
}

std::string private_str(const char *key)
{
    Handle h(NVS_READONLY, kSessNamespace);
    size_t len = 0;
    if (!h.ok() || nvs_get_str(h.get(), key, nullptr, &len) != ESP_OK || len == 0) return "";
    std::string out(len, '\0');
    if (nvs_get_str(h.get(), key, out.data(), &len) != ESP_OK) return "";
    out.resize(len - 1);
    return out;
}

esp_err_t set_private_str(const char *key, const std::string &value)
{
    Handle h(NVS_READWRITE, kSessNamespace);
    if (!h.ok()) return h.err();
    esp_err_t err = value.empty() ? nvs_erase_key(h.get(), key) : nvs_set_str(h.get(), key, value.c_str());
    if (value.empty() && err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    return err == ESP_OK ? nvs_commit(h.get()) : err;
}

bool load_sessions(void *out, size_t len) { return load_private("list", out, len); }
esp_err_t store_sessions(const void *data, size_t len) { return store_private("list", data, len); }

uint32_t generation() { return g_generation.load(); }

std::vector<Entry> dump()
{
    std::vector<Entry> out;
    Handle h(NVS_READONLY);
    if (!h.ok()) {
        return out;
    }
    nvs_iterator_t it = nullptr;
    esp_err_t res = nvs_entry_find(NVS_DEFAULT_PART_NAME, kNamespace, NVS_TYPE_ANY, &it);
    while (res == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        Entry e;
        e.key = info.key;
        size_t len = 0;
        if (info.type == NVS_TYPE_STR && nvs_get_str(h.get(), info.key, nullptr, &len) == ESP_OK && len > 0) {
            e.value.resize(len);
            if (nvs_get_str(h.get(), info.key, e.value.data(), &len) == ESP_OK) {
                e.value.resize(len - 1);
                out.push_back(std::move(e));
            }
        } else if (info.type == NVS_TYPE_BLOB && nvs_get_blob(h.get(), info.key, nullptr, &len) == ESP_OK) {
            e.blob = true;
            e.value.resize(len);
            if (nvs_get_blob(h.get(), info.key, e.value.data(), &len) == ESP_OK) {
                out.push_back(std::move(e));
            }
        } else {
            ESP_LOGW(TAG, "Entry %s of type %d is not backed up", info.key, info.type);
        }
        res = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    return out;
}

bool empty()
{
    nvs_iterator_t it = nullptr;
    const bool found = nvs_entry_find(NVS_DEFAULT_PART_NAME, kNamespace, NVS_TYPE_ANY, &it) == ESP_OK;
    nvs_release_iterator(it);
    return !found;
}

esp_err_t replace_all(const std::vector<Entry> &entries)
{
    Handle h(NVS_READWRITE);
    if (!h.ok()) {
        return h.err();
    }
    for (const Entry &e : entries) {
        if (e.key.empty() || e.key.size() > 15 || (!e.blob && e.value.find('\0') != std::string::npos)) {
            return ESP_ERR_INVALID_ARG;   // check before erasing
        }
    }
    esp_err_t err = nvs_erase_all(h.get());
    for (const Entry &e : entries) {
        if (err != ESP_OK) break;
        if (e.blob) {
            err = nvs_set_blob(h.get(), e.key.c_str(), e.value.data(), e.value.size());
        } else {
            err = nvs_set_str(h.get(), e.key.c_str(), e.value.c_str());
        }
    }
    err = err == ESP_OK ? nvs_commit(h.get()) : err;
    g_generation++;
    return err;
}

bool password_set()
{
    uint8_t hash[32];
    return get_blob(kPwHash, hash, sizeof(hash));
}

esp_err_t set_password(const std::string &password)
{
    uint8_t salt[16];
    uint8_t hash[32];
    esp_fill_random(salt, sizeof(salt));
    if (!hash_password(password, salt, hash)) {
        return ESP_FAIL;
    }
    esp_err_t err = set_blob(kPwSalt, salt, sizeof(salt));
    return err == ESP_OK ? set_blob(kPwHash, hash, sizeof(hash)) : err;
}

bool check_password(const std::string &password)
{
    uint8_t salt[16];
    uint8_t expected[32];
    uint8_t actual[32];
    if (!get_blob(kPwSalt, salt, sizeof(salt)) || !get_blob(kPwHash, expected, sizeof(expected))) {
        return false;
    }
    if (!hash_password(password, salt, actual)) {
        return false;
    }
    uint8_t diff = 0;
    for (size_t i = 0; i < sizeof(actual); i++) {
        diff |= actual[i] ^ expected[i];
    }
    return diff == 0;
}

}  // namespace settings
