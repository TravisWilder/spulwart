#include "core/location.hpp"
#include "core/json_text.hpp"

#include <cctype>
#include <cstring>
#include <strings.h>
#include <utility>

namespace core {

bool same_name(const char *a, const char *b)
{
    return a != nullptr && b != nullptr && strcasecmp(a, b) == 0;
}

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
}

ParseError from_json(JsonObjectConst in, Location &l)
{
    Location t = l;
    JsonVariantConst name = in["name"];
    if (!name.isNull()) {
        if (!name.is<const char *>()) return {"name", "invalid"};
        const char *src = name.as<const char *>();
        size_t b = 0, e = strlen(src);
        while (b < e && src[b] == ' ') b++;
        while (e > b && src[e - 1] == ' ') e--;
        if (e - b >= sizeof(t.name)) return {"name", "too_long"};
        for (size_t i = b; i < e; i++) {
            if (static_cast<unsigned char>(src[i]) < 0x20) return {"name", "invalid"};
        }
        memcpy(t.name, src + b, e - b);
        t.name[e - b] = '\0';
    }
    if (t.name[0] == '\0') return {"name", "required"};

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
