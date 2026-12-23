#include "diag.hpp"

#include <cstring>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "esp_freertos_hooks.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <algorithm>

namespace diag {
namespace {

const char *TAG = "diag";
constexpr uint32_t kStepBytes = 256;   // smaller drops only update the last entry

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
Mark g_marks[kMaxMarks];
size_t g_mark_count = 0;
Drop g_drops[kMaxDrops];
size_t g_drop_count = 0;
uint32_t g_seen_min = UINT32_MAX;   // last minimum seen
esp_timer_handle_t g_timer = nullptr;

constexpr uint32_t kOtaMagic = 0x5357'4f54;   // "SWOT"
struct RtcOta {
    uint32_t magic;
    Ota ota;
    uint32_t check;
};
RTC_NOINIT_ATTR RtcOta g_rtc_ota;

uint32_t checksum(const Ota &o)
{
    const auto *p = reinterpret_cast<const uint8_t *>(&o);
    uint32_t h = 2166136261u;   // FNV-1a
    for (size_t i = 0; i < sizeof(o); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void sample()
{
    const uint32_t min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    bool append = false;
    portENTER_CRITICAL(&g_lock);
    if (min < g_seen_min) {
        const uint32_t last = g_drop_count == 0 ? UINT32_MAX : g_drops[g_drop_count - 1].min;
        append = g_drop_count < kMaxDrops && (g_drop_count == 0 || last - min >= kStepBytes);
        g_seen_min = min;
        if (!append && g_drop_count > 0) {
            g_drops[g_drop_count - 1].min = min;   // the time stays that of the first drop in this step
        }
    }
    portEXIT_CRITICAL(&g_lock);
    if (!append) return;
    // Largest block outside the lock (walks the heap).
    const uint32_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    portENTER_CRITICAL(&g_lock);
    if (g_drop_count < kMaxDrops) g_drops[g_drop_count++] = {now_ms(), min, largest};
    portEXIT_CRITICAL(&g_lock);
}

#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
// CPU time: every 5 s the counters of all tasks, difference to the previous sample.
struct Prev {
    TaskHandle_t handle;
    configRUN_TIME_COUNTER_TYPE time;
};
Prev g_prev[kMaxTasks];
size_t g_prev_n = 0;
int64_t g_prev_us = 0;
Load g_load[kMaxTasks];
size_t g_load_n = 0;
uint32_t g_window_ms = 0;
TaskStatus_t *g_status = nullptr;   // in PSRAM, runs only in the esp_timer task
Prev *g_next = nullptr;
Load *g_work = nullptr;

void sample_load()
{
    if (g_status == nullptr) {
        g_status = static_cast<TaskStatus_t *>(heap_caps_calloc(kMaxTasks, sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM));
        g_next = static_cast<Prev *>(heap_caps_calloc(kMaxTasks, sizeof(Prev), MALLOC_CAP_SPIRAM));
        g_work = static_cast<Load *>(heap_caps_calloc(kMaxTasks, sizeof(Load), MALLOC_CAP_SPIRAM));
        if (g_status == nullptr || g_next == nullptr || g_work == nullptr) return;
    }
    const UBaseType_t n = uxTaskGetSystemState(g_status, kMaxTasks, nullptr);
    const int64_t now = esp_timer_get_time();
    const int64_t window = now - g_prev_us;
    size_t m = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        const TaskStatus_t &t = g_status[i];
        g_next[i] = {t.xHandle, t.ulRunTimeCounter};
        if (g_prev_us == 0 || window <= 0) continue;
        configRUN_TIME_COUNTER_TYPE before = t.ulRunTimeCounter;   // new task: do not count its whole counter
        for (size_t j = 0; j < g_prev_n; j++) {
            if (g_prev[j].handle == t.xHandle) {
                before = g_prev[j].time;
                break;
            }
        }
        const uint64_t delta = static_cast<configRUN_TIME_COUNTER_TYPE>(t.ulRunTimeCounter - before);
        Load &l = g_work[m++];
        strlcpy(l.name, t.pcTaskName, sizeof(l.name));
        l.pct_x10 = static_cast<uint16_t>(std::min<uint64_t>(delta * 1000 / static_cast<uint64_t>(window), 1000));
        l.stack_free = t.usStackHighWaterMark;   // ESP-IDF: in bytes
    }
    memcpy(g_prev, g_next, n * sizeof(Prev));
    g_prev_n = n;
    const bool have = g_prev_us != 0;
    g_prev_us = now;
    if (!have) return;
    std::sort(g_work, g_work + m, [](const Load &a, const Load &b) { return a.pct_x10 > b.pct_x10; });
    portENTER_CRITICAL(&g_lock);
    memcpy(g_load, g_work, m * sizeof(Load));
    g_load_n = m;
    g_window_ms = static_cast<uint32_t>(window / 1000);
    portEXIT_CRITICAL(&g_lock);
}
#endif

constexpr uint32_t kGapMs = 300;
int64_t g_idle_us[2] = {};      // only the idle task of the respective core writes
uint32_t g_longest[2] = {};
Gap g_gaps[kMaxGaps];
size_t g_gap_count = 0;         // total, the ring keeps the last kMaxGaps

bool on_idle()
{
    const int core = xPortGetCoreID();
    const int64_t now = esp_timer_get_time();
    const uint32_t ms = static_cast<uint32_t>((now - g_idle_us[core]) / 1000);
    g_idle_us[core] = now;
    if (ms > g_longest[core]) g_longest[core] = ms;
    if (ms >= kGapMs) {
        portENTER_CRITICAL(&g_lock);
        g_gaps[g_gap_count++ % kMaxGaps] = {static_cast<uint32_t>(now / 1000), ms, static_cast<uint8_t>(core)};
        portEXIT_CRITICAL(&g_lock);
    }
    return true;   // core may sleep until the next interrupt
}

void on_timer(void *)
{
    sample();
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    static unsigned ticks = 0;
    if (++ticks % 250 == 0) sample_load();   // every 5 s
#endif
}

}  // namespace

void start()
{
#if !CONFIG_SPULWART_DIAG
    return;   // marks then only go to the log
#endif
    sample();
    const esp_timer_create_args_t args = {
        .callback = on_timer,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "diag",
        .skip_unhandled_events = true,
    };
    if (esp_timer_create(&args, &g_timer) == ESP_OK) esp_timer_start_periodic(g_timer, 20 * 1000);
    for (int core = 0; core < 2; core++) {
        g_idle_us[core] = esp_timer_get_time();
        esp_register_freertos_idle_hook_for_cpu(on_idle, core);
    }
}

void mark(const char *name)
{
    sample();
    const uint32_t free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const uint32_t min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    const uint32_t t = now_ms();
    portENTER_CRITICAL(&g_lock);
    if (g_mark_count < kMaxMarks) g_marks[g_mark_count++] = {t, free, min, name};
    portEXIT_CRITICAL(&g_lock);
    ESP_LOGI(TAG, "%6lu ms %-14s internal free %6lu, minimum %6lu", static_cast<unsigned long>(t), name,
             static_cast<unsigned long>(free), static_cast<unsigned long>(min));
}

size_t marks(Mark *out, size_t cap)
{
    portENTER_CRITICAL(&g_lock);
    const size_t n = g_mark_count < cap ? g_mark_count : cap;
    memcpy(out, g_marks, n * sizeof(Mark));
    portEXIT_CRITICAL(&g_lock);
    return n;
}

size_t drops(Drop *out, size_t cap)
{
    portENTER_CRITICAL(&g_lock);
    const size_t n = g_drop_count < cap ? g_drop_count : cap;
    memcpy(out, g_drops, n * sizeof(Drop));
    portEXIT_CRITICAL(&g_lock);
    return n;
}

void gaps_reset()
{
    portENTER_CRITICAL(&g_lock);
    g_gap_count = 0;
    g_longest[0] = g_longest[1] = 0;
    portEXIT_CRITICAL(&g_lock);
}

size_t gaps(Gap *out, size_t cap, uint32_t (&longest_ms)[2])
{
    portENTER_CRITICAL(&g_lock);
    const size_t have = g_gap_count < kMaxGaps ? g_gap_count : kMaxGaps;
    const size_t n = have < cap ? have : cap;
    for (size_t i = 0; i < n; i++) out[i] = g_gaps[(g_gap_count - n + i) % kMaxGaps];
    for (int c = 0; c < 2; c++) longest_ms[c] = g_longest[c];
    portEXIT_CRITICAL(&g_lock);
    return n;
}

size_t load(Load *out, size_t cap, uint32_t &window_ms)
{
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    portENTER_CRITICAL(&g_lock);
    const size_t n = g_load_n < cap ? g_load_n : cap;
    memcpy(out, g_load, n * sizeof(Load));
    window_ms = g_window_ms;
    portEXIT_CRITICAL(&g_lock);
    return n;
#else
    window_ms = 0;
    return 0;
#endif
}

void set_ota(const Ota &o)
{
    g_rtc_ota.ota = o;
    g_rtc_ota.ota.result[sizeof(o.result) - 1] = '\0';
    g_rtc_ota.ota.version[sizeof(o.version) - 1] = '\0';
    g_rtc_ota.check = checksum(g_rtc_ota.ota);
    g_rtc_ota.magic = kOtaMagic;
}

bool last_ota(Ota &out)
{
    if (g_rtc_ota.magic != kOtaMagic || g_rtc_ota.check != checksum(g_rtc_ota.ota)) return false;
    out = g_rtc_ota.ota;
    return true;
}

}  // namespace diag
