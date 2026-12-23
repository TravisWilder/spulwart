#include "scale.hpp"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "board.h"
#include "core/empty_weight.hpp"
#include "core/health.hpp"
#include "core/scale.hpp"
#include "core/weigh.hpp"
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
std::atomic<uint32_t> g_now{0};        // target spool chosen by hand, it is on the scale
std::atomic<uint32_t> g_saved{0};      // spool whose weight has just been saved (possibly by another task)
std::atomic<bool> g_drop_target{false};
std::atomic<int32_t> g_bag_g{0};
std::atomic<int32_t> g_margin_g{core::weigh::kMarginG};
std::atomic<uint16_t> g_rate_x10{0};   // measured readings per second × 10 (0 = unknown)

// The last weight saved, and the one that waits for an answer.
struct Book {
    uint32_t seq = 0;
    uint32_t spool = 0;
    int32_t grams = 0;        // saved
    int32_t measured_g = 0;   // on the scale, including a bag
    int32_t empty_g = 0;      // empty weight determined along the way, 0 = none
    int32_t rest_g = core::kUnknown;
    core::weigh::Before before;
    bool can_undo = false, undone = false, bag = false;
    uint32_t ask_seq = 0;
    uint32_t ask_spool = 0;   // 0 = no question
    int32_t ask_g = 0;
    core::weigh::Check ask;
};
std::mutex g_book_mu;   // taken before the locks of inventory, staging, events and state, never after them
Book g_book;

// Caller holds g_book_mu.
void publish_book()
{
    state::update([](state::Common &s) {
        s.scale.capture_seq = g_book.seq;
        s.scale.last_spool = g_book.spool;
        s.scale.last_g = g_book.grams;
        s.scale.last_empty = g_book.empty_g;
        s.scale.last_rest = g_book.rest_g;
        s.scale.last_before = g_book.before.rest_g;
        s.scale.last_bag = g_book.bag;
        s.scale.can_undo = g_book.can_undo;
        s.scale.undone = g_book.undone;
        s.scale.ask = g_book.ask_spool != 0 ? static_cast<uint8_t>(g_book.ask.doubt) : 0;
        s.scale.ask_seq = g_book.ask_seq;
        s.scale.ask_spool = g_book.ask_spool;
        s.scale.ask_g = g_book.ask_g;
        s.scale.ask_expected = g_book.ask.expected_g;
    });
}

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
        s.scale.bag_g = g_bag_g;
        s.scale.margin_g = g_margin_g;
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
    int32_t v = 0;
    if (nvs_get_i32(h, "bag", &v) == ESP_OK) g_bag_g = v;
    if (nvs_get_i32(h, "margin", &v) == ESP_OK) g_margin_g = v;
    nvs_close(h);
}

bool find(uint32_t id, core::Spool &out, int32_t &usual_g)
{
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *p = inv.find(id)) {
            out = *p;
            usual_g = core::empty::usual(inv, out);
            found = true;
        }
    });
    return found;
}

// Enter a gross weight: resets the consumption since the last weighing. s = the spool as it was
// before. A new, full spool also gets its empty weight. Caller holds g_book_mu.
bool enter(core::Spool &s, int32_t usual_g, int32_t grams, int32_t measured_g, bool bag)
{
    if (grams <= 0 || grams > core::kMaxWeightG) return false;
    const core::weigh::Before before = core::weigh::before(s);
    const int32_t e = core::empty::from_full(s, grams, usual_g);
    if (e != core::kUnknown) s.empty_g = e;
    s.gross_g = grams;
    s.used_dg = 0;
    s.weigh_needed = false;
    if (inv::update(s) != core::Result::Ok) return false;
    g_book.seq++;
    g_book.spool = s.id;
    g_book.grams = grams;
    g_book.measured_g = measured_g;
    g_book.empty_g = e != core::kUnknown ? e : 0;
    g_book.rest_g = s.remaining_g();
    g_book.before = before;
    g_book.can_undo = true;
    g_book.undone = false;
    g_book.bag = bag;
    g_book.ask_spool = 0;
    if (g_book.empty_g > 0) ESP_LOGI(TAG, "New full spool: empty weight %ld g", static_cast<long>(e));
    ESP_LOGI(TAG, "Spool %u: %ld g saved%s", static_cast<unsigned>(s.id), static_cast<long>(grams), bag ? " (without the bag)" : "");
    events::add(events::Kind::Weighed, {.spool = s.id, .value = grams});
    staging::touch(s.id);
    g_saved = s.id;
    publish_book();
    return true;
}

// Steady weight of the target spool: save it, or ask if it does not fit.
void weighed(uint32_t id, int32_t grams)
{
    core::Spool s;
    int32_t usual_g = core::kUnknown;
    std::lock_guard<std::mutex> lock(g_book_mu);
    if (!find(id, s, usual_g)) return;
    // Scanned again while it is still on the scale: already saved, and undo keeps leading to the weight before.
    if (g_book.can_undo && g_book.spool == id && s.gross_g == g_book.grams && s.used_dg == 0 &&
        std::abs(grams - g_book.measured_g) <= 3) {
        g_book.seq++;
        g_book.ask_spool = 0;
        g_saved = id;
        staging::touch(id);
        publish_book();
        return;
    }
    const core::weigh::Check c = core::weigh::check(s, grams, usual_g, g_margin_g);
    if (c.doubt == core::weigh::Doubt::None) {
        enter(s, usual_g, grams, grams, false);
        return;
    }
    g_book.ask = c;
    g_book.ask_spool = id;
    g_book.ask_g = grams;
    g_book.ask_seq++;
    ESP_LOGI(TAG, "Spool %u: %ld g not saved, %s (%ld g expected)", static_cast<unsigned>(id), static_cast<long>(grams),
             c.doubt == core::weigh::Doubt::Light ? "too light" : "too heavy", static_cast<long>(c.expected_g));
    staging::touch(id);
    publish_book();
}

void drop_question()
{
    std::lock_guard<std::mutex> lock(g_book_mu);
    if (g_book.ask_spool == 0) return;
    g_book.ask_spool = 0;
    publish_book();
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
    core::health::ScaleWatch watch;
    core::health::Finding shown_finding = core::health::Finding::None;
    bool connected = false;
    bool first = true;
    int64_t last_data = 0;
    uint32_t seen_scans = state::read([](const state::Common &s) { return s.nfc.scans; });
    uint32_t target = 0;
    int64_t target_until = 0;
    bool captured = false;
    int32_t shown_g = INT32_MIN;
    bool shown_stable = false;
    int64_t shown_us = 0;
    uint32_t shown_target = 0;
    int64_t rate_start = 0;
    uint32_t rate_n = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        const int64_t now = esp_timer_get_time();
        const auto now_s = static_cast<uint32_t>(now / 1000000);
        if (const core::health::Finding f = watch.finding(now_s); f != shown_finding) {
            shown_finding = f;
            if (f != core::health::Finding::None) ESP_LOGW(TAG, "Self-diagnosis: finding %u", static_cast<unsigned>(f));
            state::update([f](state::Common &s) { s.scale.finding = static_cast<uint8_t>(f); });
        }
        int32_t raw = 0;
        if (hx711_read_raw(&dev, &raw) != ESP_OK) {
            if (connected && now - last_data > kLostUs) {
                connected = false;
                watch.lost(now_s);
                drop_question();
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
        watch.feed(r, now_s);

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
        if (const uint32_t w = g_now.exchange(0); w != 0) {
            target = w;
            target_until = now + kTargetUs;
            captured = false;
            capture.rearm();
        }
        if (g_drop_target.exchange(false)) target = 0;
        if (target != 0 && n.present && !captured) target_until = now + kTargetUs;
        if (target != 0 && now > target_until) target = 0;

        int32_t grams = 0;
        if (capture.feed(r, grams) && target != 0 && g_auto) weighed(target, grams);
        if (const uint32_t w = g_saved.exchange(0); w != 0 && w == target) captured = true;
        if (captured && r.calibrated && r.grams < core::scale::AutoCapture::kMinG) {
            target = 0;   // taken off: the next spool needs a new scan
            captured = false;
        }
        // Taken off without an answer: the target stays, so that it can be put on again (unpacked, straightened).
        if (r.calibrated && r.grams < core::scale::AutoCapture::kMinG) drop_question();

        // Write the state only on a visible change (otherwise the display keeps rebuilding).
        const int32_t g_round = r.calibrated ? static_cast<int32_t>(std::lround(r.grams)) : 0;
        const bool changed = r.calibrated ? (g_round != shown_g || r.stable != shown_stable)
                                          : (now - shown_us > 500000);
        if (r.valid && (changed || target != shown_target || shown_g == INT32_MIN)) {
            shown_g = g_round;
            shown_stable = r.stable;
            shown_us = now;
            shown_target = target;
            state::update([&](state::Common &s) {
                s.scale.connected = true;
                s.scale.raw = static_cast<int32_t>(std::lround(r.raw));
                s.scale.calibrated = r.calibrated;
                s.scale.grams = r.grams;
                s.scale.stable = r.stable;
                s.scale.target = target;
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
    xTaskCreatePinnedToCoreWithCaps(task, "scale", 8192, nullptr, 4, nullptr, 1, MALLOC_CAP_SPIRAM);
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
void weigh_now(uint32_t spool) { g_now = spool; }

bool answer(Answer a)
{
    std::lock_guard<std::mutex> lock(g_book_mu);
    const uint32_t id = g_book.ask_spool;
    if (id == 0) return false;
    if (a == Answer::Drop || a == Answer::Other) {
        g_book.ask_spool = 0;
        if (a == Answer::Other) g_drop_target = true;
        publish_book();
        return true;
    }
    const int32_t bag = a == Answer::Bag ? g_bag_g.load() : 0;
    core::Spool s;
    int32_t usual_g = core::kUnknown;
    if ((a == Answer::Bag && bag <= 0) || !find(id, s, usual_g)) return false;
    return enter(s, usual_g, g_book.ask_g - bag, g_book.ask_g, bag > 0);
}

bool undo()
{
    std::lock_guard<std::mutex> lock(g_book_mu);
    core::Spool s;
    int32_t usual_g = core::kUnknown;
    if (!g_book.can_undo) return false;
    const bool ok = find(g_book.spool, s, usual_g) && core::weigh::undo(s, g_book.before, g_book.grams) &&
                    inv::update(s, true) == core::Result::Ok;
    if (ok) {
        g_book.undone = true;
        ESP_LOGI(TAG, "Spool %u: weight taken back", static_cast<unsigned>(g_book.spool));
        events::add(events::Kind::WeighUndone, {.spool = g_book.spool});
    }
    g_book.can_undo = false;   // also if it was changed elsewhere: there is nothing left to take back
    publish_book();
    return ok;
}

bool in_bag()
{
    std::lock_guard<std::mutex> lock(g_book_mu);
    const int32_t bag = g_bag_g;
    core::Spool s;
    int32_t usual_g = core::kUnknown;
    if (!g_book.can_undo || g_book.bag || bag <= 0 || !find(g_book.spool, s, usual_g) ||
        !core::weigh::undo(s, g_book.before, g_book.grams)) {
        return false;
    }
    return enter(s, usual_g, g_book.measured_g - bag, g_book.measured_g, true);
}

bool set_options(int32_t bag_g, int32_t margin_g)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_i32(h, "bag", bag_g) == ESP_OK && nvs_set_i32(h, "margin", margin_g) == ESP_OK &&
                    nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (!ok) return false;
    g_bag_g = bag_g;
    g_margin_g = margin_g;
    publish_settings();
    return true;
}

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
