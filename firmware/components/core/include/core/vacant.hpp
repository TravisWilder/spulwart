// When does a slot that the printer reports as empty lose its spool? Plain C++, testable on the PC;
// times in microseconds.
//
// Rules:
//  - An empty slot is released after kClearUs; if it was empty when the spool was assigned, there is
//    kInsertUs to insert it.
//  - Not reported = unknown: the time starts over.
//  - AMS HT: it turns a spool while drying only if the filament is not in the feeder, and the printer then
//    reports the slot as empty. A spool assigned there therefore stays until its filament was fed once
//    ("unfed"); from then on the slot is like any other.
#pragma once

#include <cstdint>

#include "core/slot.hpp"

namespace core::vacant {

inline constexpr int64_t kClearUs = 30LL * 1000000;
inline constexpr int64_t kInsertUs = 180LL * 1000000;

struct Empty {
    int64_t since = 0;    // reported empty since then, 0 = is not
    bool fresh = false;   // just assigned, the spool is not in the slot yet
};

// A spool is assigned to this slot: may it lie there without being fed?
constexpr bool may_lie(uint16_t slot) { return core::slot::ht(slot); }

// One report for an assigned slot. true = release it. unfed is cleared once the slot was filled.
inline bool release(bool known, bool filled, int64_t now, Empty &e, bool &unfed)
{
    if (!known || filled) {
        e.since = 0;
        if (known) e.fresh = unfed = false;
        return false;
    }
    if (e.since == 0) e.since = now;
    if (now - e.since < (e.fresh ? kInsertUs : kClearUs)) return false;
    e.fresh = false;   // from now on another spool may take its place (core/staging.hpp)
    return !unfed;
}

}  // namespace core::vacant
