#include "core/care.hpp"

#include <algorithm>

namespace core::care {
namespace {

constexpr int kGapMin = 5;
constexpr int kTriedMin = 5;   // stopped earlier: not worth a word

}  // namespace

Air ams_air(int rh, bool was_dry)
{
    if (rh <= 0) return Air::Unknown;   // 0 % is no measurement
    return rh <= kDryRh || (was_dry && rh < kDampRh) ? Air::Dry : Air::Open;
}

void dried(Spool &s, int64_t now)
{
    s.dried = now;
    s.kept_min = 0;
    s.dry_from = 0;
}

bool settle(Spool &s, Air air, int64_t now)
{
    if (s.dried <= 0 || air == Air::Unknown) return false;
    if (air == Air::Dry) {
        if (s.dry_from > 0) return false;
        s.dry_from = std::max(now, s.dried);
        return true;
    }
    if (s.dry_from <= 0) return false;
    if (now > s.dry_from) s.kept_min = static_cast<int32_t>(std::min<int64_t>(s.kept_min + (now - s.dry_from) / 60, kMaxKeptMin));
    s.dry_from = 0;
    return true;
}

int Heat::feed(const Look &l, int64_t up_s, uint32_t (&out)[kMaxSlots], Ends *ends)
{
    int n = 0;
    const bool on = l.left_min > 0;
    const bool was_on = left_ > 0 && l.left_min <= left_ + kGapMin;   // more time left than before: a new drying
    // No report for a while and off by now: nobody knows when it ended.
    const bool lost = !on && up_s - last_ > kGapMin * 60;
    // Minutes heated since the last look: what the printer counted down, but never more than went by.
    int step = 0;
    if (was_on && !lost) {
        const int passed = static_cast<int>(std::min<int64_t>((up_s - last_) / 60 + 1, 24 * 60));
        step = std::clamp(left_ - l.left_min, 0, passed);
    }
    // Already heating when first seen (this device was just started): the time before counts, too.
    const int before = on && !was_on && l.set_hours > 0 ? std::clamp(l.set_hours * 60 - l.left_min, 0, l.set_hours * 60) : 0;

    const int need = std::max(1, l.need_hours * 60 - kSlackMin);
    const auto over = [&](const Part &p, int more) {
        if (ends == nullptr || left_ <= 0 || p.total + more < kTriedMin || ends->count == kMaxSlots) return;
        const bool counts = p.told > 0 || p.min + (warm_ ? more : 0) >= need;
        ends->list[ends->count++] = {p.spool, p.total + more, temp_, counts, !counts && p.total + more >= need, lost};
    };
    for (const Part &o : parts_) {
        const bool here = std::find(l.spools, l.spools + std::min(l.count, kMaxSlots), o.spool) != l.spools + std::min(l.count, kMaxSlots);
        if (o.spool != 0 && (!on || !was_on || !here)) over(o, here ? step : 0);
    }

    Part next[kMaxSlots];
    int count = 0;
    for (int i = 0; i < l.count && i < kMaxSlots; i++) {
        if (l.spools[i] == 0) continue;
        Part p;
        for (const Part &o : parts_) {
            if (o.spool == l.spools[i]) p = o;
        }
        p.spool = l.spools[i];
        if (on && !was_on) p.min = p.told = p.total = 0;
        p.total += was_on ? step : before;
        if (was_on ? warm_ : l.temp == 0 || l.temp >= l.need_temp - kColder) p.min += was_on ? step : before;
        next[count++] = p;
    }
    for (int i = 0; i < count; i++) {
        Part &p = next[i];
        const bool first = p.told == 0 && p.min >= need;
        const bool end = !on && was_on && !lost && p.told > 0 && p.min >= p.told + 60;
        if ((on || was_on) && (first || end)) {
            p.told = p.min;
            out[n++] = p.spool;
        }
    }
    std::copy(std::begin(next), std::end(next), std::begin(parts_));
    if (on) warm_ = l.temp == 0 || l.temp >= l.need_temp - kColder;
    if (on) temp_ = l.temp;
    left_ = l.left_min;
    last_ = up_s;
    return n;
}

}  // namespace core::care
