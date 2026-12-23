// Attributes for LVGL (CONFIG_LV_ATTRIBUTE_CUSTOM_INCLUDE).
// The built-in LVGL memory pool (CONFIG_LV_MEM_SIZE, 64 KB) lives in PSRAM instead of the
// scarce internal RAM. It only holds objects and styles; esp_lvgl_port still allocates the
// draw buffers for the display DMA-capable in internal RAM.
#pragma once

#include "esp_attr.h"

#define LV_ATTRIBUTE_LARGE_RAM_ARRAY EXT_RAM_BSS_ATTR
