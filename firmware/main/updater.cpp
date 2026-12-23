#include "updater.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>

#include "core/update.hpp"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/pk.h"
#include "ota.hpp"
#include "psa/crypto.h"
#include "settings.hpp"

namespace updater {
namespace {

const char *TAG = "updater";
constexpr int kTimeoutMs = 15000;
constexpr int kMaxRedirects = 5;
constexpr size_t kManifestMax = 8192;
constexpr size_t kChunk = 4096;
constexpr uint32_t kStack = 8192;   // internal: writes to flash

std::mutex g_mutex;
Status g_status;
core::update::Manifest g_found;   // verified and newer than the running version
bool g_running = false;

void set(Phase p, const char *error = "")
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_status.phase = p;
    g_status.error = error;
}

bool load_key(const std::string &pem, mbedtls_pk_context *pk)
{
    return mbedtls_pk_parse_public_key(pk, reinterpret_cast<const unsigned char *>(pem.c_str()), pem.size() + 1) == 0 &&
           PSA_KEY_TYPE_IS_ECC(mbedtls_pk_get_key_type(pk)) && mbedtls_pk_get_bitlen(pk) == 256;
}

bool signature_ok(const core::update::Manifest &m)
{
    uint8_t sig[96], hash[32];
    size_t sig_len = 0, n = 0;
    const std::string text = core::update::signed_text(m);
    if (mbedtls_base64_decode(sig, sizeof(sig), &sig_len, reinterpret_cast<const unsigned char *>(m.signature.data()), m.signature.size()) != 0 ||
        psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>(text.data()), text.size(), hash, sizeof(hash), &n) != PSA_SUCCESS) {
        return false;
    }
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    const bool ok = load_key(settings::get_str(settings::kUpdateKey), &pk) &&
                    mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, sizeof(hash), sig, sig_len) == 0;
    mbedtls_pk_free(&pk);
    return ok;
}

// Open HTTPS connection to a file; follows redirects, but only to https.
class Download {
public:
    const char *open(const std::string &url)
    {
        esp_http_client_config_t cfg = {};
        cfg.url = url.c_str();
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = kTimeoutMs;
        cfg.buffer_size = 4096;      // long headers of large providers
        cfg.buffer_size_tx = 4096;   // long URLs after a redirect
        cfg.user_agent = "Spulwart";
        client_ = esp_http_client_init(&cfg);
        if (client_ == nullptr) return "no_memory";
        for (int i = 0; i <= kMaxRedirects; i++) {
            char now[2048] = {};
            if (esp_http_client_get_url(client_, now, sizeof(now)) != ESP_OK || strncmp(now, "https://", 8) != 0) return "upd_redirect";
            if (esp_http_client_open(client_, 0) != ESP_OK) return "upd_connect";
            length_ = esp_http_client_fetch_headers(client_);
            const int code = esp_http_client_get_status_code(client_);
            if (code == 200) return length_ < 0 ? "upd_connect" : nullptr;
            if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) {
                ESP_LOGW(TAG, "Answer from the source: %d", code);
                return code == 404 ? "upd_not_found" : "upd_http";
            }
            if (esp_http_client_set_redirection(client_) != ESP_OK) return "upd_redirect";
            esp_http_client_close(client_);
        }
        return "upd_redirect";
    }
    int read(char *buf, int len) { return esp_http_client_read(client_, buf, len); }
    int64_t length() const { return length_; }   // 0 = not given
    ~Download()
    {
        if (client_ != nullptr) esp_http_client_cleanup(client_);
    }

private:
    esp_http_client_handle_t client_ = nullptr;
    int64_t length_ = 0;
};

const char *run_check()
{
    Download d;
    if (const char *e = d.open(settings::get_str(settings::kUpdateUrl))) return e;
    std::string json;
    char buf[512];
    int n;
    while ((n = d.read(buf, sizeof(buf))) > 0) {
        json.append(buf, n);
        if (json.size() > kManifestMax) return "upd_format";
    }
    if (n < 0) return "upd_connect";
    const esp_partition_t *target = esp_ota_get_next_update_partition(nullptr);
    core::update::Manifest m;
    if (!core::update::parse(json, target != nullptr ? target->size : 0, m)) return "upd_format";
    if (!signature_ok(m)) return "upd_signature";
    const bool newer = core::update::compare(m.version, esp_app_get_description()->version) > 0;
    ESP_LOGI(TAG, "Source offers %s (%s)", m.version.c_str(), newer ? "newer" : "not newer");
    std::lock_guard<std::mutex> lock(g_mutex);
    g_found = newer ? m : core::update::Manifest{};
    g_status.version = m.version;
    g_status.notes = m.notes;
    g_status.size = m.size;
    g_status.phase = newer ? Phase::Available : Phase::Current;
    return nullptr;
}

const char *download(const core::update::Manifest &m, ota::Writer &w)
{
    const std::string url = core::update::resolve(settings::get_str(settings::kUpdateUrl), m.url);
    if (url.empty()) return "upd_format";
    Download d;
    if (const char *e = d.open(url)) return e;
    if (d.length() > 0 && d.length() != static_cast<int64_t>(m.size)) return "upd_size";
    if (const char *e = w.open(m.size)) return e;

    struct Buffer {
        char *p = static_cast<char *>(heap_caps_malloc(kChunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        ~Buffer() { heap_caps_free(p); }
    } buf;
    if (buf.p == nullptr) return "no_memory";
    struct Hash {
        psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
        ~Hash() { psa_hash_abort(&op); }
    } hash;
    if (psa_hash_setup(&hash.op, PSA_ALG_SHA_256) != PSA_SUCCESS) return "no_memory";

    int64_t recv_us = 0;
    while (w.written() < m.size) {
        const size_t want = std::min<size_t>(kChunk, m.size - w.written());
        size_t got = 0;
        const int64_t t0 = esp_timer_get_time();
        while (got < want) {   // full blocks: the first one must contain the whole header
            const int n = d.read(buf.p + got, static_cast<int>(want - got));
            if (n <= 0) return "receive";
            got += static_cast<size_t>(n);
        }
        recv_us += esp_timer_get_time() - t0;
        w.recv_ms = static_cast<uint32_t>(recv_us / 1000);
        if (psa_hash_update(&hash.op, reinterpret_cast<const uint8_t *>(buf.p), got) != PSA_SUCCESS) return "verify";
        if (const char *e = w.write(buf.p, got)) return e;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status.percent = static_cast<int>(static_cast<uint64_t>(w.written()) * 100 / m.size);
    }
    // First check the signed checksum, then select the image for the next boot.
    uint8_t sum[32];
    size_t n = 0;
    if (psa_hash_finish(&hash.op, sum, sizeof(sum), &n) != PSA_SUCCESS) return "verify";
    char hex[65] = {};
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", sum[i]);
    if (m.sha256 != hex) return "upd_checksum";
    if (m.version != w.version()) return "upd_version";   // the image reports a different version
    return w.finish();
}

const char *run_install()
{
    core::update::Manifest m;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        m = g_found;
    }
    ota::Writer w;
    const char *failure = download(m, w);
    w.close(failure);
    return failure;
}

void task(void *arg)
{
    const bool install = arg != nullptr;
    const char *failure = install ? run_install() : run_check();
    if (failure != nullptr) {
        ESP_LOGW(TAG, "%s: %s", install ? "Update" : "search", failure);
        set(Phase::Failed, failure);
    } else if (install) {
        set(Phase::Done);
        vTaskDelay(pdMS_TO_TICKS(2500));   // lets the web app still see the result
        esp_restart();
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_running = false;
    }
    vTaskDelete(nullptr);
}

bool start(bool install)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_running || (install && g_found.version.empty())) return false;
        g_running = true;
        g_status.phase = install ? Phase::Installing : Phase::Checking;
        g_status.percent = 0;
        g_status.error.clear();
        if (!install) {
            g_found = {};
            g_status.version.clear();
            g_status.notes.clear();
        }
    }
    if (xTaskCreatePinnedToCore(task, "updater", kStack, install ? reinterpret_cast<void *>(1) : nullptr, 4, nullptr, 0) == pdPASS) return true;
    set(Phase::Failed, "no_memory");
    std::lock_guard<std::mutex> lock(g_mutex);
    g_running = false;
    return false;
}

}  // namespace

const char *phase_name(Phase p)
{
    switch (p) {
    case Phase::Idle: return "idle";
    case Phase::Checking: return "checking";
    case Phase::Current: return "current";
    case Phase::Available: return "available";
    case Phase::Installing: return "installing";
    case Phase::Done: return "done";
    case Phase::Failed: return "failed";
    }
    return "";
}

Status status()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}

std::string source() { return settings::get_str(settings::kUpdateUrl); }

std::string key_id()
{
    const std::string pem = settings::get_str(settings::kUpdateKey);
    std::string out;
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    uint8_t der[128], hash[32];
    size_t n = 0;
    if (!pem.empty() && load_key(pem, &pk)) {
        const int len = mbedtls_pk_write_pubkey_der(&pk, der, sizeof(der));   // is at the end of the buffer
        if (len > 0 && psa_hash_compute(PSA_ALG_SHA_256, der + sizeof(der) - len, len, hash, sizeof(hash), &n) == PSA_SUCCESS) {
            for (int i = 0; i < 8; i++) {
                char hex[3];
                snprintf(hex, sizeof(hex), "%02x", hash[i]);
                out += hex;
            }
        }
    }
    mbedtls_pk_free(&pk);
    return out;
}

const char *set_source(const std::string &url, const std::string &key)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_running) return "busy";
    }
    if (url.empty()) {
        settings::set_str(settings::kUpdateUrl, "");
        settings::set_str(settings::kUpdateKey, "");
    } else {
        if (!core::update::valid_url(url)) return "upd_url";
        if (key.empty() && settings::get_str(settings::kUpdateKey).empty()) return "upd_key_missing";
        if (!key.empty()) {
            mbedtls_pk_context pk;
            mbedtls_pk_init(&pk);
            const bool ok = key.size() < 1000 && load_key(key, &pk);
            mbedtls_pk_free(&pk);
            if (!ok) return "upd_key";
        }
        if (!key.empty()) settings::set_str(settings::kUpdateKey, key);
        settings::set_str(settings::kUpdateUrl, url);
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_status = {};
    g_found = {};
    return nullptr;
}

bool check()
{
    if (source().empty()) return false;
    return start(false);
}
bool install() { return start(true); }

}  // namespace updater
