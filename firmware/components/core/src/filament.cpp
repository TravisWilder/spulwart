#include "core/filament.hpp"

#include <cstdio>
#include <cstring>
#include <strings.h>

namespace core::filament {
namespace {

struct Generic {
    const char *type;
    const char *idx;
    int temp_min, temp_max;
};

// Generic profiles ("Generic ...") with temperature range. Source: public
// filament profiles of Bambu Studio (resources/profiles/BBL/filament), 2026-12-22.
constexpr Generic kGeneric[] = {
    {"PLA", "GFL99", 190, 240},     {"PLA-CF", "GFL98", 190, 240}, {"PETG", "GFG99", 220, 270},
    {"PETG-CF", "GFG98", 240, 270}, {"PCTG", "GFG97", 240, 270},   {"ABS", "GFB99", 240, 280},
    {"ASA", "GFB98", 240, 280},     {"TPU", "GFU99", 200, 250},    {"PA", "GFN99", 240, 280},
    {"PA-CF", "GFN98", 260, 300},   {"PC", "GFC99", 260, 290},     {"HIPS", "GFS98", 220, 270},
    {"PP", "GFP97", 220, 250},
};

// "PLA", "PLA+" and "PLA Matt" count as PLA; "PLA-GF" or "PAHT-CF" do not.
const Generic *find(const char *material)
{
    for (const Generic &g : kGeneric) {
        const size_t n = strlen(g.type);
        if (strncasecmp(material, g.type, n) != 0) continue;
        const char next = material[n];
        if (next == '\0' || next == ' ' || next == '+') return &g;
    }
    return nullptr;
}

const Generic *find(const Spool &sp)
{
    // "PLA" with subtype "CF" is PLA-CF.
    if (strncasecmp(sp.subtype, "CF", 2) == 0 && (sp.subtype[2] == '\0' || sp.subtype[2] == ' ')) {
        char cf[24];
        snprintf(cf, sizeof(cf), "%s-CF", sp.material);
        if (const Generic *g = find(cf)) return g;
    }
    return find(sp.material);
}

// The type to send: what the slot reports stays only if it is the plain material or exactly the
// spool's own word. "PLA+" left over from another spool becomes "PLA" for a PLA spool.
const char *type_for(const Spool &sp, const Generic *want, const char *reported)
{
    if (want == nullptr || find(reported) != want || strcasecmp(reported, sp.material) == 0) return reported;
    return want->type;
}

}  // namespace

bool setting_for(const Spool &sp, const Current &cur, Setting &out)
{
    const Generic *want = find(sp);
    // A slot without a profile has nothing that would be worth keeping.
    const bool same = cur.type[0] != '\0' && (want != nullptr ? find(cur.type) == want && cur.idx[0] != '\0'
                                                              : strcasecmp(cur.type, sp.material) == 0);
    if (sp.profile_id[0] != '\0') {
        // Custom profile: base material for the type; if the slot already has the profile, use the slot's values.
        const bool there = strcmp(cur.idx, sp.profile_id) == 0 && cur.type[0] != '\0';
        snprintf(out.type, sizeof(out.type), "%s", there ? type_for(sp, want, cur.type) : want != nullptr ? want->type : sp.material);
        snprintf(out.idx, sizeof(out.idx), "%s", sp.profile_id);
        out.temp_min = there ? cur.temp_min : want != nullptr ? want->temp_min : 0;
        out.temp_max = there ? cur.temp_max : want != nullptr ? want->temp_max : 0;
        // Without temperatures (unknown material, none set on the spool) do not send.
        if ((out.temp_min <= 0 && sp.nozzle_min_c <= 0) || (out.temp_max <= 0 && sp.nozzle_max_c <= 0)) return false;
    } else if (same) {
        snprintf(out.type, sizeof(out.type), "%s", type_for(sp, want, cur.type));
        snprintf(out.idx, sizeof(out.idx), "%s", cur.idx);
        out.temp_min = cur.temp_min;
        out.temp_max = cur.temp_max;
    } else if (want != nullptr) {
        snprintf(out.type, sizeof(out.type), "%s", want->type);
        snprintf(out.idx, sizeof(out.idx), "%s", want->idx);
        out.temp_min = want->temp_min;
        out.temp_max = want->temp_max;
    } else {
        return false;
    }
    if (sp.nozzle_min_c > 0) out.temp_min = sp.nozzle_min_c;
    if (sp.nozzle_max_c > 0) out.temp_max = sp.nozzle_max_c;
    return true;
}

bool generic(int i, const char **type, const char **idx)
{
    if (i < 0 || i >= static_cast<int>(sizeof(kGeneric) / sizeof(kGeneric[0]))) return false;
    *type = kGeneric[i].type;
    *idx = kGeneric[i].idx;
    return true;
}

}  // namespace core::filament
