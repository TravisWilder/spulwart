#include "scale.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#include "board.h"
#include "core/empty_weight.hpp"
#include "core/scale.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hx711.h"
#include "inventory.hpp"
#include "nvs.h"
#include "staging.hpp"
#include "state.hpp"
#include "events.hpp"

namespace scale {
namespace {

const char *TAG = "scale";
const char *kNs = "scale";
constexpr int64_t kTargetUs = 120LL * 1000000;   // how long after the scan the weight is captured
constexpr int64_t kLostUs = 2LL * 1000000;       // without a reading: not connected

struct Stored {
    int32_t zero_raw;
    float raw_per_g;
};

std::mutex g_mu;   // filter, calibration step and latest reading
core::scale::Filter g_filter;
core::scale::Reading g_last;
bool g_have_zero = false;
double g_cal_zero = 0;
std::atomic<bool> g_auto{true};
std::atomic<uint32_t> g_wanted{0};     // target spool without a scan (removed from the AMS)
std::atomic<uint32_t> g_here{0};       // target spool that is already on the scale (tag just linked)
std::atomic<uint16_t> g_rate_x10{0};   // measured readings per second × 10 (0 = unknown)

void publish_settings()
{
    bool calibrated, zero;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        calibrated = g_filter.calibration().valid();
        zero = g_have_zero;
    }
    const bool on = g_auto;
    state::update([&](state::Common &s) {
        s.scale.calibrated = calibrated;
        s.scale.cal_zero_set = zero;
        s.scale.auto_capture = on;
    });
}

void load()
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
    Stored st{};
    size_t len = sizeof(st);
    if (nvs_get_blob(h, "cal", &st, &len) == ESP_OK && len == sizeof(st)) {
        core::scale::Calibration c;
        c.zero_raw = st.zero_raw;
        c.raw_per_g = st.raw_per_g;
        if (c.valid()) g_filter.set_calibration(c);
    }
    uint8_t on = 1;
    if (nvs_get_u8(h, "auto", &on) == ESP_OK) g_auto = on != 0;
    nvs_close(h);
}

// Enter the measured gross weight: resets the consumption since the last weighing.
// empty_g: empty weight of a new, full spool determined along the way, otherwise 0.
bool apply_weight(uint32_t id, int32_t grams, int32_t &empty_g)
{
    empty_g = 0;
    if (grams <= 0 || grams > core::kMaxWeightG) return false;
    core::Spool s;
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *p = inv.find(id)) {
            s = *p;
            found = true;
            const int32_t e = core::empty::from_full(s, grams, core::empty::usual(inv, s));
            if (e != core::kUnknown) s.empty_g = empty_g = e;
        }
    });
    if (!found) return false;
    s.gross_g = grams;
    s.used_dg = 0;
    s.weigh_needed = false;
    return inv::update(s) == core::Result::Ok;
}

// Reads the HX711 (10 readings per second). Without a connected scale,
// DOUT stays high (pull-up) and no reading ever arrives: "not connected".
void task(void *)
{
    hx711_t dev{};
    if (hx711_init(&dev, BOARD_PIN_SCALE_SCK, BOARD_PIN_SCALE_DOUT) != ESP_OK) {
        ESP_LOGE(TAG, "HX711 not initialized");
        for (;;) vTaskDelay(portMAX_DELAY);   // stack in PSRAM: don't let the task delete itself
    }
    core::scale::AutoCapture capture;
    bool connected = false;
    bool first = true;
    int64_t last_data = 0;
    uint32_t seen_scans = state::read([](const state::Common &s) { return s.nfc.scans; });
    uint32_t target = 0;
    int64_t target_until = 0;
    bool captured = false;
    uint32_t capture_seq = 0, last_spool = 0;
    int32_t last_g = 0, last_empty = 0;
    int32_t shown_g = INT32_MIN;
    bool shown_stable = false;
    int64_t shown_us = 0;
    uint32_t shown_seq = 0, shown_target = 0;
    int64_t rate_start = 0;
    uint32_t rate_n = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        const int64_t now = esp_timer_get_time();
        int32_t raw = 0;
        if (hx711_read_raw(&dev, &raw) != ESP_OK) {
            if (connected && now - last_data > kLostUs) {
                connected = false;
                first = true;
                {
                    std::lock_guard<std::mutex> lock(g_mu);
                    g_filter.reset();
                    g_last = {};
                }
                state::update([](state::Common &s) {
                    s.scale.connected = false;
                    s.scale.stable = false;
                });
                g_rate_x10 = 0;
                rate_start = 0;
                rate_n = 0;
            }
            continue;
        }
        last_data = now;
        // Reading rate over 5 s: 10/s or 80/s depending on the module's RATE pin; at 80/s
        // the task reads at most ~50 values per second (polled every 20 ms).
        if (rate_start == 0) {
            rate_start = now;
            rate_n = 0;
        } else if (++rate_n, now - rate_start >= 5000000) {
            g_rate_x10 = static_cast<uint16_t>(rate_n * 10000000LL / (now - rate_start));
            rate_start = now;
            rate_n = 0;
        }
        if (first) {
            first = false;   // the first value after startup is unreliable
            continue;
        }
        connected = true;
        core::scale::Reading r;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            r = g_filter.add(raw);
            g_last = r;
        }

        // Target spool: the known tag scanned last (up to 2 min afterwards, longer while it stays on the reader).
        struct {
            uint32_t scans;
            bool present;
            char uid[24];
            core::ndef::Format fmt;
            uint32_t ndef_id;
        } n{};
        state::read([&](const state::Common &s) {
            n.scans = s.nfc.scans;
            n.present = s.nfc.present;
            strlcpy(n.uid, s.nfc.uid, sizeof(n.uid));
            n.fmt = s.nfc.tag.format;
            n.ndef_id = s.nfc.tag.spool_id;
            return 0;
        });
        if (n.scans != seen_scans) {
            seen_scans = n.scans;
            const uint32_t id = inv::spool_for_tag(n.uid, n.fmt == core::ndef::Format::Spulwart ? n.ndef_id : 0);
            if (id != 0) {
                target = id;
                target_until = now + kTargetUs;
                captured = false;
                capture.rearm();   // if the spool is already on the scale, it is captured now
            }
        }
        if (const uint32_t w = g_wanted.exchange(0); w != 0) {
            // Without rearm(): whatever is on the scale already is not this spool.
            target = w;
            target_until = now + kTargetUs;
            captured = false;
        }
        if (const uint32_t w = g_here.exchange(0); w != 0 && n.present) {
            target = w;
            target_until = now + kTargetUs;
            captured = false;
            capture.rearm();
        }
        if (target != 0 && n.present && !captured) target_until = now + kTargetUs;
        if (target != 0 && now > target_until) target = 0;

        int32_t grams = 0;
        if (capture.feed(r, grams) && target != 0 && g_auto) {
            if (int32_t empty_g; apply_weight(target, grams, empty_g)) {
                if (empty_g > 0) ESP_LOGI(TAG, "New full spool: empty weight %ld g", static_cast<long>(empty_g));
                last_empty = empty_g;
                ESP_LOGI(TAG, "Spool %u: %ld g saved", static_cast<unsigned>(target), static_cast<long>(grams));
                events::add(events::Kind::Weighed, {.spool = target, .value = grams});
                last_spool = target;
                last_g = grams;
                capture_seq++;
                captured = true;
                staging::touch(target);
            }
        }
        if (captured && r.calibrated && r.grams < core::scale::AutoCapture::kMinG) {
            target = 0;   // taken off: the next spool needs a new scan
            captured = false;
        }

        // Write the state only on a visible change (otherwise the display keeps rebuilding).
        const int32_t g_round = r.calibrated ? static_cast<int32_t>(std::lround(r.grams)) : 0;
        const bool changed = r.calibrated ? (g_round != shown_g || r.stable != shown_stable)
                                          : (now - shown_us > 500000);
        if (r.valid && (changed || capture_seq != shown_seq || target != shown_target || shown_g == INT32_MIN)) {
            shown_g = g_round;
            shown_stable = r.stable;
            shown_us = now;
            shown_seq = capture_seq;
            shown_target = target;
            state::update([&](state::Common &s) {
                s.scale.connected = true;
                s.scale.raw = static_cast<int32_t>(std::lround(r.raw));
                s.scale.calibrated = r.calibrated;
                s.scale.grams = r.grams;
                s.scale.stable = r.stable;
                s.scale.target = target;
                s.scale.capture_seq = capture_seq;
                s.scale.last_spool = last_spool;
                s.scale.last_g = last_g;
                s.scale.last_empty = last_empty;
            });
        }
    }
}

}  // namespace

float rate()
{
    return g_rate_x10 / 10.0f;
}

namespace {

bool save(const char *key, const void *data, size_t len)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = data != nullptr ? nvs_set_blob(h, key, data, len) : nvs_erase_key(h, key);
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}

}  // namespace

void start()
{
    load();
    publish_settings();
    xTaskCreatePinnedToCoreWithCaps(task, "scale", 6144, nullptr, 4, nullptr, 1, MALLOC_CAP_SPIRAM);
}

bool tare()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_filter.tare();
}

bool cal_zero()
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_last.valid) return false;
        g_cal_zero = g_last.raw;
        g_have_zero = true;
    }
    publish_settings();
    return true;
}

const char *cal_ref(float grams)
{
    core::scale::Calibration c;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_have_zero) return "no_zero";
        if (!g_last.valid) return "no_signal";
        if (!core::scale::calibrate(g_cal_zero, g_last.raw, grams, c)) return "implausible";
    }
    const Stored st{c.zero_raw, c.raw_per_g};
    if (!save("cal", &st, sizeof(st))) return "storage";
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_filter.set_calibration(c);
        g_have_zero = false;
    }
    ESP_LOGI(TAG, "calibrated");
    publish_settings();
    return nullptr;
}

void clear_calibration()
{
    save("cal", nullptr, 0);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_filter.set_calibration({});
        g_have_zero = false;
    }
    publish_settings();
}

void set_target(uint32_t spool) { g_wanted = spool; }
void set_target_here(uint32_t spool) { g_here = spool; }

void set_auto_capture(bool on)
{
    g_auto = on;
    const uint8_t v = on ? 1 : 0;
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "auto", v);
        nvs_commit(h);
        nvs_close(h);
    }
    publish_settings();
}

}  // namespace scale
