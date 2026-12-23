// Drying in the AMS: suggestion and limits (core/dry.hpp) for a reported AMS. Commands are sent
// with printer::dry_start / dry_stop.
#pragma once

#include "core/dry.hpp"
#include "state.hpp"

namespace drying {

// Counts slots with a spool; if their material is unknown, it is treated as heat-sensitive.
inline core::dry::Plan plan(const state::Unit &u)
{
    core::dry::Loaded l[state::kTraysPerUnit];
    size_t n = 0;
    for (int i = 0; i < u.tray_count && i < state::kTraysPerUnit; i++) {
        const state::Tray &t = u.trays[i];
        if (t.present != 0 && t.filled()) l[n++] = {t.id, t.loaded ? t.material : ""};
    }
    return core::dry::plan(u.kind, l, n);
}

inline const state::Unit *find(const state::Printer &p, int unit)
{
    for (int i = 0; i < p.unit_count; i++) {
        if (p.units[i].id == unit) return &p.units[i];
    }
    return nullptr;
}

// Drying can be offered or stopped.
inline bool shown(const state::Unit &u) { return u.dry_min > 0 || core::dry::max_temp(u.kind) > 0; }

}  // namespace drying
