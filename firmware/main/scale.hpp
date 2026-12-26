// Scale on the device (HX711).
//
// A task reads 10 values per second, filters them (core::scale) and stores
// weight and stability in the state. If a known spool was scanned shortly
// before (only the tag scanned last counts), its gross weight is captured as soon as the reading is
// stable (can be switched off). A weight that is saved belongs to that spool until it is taken off the
// scale: scanning another one meanwhile does not copy it. This resets the consumption since the last weighing to 0. If the empty weight of
// the spool is unknown, the weight is saved all the same, and the question is whether the spool is
// new or opened (core/empty_weight.hpp): it waits in the state until it is answered or the next
// weight is saved.
//
// A weight that does not fit the spool (core/weigh.hpp: far too light, or heavier than it can be)
// is not saved: it waits as a question in the state until it is answered or the spool is taken off.
// The last weight saved can be taken back until the next one.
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

// This spool is on the scale, whatever tag is on the reader (chosen by hand). From any task.
void weigh_now(uint32_t spool);
// The spool being weighed no longer exists: no target, and what is on the scale is open again.
void forget();

// Answer to the question about a weight that does not fit. false: nothing is waiting any more, or
// it could not be saved.
enum class Answer : uint8_t {
    Save,      // save it all the same
    Bag,       // minus the bag
    Drop,      // do not save; the spool may be put on again
    Other,     // do not save; it is a different spool
};
bool answer(Answer a);
// Answer to "new or opened?" for the last weight saved. false: no question, or the spool was changed meanwhile.
enum class First : uint8_t {
    Full,      // new and full: gross minus nominal weight is its empty weight
    Usual,     // opened: take the empty weight of the user's other spools of this brand
    Later,     // not known yet
};
bool first(First a);
// Last weight saved: take it back, or subtract the bag it was weighed with. false: not possible (any more).
bool undo();
bool in_bag();
// Weight of the bag (0 = none) and from how much above the expected weight to ask (0 = never).
bool set_options(int32_t bag_g, int32_t margin_g);

// Values read per second (average over 5 s), 0 = not known yet or no scale.
float rate();

}  // namespace scale
