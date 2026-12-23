#include "crash.hpp"

#include <cstring>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_log.h"
#include "esp_private/cache_utils.h"
#include "esp_private/panic_internal.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "events.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xtensa_context.h"

extern bool g_twdt_isr;   // esp_system/task_wdt: abort was triggered by the task watchdog

namespace crash {
namespace {

const char *TAG = "crash";
constexpr uint32_t kMagic = 0x5357'4352;   // "SWCR"

struct Rtc {
    uint32_t magic;
    Info info;
    uint32_t check;
};
RTC_NOINIT_ATTR Rtc g_rtc;
Info g_last;
bool g_have = false;

uint32_t checksum(const Info &i)
{
    const auto *p = reinterpret_cast<const uint8_t *>(&i);
    uint32_t h = 2166136261u;   // FNV-1a
    for (size_t k = 0; k < sizeof(i); k++) h = (h ^ p[k]) * 16777619u;
    return h;
}

// Appends text to i.reason while there is space (callback of the task watchdog report).
void append_reason(void *to, const char *text)
{
    strlcat(static_cast<char *>(to), text, sizeof(Info::reason));
}

// For abort() and the task watchdog the exception frame holds no cause; panic_info_t then reports
// "IllegalInstruction" (cause 0). Only the abort flag tells the real reason.
void reason_of(const panic_info_t *p, char (&out)[sizeof(Info::reason)])
{
    if (!g_panic_abort) {
        strlcpy(out, p->reason != nullptr ? p->reason : "unknown", sizeof(out));
        return;
    }
    if (g_panic_abort_details != nullptr || !g_twdt_isr) {
        strlcpy(out, g_panic_abort_details != nullptr ? g_panic_abort_details : "abort", sizeof(out));
        return;
    }
    strlcpy(out, "Task watchdog:", sizeof(out));
    bool first = true;
    struct Ctx { char *out; bool *first; } ctx = {out, &first};
    esp_task_wdt_print_triggered_tasks(
        [](void *c, const char *text) {
            const auto *x = static_cast<Ctx *>(c);
            if (*x->first) {   // the first call is the heading
                *x->first = false;
                return;
            }
            append_reason(x->out, strcmp(text, "\n - ") == 0 ? " " : text);
        },
        &ctx, nullptr);
}

// Runs during a panic: no heap, no locks, no output.
void record(const panic_info_t *p)
{
    g_rtc.magic = 0;
    Info &i = g_rtc.info;
    memset(&i, 0, sizeof(i));
    reason_of(p, i.reason);
    strlcpy(i.version, esp_app_get_description()->version, sizeof(i.version));
    i.uptime_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    i.core = p->core;
    for (int c = 0; c < 2; c++) {
        if (TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(c)) strlcpy(i.task[c], pcTaskGetName(t), sizeof(i.task[c]));
    }
    if (const auto *f = static_cast<const XtExcFrame *>(p->frame)) {
        esp_backtrace_frame_t bt = {};
        bt.pc = static_cast<uint32_t>(f->pc);
        bt.sp = static_cast<uint32_t>(f->a1);
        bt.next_pc = static_cast<uint32_t>(f->a0);
        bt.exc_frame = f;
        i.pc[i.count++] = esp_cpu_process_stack_pc(bt.pc);
        while (i.count < sizeof(i.pc) / sizeof(i.pc[0]) && bt.next_pc != 0 && esp_backtrace_get_next_frame(&bt)) {
            i.pc[i.count++] = esp_cpu_process_stack_pc(bt.pc);
        }
    }
    g_rtc.check = checksum(i);
    g_rtc.magic = kMagic;
}

}  // namespace

void start()
{
    const bool valid = g_rtc.magic == kMagic && g_rtc.check == checksum(g_rtc.info);
    g_rtc.magic = 0;
    const esp_reset_reason_t r = esp_reset_reason();
    if (!valid || r == ESP_RST_POWERON || r == ESP_RST_SW) return;
    g_last = g_rtc.info;
    g_have = true;
    const char *task = g_last.task[g_last.core == 1 ? 1 : 0];
    events::add(events::Kind::Crash, {.value = static_cast<int32_t>(g_last.uptime_ms / 1000), .text = task});
    ESP_LOGE(TAG, "Crash of %s after %lu s: %s, core %ld, tasks %s / %s", g_last.version,
             static_cast<unsigned long>(g_last.uptime_ms / 1000), g_last.reason, static_cast<long>(g_last.core), g_last.task[0],
             g_last.task[1]);
}

bool last(Info &out)
{
    if (g_have) out = g_last;
    return g_have;
}

}  // namespace crash

extern "C" void __real_esp_panic_handler(panic_info_t *info);
extern "C" void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    if (spi_flash_cache_enabled()) crash::record(info);   // otherwise the code there would not be readable
    __real_esp_panic_handler(info);
}
