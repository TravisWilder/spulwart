#include "plug.hpp"

#include <atomic>
#include <cstring>
#include <mutex>

#include "core/light.hpp"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "events.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "json_alloc.hpp"
#include "printer.hpp"
#include "settings.hpp"

namespace plug {
namespace {

const char *TAG = "plug";
namespace cp = core::plug;

constexpr int kTimeoutMs = 3000;
constexpr size_t kMaxAnswer = 8192;      // Gen1 /status about 1.5 KB
constexpr int64_t kPollUs = 10'000'000;
constexpr int64_t kRetryUs = 30'000'000; // not reachable
constexpr int64_t kSettleUs = 3'000'000; // after switching: the power reading takes a moment to be correct

enum class Want : uint8_t { None, On, Off, AutoOff };   // AutoOff: after the print

struct Plug {
    std::string host, password;
    uint32_t version = 0;      // increases with every change of the settings
    Info info;
    cp::Device device;
    cp::AutoOff after;
    Want want = Want::None;
    int64_t next_us = 0;
};

// Only for short accesses, never during a request. Lock order: this one first, then the state lock.
std::mutex g_mutex;
Plug g_plugs[state::kMaxPrinters];
std::atomic<TaskHandle_t> g_task{nullptr};

// Survives restart and update (but not a power loss) without writing to the flash.
struct RtcAfter {
    uint8_t state[state::kMaxPrinters];
    uint32_t check;
};
RTC_NOINIT_ATTR RtcAfter g_rtc_after;

uint32_t checksum(const RtcAfter &r)
{
    uint32_t h = 2166136261u ^ 0x504C5547u;   // FNV-1a, custom initial value
    for (uint8_t b : r.state) h = (h ^ b) * 16777619u;
    return h;
}

// Call with g_mutex held.
void keep_after()
{
    for (int i = 0; i < state::kMaxPrinters; i++) {
        g_plugs[i].info.after = g_plugs[i].after.state();
        g_rtc_after.state[i] = static_cast<uint8_t>(g_plugs[i].after.state());
    }
    g_rtc_after.check = checksum(g_rtc_after);
}

Block block_now(int printer)
{
    return state::read_printer(printer, [](const state::Printer &p) { return cp::off_block(view_of(p)); });
}

struct Access {
    std::string host, password;
    cp::Device device;
};

esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id != HTTP_EVENT_ON_DATA || esp_http_client_get_status_code(e->client) != 200) return ESP_OK;
    auto *out = static_cast<std::string *>(e->user_data);
    if (out->size() + e->data_len > kMaxAnswer) return ESP_FAIL;
    out->append(static_cast<const char *>(e->data), e->data_len);
    return ESP_OK;
}

// One request; returns "" or the error. On Shelly, switching also works over GET.
const char *request(const Access &a, const char *path, bool sign_in, std::string &out)
{
    const std::string url = "http://" + a.host + path;
    out.clear();
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.timeout_ms = kTimeoutMs;
    cfg.disable_auto_redirect = true;
    cfg.user_agent = "Spulwart";
    cfg.event_handler = on_http;
    cfg.user_data = &out;
    if (sign_in && !a.password.empty()) {
        cfg.username = "admin";   // Gen1: default; fixed from Gen2 on
        cfg.password = a.password.c_str();
        cfg.auth_type = a.device.api == cp::Api::Gen1 ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_DIGEST;
        cfg.max_authorization_retries = 1;
    }
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c == nullptr) return "plug_connect";
    const esp_err_t err = esp_http_client_perform(c);
    const int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (status == 401) return "plug_auth";
    if (err != ESP_OK) return "plug_connect";
    return status == 200 ? "" : "plug_answer";
}

const char *read_status(Access &a, cp::Reading &r)
{
    std::string text;
    JsonDocument doc(json_alloc());
    if (a.device.api == cp::Api::Unknown) {
        if (const char *e = request(a, "/shelly", false, text); e[0] != '\0') return e;
        JsonDocument f(json_alloc());
        for (const char *k : {"gen", "auth_en", "type", "auth"}) f[k] = true;
        if (deserializeJson(doc, text, DeserializationOption::Filter(f)) ||
            !cp::parse_device(doc.as<JsonObjectConst>(), a.device)) {
            return "plug_answer";
        }
    }
    if (a.device.auth && a.password.empty()) return "plug_auth";
    if (const char *e = request(a, cp::status_path(a.device.api), a.device.auth, text); e[0] != '\0') return e;
    JsonDocument f(json_alloc());
    cp::status_filter(a.device.api, f);
    if (deserializeJson(doc, text, DeserializationOption::Filter(f)) ||
        !cp::parse_status(a.device.api, doc.as<JsonObjectConst>(), r)) {
        return "plug_answer";
    }
    return "";
}

// One round for one printer: optionally switch, then read the state.
void serve(int i, Want want)
{
    Access a;
    uint32_t version;
    bool was_known, was_on;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const Plug &p = g_plugs[i];
        a = {p.host, p.password, p.device};
        version = p.version;
        was_known = p.info.known;
        was_on = p.info.on;
    }
    cp::Reading r;
    const char *switch_error = "";
    bool switched = false;
    // Read first: this checks reachability and model; after that, the block as of now applies.
    const char *error = read_status(a, r);
    if (want != Want::None && error[0] == '\0' && r.on != (want == Want::On)) {
        const bool on = want == Want::On;
        if (!on && block_now(i) != Block::None) {
            switch_error = "plug_blocked";
        } else {
            std::string answer;
            switched = request(a, cp::switch_path(a.device.api, on), a.device.auth, answer)[0] == '\0';
            if (!switched) switch_error = "plug_switch";
            vTaskDelay(pdMS_TO_TICKS(300));
            error = read_status(a, r);
        }
    }

    const int64_t now = esp_timer_get_time();
    const bool ok = error[0] == '\0';
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Plug &p = g_plugs[i];
        if (p.version != version) return;   // settings changed in the meantime: run again right away
        p.device = ok ? a.device : cp::Device{};   // detect again after an error (device replaced)
        p.info.known = ok;
        p.info.error = !ok ? error : switch_error;
        if (p.want == Want::None) p.info.busy = false;
        if (ok) {
            p.info.gen = a.device.api == cp::Api::Gen1 ? 1 : 2;
            p.info.on = r.on;
            p.info.watts = r.watts;
            p.info.fault = r.fault;
        }
        // Keep tracking the printer even without an answer from the plug, but don't switch anything then.
        const bool due = state::read_printer(i, [&](const state::Printer &pr) {
            return p.after.step(view_of(pr), !ok || r.on, now / 1000000);
        });
        p.next_us = now + (!ok ? kRetryUs : switched ? kSettleUs : kPollUs);
        if (due && ok && want == Want::None && p.want == Want::None) p.want = Want::AutoOff;   // right away, with a new check
        keep_after();
    }
    const bool changed = ok && was_known && was_on != r.on;
    if (switched || changed) {
        const bool on = ok ? r.on : want == Want::On;
        const char *by = !switched ? "extern" : want == Want::AutoOff ? "auto" : "";
        ESP_LOGI(TAG, "Printer %d: smart plug %s %s", i + 1, on ? "on" : "off", by);
        events::add(on ? events::Kind::PlugOn : events::Kind::PlugOff, {.printer = i, .text = by});
        printer::power_changed(i, on);
    }
}

// Stack in PSRAM: no NVS and no flash here.
void task(void *)
{
    for (;;) {
        int64_t next = esp_timer_get_time() + 60'000'000;
        for (int i = 0; i < state::kMaxPrinters; i++) {
            Want want;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                Plug &p = g_plugs[i];
                if (p.host.empty()) continue;
                want = p.want;
                if (want == Want::None && esp_timer_get_time() < p.next_us) {
                    next = std::min(next, p.next_us);
                    continue;
                }
                p.want = Want::None;
            }
            serve(i, want);
            std::lock_guard<std::mutex> lock(g_mutex);
            next = std::min(next, g_plugs[i].want != Want::None ? 0 : g_plugs[i].next_us);
        }
        const int64_t left_ms = (next - esp_timer_get_time()) / 1000;
        if (left_ms > 0) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(left_ms) + 1);
    }
}

// Starts the task with the first configured plug and wakes it.
void wake()
{
    static std::mutex once;
    std::lock_guard<std::mutex> lock(once);
    if (g_task == nullptr) {
        TaskHandle_t t = nullptr;
        if (xTaskCreatePinnedToCoreWithCaps(task, "plug", 6144, nullptr, 2, &t, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
            ESP_LOGE(TAG, "Task not started");
            return;
        }
        g_task = t;
        return;
    }
    xTaskNotifyGive(g_task.load());
}

std::string key(const char *name, int printer) { return settings::printer_key(name, printer); }

}  // namespace

bool valid_host(const std::string &h) { return h.empty() || core::light::valid_host(h.c_str()); }

void start()
{
    bool any = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const bool kept = g_rtc_after.check == checksum(g_rtc_after);
        for (int i = 0; i < state::kMaxPrinters; i++) {
            Plug &p = g_plugs[i];
            p.host = settings::get_str(key(settings::kPlugHost, i).c_str());
            if (!valid_host(p.host)) p.host.clear();
            p.info.configured = !p.host.empty();
            if (!p.info.configured) continue;
            any = true;
            p.password = settings::get_str(key(settings::kPlugPass, i).c_str());
            if (kept && g_rtc_after.state[i] <= static_cast<uint8_t>(After::WaitCool)) {
                p.after.restore(static_cast<After>(g_rtc_after.state[i]));
            }
        }
        keep_after();
    }
    if (any) wake();
}

std::string host(int printer)
{
    if (!state::valid_printer(printer)) return "";
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_plugs[printer].host;
}

bool password_set(int printer)
{
    if (!state::valid_printer(printer)) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    return !g_plugs[printer].password.empty();
}

void configure(int printer, const std::string &host, const std::string *password)
{
    if (!state::valid_printer(printer) || !valid_host(host)) return;
    const auto store = [&](const char *name, const std::string &v) {
        const std::string k = key(name, printer);
        if (v.empty()) settings::erase(k.c_str());
        else settings::set_str(k.c_str(), v);
    };
    // The password belongs to the plug: it is forgotten together with it.
    const std::string none;
    if (host.empty()) password = &none;
    store(settings::kPlugHost, host);
    if (password != nullptr) store(settings::kPlugPass, *password);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Plug &p = g_plugs[printer];
        if (p.host != host) p.after.disarm();
        p.host = host;
        if (password != nullptr) p.password = *password;
        p.version++;
        p.info = {};
        p.info.configured = !host.empty();
        p.device = {};
        p.want = Want::None;
        p.next_us = 0;
        keep_after();
    }
    if (!host.empty()) wake();
}

Info info(int printer)
{
    if (!state::valid_printer(printer)) return {};
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_plugs[printer].info;
}

Result turn(int printer, bool on, Block *block)
{
    if (block != nullptr) *block = Block::None;
    if (!state::valid_printer(printer) || host(printer).empty()) return Result::NotConfigured;
    if (!on) {
        const Block b = block_now(printer);
        if (block != nullptr) *block = b;
        if (b != Block::None) return Result::Blocked;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Plug &p = g_plugs[printer];
        p.want = on ? Want::On : Want::Off;
        p.info.busy = true;
        p.info.error = "";
    }
    wake();
    return Result::Sent;
}

bool after_print(int printer, bool on)
{
    if (!state::valid_printer(printer)) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    Plug &p = g_plugs[printer];
    if (!on) {
        p.after.disarm();
        if (p.want == Want::AutoOff) p.want = Want::None;
    } else {
        if (p.host.empty() || (p.info.known && !p.info.on)) return false;
        state::read_printer(printer, [&](const state::Printer &pr) { p.after.arm(view_of(pr)); });
    }
    keep_after();
    return true;
}

}  // namespace plug
