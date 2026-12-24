#include "core/empty_weight.hpp"

#include <algorithm>
#include <cmath>
#include <strings.h>
#include <vector>

namespace core::empty {
namespace {

constexpr int32_t kMinEmptyG = 30;
constexpr int32_t kMinFullG = 100;    // below this a 1 kg spool had probably already been used
constexpr int32_t kMinSmallG = 40;    // spools below 700 g nominal weight
constexpr int32_t kUsualBandG = 40;   // how far a full spool may deviate from the usual value
constexpr int32_t kSureG = 10;        // this close to the usual value there is nothing to ask

bool same_kind(const Spool &a, const Spool &b)
{
    return a.brand[0] != '\0' && a.label_g > 0 && a.id != b.id && a.label_g == b.label_g && strcasecmp(a.brand, b.brand) == 0;
}

}  // namespace

int32_t max_g(int32_t label_g) { return 200 + (label_g > 0 ? label_g : 1000) / 4; }

Usual usual(const Inventory &inv, const Spool &s)
{
    std::vector<int32_t> measured, entered, estimated;
    for (const Spool &o : inv.all()) {
        if (o.empty_g <= 0 || !same_kind(s, o)) continue;
        (o.empty_est ? estimated : o.gross_g == o.empty_g ? measured : entered).push_back(o.empty_g);
    }
    std::vector<int32_t> &v = !measured.empty() ? measured : !entered.empty() ? entered : estimated;
    if (v.empty()) return {};
    std::sort(v.begin(), v.end());
    const auto times = [&](int32_t g) { return std::count(v.begin(), v.end(), g); };
    auto most = times(v[0]);
    for (int32_t g : v) most = std::max(most, times(g));
    std::vector<int32_t> best;
    for (int32_t g : v) {
        if (times(g) == most && (best.empty() || best.back() != g)) best.push_back(g);
    }
    return {.g = best[best.size() / 2], .estimated = &v == &estimated};
}

int32_t from_full(const Spool &s, int32_t gross_g, int32_t usual_g)
{
    if (s.empty_g != kUnknown || s.gross_g != kUnknown || s.used_dg > 0 || s.printed_dg > 0 || s.weigh_needed || s.stock() ||
        s.archived || s.label_g <= 0) {
        return kUnknown;
    }
    const int32_t g = gross_g - s.label_g;
    if (g < (s.label_g >= 700 ? kMinFullG : kMinSmallG) || g > max_g(s.label_g)) return kUnknown;
    if (usual_g != kUnknown && std::abs(g - usual_g) > kUsualBandG) return kUnknown;
    return g;
}

Options options(const Spool &s, int32_t gross_g, const Usual &usual)
{
    Options o;
    if (s.empty_g != kUnknown || s.stock() || s.archived) return o;
    o.full_g = from_full(s, gross_g, usual.estimated ? kUnknown : usual.g);
    if (usual.g != kUnknown && gross_g >= usual.g) {
        o.usual_g = usual.g;
        o.estimated = usual.estimated;
    }
    o.sure = o.full_g != kUnknown && o.usual_g != kUnknown && !o.estimated && std::abs(o.full_g - o.usual_g) <= kSureG;
    return o;
}

std::vector<uint32_t> lacking(const Inventory &inv, const Spool &s)
{
    std::vector<uint32_t> ids;
    if (s.empty_g <= 0) return ids;
    for (const Spool &o : inv.all()) {
        if (!same_kind(s, o) || o.archived || o.gross_g == kUnknown || o.gross_g < s.empty_g) continue;
        if (o.empty_g == kUnknown || (o.empty_est && !s.empty_est)) ids.push_back(o.id);
    }
    return ids;
}

int32_t from_empty(int32_t label_g, float grams)
{
    const int32_t g = static_cast<int32_t>(std::lround(grams));
    return g >= kMinEmptyG && g <= max_g(label_g) ? g : kUnknown;
}

}  // namespace core::empty
