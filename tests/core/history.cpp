#include "check.hpp"

namespace ch = core::history;
using ch::Book;
using ch::Entry;
using ch::Kind;

namespace {

constexpr int64_t kNow = 1798500600;   // a full half hour
static_assert(kNow % core::autodry::History::kStepS == 0);
const uint16_t kA1 = core::slot::make(0, 0, 0), kA2 = core::slot::make(0, 0, 1), kExt = core::slot::make(0, core::slot::kExternal, 0);

Entry make(Kind k, int64_t time, uint16_t slot = core::slot::kNone)
{
    Entry e;
    e.kind = k;
    e.time = time;
    if (slot != core::slot::kNone) e.slot = slot;
    return e;
}
std::vector<Entry> all(Book &b)
{
    std::vector<Entry> out;
    b.each([&](Entry &e) { out.push_back(e); return false; });
    return out;
}
// What the device does with the file: append or write anew. Returns its content.
void save(Book &b, std::vector<uint8_t> &file)
{
    if (b.change() == Book::Change::Rewrite) file.assign(b.data(), b.data() + b.size());
    if (b.change() == Book::Change::Append) {
        CHECK(b.from() == file.size());
        file.insert(file.end(), b.data() + b.from(), b.data() + b.size());
    }
}
bool open(Book &b, const std::vector<uint8_t> &file, int64_t created)
{
    std::copy(file.begin(), file.end(), b.buffer());
    return b.load(file.size(), created);
}

}  // namespace

TEST(test_history_file)
{
    static Book b;
    std::vector<uint8_t> file;
    CHECK(!open(b, file, 111) && all(b).empty() && b.change() == Book::Change::None);
    Entry p = make(Kind::Printed, kNow, kA2);
    p.mark = ch::kFailed | ch::kRefill;
    p.delta_dg = -314;
    p.left_g = 742;
    p.layer = 84;
    p.layers = 210;
    p.set_name("Halterung für die große Schreibtischlampe, Teil 2");
    CHECK(strlen(p.name) == 40 && !strncmp(p.name, "Halterung für die große Schreibtischla", 38));
    Entry cut;
    cut.set_name("0123456789012345678901234567890123456789ü");   // 42 bytes, the last character does not fit
    CHECK(!strcmp(cut.name, "0123456789012345678901234567890123456789"));
    cut.set_name("012345678901234567890123456789012345678ü");
    CHECK(!strcmp(cut.name, "012345678901234567890123456789012345678"));
    cut.set_name("ü");
    CHECK(!strcmp(cut.name, "ü"));
    b.add(p);
    CHECK(b.change() == Book::Change::Rewrite);
    save(b, file);

    CHECK(open(b, file, 111) && b.change() == Book::Change::None);
    Entry m = make(Kind::Moved, 0);   // no clock
    strcpy(m.from, "Trockenbox");
    strcpy(m.to, "Regal");
    m.place = 3;
    b.add(m);
    b.add(make(Kind::None, kNow));   // nothing to say
    CHECK(b.change() == Book::Change::Append);
    save(b, file);
    CHECK(open(b, file, 111));
    std::vector<Entry> l = all(b);
    CHECK(l.size() == 2 && l[0].kind == Kind::Printed && l[0].time == kNow && l[0].mark == p.mark && l[0].slot == kA2 && l[0].delta_dg == -314 &&
          l[0].left_g == 742 && l[0].layer == 84 && l[0].layers == 210 && !strcmp(l[0].name, p.name) && l[0].temp == ch::kNoValue && l[0].from[0] == '\0');
    CHECK(l[1].kind == Kind::Moved && l[1].time == 0 && !strcmp(l[1].from, "Trockenbox") && !strcmp(l[1].to, "Regal") && l[1].place == 3 &&
          l[1].from_place == ch::kNoValue);

    // The file of another spool with this number, nonsense, a file that was cut off
    CHECK(!open(b, file, 112) && all(b).empty());
    b.add(m);
    CHECK(b.change() == Book::Change::Rewrite && all(b).size() == 1);
    CHECK(!open(b, std::vector<uint8_t>(700, 0x20), 111) && all(b).empty());
    for (size_t n = 0; n < file.size(); n++) {
        CHECK(open(b, {file.begin(), file.begin() + static_cast<long>(n)}, 111) == (n >= 12 + size_t{file[12]}));
        CHECK(all(b).size() <= 1 && (b.size() == n || n < 12 || b.change() == Book::Change::Rewrite));
    }
    for (size_t i = 12; i < file.size(); i++) {   // any broken byte: no crash, no endless loop
        for (const uint8_t v : {0, 1, 7, 127, 255}) {
            std::vector<uint8_t> bad = file;
            bad[i] = v;
            open(b, bad, 111);
            CHECK(all(b).size() <= 40);
        }
    }

    // Changed afterwards, also longer than before
    CHECK(open(b, file, 111));
    b.each([](Entry &e) {
        if (e.kind != Kind::Printed) return false;
        e.gross_g = 19999;
        return true;
    });
    CHECK(b.change() == Book::Change::Rewrite && b.size() == file.size() + 3);
    save(b, file);
    CHECK(open(b, file, 111) && all(b).size() == 2 && all(b)[0].gross_g == 19999 && !strcmp(all(b)[1].from, "Trockenbox"));
}

// About a hundred entries fit, the oldest ones make room in one go, everything else is only appended.
TEST(test_history_full)
{
    static Book b;
    std::vector<uint8_t> file;
    int rewrites = 0;
    size_t least = SIZE_MAX;
    for (int i = 0; i < 1000; i++) {
        open(b, file, 5);
        Entry e = make(i % 3 == 0 ? Kind::Printed : i % 3 == 1 ? Kind::Loaded : Kind::Dried, kNow + i * 3600, kA1);
        if (i % 3 == 0) e.set_name("Gehäuse Oberteil v3"), e.delta_dg = -412, e.left_g = 600, e.layer = e.layers = 210;
        if (i % 3 == 1) strcpy(e.from, "Keller Regal oben links"), e.from_place = 12;
        if (i % 3 == 2) e.minutes = 360, e.temp = 65, e.rh_before = 34, e.rh_after = 22;
        b.add(e);
        rewrites += b.change() == Book::Change::Rewrite;
        save(b, file);
        CHECK(file.size() <= Book::kMax);
        const std::vector<Entry> l = all(b);
        CHECK(l.back().time == e.time && l.back().kind == e.kind);
        for (size_t k = 1; k < l.size(); k++) CHECK(l[k].time == l[k - 1].time + 3600);
        if (i > 200) least = std::min(least, l.size());
    }
    CHECK(least >= 85 && rewrites < 40);
    // The largest entry there is
    Entry big = make(Kind::Moved, kNow, kA1);
    big.delta_dg = big.left_g = big.gross_g = big.minutes = big.temp = big.rh_before = big.rh_after = big.rh_min = big.rh_avg = big.rh_max = big.layer = big.layers =
        big.count = big.count_before = big.place = big.from_place = big.ref = big.dried = INT32_MAX;
    memset(big.name, 'n', sizeof(big.name) - 1);
    memset(big.from, 'f', sizeof(big.from) - 1);
    memset(big.to, 't', sizeof(big.to) - 1);
    b.add(big);
    CHECK(all(b).back().ref == INT32_MAX && strlen(all(b).back().to) == 31 && strlen(all(b).back().name) == 40);
}

TEST(test_history_changes)
{
    core::Spool s;
    s.label_g = 1000;
    s.empty_g = 195;
    strcpy(s.location, "Regal");
    s.place = 3;
    std::vector<Entry> l;
    const auto compare = [&](const core::Spool &now, bool undone = false) {
        l.clear();
        ch::compare(s, now, undone, [&](const Entry &e) { l.push_back(e); });
        return l.size();
    };
    Entry e = ch::created(s);
    CHECK(e.kind == Kind::Created && e.left_g == 1000 && e.count == ch::kNoValue && !strcmp(e.to, "Regal") && e.place == 3);
    e = ch::created(s, 40);
    CHECK(e.kind == Kind::TakenOff && e.ref == 40);

    core::Spool n = s;
    strcpy(n.note, "x");
    n.weigh_needed = true;
    n.out = true;
    CHECK(compare(n) == 0);           // not worth an entry; into the AMS is told by the slot
    n = s;
    n.used_dg = 310;
    CHECK(compare(n) == 0);           // a print: usage.cpp knows its name
    s.used_dg = 310;
    n.used_dg = 0;
    n.gross_g = 1100;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Weighed && l[0].gross_g == 1100 && l[0].left_g == 905 && l[0].delta_dg == -640);
    n.empty_g = -1;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Weighed && l[0].left_g == ch::kNoValue && l[0].delta_dg == ch::kNoValue);
    ch::compare(n, s, true, [&](const Entry &x) { e = x; });
    CHECK(e.kind == Kind::WeighUndone && e.left_g == 969 && e.gross_g == ch::kNoValue);
    n = s;
    n.label_g = 750;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Adjusted && l[0].delta_dg == -2500 && l[0].left_g == 719);
    n = s;
    n.used_dg = 0;                    // "mark as weighed"
    CHECK(compare(n) == 1 && l[0].kind == Kind::Adjusted && l[0].delta_dg == 310);

    n = s;
    strcpy(n.location, "Kiste");
    n.place = 0;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Moved && !strcmp(l[0].from, "Regal") && l[0].from_place == 3 && !strcmp(l[0].to, "Kiste") && l[0].place == ch::kNoValue);
    n = s;
    n.location[0] = '\0';
    n.place = 0;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Moved && l[0].to[0] == '\0');
    s.out = true;
    n = s;
    n.out = false;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Stored && !strcmp(l[0].to, "Regal") && l[0].place == 3 && l[0].from[0] == '\0');
    n.place = 4;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Moved && l[0].place == 4);
    n.dried = 1798500000;
    n.gross_g = 1000;
    CHECK(compare(n) == 3 && l[1].kind == Kind::Dried && l[1].mark == ch::kByHand && l[1].dried == 1798500000 / 60);

    n = s;
    n.archived = true;
    n.gross_g = n.empty_g;
    n.used_dg = 0;
    n.location[0] = '\0';
    CHECK(compare(n) == 1 && l[0].kind == Kind::Emptied && l[0].left_g == 969);
    ch::compare(n, s, false, [&](const Entry &x) { e = x; });
    CHECK(e.kind == Kind::Reused && e.left_g == 969);
    s = {};
    s.count = 3;
    n = s;
    n.count = 5;
    CHECK(compare(n) == 1 && l[0].kind == Kind::Counted && l[0].count_before == 3 && l[0].count == 5);
}

// The humidity comes from the course that is recorded anyway: only what was measured in a cold AMS.
TEST(test_history_air)
{
    constexpr int64_t kStep = core::autodry::History::kStepS;
    static Book b;
    core::autodry::History h;
    const ch::Course course = [&](uint16_t slot) { return core::slot::unit_of(slot) == 0 ? &h : nullptr; };
    // 24 h at 34 %, 6 h heating (reads 10 %), 2 h cooling (15 %), then 22 %
    const int64_t start = kNow + 48 * kStep, end = start + 12 * kStep;
    int64_t t = kNow;
    for (; t < start; t += kStep) h.add(t, 34, false);
    for (; t < end; t += kStep) h.add(t, 10, true);

    open(b, {}, 1);
    Entry in = make(Kind::Loaded, kNow, kA1);
    strcpy(in.from, "Regal");
    b.add(in);
    Entry d = make(Kind::Dried, end, kA1);
    d.minutes = 360;
    CHECK(ch::add_air(d, b, course) && d.rh_before == 34 && d.rh_after == ch::kNoValue);
    b.add(d);
    for (; t < end + 4 * kStep; t += kStep) h.add(t, 15, false);
    d = all(b)[1];
    CHECK(!ch::add_air(d, b, course));             // still warm
    for (; t < end + 40 * kStep; t += kStep) h.add(t, t < end + 6 * kStep ? 22 : 24, false);
    CHECK(ch::add_air(d, b, course) && d.rh_after == 22 && !ch::add_air(d, b, course));
    CHECK(ch::before_drying(h, kNow - 100) == -1 && ch::after_drying(h, start - 3 * kStep) == -1);   // nothing recorded; the next drying began
    CHECK(ch::after_drying(h, kNow - 30 * kStep) == -1 && ch::after_drying(h, t) == -1);

    // Taken out: how long it was in there, and how damp, without the hours that were hot
    Entry out = make(Kind::Unloaded, t, kA1);
    CHECK(ch::add_air(out, b, course) && out.minutes == 100 * 30 && out.rh_min == 22 && out.rh_max == 34 && out.rh_avg == 30 && out.mark == 0);
    Entry other = make(Kind::Unloaded, t, kA2);    // no word about its beginning
    CHECK(!ch::add_air(other, b, course) && other.minutes == ch::kNoValue);

    // Once a week, as long as it stays: only what is new
    Entry week;
    CHECK(!ch::stay_due(b, kA1, t, week));
    for (; t < kNow + ch::kStayS; t += kStep) h.add(t, 40, false);
    CHECK(ch::stay_due(b, kA1, t, week) && ch::add_air(week, b, course) && week.minutes == ch::kStayS / 60 && week.rh_max == 40);
    b.add(week);
    CHECK(!ch::stay_due(b, kA1, t + 3600, week));
    for (; t < kNow + 2 * ch::kStayS; t += kStep) h.add(t, 28, false);
    CHECK(ch::stay_due(b, kA1, t, week) && ch::add_air(week, b, course) && week.minutes == 2 * ch::kStayS / 60 && week.rh_min == 28);
    CHECK(week.rh_max == 28 || week.rh_max == 40);
    b.add(week);
    out = make(Kind::Unloaded, t + 7200, kA1);
    CHECK(ch::add_air(out, b, course) && out.minutes == (2 * ch::kStayS + 7200) / 60);
    b.add(out);
    CHECK(b.inside(kA1).since == 0);

    // In it when the recording began, or the beginning is no longer in the file: at least that long
    open(b, {}, 1);
    CHECK(ch::stay_due(b, kA2, kNow, week) && week.minutes == ch::kNoValue && !ch::add_air(week, b, course));
    b.add(week);
    CHECK(!ch::stay_due(b, kA2, kNow + 60, week));
    out = make(Kind::Unloaded, kNow + 86400, kA2);
    CHECK(ch::add_air(out, b, course) && out.minutes == 1440 && out.mark == ch::kAtLeast);
    CHECK(out.rh_avg == ch::kNoValue);   // longer ago than the recorded course
    week = make(Kind::Stay, kNow + ch::kStayS, kA2);
    week.minutes = 30 * 1440;
    open(b, {}, 1);
    b.add(week);
    CHECK(b.inside(kA2).since == week.time - 30 * 86400 && b.inside(kA2).told == week.time && !b.inside(kA2).at_least);
    // The external spool holder has no humidity; moved into another slot: another stay
    open(b, {}, 1);
    b.add(make(Kind::Loaded, kNow, kExt));
    out = make(Kind::Unloaded, kNow + 600, kExt);
    CHECK(ch::add_air(out, b, course) && out.minutes == 10 && out.rh_avg == ch::kNoValue);
    CHECK(!ch::stay_due(b, kExt, kNow + 30 * 86400, week));
    b.add(make(Kind::Loaded, kNow + 700, kA1));
    CHECK(b.inside(kExt).since == 0 && b.inside(kA1).since == kNow + 700);
}

TEST(test_history_json)
{
    Entry e = make(Kind::Printed, kNow, kA1);
    e.delta_dg = -314;
    e.mark = ch::kFailed | ch::kEstimated;
    e.set_name("Halter");
    JsonDocument d;
    ch::to_json(e, d.to<JsonObject>());
    std::string out;
    serializeJson(d, out);
    CHECK(out == R"({"kind":"printed","time":1798500600,"slot":0,"delta_g":-31.4,"name":"Halter","failed":true,"estimated":true})");
    e = make(Kind::Dried, 0, kA2);
    e.mark = ch::kShort | ch::kAtLeast;
    e.rh_before = 34;
    ch::to_json(e, d.to<JsonObject>());
    out.clear();
    serializeJson(d, out);
    CHECK(out == R"({"kind":"dried","slot":1,"rh_before":34,"too_short":true,"at_least":true})");
    for (int k = 1; k <= 16; k++) CHECK(ch::kind_name(static_cast<Kind>(k)) != nullptr);
    CHECK(ch::kind_name(Kind::None) == nullptr && ch::kind_name(static_cast<Kind>(17)) == nullptr);
}
