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
    uint32_t color_dist = UINT32_MAX;   // distance to the slot's color, UINT32_MAX = unknown
};
using List = std::vector<Entry, PsramAlloc<Entry>>;

// The slot's previous spool first (if it is free), then matching material; within that
// free ones before taken ones, then the closest color, then by number.
void sort(List &list);

// For a slot: material = as reported by the printer ("" = all match), rgb only with has_color.
// `current` (the spool in the slot), stocks and archived spools are left out. previous = last one in this
// slot (0 = unknown). in_other_slot(id) says whether the spool is already in another slot.
template <typename InOtherSlot>
List for_slot(const Inventory &inv, const char *material, uint32_t rgb, bool has_color, uint32_t current,
              uint32_t previous, InOtherSlot in_other_slot)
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
        if (has_color && s.color_count > 0) e.color_dist = bambu::color_distance(rgb & 0xFFFFFF, s.colors[0]);
        list.push_back(e);
    }
    sort(list);
    return list;
}

// For an unknown tag: spools without a tag first (stocks too, one is split off); material from the tag ("" = all).
List for_tag(const Inventory &inv, const char *material);

}  // namespace core::pick
