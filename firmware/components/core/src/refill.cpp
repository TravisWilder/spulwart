#include "core/refill.hpp"

#include <strings.h>

namespace core::refill {

bool runout(const core::hms::Entry &e, int *unit, int *tray)
{
    // Type 0003, number 0001 (ran out) or 0002 (ran out, the rest is being pushed out).
    if (e.code != 0x00030001 && e.code != 0x00030002) return false;
    return core::hms::ams_place(e, unit, tray) && *tray >= 0;
}

bool same_filament(const Content &a, const Content &b)
{
    return a.material[0] != '\0' && strcasecmp(a.material, b.material) == 0 && a.rgb == b.rgb;
}

void Detector::ran_out(uint16_t slot)
{
    if (slot == core::slot::kNone || is_out(slot)) return;
    for (uint16_t &o : out_) {
        if (o == core::slot::kNone) {
            o = slot;
            return;
        }
    }
    for (int i = 1; i < kMaxOut; i++) out_[i - 1] = out_[i];   // full: the oldest goes
    out_[kMaxOut - 1] = slot;
}

bool Detector::is_out(uint16_t slot) const
{
    for (const uint16_t o : out_) {
        if (o == slot && slot != core::slot::kNone) return true;
    }
    return false;
}

void Detector::forget(uint16_t slot)
{
    for (uint16_t &o : out_) {
        if (o == slot) o = core::slot::kNone;
    }
}

Found Detector::active(const Content *lines, int count, const Content &now)
{
    Found f;
    if (now.slot == core::slot::kNone || now.slot == last_) return f;
    const uint16_t before = last_;
    last_ = now.slot;
    if (before == core::slot::kNone) return f;   // the first slot seen: nothing was replaced
    bool own = false;
    for (int i = 0; i < count; i++) own |= lines[i].slot == now.slot;
    // 1. A slot of the same filament that was reported empty: certain.
    for (int i = 0; i < count; i++) {
        if (lines[i].slot != now.slot && is_out(lines[i].slot) && same_filament(lines[i], now)) {
            f.line = i;
            f.runout = true;
            forget(lines[i].slot);
            return f;
        }
    }
    if (own) return f;   // the next colour of the job
    // 2. A slot the job does not use: it replaces the one that fed the extruder before, otherwise the
    //    only one with the same filament.
    int match = -1, matches = 0;
    for (int i = 0; i < count; i++) {
        if (!same_filament(lines[i], now)) continue;
        if (lines[i].slot == before) {
            f.line = i;
            return f;
        }
        match = i;
        matches++;
    }
    if (matches == 1) f.line = match;
    return f;
}

}  // namespace core::refill
