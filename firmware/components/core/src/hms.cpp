#include "core/hms.hpp"

#include <cstdio>

namespace core::hms {

namespace {

bool contains(const Entry *list, int n, const Entry &e)
{
    for (int i = 0; i < n; i++) {
        if (list[i].attr == e.attr && list[i].code == e.code) return true;
    }
    return false;
}

// Rank for "most severe": fatal before serious before common before unknown before info.
int rank(Level l)
{
    switch (l) {
    case Level::Fatal: return 4;
    case Level::Serious: return 3;
    case Level::Common: return 2;
    case Level::Unknown: return 1;
    case Level::Info: return 0;
    }
    return 1;
}

}  // namespace

Level level(uint32_t code)
{
    const uint32_t v = code >> 16;
    return v >= 1 && v <= 4 ? static_cast<Level>(v) : Level::Unknown;
}

const char *level_name(Level l)
{
    switch (l) {
    case Level::Fatal: return "fatal";
    case Level::Serious: return "serious";
    case Level::Common: return "common";
    case Level::Info: return "info";
    case Level::Unknown: break;
    }
    return "unknown";
}

Level worst(const Entry *list, int n)
{
    Level w = Level::Unknown;
    bool any = false;
    for (int i = 0; i < n; i++) {
        const Level l = level(list[i].code);
        if (!any || rank(l) > rank(w)) w = l;
        any = true;
    }
    return w;
}

void format(const Entry &e, char *out, size_t cap)
{
    snprintf(out, cap, "%04X_%04X_%04X_%04X", static_cast<unsigned>(e.attr >> 16), static_cast<unsigned>(e.attr & 0xFFFF),
             static_cast<unsigned>(e.code >> 16), static_cast<unsigned>(e.code & 0xFFFF));
}

void format_error(uint32_t err, char *out, size_t cap)
{
    snprintf(out, cap, "%04X_%04X", static_cast<unsigned>(err >> 16), static_cast<unsigned>(err & 0xFFFF));
}

namespace {
constexpr uint32_t kModAms = 0x07, kModAmsHt = 0x18;
uint32_t module_of(const Entry &e) { return e.attr >> 24; }
uint32_t number_of(const Entry &e) { return (e.attr >> 16) & 0xFF; }
uint32_t part_of(const Entry &e) { return (e.attr >> 8) & 0xFF; }
}  // namespace

bool ams_place(const Entry &e, int *unit, int *tray)
{
    const uint32_t mod = module_of(e);
    if (mod != kModAms && mod != kModAmsHt) return false;
    const int n = static_cast<int>(number_of(e));
    *unit = mod == kModAmsHt ? 128 + n : n;
    const uint32_t part = part_of(e);
    *tray = part >= 0x20 && part <= 0x23 ? static_cast<int>(part - 0x20) : -1;
    return true;
}

void wiki_url(const Entry &e, const char *lang, char *out, size_t cap)
{
    snprintf(out, cap, "https://e.bambulab.com/index.php?e=%08X%08X&s=device_hms&lang=%s", static_cast<unsigned>(e.attr),
             static_cast<unsigned>(e.code), lang);
}

bool same(const Entry *a, int an, const Entry *b, int bn)
{
    if (an != bn) return false;
    for (int i = 0; i < an; i++) {
        if (!contains(b, bn, a[i])) return false;
    }
    return true;
}

bool has_new(const Entry *prev, int pn, const Entry *next, int nn, Level *worst_new)
{
    bool found = false;
    Level w = Level::Unknown;
    for (int i = 0; i < nn; i++) {
        if (contains(prev, pn, next[i])) continue;
        const Level l = level(next[i].code);
        if (!found || rank(l) > rank(w)) w = l;
        found = true;
    }
    if (worst_new != nullptr) *worst_new = w;
    return found;
}

}  // namespace core::hms
