#include "safemode.hpp"

#include "core/crashloop.hpp"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "ota.hpp"

namespace cl = core::crashloop;

namespace safemode {
namespace {

const char *TAG = "safemode";
RTC_NOINIT_ATTR cl::Memory g_memory;

cl::Reset reset()
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return cl::Reset::PowerOn;
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
    case ESP_RST_CPU_LOCKUP: return cl::Reset::Crash;
    case ESP_RST_BROWNOUT:
    case ESP_RST_PWR_GLITCH: return cl::Reset::Brownout;
    default: return cl::Reset::Restart;
    }
}

}  // namespace

void start()
{
    cl::Start how = cl::boot(g_memory, reset());
    if (how == cl::Start::OtherSlot) {
        ESP_LOGE(TAG, "Safe mode crashes too, starting the other version");
        if (ota::start_other()) esp_restart();
        cl::no_other(g_memory);
        how = cl::Start::Safe;
    }
    g_active = how == cl::Start::Safe;
    if (active()) ESP_LOGE(TAG, "Several crashes in a row: safe mode, only network, web app, inventory and update");
    else if (g_memory.crashes > 0) ESP_LOGW(TAG, "%lu crashes in a row", static_cast<unsigned long>(g_memory.crashes));

    esp_timer_create_args_t args = {};
    args.callback = [](void *) { cl::settled(g_memory); };
    args.name = "settled";
    esp_timer_handle_t timer = nullptr;
    if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, uint64_t{cl::kSettledMs} * 1000);
}

}  // namespace safemode
