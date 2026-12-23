// Time-lapse for plug.cpp: the clock runs twenty times faster, waits are shortened accordingly.
#pragma once
#ifdef __cplusplus
#include <chrono>
#include <cstdint>
#include "esp_attr.h"
#undef RTC_NOINIT_ATTR
#define RTC_NOINIT_ATTR   // does not exist on the PC
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
inline constexpr int kSpeed = 20;
inline int64_t fast_time()
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count() * kSpeed;
}
#define esp_timer_get_time fast_time
#undef ulTaskNotifyTake
#define ulTaskNotifyTake(clear, ticks) ulTaskGenericNotifyTake(0, (clear), (ticks) / kSpeed + 1)
#endif
