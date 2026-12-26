// Insert and remove spools without tapping (rules: core/staging.hpp). Connects the
// slots from the printer report with the tag reader, the assignment (ams), setting the slot
// at the printer (slotset) and the scale. Sources: own measurements on the H2C
// (ams.tray_exist_bits, tray_reading_bits), otherwise only our own logic.
//
// Locks: our own lock is never held while calling ams, inv, bambu or state.
#pragma once

#include <cstdint>

#include "core/staging.hpp"
#include "slotset.hpp"

namespace staging {

// New tag on the reader, reported before the display gets it (RAM only). It replaces the spool scanned
// before. If it does not belong to a spool yet, it applies to one that is added with it within the time
// limit. A spool marked as used up does not wait for a slot.
void scanned(const char *uid);
// Spool stored, deleted or discarded.
void forget(uint32_t spool);
// From ams::assign, outside its lock.
void on_assigned(uint16_t slot, uint32_t spool);
// Spool weighed: the time limit starts again.
void touch(uint32_t spool);
// After every printer report, outside the state lock (writes NVS: internal stack).
// full: the report contained the list of slots. Reports arrive one after the other.
void observe(int printer, bool full);

// Spool that is currently waiting for its slot (spool 0 = none or no printer connected).
core::staging::Info info();

// For the display, one notice per event.
struct Notice {
    core::staging::Event event;
    slotset::Result result = slotset::Result::NoSpool;   // only for Assign
    uint32_t base_seq = 0;                               // the printer's cmd_seq before sending
};
bool next(Notice &out);

}  // namespace staging
