#include "core/dry.hpp"

#include <cstdlib>
#include <strings.h>

#include <cstring>

namespace core::dry {
namespace {

struct Row {
    const char *prefix;
    uint8_t temp2, hours2;   // AMS 2 Pro (at most 65 degrees)
    uint8_t temp4, hours4;   // AMS HT
    uint8_t limit;           // the material should not get warmer than this
};
// The first matching prefix wins: longer before shorter (PCTG before PC).
constexpr Row kRows[] = {
    {"PLA", 45, 12, 45, 12, 50},
    {"PETG", 65, 12, 65, 12, 65},
    {"PCTG", 65, 12, 65, 12, 65},
    {"TPU", 65, 12, 75, 18, 75},
    {"ABS", 65, 12, 80, 8, 80},
    {"ASA", 65, 12, 80, 8, 80},
    {"PC", 65, 12, 80, 8, 85},
    {"PET", 65, 12, 85, 12, 85},
    {"PPA", 65, 12, 85, 12, 85},
    {"PPS", 65, 12, 85, 12, 85},
    {"PA", 65, 12, 85, 12, 85},
};
constexpr Row kOther = {"", 45, 12, 45, 12, 50};   // unknown or not in the list: be careful

const Row &row_for(const char *material)
{
    for (const Row &r : kRows) {
        if (strncasecmp(material, r.prefix, strlen(r.prefix)) == 0) return r;
    }
    return kOther;
}

}  // namespace

Kind kind_of(const char *info)
{
    if (info == nullptr || *info == '\0') return Kind::Unknown;
    const unsigned k = strtoul(info, nullptr, 16) & 0xF;
    return k <= static_cast<unsigned>(Kind::AmsHt) ? static_cast<Kind>(k) : Kind::Unknown;
}

const char *kind_name(Kind k)
{
    switch (k) {
    case Kind::Ams: return "ams";
    case Kind::AmsLite: return "ams_lite";
    case Kind::Ams2Pro: return "ams_2_pro";
    case Kind::AmsHt: return "ams_ht";
    case Kind::Unknown: break;
    }
    return "unknown";
}

int max_temp(Kind k)
{
    return k == Kind::Ams2Pro ? 65 : k == Kind::AmsHt ? 85 : 0;
}

Plan plan(Kind k, const Loaded *l, size_t n)
{
    Plan p;
    p.max_temp = max_temp(k);
    if (p.max_temp == 0) return p;
    for (size_t i = 0; i < n; i++) {
        const Row &r = row_for(l[i].material);
        const int temp = k == Kind::AmsHt ? r.temp4 : r.temp2, hours = k == Kind::AmsHt ? r.hours4 : r.hours2;
        // Duration: belongs to the material with the lowest temperature; if equal, the longer one.
        if (p.temp == 0 || temp < p.temp) p.temp = temp, p.hours = hours;
        else if (temp == p.temp && hours > p.hours) p.hours = hours;
        if (r.limit < p.max_temp) {
            p.max_temp = r.limit;
            p.limit_tray = l[i].tray;
        }
    }
    if (p.temp == 0) p.temp = kMinTemp, p.hours = 12;   // empty
    return p;
}

Check check(const Plan &p, int temp, int hours)
{
    if (p.max_temp == 0) return Check::Unsupported;
    if (temp < kMinTemp || hours < kMinHours || hours > kMaxHours) return Check::Range;
    return temp > p.max_temp ? Check::TooHot : Check::Ok;
}

void add_reason(uint16_t &set, int code)
{
    if (code >= 0 && code < 16) set |= static_cast<uint16_t>(1u << code);
}

Why why(uint16_t set)
{
    static constexpr struct {
        uint8_t code;
        Why why;
    } kOrder[] = {{8, Why::Adapter}, {3, Why::Outlet}, {1, Why::Power}, {7, Why::Updating},
                  {0, Why::PrinterBusy}, {2, Why::AmsBusy}, {5, Why::Mode2d}};
    for (const auto &o : kOrder) {
        if ((set & (1u << o.code)) != 0) return o.why;
    }
    return Why::None;
}

const char *why_name(Why w)
{
    switch (w) {
    case Why::PrinterBusy: return "printer_busy";
    case Why::Power: return "power";
    case Why::AmsBusy: return "ams_busy";
    case Why::Outlet: return "outlet";
    case Why::Mode2d: return "mode_2d";
    case Why::Updating: return "updating";
    case Why::Adapter: return "adapter";
    case Why::None: break;
    }
    return "";
}

bool Settled::feed(bool on, int64_t now_us)
{
    if (shown_ < 0) shown_ = on;
    if (on == (shown_ == 1)) {
        since_us_ = -1;
        return false;
    }
    if (since_us_ < 0) since_us_ = now_us;
    if (now_us - since_us_ < kHoldUs) return false;
    shown_ = on;
    since_us_ = -1;
    return true;
}

}  // namespace core::dry
