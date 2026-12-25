#include "plug.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "autodry.hpp"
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
#include "net.hpp"
#include "printer.hpp"
#include "safemode.hpp"
#include "settings.hpp"

namespace plug {
namespace {

const char *TAG = "plug";
namespace cp = core::plug;

constexpr int kTimeoutMs = 3000;
constexpr int kNetWaitS = 60;            // after the start: that long for the Wi-Fi before the first question
constexpr size_t kMaxAnswer = 8192;      // Gen1 /status about 1.5 KB
constexpr int64_t kPollUs = 10'000'000;
constexpr int64_t kRetryUs = 15'000'000; // not reachable
// Over Wi-Fi a connection fails now and then for some seconds (seen on 2026-12-24: 7 to 10 s, both plugs
// at once). Only so many failures in a row count as "not reachable", until then the last state stands.
constexpr int kTries = 4;
constexpr int64_t kAgainUs = 3'000'000;  // … with this pause between them
constexpr const char *kNoAnswer = "plug_connect";
constexpr int64_t kSettleUs = 3'000'000; // after switching: the power reading takes a moment to be correct

enum class Want : uint8_t { None, On, Off, AutoOff };   // AutoOff: after the print

struct Plug {
    int printer = -1, unit = kPrinterPlug;   // whom it supplies; printer -1 = free (AMS HT only)
    std::string host, password;
    uint32_t version = 0;      // increases with every change of the settings
    Info info;
    cp::Device device;
    cp::AutoOff after;
    Want want = Want::None;
    const char *by = "";       // who wants it (constant text)
    int64_t next_us = 0;
    int missed = 0;            // polls without an answer in a row, up to kTries
};

// Only for short accesses, never during a request. Lock order: this one first, then the state lock.
std::mutex g_mutex;
constexpr int kPlugs = state::kMaxPrinters + kMaxUnitPlugs;   // first those of the printers
Plug g_plugs[kPlugs];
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

// Index of a plug, -1 = none. Call with g_mutex held.
int find(int printer, int unit)
{
    if (!state::valid_printer(printer)) return -1;
    if (unit == kPrinterPlug) return printer;
    for (int i = state::kMaxPrinters; i < kPlugs; i++) {
        if (g_plugs[i].printer == printer && g_plugs[i].unit == unit) return i;
    }
    return -1;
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
    if (c == nullptr) return kNoAnswer;
    const esp_err_t err = esp_http_client_perform(c);
    const int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (status == 401) return "plug_auth";
    if (err != ESP_OK) return kNoAnswer;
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

// One round for one plug: optionally switch, then read the state.
void serve(int i, Want want, const char *by)
{
    Access a;
    int printer, unit;
    uint32_t version;
    bool was_known, was_on;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const Plug &p = g_plugs[i];
        a = {p.host, p.password, p.device};
        version = p.version;
        printer = i < state::kMaxPrinters ? i : p.printer;
        unit = p.unit;
        was_known = p.info.known;
        was_on = p.info.on;
    }
    cp::Reading r;
    const char *switch_error = "";
    bool switched = false;
    // Read first: this checks reachability and model; after that, the block as of now applies.
    const auto read = [&]() {
        const char *e = read_status(a, r);
        // Somebody is waiting for the switching: try again right away instead of dropping the command.
        return want != Want::None && strcmp(e, kNoAnswer) == 0 ? read_status(a, r) : e;
    };
    const char *error = read();
    if (want != Want::None && error[0] == '\0' && r.on != (want == Want::On)) {
        const bool on = want == Want::On;
        if (!on && plug::block(printer, unit) != Block::None) {
            switch_error = "plug_blocked";
        } else {
            std::string answer;
            switched = request(a, cp::switch_path(a.device.api, on), a.device.auth, answer)[0] == '\0';
            if (!switched) switch_error = "plug_switch";
            vTaskDelay(pdMS_TO_TICKS(300));
            error = read();
        }
    }

    const int64_t now = esp_timer_get_time();
    const bool ok = error[0] == '\0';
    // Before the lock: autodry calls plug::info and plug::turn with its own lock held.
    const bool dry_more = unit == kPrinterPlug && autodry::info(printer).more;
    bool lost = false, back = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Plug &p = g_plugs[i];
        if (p.version != version) return;   // settings changed in the meantime: run again right away
        const int before = p.missed;
        // Any other error than silence, or silence while switching, counts at once.
        p.missed = ok ? 0 : want != Want::None || strcmp(error, kNoAnswer) != 0 ? kTries : std::min(before + 1, kTries);
        const bool wait = !ok && p.missed < kTries;
        lost = p.missed == kTries && before < kTries;
        back = ok && before == kTries;
        if (!wait) {
            p.device = ok ? a.device : cp::Device{};   // detect again after an error (device replaced)
            p.info.known = ok;
            p.info.error = !ok ? error : switch_error;
        }
        if (p.want == Want::None) p.info.busy = false;
        if (ok) {
            p.info.gen = a.device.api == cp::Api::Gen1 ? 1 : 2;
            p.info.on = r.on;
            p.info.watts = r.watts;
            p.info.fault = r.fault;
        }
        // Keep tracking the printer even without an answer from the plug, but don't switch anything then.
        const bool due = unit == kPrinterPlug && state::read_printer(printer, [&](const state::Printer &pr) {
            cp::View v = view_of(pr);
            v.dry_more = dry_more;
            return p.after.step(v, !ok || r.on, now / 1000000);
        });
        p.next_us = now + (wait ? kAgainUs : !ok ? kRetryUs : switched ? kSettleUs : kPollUs);
        if (due && ok && want == Want::None && p.want == Want::None) p.want = Want::AutoOff;   // right away, with a new check
        keep_after();
    }
    if (lost) ESP_LOGW(TAG, "Printer %d, AMS %d: smart plug: %s", printer + 1, unit, error);
    if (back) ESP_LOGI(TAG, "Printer %d, AMS %d: smart plug answers again", printer + 1, unit);
    const bool changed = ok && was_known && was_on != r.on;
    if (switched || changed) {
        const bool on = ok ? r.on : want == Want::On;
        if (!switched) by = "extern";
        else if (want == Want::AutoOff) by = "auto";
        ESP_LOGI(TAG, "Printer %d, AMS %d: smart plug %s %s", printer + 1, unit, on ? "on" : "off", by);
        events::add(on ? events::Kind::PlugOn : events::Kind::PlugOff,
                    {.value = unit == kPrinterPlug ? 0 : unit, .printer = printer, .text = by});
        if (unit == kPrinterPlug) printer::power_changed(printer, on);
    }
    // An AMS HT is of no use without its printer (decided by the user, 0.37.3): when the printer's plug is
    // switched off from here, by hand or by itself, the plugs of its AMS HT follow, whoever switched
    // them on. Not when the printer was switched off elsewhere: the reason is unknown then. The
    // printer's plug only goes off while nothing dries, so nothing is cut short.
    if (switched && unit == kPrinterPlug && ok && !r.on) {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (int k = state::kMaxPrinters; k < kPlugs; k++) {
            Plug &u = g_plugs[k];
            if (u.host.empty() || u.printer != printer || (u.info.known && !u.info.on)) continue;
            u.want = Want::Off;
            u.by = "printer";
            u.info.busy = true;
            u.info.error = "";
        }
    }
}

// Stack in PSRAM: no NVS and no flash here.
void task(void *)
{
    // Without a network every plug would count as not reachable although nobody has asked it yet, and the next try
    // would only follow half a minute later.
    for (int i = 0; i < kNetWaitS * 10 && !net::connected(); i++) vTaskDelay(pdMS_TO_TICKS(100));
    for (;;) {
        int64_t next = esp_timer_get_time() + 60'000'000;
        for (int i = 0; i < kPlugs; i++) {
            Want want;
            const char *by;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                Plug &p = g_plugs[i];
                if (p.host.empty()) continue;
                want = p.want;
                by = p.by;
                if (want == Want::None && esp_timer_get_time() < p.next_us) {
                    next = std::min(next, p.next_us);
                    continue;
                }
                p.want = Want::None;
                p.by = "";
            }
            serve(i, want, by);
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
    if (safemode::active()) return;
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

// Names of the two settings of a plug.
std::string host_key(int i)
{
    return i < state::kMaxPrinters ? settings::printer_key(settings::kPlugHost, i)
                                   : settings::kUnitPlug + std::to_string(i - state::kMaxPrinters + 1);
}
std::string pass_key(int i)
{
    return i < state::kMaxPrinters ? settings::printer_key(settings::kPlugPass, i)
                                   : settings::kUnitPlugPass + std::to_string(i - state::kMaxPrinters + 1);
}

}  // namespace

bool valid_host(const std::string &h) { return h.empty() || core::light::valid_host(h.c_str()); }

void start()
{
    bool any = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const bool kept = g_rtc_after.check == checksum(g_rtc_after);
        for (int i = 0; i < kPlugs; i++) {
            Plug &p = g_plugs[i];
            p.host = settings::get_str(host_key(i).c_str());
            if (i >= state::kMaxPrinters && !p.host.empty()) {
                int printer = -1, unit = -1, n = 0;
                const bool ok = sscanf(p.host.c_str(), "%d:%d:%n", &printer, &unit, &n) == 2 && n > 0 &&
                                state::valid_printer(printer) && unit >= 0;
                p.host = ok ? p.host.substr(n) : "";
                p.printer = p.host.empty() ? -1 : printer;
                p.unit = p.host.empty() ? kPrinterPlug : unit;
            }
            if (!valid_host(p.host)) p.host.clear();
            p.info.configured = !p.host.empty();
            if (!p.info.configured) continue;
            any = true;
            p.password = settings::get_str(pass_key(i).c_str());
            if (i < state::kMaxPrinters && kept && g_rtc_after.state[i] <= static_cast<uint8_t>(After::WaitCool)) {
                p.after.restore(static_cast<After>(g_rtc_after.state[i]));
            }
        }
        keep_after();
    }
    if (any) wake();
}

std::string host(int printer, int unit)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    const int i = find(printer, unit);
    return i < 0 ? "" : g_plugs[i].host;
}

bool password_set(int printer, int unit)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    const int i = find(printer, unit);
    return i >= 0 && !g_plugs[i].password.empty();
}

bool configure(int printer, const std::string &host, const std::string *password, int unit)
{
    if (!state::valid_printer(printer) || !valid_host(host)) return false;
    int i;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        i = find(printer, unit);
        for (int k = state::kMaxPrinters; k < kPlugs && i < 0 && !host.empty(); k++) {
            if (g_plugs[k].printer < 0) i = k;
        }
        if (i >= state::kMaxPrinters && !host.empty()) g_plugs[i].printer = printer, g_plugs[i].unit = unit;   // taken
    }
    if (i < 0) return host.empty();
    const auto store = [&](const std::string &k, const std::string &v) {
        if (v.empty()) settings::erase(k.c_str());
        else settings::set_str(k.c_str(), v);
    };
    // The password belongs to the plug: it is forgotten together with it.
    const std::string none;
    if (host.empty()) password = &none;
    const bool extra = i >= state::kMaxPrinters;
    store(host_key(i), extra && !host.empty() ? std::to_string(printer) + ":" + std::to_string(unit) + ":" + host : host);
    if (password != nullptr) store(pass_key(i), *password);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Plug &p = g_plugs[i];
        if (p.host != host) p.after.disarm();
        p.host = host;
        if (password != nullptr) p.password = *password;
        p.version++;
        p.info = {};
        p.info.configured = !host.empty();
        p.device = {};
        p.want = Want::None;
        p.next_us = 0;
        p.missed = kTries - 1;   // just entered: say at once if nobody answers at this address
        if (extra && host.empty()) p.printer = -1, p.unit = kPrinterPlug;
        keep_after();
    }
    if (!host.empty()) wake();
    return true;
}

void forget_printer(int printer)
{
    configure(printer, "", nullptr);
    for (int i = state::kMaxPrinters; i < kPlugs; i++) {
        int unit;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_plugs[i].printer != printer) continue;
            unit = g_plugs[i].unit;
        }
        configure(printer, "", nullptr, unit);
    }
}

Block block(int printer, int unit)
{
    return state::read_printer(printer, [unit](const state::Printer &p) {
        if (unit == kPrinterPlug) return cp::off_block(view_of(p));
        for (int i = 0; i < p.unit_count && p.link == state::PrinterLink::Online; i++) {
            if (p.units[i].id == unit && p.units[i].dry_min > 0) return Block::Drying;
        }
        return Block::None;
    });
}

std::vector<int> units(int printer)
{
    std::vector<int> out;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (int i = state::kMaxPrinters; i < kPlugs; i++) {
        if (g_plugs[i].printer == printer) out.push_back(g_plugs[i].unit);
    }
    std::sort(out.begin(), out.end());
    return out;
}

Info info(int printer, int unit)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    const int i = find(printer, unit);
    return i < 0 ? Info{} : g_plugs[i].info;
}

bool cut_off(int printer)
{
    const Info i = info(printer);
    return i.configured && i.known && !i.on;
}

bool asking(int printer)
{
    const Info i = info(printer);
    return i.configured && !i.known && i.error[0] == '\0';
}

Result turn(int printer, bool on, Block *block, int unit, const char *by)
{
    if (block != nullptr) *block = Block::None;
    if (host(printer, unit).empty()) return Result::NotConfigured;
    if (safemode::active()) return Result::SafeMode;
    if (!on) {
        const Block b = plug::block(printer, unit);
        if (block != nullptr) *block = b;
        if (b != Block::None) return Result::Blocked;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const int i = find(printer, unit);
        if (i < 0) return Result::NotConfigured;
        Plug &p = g_plugs[i];
        p.want = on ? Want::On : Want::Off;
        p.by = by;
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
