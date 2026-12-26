// Drying in the AMS: suggestion and limits (core/dry.hpp) for a reported AMS. Commands are sent
// with printer::dry_start / dry_stop.
#pragma once

#include "ams.hpp"
#include "core/dry.hpp"
#include "state.hpp"

namespace drying {

// The spools in an AMS: what the printer reports, and a spool that lies in an AMS HT without being fed
// (ams::unfed; the printer calls that slot empty). Only valid as long as u is. May be used under the state lock.
class Load {
public:
    Load(int printer, const state::Unit &u)
    {
        for (int i = 0; i < u.tray_count && i < state::kTraysPerUnit; i++) {
            const state::Tray &t = u.trays[i];
            if (t.present != 0 && t.filled()) list[count++] = {t.id, t.loaded ? t.material : ""};
            else if (!t.filled() && ams::unfed(ams::key(printer, u.id, t.id), unfed_, sizeof(unfed_))) list[count++] = {t.id, unfed_};
        }
    }
    Load(const Load &) = delete;
    Load &operator=(const Load &) = delete;

    // "" = nothing in it, or the material is unknown
    const char *material(int tray) const
    {
        for (size_t i = 0; i < count; i++) {
            if (list[i].tray == tray) return list[i].material;
        }
        return "";
    }

    core::dry::Loaded list[state::kTraysPerUnit];
    size_t count = 0;

private:
    char unfed_[16] = {};   // an AMS HT has only one slot
};

// If the material of a spool is unknown, it is treated as heat-sensitive.
inline core::dry::Plan plan(const state::Unit &u, const Load &l) { return core::dry::plan(u.kind, l.list, l.count); }
inline core::dry::Plan plan(int printer, const state::Unit &u) { return plan(u, Load(printer, u)); }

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
