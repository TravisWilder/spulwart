#include "events.hpp"

#include <cstring>
#include <ctime>
#include <mutex>
#include <new>

#include "esp_heap_caps.h"
#include "esp_timer.h"

namespace events {
namespace {
std::mutex g_mutex;
core::events::Log *g_log = nullptr;
}  // namespace

void add(Kind kind, const With &w)
{
    core::events::Event e;
    e.kind = kind;
    e.spool = w.spool;
    e.slot = w.slot;
    e.value = w.value;
    e.printer = static_cast<uint8_t>(w.printer);
    e.rh = static_cast<int8_t>(w.rh);
    e.temp = static_cast<int16_t>(w.temp);
    strlcpy(e.text, w.text != nullptr ? w.text : "", sizeof(e.text));
    e.uptime_s = static_cast<uint32_t>(esp_timer_get_time() / 1000000);
    const time_t now = time(nullptr);
    e.time = now > 1700000000 ? static_cast<int64_t>(now) : 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_log == nullptr) {
        void *p = heap_caps_malloc(sizeof(core::events::Log), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p == nullptr) return;
        g_log = new (p) core::events::Log;
    }
    g_log->add(e);
}

std::vector<core::events::Event> list()
{
    std::vector<core::events::Event> out;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_log == nullptr) return out;
    out.reserve(g_log->size());
    for (size_t i = 0; i < g_log->size(); i++) out.push_back(g_log->newest(i));
    return out;
}

}  // namespace events
