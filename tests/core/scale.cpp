#include "check.hpp"

TEST(test_weigh)
{
    using namespace core::weigh;
    constexpr int32_t U = core::kUnknown;
    core::Spool s;
    strcpy(s.material, "PLA");
    strcpy(s.brand, "Muster");
    s.label_g = 1000;

    // Never weighed, empty weight unknown: nothing to compare with
    CHECK(check(s, 60, U, 15).doubt == Doubt::None && check(s, 1300, U, 15).expected_g == U);
    // ... but the user's other spools say what an empty one weighs
    CHECK(check(s, 80, 200, 15).doubt == Doubt::Light && check(s, 100, 200, 15).doubt == Doubt::None);

    s.empty_g = 200;
    s.gross_g = 900;
    s.used_dg = 640;                                       // 64 g printed since: 836 g expected, 3 g allowance
    CHECK(check(s, 836, U, 15).expected_g == 836 && check(s, 836, U, 15).doubt == Doubt::None);
    CHECK(check(s, 854, U, 15).doubt == Doubt::None && check(s, 855, U, 15).doubt == Doubt::Heavy);
    CHECK(check(s, 874, U, 40).doubt == Doubt::None);      // adjustable
    CHECK(check(s, 5000, U, 0).doubt == Doubt::None);      // switched off
    CHECK(check(s, 400, U, 15).doubt == Doubt::None);      // more used than booked: saved
    CHECK(check(s, 99, U, 0).doubt == Doubt::Light && check(s, 100, U, 15).doubt == Doubt::None);
    CHECK(check(s, 200, U, 15).doubt == Doubt::None);      // the empty spool itself
    s.used_dg = 9000;                                      // more booked than was on it: never below the empty spool
    CHECK(check(s, 200, U, 15).expected_g == 200);
    s.weigh_needed = true;                                 // consumption unknown: no comparison
    CHECK(check(s, 900, U, 15).doubt == Doubt::None && check(s, 900, U, 15).expected_g == U);
    CHECK(check(s, 50, U, 15).doubt == Doubt::Light);

    // Undo
    s.used_dg = 640;
    const Before b = before(s);
    CHECK(b.gross_g == 900 && b.used_dg == 640 && b.empty_g == 200 && b.weigh_needed && b.rest_g == 636);
    s.gross_g = 600;
    s.used_dg = 0;
    s.weigh_needed = false;
    core::Spool w = s;
    CHECK(undo(w, b, 600) && w.gross_g == 900 && w.used_dg == 640 && w.weigh_needed && w.remaining_g() == 636);
    s.empty_est = true;                                    // an estimate comes back as one
    const Before guessed = before(s);
    w = s;
    w.empty_g = 171;
    w.empty_est = false;
    CHECK(undo(w, guessed, 600) && w.empty_g == 200 && w.empty_est);
    s.empty_est = false;
    w = s;
    w.add_usage(10.0f);                                    // printed since the weighing: stays booked
    CHECK(undo(w, b, 600) && w.used_dg == 740);
    w = s;
    w.gross_g = 650;                                       // changed in the browser meanwhile
    CHECK(!undo(w, b, 600) && w.gross_g == 650 && w.used_dg == 0);

    // Empty weights of the user's own spools
    core::Inventory inv;
    const auto put = [&](const char *brand, int32_t label, int32_t empty) {
        core::Spool x;
        strcpy(x.material, "PLA");
        strcpy(x.brand, brand);
        x.label_g = label;
        x.empty_g = empty;
        CHECK(inv.add(x, 1) == core::Result::Ok);
    };
    CHECK(empties(inv, 6).empty());
    put("Zeta", 1000, 180);
    put("Alpha", 1000, 250);
    put("alpha", 1000, 250);
    put("Alpha", 250, 90);
    put("", 1000, 111);
    put("Beta", 1000, U);
    const auto e = empties(inv, 6);
    CHECK(e.size() == 3 && e[0].n == 2 && e[0].g == 250 && strcmp(e[0].name, "Alpha") == 0);
    CHECK(e[1].g == 90 && e[1].label_g == 250 && e[2].g == 180);
    CHECK(empties(inv, 1).size() == 1);

    // Spool types from the browser
    JsonDocument d;
    CHECK(from_types(d["types"], 5).empty());
    deserializeJson(d, R"({"types":[{"name":"Refill-Halter","g":213},{"name":"","g":100},{"name":"x"},{"name":"y","g":9000},
                           {"name":"Aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaäb","g":50},{"name":"z","g":60}]})");
    const auto ty = from_types(d["types"], 2);
    CHECK(ty.size() == 2 && ty[0].g == 213 && strcmp(ty[0].name, "Refill-Halter") == 0 && ty[0].label_g == U);
    CHECK(ty[1].g == 50 && strlen(ty[1].name) == 46 && ty[1].name[45] == 'a');   // 47 bytes would cut the umlaut
}

TEST(test_health)
{
    using namespace core::health;
    using core::scale::Reading;
    const auto reading = [](float g, bool stable, bool calibrated = true) {
        Reading r;
        r.valid = true;
        r.calibrated = calibrated;
        r.grams = g;
        r.stable = stable;
        return r;
    };
    ScaleWatch w;
    CHECK(w.finding(1000) == Finding::None);
    w.feed(Reading{}, 5);
    CHECK(w.finding(1000) == Finding::None);        // no valid reading yet
    w.feed(reading(0, true), 10);
    w.feed(reading(700, false), 100);
    CHECK(w.finding(100) == Finding::None);
    w.feed(reading(700, false), 130);
    CHECK(w.finding(130) == Finding::ScaleRestless);
    w.feed(reading(700, true), 131);
    CHECK(w.finding(131) == Finding::None);
    // Clearly below zero, steadily: started with a spool on it
    w.feed(reading(-800, true), 140);
    CHECK(w.finding(140) == Finding::ScaleOffZero); // 9 s since the last reading that was all right
    w.feed(reading(-3, true), 141);
    w.feed(reading(-800, false), 142);
    w.feed(reading(-800, true), 145);
    CHECK(w.finding(145) == Finding::None);
    w.feed(reading(-800, true), 147);
    CHECK(w.finding(147) == Finding::ScaleOffZero);
    // Without calibration there are no grams to judge; the calibration starts over
    w.feed(reading(0, false, false), 500);
    CHECK(w.finding(900) == Finding::None);
    w.feed(reading(-50, false), 901);
    CHECK(w.finding(902) == Finding::None);

    // Loose contact: three interruptions within ten minutes
    ScaleWatch l;
    l.feed(reading(0, true), 10);
    l.lost(20);
    l.lost(300);
    CHECK(l.finding(301) == Finding::None);
    l.lost(500);
    CHECK(l.finding(501) == Finding::ScaleLoose && l.finding(619) == Finding::ScaleLoose && l.finding(620) == Finding::None);
    l.lost(700);
    CHECK(l.finding(701) == Finding::ScaleLoose);   // 300, 500, 700

    using F = Finding;
    CHECK(find(true, false, false, F::ScaleLoose) == F::ReaderMissing);
    CHECK(find(false, false, false, F::ScaleLoose) == F::ScaleLoose);
    CHECK(find(false, false, true, F::None) == F::ScaleMissing);
    CHECK(find(false, true, false, F::None) == F::ScaleUncalibrated);
    CHECK(find(false, true, true, F::ScaleOffZero) == F::ScaleOffZero && find(false, true, true, F::None) == F::None);
}

TEST(test_scale)
{
    using namespace core::scale;
    // Calibration
    Calibration cal;
    CHECK(!cal.valid());
    CHECK(!calibrate(100000, 100000 + 400 * 5, 5, cal));         // reference too small
    CHECK(!calibrate(100000, 100000 + 10 * 500, 500, cal));      // too few raw steps
    CHECK(calibrate(100000, 100000 + 400 * 500, 500, cal));
    CHECK(cal.valid() && cal.zero_raw == 100000);
    CHECK(cal.raw_per_g > 399.9f && cal.raw_per_g < 400.1f);
    Calibration neg;
    CHECK(calibrate(100000, 100000 - 400 * 500, 500, neg) && neg.raw_per_g < 0);   // load cell the other way round

    // Without calibration: raw value only
    Filter f;
    Reading r;
    for (int i = 0; i < 9; i++) r = f.add(5000);
    CHECK(!r.valid);
    r = f.add(5000);
    CHECK(r.valid && !r.calibrated && r.raw == 5000);
    CHECK(f.tare());

    // With calibration, empty, with slight noise
    f.reset();
    f.set_calibration(cal);
    unsigned seed = 1;
    auto noise = [&]() { seed = seed * 1103515245u + 12345u; return static_cast<int32_t>((seed >> 16) % 201) - 100; };
    for (int i = 0; i < 25; i++) r = f.add(100000 + noise());
    CHECK(r.valid && r.calibrated && r.stable);
    CHECK(r.grams > -0.5f && r.grams < 0.5f);
    // An outlier is swallowed by the median
    r = f.add(100000 + 5000000);
    CHECK(r.grams > -0.5f && r.grams < 0.5f);

    // Put on: 1000 g, captured exactly once
    AutoCapture ac;
    int32_t got = 0;
    int captures = 0;
    for (int i = 0; i < 10; i++) {
        r = f.add(100000 + noise());
        if (ac.feed(r, got)) captures++;
    }
    CHECK(captures == 0);   // empty: nothing to capture
    bool unstable_seen = false;
    for (int i = 0; i < 40; i++) {
        r = f.add(100000 + 400 * 1000 + noise());
        if (!r.stable && r.grams > AutoCapture::kMinG) unstable_seen = true;
        if (ac.feed(r, got)) captures++;
    }
    CHECK(unstable_seen);
    CHECK(captures == 1);
    CHECK(got >= 999 && got <= 1001);
    // Spool swapped without emptying the scale: 1200 g is captured again
    for (int i = 0; i < 40; i++) {
        r = f.add(100000 + 400 * 1200 + noise());
        if (ac.feed(r, got)) captures++;
    }
    CHECK(captures == 2 && got >= 1199 && got <= 1201);
    // New target spool: capture the same weight again
    ac.rearm();
    r = f.add(100000 + 400 * 1200 + noise());
    CHECK(ac.feed(r, got) && got >= 1199 && got <= 1201);
    // Take off and put on again
    for (int i = 0; i < 30; i++) {
        r = f.add(100000 + noise());
        if (ac.feed(r, got)) captures++;
    }
    CHECK(captures == 2);
    for (int i = 0; i < 40; i++) {
        r = f.add(100000 + 400 * 1200 + noise());
        if (ac.feed(r, got)) captures++;
    }
    CHECK(captures == 3);

    // Tare with a spool on the scale
    CHECK(f.tare());
    for (int i = 0; i < 12; i++) r = f.add(100000 + 400 * 1200 + noise());
    CHECK(r.grams > -0.5f && r.grams < 0.5f);
    CHECK(r.stable);

    // The zero point slowly follows while the scale is empty (drift +1.5 g)
    Filter z;
    z.set_calibration(cal);
    for (int i = 0; i < 20; i++) r = z.add(100000 + noise());
    for (int i = 0; i < 200; i++) r = z.add(100000 + 600 + noise());
    CHECK(r.stable && r.grams > -0.3f && r.grams < 0.3f);
    // A real load, however, is not tracked away
    for (int i = 0; i < 200; i++) r = z.add(100000 + 600 + 400 * 20 + noise());
    CHECK(r.grams > 19.5f && r.grams < 20.5f);

    // A negative slope yields positive grams
    Filter n;
    n.set_calibration(neg);
    for (int i = 0; i < 25; i++) r = n.add(100000 - 400 * 250);
    CHECK(r.grams > 249.9f && r.grams < 250.1f);

    // Wake the display when something is put on (calibrated)
    {
        Filter w;
        w.set_calibration(cal);
        LoadWake lw;
        int wakes = 0;
        for (int i = 0; i < 30; i++) {
            r = w.add(100000 + noise());
            if (lw.feed(r)) wakes++;
        }
        CHECK(wakes == 0);   // empty and stable
        for (int i = 0; i < 300; i++) {   // drift +5 g over 30 s: no wake-up
            r = w.add(100000 + 400 * 5 * i / 300 + noise());
            if (lw.feed(r)) wakes++;
        }
        CHECK(wakes == 0);
        for (int i = 0; i < 30; i++) {   // spool with 800 g put on: exactly once
            r = w.add(100000 + 400 * 805 + noise());
            if (lw.feed(r)) wakes++;
        }
        CHECK(wakes == 1);
        for (int i = 0; i < 30; i++) {   // taking it off does not wake
            r = w.add(100000 + 400 * 5 + noise());
            if (lw.feed(r)) wakes++;
        }
        CHECK(wakes == 1);
        for (int i = 0; i < 30; i++) {   // putting it on again wakes again
            r = w.add(100000 + 400 * 205 + noise());
            if (lw.feed(r)) wakes++;
        }
        CHECK(wakes == 2);
        for (int i = 0; i < 30; i++) {   // another 20 g added: below the threshold
            r = w.add(100000 + 400 * 225 + noise());
            if (lw.feed(r)) wakes++;
        }
        CHECK(wakes == 2);
        Reading invalid;
        CHECK(!lw.feed(invalid));
    }
    // Without calibration: raw value change in both directions
    {
        LoadWake lw;
        Reading raw;
        raw.valid = true;
        raw.raw = 500000;
        CHECK(!lw.feed(raw));   // reference
        raw.raw = 500000 + 87;   // noise
        CHECK(!lw.feed(raw));
        raw.raw = 500000 - 150000;   // spool (load cell measures the other way round)
        CHECK(lw.feed(raw));
        bool again = false;
        for (int i = 0; i < 10; i++) again |= lw.feed(raw);   // still on the scale: only once
        CHECK(!again);
        raw.raw = 500000;        // taken off
        CHECK(lw.feed(raw));
        // Calibration is added: new reference, no false alarm
        Reading g;
        g.valid = true;
        g.calibrated = true;
        g.grams = 0.4f;
        CHECK(!lw.feed(g));
        g.grams = 12;
        CHECK(!lw.feed(g));
        g.grams = 60;
        CHECK(lw.feed(g));
    }
}

// Table as measured on the H2C, with made-up names.
TEST(test_empty_weight)
{
    namespace em = core::empty;
    core::Inventory inv;
    const auto add = [&](const char *brand, int32_t label, int32_t empty, int32_t gross = core::kUnknown) {
        core::Spool s;
        strcpy(s.material, "PLA");
        strcpy(s.brand, brand);
        s.label_g = label;
        s.empty_g = empty;
        s.gross_g = gross;
        CHECK(inv.add(s, 1) == core::Result::Ok);
    };
    core::Spool n;
    strcpy(n.brand, "MARKE A");
    n.label_g = 1000;
    CHECK(em::usual(inv, n).g == core::kUnknown);
    add("Marke A", 1000, 250);
    add("Marke A", 1000, 245);
    add("Marke A", 1000, 250, 900);
    add("Marke A", 750, 180);
    add("Marke B", 1000, 200);
    add("Marke A", 1000, core::kUnknown);
    CHECK(em::usual(inv, n).g == 250);
    add("Marke A", 1000, 163, 163);   // weighed empty: counts more than entered values
    CHECK(em::usual(inv, n).g == 163);
    n.brand[0] = '\0';
    CHECK(em::usual(inv, n).g == core::kUnknown);

    // Full spool weighed for the first time
    CHECK(em::from_full(n, 1172, core::kUnknown) == 172 && em::from_full(n, 1172, 163) == 172);
    CHECK(em::from_full(n, 1172, 250) == core::kUnknown);    // does not match the user's own ones: opened or a different spool
    CHECK(em::from_full(n, 1060, core::kUnknown) == core::kUnknown && em::from_full(n, 700, core::kUnknown) == core::kUnknown);
    CHECK(em::from_full(n, 1451, core::kUnknown) == core::kUnknown && em::from_full(n, 1450, core::kUnknown) == 450);
    for (int i = 0; i < 6; i++) {
        core::Spool u = n;
        if (i == 0) u.empty_g = 200;
        if (i == 1) u.gross_g = 1100;
        if (i == 2) u.used_dg = 1;
        if (i == 3) u.printed_dg = 1;
        if (i == 4) u.weigh_needed = true;
        if (i == 5) u.label_g = core::kUnknown;
        CHECK(em::from_full(u, 1172, core::kUnknown) == core::kUnknown);
    }
    core::Spool small = n;
    small.label_g = 250;
    CHECK(em::from_full(small, 314, core::kUnknown) == 64);

    // New or opened: ask, unless both say the same
    const auto opt = [&](const core::Spool &x, int32_t gross, int32_t usual, bool est = false) { return em::options(x, gross, {usual, est}); };
    em::Options o = opt(n, 1172, core::kUnknown);
    CHECK(o.full_g == 172 && o.usual_g == core::kUnknown && !o.sure && o.any());
    o = opt(n, 1172, 163);
    CHECK(o.full_g == 172 && o.usual_g == 163 && o.sure);
    o = opt(n, 1174, 163);                                   // 11 g apart: could be opened
    CHECK(o.full_g == 174 && o.usual_g == 163 && !o.sure);
    o = opt(n, 1172, 163, true);                             // an estimate proves nothing
    CHECK(o.full_g == 172 && o.usual_g == 163 && o.estimated && !o.sure);
    CHECK(opt(n, 1172, 250, true).full_g == 172 && opt(n, 1172, 250).full_g == core::kUnknown);
    o = opt(n, 612, 163);                                    // certainly opened
    CHECK(o.full_g == core::kUnknown && o.usual_g == 163 && !o.sure);
    CHECK(!opt(n, 612, core::kUnknown).any() && !opt(n, 150, 163).any() && opt(n, 163, 163).usual_g == 163);
    core::Spool again = n;                                   // weighed before, still without an empty weight
    again.gross_g = 700;
    again.used_dg = 300;
    CHECK(opt(again, 1172, 163).full_g == core::kUnknown && opt(again, 1172, 163).usual_g == 163);
    again.empty_g = 200;
    CHECK(!opt(again, 660, 163).any());
    again = n;
    again.archived = true;
    CHECK(!opt(again, 660, 163).any());

    // The others of this brand: weighed, but without an empty weight
    core::Inventory many;
    const auto put = [&](const char *brand, int32_t label, int32_t gross, int32_t empty, bool est = false, bool used_up = false) {
        core::Spool x;
        strcpy(x.material, "PLA");
        strcpy(x.brand, brand);
        x.label_g = label;
        x.gross_g = gross;
        x.empty_g = empty;
        x.empty_est = est;
        x.archived = used_up;
        CHECK(many.add(x, 1) == core::Result::Ok);
        return x.id;
    };
    using Ids = std::vector<uint32_t>;
    const uint32_t open1 = put("Marke C", 1000, 612, core::kUnknown), guess = put("marke c", 1000, 700, 190, true);
    put("Marke C", 1000, core::kUnknown, core::kUnknown);    // never weighed
    put("Marke C", 750, 612, core::kUnknown);
    put("Marke D", 1000, 612, core::kUnknown);
    put("Marke C", 1000, 612, core::kUnknown, false, true);  // used up
    put("Marke C", 1000, 160, core::kUnknown);               // lighter than an empty one
    CHECK(em::usual(many, *many.find(open1)).g == 190 && em::usual(many, *many.find(open1)).estimated);
    CHECK((em::lacking(many, *many.find(guess)) == Ids{open1}));
    CHECK(em::lacking(many, *many.find(open1)).empty());
    const uint32_t real = put("Marke C", 1000, 1171, 171);
    CHECK((em::lacking(many, *many.find(real)) == Ids{open1, guess}));   // replaces the estimate as well
    CHECK(em::usual(many, *many.find(open1)).g == 171 && !em::usual(many, *many.find(open1)).estimated);
    core::Spool nameless = *many.find(real);
    nameless.brand[0] = '\0';
    CHECK(em::lacking(many, nameless).empty() && em::usual(many, nameless).g == core::kUnknown);

    // Stored only while it is an estimate; a new value without the mark is a real one
    core::Spool e = *many.find(guess);
    JsonDocument d;
    core::to_json(e, d.to<JsonObject>());
    CHECK(d["empty_est"] == true);
    core::Spool back;
    CHECK(!core::from_json(d.as<JsonObjectConst>(), back, true) && back.empty_est && back.empty_g == 190);
    CHECK(!parse(R"({"note":"x"})", e) && e.empty_est);
    CHECK(!parse(R"({"empty_g":190})", e) && e.empty_est);
    CHECK(!parse(R"({"empty_g":171})", e) && !e.empty_est && e.empty_g == 171);
    CHECK(!parse(R"({"empty_g":180,"empty_est":true})", e) && e.empty_est);
    CHECK(!parse(R"({"empty_g":-1})", e) && !e.empty_est);
    CHECK(!parse(R"({"empty_est":true})", e) && !e.empty_est);
    CHECK(strcmp(parse(R"({"empty_est":1})", e).field, "empty_est") == 0);
    JsonDocument plain;
    core::to_json(e, plain.to<JsonObject>());
    CHECK(plain["empty_est"].isNull());

    // Empty spool on the scale
    CHECK(em::from_empty(1000, 163.4f) == 163 && em::from_empty(1000, 12) == core::kUnknown);
    CHECK(em::from_empty(1000, 640) == core::kUnknown && em::from_empty(core::kUnknown, 163) == 163);
}
