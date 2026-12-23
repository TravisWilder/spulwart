#include "weblog.hpp"

#include <cstdarg>
#include <cstdio>
#include <new>

#include "core/logring.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace weblog {
namespace {

constexpr size_t kSize = 64 * 1024;

SemaphoreHandle_t g_lock = nullptr;
core::logring::Ring *g_ring = nullptr;
vprintf_like_t g_console = nullptr;
char g_text[core::logring::kMaxLine + 16];   // guarded by g_lock; not on the stack of the logging task

// Called by every task that logs. Never logs itself and never waits long: a line is rather
// lost here than a task held up. Interrupts do not get here (they use the ROM output).
int hook(const char *format, va_list args)
{
    if (!xPortInIsrContext() && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING &&
        xSemaphoreTake(g_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        va_list copy;
        va_copy(copy, args);
        const int n = vsnprintf(g_text, sizeof(g_text), format, copy);
        va_end(copy);
        if (n >= static_cast<int>(sizeof(g_text))) {
            g_ring->write(g_text, sizeof(g_text) - 1);
            g_ring->write("\n", 1);
        } else if (n > 0) {
            g_ring->write(g_text, n);
        }
        xSemaphoreGive(g_lock);
    }
    return g_console(format, args);
}

}  // namespace

void start()
{
    if (g_ring != nullptr) return;
    void *mem = heap_caps_malloc(kSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    void *ring = heap_caps_malloc(sizeof(core::logring::Ring), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    g_lock = xSemaphoreCreateMutex();
    if (mem == nullptr || ring == nullptr || g_lock == nullptr) return;   // then there is only the console
    g_ring = new (ring) core::logring::Ring(static_cast<char *>(mem), kSize);
    g_console = esp_log_set_vprintf(hook);
}

Part read(uint32_t since, size_t max)
{
    Part p;
    if (g_ring == nullptr) return p;
    p.text.reserve(max + core::logring::kMaxLine + 1);   // before the lock: no allocation while a task waits to log
    if (xSemaphoreTake(g_lock, pdMS_TO_TICKS(200)) != pdTRUE) return p;
    p.next = g_ring->read(since, p.text, max);
    p.first = g_ring->first();
    p.end = g_ring->next();
    xSemaphoreGive(g_lock);
    return p;
}

}  // namespace weblog
