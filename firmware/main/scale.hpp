// Scale on the device (HX711).
//
// A task reads 10 values per second, filters them (core::scale) and stores
// weight and stability in the state. If a known spool was scanned shortly
// before, its gross weight is captured as soon as the reading is stable (can be
// switched off). This resets the consumption since the last weighing to 0. For a new,
// full spool it also yields the empty weight (core/empty_weight.hpp).
//
// Calibration, tare and the setting are called from the web or display task;
// only these write to the NVS (the scale task has its stack in PSRAM).
#pragma once

#include <cstdint>

namespace scale {

void start();

bool tare();

// Calibration in two steps: empty -> cal_zero(), put on the reference weight -> cal_ref().
bool cal_zero();
// nullptr = saved; otherwise an error code ("no_zero", "no_signal", "implausible", "storage").
const char *cal_ref(float grams);
void clear_calibration();

void set_auto_capture(bool on);

// This spool goes on the scale next, even without a scan (for 2 min, as after
// a scan; a later scan takes precedence). From any task.
void set_target(uint32_t spool);
// The tag on the reader has just been linked to this spool (newly added or linked):
// what is already on the scale is this spool. From any task.
void set_target_here(uint32_t spool);

// Values read per second (average over 5 s), 0 = not known yet or no scale.
float rate();

}  // namespace scale
