#include "core/location.hpp"
#include "core/json_text.hpp"

#include <cctype>
#include <cstring>
#include <iterator>
#include <strings.h>
#include <utility>

namespace core {

bool same_name(const char *a, const char *b)
{
    return a != nullptr && b != nullptr && strcasecmp(a, b) == 0;
}

namespace {

constexpr const char *kKinds[] = {"", "room", "shelf", "level"};   // LocKind

// Without blanks at both ends. Error: "invalid" or "too_long", nullptr = fine.
template <size_t N>
const char *read_name(JsonVariantConst v, char (&to)[N])
{
    if (!v.is<const char *>()) return "invalid";
    const char *src = v.as<const char *>();
    size_t b = 0, e = strlen(src);
    while (b < e && src[b] == ' ') b++;
    while (e > b && src[e - 1] == ' ') e--;
    if (e - b >= N) return "too_long";
    for (size_t i = b; i < e; i++) {
        if (static_cast<unsigned char>(src[i]) < 0x20) return "invalid";
    }
    memcpy(to, src + b, e - b);
    to[e - b] = '\0';
    return nullptr;
}

}  // namespace

void to_json(const Location &l, JsonObject o)
{
    o["name"] = text(l.name);
    o["places"] = l.places;
    o["tag"] = text(l.tag);
    if (l.dry) o["dry"] = true;
    if (l.led_count > 0) {   // older firmware does not know these fields and ignores them
        o["led_first"] = l.led_first;
        o["led_count"] = l.led_count;
        if (l.led_reverse) o["led_reverse"] = true;
    }
    if (l.parent[0] != '\0') o["parent"] = text(l.parent);
    if (l.kind != LocKind::None) o["kind"] = kKinds[static_cast<size_t>(l.kind)];
    if (l.columns > 0) o["columns"] = l.columns;
}

ParseError from_json(JsonObjectConst in, Location &l)
{
    Location t = l;
    JsonVariantConst name = in["name"];
    if (!name.isNull()) {
        if (const char *bad = read_name(name, t.name)) return {"name", bad};
    }
    if (t.name[0] == '\0') return {"name", "required"};
    if (JsonVariantConst parent = in["parent"]; !parent.isNull()) {
        if (const char *bad = read_name(parent, t.parent)) return {"parent", bad};
    }
    if (JsonVariantConst kind = in["kind"]; !kind.isNull()) {
        const char *k = kind | "?";
        size_t i = 0;
        while (i < std::size(kKinds) && strcmp(kKinds[i], k) != 0) i++;
        if (i == std::size(kKinds)) return {"kind", "invalid"};
        t.kind = static_cast<LocKind>(i);
    }
    if (JsonVariantConst columns = in["columns"]; !columns.isNull()) {
        if (!columns.is<long>()) return {"columns", "invalid"};
        const long n = columns.as<long>();
        if (n < 0 || n > kMaxColumns) return {"columns", "range"};
        t.columns = static_cast<uint8_t>(n);
    }

    JsonVariantConst places = in["places"];
    if (!places.isNull()) {
        if (!places.is<long>()) return {"places", "invalid"};
        const long p = places.as<long>();
        if (p < 0 || p > kMaxPlaces) return {"places", "range"};
        t.places = static_cast<uint16_t>(p);
    }

    JsonVariantConst tag = in["tag"];
    if (!tag.isNull()) {
        if (!tag.is<const char *>()) return {"tag", "invalid"};
        const char *src = tag.as<const char *>();
        if (strlen(src) >= sizeof(t.tag)) return {"tag", "too_long"};
        strcpy(t.tag, src);
        for (char *p = t.tag; *p; p++) *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
        if (t.tag[0] != '\0' && !valid_tag(t.tag)) return {"tag", "invalid"};
    }
    for (const auto &[key, field] : {std::pair{"led_first", &Location::led_first}, std::pair{"led_count", &Location::led_count}}) {
        JsonVariantConst v = in[key];
        if (v.isNull()) continue;
        if (!v.is<long>()) return {key, "invalid"};
        const long n = v.as<long>();
        if (n < 0 || n > kMaxLeds) return {key, "range"};
        t.*field = static_cast<uint16_t>(n);
    }
    if (in["dry"].is<bool>()) t.dry = in["dry"];
    if (in["led_reverse"].is<bool>()) t.led_reverse = in["led_reverse"];
    if (t.led_count == 0) {
        t.led_first = 0;
        t.led_reverse = false;
    } else if (t.led_first + t.led_count > kMaxLeds) {
        return {"led_count", "range"};
    }
    l = t;
    return {};
}

}  // namespace core
