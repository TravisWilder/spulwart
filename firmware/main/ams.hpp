// Which spool from the inventory is in which slot (AMS or external)?
//
// The printer only knows material and color per slot; the user sets the
// assignment to a spool (scan a tag, choose a slot, or in the browser). It is
// stored in NVS (namespace "ams", not part of the backup) and is released
// automatically when the slot has been reported empty for a while (core/vacant.hpp).
#pragma once

#include <cstdint>
#include <vector>

#include "state.hpp"

namespace ams {

// Key of a slot, unique across all printers (core/slot.hpp). External spool holders:
// unit 255, slot = index in the printer's list.
inline constexpr uint16_t kExternalUnit = core::slot::kExternal;
constexpr uint16_t key(int printer, int unit, int tray) { return core::slot::make(printer, unit, tray); }

void start();

uint32_t generation();                       // increases with every assignment change
uint32_t spool_in(uint16_t slot);           // 0 = none
bool slot_of(uint32_t spool, uint16_t *slot);
uint32_t previous(uint16_t slot);           // spool that was here last, 0 = unknown
bool reserved(uint16_t slot);               // just assigned, the spool is not in the slot yet
// A slot that the printer reports as empty: does the spool assigned to it lie in an AMS HT, without its filament
// in the feeder (it is turned while drying)? material: of that spool, "" = unknown. Takes only its own lock.
bool unfed(uint16_t slot, char *material = nullptr, size_t cap = 0);

// Puts the spool into the slot (and takes it out of any other). spool 0 = clear the slot.
// The spool then counts as not stored (Spool::out). NVS: only from tasks with an internal stack.
void assign(uint16_t slot, uint32_t spool);
// Takes the spool out of every slot (it was stored).
void forget_spool(uint32_t spool);

// After every printer report: release slots that have been empty for a while.
// Called with the state lock held; takes only its own lock.
void observe(int printer, const state::Printer &p);
// Afterwards, outside the state lock: report released spools to the inventory
// (inv::weigh_after_removal), and ask it for the material of unfed ones. Clearing a slot (assign with 0)
// reports at once.
void process_removed();
// Printer removed: forget its slots (the spools count as taken out).
void forget_printer(int printer);

// Slot according to the last report; false = not reported by the printer.
bool tray(uint16_t slot, state::Tray &out);

// Short name of a slot for display and web, as on the printer: "A2", "HT-A", "Ext 1" (core/slot.hpp);
// with several printers prefixed with the printer number: "P2 A2" (at most 15 characters).
void slot_name(uint16_t slot, char *out, size_t cap);
// Without the printer, for views of a single printer.
void short_name(uint16_t slot, char *out, size_t cap);
// Name of a unit by its identifier in the report: "AMS-A", "AMS HT-A".
void unit_name(int unit, char *out, size_t cap);

struct Entry {
    uint16_t slot;
    uint32_t spool;
};
std::vector<Entry> all();
void spools(std::vector<uint32_t> &out);   // adds those in a slot and those that were there last

}  // namespace ams
