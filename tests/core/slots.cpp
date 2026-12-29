#include "check.hpp"

// Printer errors: notation, severity, link, comparison of the lists.
TEST(test_hms)
{
    using namespace core::hms;
    char buf[96];
    const Entry auth{0x05000500u, 0x00010007u};
    format(auth, buf, sizeof(buf));
    CHECK(strcmp(buf, "0500_0500_0001_0007") == 0);
    const Entry hex{0x0C000300u, 0x0003000Bu};
    format(hex, buf, sizeof(buf));
    CHECK(strcmp(buf, "0C00_0300_0003_000B") == 0);   // upper case as in the wiki
    format(hex, buf, 10);                               // truncated but terminated
    CHECK(strlen(buf) == 9);
    format_error(0x0300400Cu, buf, sizeof(buf));
    CHECK(strcmp(buf, "0300_400C") == 0);
    wiki_url(auth, "en", buf, sizeof(buf));
    CHECK(strcmp(buf, "https://e.bambulab.com/index.php?e=0500050000010007&s=device_hms&lang=en") == 0);
    const Entry feed{0x07002300u, 0x00020025u};   // AMS A slot 4, feed resistance
    wiki_url(feed, "de", buf, sizeof(buf));
    CHECK(strcmp(buf, "https://e.bambulab.com/index.php?e=0700230000020025&s=device_hms&lang=de") == 0);
    wiki_url(feed, "de", buf, 20);                  // truncated but terminated
    CHECK(strlen(buf) == 19);
    format(feed, buf, sizeof(buf));
    CHECK(strcmp(buf, "0700_2300_0002_0025") == 0);
    const Entry unit_b{0x07010100u, 0x00020002u};   // AMS B as a whole
    const Entry ht{0x18012000u, 0x00020025u};
    int unit = -9, tray = -9;
    CHECK(ams_place(feed, &unit, &tray) && unit == 0 && tray == 3);
    CHECK(ams_place(unit_b, &unit, &tray) && unit == 1 && tray == -1);
    CHECK(ams_place(ht, &unit, &tray) && unit == 129 && tray == 0);
    CHECK(!ams_place(auth, &unit, &tray));

    CHECK(level(0x00010007u) == Level::Fatal);
    CHECK(level(0x00020001u) == Level::Serious);
    CHECK(level(0x00030001u) == Level::Common);
    CHECK(level(0x00040001u) == Level::Info);
    CHECK(level(0x00000001u) == Level::Unknown);
    CHECK(level(0x00050001u) == Level::Unknown);
    CHECK(strcmp(level_name(Level::Serious), "serious") == 0);
    CHECK(strcmp(level_name(Level::Unknown), "unknown") == 0);
    CHECK(wakes(Level::Fatal) && !wakes(Level::Serious) && !wakes(Level::Common) && !wakes(Level::Info));

    const Entry info{0x07000100u, 0x00040002u}, common{0x07000200u, 0x00030001u}, serious{0x12000100u, 0x00020002u};
    CHECK(worst(nullptr, 0) == Level::Unknown);
    const Entry l1[] = {info, common};
    CHECK(worst(l1, 2) == Level::Common);
    const Entry l2[] = {info, serious, common};
    CHECK(worst(l2, 3) == Level::Serious);
    const Entry l3[] = {info};
    CHECK(worst(l3, 1) == Level::Info);

    const Entry a[] = {info, common}, b[] = {common, info}, c[] = {common, serious};
    CHECK(same(a, 2, b, 2));
    CHECK(!same(a, 2, c, 2));
    CHECK(!same(a, 2, a, 1));
    CHECK(same(nullptr, 0, nullptr, 0));
    Level w = Level::Info;
    CHECK(!has_new(a, 2, b, 2, &w));
    CHECK(has_new(a, 2, c, 2, &w) && w == Level::Serious);   // only the serious one is new
    CHECK(has_new(nullptr, 0, l1, 2, &w) && w == Level::Common);
    CHECK(!has_new(l2, 3, l1, 2));                            // only some gone: nothing new
}

TEST(test_extruder)
{
    using namespace core::extruder;
    // Older printers: tray_now
    CHECK(active(-1, nullptr, 0, -1) == kNone);
    CHECK(active(-1, nullptr, 0, 255) == kNone);
    CHECK(active(-1, nullptr, 0, 5) == 0x0101);      // AMS-B, slot 2
    CHECK(active(-1, nullptr, 0, 0) == 0x0000);
    CHECK(active(-1, nullptr, 0, 254) == 0xFE00);    // external spool
    CHECK(active(-1, nullptr, 0, 128) == 0x8000);    // AMS HT-A
    // H2: current extruder from state, slot from snow, loaded according to info bit 1
    Info ex[2];
    ex[0].id = 0; ex[0].snow = 0x0301; ex[0].info = 0x4B;
    ex[1].id = 1; ex[1].snow = 0xFEFF; ex[1].info = 0x58;
    CHECK(active(2, ex, 2, 3) == 0x0301);            // extruder 0: AMS-D, slot 2 (tray_now not used)
    CHECK(active(0x12, ex, 2, 3) == kNone);          // extruder 1: nothing loaded
    ex[1].snow = 0xFF00; ex[1].info = 0x02;
    CHECK(active(0x12, ex, 2, -1) == 0xFF00);        // extruder 1: external spool 255
    ex[0].info = 0x49;                               // bit 1 off: nothing in the extruder
    CHECK(active(2, ex, 2, -1) == kNone);
    ex[0].info = 0x4B; ex[0].snow = 0x80FF;          // slot 0xFF: none
    CHECK(active(2, ex, 2, -1) == kNone);
    ex[0].snow = 0x8000;
    CHECK(active(2, ex, 2, -1) == 0x8000);           // AMS HT-A
    CHECK(active(0x22, ex, 2, -1) == kNone);         // extruder 2 not reported
    // Both nozzles at once: what is loaded in each, whichever is active.
    const extruder::Info both[] = {{0, 0x0102, 0x2}, {1, 0x8000, 0x2}};
    CHECK(extruder::loaded(both, 2, extruder::kRight) == 0x0102 && extruder::loaded(both, 2, extruder::kLeft) == 0x8000);
    const extruder::Info half[] = {{0, 0x0102, 0x0}, {1, 0xFFFF, 0x2}};
    CHECK(extruder::loaded(half, 2, extruder::kRight) == extruder::kNone && extruder::loaded(half, 2, extruder::kLeft) == extruder::kNone);
    CHECK(extruder::loaded(both, 1, extruder::kLeft) == extruder::kNone);
}

TEST(test_filament)
{
    namespace fil = core::filament;
    auto spool = [](const char *mat, const char *sub = "", int lo = 0, int hi = 0) {
        core::Spool s;
        std::snprintf(s.material, sizeof(s.material), "%s", mat);
        std::snprintf(s.subtype, sizeof(s.subtype), "%s", sub);
        s.nozzle_min_c = static_cast<int16_t>(lo);
        s.nozzle_max_c = static_cast<int16_t>(hi);
        return s;
    };
    const fil::Current petg{"PETG", "GFG99", 220, 270};
    const fil::Current basic{"PLA", "GFA00", 190, 230};
    fil::Setting o;
    // PLA spool in a slot that reports PETG: neither the profile nor the temperatures of PETG
    CHECK(fil::setting_for(spool("PLA"), petg, o));
    CHECK(strcmp(o.type, "PLA") == 0 && strcmp(o.idx, "GFL99") == 0 && o.temp_min == 190 && o.temp_max == 240);
    // Same material: the printer's more specific profile stays, type without "+"
    CHECK(fil::setting_for(spool("PLA+", "Matt"), basic, o));
    CHECK(strcmp(o.type, "PLA") == 0 && strcmp(o.idx, "GFA00") == 0 && o.temp_max == 230);
    // "PLA+" left over in the slot: a PLA spool makes it "PLA", the profile stays; a PLA+ spool keeps it
    const fil::Current plus{"PLA+", "GFTEST1", 200, 230};
    CHECK(fil::setting_for(spool("PLA"), plus, o));
    CHECK(strcmp(o.type, "PLA") == 0 && strcmp(o.idx, "GFTEST1") == 0 && o.temp_min == 200 && o.temp_max == 230);
    CHECK(fil::setting_for(spool("pla+"), plus, o) && strcmp(o.type, "PLA+") == 0 && strcmp(o.idx, "GFTEST1") == 0);
    CHECK(fil::setting_for(spool("PA"), plus, o) && strcmp(o.type, "PA") == 0 && strcmp(o.idx, "GFN99") == 0);
    // No profile in the slot: the generic one instead of an empty one
    CHECK(fil::setting_for(spool("PLA"), {"PLA+", "", 0, 0}, o));
    CHECK(strcmp(o.type, "PLA") == 0 && strcmp(o.idx, "GFL99") == 0 && o.temp_min == 190 && o.temp_max == 240);
    // The spool's temperatures take precedence
    CHECK(fil::setting_for(spool("PLA", "", 205, 225), petg, o));
    CHECK(strcmp(o.idx, "GFL99") == 0 && o.temp_min == 205 && o.temp_max == 225);
    // CF is a material of its own, also as a subtype
    CHECK(fil::setting_for(spool("PLA", "CF"), basic, o) && strcmp(o.type, "PLA-CF") == 0);
    CHECK(fil::setting_for(spool("petg-cf"), petg, o) && strcmp(o.idx, "GFG98") == 0);
    CHECK(fil::setting_for(spool("PLA"), {"PLA-CF", "GFL98", 190, 240}, o) && strcmp(o.idx, "GFL99") == 0);
    // Empty slot: generic profile
    CHECK(fil::setting_for(spool("ASA"), {}, o) && strcmp(o.idx, "GFB98") == 0 && o.temp_min == 240);
    // Unknown: do not guess; if the printer reports the same, it stays
    CHECK(!fil::setting_for(spool("PAHT-CF"), petg, o));
    CHECK(!fil::setting_for(spool("PLA-GF"), basic, o));
    CHECK(!fil::setting_for(spool("Wood"), {}, o));
    CHECK(fil::setting_for(spool("PAHT-CF"), {"PAHT-CF", "GFN04", 260, 290}, o) && strcmp(o.idx, "GFN04") == 0);
    // The spool's own profile takes precedence; the type comes from the material
    core::Spool own = spool("PETG", "HF");
    std::snprintf(own.profile_id, sizeof(own.profile_id), "P1234567");
    CHECK(fil::setting_for(own, petg, o) && strcmp(o.idx, "P1234567") == 0 && strcmp(o.type, "PETG") == 0 && o.temp_min == 220);
    CHECK(fil::setting_for(own, {"PETG", "P1234567", 235, 255}, o) && o.temp_min == 235 && o.temp_max == 255);
    CHECK(fil::setting_for(own, {"PETG+", "P1234567", 235, 255}, o) && strcmp(o.type, "PETG") == 0 && o.temp_min == 235);
    core::Spool rare = spool("PPS");
    std::snprintf(rare.profile_id, sizeof(rare.profile_id), "P7654321");
    CHECK(!fil::setting_for(rare, petg, o));   // no temperatures known
    rare.nozzle_min_c = 300;
    rare.nozzle_max_c = 330;
    CHECK(fil::setting_for(rare, petg, o) && strcmp(o.type, "PPS") == 0 && o.temp_max == 330);
}

TEST(test_cali)
{
    namespace cal = core::cali;
    auto t = std::make_unique<cal::Table>();
    const auto feed = [&](const char *json) {
        JsonDocument d;
        CHECK(!deserializeJson(d, json));
        return t->apply(d.as<JsonObjectConst>());
    };
    CHECK(feed(R"({"command":"extrusion_cali_get","filament_id":"","nozzle_diameter":"0.4","reason":"","result":"success","filaments":[
        {"cali_idx":4,"extruder_id":1,"filament_id":"GFG99","k_value":"0.020000","name":"PETG Test","nozzle_diameter":"0.4","nozzle_id":"HS00-0.4"},
        {"cali_idx":5,"extruder_id":1,"filament_id":"GFB99","k_value":"0.026000","name":"ABS eins","nozzle_diameter":"0.4","nozzle_id":"HS00-0.4"},
        {"cali_idx":6,"extruder_id":1,"filament_id":"GFB99","k_value":"0.023000","name":"ABS zwei","nozzle_diameter":"0.4","nozzle_id":"HH00-0.4"},
        {"cali_idx":0,"extruder_id":0,"filament_id":"GFB99","k_value":"0.026000","name":"ABS eins","nozzle_diameter":"0.4","nozzle_id":"HS00-0.4"}]})"));
    CHECK(t->size() == 4 && (*t)[2].flow == 'H' && (*t)[0].k_e6 == 20000);
    // Different diameter: "not found" is an empty table, the other rows stay
    CHECK(feed(R"({"nozzle_diameter":"0.6","reason":"Not find","result":"fail","filaments":[]})") && t->size() == 4);
    CHECK(!feed(R"({"nozzle_diameter":"0.6","reason":"verification failed","result":"fail"})") && t->size() == 4);

    core::KChoice c;
    c.extruder = 1;
    c.k_e6 = 26000;
    std::snprintf(c.name, sizeof(c.name), "ABS eins");
    const cal::Row *r = t->find("GFB99", c);
    CHECK(r != nullptr && r->idx == 5);
    CHECK(t->find("GFG99", c) == nullptr);
    c.extruder = 0;
    CHECK(t->find("GFB99", c) != nullptr && t->find("GFB99", c)->idx == 0);
    std::snprintf(c.name, sizeof(c.name), "umbenannt");
    CHECK(t->find("GFB99", c) != nullptr);        // same value is enough
    c.k_e6 = 30000;
    CHECK(t->find("GFB99", c) == nullptr);
    CHECK(t->by_idx(5, "GFB99", -1) != nullptr && t->by_idx(5, "GFG99", -1) == nullptr && t->by_idx(-1, "GFB99", 0) == nullptr);
    // Read again: replaces this diameter
    CHECK(feed(R"({"nozzle_diameter":"0.4","result":"success","filaments":[{"cali_idx":9,"filament_id":"GFG99","k_value":0.02,"name":"x"}]})"));
    CHECK(t->size() == 1 && (*t)[0].idx == 9 && (*t)[0].extruder == 0 && strcmp((*t)[0].diameter, "0.4") == 0);

    // Which entry applies? Right 0.4 standard, left 0.6 High Flow installed
    cal::Nozzle noz[2] = {{'S', "0.4"}, {'H', "0.6"}};
    core::KChoice k[3];
    k[0].extruder = 1; k[0].flow = 'H'; std::snprintf(k[0].diameter, 5, "0.6");
    k[1].extruder = 0;
    k[2].extruder = 0; std::snprintf(k[2].diameter, 5, "0.6");
    CHECK(cal::pick(k, 3, 0, noz, 2, -1, 0) == 1 && cal::pick(k, 3, 0, noz, 2, -1, 1) == 0);
    CHECK(cal::pick(k, 3, 0, noz, 2, 1, 0) == 0 && cal::pick(k + 1, 2, 0, noz, 2, 1, 0) == -1);
    CHECK(cal::pick(k + 2, 1, 0, noz, 2, -1, 0) == -1);   // different nozzle installed
    CHECK(cal::pick(k, 0, 0, noz, 2, -1, 0) == -1);
    // Profiles of another printer do not apply here
    CHECK(cal::pick(k, 3, 1, noz, 2, -1, 0) == -1);
    CHECK(cal::tray_id(2, 1) == 9 && cal::tray_id(128, 0) == 128 && cal::tray_id(254, 0) == 254);
    char dia[5];
    cal::diameter_text(0.4f, dia);
    CHECK(strcmp(dia, "0.4") == 0 && cal::flow_of("HH01") == 'H' && cal::flow_of("") == 'S');

    // Fields on the spool: round trip, errors
    core::Spool s;
    JsonDocument d;
    deserializeJson(d, R"({"material":"PETG","profile_id":"GFG99","k":[{"extruder":1,"flow":"S","diameter":"0.4","k":0.02,"name":"Ein Name mit über 31 Zeichen Länge ä"}]})");
    CHECK(!core::from_json(d.as<JsonObjectConst>(), s, false));
    CHECK(s.k_count == 1 && s.k[0].k_e6 == 20000 && strlen(s.k[0].name) <= 31 && strcmp(s.profile_id, "GFG99") == 0);
    JsonDocument o;
    core::to_json(s, o.to<JsonObject>());
    core::Spool b;
    CHECK(!core::from_json(o.as<JsonObjectConst>(), b, false) && core::same_print_setting(s, b));
    b.k[0].k_e6++;
    CHECK(!core::same_print_setting(s, b));
    // The first color and the material are included, the note and further colors are not (the printer knows only one).
    b = s;
    s.color_count = b.color_count = 2;
    b.colors[1] = 0x112233;
    strcpy(b.note, "anders");
    CHECK(core::same_print_setting(s, b));
    b.colors[0] = 0x112233;
    CHECK(!core::same_print_setting(s, b));
    b = s;
    b.color_count = 0;
    CHECK(!core::same_print_setting(s, b));
    b = s;
    strcpy(b.material, "ABS");
    CHECK(!core::same_print_setting(s, b));
    b = s;
    strcpy(b.subtype, "CF");
    CHECK(!core::same_print_setting(s, b));
    for (const char *bad : {R"({"k":[{"diameter":"0.4","k":0}]})", R"({"k":[{"diameter":"4","k":0.02}]})", R"({"k":5})", R"({"profile_id":"../x"})",
                            R"({"k":[{"diameter":"0.4","k":0.02},{"diameter":"0.4","k":0.03}]})",
                            R"({"k":[{"diameter":"0.4","k":0.02,"printer":3}]})"}) {
        JsonDocument x;
        deserializeJson(x, bad);
        CHECK(static_cast<bool>(core::from_json(x.as<JsonObjectConst>(), s, false)));
    }
    CHECK(s.k_count == 1);
}

// A printer with 4 slots to play through: one report per second.
struct StageRig {
    staging::Tracker t;
    staging::Slot s[4];
    int64_t now = 1000000;
    std::vector<staging::Event> ev;
    StageRig()
    {
        for (int i = 0; i < 4; i++) s[i].slot = static_cast<uint16_t>(i);
    }
    void run(int seconds)
    {
        for (int i = 0; i < seconds; i++) {
            staging::Event out[staging::kMaxEvents];
            const int n = t.observe(s, 4, now, out);
            for (int k = 0; k < n; k++) ev.push_back(out[k]);
            now += 1000000;
        }
    }
    bool one(staging::Event::Kind kind, uint32_t spool, uint16_t slot)
    {
        const bool ok = ev.size() == 1 && ev[0].kind == kind && ev[0].spool == spool && ev[0].slot == slot;
        ev.clear();
        return ok;
    }
    bool none()
    {
        const bool ok = ev.empty();
        ev.clear();
        return ok;
    }
};

TEST(test_slot)
{
    using namespace core::slot;
    // First printer: the same number as at the printer (stored assignments remain valid)
    CHECK(make(0, 1, 3) == 259 && make(0, kExternal, 1) == 0xFF01 && make(0, 128, 0) == 0x8000);
    const uint16_t s = make(2, 1, 3);
    CHECK(s == 0x0123 && printer_of(s) == 2 && unit_of(s) == 1 && tray_of(s) == 3 && !external(s));
    CHECK(external(make(1, kExternal, 0)) && !external(kNone));
    CHECK(from_printer(259, 0) == 259 && from_printer(259, 1) == 0x0113 && from_printer(kNone, 1) == kNone);
    // Names as on the printer's display.
    const auto called = [](uint16_t slot) { char n[12]; core::slot::name(slot, n, sizeof(n)); return std::string(n); };
    const auto unit = [](int id) { char n[12]; core::slot::unit_name(id, n, sizeof(n)); return std::string(n); };
    CHECK(called(0x0000) == "A1" && called(0x0103) == "B4" && called(make(1, 2, 2)) == "C3" && called(0x8000) == "HT-A" && called(0x8100) == "HT-B" && called(0xFF01) == "Ext 2");
    CHECK(unit(0) == "AMS-A" && unit(2) == "AMS-C" && unit(128) == "AMS HT-A" && unit(129) == "AMS HT-B");
    CHECK(valid(s) && valid(0) && !valid(kNone) && !valid(0x0130) && !valid(0x0104));
    // All slots of all printers differ
    std::set<uint16_t> all;
    int n = 0;
    for (int p = 0; p < kMaxPrinters; p++) {
        for (int u : {0, 1, 2, 3, 128, 135, 255}) {
            for (int t = 0; t < 4; t++, n++) all.insert(make(p, u, t));
        }
    }
    CHECK(all.size() == static_cast<size_t>(n) && all.count(kNone) == 0);
}

// Two printers, one hand: each printer reports only its own slots.
TEST(test_staging_two)
{
    using namespace core::staging;
    using K = Event::Kind;
    Hand hand;
    StageRig a, b;
    a.t.share(&hand);
    b.t.share(&hand);
    for (int i = 0; i < 4; i++) b.s[i].slot = core::slot::make(1, 0, i);
    const auto both = [&](int seconds) {
        for (int i = 0; i < seconds; i++) {
            a.run(1);
            b.now = a.now;
            b.run(1);
        }
    };
    a.s[0].filled = true;
    a.s[0].assigned = 7;
    both(5);
    CHECK(a.none() && b.none());
    // Taken out of printer 1, inserted into printer 2
    a.s[0].filled = false;
    both(5);
    CHECK(a.one(K::Removed, 7, 0) && b.none());
    CHECK(b.t.info(b.now).spool == 7 && b.t.info(b.now).slot == kNoSlot);
    b.s[2].filled = true;
    both(8);
    CHECK(a.none() && b.one(K::Assign, 7, core::slot::make(1, 0, 2)));
    CHECK(a.t.info(a.now).spool == 0);
    // Taken out and put back: afterwards nothing is pending at the other printer
    a.s[0].assigned = 0;
    a.s[1].filled = true;
    a.s[1].assigned = 9;
    both(3);
    a.ev.clear();
    a.s[1].filled = false;
    both(5);
    CHECK(a.one(K::Removed, 9, 1));
    a.s[1].filled = true;
    both(2);
    b.s[3].filled = true;
    both(10);
    CHECK(a.none() && b.none());
    // A scan applies to both, the one that is filled first gets the spool
    a.t.scanned(11, a.now);
    a.s[2].filled = true;
    both(8);
    CHECK(a.one(K::Assign, 11, 2) && b.none());
    // Connection to one printer lost: the hand stays
    b.t.scanned(12, a.now);
    b.t.reset();
    CHECK(a.t.info(a.now).spool == 12);
}

TEST(test_staging)
{
    using namespace core::staging;
    using K = Event::Kind;
    {   // Scan, insert: only after reading and 5 s of quiet
        StageRig r;
        r.s[0].filled = true;
        r.t.scanned(7, r.now);
        r.run(3);
        CHECK(r.none());                       // slot 1 was already occupied before connecting
        CHECK(r.t.info(r.now).spool == 7 && r.t.info(r.now).slot == kNoSlot);
        r.s[2].filled = r.s[2].reading = true;
        r.run(10);
        CHECK(r.none() && r.t.pending(2) && r.t.info(r.now).slot == 2);
        r.s[2].reading = false;
        r.run(5);
        CHECK(r.none());
        r.run(1);
        CHECK(r.one(K::Assign, 7, 2));
        CHECK(r.t.info(r.now).spool == 0 && !r.t.pending(2));
        r.s[2].assigned = 7;
        r.s[3].filled = true;                  // the next spool without a scan gets nothing
        r.run(20);
        CHECK(r.none());
    }
    {   // Deadline expired
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.run(121);
        CHECK(r.t.info(r.now).spool == 0);
        r.s[1].filled = true;
        r.run(20);
        CHECK(r.none());
        r.s[1].filled = false;                 // weighing extends the deadline
        r.t.scanned(7, r.now);
        r.run(100);
        r.t.touch(7, r.now);
        r.t.touch(8, r.now);
        r.run(100);
        r.s[1].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 7, 1));
    }
    {   // An unknown tag was scanned after it: that spool is no longer the one in the hand
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.t.put_down();
        CHECK(r.t.info(r.now).spool == 0);
        r.s[1].filled = true;
        r.run(20);
        CHECK(r.none());
        r.t.scanned(8, r.now);                 // the next one counts as always
        r.s[2].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 8, 2));
        r.t.scanned(9, r.now);                 // already in the slot when the other tag comes: still assigned
        r.s[3].filled = r.s[3].reading = true;
        r.run(3);
        r.t.put_down();
        r.s[3].reading = false;
        r.run(7);
        CHECK(r.one(K::Assign, 9, 3));
    }
    {   // Remove: reported after 3 s, inserted into a different slot
        StageRig r;
        r.s[0].filled = true;
        r.s[0].assigned = 5;
        r.run(3);
        r.s[0].filled = false;
        r.run(3);
        CHECK(r.none());
        r.run(1);
        CHECK(r.one(K::Removed, 5, 0));
        CHECK(r.t.info(r.now).source == Source::Removed);
        r.run(5);
        CHECK(r.none());                       // only once
        r.s[3].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 5, 3));
    }
    {   // Remove and put back into the same slot: the assignment still exists, nothing to do
        StageRig r;
        r.s[0].filled = true;
        r.s[0].assigned = 5;
        r.run(3);
        r.s[0].filled = false;
        r.run(10);
        CHECK(r.one(K::Removed, 5, 0));
        r.s[0].filled = true;
        r.run(10);
        CHECK(r.none() && r.t.info(r.now).spool == 0);
        // ... and after the assignment was removed: assign again
        r.s[0].filled = false;
        r.run(31);
        CHECK(r.one(K::Removed, 5, 0));
        r.s[0].assigned = 0;
        r.run(5);
        r.s[0].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 5, 0));
    }
    {   // Brief glitch of the sensor: neither removed nor inserted
        StageRig r;
        r.s[0].filled = true;
        r.s[0].assigned = 5;
        r.run(3);
        r.t.scanned(7, r.now);
        r.s[0].filled = false;
        r.run(1);
        r.s[0].filled = true;
        r.run(20);
        CHECK(r.none() && r.t.info(r.now).spool == 7);
    }
    {   // Swap: the scanned spool replaces the one that still counts as assigned
        StageRig r;
        r.s[1].filled = true;
        r.s[1].assigned = 5;
        r.run(3);
        r.t.scanned(7, r.now);
        r.s[1].filled = false;
        r.run(8);
        CHECK(r.none());                       // scanned beats removed
        CHECK(r.t.info(r.now).spool == 7);
        r.s[1].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 7, 1));
    }
    {   // First removed, then the new one scanned
        StageRig r;
        r.s[1].filled = true;
        r.s[1].assigned = 5;
        r.run(3);
        r.s[1].filled = false;
        r.run(8);
        CHECK(r.one(K::Removed, 5, 1));
        r.t.scanned(7, r.now);
        r.s[1].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 7, 1));
    }
    {   // A removed spool does not replace an existing assignment
        StageRig r;
        for (int i : {0, 1}) {
            r.s[i].filled = true;
            r.s[i].assigned = 5 + static_cast<uint32_t>(i);
        }
        r.run(3);
        r.s[0].filled = false;
        r.run(5);
        r.s[1].filled = false;
        r.run(5);
        CHECK(r.ev.size() == 2);
        r.ev.clear();
        CHECK(r.t.info(r.now).spool == 6);     // the one removed last
        r.s[0].filled = true;
        r.run(10);
        CHECK(r.none() && r.t.info(r.now).spool == 6);
    }
    {   // Empty slot is reserved for a different spool
        StageRig r;
        r.s[2].assigned = 9;
        r.s[2].reserved = true;
        r.run(5);
        r.t.scanned(7, r.now);
        r.s[2].filled = true;
        r.s[2].reserved = false;               // ams clears the flag in the same report
        r.run(10);
        CHECK(r.none() && r.t.info(r.now).spool == 7);
    }
    {   // Assigned differently during reading (Bambu tag) or by the user
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.s[0].filled = r.s[0].reading = true;
        r.run(4);
        r.s[0].reading = false;
        r.s[0].assigned = 8;
        r.run(10);
        CHECK(r.none() && r.t.info(r.now).spool == 0);
        r.t.scanned(7, r.now);
        r.s[1].filled = true;
        r.run(2);
        r.t.assigned(1, 4);
        r.s[1].assigned = 4;
        r.run(10);
        CHECK(r.none() && r.t.info(r.now).spool == 0);
        r.t.scanned(7, r.now);                 // already assigned itself: report it anyway
        r.s[2].filled = true;
        r.run(2);
        r.s[2].assigned = 7;
        r.run(5);
        CHECK(r.one(K::Assign, 7, 2));
    }
    {   // Unknown Bambu spool: not the removed one, but the scanned one is fine
        StageRig r;
        r.s[0].filled = true;
        r.s[0].assigned = 5;
        r.run(3);
        r.s[0].filled = false;
        r.run(5);
        CHECK(r.one(K::Removed, 5, 0));
        r.s[1].filled = r.s[1].bambu_offer = true;
        r.run(10);
        CHECK(r.none());
        r.t.scanned(7, r.now);
        r.s[2].filled = r.s[2].bambu_offer = true;
        r.run(10);
        CHECK(r.one(K::Assign, 7, 2));
    }
    {   // Two slots at once and shortly after one another
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.s[0].filled = r.s[1].filled = true;
        r.run(10);
        CHECK(r.one(K::Ask, 7, kNoSlot));
        CHECK(r.t.info(r.now).spool == 0);
        r.t.scanned(8, r.now);
        r.s[2].filled = true;
        r.run(2);
        r.s[3].filled = true;
        r.run(10);
        CHECK(r.one(K::Ask, 8, kNoSlot));
    }
    {   // Two spools one after the other, the first one is still being read
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.s[0].filled = r.s[0].reading = true;
        r.run(6);
        r.t.scanned(8, r.now);
        r.s[1].filled = true;
        r.run(6);
        CHECK(r.one(K::Assign, 8, 1));
        r.s[0].reading = false;
        r.run(6);
        CHECK(r.one(K::Assign, 7, 0));
    }
    {   // Pulled out again, into a different slot
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.s[0].filled = true;
        r.run(3);
        r.s[0].filled = false;
        r.run(4);
        CHECK(r.none() && r.t.info(r.now).spool == 7 && r.t.info(r.now).slot == kNoSlot);
        r.s[1].filled = true;
        r.run(7);
        CHECK(r.one(K::Assign, 7, 1));
    }
    {   // Print running: the printing slot runs empty or glitches
        StageRig r;
        r.s[0].filled = r.s[0].in_use = true;
        r.s[0].assigned = 5;
        r.run(3);
        r.s[0].filled = r.s[0].in_use = false; // the extruder changes in the same report
        r.run(10);
        CHECK(r.none() && r.t.info(r.now).spool == 0);
        r.t.scanned(7, r.now);
        r.s[0].filled = r.s[0].in_use = true;
        r.run(10);
        CHECK(r.none());
    }
    {   // Reconnected: the first report is the starting point; unit that disappeared
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.t.reset();
        CHECK(!r.t.warm());
        r.s[0].filled = r.s[1].filled = true;
        r.run(10);
        CHECK(r.none() && r.t.warm() && r.t.info(r.now).spool == 7);
        Event out[kMaxEvents];
        CHECK(r.t.observe(r.s, 2, r.now, out) == 0);   // slots 3 and 4 are missing from the report
        r.s[2].filled = true;
        r.run(10);
        CHECK(r.none());
    }
    {   // Stored or discarded
        StageRig r;
        r.run(3);
        r.t.scanned(7, r.now);
        r.t.forget(8);
        CHECK(r.t.info(r.now).spool == 7);
        r.t.forget(7);
        r.s[0].filled = true;
        r.run(10);
        CHECK(r.none());
    }
}

// Switched on a moment ago, the printer does not know the certificate: which commands are sent once more?
TEST(test_repeat)
{
    using namespace core::signing;
    CHECK(cert_refused(84033545, "") && cert_refused(0, "mqtt message verify failed") && cert_refused(84033545, nullptr));
    CHECK(!cert_refused(0, "") && !cert_refused(0, nullptr) && !cert_refused(0, "success") && !cert_refused(kUnsignedRejected, "Not find"));

    Repeat r;
    Repeat::Item i;
    CHECK(!r.refused(1, 100) && !r.refused(-1, 100) && !r.take(i));
    r.sent(1, Repeat::kNone, "a", 100);
    CHECK(!r.take(i));                                    // nothing was refused
    CHECK(!r.refused(2, 101) && !r.refused(-1, 101));     // the reply to somebody else's command
    CHECK(r.refused(1, 101) && r.take(i) && i.text == "a" && i.seq == 1 && !r.take(i));
    r.again(2, i);
    CHECK(!r.refused(1, 104) && r.refused(2, 104) && r.take(i));
    r.again(3, i);
    CHECK(!r.refused(3, 107) && !r.take(i));              // twice is enough: now the reply counts
    CHECK(!r.refused(3, 107));

    // Too late, or the clock went backwards.
    r.sent(10, Repeat::kJob, "stop", 200);
    CHECK(!r.refused(10, 200 + Repeat::kWithinS + 1) && !r.take(i));
    r.sent(11, Repeat::kJob, "stop", 200);
    CHECK(!r.refused(11, 199));
    r.sent(12, Repeat::kJob, "stop", 200);
    CHECK(r.refused(12, 200 + Repeat::kWithinS) && r.take(i));
    r.again(13, i);
    CHECK(!r.refused(13, 200 + Repeat::kWithinS + 1));    // counted from the first time

    // An older command must not come after a newer one of its kind.
    r.clear();
    r.sent(20, Repeat::kJob, "resume", 300);
    CHECK(r.refused(20, 301));
    r.sent(21, Repeat::kJob, "pause", 301);
    CHECK(!r.take(i) && !r.refused(20, 302) && r.refused(21, 302) && r.take(i) && i.text == "pause");
    r.sent(22, Repeat::kJob, "stop", 303);
    r.again(23, i);
    CHECK(!r.refused(23, 304) && r.refused(22, 304));
    // Different slots do not concern each other, and the order stays.
    r.clear();
    r.sent(30, Repeat::kTray + 0x0001, "slot 1", 400);
    r.sent(31, Repeat::kTray + 0x0002, "slot 2", 400);
    r.sent(32, Repeat::kProfile + 0x0001, "profile 1", 400);
    r.sent(33, Repeat::kTray + 0x0001, "slot 1 new", 401);
    CHECK(!r.refused(30, 402) && r.refused(33, 402) && r.refused(32, 402) && r.refused(31, 402));
    CHECK(r.take(i) && i.text == "slot 2" && r.take(i) && i.text == "profile 1" && r.take(i) && i.text == "slot 1 new" && !r.take(i));
    // More than there is room for: the oldest ones go.
    r.clear();
    for (int k = 0; k < 9; k++) r.sent(40 + k, Repeat::kNone, std::to_string(k), 500);
    CHECK(!r.refused(40, 501) && !r.refused(42, 501) && r.refused(43, 501) && r.refused(48, 501));
    CHECK(r.take(i) && i.text == "3" && r.take(i) && i.text == "8" && !r.take(i));
}
