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

}  // namespace

int32_t max_g(int32_t label_g) { return 200 + (label_g > 0 ? label_g : 1000) / 4; }

int32_t usual(const Inventory &inv, const Spool &s)
{
    if (s.brand[0] == '\0' || s.label_g <= 0) return kUnknown;
    std::vector<int32_t> measured, entered;
    for (const Spool &o : inv.all()) {
        if (o.id == s.id || o.empty_g <= 0 || o.label_g != s.label_g || strcasecmp(o.brand, s.brand) != 0) continue;
        (o.gross_g == o.empty_g ? measured : entered).push_back(o.empty_g);
    }
    std::vector<int32_t> &v = measured.empty() ? entered : measured;
    if (v.empty()) return kUnknown;
    std::sort(v.begin(), v.end());
    const auto times = [&](int32_t g) { return std::count(v.begin(), v.end(), g); };
    auto most = times(v[0]);
    for (int32_t g : v) most = std::max(most, times(g));
    std::vector<int32_t> best;
    for (int32_t g : v) {
        if (times(g) == most && (best.empty() || best.back() != g)) best.push_back(g);
    }
    return best[best.size() / 2];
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

int32_t from_empty(int32_t label_g, float grams)
{
    const int32_t g = static_cast<int32_t>(std::lround(grams));
    return g >= kMinEmptyG && g <= max_g(label_g) ? g : kUnknown;
}

}  // namespace core::empty
