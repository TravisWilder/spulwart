#include "light.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "inventory.hpp"
#include "json_alloc.hpp"
#include "safemode.hpp"
#include "settings.hpp"

namespace light {
namespace {

const char *TAG = "light";
namespace cl = core::light;

constexpr int kTimeoutMs = 3000;
constexpr size_t kMaxAnswer = 16384;   // /json/si, a few KB with many segments

struct Cmd {
    enum class Kind : uint8_t { Probe, Show, Off } kind;
    cl::Range range = {};
    uint32_t rgb = 0;
};

std::mutex g_mutex;
Config g_config;
Status g_status;
std::atomic<bool> g_enabled{false};
std::atomic<QueueHandle_t> g_queue{nullptr};   // length 1: the latest one counts

void set_status(const char *error, bool lit, int leds = -1)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_status.error = error;
    g_status.lit = lit;
    if (leds >= 0) g_status.leds = leds;
}

// One request. body == nullptr: GET with the answer in out.
bool request(const char *path, const char *body, std::string *out)
{
    const std::string url = "http://" + config().host + path;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.timeout_ms = kTimeoutMs;
    cfg.disable_auto_redirect = true;
    cfg.user_agent = "Spulwart";
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c == nullptr) return false;
    const int len = body != nullptr ? static_cast<int>(strlen(body)) : 0;
    if (body != nullptr) {
        esp_http_client_set_method(c, HTTP_METHOD_POST);
        esp_http_client_set_header(c, "Content-Type", "application/json");
    }
    bool ok = esp_http_client_open(c, len) == ESP_OK && (len == 0 || esp_http_client_write(c, body, len) == len) &&
              esp_http_client_fetch_headers(c) >= 0 && esp_http_client_get_status_code(c) == 200;
    if (ok && out != nullptr) {
        char part[512];
        int n;
        while ((n = esp_http_client_read(c, part, sizeof(part))) > 0 && out->size() + n <= kMaxAnswer) out->append(part, n);
        ok = n == 0;
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return ok;
}

// Get the state; returns the error or nullptr.
const char *probe(cl::Before &b)
{
    std::string text;
    if (!request("/json/si", nullptr, &text)) return "light_connect";
    JsonDocument filter(json_alloc());
    filter["state"]["on"] = filter["state"]["bri"] = true;
    filter["state"]["seg"][0]["len"] = true;
    filter["info"]["leds"]["count"] = true;
    JsonDocument doc(json_alloc());
    if (deserializeJson(doc, text, DeserializationOption::Filter(filter)) || !cl::parse_state(doc.as<JsonObjectConst>(), b)) {
        return "light_answer";
    }
    return nullptr;
}

// Stack in PSRAM: no NVS and no flash here.
void task(void *)
{
    cl::Before before;
    bool lit = false;
    int64_t until = 0;
    char body[192];
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (lit) {
            const int64_t left = until - esp_timer_get_time();
            wait = left > 0 ? pdMS_TO_TICKS(left / 1000 + 1) : 0;
        }
        Cmd cmd;
        if (xQueueReceive(g_queue, &cmd, wait) != pdTRUE) cmd.kind = Cmd::Kind::Off;   // time is up
        if (cmd.kind == Cmd::Kind::Off) {
            if (!lit) continue;
            cl::restore_body(body, sizeof(body), before);
            const bool ok = request("/json/state", body, nullptr);
            lit = false;
            set_status(ok ? "" : "light_connect", false);
            continue;
        }
        // Read the state only while nothing is lit from here: otherwise our own light would be the "previous" one.
        if (!lit) {
            const char *err = probe(before);
            set_status(err != nullptr ? err : "", false, err != nullptr ? 0 : before.leds);
            if (err != nullptr) {
                ESP_LOGW(TAG, "WLED: %s", err);
                continue;
            }
        }
        if (cmd.kind != Cmd::Kind::Show) continue;
        if (cmd.range.count == 0 || cmd.range.first + cmd.range.count > before.leds) {
            set_status("light_range", lit);
            continue;
        }
        const Config c = config();
        cl::show_body(body, sizeof(body), cmd.range, before.leds, cmd.rgb, 1 + c.brightness * 254 / 100);
        lit = request("/json/state", body, nullptr) || lit;
        until = esp_timer_get_time() + int64_t{c.seconds} * 1000000;
        set_status(lit ? "" : "light_connect", lit);
    }
}

bool send(const Cmd &cmd)
{
    if (safemode::active()) return false;
    if (g_queue == nullptr) {
        static std::mutex once;
        std::lock_guard<std::mutex> lock(once);
        if (g_queue == nullptr) {
            QueueHandle_t q = xQueueCreate(1, sizeof(Cmd));
            if (q == nullptr) return false;
            g_queue = q;   // the task reads it right away
            if (xTaskCreatePinnedToCoreWithCaps(task, "light", 6144, nullptr, 3, nullptr, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
                g_queue = nullptr;
                vQueueDelete(q);
                return false;
            }
        }
    }
    return xQueueOverwrite(g_queue, &cmd) == pdPASS;
}

}  // namespace

bool valid(const Config &c)
{
    return (c.host.empty() || cl::valid_host(c.host.c_str())) && c.brightness >= 1 && c.brightness <= 100 && c.seconds >= 3 &&
           c.seconds <= 300;
}

void start()
{
    Config c;
    c.host = settings::get_str(settings::kLightHost);
    if (const int v = atoi(settings::get_str(settings::kLightBrightness).c_str()); v > 0) c.brightness = v;
    if (const int v = atoi(settings::get_str(settings::kLightSeconds).c_str()); v > 0) c.seconds = v;
    if (!valid(c)) c = {};
    g_enabled = !c.host.empty();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_config = c;
}

Config config()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_config;
}

void configure(const Config &c)
{
    if (enabled() && status().lit && c.host != config().host) {   // turn off at the old device first
        off();
        for (int i = 0; i < 40 && status().lit; i++) vTaskDelay(pdMS_TO_TICKS(100));
    }
    settings::set_str(settings::kLightHost, c.host);
    settings::set_str(settings::kLightBrightness, std::to_string(c.brightness));
    settings::set_str(settings::kLightSeconds, std::to_string(c.seconds));
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_config.host != c.host) g_status = {};
        g_config = c;
    }
    g_enabled = !c.host.empty();
    if (enabled()) send({.kind = Cmd::Kind::Probe});
}

bool enabled() { return g_enabled.load(); }

bool show(const cl::Range &r, Why why)
{
    if (!enabled() || r.count == 0) return false;
    return send({.kind = Cmd::Kind::Show, .range = r, .rgb = why == Why::Store ? 0x00FF00u : 0xFFFFFFu});
}

bool show_location(const char *name, uint16_t place, Why why)
{
    if (!enabled()) return false;
    cl::Range r;
    inv::read([&](const core::Inventory &i) {
        if (const core::Location *l = i.find_location(name)) r = cl::range_of(*l, place);
    });
    return show(r, why);
}

bool show_spool(uint32_t spool, Why why)
{
    if (!enabled()) return false;
    cl::Range r;
    inv::read([&](const core::Inventory &i) {
        const core::Spool *s = i.find(spool);
        const core::Location *l = s != nullptr ? i.find_location(s->location) : nullptr;
        if (l != nullptr) r = cl::range_of(*l, s->place, s->count);
    });
    return show(r, why);
}

void off()
{
    if (g_queue != nullptr) send({.kind = Cmd::Kind::Off});
}

Status status()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}

}  // namespace light
