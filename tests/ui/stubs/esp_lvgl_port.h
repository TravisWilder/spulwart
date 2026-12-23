#pragma once
#include <stdbool.h>
#include <stdint.h>
static inline bool lvgl_port_lock(uint32_t) { return true; }
static inline void lvgl_port_unlock(void) {}
static inline int lvgl_port_stop(void) { return 0; }
static inline int lvgl_port_resume(void) { return 0; }
