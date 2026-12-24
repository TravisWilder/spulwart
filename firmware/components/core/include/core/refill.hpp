// Automatic refill during a print ("AMS filament backup"): when a spool runs empty, the
// printer goes on with another spool of the same filament. The job's mapping filament -> slot
// does not change then; only the slot that feeds the extruder does. This module decides from
// the changes of the active slot whether such a change is a refill or just the next colour.
//
// Rule: a slot that becomes active and is not one the job uses, but holds the same material in
// the same colour as one of the job's slots, takes over that filament. If the refill spool is
// itself a colour of the job, only the printer's message "filament ran out" for the other slot
// tells the two cases apart. A slot that becomes empty while it feeds the extruder of a running print
// says the same as that message. What it held is remembered, because an empty slot reports nothing.
//
// Sources (public): Bambu Lab wiki ("AMS Filament Backup": same brand, type and colour; HMS
// 0700_2000_0003_0001/0002 "filament has run out"), bug reports of community projects that
// describe the reports of other models (active slot 255 with the message, the new slot about
// 20 s later, mapping unchanged). Observed on the H2C (2026-12-24): when the end of the filament leaves the
// AMS, the slot becomes empty and the extruder names an external spool (snow 0xFE00), while the rest
// in the tube is printed for minutes. When it has passed the extruder: "none" and message 0003_0001, half
// a minute later the job's mapping names the new slot and the message changes to 0003_0002, then the
// new slot becomes active. Plain C++, testable on the PC.
#pragma once

#include <cstdint>

#include "core/hms.hpp"
#include "core/slot.hpp"

namespace core::refill {

// Does this message say that a slot's filament ran out? unit as in the printer's report
// (AMS 0.., AMS HT 128..), tray 0..3.
bool runout(const core::hms::Entry &e, int *unit, int *tray);

// What a slot holds, as the printer reports it.
struct Content {
    uint16_t slot = core::slot::kNone;
    uint32_t rgb = 0;
    char material[16] = {};
    bool empty = false;   // the printer sees no spool in the slot
};
bool same_filament(const Content &a, const Content &b);

struct Found {
    int line = -1;        // index in `lines` of the filament that goes on from the new slot, -1 = no refill
    bool runout = false;  // the printer reported that the slot before ran empty
};

class Detector {
public:
    void reset() { *this = Detector{}; }
    // The printer reports that this slot ran empty. Remembered until a refill uses it.
    void ran_out(uint16_t slot);
    bool is_out(uint16_t slot) const;
    // Call with every report, before active(). lines as there; the content of a slot that has become
    // empty is filled in from memory. printing: the job runs and is not paused (then somebody may
    // simply have taken the spool out).
    void slots(Content *lines, int count, bool printing);
    // Another spool goes on for this slot (also when it was not active() that found out).
    void replaced(uint16_t slot) { forget(slot); }
    // Call whenever a slot feeds the extruder (not for "none"). lines: for every filament of the
    // job the slot it is taken from now. Only a change from one slot to another can give a refill;
    // the first slot seen never does (the filament of the print before may still be loaded). Exception:
    // a slot that ran empty and feeds again has got a new spool.
    Found active(const Content *lines, int count, const Content &now);
    uint16_t last() const { return last_; }

private:
    static constexpr int kMaxOut = 4;
    uint16_t last_ = core::slot::kNone;   // slot that fed the extruder before
    uint16_t out_[kMaxOut] = {core::slot::kNone, core::slot::kNone, core::slot::kNone, core::slot::kNone};
    uint16_t gone_ = core::slot::kNone;   // slot that fed the extruder and was seen becoming empty
    Content held_[16];                    // what the job's slots held last
    void forget(uint16_t slot);
};

}  // namespace core::refill
