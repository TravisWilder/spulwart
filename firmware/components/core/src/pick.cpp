#include "core/pick.hpp"

#include <algorithm>

namespace core::pick {

void sort(List &list)
{
    std::stable_sort(list.begin(), list.end(), [](const Entry &a, const Entry &b) {
        if (a.previous != b.previous) return a.previous;
        if (a.material_ok != b.material_ok) return a.material_ok;
        if (a.taken != b.taken) return !a.taken;
        if (a.color_dist != b.color_dist) return a.color_dist < b.color_dist;
        return a.id < b.id;
    });
}

List for_tag(const Inventory &inv, const char *material)
{
    List list;
    list.reserve(inv.all().size());
    for (const Spool &s : inv.all()) {
        if (s.archived) continue;
        Entry e;
        e.id = s.id;
        e.material_ok = bambu::material_matches(material, s.material);
        e.taken = s.tag[0] != '\0';
        list.push_back(e);
    }
    sort(list);
    return list;
}

}  // namespace core::pick
