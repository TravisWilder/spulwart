// Sources: PSA Crypto API 1.x (AEAD, MAC, hash), RFC 8018 section 5.2 (PBKDF2),
// NIST SP 800-38D (GCM), ESP-IDF documentation on NVS, eFuse and FAT.
#include "json_alloc.hpp"
#include "backup.hpp"
#include "breathe.hpp"
#include "core/pbkdf2.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <vector>

#include <ArduinoJson.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "psa/crypto.h"
#include "sha/sha_core.h"
#include "inventory.hpp"
#include "settings.hpp"

namespace backup {
namespace {

const char *TAG = "backup";
constexpr const char *kMount = "/sd";
constexpr const char *kDir = "/sd/spulwart";
constexpr const char *kBak = "/sd/spulwart/config.bak";
constexpr const char *kTmp = "/sd/spulwart/config.tmp";
constexpr const char *kOld = "/sd/spulwart/config.old";
constexpr const char *kInv = "/sd/spulwart/inventory.jsonl";      // inventory, unencrypted
constexpr const char *kInvTmp = "/sd/spulwart/inventory.tmp";
constexpr int kInvQuietRounds = 10;                               // 10 x 3 s without changes
constexpr const char *kFormat = "spulwart-backup";
constexpr const char *kKdfDevice = "device";
constexpr const char *kKdfPbkdf2 = "pbkdf2-sha256";
constexpr uint32_t kIterations = 100000;

std::mutex g_mu;        // status fields only: never held during file work or crypto
std::mutex g_file_mu;   // files on the card (backup task, forget_sd); taken before g_mu
bool g_mounted = false;
bool g_restored = false;
bool g_forgotten = false;
bool g_pending = false;
bool g_last_failed = false;
bool g_present = false;   // config.bak exists
int64_t g_last_write_us = 0;

// ------------------------------------------------------------------ helpers

void wipe(void *p, size_t n)
{
    volatile uint8_t *v = static_cast<volatile uint8_t *>(p);
    while (n--) *v++ = 0;
}

void wipe(std::string &s)
{
    wipe(s.data(), s.size());
    s.clear();
}

std::string b64(const void *data, size_t len)
{
    size_t n = 0;
    mbedtls_base64_encode(nullptr, 0, &n, static_cast<const uint8_t *>(data), len);
    std::string out(n, '\0');
    if (mbedtls_base64_encode(reinterpret_cast<uint8_t *>(out.data()), n, &n,
                              static_cast<const uint8_t *>(data), len) != 0) {
        return {};
    }
    out.resize(n);
    return out;
}

bool unb64(const char *text, std::string &out)
{
    if (text == nullptr) return false;
    const size_t len = strlen(text);
    size_t n = 0;
    mbedtls_base64_decode(nullptr, 0, &n, reinterpret_cast<const uint8_t *>(text), len);
    out.assign(n, '\0');
    if (mbedtls_base64_decode(reinterpret_cast<uint8_t *>(out.data()), n, &n,
                              reinterpret_cast<const uint8_t *>(text), len) != 0) {
        return false;
    }
    out.resize(n);
    return true;
}

// Device key: SHA-256 over a fixed label, the unique chip ID programmed at the
// factory (eFuse) and the base MAC. Survives erasing and flashing.
bool device_key(uint8_t key[32])
{
    uint8_t uid[16] = {};
    uint8_t mac[6] = {};
    esp_efuse_read_field_blob(ESP_EFUSE_OPTIONAL_UNIQUE_ID, uid, sizeof(uid) * 8);
    esp_efuse_mac_get_default(mac);
    bool uid_set = false;
    for (uint8_t b : uid) uid_set |= b != 0;
    if (!uid_set) {
        ESP_LOGW(TAG, "Chip without a unique ID, key derived from the MAC only");
    }
    std::string in = "spulwart/sd-key/1";
    in.append(reinterpret_cast<const char *>(uid), sizeof(uid));
    in.append(reinterpret_cast<const char *>(mac), sizeof(mac));
    size_t n = 0;
    const bool ok = psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>(in.data()), in.size(),
                                     key, 32, &n) == PSA_SUCCESS;
    wipe(in);
    wipe(uid, sizeof(uid));
    return ok;
}

// The hash hardware, two blocks per round (core/pbkdf2.hpp). Through PSA the same took 12 s. The lock is
// shared with TLS, so it is given back in every break.
class HardwareSha {
public:
    HardwareSha() { take(); }
    ~HardwareSha() { esp_sha_release_hardware(); }
    HardwareSha(const HardwareSha &) = delete;
    HardwareSha &operator=(const HardwareSha &) = delete;

    void block(const core::pbkdf2::State *from, const core::pbkdf2::Block &data, core::pbkdf2::State &to)
    {
        if (from != nullptr) {
            core::pbkdf2::State s = *from;   // the function takes no const
            esp_sha_write_digest_state(SHA2_256, s.b);
        }
        esp_sha_block(SHA2_256, data.b, from == nullptr);
        esp_sha_read_digest_state(SHA2_256, to.b);
    }
    void rest()
    {
        if (!breathe_due(rested_)) return;
        esp_sha_release_hardware();
        breathe(rested_);
        take();
    }

private:
    void take()
    {
        esp_sha_acquire_hardware();
        esp_sha_set_mode(SHA2_256);
    }
    int64_t rested_ = esp_timer_get_time();
};

// One round as PSA computes it: proves that the hardware is used correctly.
bool first_round(const std::string &pw, const uint8_t *salt, size_t salt_len, uint8_t out[32])
{
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attr, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    psa_key_id_t id = 0;
    if (psa_import_key(&attr, reinterpret_cast<const uint8_t *>(pw.data()), pw.size(), &id) != PSA_SUCCESS) return false;
    std::vector<uint8_t> first(salt, salt + salt_len);
    first.insert(first.end(), {0, 0, 0, 1});
    size_t n = 0;
    const bool ok = psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_256), first.data(), first.size(), out, 32, &n) == PSA_SUCCESS;
    psa_destroy_key(id);
    return ok;
}

// PBKDF2-HMAC-SHA256 with 32 bytes of output.
bool pbkdf2(const std::string &pw, const uint8_t *salt, size_t salt_len, uint32_t iterations, uint8_t out[32])
{
    uint8_t want[32];
    if (pw.empty() || !first_round(pw, salt, salt_len, want)) return false;
    const auto *key = reinterpret_cast<const uint8_t *>(pw.data());
    const int64_t t0 = esp_timer_get_time();
    bool right;
    {
        HardwareSha sha;
        core::pbkdf2::derive(sha, key, pw.size(), salt, salt_len, 1, out, [] {});
        right = memcmp(out, want, sizeof(want)) == 0;
        if (right) core::pbkdf2::derive(sha, key, pw.size(), salt, salt_len, iterations, out, [&] { sha.rest(); });
    }
    if (!right) {
        ESP_LOGE(TAG, "Key derivation: the hash hardware gives another result");
        wipe(out, 32);
        return false;
    }
    ESP_LOGI(TAG, "Key derivation: %lu rounds in %lld ms", static_cast<unsigned long>(iterations),
             (esp_timer_get_time() - t0) / 1000);
    return true;
}

bool gcm(bool encrypt, const uint8_t key[32], const uint8_t nonce[12], const std::string &aad,
         const std::string &in, std::string &out)
{
    if (!encrypt && in.size() < 16) return false;
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);
    psa_key_id_t id = 0;
    if (psa_import_key(&attr, key, 32, &id) != PSA_SUCCESS) return false;
    out.assign(encrypt ? in.size() + 16 : in.size() - 16, '\0');
    size_t n = 0;
    const auto *aad_p = reinterpret_cast<const uint8_t *>(aad.data());
    const auto *in_p = reinterpret_cast<const uint8_t *>(in.data());
    auto *out_p = reinterpret_cast<uint8_t *>(out.data());
    const psa_status_t st =
        encrypt ? psa_aead_encrypt(id, PSA_ALG_GCM, nonce, 12, aad_p, aad.size(), in_p, in.size(), out_p, out.size(), &n)
                : psa_aead_decrypt(id, PSA_ALG_GCM, nonce, 12, aad_p, aad.size(), in_p, in.size(), out_p, out.size(), &n);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        wipe(out);
        return false;
    }
    out.resize(n);
    return true;
}

std::string aad_for(const char *kdf) { return std::string(kFormat) + "/1/" + kdf; }

// Settings <-> plain text (JSON).
std::string serialize(const std::vector<settings::Entry> &entries)
{
    JsonDocument doc(json_alloc());
    doc["v"] = 1;
    JsonArray arr = doc["entries"].to<JsonArray>();
    for (const settings::Entry &e : entries) {
        JsonObject o = arr.add<JsonObject>();
        o["k"] = e.key;
        if (e.blob) {
            o["b"] = b64(e.value.data(), e.value.size());
        } else {
            o["s"] = e.value;
        }
    }
    std::string out;
    serializeJson(doc, out);
    return out;
}

bool parse_entries(const std::string &plain, std::vector<settings::Entry> &entries)
{
    JsonDocument doc(json_alloc());
    if (deserializeJson(doc, plain) || doc["v"] != 1 || !doc["entries"].is<JsonArray>()) return false;
    for (JsonObject o : doc["entries"].as<JsonArray>()) {
        settings::Entry e;
        e.key = o["k"] | "";
        if (o["b"].is<const char *>()) {
            e.blob = true;
            if (!unb64(o["b"], e.value)) return false;
        } else if (o["s"].is<const char *>()) {
            e.value = o["s"].as<const char *>();
        } else {
            return false;
        }
        if (e.key.empty() || e.key.size() > 15) return false;
        entries.push_back(std::move(e));
    }
    return true;
}

// Encrypts the plain text into an envelope.
std::string seal(const std::string &plain, const uint8_t key[32], const char *kdf, uint32_t iterations,
                 const uint8_t *salt, size_t salt_len)
{
    uint8_t nonce[12];
    esp_fill_random(nonce, sizeof(nonce));
    std::string cipher;
    if (!gcm(true, key, nonce, aad_for(kdf), plain, cipher)) return {};
    JsonDocument doc(json_alloc());
    doc["format"] = kFormat;
    doc["v"] = 1;
    doc["kdf"] = kdf;
    if (salt_len > 0) {
        doc["iter"] = iterations;
        doc["salt"] = b64(salt, salt_len);
    }
    const time_t now = time(nullptr);
    if (now > 1700000000) {
        char buf[24];
        struct tm tm_utc;
        gmtime_r(&now, &tm_utc);
        strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
        doc["created"] = buf;
    }
    doc["nonce"] = b64(nonce, sizeof(nonce));
    doc["data"] = b64(cipher.data(), cipher.size());
    std::string out;
    serializeJsonPretty(doc, out);
    return out;
}

// Reads the envelope. Returns the plain text; result tells what went wrong.
ImportResult unseal(const std::string &file, const std::string *passphrase, std::string &plain)
{
    JsonDocument doc(json_alloc());
    if (file.size() > kMaxFile || deserializeJson(doc, file) || doc["format"] != kFormat || doc["v"] != 1) {
        return ImportResult::BadFile;
    }
    const char *kdf = doc["kdf"] | "";
    std::string nonce, cipher;
    if (!unb64(doc["nonce"], nonce) || nonce.size() != 12 || !unb64(doc["data"], cipher)) {
        return ImportResult::BadFile;
    }
    uint8_t key[32];
    if (strcmp(kdf, kKdfDevice) == 0 && passphrase == nullptr) {
        if (!device_key(key)) return ImportResult::Failed;
    } else if (strcmp(kdf, kKdfPbkdf2) == 0 && passphrase != nullptr) {
        std::string salt;
        const uint32_t iter = doc["iter"] | 0u;
        if (!unb64(doc["salt"], salt) || salt.size() < 8 || iter < 10000 || iter > 2000000) {
            return ImportResult::BadFile;
        }
        if (!pbkdf2(*passphrase, reinterpret_cast<const uint8_t *>(salt.data()), salt.size(), iter, key)) {
            return ImportResult::Failed;
        }
    } else {
        return ImportResult::BadFile;
    }
    const bool ok = gcm(false, key, reinterpret_cast<const uint8_t *>(nonce.data()), aad_for(kdf), cipher, plain);
    wipe(key, sizeof(key));
    return ok ? ImportResult::Ok : ImportResult::WrongPassphrase;
}

// false = missing, empty, not readable or larger than a backup may be (the latter is logged).
bool read_file(const char *path, std::string &out)
{
    out.clear();
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0) return false;
    if (static_cast<size_t>(st.st_size) > kMaxFile) {
        ESP_LOGW(TAG, "File on the card too large for a backup (%ld bytes)", static_cast<long>(st.st_size));
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (f == nullptr) return false;
    out.assign(static_cast<size_t>(st.st_size), '\0');
    const size_t n = fread(out.data(), 1, out.size(), f);
    fclose(f);
    if (n != out.size()) out.clear();
    return !out.empty();
}

// Writes the device backup: first to a temporary file, then rename.
// The previous backup is kept as config.old. Call with g_file_mu held.
bool write_sd_locked()
{
    std::vector<settings::Entry> entries = settings::dump();
    std::string plain = serialize(entries);
    for (settings::Entry &e : entries) wipe(e.value);
    uint8_t key[32];
    std::string file;
    if (device_key(key)) {
        file = seal(plain, key, kKdfDevice, 0, nullptr, 0);
    }
    wipe(key, sizeof(key));
    wipe(plain);
    if (file.empty()) return false;
    if (file.size() > kMaxFile) {
        ESP_LOGE(TAG, "Settings too large for a backup (%u bytes)", static_cast<unsigned>(file.size()));
        return false;
    }

    mkdir(kDir, 0775);
    FILE *f = fopen(kTmp, "wb");
    if (f == nullptr) return false;
    const bool written = fwrite(file.data(), 1, file.size(), f) == file.size() && fflush(f) == 0 &&
                         fsync(fileno(f)) == 0;
    fclose(f);
    // Read it back the way a restore would: a backup that cannot be restored is worse than none.
    std::string back, check;
    const bool usable = written && read_file(kTmp, back) && unseal(back, nullptr, check) == ImportResult::Ok;
    wipe(check);
    if (!usable) {
        if (written) ESP_LOGE(TAG, "Backup written, but not readable again");
        unlink(kTmp);
        return false;
    }
    struct stat st;
    unlink(kOld);
    if (stat(kBak, &st) == 0 && rename(kBak, kOld) != 0) return false;
    return rename(kTmp, kBak) == 0;
}

bool restore_from_sd()
{
    for (const char *path : {kBak, kOld}) {
        std::string file, plain;
        if (!read_file(path, file)) {
            ESP_LOGW(TAG, "No usable backup file (%s)", path == kBak ? "current" : "previous");
            continue;
        }
        const ImportResult r = unseal(file, nullptr, plain);
        std::vector<settings::Entry> entries;
        if (r == ImportResult::Ok && parse_entries(plain, entries) && !entries.empty() &&
            settings::replace_all(entries) == ESP_OK) {
            wipe(plain);
            for (settings::Entry &e : entries) wipe(e.value);
            ESP_LOGI(TAG, "Settings restored from the SD card (%u entries)",
                     static_cast<unsigned>(entries.size()));
            return true;
        }
        wipe(plain);
        ESP_LOGW(TAG, "Backup on the card not usable (%s)",
                 r == ImportResult::WrongPassphrase ? "different device or damaged" : "format");
    }
    return false;
}

// Copy of the inventory on the card (plain text, contains no secrets). Call with g_file_mu held.
bool write_inventory_locked()
{
    mkdir(kDir, 0775);
    FILE *f = fopen(kInvTmp, "w");
    if (f == nullptr) return false;
    bool ok = inv::write_export(f);
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        unlink(kInvTmp);
        return false;
    }
    unlink(kInv);
    return rename(kInvTmp, kInv) == 0;
}

bool forgotten()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_forgotten;
}

void task(void *)
{
    uint32_t seen = settings::generation();
    uint32_t inv_seen = inv::generation();
    int inv_quiet = 0;
    bool inv_pending = true;   // once per boot
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(3000));
        const uint32_t now_gen = settings::generation();
        const uint32_t inv_gen = inv::generation();
        if (inv_gen != inv_seen) {
            inv_seen = inv_gen;
            inv_pending = true;
            inv_quiet = 0;
        } else if (inv_pending && !forgotten() && inv::info().mounted && ++inv_quiet >= kInvQuietRounds) {
            bool written = false;
            {
                std::lock_guard<std::mutex> files(g_file_mu);
                written = !forgotten() && write_inventory_locked();   // asked again: forget_sd may have come first
            }
            if (written) {
                ESP_LOGI(TAG, "Inventory saved to the SD card (stack reserve %u bytes)",
                         static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
                inv_pending = false;
            } else if (!forgotten()) {
                ESP_LOGW(TAG, "Inventory not written to the SD card");
            }
            inv_quiet = 0;
        }
        bool due = false;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (now_gen != seen) {
                seen = now_gen;     // write only after 3 s without further changes
                g_pending = true;
            } else {
                due = g_pending && !g_forgotten;
            }
        }
        if (!due) continue;
        bool written = false, skipped = false;
        {
            std::lock_guard<std::mutex> files(g_file_mu);
            skipped = forgotten();
            written = !skipped && write_sd_locked();
        }
        if (skipped) continue;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_last_failed = !written;
            if (written) {
                g_pending = false;
                g_present = true;
                g_last_write_us = esp_timer_get_time();
            }
        }
        if (written) {
            ESP_LOGI(TAG, "Settings saved to the SD card (stack reserve %u bytes)",
                     static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        } else {
            ESP_LOGW(TAG, "Backup to the SD card failed, next attempt in 60 s");
            vTaskDelay(pdMS_TO_TICKS(60000));
        }
    }
}

}  // namespace

void start()
{
    g_mounted = board_sd_mount(kMount) == ESP_OK;
    if (!g_mounted) return;
    if (settings::empty()) {
        g_restored = restore_from_sd();
    } else {
        g_pending = true;   // back up once per boot so that the card is up to date
    }
    struct stat st;
    g_present = stat(kBak, &st) == 0;
    xTaskCreatePinnedToCore(task, "backup", 6144, nullptr, 2, nullptr, 0);   // seals, writes and reads back
}

bool restored_at_boot() { return g_restored; }

SdInfo sd_info()
{
    std::lock_guard<std::mutex> lock(g_mu);
    SdInfo i;
    i.mounted = g_mounted;
    i.backup_present = g_mounted && g_present;
    i.pending = g_pending;
    i.last_failed = g_last_failed;
    i.last_write_age_s = g_last_write_us > 0 ? (esp_timer_get_time() - g_last_write_us) / 1000000 : -1;
    return i;
}

void forget_sd()
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_forgotten = true;   // from now on the task writes nothing more
        g_present = false;
    }
    if (!g_mounted) return;
    std::lock_guard<std::mutex> files(g_file_mu);   // waits for a write in progress
    unlink(kBak);
    unlink(kOld);
    unlink(kTmp);
    ESP_LOGI(TAG, "Backup on the SD card deleted");
}

esp_err_t export_file(const std::string &passphrase, std::string &out)
{
    std::vector<settings::Entry> entries = settings::dump();
    std::string plain = serialize(entries);
    for (settings::Entry &e : entries) wipe(e.value);
    uint8_t salt[16];
    uint8_t key[32];
    esp_fill_random(salt, sizeof(salt));
    if (pbkdf2(passphrase, salt, sizeof(salt), kIterations, key)) {
        out = seal(plain, key, kKdfPbkdf2, kIterations, salt, sizeof(salt));
    }
    wipe(key, sizeof(key));
    wipe(plain);
    if (out.size() > kMaxFile) {   // the import would refuse it
        ESP_LOGE(TAG, "Settings too large for an export (%u bytes)", static_cast<unsigned>(out.size()));
        out.clear();
        return ESP_ERR_INVALID_SIZE;
    }
    return out.empty() ? ESP_FAIL : ESP_OK;
}

ImportResult import_file(const std::string &file, const std::string &passphrase)
{
    std::string plain;
    const ImportResult r = unseal(file, &passphrase, plain);
    if (r != ImportResult::Ok) return r;
    std::vector<settings::Entry> entries;
    const bool parsed = parse_entries(plain, entries) && !entries.empty();
    wipe(plain);
    if (!parsed) return ImportResult::BadFile;
    const esp_err_t err = settings::replace_all(entries);
    for (settings::Entry &e : entries) wipe(e.value);
    if (err != ESP_OK) return ImportResult::Failed;
    ESP_LOGI(TAG, "Settings imported (%u entries)", static_cast<unsigned>(entries.size()));
    return ImportResult::Ok;
}

}  // namespace backup
