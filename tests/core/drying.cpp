#include "check.hpp"

TEST(test_plug)
{
    using namespace core::plug;
    using S = AutoOff::State;
    JsonDocument d, f;
    Device dev;
    // Detection: Gen1 with "type" and "auth", Gen2 and later with "gen"; anything else is not a Shelly.
    deserializeJson(d, R"({"type":"SHPLG-S","auth":false,"fw":"x"})");
    CHECK(parse_device(d.as<JsonObjectConst>(), dev) && dev.api == Api::Gen1 && !dev.auth);
    deserializeJson(d, R"({"gen":3,"model":"x","auth_en":true})");
    CHECK(parse_device(d.as<JsonObjectConst>(), dev) && dev.api == Api::Rpc && dev.auth);
    deserializeJson(d, R"({"type":"SHPLG-S"})");
    CHECK(!parse_device(d.as<JsonObjectConst>(), dev) && dev.api == Api::Unknown);
    CHECK(!parse_device(JsonObjectConst(), dev));
    CHECK(!strcmp(switch_path(Api::Gen1, true), "/relay/0?turn=on") && !strcmp(switch_path(Api::Rpc, false), "/rpc/Switch.Set?id=0&on=false"));

    // State read through the filter: addresses and identifiers are left out.
    Reading r;
    status_filter(Api::Gen1, f);
    deserializeJson(d, R"({"mac":"x","wifi_sta":{"ip":"y"},"relays":[{"ison":true,"overpower":false}],"meters":[{"power":21.82,"total":5}],"overtemperature":false})",
                    DeserializationOption::Filter(f));
    CHECK(d["mac"].isNull() && d["wifi_sta"].isNull());
    CHECK(parse_status(Api::Gen1, d.as<JsonObjectConst>(), r) && r.on && !r.fault && r.watts > 21.8f && r.watts < 21.9f);
    deserializeJson(d, R"({"relays":[{"ison":false,"overpower":true}]})");
    CHECK(parse_status(Api::Gen1, d.as<JsonObjectConst>(), r) && !r.on && r.fault && r.watts < 0);
    CHECK(!parse_status(Api::Rpc, d.as<JsonObjectConst>(), r));
    f.clear();
    status_filter(Api::Rpc, f);
    deserializeJson(d, R"({"id":0,"source":"x","output":true,"apower":110.5,"errors":["overtemp"]})", DeserializationOption::Filter(f));
    CHECK(d["source"].isNull() && parse_status(Api::Rpc, d.as<JsonObjectConst>(), r) && r.on && r.fault && r.watts > 110);
    deserializeJson(d, R"({"output":false,"apower":0})");
    CHECK(parse_status(Api::Rpc, d.as<JsonObjectConst>(), r) && !r.on && !r.fault && r.watts == 0);
    CHECK(!parse_status(Api::Gen1, d.as<JsonObjectConst>(), r));

    CHECK(clean_host(" http://plug.test/ ") == "plug.test" && clean_host("plug.test:80") == "plug.test:80");
    CHECK(clean_host("").empty() && clean_host(" / ").empty() && clean_host("http://").find(':') != std::string::npos);

    // Block: printing, paused, hot, update; not blocked without a connection (with confirmation).
    CHECK(off_block({.online = true, .job = "RUNNING", .nozzle_c = 20}) == Block::Printing);
    CHECK(off_block({.online = true, .job = "PAUSE", .nozzle_c = 20}) == Block::Printing);
    CHECK(off_block({.online = true, .job = "PREPARE", .nozzle_c = 20}) == Block::Printing);
    CHECK(off_block({.online = true, .job = "FINISH", .nozzle_c = 50}) == Block::Hot);
    CHECK(off_block({.online = true, .job = "FINISH", .nozzle_c = 49}) == Block::None);
    CHECK(off_block({.online = true, .job = "FAILED", .nozzle_c = 30}) == Block::None);
    CHECK(off_block({.online = true, .job = "IDLE"}) == Block::Unknown);
    CHECK(off_block({.online = true, .nozzle_c = 20}) == Block::Unknown);
    CHECK(off_block({.online = true, .job = "IDLE", .nozzle_c = 20, .updating = true}) == Block::Updating);
    CHECK(off_block({.online = true, .job = "FINISH", .nozzle_c = 30, .drying = true}) == Block::Drying);
    CHECK(off_block({.online = false, .job = "RUNNING", .nozzle_c = 220}) == Block::None);

    // After the print: wait, cool down, one minute cold, off.
    const View run{.online = true, .job = "RUNNING", .nozzle_c = 220}, hot{.online = true, .job = "FINISH", .nozzle_c = 120},
        cold{.online = true, .job = "FINISH", .nozzle_c = 40}, gone{.online = false, .job = "FINISH", .nozzle_c = 40};
    AutoOff a;
    CHECK(!a.step(cold, true, 0) && a.state() == S::Off);
    a.arm(run);
    CHECK(a.state() == S::WaitEnd && !a.step(run, true, 10));
    CHECK(!a.step(hot, true, 20) && a.state() == S::WaitCool);
    CHECK(!a.step(cold, true, 30) && !a.step(cold, true, 89) && a.step(cold, true, 90));
    CHECK(a.step(cold, true, 100));                       // plug still on (request failed): once more
    CHECK(!a.step(cold, false, 110) && a.state() == S::Off);
    // Connection lost: do not switch off, and the minute starts over.
    a.arm(run);
    a.step(cold, true, 0);
    CHECK(!a.step(gone, true, 70) && !a.step(cold, true, 80) && !a.step(cold, true, 139) && a.step(cold, true, 140));
    // Hot again (loading filament): the minute starts over. New print: called off.
    a.arm(hot);
    CHECK(a.state() == S::WaitCool && !a.step(cold, true, 0) && !a.step(hot, true, 59) && !a.step(cold, true, 61));
    CHECK(!a.step(run, true, 70) && a.state() == S::Off);
    // The AMS is still drying: only after that.
    View dry = cold;
    dry.drying = true;
    a.arm(run);
    CHECK(!a.step(dry, true, 0) && !a.step(dry, true, 600) && a.state() == S::WaitCool && !a.step(cold, true, 610) && a.step(cold, true, 670));
    // Between two stages nothing heats, but the automatic drying is not done: wait. By hand it may go off.
    View stage = cold;
    stage.dry_more = true;
    a.arm(run);
    CHECK(!a.step(dry, true, 0) && !a.step(stage, true, 60) && !a.step(stage, true, 7200) && off_block(stage) == Block::None);
    CHECK(!a.step(dry, true, 7260) && !a.step(cold, true, 7300) && a.step(cold, true, 7360));
    // A pause is part of the print; if armed without a connection, it waits for the end.
    a.arm(gone);
    CHECK(a.state() == S::WaitEnd && !a.step({.online = true, .job = "PAUSE", .nozzle_c = 30}, true, 0) && a.state() == S::WaitEnd);
    // Switched off by hand: done, even in the middle of waiting.
    CHECK(!a.step(run, false, 5) && a.state() == S::Off);
    a.restore(S::WaitEnd);
    CHECK(!a.step({.online = true}, true, 0) && a.state() == S::WaitEnd);   // no report yet after the restart
    a.disarm();
    CHECK(a.state() == S::Off && !strcmp(state_name(S::WaitCool), "wait_cool") && !strcmp(block_name(Block::Hot), "hot"));

    CHECK(temp_from_packed((int64_t{220} << 16) | 187) == 187 && temp_from_packed(28) == 28);
    CHECK(target_from_packed((int64_t{220} << 16) | 187) == 220 && target_from_packed(28) == 0);   // 0 = heater off
    CHECK(target_from_packed(-1) == 0 && target_from_packed(0xFFFF0000) == 0 && target_from_packed((int64_t{60} << 16) | 0xFFFF) == 60);
    CHECK(updating("FLASHING") && updating("DOWNLOADING") && !updating("IDLE") && !updating("") && !updating("UPGRADE_SUCCESS"));
    CHECK(temp_from_packed(-1) == kUnknownC && temp_from_packed(0xFFFF) == kUnknownC);
    CHECK(temp_from_plain(27.9f) == 27 && temp_from_plain(0) == 0 && temp_from_plain(-1) == kUnknownC && temp_from_plain(NAN) == kUnknownC);
}

// Drying in the AMS: model, suggestion by material, limits, obstacles.
TEST(test_dry)
{
    using namespace core::dry;
    CHECK(kind_of("51001103") == Kind::Ams2Pro && kind_of("50002004") == Kind::AmsHt);
    CHECK(kind_of("1001") == Kind::Ams && kind_of("2") == Kind::AmsLite);
    CHECK(kind_of("") == Kind::Unknown && kind_of(nullptr) == Kind::Unknown && kind_of("1005") == Kind::Unknown);
    CHECK(max_temp(Kind::Ams2Pro) == 65 && max_temp(Kind::AmsHt) == 85 && max_temp(Kind::Ams) == 0 && max_temp(Kind::Unknown) == 0);
    CHECK(strcmp(kind_name(Kind::Ams2Pro), "ams_2_pro") == 0 && strcmp(kind_name(Kind::Unknown), "unknown") == 0);

    // Model without a heater: no suggestion, nothing allowed.
    const Loaded pla[] = {{0, "PLA"}};
    CHECK(plan(Kind::Ams, pla, 1).temp == 0 && check(plan(Kind::Ams, pla, 1), 45, 8) == Check::Unsupported);

    // One material: suggestion per model.
    const Loaded abs[] = {{2, "ABS"}};
    Plan p = plan(Kind::Ams2Pro, abs, 1);
    CHECK(p.temp == 65 && p.hours == 12 && p.max_temp == 65 && p.limit_tray == -1);
    p = plan(Kind::AmsHt, abs, 1);
    CHECK(p.temp == 80 && p.hours == 8 && p.max_temp == 80 && p.limit_tray == 2);
    const Loaded pacf[] = {{0, "PA6-CF"}};
    p = plan(Kind::AmsHt, pacf, 1);
    CHECK(p.temp == 85 && p.hours == 12 && p.max_temp == 85 && p.limit_tray == -1);

    // Mixed: the most sensitive material counts, its duration applies.
    const Loaded mixed[] = {{0, "ABS"}, {1, "ABS"}, {2, "PETG"}, {3, "PLA+"}};
    p = plan(Kind::Ams2Pro, mixed, 4);
    CHECK(p.temp == 45 && p.hours == 12 && p.max_temp == 50 && p.limit_tray == 3);
    CHECK(check(p, 50, 12) == Check::Ok && check(p, 55, 12) == Check::TooHot && check(p, 40, 12) == Check::Range);
    CHECK(check(p, 45, 0) == Check::Range && check(p, 45, 25) == Check::Range && check(p, 45, 24) == Check::Ok);
    p = plan(Kind::Ams2Pro, mixed, 3);
    CHECK(p.temp == 65 && p.max_temp == 65 && p.limit_tray == -1);

    // Unknown material: as cautious as PLA. PC and PCTG are told apart.
    const Loaded unknown[] = {{0, "PETG"}, {1, ""}};
    p = plan(Kind::Ams2Pro, unknown, 2);
    CHECK(p.temp == 45 && p.max_temp == 50 && p.limit_tray == 1);
    const Loaded pctg[] = {{0, "PCTG"}}, pc[] = {{0, "PC"}}, tpu[] = {{0, "TPU-AMS"}};
    CHECK(plan(Kind::AmsHt, pctg, 1).max_temp == 65 && plan(Kind::AmsHt, pc, 1).max_temp == 85 && plan(Kind::AmsHt, tpu, 1).hours == 18);
    // Empty AMS: suggestion, limited only by the model.
    p = plan(Kind::AmsHt, nullptr, 0);
    CHECK(p.temp == 45 && p.hours == 12 && p.max_temp == 85 && p.limit_tray == -1);

    // Reasons: numbers, not bits; what the user can fix comes first.
    uint16_t set = 0;
    CHECK(why(set) == Why::None);
    add_reason(set, 4);
    add_reason(set, 6);
    add_reason(set, -1);
    add_reason(set, 99);
    CHECK(why(set) == Why::None);
    add_reason(set, 0);
    CHECK(why(set) == Why::PrinterBusy);
    add_reason(set, 1);
    CHECK(why(set) == Why::Power && strcmp(why_name(why(set)), "power") == 0);
    add_reason(set, 3);
    CHECK(why(set) == Why::Outlet);
    add_reason(set, 8);
    CHECK(why(set) == Why::Adapter && strcmp(why_name(Why::None), "") == 0);

    // Start and end once each, even if the printer briefly jumps back and forth when stopping.
    Settled e;
    const int64_t s = 1000000;
    CHECK(!e.feed(false, 0) && !e.feed(true, 1 * s) && !e.feed(true, 10 * s) && e.feed(true, 11 * s) && !e.feed(true, 12 * s));
    CHECK(!e.feed(false, 20 * s) && !e.feed(true, 22 * s) && !e.feed(false, 25 * s) && !e.feed(false, 34 * s) && e.feed(false, 35 * s));
    CHECK(!e.feed(false, 60 * s));
    Settled running;   // restart while it is drying: no start, but the end
    CHECK(!running.feed(true, 0) && !running.feed(true, 60 * s) && !running.feed(false, 61 * s) && running.feed(false, 71 * s));
}

// Automatic drying: target by material, approval, one AMS at a time, judged only when cold.
TEST(test_autodry)
{
    using namespace core::autodry;
    using core::dry::Loaded;
    const Loaded pla[] = {{0, "PLA+"}, {1, "ABS"}}, mixed[] = {{0, "ABS"}, {1, "PETG"}}, unknown[] = {{0, "PLA"}, {1, ""}};
    CHECK(goal_for(pla, 2) == 30 && goal_for(mixed, 2) == 20 && goal_for(unknown, 2) == 20 && goal_for(nullptr, 0) == 0);
    CHECK(valid_goal(25) && valid_goal(kNever) && valid_goal(kByMaterial) && !valid_goal(5) && !valid_goal(65) && !valid_goal(22));

    // Settings as text
    Goals g;
    CHECK(g.set(0, 25) && g.set(128, kNever) && !g.set(1, 7) && !g.set(-1, 20) && g.text() == "0=25,128=off");
    Goals h;
    h.parse(g.text());
    CHECK(h.get(0) == 25 && h.get(128) == kNever && h.get(1) == kByMaterial);
    CHECK(h.set(0, kByMaterial) && h.text() == "128=off");
    h.parse("x,3=,4=99,5=20,=7,6=0");
    CHECK(h.text() == "5=20");
    for (int i = 0; i < kMaxUnits; i++) h.set(i, 20);
    CHECK(!h.set(100, 20) && h.set(100, kByMaterial));

    const int64_t t0 = 1'800'000'000, hour = 3600;
    int64_t now = t0;
    View v{.fresh = true, .ready = true, .count = 3, .units = {}};
    const auto fill = [&] {
        v.count = 3;
        v.units[0] = {.id = 0, .can_dry = true, .goal = 20, .rh = 43, .temp = 25};
        v.units[1] = {.id = 1, .can_dry = true, .goal = 30, .rh = 43, .temp = 25};
        v.units[2] = {.id = 128, .can_dry = true, .goal = 30, .rh = 25, .temp = 23};
    };
    fill();
    const auto phase = [](const Auto &a, int unit) { return a.find(unit) != nullptr ? a.find(unit)->phase : Phase::Idle; };
    const auto has = [](const Step &s, What w, int unit) {
        for (int i = 0; i < s.events; i++) {
            if (s.event[i].what == w && s.event[i].unit == unit) return true;
        }
        return false;
    };
    // The printer's report: while one of the first two AMS heats, there is not enough power for the other one.
    bool adapters = false;   // every AMS has its own power supply
    const auto reported = [&] {
        View w = v;
        for (int i = 0; i < 2 && !adapters; i++) {
            if (v.units[1 - i].left_min > 0 && v.units[i].left_min == 0) w.units[i].blocked = w.units[i].power = true;
        }
        return w;
    };
    // Runs in 30 s steps; returns the last step in which something was to be started or reported.
    const auto run = [&](Auto &a, int64_t seconds) {
        Step last;
        for (const int64_t end = now + seconds; now < end;) {
            now += 30;
            const Step s = a.step(reported(), now);
            if (s.start >= 0 || s.events > 0) last = s;
        }
        return last;
    };
    // A drying from the start to the end: minutes are reported as by the printer.
    const auto dry_for = [&](Auto &a, int i, int minutes, int stop_after) {
        Step last;
        for (int m = 0; m < stop_after; m++) {
            v.units[i].left_min = minutes - m;
            v.units[i].temp = 45;
            v.units[i].rh = 11;   // warm air: looks dry
            const Step s = run(a, 60);
            if (s.start >= 0 || s.events > 0) last = s;
        }
        v.units[i].left_min = 0;
        return last;
    };

    // Damp for an hour: due. A short peak (lid opened) is not enough, a dry AMS stays out.
    Auto a;
    run(a, 1800);
    CHECK(phase(a, 0) == Phase::Idle);
    v.units[0].rh = 25;
    run(a, 60);
    v.units[0].rh = 43;
    Step s = run(a, 2400);
    CHECK(phase(a, 0) == Phase::Idle && phase(a, 1) == Phase::Due && has(s, What::Due, 1));
    run(a, hour);
    CHECK(phase(a, 0) == Phase::Due && phase(a, 128) == Phase::Idle);
    // Nothing starts without an approval.
    s = run(a, 24 * hour);
    CHECK(s.start < 0 && phase(a, 0) == Phase::Due);

    // Printer off for an hour or more: no lid was just opened, what is damp then is due after kReportS. Not after a
    // shorter break, and not for a value that rises later.
    for (const int64_t pause : {2 * hour, hour / 2}) {
        Auto w;
        View off = v;
        off.fresh = false;
        View on = v;
        on.units[1].rh = 35;
        const int64_t t1 = now + pause;
        for (int64_t t = now; t < t1; t += 60) w.step(off, t);
        for (int64_t t = t1; t < t1 + Auto::kReportS; t += 30) w.step(on, t);
        CHECK(phase(w, 0) == Phase::Idle);              // the first reports may be old
        s = w.step(on, t1 + Auto::kReportS);
        CHECK(phase(w, 0) == (pause >= hour ? Phase::Due : Phase::Idle) && has(s, What::Due, 0) == (pause >= hour) && s.start < 0);
        on.units[1].rh = 43;                            // someone opened the lid
        const int64_t t2 = t1 + Auto::kReportS + 30;
        for (int64_t t = t2; t < t2 + Auto::kDampS; t += 30) w.step(on, t);
        CHECK(phase(w, 1) == Phase::Idle);
        w.step(on, t2 + Auto::kDampS);
        CHECK(phase(w, 0) == Phase::Due && phase(w, 1) == Phase::Due);
    }

    // Switched on: judged right away, once. Afterwards the hour applies again.
    {
        Auto fresh;
        fresh.judge_now();
        View off = v;
        off.fresh = false;
        CHECK(!fresh.step(off, now).changed);   // no report yet: does not use it up
        View later = v;
        later.units[1].rh = 35;
        s = fresh.step(later, now);
        CHECK(phase(fresh, 0) == Phase::Due && has(s, What::Due, 0) && phase(fresh, 1) == Phase::Idle && s.start < 0);
        s = fresh.step(v, now + 30);
        CHECK(phase(fresh, 1) == Phase::Idle && fresh.find(1)->above_since == now + 30 && s.changed);
        // The waiting time goes on after a restart; slightly below the threshold does not end it, clearly below does.
        Auto again;
        again.restore(fresh.tracks());
        later.units[1].rh = 38;
        CHECK(!again.step(later, now + 1800).changed && again.find(1)->above_since == now + 30);
        later.units[1].rh = 36;
        again.step(later, now + 1830);
        CHECK(again.find(1)->above_since == 0);
        later.units[1].rh = 38;
        again.step(later, now + 1860);
        CHECK(again.find(1)->above_since == 0);
        fresh.step(v, now + 30 + 3600);
        CHECK(phase(fresh, 1) == Phase::Due);
    }

    // Approval: one after another. While the printer works or an obstacle is reported, nothing starts.
    v.ready = false;
    CHECK(a.approve(now) == 2 && a.approve(now) == 0 && phase(a, 0) == Phase::Queued);
    CHECK(run(a, hour).start < 0);
    // Cutting the power: only what can go on counts. Not an AMS the printer refuses, unless others use the power.
    {
        View w = v;
        CHECK(!a.more(w, now));               // no commands possible
        w.ready = true;
        CHECK(a.more(w, now) && !a.more(w, now + Auto::kApprovalS));
        w.units[0].blocked = w.units[1].blocked = true;
        CHECK(!a.more(w, now));
        w.units[0].power = true;
        CHECK(!a.more(w, now));
        w.units[2].left_min = 60;
        CHECK(a.more(w, now));
        w = v;
        w.ready = w.only_window = true;       // approved for the night: the schedule switches on again
        CHECK(!a.more(w, now));
        w.window_start = now - 60;
        w.window_end = now + 5 * hour;
        CHECK(a.more(w, now));
    }
    v.ready = true;
    v.units[0].blocked = true;
    CHECK(a.step(v, now += 30).start == 1 && phase(a, 1) == Phase::Starting && a.more(v, now));
    CHECK(a.step(v, now += 30).start < 0);   // not twice
    v.units[0].blocked = false;
    s = dry_for(a, 1, 720, 720);
    CHECK(s.start < 0 && phase(a, 1) == Phase::Drying && phase(a, 0) == Phase::Queued);
    // The end is certain after a minute; then the next one starts while the first one cools down.
    CHECK(a.step(v, now += 30).start < 0);
    CHECK(run(a, 90).start == 0 && phase(a, 1) == Phase::Cooling && a.find(1)->pass == 1);
    // Still warm: 11 % does not count, neither does two hours alone.
    dry_for(a, 0, 720, 150);
    CHECK(phase(a, 1) == Phase::Cooling);
    {
        // Nothing heats, one AMS waits for its measurement: not done. After a halt it is.
        Auto rest;
        Track only[kMaxUnits];
        only[0] = *a.find(1);
        rest.restore(only);
        int units[kMaxUnits];
        CHECK(rest.more(v, now) && rest.halt(units) == 0 && phase(rest, 1) == Phase::Cooling && !rest.more(v, now));
    }
    v.units[1].temp = 27;
    v.units[1].rh = 28;
    s = run(a, 60);
    CHECK(phase(a, 1) == Phase::Idle && has(s, What::Done, 1));

    // Stages: half the usual duration, rounded up.
    CHECK(stage_hours(12) == 6 && stage_hours(8) == 4 && stage_hours(9) == 5 && stage_hours(1) == 1);
    // Target missed: the next stage by itself, after the last one set aside until the humidity is right or the user says so.
    dry_for(a, 0, 210, 210);
    for (int stage = 1; stage < Auto::kMaxPasses; stage++) {
        v.units[0].temp = 26;
        v.units[0].rh = 35;
        s = run(a, 2 * hour + 120);
        CHECK(s.start == 0 && a.find(0)->pass == stage);
        dry_for(a, 0, 360, 360);
    }
    v.units[0].temp = 26;
    v.units[0].rh = 35;
    s = run(a, 2 * hour + 120);
    CHECK(phase(a, 0) == Phase::Stuck && has(s, What::Stuck, 0));
    CHECK(run(a, 48 * hour).start < 0 && a.approve(now) == 0 && !a.retry(1) && a.retry(0) && phase(a, 0) == Phase::Due);
    CHECK(a.approve(now) == 1);

    // Stopped before its time: nothing else starts, neither this AMS nor the others.
    fill();
    Auto b;
    run(b, 2 * hour);
    CHECK(b.approve(now) == 2 && b.step(v, now += 30).start == 0);
    dry_for(b, 0, 720, 30);
    v.units[0].temp = 40;
    s = run(b, 300);
    CHECK(s.start < 0 && has(s, What::Stopped, 0) && phase(b, 0) == Phase::Cooling && phase(b, 1) == Phase::Due && b.find(0)->note == Note::Stopped);
    v.units[0].temp = 25;
    v.units[0].rh = 43;
    CHECK(run(b, 24 * hour).start < 0 && phase(b, 0) == Phase::Due);
    // The report flickers briefly: that is not an end.
    CHECK(b.approve(now) == 2 && b.step(v, now += 30).start == 0);
    dry_for(b, 0, 720, 20);
    b.step(v, now += 30);
    v.units[0].left_min = 700;
    b.step(v, now += 10);
    CHECK(phase(b, 0) == Phase::Drying);
    // Connection lost until after the end: it counts as completed.
    v.fresh = false;
    run(b, 13 * hour);
    CHECK(phase(b, 0) == Phase::Drying);
    v.fresh = true;
    v.units[0].left_min = 0;
    v.units[0].temp = 25;
    v.units[0].rh = 18;
    run(b, 120);
    CHECK(phase(b, 0) == Phase::Cooling && b.find(0)->pass == 1);

    // Halt: names the AMS that is heating, withdraws everything.
    fill();
    Auto c;
    run(c, 2 * hour);
    c.approve(now);
    int stop[kMaxUnits];
    CHECK(c.halt(stop) == 0 && phase(c, 0) == Phase::Due);
    c.approve(now);
    CHECK(c.step(v, now += 30).start == 0 && c.halt(stop) == 1 && stop[0] == 0 && phase(c, 0) == Phase::Due && run(c, 5 * hour).start < 0);
    // The AMS never starts: three attempts, ten minutes apart, then the approval is gone.
    c.approve(now);
    v.units[1].blocked = true;
    int starts = 0;
    bool failed = false;
    for (int i = 0; i < 200; i++) {
        s = c.step(v, now += 30);
        starts += s.start == 0;
        failed = failed || has(s, What::StartFailed, 0);
    }
    CHECK(starts == 3 && failed && phase(c, 0) == Phase::Due && c.find(0)->note == Note::StartFailed && phase(c, 1) == Phase::Queued);
    // The AMS reports the start late: still ours, the pass counts.
    Auto late;
    fill();
    run(late, 2 * hour);
    late.approve(now);
    CHECK(late.step(v, now += 30).start == 0);
    run(late, 120);
    CHECK(phase(late, 0) == Phase::Queued && late.find(0)->tries == 1);
    dry_for(late, 0, 720, 720);
    CHECK(phase(late, 0) == Phase::Drying && late.find(0)->own);
    run(late, 90);
    CHECK(late.find(0)->pass == 1);
    fill();
    v.units[1].blocked = true;
    // An approval lasts three days.
    run(c, 73 * hour);
    CHECK(phase(c, 1) == Phase::Due && c.find(1)->note == Note::Expired);

    // Started by hand: respected, does not count as a pass, does not end other approvals.
    fill();
    Auto d;
    run(d, 2 * hour);
    d.approve(now);
    v.units[2].left_min = 100;
    CHECK(run(d, 90).start < 0 && phase(d, 128) == Phase::Drying);
    v.units[2].left_min = 0;
    CHECK(run(d, 120).start == 0 && phase(d, 128) == Phase::Cooling && d.find(128)->pass == 0);
    // Stopped before it got warm: nothing has to cool down, the AMS is not set aside.
    {
        const auto fresh_due = [&](Auto &x) {
            fill();
            v.units[1].rh = v.units[2].rh = 20;
            run(x, 2 * hour);
            CHECK(phase(x, 0) == Phase::Due && x.approve(now) == 1 && x.step(v, now += 10).start == 0);
        };
        int units[kMaxUnits];
        // Halted after 3 s, before the AMS reports the drying (2026-12-25: counted as somebody else's, 6 h of cooling).
        Auto x;
        fresh_due(x);
        CHECK(x.halt(units) == 1 && units[0] == 0);
        v.units[0].left_min = 360;
        x.step(v, now += 10);
        CHECK(phase(x, 0) == Phase::Drying && !x.find(0)->own);
        v.units[0].left_min = 0;
        CHECK(run(x, 120).start < 0 && phase(x, 0) == Phase::Due && x.approve(now) == 1 && x.step(v, now += 10).start == 0);
        // Whatever remaining time it reports while it stops.
        x.halt(units);
        v.units[0].left_min = 1;
        x.step(v, now += 10);
        v.units[0].left_min = 0;
        CHECK(run(x, 120).start < 0 && phase(x, 0) == Phase::Due);
        // The same right after connecting to the printer.
        Auto early;
        fresh_due(early);
        v.fresh = false;
        early.step(v, now += 10);
        v.fresh = true;
        early.step(v, now += 10);
        early.halt(units);
        v.units[0].left_min = 360;
        early.step(v, now += 10);
        v.units[0].left_min = 0;
        CHECK(run(early, 120).start < 0 && phase(early, 0) == Phase::Due);
        // Stopped just after the first report: remembered as stopped, and due again.
        Auto y;
        fresh_due(y);
        v.units[0].left_min = 360;
        y.step(v, now += 10);
        CHECK(phase(y, 0) == Phase::Drying && y.find(0)->own);
        y.halt(units);
        v.units[0].left_min = 0;
        s = run(y, 120);
        CHECK(has(s, What::Stopped, 0) && phase(y, 0) == Phase::Due && y.find(0)->note == Note::Stopped && y.find(0)->pass == 0);
        // Already warm by then: it has to cool down.
        Auto warm;
        fresh_due(warm);
        v.units[0].left_min = 360;
        warm.step(v, now += 10);
        v.units[0].left_min = 0;
        v.units[0].temp = 34;
        run(warm, 120);
        CHECK(phase(warm, 0) == Phase::Cooling);
        // Started and stopped at the printer: the same, if its beginning was seen.
        Auto z;
        fill();
        run(z, 2 * hour);
        v.units[2].left_min = 720;
        z.step(v, now += 10);
        v.units[2].left_min = 0;
        run(z, 120);
        CHECK(phase(z, 128) == Phase::Idle && phase(z, 0) == Phase::Due);
        // Already drying when the connection comes up, over soon after: nobody knows how warm it is.
        Auto joined;
        v.units[2].left_min = 700;
        joined.step(v, now += 10);
        v.units[2].left_min = 0;
        run(joined, 120);
        CHECK(phase(joined, 128) == Phase::Cooling);
        // Its last few minutes: over as planned, not stopped.
        Auto last;
        run(last, 600);
        v.units[2].left_min = 1;
        last.step(v, now += 10);
        v.units[2].left_min = 0;
        run(last, 120);
        CHECK(phase(last, 128) == Phase::Cooling);
        // The last cold value says nothing about an AMS that somebody else has dried, until it has been judged anew.
        CHECK(!last.judged(128, now) && last.judged(0, now) && last.judged(77, now) && last.judged(128, now + Auto::kCoolMaxS));
        fill();
    }
    // Several at the same time: whoever has power joins, one start at a time, each after a look at new reports.
    {
        fill();
        v.units[2].rh = 43;
        Auto p;
        run(p, 2 * hour);
        CHECK(p.approve(now) == 3 && p.step(v, now += 30).start == 0);
        CHECK(p.step(v, now += 30).start < 0);         // the first one has not reported yet
        v.units[0].left_min = 360;
        CHECK(p.step(reported(), now += 30).start < 0 && p.step(reported(), now += 60).start < 0);
        CHECK(p.step(reported(), now += 60).start == 128);   // AMS-B has no power, the AMS HT has its own
        v.units[2].left_min = 240;
        CHECK(run(p, hour).start < 0 && phase(p, 1) == Phase::Queued && phase(p, 128) == Phase::Drying);
        CHECK(p.halt(stop) == 2 && stop[0] + stop[1] == 128);
        p.approve(now);
        // Power according to the report, but it does not start: no failure, waits until one of the others is done.
        adapters = true;
        CHECK(run(p, 60).start == 1);
        s = run(p, 3 * hour);
        CHECK(s.start < 0 && s.events == 0 && phase(p, 1) == Phase::Queued && p.find(1)->tries == 0 && p.find(1)->approved_until > 0);
        v.units[2].left_min = 5;
        run(p, 60);
        v.units[2].left_min = 0;
        CHECK(run(p, 300).start == 1);
        v.units[1].left_min = 360;
        run(p, 60);
        CHECK(phase(p, 1) == Phase::Drying && p.find(1)->own);
        adapters = false;
    }
    // The plug of its power adapter is still off: wanted, so that it is switched on, but not started yet.
    {
        fill();
        v.units[0].rh = v.units[2].rh = 20;
        v.units[1].dark = true;
        Auto p;
        run(p, 2 * hour);
        CHECK(p.approve(now) == 1 && run(p, 600).start < 0 && p.wants(v, 1, now) && p.more(v, now));
        v.units[1].dark = false;
        CHECK(run(p, 60).start == 1);
    }
    // During a print: only AMS the print does not need, and only once that is known for certain.
    {
        fill();
        v.units[2].rh = 43;
        Auto p;
        run(p, 2 * hour);
        p.approve(now);
        v.busy = true;
        CHECK(run(p, hour).start < 0);                 // unknown: nothing starts
        v.use_known = v.units[0].in_use = true;
        CHECK(v.held(v.units[0]) && !v.held(v.units[1]) && p.step(v, now += 30).start == 1);
        v.units[1].left_min = 360;
        CHECK(run(p, 600).start == 128);
        v.units[2].left_min = 240;
        run(p, 60);
        // The next print needs AMS-B: its drying is stopped, once; no AMS loses its approval.
        v.busy = v.units[0].in_use = false;
        v.units[0].blocked = true;
        run(p, 60);
        v.busy = v.units[1].in_use = true;
        CHECK(p.step(v, now += 30).stop < 0 && p.step(v, now += 60).stop < 0 && p.step(v, now += 60).stop == 1);
        CHECK(p.step(v, now += 30).stop < 0);
        v.units[1].left_min = 0;
        s = run(p, 90);
        CHECK(!has(s, What::Stopped, 1) && phase(p, 1) == Phase::Cooling && p.find(1)->pass == 0 && p.find(1)->approved_until > 0);
        // Cooled down, still too damp, the print goes on: waits; afterwards the drying continues.
        CHECK(run(p, 5 * hour).start < 0 && phase(p, 1) == Phase::Queued);
        v.busy = v.units[1].in_use = false;
        CHECK(run(p, 60).start == 1);
        // The printer itself ends a drying when a print starts: not an intervention either.
        v.units[1].left_min = 360;
        run(p, 600);
        v.busy = true;
        run(p, 30);
        v.units[1].left_min = 0;
        s = run(p, 90);
        CHECK(!has(s, What::Stopped, 1) && phase(p, 1) == Phase::Cooling && p.find(1)->approved_until > 0);
        // Much later in the print, someone stops it: approval gone.
        CHECK(run(p, 5 * hour).start == 1);
        v.units[1].left_min = 360;
        run(p, hour);
        v.units[1].left_min = 0;
        s = run(p, 90);
        CHECK(has(s, What::Stopped, 1) && p.find(1)->approved_until == 0);
        v.busy = v.use_known = false;
    }
    fill();
    // Restart: saved and restored. After a power failure the approval is gone.
    Auto e;
    e.restore(d.tracks());
    CHECK(phase(e, 0) == Phase::Starting && phase(e, 1) == Phase::Queued);
    e.drop_approvals();
    CHECK(phase(e, 0) == Phase::Due && phase(e, 1) == Phase::Due && run(e, hour).start < 0);
    // Spools removed, not watched any more or AMS gone: nothing is left over.
    e.approve(now);
    v.units[0].goal = 0;
    v.ready = false;
    run(e, 60);
    CHECK(phase(e, 0) == Phase::Idle && phase(e, 1) == Phase::Queued);
    v.count = 1;
    run(e, 60);
    CHECK(e.find(1) == nullptr);

    // Course: one value per half hour, gaps stay visible, at most seven days.
    History r;
    CHECK(r.add(t0, 43, false) && !r.add(t0 + 60, 44, false) && r.add(t0 + 1800, 11, true) && r.size() == 2);
    CHECK(r.rh(0) == 43 && !r.heating(0) && r.rh(1) == 11 && r.heating(1) && r.rh(2) == -1);
    CHECK(r.add(t0 + 4 * 1800, -1, false) && r.size() == 5 && r.rh(2) == -1 && r.rh(4) == -1 && r.end() == t0 + 4 * 1800);
    for (int i = 5; i < 400; i++) r.add(t0 + i * 1800, i % 100, false);
    CHECK(r.size() == History::kSize && r.rh(History::kSize - 1) == 99 && r.rh(0) == (400 - History::kSize) % 100 && r.plausible());
    CHECK(r.add(t0 + 5000 * 1800LL, 50, false) && r.size() == 1);
    CHECK(r.add(t0, 40, false) && r.size() == 1 && r.end() == t0);   // the clock was wrong before
}

// Schedule for automatic drying: time window, power, approvals by itself.
TEST(test_night)
{
    using namespace core::night;
    namespace ad = core::autodry;
    using ad::Phase;
    const char *old = getenv("TZ");
    const std::string before = old != nullptr ? old : "";
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    const auto at = [](int y, int mo, int d, int h, int mi) {
        struct tm t = {};
        t.tm_year = y - 1900, t.tm_mon = mo - 1, t.tm_mday = d, t.tm_hour = h, t.tm_min = mi, t.tm_isdst = -1;
        return static_cast<int64_t>(mktime(&t));
    };

    // Settings: stored as text, nonsense switches off.
    Plan p;
    CHECK(!p.on && p.valid() && p.length() == 7 * 60 && window(p, at(2026, 12, 23, 23, 30)).start == 0);
    p.on = true;
    p.days = 0x1F;   // Monday to Friday
    p.margin = 12;
    Plan q;
    q.parse(p.text());
    CHECK(q.on && !q.ask && q.days == 0x1F && q.from == 1380 && q.to == 360 && q.margin == 12);
    for (const char *bad : {"", "1", "1 auto 127 1380 360", "1 auto 0 1380 360 15", "1 auto 127 1440 360 15", "1 auto 127 60 120 15", "1 auto 127 60 60 15", "1 auto 127 1380 360 99", "1 auto 300 1380 360 15"}) {
        q.on = true;
        q.parse(bad);
        CHECK(!q.on && q.valid() && q.from == 1380);
    }

    // 2026-12-23 is a Wednesday. The evening counts on which the window begins.
    Window w = window(p, at(2026, 12, 23, 12, 0));
    CHECK(w.start == at(2026, 12, 23, 23, 0) && w.end == at(2026, 12, 24, 6, 0) && !w.open(at(2026, 12, 23, 12, 0)));
    w = window(p, at(2026, 12, 26, 3, 0));      // Saturday morning belongs to Friday
    CHECK(w.open(at(2026, 12, 26, 3, 0)) && w.start == at(2026, 12, 25, 23, 0));
    w = window(p, at(2026, 12, 26, 6, 0));      // over: next one on Monday
    CHECK(w.start == at(2026, 12, 28, 23, 0));
    p.ask = true;                               // with an approval every evening counts
    CHECK(window(p, at(2026, 12, 26, 12, 0)).start == at(2026, 12, 26, 23, 0));
    p.ask = false;
    p.days = 1 << 2;                            // only Wednesday, already over: in a week
    CHECK(window(p, at(2026, 12, 24, 7, 0)).start == at(2026, 12, 30, 23, 0));
    p.days = 0x7F;
    p.from = 9 * 60, p.to = 16 * 60;            // during the day
    CHECK(window(p, at(2026, 12, 23, 10, 0)).end == at(2026, 12, 23, 16, 0));
    p.from = 23 * 60, p.to = 6 * 60;            // the night the clocks change is an hour longer or shorter
    w = window(p, at(2026, 10, 24, 23, 30));
    CHECK(w.end - w.start == 8 * 3600);
    w = window(p, at(2027, 3, 27, 23, 30));
    CHECK(w.end - w.start == 6 * 3600);

    // Power: 20 s steps.
    const Window night{at(2026, 12, 23, 23, 0), at(2026, 12, 24, 6, 0)};
    int64_t now = night.start - 3600;
    View v;
    v.window = night;
    v.automatic = true;
    v.printer = {.set = true, .known = true};
    v.count = 2;
    v.units[0] = {.id = 0, .damp = true};
    v.units[1] = {.id = 128, .damp = true, .socket = {.set = true, .known = true}};
    std::string log;
    // Carries out what is wanted; returns what was switched.
    const auto run = [&](Power &pw, int64_t seconds) {
        log.clear();
        for (const int64_t end = now + seconds; now < end;) {
            now += 20;
            const Step s = pw.step(v, now);
            if (s.printer >= 0) {
                log += s.printer ? "P+" : "P-";
                v.printer.on = s.printer == 1;
                if (!v.printer.on) v.online = false;
            }
            if (s.unit >= 0) {
                log += s.unit_on ? "H+" : "H-";
                for (Unit &u : v.units) {
                    if (u.plug_id() == s.unit) u.socket.on = s.unit_on;
                }
            }
        }
        return log;
    };
    const auto report = [&](int temp) {
        v.online = true;
        for (int i = 0; i < v.count; i++) v.units[i].reported = true, v.units[i].temp = temp;
    };
    Power pw;
    CHECK(run(pw, 3500).empty());                       // before the window
    CHECK(run(pw, 200) == "P+" && pw.own().printer == 1);
    report(25);
    v.units[0].wants = v.units[1].wants = true;
    CHECK(run(pw, 60) == "H+" && pw.owns(128));
    v.units[0].wants = v.units[1].wants = false;
    v.units[0].active = v.units[1].active = true;
    CHECK(run(pw, 4 * 3600).empty());
    v.units[1].active = false;
    v.units[1].temp = 78;
    CHECK(run(pw, 1800).empty());                       // still hot
    v.units[1].temp = 40;
    CHECK(run(pw, 60) == "H-");
    CHECK(run(pw, 1200).empty() && !pw.owns(128));      // AMS-A is still drying: the printer stays on
    v.units[0].active = false;
    v.units[0].temp = 60;
    CHECK(run(pw, 1800).empty());
    v.units[0].temp = 44;
    CHECK(run(pw, 60) == "P-");
    CHECK(run(pw, 3600).empty() && pw.own().printer == 0);
    // Still damp according to the last value: only once per window by itself.
    now = night.start + 3600 * 2;
    CHECK(run(pw, 600).empty());

    // Switched on, but dry after all: off again after 15 minutes. Too little time left: not at all.
    now = night.start;
    Power dry;
    CHECK(run(dry, 60) == "P+");
    report(22);
    v.units[0].damp = v.units[1].damp = false;
    CHECK(run(dry, 700).empty() && run(dry, 300) == "P-");
    v.units[0].damp = true;
    now = night.end - 2 * 3600;
    Power late;
    CHECK(run(late, 3600).empty());

    // Was on already: stays on. Without a plug or without an answer from it nothing is switched.
    now = night.start;
    v.printer.on = true;
    report(22);
    Power other;
    CHECK(run(other, 7 * 3600).empty());
    v.printer = {.set = true};
    now = night.start;
    CHECK(run(other, 600).empty());
    v.printer = {};
    CHECK(run(other, 600).empty());

    // Someone prints: the printer now belongs to them. Someone switches it off: stays off until the next window.
    v.printer = {.set = true, .known = true};
    now = night.start;
    Power used;
    CHECK(run(used, 60) == "P+");
    v.busy = true;
    run(used, 60);
    v.busy = v.units[0].damp = false;
    CHECK(used.own().printer == 0 && run(used, 7 * 3600).empty() && v.printer.on);
    v.printer.on = v.online = false;
    v.units[0].damp = true;
    now = night.start;
    Power off;
    CHECK(run(off, 60) == "P+");
    v.printer.on = false;
    v.units[0].wants = true;                            // even with an approval
    CHECK(run(off, 3600).empty());
    v.window = {night.start + 86400, night.end + 86400};
    CHECK(run(off, 86400) == "P+");
    // Restart of the device: it still knows what it switched on.
    Power again;
    again.restore(off.own());
    v.units[0].wants = v.units[0].damp = false;
    report(22);
    CHECK(run(again, 1200) == "P-");
    // … and if the plug was switched off meanwhile, a later switch-on is not ours.
    again.restore({.printer = 1});
    run(again, 60);
    v.printer.on = true;
    CHECK(again.own().printer == 0 && run(again, 3600).empty());

    // AMS HT approved during the day: gets its power without a window, too. Switched off by hand: not on again.
    v.window = {};
    v.automatic = false;
    report(22);
    v.units[1].wants = true;
    Power day;
    CHECK(run(day, 60) == "H+");
    v.units[1].socket.on = false;
    CHECK(run(day, 600).empty());
    v.units[1].wants = false;
    run(day, 60);
    v.units[1].wants = true;
    CHECK(run(day, 60) == "H+");
    v.units[1].socket = {};                             // plug removed in the settings
    run(day, 60);
    CHECK(!day.owns(128));

    // Without a connection the load decides: maybe someone started a print at the printer.
    Power gone;
    now = night.start;
    v.window = night;
    v.printer = {.set = true, .known = true};
    v.units[0].wants = v.units[1].wants = false;
    v.units[0].damp = true;
    v.busy = v.online = v.units[0].active = v.units[1].active = false;
    v.automatic = true;
    v.units[1].socket = {};
    CHECK(run(gone, 60) == "P+");
    v.units[0].damp = false;
    v.online = false;
    v.load = true;
    CHECK(run(gone, 8 * 3600).empty() && gone.own().printer == 1);
    v.load = false;
    CHECK(run(gone, 60) == "P-");
    v.load = false;

    // Approvals by the schedule: threshold, end of the window, stages across several nights.
    ad::View a;
    a.fresh = a.ready = true;
    a.count = 2;
    a.units[0] = {.id = 0, .can_dry = true, .goal = 30, .rh = 46, .temp = 25};
    a.units[1] = {.id = 1, .can_dry = true, .goal = 30, .rh = 43, .temp = 25};
    ad::Auto x;
    const auto steps = [&](int64_t seconds) {
        ad::Step last;
        for (const int64_t end = now + seconds; now < end;) {
            now += 30;
            const ad::Step s = x.step(a, now);
            if (s.start >= 0 || s.events > 0) last = s;
        }
        return last;
    };
    const auto stage = [&] {   // six hours of drying as reported by the printer
        for (int m = 360; m > 0; m -= 5) {
            a.units[0].left_min = m;
            steps(300);
        }
        a.units[0].left_min = 0;
    };
    now = night.start - 2 * 3600;
    CHECK(steps(7200 - 60).start < 0 && x.find(0)->phase == Phase::Due);
    a.window_start = night.start, a.window_end = night.end, a.night_margin = 15;
    ad::Step s = steps(300);
    CHECK(s.start == 0 && s.until == night.end && x.find(1)->phase == Phase::Due && x.find(0)->night == 1);
    stage();
    a.units[0].temp = 26;
    steps(3600);
    a.window_start = a.window_end = 0;
    CHECK(x.find(0)->pass == 1);
    steps(3 * 3600);                                    // not dry yet, but the window is over: waits, without a complaint
    CHECK(x.find(0)->phase == Phase::Due && x.find(0)->note == ad::Note::None && x.find(0)->night == 0);
    for (int n = 1; n < ad::Auto::kMaxPasses; n++) {    // the following nights; the last one ends with the desiccant
        now = night.start + n * 86400;
        a.window_start = now, a.window_end = now + 7 * 3600;
        CHECK(steps(300).start == 0);
        stage();
        steps(3000);
        a.window_start = a.window_end = 0;
        steps(3 * 3600);
    }
    CHECK(x.find(0)->phase == Phase::Stuck && x.find(0)->pass == ad::Auto::kMaxPasses);
    // Someone stops it: nothing more by itself in this window, but in the next one.
    x = {};
    now = night.start - 7200;
    steps(7200 - 60);
    a.window_start = night.start, a.window_end = night.end;
    CHECK(steps(300).start == 0);
    int stop[ad::kMaxUnits];
    a.units[0].left_min = 355;
    steps(60);
    CHECK(x.halt(stop) == 1 && stop[0] == 0);
    a.units[0].left_min = 0;
    CHECK(steps(6 * 3600).start < 0 && x.find(0)->phase == Phase::Due);
    a.window_start = a.window_end = 0;
    steps(3600);
    a.window_start = night.start + 86400, a.window_end = night.end + 86400;
    now = a.window_start;
    CHECK(steps(300).start == 0);
    // Stopped before the window began, cooled down inside it: that was not a problem of this window (night of 2026-12-27).
    // Also if the window begins while the end of the drying is still being confirmed (kOffHoldS).
    for (const int64_t before : {55 * 60, 60}) {   // 60: seen as off 30 s before, confirmed 30 s after the beginning
        x = {};
        a.count = 1;
        a.night_margin = 5;
        a.window_start = a.window_end = 0;
        a.units[0].rh = 46;
        now = night.start - before - 3 * 3600;
        steps(2 * 3600);
        CHECK(x.approve(now) == 1 && steps(60).start == 0);
        a.units[0].left_min = 355;
        steps(3600 - 60);
        a.units[0].left_min = 0;                        // by hand
        a.units[0].rh = 36;                             // below the limit without a schedule, above that of the schedule
        CHECK(now == night.start - before);
        steps(before);
        a.window_start = night.start, a.window_end = night.end;
        CHECK(steps(ad::Auto::kCoolMinS - before).start < 0 && x.find(0)->phase == Phase::Cooling && x.find(0)->note == ad::Note::Stopped);
        s = steps(120);
        CHECK(s.start == 0 && s.until == night.end && x.find(0)->night == 1 && x.find(0)->note == ad::Note::None);
        // Stopped once more, this time inside the window: nothing more until it is over, then again.
        a.units[0].left_min = 355;
        steps(600);
        a.units[0].left_min = 0;
        CHECK(steps(night.end - now - 60).start < 0 && x.find(0)->phase == Phase::Idle && x.find(0)->note == ad::Note::Stopped);
        a.window_start = a.window_end = 0;
        CHECK(steps(3600).start < 0);
        now = night.start + 86400;
        a.window_start = night.start + 86400, a.window_end = night.end + 86400;
        CHECK(steps(300).start == 0);
    }
    a.count = 2;
    a.units[0].left_min = 0;
    a.units[0].rh = 46;
    // Only after an approval: it waits for the window, nothing starts by itself.
    x = {};
    a.night_margin = 0;
    a.only_window = true;
    a.window_start = a.window_end = 0;
    now = night.start - 5 * 3600;
    steps(7200);
    CHECK(x.approve(now) == 2 && !x.wants(a, 0, now) && steps(2 * 3600).start < 0);
    now = night.start;
    a.window_start = night.start, a.window_end = night.end;
    CHECK(x.wants(a, 0, now));
    s = steps(60);
    CHECK(s.start == 0 && s.until == night.end);
    // Too late for a useful stage: waits for the next window, the approval stays.
    x = {};
    a.window_start = a.window_end = 0;
    now = night.end - 5 * 3600;
    steps(2 * 3600);
    x.approve(now);
    a.window_start = night.start, a.window_end = night.end;
    now = night.end - 7000;
    CHECK(steps(6900).start < 0 && x.find(0)->phase == Phase::Queued);
    // By itself, and approved by hand during the day: the first stage starts at once and takes its time, the next ones
    // keep to the window (on 2026-12-29 the third one ran into the morning, the fourth would have followed at noon).
    for (const bool schedule : {true, false}) {
        x = {};
        a.count = 1;
        a.units[0] = {.id = 0, .can_dry = true, .goal = 30, .rh = 46, .temp = 25};
        a.only_window = false;
        a.later_in_window = schedule;
        a.night_margin = schedule ? 5 : 0;
        a.window_start = a.window_end = 0;
        now = night.start - 12 * 3600;
        steps(2 * 3600);
        CHECK(x.approve(now) == 1 && x.wants(a, 0, now));
        s = steps(60);
        CHECK(s.start == 0 && s.until == 0);
        stage();
        a.units[0].rh = 34;                             // better, not there yet, below the threshold of the schedule
        s = steps(ad::Auto::kCoolMinS + 600);
        CHECK(x.find(0)->pass == 1 && now < night.start);
        if (!schedule) {
            CHECK(s.start == 0 && s.until == 0);        // without a schedule one stage follows the other
            continue;
        }
        // Waits, and nobody has to keep the power on for it.
        CHECK(s.start < 0 && x.find(0)->phase == Phase::Queued && !x.wants(a, 0, now) && !x.more(a, now));
        now = night.start;
        a.window_start = night.start, a.window_end = night.end;
        CHECK(x.wants(a, 0, now) && x.more(a, now));
        s = steps(60);
        CHECK(s.start == 0 && s.until == night.end && x.find(0)->night == 0);
        stage();
        a.window_start = a.window_end = 0;
        CHECK(steps(12 * 3600).start < 0 && x.find(0)->pass == 2 && x.find(0)->phase == Phase::Queued);
        // Approved again: a new beginning, at once.
        x.halt(stop);
        CHECK(x.find(0)->phase == Phase::Due && x.approve(now) == 1);
        s = steps(60);
        CHECK(s.start == 0 && s.until == 0);
    }
    a.later_in_window = false;
    a.night_margin = 0;

    // No humidity value for a while (an AMS reports 0 % right after switching on, an AMS HT without its
    // power): that is not "dry". Recommendation, approval and stages stay until there is a value again.
    x = {};
    a = {};
    a.fresh = true;
    a.count = 2;
    a.units[0] = {.id = 0, .can_dry = true, .goal = 30, .rh = 46, .temp = 25};
    a.units[1] = {.id = 1, .can_dry = true, .goal = 30, .rh = 33, .temp = 25};
    now = night.start + 20 * 86400;
    steps(2 * 3600);
    a.units[0].rh = -1;
    steps(1800);
    CHECK(x.find(0)->phase == Phase::Due);
    CHECK(x.approve(now) == 1);
    steps(1800);
    CHECK(x.find(0)->phase == Phase::Queued && x.find(0)->approved_until > now);
    a.ready = true;
    a.units[0].rh = 46;
    CHECK(steps(60).start == 0);
    stage();
    a.units[0].rh = -1;
    steps(ad::Auto::kCoolMinS + 600);
    CHECK(x.find(0)->phase == Phase::Cooling && x.find(0)->pass == 1);      // cooled down, nothing measured yet
    {
        ad::Auto silent = x;                                                // it never reports again: given up at last
        for (int64_t t = now; t < now + ad::Auto::kCoolMaxS; t += 30) silent.step(a, t);
        CHECK(silent.find(0)->phase == Phase::Idle && silent.find(0)->approved_until == 0);
    }
    a.ready = false;
    a.units[0].rh = 41;
    steps(60);
    CHECK(x.find(0)->phase == Phase::Queued && x.find(0)->pass == 1);       // not dry: the next stage follows
    a.units[0].rh = -1;
    steps(600);
    CHECK(x.find(0)->phase == Phase::Queued);
    a.units[0].rh = 30;
    steps(60);
    CHECK(x.find(0)->phase == Phase::Idle);                                 // a real value at the target ends it

    // An AMS HT dried here and cools down: its plug stays on until the humidity was measured, like the printer.
    now = night.start;
    v = {};
    v.window = night;
    v.automatic = true;
    v.printer = {.set = true, .known = true};
    v.count = 2;
    v.units[0] = {.id = 0, .damp = true};
    v.units[1] = {.id = 128, .damp = true, .socket = {.set = true, .known = true}};
    Power ht;
    CHECK(run(ht, 60) == "P+");
    report(25);
    v.units[1].wants = true;
    CHECK(run(ht, 60) == "H+");
    v.units[1].wants = false;
    v.units[1].active = true;
    CHECK(run(ht, 3600).empty());
    v.units[1].active = false;
    v.units[1].cooling = true;
    v.units[1].temp = 30;
    v.units[0].damp = v.units[1].damp = false;
    CHECK(run(ht, 2 * 3600).empty() && ht.owns(128) && v.units[1].socket.on);
    v.units[1].cooling = false;                                             // measured: nothing left to do
    CHECK(run(ht, 900) == "H-P-");

    // AMS-B (id 1) hangs on the plug of the AMS HT: on when one of them needs it, off when both are done and cold.
    now = night.start;
    v = {};
    v.window = night;
    v.automatic = v.online = true;
    v.printer = {.set = true, .known = true, .on = true};
    v.count = 3;
    v.units[0] = {.id = 0, .reported = true, .temp = 25};
    v.units[1] = {.id = 1, .reported = true, .temp = 25, .socket = {.set = true, .known = true}, .plug = 128};
    v.units[2] = {.id = 128, .reported = true, .temp = 25, .socket = {.set = true, .known = true}};
    Power both;
    v.units[0].wants = v.units[0].active = true;
    CHECK(run(both, 600).empty());                                          // AMS-A has no plug
    v.units[1].active = true;
    CHECK(run(both, 600).empty());                                          // dries already, without its adapter
    v.units[1].active = false;
    v.units[1].wants = true;
    CHECK(run(both, 60) == "H+" && both.owns(128) && !both.owns(1) && v.units[1].socket.on && v.units[2].socket.on);
    v.units[2].wants = true;
    CHECK(run(both, 600).empty());
    v.units[1].wants = v.units[2].wants = false;
    v.units[1].active = v.units[2].active = true;
    v.units[2].temp = 80;
    CHECK(run(both, 3600).empty());
    v.units[2].active = false;                                              // the AMS HT is done and cold, AMS-B is not
    v.units[2].temp = 25;
    CHECK(run(both, 3600).empty() && v.units[1].socket.on);
    v.units[1].active = false;
    v.units[1].temp = 60;
    CHECK(run(both, 1800).empty());                                         // still warm
    v.units[1].temp = 30;
    CHECK(run(both, 900) == "H-" && !v.units[2].socket.on);
    v.units[1].wants = true;
    CHECK(run(both, 60) == "H+" && !both.declined(128));
    v.units[1].socket.on = v.units[2].socket.on = false;                    // by hand: AMS-B goes on without it
    CHECK(run(both, 600).empty() && both.declined(128) && !both.declined(1) && !both.owns(128));

    // Told to switch off, but the plug refuses (hot nozzle), then there is work again. Whoever switches the
    // printer off later did that by hand: it stays off for this window, also after a restart of the device.
    now = night.start;
    v.printer = {.set = true, .known = true};
    v.online = false;
    v.units[0] = {.id = 0, .damp = true};
    v.units[1] = {.id = 128};
    Power refused;
    CHECK(run(refused, 60) == "P+");
    report(25);
    v.units[0].damp = false;
    bool asked = false;
    for (const int64_t end = now + 1200; now < end;) {
        now += 20;
        asked = refused.step(v, now).printer == 0 || asked;                 // not carried out
    }
    CHECK(asked && v.printer.on && refused.own().printer == 1);
    v.units[0].wants = v.units[0].active = true;
    CHECK(run(refused, 600).empty());
    v.units[0].active = false;
    v.printer.on = v.online = false;                                        // by hand
    CHECK(run(refused, 1800).empty() && refused.own().printer == 0);
    CHECK(refused.memo().declined == 1 && refused.memo().used == night.end);
    Power kept;
    kept.restore(refused.own(), refused.memo());
    v.units[0].damp = true;
    CHECK(run(kept, 1800).empty());
    v.window = {night.start + 86400, night.end + 86400};                    // the next window starts anew
    now = v.window.start;
    CHECK(run(kept, 60) == "P+" && kept.memo().declined == 0);

    if (before.empty()) unsetenv("TZ");
    else setenv("TZ", before.c_str(), 1);
    tzset();
}
