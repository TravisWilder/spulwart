#include "core/spool.hpp"
#include "core/json_text.hpp"
#include "core/slot.hpp"

#include <cctype>
#include <cstdio>

namespace core {
namespace {

template <size_t N>
ParseError set_text(JsonObjectConst in, const char *key, char (&dst)[N], bool required)
{
    JsonVariantConst v = in[key];
    if (v.isNull()) {
        if (required && dst[0] == '\0') return {key, "required"};
        return {};
    }
    if (!v.is<const char *>()) return {key, "invalid"};
    const char *src = v.as<const char *>();
    const size_t len = strlen(src);
    if (len >= N) return {key, "too_long"};
    for (size_t i = 0; i < len; i++) {
        if (static_cast<unsigned char>(src[i]) < 0x20) return {key, "invalid"};
    }
    // Remove leading and trailing spaces.
    size_t b = 0, e = len;
    while (b < e && src[b] == ' ') b++;
    while (e > b && src[e - 1] == ' ') e--;
    if (required && b == e) return {key, "required"};
    memcpy(dst, src + b, e - b);
    dst[e - b] = '\0';
    return {};
}

template <typename T>
ParseError set_int(JsonObjectConst in, const char *key, T &dst, long lo, long hi, bool allow_unknown)
{
    JsonVariantConst v = in[key];
    if (v.isNull()) return {};
    if (!v.is<long>()) return {key, "invalid"};
    const long x = v.as<long>();
    if (allow_unknown && x == kUnknown) {
        dst = static_cast<T>(kUnknown);
        return {};
    }
    if (x < lo || x > hi) return {key, "range"};
    dst = static_cast<T>(x);
    return {};
}

bool parse_color(const char *s, uint32_t &out)
{
    if (s == nullptr || strlen(s) != 7 || s[0] != '#') return false;
    uint32_t v = 0;
    for (int i = 1; i < 7; i++) {
        const char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    out = v;
    return true;
}

void lower(char *p)
{
    for (; *p; p++) *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
}

// Further tags; if the first one is missing, the next moves up. Each tag is listed only once.
ParseError set_tags(JsonObjectConst in, Spool &t)
{
    JsonVariantConst v = in["tags"];
    if (!v.isNull()) {
        if (!v.is<JsonArrayConst>()) return {"tags", "invalid"};
        JsonArrayConst list = v.as<JsonArrayConst>();
        if (list.size() > static_cast<size_t>(kMoreTags)) return {"tags", "too_long"};
        memset(t.tags, 0, sizeof(t.tags));
        int n = 0;
        for (JsonVariantConst e : list) {
            const char *src = e | "";
            if (strlen(src) >= sizeof(t.tags[0])) return {"tags", "too_long"};
            strcpy(t.tags[n], src);
            lower(t.tags[n]);
            if (!valid_tag(t.tags[n])) return {"tags", "invalid"};
            n++;
        }
    }
    char all[kMoreTags + 1][sizeof(t.tag)] = {};
    int n = 0;
    for (int i = 0; i <= kMoreTags; i++) {
        const char *src = i == 0 ? t.tag : t.tags[i - 1];
        bool skip = src[0] == '\0';
        for (int k = 0; k < n; k++) skip |= strcmp(all[k], src) == 0;
        if (!skip) strcpy(all[n++], src);
    }
    memcpy(t.tag, all[0], sizeof(t.tag));
    memcpy(t.tags, all[1], sizeof(t.tags));
    return {};
}

// At most one entry per printer, extruder, nozzle type and diameter.
ParseError set_k(JsonObjectConst in, Spool &t)
{
    JsonVariantConst v = in["k"];
    if (v.isNull()) return {};
    JsonArrayConst list = v.as<JsonArrayConst>();
    if (!v.is<JsonArrayConst>()) return {"k", "invalid"};
    if (list.size() > static_cast<size_t>(kMaxK)) return {"k", "too_long"};
    int n = 0;
    for (JsonObjectConst o : list) {
        KChoice c;
        const char *flow = o["flow"] | "S", *dia = o["diameter"] | "", *name = o["name"] | "";
        const double k = o["k"] | 0.0;
        const int ext = o["extruder"] | 0, printer = o["printer"] | 0;
        if (printer < 0 || printer >= slot::kMaxPrinters) return {"k", "invalid"};
        if (ext < 0 || ext > 15 || strlen(flow) != 1 || strlen(dia) != 3 || dia[1] != '.' || !(k > 0 && k < 2)) return {"k", "invalid"};
        c.printer = static_cast<uint8_t>(printer);
        c.extruder = static_cast<uint8_t>(ext);
        c.flow = flow[0];
        snprintf(c.diameter, sizeof(c.diameter), "%s", dia);
        c.k_e6 = static_cast<int32_t>(k * 1e6 + 0.5);
        // Truncate at a character boundary (UTF-8), never in the middle of a multi-byte character.
        size_t len = strlen(name);
        if (len >= sizeof(c.name)) {
            len = sizeof(c.name) - 1;
            while (len > 0 && (static_cast<unsigned char>(name[len]) & 0xC0) == 0x80) len--;
        }
        memcpy(c.name, name, len);
        c.name[len] = '\0';
        for (int i = 0; i < n; i++) {
            if (t.k[i].printer == c.printer && t.k[i].extruder == c.extruder && t.k[i].flow == c.flow &&
                strcmp(t.k[i].diameter, c.diameter) == 0) {
                return {"k", "invalid"};
            }
        }
        t.k[n++] = c;
    }
    for (int i = n; i < kMaxK; i++) t.k[i] = {};
    t.k_count = static_cast<uint8_t>(n);
    return {};
}

}  // namespace

int32_t Spool::remaining_g() const
{
    int32_t base = kUnknown;
    if (gross_g != kUnknown && empty_g != kUnknown) {
        base = gross_g > empty_g ? gross_g - empty_g : 0;
    } else if (gross_g == kUnknown) {
        base = label_g;
    }
    if (base == kUnknown) return kUnknown;
    const int32_t used = (used_dg + 5) / 10;
    return base > used ? base - used : 0;
}

void Spool::add_usage(float grams)
{
    if (!(grams > 0)) return;
    if (grams > kMaxWeightG) grams = kMaxWeightG;
    const int32_t dg = static_cast<int32_t>(grams * 10.0f + 0.5f);
    const int32_t limit = kMaxWeightG * 10;
    used_dg = used_dg + dg > limit ? limit : used_dg + dg;
    printed_dg = printed_dg + dg > limit ? limit : printed_dg + dg;
}

bool Spool::unused() const
{
    return tag[0] == '\0' && tags[0][0] == '\0' && bambu[0] == '\0' && gross_g == kUnknown && used_dg == 0 && !weigh_needed;
}

bool Spool::has_tag(const char *uid) const
{
    if (uid == nullptr || uid[0] == '\0') return false;
    if (strcmp(tag, uid) == 0) return true;
    for (const auto &t : tags) {
        if (strcmp(t, uid) == 0) return true;
    }
    return false;
}

bool Spool::add_tag(const char *uid)
{
    if (has_tag(uid)) return true;
    if (uid == nullptr || !valid_tag(uid)) return false;
    if (tag[0] == '\0') {
        strcpy(tag, uid);
        return true;
    }
    for (auto &t : tags) {
        if (t[0] == '\0') {
            strcpy(t, uid);
            return true;
        }
    }
    return false;
}

bool Spool::remove_tag(const char *uid)
{
    if (!has_tag(uid)) return false;
    char *slots[kMoreTags + 1] = {tag, tags[0], tags[1]};
    static_assert(kMoreTags == 2);
    int n = 0;
    for (int i = 0; i <= kMoreTags; i++) {
        if (slots[i][0] == '\0' || strcmp(slots[i], uid) == 0) continue;
        if (n != i) memmove(slots[n], slots[i], sizeof(tag));
        n++;
    }
    for (; n <= kMoreTags; n++) memset(slots[n], 0, sizeof(tag));
    return true;
}

bool same_print_setting(const Spool &a, const Spool &b)
{
    // The printer knows only one color per slot.
    const auto color = [](const Spool &s) { return s.color_count > 0 ? static_cast<int64_t>(s.colors[0]) : -1; };
    if (strcmp(a.material, b.material) != 0 || strcmp(a.subtype, b.subtype) != 0 || color(a) != color(b) ||
        strcmp(a.profile_id, b.profile_id) != 0 || a.nozzle_min_c != b.nozzle_min_c || a.nozzle_max_c != b.nozzle_max_c ||
        a.k_count != b.k_count) {
        return false;
    }
    for (int i = 0; i < a.k_count; i++) {
        const KChoice &x = a.k[i], &y = b.k[i];
        if (x.printer != y.printer || x.extruder != y.extruder || x.flow != y.flow || strcmp(x.diameter, y.diameter) != 0 || x.k_e6 != y.k_e6 ||
            strcmp(x.name, y.name) != 0) {
            return false;
        }
    }
    return true;
}

Spool duplicate_of(const Spool &s)
{
    Spool d = s;
    d.id = 0;
    d.count = 1;
    d.tag[0] = '\0';
    memset(d.tags, 0, sizeof(d.tags));
    d.bambu[0] = '\0';
    d.gross_g = kUnknown;
    d.used_dg = 0;
    d.printed_dg = 0;
    d.weigh_needed = false;
    d.archived = false;
    d.place = 0;
    d.out = false;
    d.dried = d.dry_from = d.used_at = 0;
    d.kept_min = 0;
    d.created = 0;
    d.updated = 0;
    return d;
}

bool valid_tag(const char *tag)
{
    const size_t len = strlen(tag);
    if (len < 4 || len > 20 || len % 2 != 0) return false;
    for (size_t i = 0; i < len; i++) {
        const char c = tag[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

bool valid_bambu(const char *uuid)
{
    if (strlen(uuid) != 32) return false;
    bool nonzero = false;
    for (size_t i = 0; i < 32; i++) {
        const char c = uuid[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
        nonzero |= c != '0';
    }
    return nonzero;
}

void to_json(const Spool &s, JsonObject o)
{
    o["id"] = s.id;
    if (s.stock()) o["count"] = s.count;
    o["tag"] = text(s.tag);
    // Rare fields only if they carry information: keeps the lines in flash short.
    if (s.tags[0][0] != '\0') {
        JsonArray more = o["tags"].to<JsonArray>();
        for (const auto &t : s.tags) {
            if (t[0] != '\0') more.add(text(t));
        }
    }
    o["material"] = text(s.material);
    o["subtype"] = text(s.subtype);
    o["brand"] = text(s.brand);
    o["color_name"] = text(s.color_name);
    JsonArray colors = o["colors"].to<JsonArray>();
    for (int i = 0; i < s.color_count && i < kMaxColors; i++) {
        char buf[8];
        snprintf(buf, sizeof(buf), "#%06lx", static_cast<unsigned long>(s.colors[i] & 0xFFFFFF));
        colors.add(buf);
    }
    bool clear = false;
    for (int i = 0; i < s.color_count && i < kMaxColors; i++) clear |= s.alpha[i] != 255;
    if (clear) {   // separate field instead of #rrggbbaa: older firmware can still read the line
        JsonArray alpha = o["alpha"].to<JsonArray>();
        for (int i = 0; i < s.color_count && i < kMaxColors; i++) alpha.add(s.alpha[i]);
    }
    if (s.td_e2 > 0) o["td"] = s.td_e2 / 100.0;
    if (s.price_ct > 0) o["price"] = s.price_ct / 100.0;
    o["nozzle_min_c"] = s.nozzle_min_c;
    o["nozzle_max_c"] = s.nozzle_max_c;
    o["label_g"] = s.label_g;
    o["empty_g"] = s.empty_g;
    if (s.empty_est) o["empty_est"] = true;
    o["gross_g"] = s.gross_g;
    o["used_g"] = s.used_dg / 10.0;
    if (s.printed_dg > 0) o["printed_g"] = s.printed_dg / 10.0;
    o["weigh_needed"] = s.weigh_needed;
    o["remaining_g"] = s.remaining_g();
    o["slicer_profile"] = text(s.slicer_profile);
    o["profile_id"] = text(s.profile_id);
    JsonArray ks = o["k"].to<JsonArray>();
    for (int i = 0; i < s.k_count && i < kMaxK; i++) {
        const KChoice &c = s.k[i];
        const char flow[2] = {c.flow, '\0'};
        JsonObject k = ks.add<JsonObject>();
        if (c.printer != 0) k["printer"] = c.printer;
        k["extruder"] = c.extruder;
        k["flow"] = text(flow);
        k["diameter"] = text(c.diameter);
        k["k"] = c.k_e6 / 1e6;
        k["name"] = text(c.name);
    }
    o["location"] = text(s.location);
    o["place"] = s.place;
    o["out"] = s.out;
    o["note"] = text(s.note);
    o["bambu"] = text(s.bambu);
    o["archived"] = s.archived;
    if (s.dried > 0) {
        o["dried"] = s.dried;
        if (s.kept_min > 0) o["kept_min"] = s.kept_min;
        if (s.dry_from > 0) o["dry_from"] = s.dry_from;
    }
    if (s.used_at > 0) o["used_at"] = s.used_at;
    o["created"] = s.created;
    o["updated"] = s.updated;
}

void history_from_json(JsonObjectConst in, Spool &s)
{
    const bool dried = s.dried > 0;
    s.dry_from = dried ? in["dry_from"] | static_cast<int64_t>(0) : 0;
    s.kept_min = dried ? in["kept_min"] | static_cast<int32_t>(0) : 0;
    if (s.kept_min < 0 || s.kept_min > kMaxKeptMin) s.kept_min = 0;
    s.used_at = in["used_at"] | static_cast<int64_t>(0);
}

ParseError from_json(JsonObjectConst in, Spool &s, bool with_meta)
{
    Spool t = s;   // check everything first, then apply
    ParseError e;
    if ((e = set_text(in, "tag", t.tag, false))) return e;
    if (t.tag[0] != '\0') {
        lower(t.tag);
        if (!valid_tag(t.tag)) return {"tag", "invalid"};
    }
    if ((e = set_tags(in, t))) return e;
    if ((e = set_int(in, "count", t.count, 1, kMaxCount, false))) return e;
    if ((e = set_text(in, "material", t.material, true))) return e;
    if ((e = set_text(in, "subtype", t.subtype, false))) return e;
    if ((e = set_text(in, "brand", t.brand, false))) return e;
    if ((e = set_text(in, "color_name", t.color_name, false))) return e;
    if ((e = set_text(in, "slicer_profile", t.slicer_profile, false))) return e;
    if ((e = set_text(in, "profile_id", t.profile_id, false))) return e;
    for (const char *p = t.profile_id; *p; p++) {
        if (!isalnum(static_cast<unsigned char>(*p))) return {"profile_id", "invalid"};
    }
    if ((e = set_k(in, t))) return e;
    if ((e = set_text(in, "location", t.location, false))) return e;
    if ((e = set_text(in, "note", t.note, false))) return e;
    if ((e = set_text(in, "bambu", t.bambu, false))) return e;
    if (t.bambu[0] != '\0') {
        for (char *p = t.bambu; *p; p++) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
        if (!valid_bambu(t.bambu)) return {"bambu", "invalid"};
    }

    JsonVariantConst colors = in["colors"];
    if (!colors.isNull()) {
        if (!colors.is<JsonArrayConst>()) return {"colors", "invalid"};
        JsonArrayConst arr = colors.as<JsonArrayConst>();
        if (arr.size() > static_cast<size_t>(kMaxColors)) return {"colors", "too_long"};
        uint8_t n = 0;
        for (JsonVariantConst c : arr) {
            if (!parse_color(c.as<const char *>(), t.colors[n])) return {"colors", "invalid"};
            n++;
        }
        for (int i = n; i < kMaxColors; i++) {
            t.colors[i] = 0;
            t.alpha[i] = 255;
        }
        t.color_count = n;
    }
    JsonVariantConst alpha = in["alpha"];
    if (!alpha.isNull()) {
        if (!alpha.is<JsonArrayConst>()) return {"alpha", "invalid"};
        JsonArrayConst arr = alpha.as<JsonArrayConst>();
        if (arr.size() > static_cast<size_t>(kMaxColors)) return {"alpha", "too_long"};
        for (uint8_t &a : t.alpha) a = 255;
        int i = 0;
        for (JsonVariantConst a : arr) {
            if (!a.is<uint8_t>()) return {"alpha", "invalid"};
            t.alpha[i++] = a.as<uint8_t>();
        }
    }
    JsonVariantConst price = in["price"];
    if (!price.isNull()) {
        if (!price.is<double>()) return {"price", "invalid"};
        const double v = price.as<double>();
        if (!(v >= 0 && v <= kMaxPriceCt / 100.0)) return {"price", "range"};
        t.price_ct = static_cast<int32_t>(v * 100 + 0.5);
    }
    JsonVariantConst td = in["td"];
    if (!td.isNull()) {
        if (!td.is<double>()) return {"td", "invalid"};
        const double v = td.as<double>();
        if (!(v >= 0 && v <= 100)) return {"td", "range"};
        t.td_e2 = static_cast<uint16_t>(v * 100.0 + 0.5);
    }

    if ((e = set_int(in, "nozzle_min_c", t.nozzle_min_c, 0, 500, false))) return e;
    if ((e = set_int(in, "nozzle_max_c", t.nozzle_max_c, 0, 500, false))) return e;
    if (t.nozzle_min_c > 0 && t.nozzle_max_c > 0 && t.nozzle_min_c > t.nozzle_max_c) {
        return {"nozzle_max_c", "range"};
    }
    if ((e = set_int(in, "label_g", t.label_g, 0, kMaxWeightG, true))) return e;
    if ((e = set_int(in, "empty_g", t.empty_g, 0, kMaxWeightG, true))) return e;
    JsonVariantConst est = in["empty_est"];
    if (!est.isNull()) {
        if (!est.is<bool>()) return {"empty_est", "invalid"};
        t.empty_est = est.as<bool>();
    } else if (t.empty_g != s.empty_g) {
        t.empty_est = false;   // a new value counts as weighed or known unless it says otherwise
    }
    if (t.empty_g == kUnknown) t.empty_est = false;
    if ((e = set_int(in, "gross_g", t.gross_g, 0, kMaxWeightG, true))) return e;
    if ((e = set_int(in, "place", t.place, 0, 999, false))) return e;

    JsonVariantConst used = in["used_g"];
    if (!used.isNull()) {
        if (!used.is<double>() && !used.is<long>()) return {"used_g", "invalid"};
        const double g = used.as<double>();
        if (!(g >= 0) || g > kMaxWeightG) return {"used_g", "range"};
        t.used_dg = static_cast<int32_t>(g * 10.0 + 0.5);
    }
    JsonVariantConst printed = in["printed_g"];
    if (!printed.isNull()) {
        if (!printed.is<double>()) return {"printed_g", "invalid"};
        const double g = printed.as<double>();
        if (!(g >= 0) || g > kMaxWeightG) return {"printed_g", "range"};
        t.printed_dg = static_cast<int32_t>(g * 10.0 + 0.5);
    }
    JsonVariantConst weigh = in["weigh_needed"];
    if (!weigh.isNull()) {
        if (!weigh.is<bool>()) return {"weigh_needed", "invalid"};
        t.weigh_needed = weigh.as<bool>();
    }

    JsonVariantConst out = in["out"];
    if (!out.isNull()) {
        if (!out.is<bool>()) return {"out", "invalid"};
        t.out = out.as<bool>();
    }

    JsonVariantConst archived = in["archived"];
    if (!archived.isNull()) {
        if (!archived.is<bool>()) return {"archived", "invalid"};
        t.archived = archived.as<bool>();
    }

    // The date can be entered by hand (dried in a separate dryer); it starts counting anew.
    JsonVariantConst dried = in["dried"];
    if (!dried.isNull()) {
        if (!dried.is<int64_t>()) return {"dried", "invalid"};
        const int64_t at = dried.as<int64_t>();
        if (at < 0) return {"dried", "range"};
        if (at != t.dried) {
            t.dried = at;
            t.dry_from = 0;
            t.kept_min = 0;
        }
    }

    if (t.stock() && !t.unused()) return {"count", "stock"};

    if (with_meta) {
        JsonVariantConst id = in["id"];
        if (!id.is<uint32_t>() || id.as<uint32_t>() == 0) return {"id", "invalid"};
        t.id = id.as<uint32_t>();
        t.created = in["created"] | static_cast<int64_t>(0);
        t.updated = in["updated"] | static_cast<int64_t>(0);
        history_from_json(in, t);
    }
    s = t;
    return {};
}

}  // namespace core
