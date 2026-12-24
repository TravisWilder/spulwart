#pragma once
#include <stdbool.h>
#include <stdint.h>
inline bool fake_lvgl_lock_ok = true;   // a test sets this to false: the display is busy
static inline bool lvgl_port_lock(uint32_t) { return fake_lvgl_lock_ok; }
static inline void lvgl_port_unlock(void) {}
inline bool fake_lvgl_stopped = false;
void lv_timer_enable(bool en);
static inline int lvgl_port_stop(void) { lv_timer_enable(false); fake_lvgl_stopped = true; return 0; }
static inline int lvgl_port_resume(void) { lv_timer_enable(true); fake_lvgl_stopped = false; return 0; }
