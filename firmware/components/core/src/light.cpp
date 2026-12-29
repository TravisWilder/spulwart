#include "core/light.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace core::light {

Range range_of(const Location &l, uint16_t place, uint16_t count)
{
    if (l.led_count == 0) return {};
    if (place == 0 || l.places == 0 || place > l.places) return {l.led_first, l.led_count};
    // Evenly distributed; with more places than LEDs, neighbors share one.
    uint32_t a = uint32_t{place - 1u} * l.led_count / l.places;
    uint32_t b = std::min<uint32_t>(uint32_t{place} + count - 1, l.places) * l.led_count / l.places;
    if (b <= a) b = a + 1;
    if (l.led_reverse) {
        const uint32_t from = l.led_count - b;
        b = l.led_count - a;
        a = from;
    }
    return {static_cast<uint16_t>(l.led_first + a), static_cast<uint16_t>(b - a)};
}

bool parse_state(JsonObjectConst si, Before &out)
{
    JsonObjectConst st = si["state"], info = si["info"];
    if (!st["on"].is<bool>() || info["leds"]["count"].isNull()) return false;
    out.on = st["on"];
    out.bri = st["bri"] | 128;
    if (out.bri < 1) out.bri = 1;
    if (out.bri > 255) out.bri = 255;
    out.leds = info["leds"]["count"] | 0;
    // The numbers count within the first segment, which usually covers the whole strip.
    if (const int len = st["seg"][0]["len"] | 0; len > 0) out.leds = len;
    return out.leds > 0;
}

int show_body(char *out, size_t cap, const Range &r, int leds, uint32_t rgb, int bri)
{
    return snprintf(out, cap,
                    R"({"on":true,"bri":%d,"tt":0,"seg":{"id":0,"i":[0,%d,"000000",%u,%u,"%06lX"]}})", bri,
                    leds, static_cast<unsigned>(r.first), static_cast<unsigned>(r.first + r.count),
                    static_cast<unsigned long>(rgb & 0xFFFFFF));
}

int restore_body(char *out, size_t cap, const Before &b)
{
    if (!b.on) return snprintf(out, cap, R"({"on":false,"tt":0,"bri":%d,"seg":{"id":0,"frz":false}})", b.bri);
    return snprintf(out, cap, R"({"on":true,"tt":0,"bri":%d,"seg":{"id":0,"frz":false}})", b.bri);
}

bool valid_host(const char *h)
{
    const size_t n = strlen(h);
    if (n == 0 || n > 63 || h[0] == '.' || h[0] == '-' || h[0] == ':') return false;
    const char *colon = strchr(h, ':');
    for (const char *p = h; *p != '\0' && p != colon; p++) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
    }
    if (colon == nullptr) return true;
    long port = 0;
    for (const char *p = colon + 1; *p != '\0'; p++) {
        if (*p < '0' || *p > '9' || port > 65535) return false;
        port = port * 10 + (*p - '0');
    }
    return port >= 1 && port <= 65535;
}

}  // namespace core::light
