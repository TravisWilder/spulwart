#include "apikeys.hpp"

#include <cstring>
#include <ctime>

#include "core/access.hpp"
#include "esp_log.h"
#include "esp_random.h"
#include "psa/crypto.h"
#include "settings.hpp"

namespace apikeys {
namespace {

const char *TAG = "apikeys";

struct Key {
    uint32_t id;        // 0 = free
    uint32_t created;
    uint8_t hash[32];
    uint8_t write;
    char name[core::access::kNameMax + 1];
    uint8_t reserved[2];
};
static_assert(sizeof(Key) == 68, "format in NVS");

Key g_keys[kMax] = {};
int64_t g_last_used[kMax] = {};

int64_t now() { const int64_t t = time(nullptr); return t > 1700000000 ? t : 0; }

bool hash_of(std::string_view token, uint8_t out[32])
{
    size_t n = 0;
    return psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>(token.data()), token.size(), out, 32, &n) == PSA_SUCCESS;
}

bool save() { return settings::store_private("keys", g_keys, sizeof(g_keys)) == ESP_OK; }

// Maximum header length that is considered; longer ones are never valid.
constexpr size_t kHeaderMax = 80;

}  // namespace

void load()
{
    if (!settings::load_private("keys", g_keys, sizeof(g_keys))) memset(g_keys, 0, sizeof(g_keys));
}

std::vector<Info> list()
{
    std::vector<Info> out;
    for (size_t i = 0; i < kMax; i++) {
        const Key &k = g_keys[i];
        if (k.id != 0) out.push_back({k.id, k.name, k.write != 0, k.created, g_last_used[i]});
    }
    return out;
}

std::string create(const std::string &name, bool write)
{
    if (!core::access::valid_name(name)) return "";
    size_t at = kMax;
    uint32_t id = 1;
    for (size_t i = 0; i < kMax; i++) {
        if (g_keys[i].id == 0 && at == kMax) at = i;
        if (g_keys[i].id >= id) id = g_keys[i].id + 1;
    }
    if (at == kMax) return "";
    uint8_t raw[16];
    esp_fill_random(raw, sizeof(raw));
    std::string token = "swk_";
    for (uint8_t b : raw) {
        static const char kHex[] = "0123456789abcdef";
        token += kHex[b >> 4];
        token += kHex[b & 15];
    }
    Key k = {};
    k.id = id;
    k.created = static_cast<uint32_t>(now());
    k.write = write ? 1 : 0;
    strlcpy(k.name, name.c_str(), sizeof(k.name));
    if (!hash_of(token, k.hash)) return "";
    g_keys[at] = k;
    g_last_used[at] = 0;
    if (!save()) {
        g_keys[at] = {};
        return "";
    }
    ESP_LOGI(TAG, "Access key %lu created (%s)", static_cast<unsigned long>(id), write ? "read and change" : "read only");
    return token;
}

bool remove(uint32_t id)
{
    for (size_t i = 0; i < kMax; i++) {
        if (id == 0 || g_keys[i].id != id) continue;
        g_keys[i] = {};
        g_last_used[i] = 0;
        ESP_LOGI(TAG, "Access key %lu deleted", static_cast<unsigned long>(id));
        return save();
    }
    return false;
}

bool present(httpd_req_t *req) { return httpd_req_get_hdr_value_len(req, "Authorization") > 0; }

Check check(httpd_req_t *req)
{
    char header[kHeaderMax] = {};
    if (httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header)) != ESP_OK) return Check::Invalid;
    const std::string_view token = core::access::bearer(header);
    uint8_t hash[32];
    if (token.empty() || !hash_of(token, hash)) return Check::Invalid;
    for (size_t i = 0; i < kMax; i++) {
        const Key &k = g_keys[i];
        if (k.id == 0) continue;
        uint8_t diff = 0;
        for (int b = 0; b < 32; b++) diff |= k.hash[b] ^ hash[b];
        if (diff != 0) continue;
        g_last_used[i] = now();
        return core::access::allowed(req->uri, req->method == HTTP_POST, k.write != 0) ? Check::Ok : Check::NotAllowed;
    }
    return Check::Invalid;
}

}  // namespace apikeys
