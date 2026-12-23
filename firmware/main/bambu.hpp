// Bambu spools in the AMS: the printer reads their RFID tags and reports an
// identifier per slot (tray_uuid). Spulwart looks up the matching spool in the inventory
// and assigns the slot by itself, or offers to create the spool. Read-only: nothing is
// written to printer or tags. Rules: core/bambu.hpp.
//
// Locks: the own lock is never held while calling ams or inv.
#pragma once

#include <cstdint>
#include <vector>

#include <ArduinoJson.h>

#include "core/bambu.hpp"
#include "core/inventory.hpp"
#include "core/psram_alloc.hpp"

namespace bambu {

// After every printer report (after state::update_printer; reports arrive one after another).
void observe(int printer, JsonObjectConst print);
void forget_printer(int printer);
// Called from ams::assign, outside its lock: if the user chooses a spool of matching
// material for a slot with an unknown Bambu spool, that spool gets the identifier.
void on_assigned(uint16_t slot, uint32_t spool);

struct Info {
    uint16_t slot = 0;
    core::bambu::TrayTag tag;
    uint32_t spool = 0;   // spool with this identifier, 0 = unknown (offer)
};
using List = std::vector<Info, core::PsramAlloc<Info>>;
List all();                                // only slots with a Bambu spool
bool get(uint16_t slot, Info *out);
uint32_t generation();                     // increases with every change

// Newly detected unknown spool (not those already inserted at boot): counter
// and slot of the last one. The display then shows a card.
uint32_t announce_seq(uint16_t *slot = nullptr);

// Create a spool from the tag data and assign it to the slot. If a spool already has
// this identifier, it is only assigned.
core::Result create(uint16_t slot, uint32_t *id);
// Suggestions for "Assign" (matching material, no identifier, not in another slot).
std::vector<uint32_t> candidates(uint16_t slot, size_t max);

}  // namespace bambu
