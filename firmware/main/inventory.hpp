// Inventory service on the device: keeps the inventory in PSRAM, writes every
// change as a log line to the internal flash (LittleFS, /data) and
// occasionally compacts the log into a new snapshot.
// All flash writes run in the separate task "store".
#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "core/care.hpp"
#include "core/inventory.hpp"
#include "esp_err.h"

namespace inv {

esp_err_t start();

// Numbers of deleted spools are given out again (setting, off by default: old labels and tags then show another
// spool). Not those that `collect` names (jobs, slots, scale) and not those deleted in the last 10 minutes: an open
// card or an undo may still mean the old spool. collect is called without the lock.
void block_numbers(std::function<void(std::vector<uint32_t> &)> collect);
bool reuse_numbers();
bool set_reuse_numbers(bool on);

// Read access with the lock held. The function should be short (do not send anything).
void read(const std::function<void(const core::Inventory &)> &fn);
// Part of the list, in the order in which the spools were added. offset behind the end = empty.
struct Page {
    uint32_t generation = 0, next_id = 0;   // both belong to exactly this state
    size_t total = 0;                       // spools in the inventory
    core::Inventory::List spools;
};
// after: the last spool sent so far. If one before it was removed meanwhile, the page goes on right behind it.
Page page(size_t offset, size_t limit, uint32_t after = 0);
// Every spool in turn for longer work (sending, writing) without the lock, in blocks and never as a copy of
// everything. What changes meanwhile may be in it or not. false = fn wanted to stop.
bool each_spool(const std::function<bool(const core::Spool &)> &fn);
// Only what has changed since this generation. false = too long ago or from before a restart: read everything.
bool changes(uint32_t since, Page &p, std::vector<uint32_t> &removed);
core::Inventory::LocList locations();

// Bambu tag read (it contains the spool's identifier): the second side of a known spool
// is added as a further tag, a spool with this tag gets the identifier.
void learn_bambu(const char *uid, const char *uuid);
// Spool for a scanned tag, 0 = unknown. RAM only. Only the link counts, for the display, the scale and
// the AMS alike: a number in the content of the tag may be out of date, the display offers it.
uint32_t spool_for_tag(const char *uid);

// created != 0: keep the creation time (import).
core::Result add(core::Spool &s, int64_t created = 0);
core::Result update(core::Spool &s, bool weighing_undone = false);   // see core::Inventory::update
core::Result remove(uint32_t id);
// Drying (core/care.hpp). mark_dried: these spools were just dried; returns how many it knows.
// settle_air: enter for every dried spool whether it is in dry air now; at most `max` changes at a time,
// true = there may be more.
int mark_dried(const uint32_t *spools, int count);
bool settle_air(const std::function<core::care::Air(const core::Inventory &, const core::Spool &)> &air, int max);
// Split one spool off the stock (see core::Inventory::split).
core::Result split(uint32_t id, const char *tag, core::Spool &out);

// Detach a tag from its spool or location (after erasing the tag). RAM and log only.
void unlink_tag(const char *uid);
// Mark as used up (no longer to be weighed, place free). empty_g: weight of the empty spool
// on the scale, becomes its empty weight; kUnknown = not weighed.
core::Result mark_empty(uint32_t spool, int32_t empty_g = core::kUnknown);
core::Result reuse(uint32_t spool);   // … and back, see core::Inventory::reuse
// Enter the empty weight of this spool for all others of its kind that lack one
// (core::empty::lacking). Returns how many got it.
int fill_empty(uint32_t spool);

// Storage locations (logged like spools). old_name empty = new location.
core::Result put_location(const core::Location &l, const char *old_name);
// A new spool like this one (core::duplicate_of), not saved yet. Without its location if that takes no spools any more.
bool copy_of(uint32_t id, core::Spool &out);
core::Result remove_location(const char *name);
core::Result arrange_locations(JsonArrayConst names, JsonArrayConst parents);   // see core::Inventory
// Mark a spool as not stored or as stored again (only on change).
core::Result set_out(uint32_t spool, bool out);
// Spool was taken out of the AMS: if consumption was booked since the last weighing, it goes
// onto the "please weigh" list. Jobs without a print file already do this when they end.
// true = newly added to the list.
bool weigh_after_removal(uint32_t spool);
// Spools to be weighed (not retired), by number.
// weigh_count only counts (cached until the next change).
std::vector<uint32_t> weigh_list();
size_t weigh_count();
// Set the Bambu identifier (empty = remove). If another spool has the same one, that
// spool loses it (a Bambu spool is exactly one spool in the inventory).
core::Result set_bambu(uint32_t spool, const char *uuid);
// Store (see core::Inventory::store); out receives the changed spool.
core::Result store(uint32_t spool, const char *location, uint16_t place, core::Spool *out = nullptr);

// Replaces the whole inventory (import) and writes a new snapshot.
void replace_all(core::Inventory &&next);

// Writes the export file (snapshot format) to an open file.
bool write_export(FILE *f);

struct Info {
    bool mounted = false;
    size_t spools = 0;
    size_t log_lines = 0;
    int bad_lines = 0;          // skipped while loading
    size_t fs_total = 0;
    size_t fs_used = 0;         // up to ten minutes old
};
Info info();

// Increases with every change, from a random value at the start (backup to SD, display, open browser pages).
uint32_t generation();

}  // namespace inv
