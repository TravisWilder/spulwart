#include "core/history.hpp"

#include <algorithm>
#include <cstring>

#include "core/json_text.hpp"
#include "core/location.hpp"

namespace core::history {
namespace {

constexpr uint8_t kMagic[4] = {'S', 'W', 'H', '1'};
constexpr size_t kHead = sizeof(kMagic) + sizeof(int64_t);
constexpr int64_t kStep = autodry::History::kStepS;
constexpr int kColdSteps = static_cast<int>(autodry::Auto::kCoolMinS / kStep);

// Stored in this order, only the ones that are set: append new ones, never change the order.
constexpr int32_t Entry::*kFields[] = {
    &Entry::slot, &Entry::delta_dg, &Entry::left_g, &Entry::gross_g, &Entry::minutes, &Entry::temp, &Entry::rh_before, &Entry::rh_after,
    &Entry::rh_min, &Entry::rh_avg, &Entry::rh_max, &Entry::layer, &Entry::layers, &Entry::count, &Entry::count_before, &Entry::place,
    &Entry::from_place, &Entry::ref, &Entry::dried,
};
constexpr size_t kFieldCount = std::size(kFields);
constexpr uint32_t kHasName = 1u << 29, kHasFrom = 1u << 30, kHasTo = 1u << 31;
static_assert(kFieldCount <= 29);
constexpr size_t kMaxRecord = 255;

void put_number(uint8_t *&p, uint32_t v)
{
    for (; v >= 0x80; v >>= 7) *p++ = static_cast<uint8_t>(v | 0x80);
    *p++ = static_cast<uint8_t>(v);
}
bool get_number(const uint8_t *&p, const uint8_t *end, uint32_t &v)
{
    v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (p == end) return false;
        v |= static_cast<uint32_t>(*p & 0x7F) << shift;
        if ((*p++ & 0x80) == 0) return true;
    }
    return false;
}
// Small negative numbers short as well
uint32_t fold(int32_t v) { return static_cast<uint32_t>(v) << 1 ^ (v < 0 ? UINT32_MAX : 0); }
int32_t unfold(uint32_t v) { return static_cast<int32_t>(v >> 1 ^ ((v & 1) != 0 ? UINT32_MAX : 0)); }

void put_text(uint8_t *&p, const char *s)
{
    const size_t n = strlen(s);
    *p++ = static_cast<uint8_t>(n);
    memcpy(p, s, n);
    p += n;
}
template <size_t N>
bool get_text(const uint8_t *&p, const uint8_t *end, char (&out)[N])
{
    if (p == end) return false;
    const size_t n = *p++;
    if (n >= N || static_cast<size_t>(end - p) < n) return false;
    memcpy(out, p, n);
    out[n] = '\0';
    p += n;
    return true;
}

// Record: length, kind, mark, time (4 bytes), which fields are set, their values, texts. Returns its length.
size_t encode(const Entry &e, uint8_t (&out)[kMaxRecord])
{
    uint8_t *p = out + 1;
    *p++ = static_cast<uint8_t>(e.kind);
    *p++ = e.mark;
    const uint32_t t = e.time > 0 && e.time <= UINT32_MAX ? static_cast<uint32_t>(e.time) : 0;
    for (int i = 0; i < 4; i++) *p++ = static_cast<uint8_t>(t >> 8 * i);
    uint32_t set = (e.name[0] != '\0' ? kHasName : 0) | (e.from[0] != '\0' ? kHasFrom : 0) | (e.to[0] != '\0' ? kHasTo : 0);
    for (size_t i = 0; i < kFieldCount; i++) set |= e.*kFields[i] != kNoValue ? 1u << i : 0;
    // The texts first: a small number for what most entries have.
    put_number(p, set << 3 | set >> 29);
    for (size_t i = 0; i < kFieldCount; i++) {
        if ((set & 1u << i) != 0) put_number(p, fold(e.*kFields[i]));
    }
    if ((set & kHasName) != 0) put_text(p, e.name);
    if ((set & kHasFrom) != 0) put_text(p, e.from);
    if ((set & kHasTo) != 0) put_text(p, e.to);
    out[0] = static_cast<uint8_t>(p - out);
    return out[0];
}
static_assert(1 + 2 + 4 + 5 + kFieldCount * 5 + sizeof(Entry::name) + sizeof(Entry::from) + sizeof(Entry::to) <= kMaxRecord);

bool decode(const uint8_t *p, size_t len, Entry &e)
{
    const uint8_t *end = p + len;
    e = {};
    if (len < 8) return false;
    p++;
    e.kind = static_cast<Kind>(*p++);
    e.mark = *p++;
    uint32_t t = 0, set = 0;
    for (int i = 0; i < 4; i++) t |= static_cast<uint32_t>(*p++) << 8 * i;
    e.time = t;
    if (!get_number(p, end, set)) return false;
    set = set >> 3 | set << 29;
    for (size_t i = 0; i < 29; i++) {
        if ((set & 1u << i) == 0) continue;
        uint32_t v;
        if (!get_number(p, end, v)) return false;
        if (i < kFieldCount) e.*kFields[i] = unfold(v);   // unknown ones: written by a newer version
    }
    return ((set & kHasName) == 0 || get_text(p, end, e.name)) && ((set & kHasFrom) == 0 || get_text(p, end, e.from)) &&
           ((set & kHasTo) == 0 || get_text(p, end, e.to));
}

void put_place(const Spool &s, char (&name)[32], int32_t &place)
{
    static_assert(sizeof(s.location) == sizeof(name));
    memcpy(name, s.location, sizeof(name));
    if (s.location[0] != '\0' && s.place != 0) place = s.place;
}
int32_t left(const Spool &s)
{
    const int32_t g = s.remaining_g();
    return g >= 0 ? g : kNoValue;
}

int64_t time_of(const autodry::History &h, int i) { return h.end() - static_cast<int64_t>(h.size() - 1 - i) * kStep; }
// Measured in a cold AMS: no heating now and in the two hours before
bool cold(const autodry::History &h, int i)
{
    if (h.rh(i) <= 0) return false;   // 0 % is no measurement
    for (int k = std::max(0, i - kColdSteps); k <= i; k++) {
        if (h.heating(k)) return false;
    }
    return true;
}

}  // namespace

const char *kind_name(Kind k)
{
    switch (k) {
    case Kind::Created: return "created";
    case Kind::TakenOff: return "taken_off";
    case Kind::Split: return "split";
    case Kind::Weighed: return "weighed";
    case Kind::WeighUndone: return "weigh_undone";
    case Kind::Adjusted: return "adjusted";
    case Kind::Printed: return "printed";
    case Kind::Moved: return "moved";
    case Kind::Stored: return "stored";
    case Kind::Loaded: return "loaded";
    case Kind::Unloaded: return "unloaded";
    case Kind::Stay: return "stay";
    case Kind::Dried: return "dried";
    case Kind::Emptied: return "emptied";
    case Kind::Reused: return "reused";
    case Kind::Counted: return "counted";
    case Kind::None: break;
    }
    return nullptr;
}

void Entry::set_name(const char *text)
{
    size_t n = strnlen(text, sizeof(name));
    if (n == sizeof(name)) {
        n--;
        while (n > 0 && (static_cast<uint8_t>(text[n]) & 0xC0) == 0x80) n--;   // not in the middle of a character
    }
    memcpy(name, text, n);
    name[n] = '\0';
}

void to_json(const Entry &e, JsonObject out)
{
    out["kind"] = kind_name(e.kind);
    if (e.time > 0) out["time"] = e.time;
    const auto number = [&](const char *key, int32_t v) {
        if (v != kNoValue) out[key] = v;
    };
    number("slot", e.slot);
    if (e.delta_dg != kNoValue) out["delta_g"] = e.delta_dg / 10.0;
    number("left_g", e.left_g);
    number("gross_g", e.gross_g);
    number("minutes", e.minutes);
    number("temp", e.temp);
    number("rh_before", e.rh_before);
    number("rh_after", e.rh_after);
    number("rh_min", e.rh_min);
    number("rh_avg", e.rh_avg);
    number("rh_max", e.rh_max);
    number("layer", e.layer);
    number("layers", e.layers);
    number("count", e.count);
    number("count_before", e.count_before);
    number("place", e.place);
    number("from_place", e.from_place);
    number("spool", e.ref);
    if (e.dried != kNoValue) out["dried"] = int64_t{e.dried} * 60;
    if (e.name[0] != '\0') out["name"] = text(e.name);
    if (e.from[0] != '\0') out["from"] = text(e.from);
    if (e.to[0] != '\0') out["to"] = text(e.to);
    const auto flag = [&](const char *key, uint8_t bit) {
        if ((e.mark & bit) != 0) out[key] = true;
    };
    if (e.kind == Kind::Printed) {
        flag("failed", kFailed);
        flag("unknown", kAmountUnknown);
        flag("estimated", kEstimated);
        flag("ran_out", kRanOut);
        flag("refill", kRefill);
        flag("end_unknown", kEndUnknown);
    } else if (e.kind == Kind::Dried) {
        flag("too_short", kShort);
        flag("too_cold", kCold);
        flag("by_hand", kByHand);
    }
    if (e.kind != Kind::Printed) flag("at_least", kAtLeast);
}

Entry created(const Spool &s, uint32_t split_off)
{
    Entry e;
    e.kind = split_off != 0 ? Kind::TakenOff : Kind::Created;
    if (split_off != 0) e.ref = static_cast<int32_t>(split_off);
    e.left_g = left(s);
    if (s.stock()) e.count = s.count;
    put_place(s, e.to, e.place);
    return e;
}

void compare(const Spool &before, const Spool &after, bool undone, const std::function<void(const Entry &)> &add)
{
    const int32_t was = left(before), is = left(after);
    if (before.archived != after.archived) {
        Entry e;
        e.kind = after.archived ? Kind::Emptied : Kind::Reused;
        e.left_g = after.archived ? was : is;
        add(e);
        return;   // its place and its weight changed along with that
    }
    const bool weighed = after.gross_g != before.gross_g && after.gross_g != kUnknown;
    if (undone || weighed || (was != is && after.used_dg <= before.used_dg)) {   // more used: a print
        Entry e;
        e.kind = undone ? Kind::WeighUndone : weighed ? Kind::Weighed : Kind::Adjusted;
        if (weighed && !undone) e.gross_g = after.gross_g;
        e.left_g = is;
        if (was != kNoValue && is != kNoValue) e.delta_dg = (is - was) * 10;
        add(e);
    }
    if (after.dried != before.dried && after.dried > 0) {
        Entry e;
        e.kind = Kind::Dried;
        e.mark = kByHand;
        e.dried = static_cast<int32_t>(after.dried / 60);
        add(e);
    }
    const bool moved = !same_name(before.location, after.location) || before.place != after.place;
    if (moved || (before.out && !after.out && after.location[0] != '\0')) {
        Entry e;
        e.kind = moved ? Kind::Moved : Kind::Stored;
        if (moved) put_place(before, e.from, e.from_place);
        put_place(after, e.to, e.place);
        add(e);
    }
    if (before.count != after.count) {
        Entry e;
        e.kind = Kind::Counted;
        e.count_before = before.count;
        e.count = after.count;
        add(e);
    }
}

// ---------------------------------------------------------------- the file

bool Book::load(size_t size, int64_t created)
{
    size_ = saved_ = std::min(size, kMax);
    change_ = Change::None;
    int64_t of = 0;
    if (size_ >= kHead) memcpy(&of, data_ + sizeof(kMagic), sizeof(of));
    if (size_ >= kHead && memcmp(data_, kMagic, sizeof(kMagic)) == 0 && of == created) {
        // Up to the first record that is not whole: the rest was cut off.
        size_t at = kHead;
        Entry e;
        while (at < size_ && data_[at] <= size_ - at && decode(data_ + at, data_[at], e)) at += data_[at];
        if (at < size_) change_ = Change::Rewrite;
        size_ = at;
        return size_ > kHead;
    }
    memcpy(data_, kMagic, sizeof(kMagic));
    memcpy(data_ + sizeof(kMagic), &created, sizeof(created));
    size_ = kHead;
    saved_ = 0;
    return false;
}

void Book::trim(size_t need)
{
    if (size_ + need <= kMax) return;
    // More than needed, so that the next hundred bytes are only appended again.
    const size_t want = size_ + need - kMax + kMax / 4;
    size_t cut = kHead;
    while (cut < size_ && cut - kHead < want) cut += data_[cut];
    memmove(data_ + kHead, data_ + cut, size_ - cut);
    size_ -= cut - kHead;
    change_ = Change::Rewrite;
}

void Book::add(const Entry &e)
{
    if (kind_name(e.kind) == nullptr) return;
    uint8_t rec[kMaxRecord];
    const size_t n = encode(e, rec);
    trim(n);
    memcpy(data_ + size_, rec, n);
    size_ += n;
    if (change_ == Change::None) change_ = saved_ == 0 ? Change::Rewrite : Change::Append;
}

void Book::each(const std::function<bool(Entry &)> &fn)
{
    Entry e;
    for (size_t at = kHead; at < size_; at += data_[at]) {
        if (!decode(data_ + at, data_[at], e) || !fn(e)) continue;
        uint8_t rec[kMaxRecord];
        const size_t old = data_[at], n = encode(e, rec);
        if (size_ - old + n > kMax) continue;   // no room for it: stays as it is
        memmove(data_ + at + n, data_ + at + old, size_ - at - old);
        memcpy(data_ + at, rec, n);
        size_ = size_ - old + n;
        change_ = Change::Rewrite;
    }
}

Book::Inside Book::inside(uint16_t slot)
{
    Inside in;
    each([&](Entry &e) {
        if (e.kind == Kind::Unloaded || (e.kind == Kind::Loaded && !e.in(slot))) in = {};
        else if (e.in(slot) && e.time > 0 && (e.kind == Kind::Loaded || (e.kind == Kind::Stay && (in.since == 0 || e.minutes == kNoValue)))) {
            in = {e.time, e.time, (e.kind == Kind::Stay && e.minutes == kNoValue) || (e.mark & kAtLeast) != 0};
            if (e.minutes != kNoValue) in.since -= int64_t{e.minutes} * 60;   // the entry about its beginning is gone
        } else if (e.kind == Kind::Stay && e.in(slot) && e.time > 0) {
            in.told = e.time;
        }
        return false;
    });
    return in;
}

// ---------------------------------------------------------------- humidity

Air air(const autodry::History &h, int64_t from, int64_t to)
{
    Air a;
    int sum = 0, n = 0;
    for (int i = 0; i < h.size(); i++) {
        const int64_t t = time_of(h, i);
        if (t + kStep <= from || t > to || !cold(h, i)) continue;
        const int rh = h.rh(i);
        a.min = n == 0 ? rh : std::min(a.min, rh);
        a.max = std::max(a.max, rh);
        sum += rh;
        n++;
    }
    if (n > 0) a.avg = (sum + n / 2) / n;
    return a;
}

int before_drying(const autodry::History &h, int64_t start)
{
    for (int i = h.size() - 1; i >= 0; i--) {
        const int64_t t = time_of(h, i);
        if (t + kStep <= start - autodry::Auto::kCoolMaxS) break;
        if (t < start && cold(h, i)) return h.rh(i);
    }
    return -1;
}

int after_drying(const autodry::History &h, int64_t end)
{
    for (int i = 0; i < h.size(); i++) {
        const int64_t t = time_of(h, i);
        if (t < end + autodry::Auto::kCoolMinS) {
            if (t > end && h.heating(i)) return -1;   // the next drying began
            continue;
        }
        if (h.heating(i) || t > end + 2 * autodry::Auto::kCoolMaxS) return -1;
        if (cold(h, i)) return h.rh(i);
    }
    return -1;
}

bool add_air(Entry &e, Book &book, const Course &course)
{
    if (e.slot == kNoValue || e.time <= 0) return false;
    const uint16_t slot = static_cast<uint16_t>(e.slot);
    if (slot::external(slot)) {
        if (e.kind != Kind::Unloaded || e.minutes != kNoValue) return false;
        const Book::Inside in = book.inside(slot);
        if (in.since == 0) return false;
        e.minutes = static_cast<int32_t>((e.time - in.since) / 60);
        if (in.at_least) e.mark |= kAtLeast;
        return true;
    }
    if (e.kind == Kind::Unloaded || e.kind == Kind::Stay) {
        const Book::Inside in = book.inside(slot);
        if (in.since == 0) return false;
        if (e.minutes == kNoValue) {
            e.minutes = static_cast<int32_t>(std::max<int64_t>(e.time - in.since, 0) / 60);
            if (in.at_least) e.mark |= kAtLeast;
        }
        const autodry::History *h = course(slot);
        const Air a = h != nullptr ? air(*h, in.told, e.time) : Air{};
        if (a.avg >= 0) {
            e.rh_min = a.min;
            e.rh_avg = a.avg;
            e.rh_max = a.max;
        }
        return true;
    }
    if (e.kind != Kind::Dried || (e.mark & kByHand) != 0 || (e.rh_before != kNoValue && e.rh_after != kNoValue)) return false;
    const autodry::History *h = course(slot);
    if (h == nullptr) return false;
    bool changed = false;
    if (const int rh = e.rh_before == kNoValue && e.minutes != kNoValue ? before_drying(*h, e.time - int64_t{e.minutes} * 60) : -1; rh >= 0) {
        e.rh_before = rh;
        changed = true;
    }
    if (const int rh = e.rh_after == kNoValue ? after_drying(*h, e.time) : -1; rh >= 0) {
        e.rh_after = rh;
        changed = true;
    }
    return changed;
}

bool stay_due(Book &book, uint16_t slot, int64_t now, Entry &out)
{
    const Book::Inside in = book.inside(slot);
    if (in.since != 0 && (now - in.told < kStayS || slot::external(slot))) return false;   // there is no humidity outside
    out = {};
    out.kind = Kind::Stay;
    out.time = now;
    out.slot = slot;
    if (in.since == 0) return true;   // was in it when the recording began
    out.minutes = static_cast<int32_t>((now - in.since) / 60);
    if (in.at_least) out.mark |= kAtLeast;
    return true;
}

}  // namespace core::history
