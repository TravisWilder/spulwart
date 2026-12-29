// History of every spool (core/history.hpp) on the device: /data/hist/<0 to f>/<number>.bin.
//
// add() only puts the entry into a small buffer in the PSRAM: it may be called from any task, also with a
// lock held and from a stack in the PSRAM. The task "store" of the inventory writes it a moment later, after
// the inventory itself. What is still in the buffer when the power fails is lost.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/history.hpp"

namespace history {

using core::history::Entry;
using core::history::Kind;

// wake: called after something was added, must make "store" call flush().
void start(void (*wake)());

// spool 0 is ignored. The time is entered here if it is missing.
void add(uint32_t spool, const Entry &e);
void remove(uint32_t spool);        // deleted: its file goes, too
void sweep();                       // the inventory was replaced: files of spools that are gone
void check(uint32_t spool, uint16_t slot);   // is in this slot: time for an entry about its stay? (core::history::stay_due)

// For the web: the history of a spool with everything that is known by now. false = no such spool.
bool read(uint32_t spool, core::history::Book &book);

// Only from the task "store": writes what was added. Returns true if files have changed.
bool flush();

}  // namespace history
