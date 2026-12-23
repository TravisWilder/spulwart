// LVGL settings of the device; only the memory is larger (64-bit pointers on the PC).
#pragma once
#include "sdkconfig.h"
#undef CONFIG_LV_MEM_SIZE
#define CONFIG_LV_MEM_SIZE (512 * 1024)
