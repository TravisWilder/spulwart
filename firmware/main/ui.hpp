// Touch UI (LVGL). Runs in the LVGL task on core 1 and reads the state
// only through snapshots.
#pragma once

#include <cstdint>

#include "lvgl.h"

namespace ui {

// Must be called with the LVGL lock held.
void start(lv_display_t *display);
// Safe mode (safemode.hpp): one plain page with the address and a button instead of everything else.
void start_safe(lv_display_t *display);

// Turn the display off after this many seconds without a touch; 0 = never.
// The first tap after that only turns the light on. A newly presented tag
// or a spool put on the scale wakes it as well.
inline constexpr uint32_t kScreenOffDefault = 300;
bool valid_screen_off(uint32_t seconds);   // 0 or 10 s .. 24 h
uint32_t screen_off();
// Saves to NVS and takes effect immediately. Only from tasks with an internal stack (NVS).
bool set_screen_off(uint32_t seconds);

// Brightness of the display while it is on (10..100 %) and display rotated by 180 degrees
// (image and touch). Take effect immediately and are stored in NVS; call like set_screen_off.
bool valid_brightness(int percent);
int brightness();
bool set_brightness(int percent);
bool rotated();
bool set_rotated(bool on);

// Questions the display asks by itself: after linking a tag for the one on the other side of the
// spool, and after weighing where the spool goes. Call like set_screen_off.
bool ask_second();
bool set_ask_second(bool on);
bool ask_place();
bool set_ask_place(bool on);

// How smoothly lists scroll (GET /api/diag): pictures drawn while something was scrolling since the
// start, and the time one took from the first line to the last. From any task.
struct Scrolling {
    uint32_t pictures;
    uint32_t avg_us;
    uint32_t max_us;
};
Scrolling scrolling();

// Firmware update: show a notice and stop the LVGL timers. Otherwise LVGL,
// while drawing, waits for the display, whose interrupt is masked during the
// many flash writes, and the watchdog of core 1 fires.
// Call from any task (takes the LVGL lock itself).
void update_begin();
// Back to the normal display after an aborted update.
void update_end();

}  // namespace ui
