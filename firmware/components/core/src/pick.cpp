#include "core/pick.hpp"

#include <algorithm>
#include <cstdlib>
#include <strings.h>

namespace core::pick {

void sort(List &list)
{
    std::stable_sort(list.begin(), list.end(), [](const Entry &a, const Entry &b) {
        if (a.previous != b.previous) return a.previous;
        if (a.material_ok != b.material_ok) return a.material_ok;
        if (a.taken != b.taken) return !a.taken;
        if (a.fresh != b.fresh) return a.fresh;
        if (a.weight_dist != b.weight_dist) return a.weight_dist < b.weight_dist;
        if (a.color_dist != b.color_dist) return a.color_dist < b.color_dist;
        return a.id > b.id;
    });
}

namespace {

// What the spool should weigh: last weighing or the label, minus the prints since. kUnknown without an empty weight.
int32_t expected_gross(const Spool &s)
{
    if (s.gross_g != kUnknown) return s.gross_g - (s.used_dg + 5) / 10;
    const int32_t rest = s.remaining_g();
    return rest != kUnknown && s.empty_g != kUnknown ? rest + s.empty_g : kUnknown;
}

bool same_kind(const Spool &a, const Spool &b)
{
    if (strcasecmp(a.material, b.material) != 0 || strcasecmp(a.subtype, b.subtype) != 0 || strcasecmp(a.brand, b.brand) != 0 ||
        strcasecmp(a.color_name, b.color_name) != 0 || a.color_count != b.color_count) {
        return false;
    }
    return std::equal(a.colors, a.colors + std::min<int>(a.color_count, kMaxColors), b.colors);
}

bool used_up(const Spool &s) { return s.archived || s.remaining_g() == 0; }
int64_t last_seen(const Spool &s) { return std::max({s.used_at, used_up(s) ? s.updated : 0, s.created}); }

}  // namespace

List templates(const Inventory &inv, const char *material)
{
    struct Item {
        const Spool *spool;
        bool fits, empty;
        int64_t at;
    };
    std::vector<Item, PsramAlloc<Item>> items;
    items.reserve(inv.all().size());
    for (const Spool &s : inv.all()) {
        if (s.material[0] != '\0') items.push_back({&s, bambu::material_matches(material, s.material), used_up(s), last_seen(s)});
    }
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        if (a.fits != b.fits) return a.fits;
        if (a.empty != b.empty) return a.empty;
        return a.at != b.at ? a.at > b.at : a.spool->id > b.spool->id;
    });
    List list;
    std::vector<const Spool *, PsramAlloc<const Spool *>> kinds;
    for (const Item &i : items) {
        if (std::any_of(kinds.begin(), kinds.end(), [&](const Spool *k) { return same_kind(*k, *i.spool); })) continue;
        kinds.push_back(i.spool);
        Entry e;
        e.id = i.spool->id;
        e.material_ok = i.fits;
        list.push_back(e);
    }
    return list;
}

List for_tag(const Inventory &inv, const char *material, int32_t gross_g, int64_t now)
{
    List list;
    list.reserve(inv.all().size());
    for (const Spool &s : inv.all()) {
        if (s.archived) continue;
        Entry e;
        e.id = s.id;
        e.material_ok = bambu::material_matches(material, s.material);
        e.taken = s.tag[0] != '\0';
        e.fresh = !e.taken && is_fresh(s, now);
        if (const int32_t g = expected_gross(s); gross_g > 0 && g != kUnknown && !s.stock()) e.weight_dist = static_cast<uint32_t>(std::abs(g - gross_g));
        list.push_back(e);
    }
    sort(list);
    return list;
}

}  // namespace core::pick
