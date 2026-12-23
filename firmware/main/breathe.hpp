// A break for the idle task in long work, otherwise the watchdog restarts the device after 5 s.
// One tick is not enough: other tasks have waited as well and use it up (0.34.2: erasing the flash,
// 0.39.0: key derivation of the settings export).
#pragma once

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

constexpr int64_t kWorkUs = 200000;
constexpr int kBreakMs = 20;

inline bool breathe_due(int64_t rested) { return esp_timer_get_time() - rested >= kWorkUs; }

inline void breathe(int64_t &rested)
{
    if (!breathe_due(rested)) return;
    vTaskDelay(pdMS_TO_TICKS(kBreakMs));
    rested = esp_timer_get_time();
}
