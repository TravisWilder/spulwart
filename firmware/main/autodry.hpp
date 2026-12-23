// Automatic drying (core/autodry.hpp) on the device: observes the AMS of every printer, records the
// humidity and, after an approval, starts drying the ones that are too damp.
//
// Runs in the printer task (poll), which has an internal stack: saving is allowed there. Off by
// default; the humidity is recorded either way. An approval survives a restart, not a power failure.
//
// With a schedule (core/night.hpp) it dries within a daily time window, by itself or after an approval,
// and switches the smart plugs of the printer and the AMS HT on and off for it. The plug of an AMS HT is
// used outside of the window, too, as soon as the AMS HT is approved. This also works while the printer is off.
#pragma once

#include <cstdint>

#include "core/autodry.hpp"
#include "core/night.hpp"

namespace autodry {

using core::autodry::Note;
using core::autodry::Phase;

// Called by the printer task about every 20 s and after printer::notify_usage().
void poll(int printer);
void forget_printer(int printer);

struct UnitInfo {
    int id = -1;
    bool can_dry = false;
    bool blocked = false;        // the printer reports an obstacle (not: others are using the power)
    bool heating = false;        // was started here and is drying (or starting)
    int rh = -1;
    int suggested = 0;           // target by material, 0 = no spool inserted
    int chosen = 0;              // the user's choice (kByMaterial, kNever or percent)
    int goal = 0;                // target in effect, 0 = not watched
    int pass = 0;
    int64_t due_at = 0;          // too damp: will be suggested at this time (Unix), 0 = no
    Phase phase = Phase::Idle;
    Note note = Note::None;
};
struct Info {
    bool on = false;
    bool ready = false;          // nothing approved has to wait for the printer
    bool wait_window = false;    // everything approved waits for the time window
    bool powered = false;        // the printer was switched on here
    bool more = false;           // not done yet (core::autodry::Auto::more): "off after the print" waits for it
    core::night::Plan plan;
    core::night::Window window;  // open or next, start 0 = none
    int due = 0;                 // waiting for the approval
    int queued = 0;              // approved, waiting
    int stuck = 0;
    int heating = 0;             // started here and drying (or starting)
    int cooling = 0;             // dried here, result still open
    int count = 0;
    UnitInfo units[core::autodry::kMaxUnits];
    bool active() const { return queued > 0 || heating > 0; }
};
// Any task; empty before the first report.
Info info(int printer);

// The following also work from the UI task (no flash access).
int approve(int printer);                 // number of AMS now queued
bool halt(int printer);                   // false = an AMS is heating and could not be stopped
bool retry(int printer, int unit);        // desiccant replaced

// Only from tasks with an internal stack (NVS).
bool set_on(int printer, bool on);        // false = switched off, but an AMS is heating and could not be stopped
bool set_goal(int printer, int unit, int goal);   // false = invalid value
bool set_plan(int printer, const core::night::Plan &plan);   // false = invalid

bool history(int printer, int unit, core::autodry::History &out);

}  // namespace autodry
