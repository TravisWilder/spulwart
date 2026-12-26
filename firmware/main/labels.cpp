#include "labels.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_tls_errors.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "inventory.hpp"
#include "json_alloc.hpp"
#include "mbedtls/ssl.h"
#include "psram.hpp"
#include "safemode.hpp"
#include "settings.hpp"
#include "state.hpp"

namespace labels {
namespace {

const char *TAG = "labels";
namespace cl = core::label;

constexpr int kTimeoutMs = 4000;
constexpr uint32_t kStack = 10240;   // TLS handshake; not bound to a core, it computes for a while

struct Job {
    uint32_t spools[cl::kMaxSpools] = {};
    int count = 0;      // 0 = test
    int copies = 1;
    cl::Format format;
};

std::mutex g_mutex;     // everything below
std::string g_url;
cl::Format g_format;
Job g_job;
Status g_status;
TaskHandle_t g_task = nullptr;
std::atomic<bool> g_enabled{false};

// The certificate is not checked: Home Assistant is addressed by its IP address at home, and its certificate
// names something else or is self-signed. The connection is encrypted like that, but not proof of who answers;
// that is no worse than http, and all it could give away is the ID with which labels can be printed.
esp_err_t accept_any(void *conf)
{
    mbedtls_ssl_conf_authmode(static_cast<mbedtls_ssl_config *>(conf), MBEDTLS_SSL_VERIFY_NONE);
    return ESP_OK;
}

// One connection for all labels of an order: with https the handshake is the expensive part.
class Link {
public:
    explicit Link(const std::string &url)
    {
        esp_http_client_config_t cfg = {};
        cfg.url = url.c_str();
        cfg.method = HTTP_METHOD_POST;
        cfg.timeout_ms = kTimeoutMs;
        cfg.disable_auto_redirect = true;   // the label goes only to the address that was entered
        cfg.user_agent = "Spulwart";
        cfg.crt_bundle_attach = accept_any;
        c_ = esp_http_client_init(&cfg);
        if (c_ != nullptr) esp_http_client_set_header(c_, "Content-Type", "application/json");
    }
    ~Link()
    {
        if (c_ == nullptr) return;
        esp_http_client_close(c_);
        esp_http_client_cleanup(c_);
    }
    Link(const Link &) = delete;
    Link &operator=(const Link &) = delete;

    // Hands one label over; returns the error or "".
    const char *send(const std::string &body)
    {
        if (c_ == nullptr) return "label_connect";
        const bool reused = open_;
        bool late = false;
        const char *error = once(body, late);
        // Home Assistant had closed the connection meanwhile: once more with a new one. Not after a timeout,
        // the label may have arrived and would come out twice.
        if (reused && !open_ && !late) error = once(body, late);
        return error;
    }
    bool no_tls() const { return no_tls_; }   // somebody is there, but does not speak https

private:
    const char *once(const std::string &body, bool &late)
    {
        const int len = static_cast<int>(body.size());
        open_ = false;
        if (esp_http_client_open(c_, len) != ESP_OK) {
            no_tls_ = esp_http_client_get_and_clear_last_tls_error(c_, nullptr, nullptr) == ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED;
        } else if (esp_http_client_write(c_, body.data(), len) == len) {
            const int64_t got = esp_http_client_fetch_headers(c_);
            late = got == -ESP_ERR_HTTP_EAGAIN;
            const int code = got >= 0 ? esp_http_client_get_status_code(c_) : 0;
            if (code > 0) {
                // Home Assistant answers without content. Anything else is not read (esp_http_client_flush_response
                // may wait forever), the next label then gets a new connection.
                open_ = esp_http_client_is_complete_data_received(c_);
                if (!open_) esp_http_client_close(c_);
                return code == 200 ? "" : "label_answer";
            }
        }
        esp_http_client_close(c_);
        return "label_connect";
    }

    esp_http_client_handle_t c_ = nullptr;
    bool open_ = false, no_tls_ = false;
};

// The message for one label; false = the spool no longer exists.
bool message(const Job &job, int i, std::string &body)
{
    JsonDocument doc(json_alloc());
    JsonObject data = doc["data"].to<JsonObject>();
    if (job.count == 0) {
        cl::build_test(job.format, data);
    } else {
        static core::Spool &sp = keep<core::Spool>();
        bool found = false;
        inv::read([&](const core::Inventory &inv) {
            if (const core::Spool *p = inv.find(job.spools[i])) {
                sp = *p;
                found = true;
            }
        });
        if (!found) return false;
        char host[33];
        state::read([&](const state::Common &s) { strlcpy(host, s.net.hostname, sizeof(host)); });
        cl::build(sp, job.format, host[0] != '\0' ? host : settings::kDefaultHostname, job.copies, data);
    }
    body.clear();
    serializeJson(doc, body);
    return true;
}

// Stack in PSRAM: no NVS and no flash here.
void task(void *)
{
    static Job &job = keep<Job>();
    std::string url, body, asked;
    const char *scheme = "";   // that worked for the address "asked", if that names none
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            job = g_job;
            url = g_url;
        }
        const char *error = "";
        int sent = 0;
        const int total = std::max(1, job.count);
        if (url != asked) scheme = "";
        asked = url;
        const bool open_choice = url.find("://") == std::string::npos;
        const char *used = !open_choice ? "" : scheme[0] != '\0' ? scheme : "https://";
        std::unique_ptr<Link> link(new (std::nothrow) Link(used + url));
        for (int i = 0; i < total && error[0] == '\0'; i++) {
            if (!message(job, i, body)) continue;
            error = link != nullptr ? link->send(body) : "label_connect";
            // https first, so that the ID goes unencrypted only to somebody who does not speak https.
            if (error[0] != '\0' && open_choice && scheme[0] == '\0' && link != nullptr && link->no_tls()) {
                used = "http://";
                link.reset(new (std::nothrow) Link(used + url));
                error = link != nullptr ? link->send(body) : "label_connect";
            }
            if (error[0] == '\0') sent++;
        }
        link.reset();
        if (open_choice) scheme = error[0] == '\0' ? used : "";   // after an error it is found out again
        if (error[0] == '\0') ESP_LOGI(TAG, "Home Assistant: %d of %d labels sent", sent, total);
        else ESP_LOGW(TAG, "Home Assistant: %s after %d of %d labels", error, sent, total);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status = {.busy = false, .seq = g_status.seq + 1, .sent = sent, .total = total, .error = error};
    }
}

Order order(const uint32_t *spools, int count, int copies)
{
    if (!enabled()) return Order::Off;
    std::unique_lock<std::mutex> lock(g_mutex);
    if (g_status.busy) return Order::Busy;
    if (g_task == nullptr &&   // only once labels are printed at all
        xTaskCreatePinnedToCoreWithCaps(task, "labels", kStack, nullptr, 3, &g_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM) != pdPASS) {
        g_task = nullptr;
        return Order::Failed;
    }
    g_job.count = std::clamp(count, 0, cl::kMaxSpools);
    std::copy_n(spools, g_job.count, g_job.spools);
    g_job.copies = std::clamp(copies, 1, 20);
    g_job.format = g_format;
    g_status.busy = true;
    g_status.error = "";
    g_status.sent = 0;
    g_status.total = std::max(1, g_job.count);
    lock.unlock();   // the task takes it right away
    xTaskNotifyGive(g_task);
    return Order::Ok;
}

}  // namespace

void start()
{
    const std::string url = settings::get_str(settings::kLabelUrl);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_url = cl::valid_url(url.c_str()) ? url : "";
    g_format = cl::from_text(settings::get_str(settings::kLabelFormat).c_str());
    g_enabled = !g_url.empty();
}

bool enabled() { return g_enabled.load() && !safemode::active(); }
bool url_set() { return g_enabled.load(); }

std::string host()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_url.substr(0, g_url.find("/api/webhook/"));
}

std::string with_id(const std::string &url)
{
    const size_t scheme = url.find("://");
    if (url.empty() || url.find('/', scheme == std::string::npos ? 0 : scheme + 3) != std::string::npos) return url;
    std::lock_guard<std::mutex> lock(g_mutex);
    const size_t path = g_url.find("/api/webhook/");
    return path == std::string::npos ? url : url + g_url.substr(path);
}

bool set_url(const std::string &url)
{
    if (!url.empty() && !cl::valid_url(url.c_str())) return false;
    if ((url.empty() ? settings::erase(settings::kLabelUrl) : settings::set_str(settings::kLabelUrl, url)) != ESP_OK && !url.empty()) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_url = url;
    g_enabled = !url.empty();
    if (!g_status.busy) g_status.error = "";
    return true;
}

cl::Format format()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_format;
}

void set_format(const cl::Format &f)
{
    if (!cl::valid(f) || f == format()) return;
    settings::set_str(settings::kLabelFormat, cl::to_text(f));
    std::lock_guard<std::mutex> lock(g_mutex);
    g_format = f;
}

Order print(const uint32_t *spools, int count, int copies) { return count > 0 ? order(spools, count, copies) : Order::Failed; }
Order print_test() { return order(nullptr, 0, 1); }

Status status()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}

}  // namespace labels
