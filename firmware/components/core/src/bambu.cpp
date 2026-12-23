#include "core/bambu.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace core::bambu {
namespace {

void copy(char *dst, size_t cap, const char *src)
{
    if (cap == 0) return;
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

// Numbers arrive either as text ("1000") or as a number.
long to_long(JsonVariantConst v, long fallback)
{
    if (v.is<const char *>()) {
        const char *s = v.as<const char *>();
        if (s == nullptr || *s == '\0') return fallback;
        char *end = nullptr;
        const long n = strtol(s, &end, 10);
        return end != s ? n : fallback;
    }
    return v.is<long>() ? v.as<long>() : fallback;
}

bool all_hex(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (!isxdigit(static_cast<unsigned char>(s[i]))) return false;
    }
    return true;
}

bool all_zero(const char *s)
{
    for (; *s; s++) {
        if (*s != '0') return false;
    }
    return true;
}

// "RRGGBBAA" or "RRGGBB" -> 0xRRGGBB. false if the text is not readable.
bool parse_rgba(const char *s, uint32_t &out)
{
    if (s == nullptr) return false;
    const size_t n = strlen(s);
    if ((n != 6 && n != 8) || !all_hex(s, n)) return false;
    char rgb[7];
    memcpy(rgb, s, 6);
    rgb[6] = '\0';
    out = static_cast<uint32_t>(strtoul(rgb, nullptr, 16));
    return true;
}

bool starts_with_ci(const char *s, const char *prefix)
{
    const size_t n = strlen(prefix);
    return n > 0 && strncasecmp(s, prefix, n) == 0;
}

}  // namespace

void parse(JsonObjectConst t, TrayTag &out)
{
    out = {};
    const char *uuid = t["tray_uuid"] | "";
    if (strlen(uuid) == 32 && all_hex(uuid, 32) && !all_zero(uuid)) {
        for (int i = 0; i < 32; i++) out.uuid[i] = static_cast<char>(toupper(static_cast<unsigned char>(uuid[i])));
        out.uuid[32] = '\0';
    }
    const char *uid = t["tag_uid"] | "";
    const size_t ul = strlen(uid);
    if (ul >= 8 && ul < sizeof(out.tag_uid) && all_hex(uid, ul) && !all_zero(uid)) {
        for (size_t i = 0; i < ul; i++) out.tag_uid[i] = static_cast<char>(tolower(static_cast<unsigned char>(uid[i])));
        out.tag_uid[ul] = '\0';
    }
    copy(out.material, sizeof(out.material), t["tray_type"] | "");
    copy(out.sub_brand, sizeof(out.sub_brand), t["tray_sub_brands"] | "");
    copy(out.id_name, sizeof(out.id_name), t["tray_id_name"] | "");
    copy(out.info_idx, sizeof(out.info_idx), t["tray_info_idx"] | "");
    const long w = to_long(t["tray_weight"], -1);
    out.weight_g = (w > 0 && w <= kMaxWeightG) ? static_cast<int32_t>(w) : kUnknown;
    for (JsonVariantConst c : t["cols"].as<JsonArrayConst>()) {
        if (out.color_count == kMaxColors) break;
        uint32_t rgb;
        if (parse_rgba(c.as<const char *>(), rgb)) out.colors[out.color_count++] = rgb;
    }
    if (out.color_count == 0) {
        uint32_t rgb;
        if (parse_rgba(t["tray_color"] | "", rgb)) out.colors[out.color_count++] = rgb;
    }
    const long tmin = to_long(t["nozzle_temp_min"], 0), tmax = to_long(t["nozzle_temp_max"], 0);
    out.temp_min = static_cast<int16_t>(tmin > 0 && tmin <= 500 ? tmin : 0);
    out.temp_max = static_cast<int16_t>(tmax > 0 && tmax <= 500 ? tmax : 0);
    const long r = to_long(t["remain"], -1);
    out.remain_pct = static_cast<int8_t>(r >= 0 && r <= 100 ? r : -1);
}

void subtype_of(const TrayTag &t, char *out, size_t cap)
{
    const char *s = t.sub_brand;
    const size_t m = strlen(t.material);
    if (m > 0 && starts_with_ci(s, t.material)) {
        if (s[m] == '\0') s += m;            // series = material: no subtype
        else if (s[m] == ' ') s += m + 1;
    }
    copy(out, cap, s);
}

Spool spool_from(const TrayTag &t)
{
    Spool s;
    copy(s.material, sizeof(s.material), t.material);
    subtype_of(t, s.subtype, sizeof(s.subtype));
    copy(s.brand, sizeof(s.brand), "Bambu Lab");
    for (int i = 0; i < t.color_count; i++) s.colors[i] = t.colors[i];
    s.color_count = t.color_count;
    s.nozzle_min_c = t.temp_min;
    s.nozzle_max_c = t.temp_max;
    s.label_g = t.weight_g;
    if (t.sub_brand[0] != '\0') {
        char profile[sizeof(s.slicer_profile)] = "Bambu ";
        const size_t n = strlen(profile);
        copy(profile + n, sizeof(profile) - n, t.sub_brand);
        copy(s.slicer_profile, sizeof(s.slicer_profile), profile);
    }
    copy(s.bambu, sizeof(s.bambu), t.uuid);
    bool plain = true;   // identifiers consist of letters and digits
    for (const char *p = t.info_idx; *p != '\0'; p++) plain = plain && isalnum(static_cast<unsigned char>(*p));
    if (plain) copy(s.profile_id, sizeof(s.profile_id), t.info_idx);
    // Remaining amount according to the printer: 0 often means "unknown", 100 a full spool.
    if (t.weight_g > 0 && t.remain_pct > 0 && t.remain_pct < 100) {
        s.used_dg = static_cast<int32_t>(t.weight_g) * 10 * (100 - t.remain_pct) / 100;
    }
    return s;
}

bool learn(const Inventory &inv, const char *uid, const char *uuid, Spool &out)
{
    if (!valid_bambu(uuid) || !valid_tag(uid)) return false;
    const Spool *tagged = inv.find_by_tag(uid);
    const Spool *known = inv.find_by_bambu(uuid);
    if (tagged != nullptr) {
        if (known != nullptr || tagged->bambu[0] != '\0') return false;
        out = *tagged;
        copy(out.bambu, sizeof(out.bambu), uuid);
        return true;
    }
    if (known == nullptr || inv.find_location_by_tag(uid) != nullptr) return false;
    out = *known;
    return out.add_tag(uid);
}

bool material_matches(const char *printer, const char *spool)
{
    const size_t a = strlen(printer), b = strlen(spool);
    const size_t n = a < b ? a : b;
    return n == 0 || strncasecmp(printer, spool, n) == 0;
}

uint32_t color_distance(uint32_t a, uint32_t b)
{
    const int dr = static_cast<int>((a >> 16) & 0xFF) - static_cast<int>((b >> 16) & 0xFF);
    const int dg = static_cast<int>((a >> 8) & 0xFF) - static_cast<int>((b >> 8) & 0xFF);
    const int db = static_cast<int>(a & 0xFF) - static_cast<int>(b & 0xFF);
    return static_cast<uint32_t>(2 * dr * dr + 4 * dg * dg + 3 * db * db);
}

// Limit for "same color": a difference of about 40 steps per channel.
constexpr uint32_t kCloseColor = 9 * 40 * 40;

bool color_close(const TrayTag &t, const Spool &s)
{
    if (t.color_count == 0 || s.color_count == 0) return true;
    return color_distance(t.colors[0], s.colors[0]) <= kCloseColor;
}

Match match(const Inventory &inv, const TrayTag &t)
{
    Match m;
    if (!t.present()) return m;
    const Spool *byid = inv.find_by_bambu(t.uuid);
    if (byid != nullptr && !byid->archived) return {byid->id, MatchKind::Uuid};
    if (t.tag_uid[0] == '\0') return m;
    for (const Spool &s : inv.all()) {
        if (s.archived || s.bambu[0] != '\0') continue;
        for (int i = 0; i <= kMoreTags; i++) {
            const char *tag = i == 0 ? s.tag : s.tags[i - 1];
            const size_t n = strlen(tag);
            if (n >= 8 && strncmp(t.tag_uid, tag, n) == 0) return {s.id, MatchKind::Tag};
        }
    }
    return m;
}

bool silent_link_ok(const TrayTag &t, const Spool &s)
{
    if (s.archived || s.bambu[0] != '\0' || t.material[0] == '\0') return false;
    if (!material_matches(t.material, s.material) || !color_close(t, s)) return false;
    if (s.brand[0] != '\0' && !starts_with_ci(s.brand, "Bambu")) return false;
    char sub[sizeof(s.subtype)];
    subtype_of(t, sub, sizeof(sub));
    return sub[0] == '\0' || s.subtype[0] == '\0' || strcasecmp(sub, s.subtype) == 0;
}

Decision decide(const Inventory &inv, const TrayTag &t, uint32_t assigned)
{
    Decision d;
    if (!t.present()) return d;
    const Match m = match(inv, t);
    if (m.kind == MatchKind::Uuid) {
        d.spool = m.spool;
        d.action = assigned == m.spool ? Action::None : Action::Assign;
        return d;
    }
    if (m.kind == MatchKind::Tag) return {Action::LinkAssign, m.spool};
    if (assigned != 0) {
        const Spool *s = inv.find(assigned);
        if (s != nullptr && silent_link_ok(t, *s)) return {Action::Link, assigned};
    }
    d.action = Action::Offer;
    return d;
}

bool candidate_ok(const TrayTag &t, const Spool &s)
{
    return !s.archived && !s.stock() && s.bambu[0] == '\0' && material_matches(t.material, s.material);
}

uint32_t candidate_rank(const TrayTag &t, const Spool &s, uint32_t prefer)
{
    if (s.id == prefer) return 0;
    uint32_t r = 1 + (starts_with_ci(s.brand, "Bambu") ? 0 : 0x10000000u);
    if (t.color_count > 0 && s.color_count > 0) {
        r += color_distance(t.colors[0], s.colors[0]);   // at most 9 * 255 * 255
    } else {
        r += 0x08000000u;   // without color: after all of the same brand that have one
    }
    return r;
}

void sort_candidates(std::vector<Candidate> &list)
{
    std::stable_sort(list.begin(), list.end(), [](const Candidate &a, const Candidate &b) { return a.rank < b.rank; });
}

}  // namespace core::bambu
