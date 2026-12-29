// Inventory in memory and its text format on flash. Plain C++.
//
// Format (JSON Lines, one line per entry):
//   Snapshot:       header line {"format":"spulwart-inventory","v":1,"next_id":N},
//                   then {"loc":{...}} per storage location, then one spool per line.
//   Log:            {"op":"put","spool":{...}}  creates or replaces (by id)
//                   {"op":"del","id":N}         deletes
//                   {"op":"loc","old":"..","t":T,"loc":{...}}  create, change or rename a location
//                   {"op":"loc_del","name":"..","t":T}         delete a location
//                   {"op":"loc_order","names":[..],"parents":[..]}   order of all locations and their tree: per
//                       name the position of the one it is in, -1 = topmost; without parents all are topmost
// All operations are repeatable: applying the same line twice gives
// the same result. Merging relies on this (see store on the device).
#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "core/location.hpp"
#include "core/psram_alloc.hpp"
#include "core/spool.hpp"

namespace core {

// Group: spools cannot lie there, the location has others below it. HasSpools: it cannot take others, spools lie there.
enum class Result { Ok, NotFound, Invalid, TagInUse, Full, NameInUse, NoPlace, Group, HasSpools };
const char *result_name(Result r);

class Inventory {
public:
    // In blocks, not in one piece: a vector needs up to three times the room while it grows.
    using List = std::deque<Spool, PsramAlloc<Spool>>;
    using LocList = std::vector<Location, PsramAlloc<Location>>;
    static constexpr size_t kMaxSpools = 1000;   // 0.75 MB of the PSRAM; twice that while importing
    static constexpr size_t kMaxStored = 2000;   // what is stored already is read in any case
    static constexpr size_t kMaxLocations = 100;

    // New spool; assigns the ID. s.id is overwritten. Without `blocked` a number is never given out twice. With it
    // the lowest free one is taken, except for the numbers in it (still in use elsewhere).
    Result add(Spool &s, int64_t now, const std::vector<uint32_t> *blocked = nullptr);
    // Replaces the spool with the same ID; created is kept.
    // A different gross weight is a new weighing: consumption starts at zero again, unless
    // weighing_undone says that s brings back an earlier weight together with its consumption.
    Result update(Spool &s, int64_t now, bool weighing_undone = false);
    // Drying: replaces only the fields of core/care.hpp, without counting as a change by the user.
    Result set_care(const Spool &s);
    Result remove(uint32_t id);
    // Split one spool off the stock `id`; tag (may be empty) goes to the new spool.
    // The rest stays a stock; when one spool is left, it becomes a normal spool. The last place of
    // the stock goes to the new spool.
    Result split(uint32_t id, const char *tag, int64_t now, Spool &out, const std::vector<uint32_t> *blocked = nullptr);
    // Insert or replace without checks (loading, log, import).
    Result put_raw(const Spool &s);
    void clear();

    const Spool *find(uint32_t id) const;
    const Spool *find_by_tag(const char *tag) const;
    const Spool *find_by_bambu(const char *uuid) const;
    // Is none of the tags of s registered with another spool (except except_id) or a location?
    bool tags_free(const Spool &s, uint32_t except_id) const;
    const List &all() const { return list_; }
    size_t size() const { return list_.size(); }
    uint32_t next_id() const { return next_id_; }
    void set_next_id(uint32_t id) { if (id > next_id_) next_id_ = id; }

    // ---- Storage locations. Only spools that are not archived count as occupying. A place belongs
    // to its spool even while the spool is in the AMS (it returns there). A stock takes one place per
    // spool, next to each other. Data from before 0.45.8 may overlap: a stock had only one place then.
    // The list is in the order of the tree: each location is followed by those below it.
    const LocList &locations() const { return locs_; }
    bool is_group(const char *name) const;   // others lie below it, so no spools
    bool has_tree() const;                   // some location is in another one
    const Location *find_location(const char *name) const;
    const Location *find_location_by_tag(const char *tag) const;
    // Create (old_name empty) or change. When renaming, the spools and the locations below move along.
    Result put_location(const Location &l, const char *old_name, int64_t now);
    // Without checks (loading, log). Entries with the same name are merged.
    void put_location_raw(const Location &l, const char *old_name, int64_t now);
    // Deletes the location; its spools lose location and place, the locations below it move up one level.
    Result remove_location(const char *name, int64_t now);
    // Puts the locations into this order (the user's own; everything that lists them follows it). Unknown names are
    // skipped, locations that are not named keep their order behind the others. parents: per name the position (in
    // names) of the location it is in, -1 = topmost; null = the tree stays as it is. Everything or nothing is taken over.
    Result arrange_locations(JsonArrayConst names, JsonArrayConst parents, bool &changed);
    // The same without checks (log).
    void arrange_raw(JsonArrayConst names, JsonArrayConst parents);
    // After loading: locations whose parent is missing, too deep or below themselves become topmost ones; then the
    // order of the tree.
    void mend_tree();
    // Create a location for every location name used by spools that is still missing (without places).
    // Returns the number of new locations.
    size_t adopt_locations();
    int count_at(const char *name) const;        // spools with this location (a stock counts with its number of spools)
    int free_places(const char *name) const;     // free places; -1 = without numbers
    // Free place for the spool; its own place there counts as free. 0 = none free. For a stock the first of
    // enough places in a row.
    uint16_t free_place(const char *name, uint32_t spool) const;
    // Is one of the places from `place` to `last` taken?
    bool place_taken(const char *name, uint32_t place, uint32_t last, uint32_t except_spool) const;
    struct Suggestion {
        const Location *loc = nullptr;   // nullptr = no location with a free place
        uint16_t place = 0;
    };
    // Suggestion for storing: the spool's own location if there is room; otherwise a location
    // with room that already holds spools of the same material (and the same brand).
    Suggestion suggest(uint32_t spool) const;
    // Store: set location and place, out = false. place 0 = choose the place automatically
    // (its own place is kept, otherwise the lowest free one).
    Result store(uint32_t spool, const char *location, uint16_t place, int64_t now);
    // A spool marked as used up is in use again. It is not in storage; its place is only kept if it is
    // still free, and a rest of 0 g becomes "unknown" until it is weighed.
    Result reuse(uint32_t spool, int64_t now);

private:
    uint32_t free_number(const std::vector<uint32_t> &blocked) const;   // below next_id_, 0 = none
    Spool *find_mut(uint32_t id);
    int location_index(const char *name) const;
    // locs in the order of names and, unless null, with these parents.
    static LocList arranged(const LocList &locs, JsonArrayConst names, JsonArrayConst parents);
    static bool sound(const LocList &locs);   // no parent is missing, nothing lies below itself or too deep
    static void sort_tree(LocList &locs);     // only for a sound one
    Result check_place(Spool &s, const Spool *cur) const;
    // Occupied places (one bit per place 1..kMaxPlaces) without the spool except_spool.
    void used_places(const char *name, uint32_t except_spool, uint8_t *bits) const;

    List list_;
    LocList locs_;
    uint32_t next_id_ = 1;
};

// ---- Text format

std::string snapshot_header(uint32_t next_id);
std::string spool_line(const Spool &s);
std::string put_line(const Spool &s);
std::string del_line(uint32_t id);
std::string location_line(const Location &l);
std::string loc_put_line(const Location &l, const char *old_name, int64_t now);
std::string loc_del_line(const char *name, int64_t now);
// Up to 100 names of 31 bytes. Belongs into the log after renaming, too: an earlier line with the old name would
// otherwise put the location at the end when the log is applied to a snapshot that already contains it. With a tree it
// belongs behind every change of a location, for the same reason.
std::string loc_order_line(const Inventory::LocList &locs);

// Reads one line of the snapshot (header or spool) or of the log.
// Empty lines are allowed. Returns false for an unreadable line.
bool apply_snapshot_line(Inventory &inv, std::string_view line);
bool apply_log_line(Inventory &inv, std::string_view line);

}  // namespace core
