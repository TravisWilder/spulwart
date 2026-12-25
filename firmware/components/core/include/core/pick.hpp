// Order of the spools when a spool is chosen by hand on the device: for an
// AMS slot (without scanning) or for an unknown tag. Plain C++, testable on the
// PC.
#pragma once

#include <cstdint>
#include <vector>

#include "core/bambu.hpp"
#include "core/inventory.hpp"
#include "core/psram_alloc.hpp"

namespace core::pick {

struct Entry {
    uint32_t id = 0;
    bool material_ok = true;            // matches the material of the slot or tag
    bool taken = false;                 // is in another slot or already has a tag
    bool previous = false;              // was the last one in this slot
    bool fresh = false;                 // just added and not in use yet: most likely the one meant
    uint32_t weight_dist = UINT32_MAX;  // difference to the weight on the scale, UINT32_MAX = unknown
    uint32_t color_dist = UINT32_MAX;   // distance to the slot's color, UINT32_MAX = unknown
};
using List = std::vector<Entry, PsramAlloc<Entry>>;

// A spool added in the browser is usually given its tag or its slot soon afterwards.
constexpr int64_t kFreshS = 24 * 3600;
// now = Unix time, 0 = unknown (then nothing is fresh).
constexpr bool is_fresh(const Spool &s, int64_t now) { return now > 0 && s.created > 0 && s.created <= now && now - s.created < kFreshS; }

// The slot's previous spool first (if it is free), then matching material; within that free ones
// before taken ones, fresh ones, then the closest weight, the closest color, then the newest.
void sort(List &list);

// For a slot: material = as reported by the printer ("" = all match), rgb only with has_color.
// `current` (the spool in the slot), stocks and archived spools are left out. previous = last one in this
// slot (0 = unknown). in_other_slot(id) says whether the spool is already in another slot. now: see is_fresh.
template <typename InOtherSlot>
List for_slot(const Inventory &inv, const char *material, uint32_t rgb, bool has_color, uint32_t current,
              uint32_t previous, int64_t now, InOtherSlot in_other_slot)
{
    List list;
    list.reserve(inv.all().size());
    for (const Spool &s : inv.all()) {
        if (s.archived || s.stock() || s.id == current) continue;
        Entry e;
        e.id = s.id;
        e.material_ok = bambu::material_matches(material, s.material);
        e.taken = in_other_slot(s.id);
        e.previous = previous != 0 && s.id == previous && !e.taken;
        e.fresh = !e.taken && is_fresh(s, now);
        if (has_color && s.color_count > 0) e.color_dist = bambu::color_distance(rgb & 0xFFFFFF, s.colors[0]);
        list.push_back(e);
    }
    sort(list);
    return list;
}

// For an unknown tag: spools without a tag first (stocks too, one is split off); material from the tag ("" = all).
// gross_g: what lies on the scale meanwhile, 0 = nothing; after the fresh ones (now: see is_fresh) comes
// the spool that should weigh about that.
List for_tag(const Inventory &inv, const char *material, int32_t gross_g = 0, int64_t now = 0);

// Templates for a new spool "like an existing one": each filament (material, type, brand, color) once,
// represented by its latest spool. Used-up ones first, the most recent at the top: those get bought again.
// Matching material as above.
List templates(const Inventory &inv, const char *material);

}  // namespace core::pick
