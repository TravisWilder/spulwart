#pragma once
#include <stdbool.h>
#include <stdint.h>
inline bool fake_lvgl_lock_ok = true;   // a test sets this to false: the display is busy
static inline bool lvgl_port_lock(uint32_t) { return fake_lvgl_lock_ok; }
static inline void lvgl_port_unlock(void) {}
static inline int lvgl_port_stop(void) { return 0; }
static inline int lvgl_port_resume(void) { return 0; }
