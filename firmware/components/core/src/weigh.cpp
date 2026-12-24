#include "core/weigh.hpp"

#include <algorithm>
#include <cstring>
#include <strings.h>

namespace core::weigh {

Check check(const Spool &s, int32_t gross_g, int32_t usual_empty_g, int32_t margin_g)
{
    Check c;
    const int32_t empty = s.empty_g != kUnknown ? s.empty_g : usual_empty_g;
    if (s.gross_g != kUnknown && !s.weigh_needed) {
        c.expected_g = std::max<int32_t>(s.gross_g - (s.used_dg + 5) / 10, empty != kUnknown ? empty : 0);
    }
    if (empty != kUnknown && gross_g * 2 < empty) {
        c.doubt = Doubt::Light;
    } else if (margin_g > 0 && c.expected_g != kUnknown && gross_g > c.expected_g + margin_g + s.used_dg / 200) {
        c.doubt = Doubt::Heavy;
    }
    return c;
}

Before before(const Spool &s)
{
    return {.gross_g = s.gross_g, .used_dg = s.used_dg, .empty_g = s.empty_g, .empty_est = s.empty_est,
            .weigh_needed = s.weigh_needed, .rest_g = s.remaining_g()};
}

bool undo(Spool &s, const Before &b, int32_t saved_gross_g)
{
    if (s.gross_g != saved_gross_g) return false;
    s.gross_g = b.gross_g;
    s.empty_g = b.empty_g;
    s.empty_est = b.empty_est;
    s.used_dg += b.used_dg;   // what was printed since the weighing counts on top
    s.weigh_needed = s.weigh_needed || b.weigh_needed;
    return true;
}

std::vector<Empty> empties(const Inventory &inv, size_t max)
{
    std::vector<Empty> out;
    for (const Spool &s : inv.all()) {
        if (s.empty_g <= 0 || s.brand[0] == '\0') continue;
        auto same = std::find_if(out.begin(), out.end(), [&](const Empty &e) {
            return e.g == s.empty_g && e.label_g == s.label_g && strcasecmp(e.name, s.brand) == 0;
        });
        if (same == out.end()) {
            Empty e;
            strncpy(e.name, s.brand, sizeof(e.name) - 1);
            e.label_g = s.label_g;
            e.g = s.empty_g;
            same = out.insert(out.end(), e);
        }
        same->n++;
    }
    std::sort(out.begin(), out.end(), [](const Empty &a, const Empty &b) {
        if (a.n != b.n) return a.n > b.n;
        const int c = strcasecmp(a.name, b.name);
        return c != 0 ? c < 0 : a.g < b.g;
    });
    if (out.size() > max) out.resize(max);
    return out;
}

std::vector<Empty> from_types(JsonVariantConst types, size_t max)
{
    std::vector<Empty> out;
    for (JsonVariantConst t : types.as<JsonArrayConst>()) {
        if (out.size() == max) break;
        const char *name = t["name"] | "";
        const int32_t g = t["g"] | 0;
        if (name[0] == '\0' || g < 5 || g > 5000) continue;
        Empty e;
        size_t n = std::min(strlen(name), sizeof(e.name) - 1);
        while (n > 0 && name[n] != '\0' && (static_cast<uint8_t>(name[n]) & 0xC0) == 0x80) n--;   // do not cut a character in half
        memcpy(e.name, name, n);
        e.g = g;
        out.push_back(e);
    }
    return out;
}

}  // namespace core::weigh
