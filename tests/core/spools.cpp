#include "check.hpp"

TEST(test_parse_valid)
{
    Spool s;
    const ParseError e = parse(R"({"material":" PLA ","subtype":"Matt","brand":"X","colors":["#FF0000","#00ff00"],
        "nozzle_min_c":190,"nozzle_max_c":220,"label_g":1000,"empty_g":250,"gross_g":900,
        "tag":"04A1B2C3D4E5F6","archived":false})", s);
    CHECK(!e);
    CHECK(strcmp(s.material, "PLA") == 0);       // spaces removed
    CHECK(s.color_count == 2);
    CHECK(s.colors[0] == 0xFF0000);
    CHECK(s.colors[1] == 0x00FF00);
    CHECK(strcmp(s.tag, "04a1b2c3d4e5f6") == 0); // converted to lower case
    CHECK(s.remaining_g() == 650);
}

TEST(test_parse_errors)
{
    Spool s;
    ParseError e = parse(R"({"brand":"X"})", s);
    CHECK(e && strcmp(e.field, "material") == 0 && strcmp(e.reason, "required") == 0);
    e = parse(R"({"material":"   "})", s);
    CHECK(e && strcmp(e.reason, "required") == 0);
    e = parse(R"({"material":"PLA","colors":["red"]})", s);
    CHECK(e && strcmp(e.field, "colors") == 0);
    e = parse(R"({"material":"PLA","colors":["#000000","#000000","#000000","#000000","#000000"]})", s);
    CHECK(e && strcmp(e.reason, "too_long") == 0);
    e = parse(R"({"material":"PLA","label_g":-5})", s);
    CHECK(e && strcmp(e.field, "label_g") == 0 && strcmp(e.reason, "range") == 0);
    e = parse(R"({"material":"PLA","nozzle_min_c":230,"nozzle_max_c":200})", s);
    CHECK(e && strcmp(e.field, "nozzle_max_c") == 0);
    e = parse(R"({"material":"PLA","tag":"xyz1"})", s);
    CHECK(e && strcmp(e.field, "tag") == 0);
    e = parse(R"({"material":"0123456789abcdef"})", s);   // 16 characters do not fit into 16 bytes
    CHECK(e && strcmp(e.reason, "too_long") == 0);
    e = parse(R"({"material":"PLA","note":"a\u0001b"})", s);
    CHECK(e && strcmp(e.field, "note") == 0);
    // Errors do not change the spool.
    Spool keep;
    strcpy(keep.material, "PETG");
    keep.label_g = 750;
    CHECK(parse(R"({"material":"PLA","label_g":99999})", keep));
    CHECK(strcmp(keep.material, "PETG") == 0 && keep.label_g == 750);
}

TEST(test_partial_update)
{
    Spool s;
    CHECK(!parse(R"({"material":"PLA","brand":"A","label_g":1000})", s));
    CHECK(!parse(R"({"brand":"B"})", s));     // material is missing but stays set
    CHECK(strcmp(s.material, "PLA") == 0 && strcmp(s.brand, "B") == 0 && s.label_g == 1000);
    CHECK(!parse(R"({"gross_g":-1})", s));    // -1 = unknown
    CHECK(s.gross_g == kUnknown && s.remaining_g() == 1000);
}

TEST(test_inventory_ops)
{
    Inventory inv;
    Spool a;
    CHECK(!parse(R"({"material":"PLA","tag":"aabbccdd"})", a));
    CHECK(inv.add(a, 100) == Result::Ok && a.id == 1 && a.created == 100);
    Spool b;
    CHECK(!parse(R"({"material":"PETG","tag":"AABBCCDD"})", b));
    CHECK(inv.add(b, 101) == Result::TagInUse);
    b.tag[0] = '\0';
    CHECK(inv.add(b, 101) == Result::Ok && b.id == 2);
    CHECK(inv.find_by_tag("aabbccdd")->id == 1);

    Spool c = *inv.find(2);
    strcpy(c.tag, "aabbccdd");
    CHECK(inv.update(c, 200) == Result::TagInUse);
    strcpy(c.tag, "11223344");
    CHECK(inv.update(c, 200) == Result::Ok);
    CHECK(inv.find(2)->created == 101 && inv.find(2)->updated == 200);

    Spool d = duplicate_of(*inv.find(1));
    CHECK(d.id == 0 && d.tag[0] == '\0' && d.gross_g == kUnknown);
    CHECK(inv.add(d, 300) == Result::Ok && d.id == 3);

    CHECK(inv.remove(2) == Result::Ok);
    CHECK(inv.remove(2) == Result::NotFound);
    Spool ghost;
    ghost.id = 99;
    strcpy(ghost.material, "PLA");
    CHECK(inv.update(ghost, 1) == Result::NotFound);
    CHECK(inv.size() == 2);
}

TEST(test_roundtrip_and_replay)
{
    Inventory inv;
    std::vector<std::string> log;
    for (int i = 0; i < 5; i++) {
        Spool s;
        CHECK(!parse(R"({"material":"PLA","brand":"Ä-Marke","colors":["#123456"],"note":"Zeile mit \"Zitat\""})", s));
        CHECK(inv.add(s, 1000 + i) == Result::Ok);
        log.push_back(put_line(s));
    }
    CHECK(inv.remove(3) == Result::Ok);
    log.push_back(del_line(3));

    // Rebuild from the log alone
    Inventory r1;
    for (const auto &l : log) CHECK(apply_log_line(r1, l));
    CHECK(r1.size() == 4 && r1.find(3) == nullptr && r1.next_id() == 6);
    CHECK(strcmp(r1.find(5)->brand, "Ä-Marke") == 0);
    CHECK(strcmp(r1.find(5)->note, "Zeile mit \"Zitat\"") == 0);
    CHECK(r1.find(5)->colors[0] == 0x123456 && r1.find(5)->created == 1004);

    // Snapshot in the middle of the log, then the whole log once more:
    // repeating it must not change the result.
    std::vector<std::string> snap{snapshot_header(inv.next_id())};
    for (const Spool &s : inv.all()) snap.push_back(spool_line(s));
    Inventory r2;
    for (const auto &l : snap) CHECK(apply_snapshot_line(r2, l));
    for (const auto &l : log) CHECK(apply_log_line(r2, l));
    CHECK(r2.size() == 4 && r2.next_id() == 6);
    for (const Spool &s : inv.all()) {
        CHECK(spool_line(*r2.find(s.id)) == spool_line(s));
    }

    // Broken lines are detected, empty ones ignored.
    CHECK(!apply_log_line(r2, "{\"op\":\"put\""));
    CHECK(!apply_log_line(r2, "{\"op\":\"zap\"}"));
    CHECK(apply_log_line(r2, ""));
    CHECK(!apply_snapshot_line(r2, R"({"format":"fremd","v":1})"));
    CHECK(!apply_snapshot_line(r2, R"({"material":"PLA"})"));   // without id
}

TEST(test_limits)
{
    Inventory inv;
    for (size_t i = 0; i < Inventory::kMaxSpools; i++) {
        Spool s;
        strcpy(s.material, "PLA");
        CHECK(inv.add(s, 0) == Result::Ok);
        if (g_failed) return;
    }
    Spool s;
    strcpy(s.material, "PLA");
    CHECK(inv.add(s, 0) == Result::Full);
    CHECK(Inventory::kMaxSpools == 1000);
    // Deleting makes room again; the number of a deleted spool is not given out a second time.
    CHECK(inv.remove(500) == Result::Ok && inv.add(s, 0) == Result::Ok && s.id == 1001);
    // Numbers given out again: the lowest free one, not a blocked one, and only if there is one.
    CHECK(inv.remove(20) == Result::Ok && inv.remove(10) == Result::Ok && inv.remove(30) == Result::Ok);
    const std::vector<uint32_t> blocked = {0, 10, 10, 4000000000u};
    CHECK(inv.add(s, 0, &blocked) == Result::Ok && s.id == 20);
    CHECK(inv.add(s, 0, &blocked) == Result::Ok && s.id == 30);
    CHECK(inv.add(s, 0, &blocked) == Result::Ok && s.id == 500);
    CHECK(inv.add(s, 0, &blocked) == Result::Full && inv.remove(1001) == Result::Ok && inv.remove(1) == Result::Ok);
    CHECK(inv.add(s, 0) == Result::Ok && s.id == 1002);          // switched off: a new one
    const std::vector<uint32_t> none;
    CHECK(inv.add(s, 0, &none) == Result::Ok && s.id == 1);
    Inventory fresh;
    CHECK(fresh.add(s, 0, &none) == Result::Ok && s.id == 1 && fresh.add(s, 0, &none) == Result::Ok && s.id == 2);
    s.count = 3;
    CHECK(fresh.add(s, 0, &none) == Result::Ok && s.id == 3 && fresh.remove(1) == Result::Ok);
    Spool one;
    CHECK(fresh.split(3, "", 0, one, &none) == Result::Ok && one.id == 1 && fresh.find(3)->count == 2);
    s.count = 1;
    // What a former version has stored is read in any case.
    s.id = 5000;
    CHECK(inv.size() == Inventory::kMaxSpools && inv.put_raw(s) == Result::Ok && inv.size() == Inventory::kMaxSpools + 1);
}

TEST(test_usage)
{
    Spool s;
    CHECK(!parse(R"({"material":"PLA","label_g":1000,"empty_g":200})", s));
    s.add_usage(4.35f);
    CHECK(s.used_dg == 44 && s.remaining_g() == 996);   // without a weighing: label weight minus consumption
    s.add_usage(-3.0f);
    s.add_usage(0.0f);
    CHECK(s.used_dg == 44);
    s.add_usage(2000.0f);
    CHECK(s.remaining_g() == 0);                        // not below zero
    s.used_dg = 0;
    CHECK(!parse(R"({"gross_g":700})", s));
    s.add_usage(50.04f);
    CHECK(s.remaining_g() == 450);                      // 700 - 200 - 50
    s.add_usage(1e9f);
    CHECK(s.used_dg == kMaxWeightG * 10);               // capped

    // JSON round trip
    s.used_dg = 123;
    s.weigh_needed = true;
    JsonDocument doc;
    to_json(s, doc.to<JsonObject>());
    CHECK(doc["used_g"].as<double>() > 12.29 && doc["used_g"].as<double>() < 12.31 && doc["weigh_needed"] == true);
    Spool t;
    strcpy(t.material, "X");
    CHECK(!from_json(doc.as<JsonObjectConst>(), t, false));
    CHECK(t.used_dg == 123 && t.weigh_needed);
    CHECK(parse(R"({"used_g":-1})", t).field != nullptr);
    CHECK(parse(R"({"used_g":"5"})", t).field != nullptr);
    CHECK(parse(R"({"weigh_needed":1})", t).field != nullptr);
    CHECK(!parse(R"({"used_g":7})", t) && t.used_dg == 70);

    // A new weighing resets the consumption, other changes do not
    Inventory inv;
    Spool a;
    CHECK(!parse(R"({"material":"PLA","gross_g":900,"empty_g":200})", a));
    CHECK(inv.add(a, 1) == Result::Ok);
    Spool b = *inv.find(a.id);
    b.add_usage(10);
    b.weigh_needed = true;
    CHECK(inv.update(b, 2) == Result::Ok && inv.find(a.id)->used_dg == 100 && inv.find(a.id)->remaining_g() == 690);
    b = *inv.find(a.id);
    b.gross_g = 880;
    CHECK(inv.update(b, 3) == Result::Ok && inv.find(a.id)->used_dg == 0 && !inv.find(a.id)->weigh_needed);
    {   // a weighing taken back brings its consumption with it
        core::Spool back = *inv.find(a.id);
        const core::Spool now = back;
        back.gross_g += 100;
        back.used_dg = 77;
        back.weigh_needed = true;
        CHECK(inv.update(back, 3, true) == Result::Ok && inv.find(a.id)->used_dg == 77 && inv.find(a.id)->weigh_needed);
        back = now;
        CHECK(inv.update(back, 3) == Result::Ok && inv.find(a.id)->used_dg == 0);
    }
    Spool d = duplicate_of(*inv.find(a.id));
    CHECK(d.used_dg == 0 && !d.weigh_needed);
}

TEST(test_spool_extras)
{
    // Additional tags, opacity, TD value, total amount: round trip
    Spool s;
    CHECK(!parse(R"({"material":"PETG","colors":["#ff0000","#00ff00"],"alpha":[128,255],"td":4.25,"printed_g":12.3,
        "tag":"04AA","tags":["04bb","04CC"]})", s));
    CHECK(strcmp(s.tags[0], "04bb") == 0 && strcmp(s.tags[1], "04cc") == 0);
    CHECK(s.alpha[0] == 128 && s.alpha[1] == 255 && s.td_e2 == 425 && s.printed_dg == 123);
    JsonDocument doc;
    to_json(s, doc.to<JsonObject>());
    CHECK(strcmp(doc["colors"][0], "#ff0000") == 0);    // opacity stays a separate field
    Spool t;
    CHECK(!from_json(doc.as<JsonObjectConst>(), t, false));
    CHECK(t.alpha[0] == 128 && t.td_e2 == 425 && t.printed_dg == 123 && t.has_tag("04cc") && !t.has_tag(""));

    // Ordinary spool: the rarely used fields are not written to the line at all
    Spool plain;
    CHECK(!parse(R"({"material":"PLA","colors":["#ffffff"]})", plain));
    doc.clear();
    to_json(plain, doc.to<JsonObject>());
    CHECK(doc["tags"].isNull() && doc["alpha"].isNull() && doc["td"].isNull() && doc["printed_g"].isNull());

    // If the first tag is missing, another one moves up; duplicates are dropped
    CHECK(!parse(R"({"tag":""})", t));
    CHECK(strcmp(t.tag, "04bb") == 0 && strcmp(t.tags[0], "04cc") == 0 && t.tags[1][0] == '\0');
    CHECK(!parse(R"({"tags":["04bb","04dd"]})", t));
    CHECK(strcmp(t.tag, "04bb") == 0 && strcmp(t.tags[0], "04dd") == 0 && t.tags[1][0] == '\0');
    CHECK(!parse(R"({"tags":[]})", t) && t.tags[0][0] == '\0');
    // Fewer colors than before: the opacity of the dropped ones is back to full
    CHECK(!parse(R"({"colors":["#0000ff"],"alpha":[]})", s) && s.alpha[0] == 255 && s.alpha[1] == 255);
    CHECK(parse(R"({"tags":["zz"]})", t) && parse(R"({"tags":["04aa","04ab","04ac"]})", t) && parse(R"({"tags":"04aa"})", t));
    CHECK(parse(R"({"alpha":[300]})", t) && parse(R"({"alpha":7})", t) && parse(R"({"td":101})", t) && parse(R"({"printed_g":-1})", t));

    // Add tags until all places are taken
    Spool a;
    strcpy(a.material, "PLA");
    CHECK(a.add_tag("0401") && strcmp(a.tag, "0401") == 0);
    CHECK(a.add_tag("0402") && a.add_tag("0402") && a.add_tag("0403") && !a.add_tag("0404") && !a.add_tag("nix"));
    CHECK(a.has_tag("0403") && !a.has_tag("0404"));

    // Inventory: each tag belongs to exactly one spool or location
    Inventory inv;
    CHECK(inv.add(a, 1) == Result::Ok);
    CHECK(inv.find_by_tag("0403") != nullptr && inv.find_by_tag("0403")->id == a.id);
    Spool b;
    strcpy(b.material, "ABS");
    strcpy(b.tag, "0499");
    strcpy(b.tags[0], "0402");
    CHECK(inv.add(b, 1) == Result::TagInUse);
    b.tags[0][0] = '\0';
    CHECK(inv.add(b, 1) == Result::Ok);
    b.add_tag("0403");
    CHECK(inv.update(b, 2) == Result::TagInUse);
    Location l;
    strcpy(l.name, "Regal");
    strcpy(l.tag, "0402");
    CHECK(inv.put_location(l, "", 1) == Result::TagInUse);
    strcpy(l.tag, "0410");
    CHECK(inv.put_location(l, "", 1) == Result::Ok);
    b = *inv.find(b.id);
    b.add_tag("0410");
    CHECK(inv.update(b, 2) == Result::TagInUse);
    CHECK(inv.update(a, 2) == Result::Ok);              // own tags do not get in the way

    // Consumption: since the weighing and in total
    Spool u = *inv.find(a.id);
    u.add_usage(10.0f);
    CHECK(inv.update(u, 3) == Result::Ok);
    u.gross_g = 500;
    CHECK(inv.update(u, 4) == Result::Ok && inv.find(a.id)->used_dg == 0 && inv.find(a.id)->printed_dg == 100);
    const Spool d = duplicate_of(*inv.find(a.id));
    CHECK(d.tags[0][0] == '\0' && d.tag[0] == '\0' && d.printed_dg == 0);

    // Own tag on the other side: it leads to the spool in the AMS as well
    Spool two;
    strcpy(two.material, "PLA");
    strcpy(two.tag, "11223344");
    strcpy(two.tags[0], "aabbccdd");
    CHECK(inv.add(two, 5) == Result::Ok);
    bambu::TrayTag tt;
    strcpy(tt.uuid, "0123456789ABCDEF0123456789ABCDEF");
    strcpy(tt.tag_uid, "aabbccdd00000100");
    CHECK(bambu::match(inv, tt).spool == two.id);
}

TEST(test_stock)
{
    Spool s;
    CHECK(!parse(R"({"material":"PLA","count":3,"label_g":1000,"empty_g":200,"location":"Regal"})", s) && s.stock());
    CHECK(parse(R"({"material":"PLA","count":0})", s) && parse(R"({"material":"PLA","count":1000})", s));
    // A stock entry has no tag, weighing, consumption or Bambu identifier
    ParseError e = parse(R"({"tag":"04aabb"})", s);
    CHECK(e && strcmp(e.field, "count") == 0 && strcmp(e.reason, "stock") == 0);
    CHECK(parse(R"({"gross_g":900})", s) && parse(R"({"used_g":1})", s) && parse(R"({"weigh_needed":true})", s));
    CHECK(!s.has_tag("04aabb") && s.stock());
    JsonDocument doc;
    to_json(s, doc.to<JsonObject>());
    CHECK(doc["count"] == 3);
    Spool one;
    strcpy(one.material, "PLA");
    doc.clear();
    to_json(one, doc.to<JsonObject>());
    CHECK(doc["count"].isNull());

    Inventory inv;
    CHECK(inv.add(s, 1) == Result::Ok);
    inv.adopt_locations();
    CHECK(inv.count_at("Regal") == 3);
    CHECK(pick::for_slot(inv, "PLA", 0, false, 0, 0, 0, [](uint32_t) { return false; }).empty());
    CHECK(pick::for_tag(inv, "PLA").size() == 1);
    Spool bad = *inv.find(s.id);
    strcpy(bad.tag, "04aabb");
    CHECK(inv.update(bad, 2) == Result::Invalid);
    bad.id = 0;
    CHECK(inv.add(bad, 2) == Result::Invalid);

    // Splitting: the new spool gets the tag, the rest shrinks down to an ordinary spool
    Spool n;
    CHECK(inv.split(s.id, "04aabb", 5, n) == Result::Ok);
    CHECK(n.id != s.id && !n.stock() && n.has_tag("04aabb") && n.created == 5 && strcmp(n.location, "Regal") == 0);
    CHECK(inv.find(s.id)->count == 2 && inv.find(s.id)->updated == 5 && inv.count_at("Regal") == 3);
    CHECK(inv.split(s.id, "04aabb", 6, n) == Result::TagInUse && inv.find(s.id)->count == 2);
    CHECK(inv.split(s.id, "", 7, n) == Result::Ok && n.tag[0] == '\0' && inv.find(s.id)->count == 1);
    CHECK(inv.split(s.id, "", 8, n) == Result::Invalid);
    CHECK(inv.split(999, "", 8, n) == Result::NotFound);
    CHECK(inv.size() == 3 && inv.count_at("Regal") == 3);
    CHECK(duplicate_of(s).count == 1);

    // Do not offer it as a matching spool for a Bambu spool in the slot
    bambu::TrayTag t;
    strcpy(t.uuid, "0123456789ABCDEF0123456789ABCDEF");
    strcpy(t.material, "PLA");
    CHECK(!bambu::candidate_ok(t, s) && bambu::candidate_ok(t, one));
}

TEST(test_small_items)
{
    // Unlink a tag: the next one moves up
    Spool s;
    CHECK(!parse(R"({"material":"PLA","tag":"0401","tags":["0402","0403"]})", s));
    CHECK(!s.remove_tag("0499"));
    CHECK(s.remove_tag("0401") && strcmp(s.tag, "0402") == 0 && strcmp(s.tags[0], "0403") == 0 && s.tags[1][0] == '\0');
    CHECK(s.remove_tag("0403") && strcmp(s.tag, "0402") == 0 && s.tags[0][0] == '\0');
    CHECK(s.remove_tag("0402") && s.tag[0] == '\0' && !s.remove_tag(""));

    // Location tag: address with special characters, round trip through the data area
    CHECK(ndef::location_url("spulwart", "Regal Ä/1") == "http://spulwart.local/#location=Regal%20%C3%84%2F1");
    uint8_t area[ndef::kMaxArea];
    const size_t n = ndef::build_location_area("Regal Ä/1", "spulwart", 144, area, sizeof(area));
    CHECK(n > 0 && n % 4 == 0);
    size_t off = 0, len = 0, need = 0;
    CHECK(ndef::find_message(area, n, &off, &len, &need) == ndef::Tlv::Found);
    ndef::Record r[2];
    CHECK(ndef::parse_message(area + off, len, r, 2) == 1);
    std::string url;
    CHECK(ndef::decode_uri(r[0].payload, r[0].payload_len, url) && url == ndef::location_url("spulwart", "Regal Ä/1"));
    CHECK(ndef::spool_id_from_url(url.c_str()) == 0);
    // Longest location name, special characters only: fits on an NTAG215, not on an Ultralight
    const char *wide = "ÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄ";
    CHECK(ndef::build_location_area(wide, "spulwart", 496, area, sizeof(area)) > 0);
    CHECK(ndef::build_location_area(wide, "spulwart", 48, area, sizeof(area)) == 0);

    // Event list: newest first, identical consecutive ones in one line, ring buffer
    static events::Log log;
    CHECK(log.size() == 0);
    events::Event e;
    e.kind = events::Kind::WifiDown;
    e.value = 201;
    e.uptime_s = 5;
    log.add(e);
    e.uptime_s = 9;
    log.add(e);
    CHECK(log.size() == 1 && log.newest(0).repeat == 2 && log.newest(0).uptime_s == 9);
    e.value = 202;
    log.add(e);
    CHECK(log.size() == 2 && log.newest(0).value == 202 && log.newest(1).value == 201);
    // What an AMS measured belongs to the event: the same change with other values is a line of its own.
    events::Event dry;
    CHECK(dry.rh == -1 && dry.temp == events::kNoTemp);
    dry.kind = events::Kind::DryEnd;
    dry.temp = 45, dry.rh = 19;
    log.add(dry);
    dry.rh = 20;
    log.add(dry);
    log.add(dry);
    dry.temp = 44;
    log.add(dry);
    CHECK(log.size() == 5 && log.newest(0).temp == 44 && log.newest(1).repeat == 2 && log.newest(1).rh == 20 && log.newest(2).rh == 19);
    for (int i = 0; i < 400; i++) {
        e.value = 1000 + i;
        log.add(e);
    }
    CHECK(log.size() == events::Log::kMax && log.newest(0).value == 1399 && log.newest(events::Log::kMax - 1).value == 1250);
    CHECK(strcmp(events::kind_name(events::Kind::UpdateFailed), "update_failed") == 0);
}

static ParseError parse_loc(const char *json, Location &l)
{
    JsonDocument doc;
    if (deserializeJson(doc, json)) return {"<json>", "invalid"};
    return from_json(doc.as<JsonObjectConst>(), l);
}

static Spool make_spool(const char *material, const char *brand, const char *location = "", uint16_t place = 0)
{
    Spool s;
    strcpy(s.material, material);
    strcpy(s.brand, brand);
    strcpy(s.location, location);
    s.place = place;
    return s;
}

TEST(test_locations)
{
    // Parsing
    Location l;
    CHECK(parse_loc(R"({"places":3})", l) && strcmp(parse_loc(R"({"places":3})", l).reason, "required") == 0);
    CHECK(!parse_loc(R"({"name":"  Regal A  ","places":3,"tag":"A1B2C3D4"})", l));
    CHECK(strcmp(l.name, "Regal A") == 0 && l.places == 3 && strcmp(l.tag, "a1b2c3d4") == 0);
    Location bad;
    CHECK(strcmp(parse_loc(R"({"name":"X","places":1000})", bad).reason, "range") == 0);
    CHECK(strcmp(parse_loc(R"({"name":"X","tag":"zz"})", bad).reason, "invalid") == 0);
    CHECK(strcmp(parse_loc(R"({"name":"0123456789012345678901234567890123"})", bad).reason, "too_long") == 0);
    CHECK(same_name("Büro Regal", "BÜRO REGAL") == false);   // case is ignored for ASCII only
    CHECK(same_name("Regal a", "REGAL A"));

    // Create, names and tags unique
    Inventory inv;
    CHECK(inv.put_location(l, "", 1) == Result::Ok);
    Location dup;
    strcpy(dup.name, "regal a");
    CHECK(inv.put_location(dup, "", 1) == Result::NameInUse);
    Location b;
    strcpy(b.name, "Kiste");
    strcpy(b.tag, "a1b2c3d4");
    CHECK(inv.put_location(b, "", 1) == Result::TagInUse);   // Regal A already has the tag
    b.tag[0] = '\0';
    CHECK(inv.put_location(b, "", 1) == Result::Ok);
    CHECK(inv.put_location(b, "Gibtsnicht", 1) == Result::NotFound);
    // A spool tag and a location tag are mutually exclusive
    Spool t = make_spool("PLA", "X");
    strcpy(t.tag, "a1b2c3d4");
    CHECK(inv.add(t, 2) == Result::TagInUse);
    strcpy(t.tag, "55667788");
    CHECK(inv.add(t, 2) == Result::Ok);   // id 1, without a location
    strcpy(b.tag, "55667788");
    CHECK(inv.put_location(b, "Kiste", 2) == Result::TagInUse);
    b.tag[0] = '\0';

    // Store spools, and places
    Spool s2 = make_spool("PETG", "Marke B", "regal A", 2);   // spelling is adjusted
    CHECK(inv.add(s2, 3) == Result::Ok && strcmp(inv.find(2)->location, "Regal A") == 0 && inv.find(2)->place == 2);
    Spool s3 = make_spool("PETG", "Marke B", "Regal A", 2);
    CHECK(inv.add(s3, 3) == Result::NoPlace);                // place 2 is taken
    s3.place = 4;
    CHECK(inv.add(s3, 3) == Result::Invalid);                // only 3 places
    s3.place = 0;
    CHECK(inv.add(s3, 3) == Result::Ok);                     // works without a place
    Spool s4 = make_spool("PLA", "Marke C", "Kiste", 7);
    CHECK(inv.add(s4, 3) == Result::Ok && inv.find(4)->place == 0);   // Kiste has no numbers
    CHECK(inv.count_at("regal a") == 2 && inv.count_at("Kiste") == 1);
    CHECK(inv.free_places("Regal A") == 2 && inv.free_places("Kiste") == -1 && inv.free_places("nix") == 0);
    CHECK(inv.free_place("Regal A", 3) == 1);
    CHECK(inv.free_place("Regal A", 2) == 2);                // own place counts as free

    CHECK(inv.store(3, "Regal A", 0, 10) == Result::Ok && inv.find(3)->place == 1 && !inv.find(3)->out);
    CHECK(inv.free_places("Regal A") == 1);
    CHECK(inv.store(1, "Regal A", 1, 10) == Result::NoPlace);
    CHECK(inv.store(1, "Regal A", 9, 10) == Result::Invalid);
    CHECK(inv.store(1, "Regal A", 0, 10) == Result::Ok && inv.find(1)->place == 3);
    CHECK(inv.free_places("Regal A") == 0);
    Spool s5 = make_spool("PLA", "Marke C");
    CHECK(inv.add(s5, 11) == Result::Ok);   // id 5
    CHECK(inv.store(5, "Regal A", 0, 12) == Result::NoPlace);   // full
    CHECK(inv.store(5, "nix", 0, 12) == Result::NotFound);
    CHECK(inv.store(99, "Kiste", 0, 12) == Result::NotFound);
    // Storing again keeps the own place, out is cleared
    Spool o = *inv.find(2);
    o.out = true;
    CHECK(inv.update(o, 13) == Result::Ok && inv.find(2)->out);
    CHECK(inv.store(2, "Regal A", 0, 14) == Result::Ok && inv.find(2)->place == 2 && !inv.find(2)->out);
    // Archived spools do not occupy a place
    Spool ar = *inv.find(1);
    ar.archived = true;
    CHECK(inv.update(ar, 15) == Result::Ok && inv.free_places("Regal A") == 1 && inv.count_at("Regal A") == 2);
    ar.archived = false;
    CHECK(inv.update(ar, 16) == Result::Ok);
    // In use again: not in storage; its place only if nobody has taken it, a rest of 0 g is no longer believed
    ar = *inv.find(1);
    const uint16_t own = ar.place;
    ar.archived = true;
    ar.empty_g = ar.gross_g = 200;
    ar.used_dg = 0;
    CHECK(inv.update(ar, 16) == Result::Ok && inv.find(1)->remaining_g() == 0);
    CHECK(inv.reuse(1, 17) == Result::Ok && !inv.find(1)->archived && inv.find(1)->out && inv.find(1)->place == own);
    CHECK(inv.find(1)->gross_g == kUnknown && inv.find(1)->empty_g == 200 && inv.find(1)->remaining_g() == kUnknown && inv.find(1)->updated == 17);
    CHECK(inv.reuse(1, 18) == Result::Ok && inv.find(1)->updated == 17);   // it is already
    CHECK(inv.reuse(99, 18) == Result::NotFound);
    ar = *inv.find(1);
    ar.archived = true;
    ar.gross_g = 480;
    CHECK(inv.update(ar, 18) == Result::Ok && inv.store(5, "Regal A", own, 18) == Result::Ok);
    CHECK(inv.reuse(1, 19) == Result::Ok && inv.find(1)->place == 0 && inv.find(1)->remaining_g() == 280);   // marked by mistake
    CHECK(strcmp(inv.find(1)->location, "Regal A") == 0 && inv.find(5)->place == own);
    CHECK(inv.store(5, "Kiste", 0, 19) == Result::Ok && inv.store(1, "Regal A", own, 19) == Result::Ok);

    // Reduced number of places: writing back unchanged (weighing) does not fail
    Location small = *inv.find_location("Regal A");
    small.places = 1;
    CHECK(inv.put_location(small, "Regal A", 17) == Result::Ok);
    Spool w = *inv.find(1);   // place 3 > 1
    w.gross_g = 900;
    CHECK(inv.update(w, 18) == Result::Ok && inv.find(1)->place == 3);
    w.place = 2;
    CHECK(inv.update(w, 19) == Result::Invalid);
    small.places = 3;
    CHECK(inv.put_location(small, "Regal A", 20) == Result::Ok);

    // Suggestion: own location; otherwise same material (and brand)
    Location c;
    strcpy(c.name, "PETG-Fach");
    c.places = 5;
    CHECK(inv.put_location(c, "", 21) == Result::Ok);
    Spool s6 = make_spool("PETG", "Marke B", "PETG-Fach", 1);
    CHECK(inv.add(s6, 22) == Result::Ok);   // id 6
    Spool s7 = make_spool("PETG", "Marke B");
    CHECK(inv.add(s7, 23) == Result::Ok);   // id 7
    Inventory::Suggestion sg = inv.suggest(7);   // Regal A is full, PETG-Fach has PETG
    CHECK(sg.loc != nullptr && strcmp(sg.loc->name, "PETG-Fach") == 0 && sg.place == 2);
    sg = inv.suggest(4);   // own location Kiste (without numbers)
    CHECK(sg.loc != nullptr && strcmp(sg.loc->name, "Kiste") == 0 && sg.place == 0);
    sg = inv.suggest(5);   // PLA: Kiste has PLA (Marke C)
    CHECK(sg.loc != nullptr && strcmp(sg.loc->name, "Kiste") == 0);
    CHECK(inv.suggest(99).loc == nullptr);

    // Renaming takes the spools along; the log can be replayed
    std::vector<std::string> log;
    Inventory base = inv;   // state before the log
    Location ren = *inv.find_location("Regal A");
    strcpy(ren.name, "Regal Nord");
    CHECK(inv.put_location(ren, "Regal A", 30) == Result::Ok);
    log.push_back(loc_put_line(ren, "Regal A", 30));
    CHECK(inv.find_location("Regal A") == nullptr && inv.count_at("Regal Nord") == 3);
    CHECK(strcmp(inv.find(2)->location, "Regal Nord") == 0 && inv.find(2)->updated == 30);
    CHECK(inv.remove_location("Kiste", 31) == Result::Ok);
    log.push_back(loc_del_line("Kiste", 31));
    CHECK(inv.find(4)->location[0] == '\0' && inv.find(4)->place == 0);
    CHECK(inv.remove_location("Kiste", 31) == Result::NotFound);
    for (int pass = 0; pass < 2; pass++) {   // applying it twice gives the same result
        for (const auto &line : log) CHECK(apply_log_line(base, line));
    }
    CHECK(base.locations().size() == inv.locations().size());
    for (const Spool &x : inv.all()) CHECK(spool_line(*base.find(x.id)) == spool_line(x));

    // A stock takes one place per spool, next to each other
    {
        Inventory st;
        Location l;
        strcpy(l.name, "Regal");
        l.places = 8;
        CHECK(st.put_location(l, "", 1) == Result::Ok);
        auto stock = [](int count, uint16_t place) {
            Spool x = make_spool("ABS", "Marke A", "Regal", place);
            x.count = static_cast<uint16_t>(count);
            return x;
        };
        Spool a = stock(3, 2), one = stock(1, 0), big = stock(4, 0);
        CHECK(st.add(a, 1) == Result::Ok && a.last_place() == 4 && st.free_places("Regal") == 5);
        for (uint16_t p = 2; p <= 4; p++) {
            one.place = p;
            CHECK(st.add(one, 1) == Result::NoPlace);
        }
        Spool two = stock(2, 1);
        CHECK(st.add(two, 1) == Result::NoPlace);   // 1 is free, 2 is not
        two.place = 8;
        CHECK(st.add(two, 1) == Result::NoPlace);   // would end behind the last place
        two.place = 9;
        CHECK(st.add(two, 1) == Result::Invalid);
        CHECK(st.add(big, 1) == Result::Ok && big.last_place() == 0 && st.free_places("Regal") == 5);   // without a place
        CHECK(st.free_place("Regal", 0) == 1 && st.free_place("Regal", big.id) == 5 && st.free_place("Regal", a.id) == 2);
        CHECK(st.suggest(big.id).place == 5);
        CHECK(st.store(big.id, "Regal", 1, 2) == Result::NoPlace && st.store(big.id, "Regal", 6, 2) == Result::NoPlace);
        CHECK(st.store(big.id, "Regal", 0, 2) == Result::Ok && st.find(big.id)->place == 5 && st.free_places("Regal") == 1);
        CHECK(st.store(big.id, "Regal", 0, 2) == Result::Ok && st.find(big.id)->place == 5);
        // More spools need more places, fewer or the same number never fail
        Spool g = *st.find(a.id);
        g.count = 4;
        CHECK(st.update(g, 3) == Result::NoPlace && st.find(a.id)->count == 3);
        g.place = 1;
        CHECK(st.update(g, 3) == Result::Ok && st.free_places("Regal") == 0 && st.suggest(big.id).place == 5);
        // Splitting: the last place goes to the new spool, nothing becomes free
        Spool n;
        CHECK(st.split(a.id, "04aabb", 4, n) == Result::Ok && n.place == 4 && st.find(a.id)->last_place() == 3 && st.free_places("Regal") == 0);
        CHECK(st.split(a.id, "04aabb", 4, n) == Result::TagInUse && st.find(a.id)->count == 3);
        for (int i = 0; i < 2; i++) CHECK(st.split(a.id, "", 4, n) == Result::Ok);
        CHECK(n.place == 2 && !st.find(a.id)->stock() && st.find(a.id)->place == 1 && st.free_places("Regal") == 0);
        // Older data: the stock had one place only, others lie on what are its places now
        Spool x = *st.find(a.id);
        x.count = 3;
        CHECK(st.put_raw(x) == Result::Ok && st.free_places("Regal") == 0);
        x.price_ct = 100;
        CHECK(st.update(x, 5) == Result::Ok);   // can still be changed
        CHECK(st.split(a.id, "", 6, n) == Result::Ok && n.place == 0 && st.find(a.id)->count == 2);
        x = *st.find(big.id);
        x.archived = true;
        CHECK(st.update(x, 7) == Result::Ok && st.free_places("Regal") == 4);
        Spool in = stock(1, 7);
        CHECK(st.add(in, 8) == Result::Ok && st.reuse(big.id, 9) == Result::Ok && st.find(big.id)->place == 0);   // one of its places is taken
    }

    // Order: unknown and repeated names are skipped, locations that are not named follow in their old order
    auto order = [](Inventory &i, const char *json) {
        JsonDocument d;
        CHECK(!deserializeJson(d, json));
        bool changed = false;
        CHECK(i.arrange_locations(d.as<JsonArrayConst>(), {}, changed) == Result::Ok);
        return changed;
    };
    auto names = [](const Inventory &i) {
        std::string out;
        for (const Location &x : i.locations()) out += std::string(out.empty() ? "" : ",") + x.name;
        return out;
    };
    Inventory shelf;
    for (const char *n : {"A", "B", "C", "D"}) {
        Location x;
        strcpy(x.name, n);
        CHECK(shelf.put_location(x, "", 1) == Result::Ok);
    }
    const Inventory before = shelf;
    CHECK(!order(shelf, "[]") && !order(shelf, R"(["A","B"])") && !order(shelf, R"([1,null,"Z"])") && names(shelf) == "A,B,C,D");
    CHECK(order(shelf, R"(["d","Z","B","D"])") && names(shelf) == "D,B,A,C");
    std::vector<std::string> olog{loc_order_line(shelf.locations())};
    CHECK(olog[0] == R"({"op":"loc_order","names":["D","B","A","C"]})");
    Location moved = *shelf.find_location("B");   // a changed location keeps its place, also with a new name
    strcpy(moved.name, "E");
    CHECK(shelf.put_location(moved, "B", 2) == Result::Ok && names(shelf) == "D,E,A,C");
    olog.push_back(loc_put_line(moved, "B", 2));
    olog.push_back(loc_order_line(shelf.locations()));
    CHECK(shelf.remove_location("A", 3) == Result::Ok);
    olog.push_back(loc_del_line("A", 3));
    Location again;
    strcpy(again.name, "A");
    CHECK(shelf.put_location(again, "", 4) == Result::Ok && names(shelf) == "D,E,C,A");   // new ones come last
    olog.push_back(loc_put_line(again, "", 4));
    // Applied to the state before it and to the snapshot that already contains everything
    for (Inventory start : {before, shelf}) {
        for (const auto &line : olog) CHECK(apply_log_line(start, line));
        CHECK(names(start) == "D,E,C,A");
    }
    CHECK(!apply_log_line(shelf, R"({"op":"loc_order"})") && names(shelf) == "D,E,C,A");

    // Snapshot with locations
    std::vector<std::string> snap{snapshot_header(inv.next_id())};
    for (const Location &x : inv.locations()) snap.push_back(location_line(x));
    for (const Spool &x : inv.all()) snap.push_back(spool_line(x));
    Inventory r;
    for (const auto &line : snap) CHECK(apply_snapshot_line(r, line));
    CHECK(r.locations().size() == 2 && r.find_location("regal nord") != nullptr && names(r) == names(inv));
    CHECK(r.find_location("Regal Nord")->places == 3 && strcmp(r.find_location_by_tag("a1b2c3d4")->name, "Regal Nord") == 0);
    CHECK(r.find(2)->place == 2 && r.size() == inv.size());
    CHECK(!apply_log_line(r, R"({"op":"loc","loc":{"places":2}})"));   // without a name
    CHECK(!apply_log_line(r, R"({"op":"loc_del"})"));

    // Old data: take over the locations from the spools
    Inventory old;
    Spool a1 = make_spool("PLA", "", "Büro Regal Front");
    Spool a2 = make_spool("PLA", "", "Büro Regal links");
    Spool a3 = make_spool("PLA", "", "Büro Regal Front");
    Spool a4 = make_spool("PLA", "", "Keller");
    a4.archived = true;
    CHECK(old.add(a1, 1) == Result::Ok && old.add(a2, 1) == Result::Ok && old.add(a3, 1) == Result::Ok && old.add(a4, 1) == Result::Ok);
    CHECK(old.adopt_locations() == 2 && old.adopt_locations() == 0);
    CHECK(old.find_location("Keller") == nullptr && old.find_location("Büro Regal Front")->places == 0);

    // JSON of the spool with place and out
    Spool js;
    CHECK(!parse(R"({"material":"PLA","place":12,"out":true})", js) && js.place == 12 && js.out);
    CHECK(strcmp(parse(R"({"material":"PLA","place":1000})", js).reason, "range") == 0);
    CHECK(strcmp(parse(R"({"material":"PLA","out":1})", js).reason, "invalid") == 0);
    Spool dd = duplicate_of(js);
    CHECK(dd.place == 0 && !dd.out);
}

// ArduinoJson 7 stores const char arrays only as a pointer. to_json has to copy
// the texts: the source (inventory, temporary copy) may be gone before
// serialization. With ASan, a pointer to freed memory
// shows up immediately.
TEST(test_json_copies_text)
{
    JsonDocument doc;
    {
        auto s = std::make_unique<Spool>();
        s->id = 3;
        std::strcpy(s->material, "PETG");
        std::strcpy(s->brand, "Marke");
        std::strcpy(s->color_name, "Rot");
        std::strcpy(s->location, "Regal");
        std::strcpy(s->note, "Notiz");
        to_json(*s, doc["spool"].to<JsonObject>());
        auto l = std::make_unique<Location>();
        std::strcpy(l->name, "Regal");
        to_json(*l, doc["loc"].to<JsonObject>());
        struct Rec { char name[48]; };
        const auto recs = std::make_unique<const Rec>(Rec{"Druck 1"});
        doc["rec"] = text(recs->name);
        // Overwrite the source, then free it (at the end of the block)
        for (char *f : {s->material, s->brand, s->color_name, s->location, s->note, l->name}) std::memset(f, 'x', 4);
    }
    std::string out;
    serializeJson(doc, out);
    CHECK(out.find("\"material\":\"PETG\"") != std::string::npos);
    CHECK(out.find("\"note\":\"Notiz\"") != std::string::npos);
    CHECK(out.find("\"name\":\"Regal\"") != std::string::npos);
    CHECK(out.find("\"rec\":\"Druck 1\"") != std::string::npos);
    CHECK(out.find("xxx") == std::string::npos);
}

TEST(test_pick)
{
    Inventory inv;
    auto add = [&](const char *mat, uint32_t rgb, const char *tag = "", bool archived = false) {
        Spool s = make_spool(mat, "X");
        if (rgb != 0xFFFFFFFFu) {
            s.colors[0] = rgb;
            s.color_count = 1;
        }
        strcpy(s.tag, tag);
        s.archived = archived;
        CHECK(inv.add(s, 1) == Result::Ok);
        return s.id;
    };
    const uint32_t a = add("PETG", 0xFF0000);             // 1 different material
    const uint32_t b = add("PLA", 0x00FF00);              // 2 PLA green
    const uint32_t c = add("PLA", 0xEE1010, "aabbccdd");  // 3 PLA almost red, with a tag
    const uint32_t d = add("PLA+", 0xFFFFFFFFu);          // 4 PLA without a color
    const uint32_t e = add("PLA", 0xFF0000, "", true);    // 5 archived
    const uint32_t f = add("pla", 0xFF0000);              // 6 PLA red, in a different slot
    const uint32_t g = add("PLA", 0x00FF00);              // 7 PLA green, in this very slot
    // Slot with red PLA; spool 7 is in it, spool 6 elsewhere
    pick::List l = pick::for_slot(inv, "PLA", 0xFFFF0000u, true, g, 0, 0, [&](uint32_t id) { return id == f; });
    std::vector<uint32_t> ids;
    for (const pick::Entry &x : l) ids.push_back(x.id);
    CHECK((ids == std::vector<uint32_t>{c, b, d, f, a}));   // red before green before no color; assigned ones last
    CHECK(l.back().id == a && !l.back().material_ok);
    for (const pick::Entry &x : l) CHECK(x.id != e && x.id != g);
    // Slot without material and color: all match, the newest first, assigned ones last
    l = pick::for_slot(inv, "", 0, false, 0, 0, 0, [&](uint32_t id) { return id == f; });
    ids.clear();
    for (const pick::Entry &x : l) ids.push_back(x.id);
    CHECK((ids == std::vector<uint32_t>{g, d, c, b, a, f}));
    // The slot's previous spool comes first, even with a different material; not if it is assigned
    l = pick::for_slot(inv, "PLA", 0xFFFF0000u, true, g, a, 0, [&](uint32_t id) { return id == f; });
    CHECK(l.front().id == a && l.front().previous && l[1].id == c && !l[1].previous);
    l = pick::for_slot(inv, "PLA", 0xFFFF0000u, true, g, f, 0, [&](uint32_t id) { return id == f; });
    CHECK(l.front().id == c);
    // Unknown tag with PLA: PLA without a tag first, then PLA with a tag, then the rest
    l = pick::for_tag(inv, "PLA");
    ids.clear();
    for (const pick::Entry &x : l) ids.push_back(x.id);
    CHECK((ids == std::vector<uint32_t>{g, f, d, b, c, a}));
    CHECK(l[4].taken && !l[0].taken);
    l = pick::for_tag(inv, "");
    CHECK(l.size() == 6 && l.back().id == c);
}

// Drying per spool: heating in the AMS, dry air, storage format.
TEST(test_care)
{
    namespace cc = core::care;
    using cc::Air;
    CHECK(cc::ams_air(0, true) == Air::Unknown && cc::ams_air(-1, false) == Air::Unknown);
    CHECK(cc::ams_air(25, false) == Air::Dry && cc::ams_air(26, false) == Air::Open && cc::ams_air(29, true) == Air::Dry && cc::ams_air(30, true) == Air::Open);

    core::Spool s;
    s.id = 5;
    strcpy(s.material, "PETG");
    CHECK(!cc::settle(s, Air::Dry, 1000) && s.dry_from == 0);   // never dried: nothing to count
    cc::dried(s, 100000);
    CHECK(cc::settle(s, Air::Dry, 100600) && s.dry_from == 100600 && !cc::settle(s, Air::Dry, 200000));
    CHECK(!cc::settle(s, Air::Unknown, 200000) && s.dry_from == 100600);
    CHECK(cc::settle(s, Air::Open, 100600 + 90 * 60) && s.kept_min == 90 && s.dry_from == 0 && !cc::settle(s, Air::Open, 300000));
    CHECK(cc::settle(s, Air::Dry, 300000) && cc::settle(s, Air::Open, 299000) && s.kept_min == 90);   // clock set back
    CHECK(cc::settle(s, Air::Dry, 400000));
    s.used_at = 390000;

    // Storage: everything comes back; by hand only the date can be set, which starts counting anew.
    JsonDocument doc;
    core::to_json(s, doc.to<JsonObject>());
    core::Spool r;
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), r, true) && r.dried == 100000 && r.kept_min == 90 && r.dry_from == 400000 && r.used_at == 390000);
    core::Spool hand = s;
    deserializeJson(doc, "{\"dried\":100000,\"kept_min\":1,\"used_at\":5}");
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), hand, false) && hand.kept_min == 90 && hand.used_at == 390000);
    deserializeJson(doc, "{\"dried\":500000}");
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), hand, false) && hand.dried == 500000 && hand.kept_min == 0 && hand.dry_from == 0);
    deserializeJson(doc, "{\"dried\":-1}");
    CHECK(strcmp(core::from_json(doc.as<JsonObjectConst>(), hand, false).field, "dried") == 0);
    deserializeJson(doc, "{\"dried\":\"x\"}");
    CHECK(bool(core::from_json(doc.as<JsonObjectConst>(), hand, false)));
    deserializeJson(doc, "{\"dried\":0}");
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), hand, false) && hand.dried == 0);
    core::Spool plain;
    strcpy(plain.material, "PLA");
    core::to_json(plain, doc.to<JsonObject>());
    CHECK(doc["dried"].isNull() && doc["used_at"].isNull());
    const core::Spool copy = core::duplicate_of(s);
    CHECK(copy.dried == 0 && copy.kept_min == 0 && copy.dry_from == 0 && copy.used_at == 0);

    core::Inventory inv;
    core::Spool a = plain;
    a.dried = 5000;
    CHECK(inv.add(a, 1000) == core::Result::Ok && inv.find(a.id)->dried == 1000);   // not in the future
    a.dried = 900;
    CHECK(inv.update(a, 2000) == core::Result::Ok && inv.find(a.id)->updated == 2000);
    cc::dried(a, 3000);
    strcpy(a.note, "x");
    CHECK(inv.set_care(a) == core::Result::Ok && inv.find(a.id)->dried == 3000 && inv.find(a.id)->updated == 2000 && inv.find(a.id)->note[0] == 0);
    a.id = 99;
    CHECK(inv.set_care(a) == core::Result::NotFound);

    core::Location l;
    deserializeJson(doc, "{\"name\":\"Box\",\"dry\":true}");
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), l) && l.dry);
    core::to_json(l, doc.to<JsonObject>());
    CHECK(doc["dry"] == true);
    deserializeJson(doc, "{\"places\":3}");
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), l) && l.dry && l.places == 3);
    deserializeJson(doc, "{\"dry\":false}");
    CHECK(!core::from_json(doc.as<JsonObjectConst>(), l) && !l.dry);

    // One look per minute. PLA: 45 degrees, 12 h usual, so 6 h are enough.
    uint32_t out[cc::kMaxSlots];
    const auto look = [](int left, std::initializer_list<uint32_t> spools, int temp = 45, int set = 6) {
        cc::Heat::Look v;
        v.left_min = left, v.set_hours = left > 0 ? set : 0, v.temp = left > 0 ? temp : 0, v.need_temp = 45, v.need_hours = 6;
        for (const uint32_t id : spools) v.spools[v.count++] = id;
        return v;
    };
    {   // a whole stage, spool 3 is added after an hour
        cc::Heat h;
        int64_t t = 1000;
        int first = -1;
        CHECK(h.feed(look(0, {1, 2}), t, out) == 0);
        for (int left = 359; left >= 0; left--) {
            t += 60;
            const int n = left > 300 ? h.feed(look(left, {1, 2}), t, out) : h.feed(look(left, {1, 2, 3}), t, out);
            if (n > 0) {
                CHECK(first < 0 && n == 2 && out[0] == 1 && out[1] == 2);
                first = left;
            }
        }
        CHECK(first >= 5 && first <= 12);   // a little before the end, not again right after it
        CHECK(h.feed(look(0, {1, 2, 3}), t + 60, out) == 0);
    }
    {   // twice as long: as soon as it is enough, and once more at the end
        cc::Heat h;
        int64_t t = 0;
        int times = 0, last = -1;
        for (int left = 719; left >= 0; left--) {
            t += 60;
            if (h.feed(look(left, {7}, 45, 12), t, out) == 1) times++, last = left;
        }
        CHECK(times == 2 && last == 0);
    }
    {   // stopped after two hours, started again: the two do not add up
        cc::Heat h;
        int64_t t = 0;
        int n = 0;
        for (int left = 359; left > 240; left--) n += h.feed(look(left, {7}), t += 60, out);
        n += h.feed(look(0, {7}), t += 60, out);
        for (int left = 359; left > 60; left--) n += h.feed(look(left, {7}), t += 60, out);
        CHECK(n == 0);
        for (int left = 60; left > 0; left--) n += h.feed(look(left, {7}), t += 60, out);
        CHECK(n == 1);
    }
    {   // the device was restarted while the AMS was heating: what it had done before counts
        cc::Heat h;
        int n = 0;
        int64_t t = 40;
        for (int left = 135; left > 0; left--) n += h.feed(look(left, {4}), t += 60, out);
        CHECK(n == 1);
        cc::Heat unknown;   // duration not reported: only what was seen
        n = 0;
        for (int left = 135; left >= 0; left--) n += unknown.feed(look(left, {4}, 45, 0), t += 60, out);
        CHECK(n == 0);
    }
    {   // far too cold does not count, a little colder does, unknown does
        for (const auto &[temp, want] : {std::pair{34, 0}, std::pair{35, 1}, std::pair{0, 1}}) {
            cc::Heat h;
            int64_t t = 0;
            int n = 0;
            for (int left = 359; left >= 0; left--) n += h.feed(look(left, {4}, temp), t += 60, out);
            CHECK(n == want);
        }
    }
    {   // the printer was away: while it goes on heating its own countdown tells, afterwards nobody knows
        cc::Heat h;
        int64_t t = 0;
        int n = h.feed(look(359, {4}), t += 60, out);
        CHECK(h.feed(look(100, {4}), t += 259 * 60, out) == 0);
        for (int left = 99; left > 0; left--) n += h.feed(look(left, {4}), t += 60, out);
        CHECK(n == 1);
        cc::Heat cut;
        t = 0;
        CHECK(cut.feed(look(359, {4}), t += 60, out) == 0 && cut.feed(look(0, {4}), t += 86400, out) == 0);
        CHECK(cut.feed(look(355, {4}), t += 60, out) == 0);
    }
    {   // what is said about a drying once it is over: whole, stopped too early, too cold, spool taken out, end not seen
        const auto run = [&](std::initializer_list<cc::Heat::Look> looks, int gap_s = 60) {
            cc::Heat h;
            cc::Heat::Ends all;
            int64_t t = 0;
            for (const cc::Heat::Look &l : looks) {
                cc::Heat::Ends e;
                h.feed(l, t += &l == looks.end() - 1 ? gap_s : 60, out, &e);
                for (int i = 0; i < e.count; i++) all.list[all.count++] = e.list[i];
            }
            return all;
        };
        cc::Heat::Ends e = run({look(10, {7}), look(0, {7})});   // 5 h 50 min before the device was started
        CHECK(e.count == 1 && e.list[0].spool == 7 && e.list[0].min == 352 && e.list[0].temp == 45 && e.list[0].counts && !e.list[0].cold && !e.list[0].lost);
        e = run({look(290, {7, 8}), look(0, {7, 8}), look(0, {7, 8})});
        CHECK(e.count == 2 && e.list[1].spool == 8 && e.list[1].min == 72 && !e.list[1].counts && !e.list[1].cold);
        e = run({look(10, {7}, 30), look(0, {7})});
        CHECK(e.count == 1 && e.list[0].temp == 30 && !e.list[0].counts && e.list[0].cold);
        e = run({look(290, {7, 8}), look(289, {8}), look(288, {8})});
        CHECK(e.count == 1 && e.list[0].spool == 7 && e.list[0].min == 70 && !e.list[0].counts);
        e = run({look(200, {7}), look(0, {7})}, 8 * 3600);
        CHECK(e.count == 1 && e.list[0].min == 160 && e.list[0].lost);
        e = run({look(200, {7}), look(360, {7}), look(359, {7})});   // started again meanwhile
        CHECK(e.count == 1 && e.list[0].min == 160 && !e.list[0].lost);
        CHECK(run({look(358, {7}), look(0, {7})}).count == 0);       // only tried
        CHECK(run({look(0, {7}), look(0, {7}), look(0, {})}).count == 0);
    }
    {   // empty slots, another spool in between
        cc::Heat h;
        int64_t t = 0;
        int n = 0;
        for (int left = 359; left >= 0; left--) n += h.feed(look(left, {0, left > 180 ? 8u : 9u, 0}), t += 60, out);
        CHECK(n == 0);
    }
}

TEST(test_pick_new_spool)
{
    Inventory inv;
    const auto add = [&](const char *mat, const char *brand, uint32_t rgb, auto more) {
        Spool s = make_spool(mat, brand);
        s.colors[0] = rgb;
        s.color_count = 1;
        more(s);
        CHECK(inv.add(s, 1000 + static_cast<int64_t>(inv.size())) == Result::Ok);
        return s.id;
    };
    const auto weighed = [](int32_t gross) { return [gross](Spool &s) { s.gross_g = gross; s.empty_g = 200; s.label_g = 1000; }; };
    const uint32_t a = add("PLA", "X", 0x111111, weighed(900));
    const uint32_t b = add("PLA", "X", 0x222222, [](Spool &s) { s.gross_g = 640; s.empty_g = 200; s.used_dg = 1000; });   // 540 g now
    const uint32_t c = add("PLA", "X", 0x333333, [](Spool &s) { s.empty_g = 190; s.label_g = 1000; });                    // new: 1190 g
    const uint32_t d = add("PLA", "X", 0x444444, [](Spool &) {});                                                         // weight unknown
    const uint32_t e = add("PETG", "X", 0x555555, weighed(550));
    const auto ids = [](const pick::List &l) {
        std::vector<uint32_t> r;
        for (const pick::Entry &x : l) r.push_back(x.id);
        return r;
    };
    // The spool on the scale: the closest weight first, unknown ones after them, other material last.
    CHECK((ids(pick::for_tag(inv, "PLA", 548)) == std::vector<uint32_t>{b, a, c, d, e}));
    CHECK((ids(pick::for_tag(inv, "PLA", 1150)) == std::vector<uint32_t>{c, a, b, d, e}));
    CHECK((ids(pick::for_tag(inv, "", 548)) == std::vector<uint32_t>{e, b, a, c, d}));
    CHECK((ids(pick::for_tag(inv, "PLA")) == std::vector<uint32_t>{d, c, b, a, e}));   // empty scale: the newest first

    // Just added in the browser and then scanned: at the top, whatever the scale says; two of them by weight.
    {
        const int64_t now = 2000000;
        const auto at = [&](uint32_t id, int64_t t, const char *tag = "") {
            Spool s = *inv.find(id);
            s.created = t;
            strcpy(s.tag, tag);
            CHECK(inv.put_raw(s) == Result::Ok);
        };
        const uint32_t n1 = add("PLA", "X", 0x666666, [](Spool &) {}), n2 = add("PLA", "X", 0x777777, weighed(560));
        at(n1, now - 60);
        CHECK((ids(pick::for_tag(inv, "", 548, now)) == std::vector<uint32_t>{n1, e, b, n2, a, c, d}));
        CHECK(pick::for_tag(inv, "", 548, now)[0].fresh && !pick::for_tag(inv, "", 548, now)[1].fresh);
        at(n2, now - pick::kFreshS + 1);
        CHECK((ids(pick::for_tag(inv, "", 548, now)) == std::vector<uint32_t>{n2, n1, e, b, a, c, d}));
        CHECK((ids(pick::for_tag(inv, "PETG", 548, now)).front() == e));   // the tag names another material: that counts more
        at(n2, now - pick::kFreshS);                                       // a day later it is one of many
        at(n1, now - 60, "04aa01");                                        // has its tag already
        CHECK((ids(pick::for_tag(inv, "", 548, now)) == std::vector<uint32_t>{e, b, n2, a, c, d, n1}));
        CHECK(!pick::for_tag(inv, "", 548, now).back().fresh);
        CHECK((ids(pick::for_tag(inv, "", 548)).front() == e));            // no time: as before
        at(n1, now + 60);                                                  // clock was wrong when it was added
        CHECK((ids(pick::for_tag(inv, "", 548, now)).front() == e));
        // The same for a slot: after its previous spool, before the closest color.
        at(n1, now - 60);
        const auto slot = [&](uint32_t elsewhere, uint32_t previous) {
            return ids(pick::for_slot(inv, "PLA", 0xFF333333u, true, 0, previous, now, [&](uint32_t id) { return id == elsewhere; }));
        };
        CHECK(slot(0, 0)[0] == n1 && slot(0, 0)[1] == c);
        CHECK(slot(0, a)[0] == a && slot(0, a)[1] == n1);
        CHECK(slot(n1, 0)[0] == c);
        CHECK(inv.remove(n1) == Result::Ok && inv.remove(n2) == Result::Ok);
    }

    // Templates: every filament once, used-up ones first, the most recent of them at the top.
    const auto change = [&](uint32_t id, auto fn) { Spool s = *inv.find(id); fn(s); CHECK(inv.put_raw(s) == Result::Ok); };
    const uint32_t a2 = add("PLA", "x", 0x111111, weighed(1200));   // same filament as a, newer
    change(b, [](Spool &s) { s.archived = true; s.updated = 5000; });
    change(e, [](Spool &s) { s.archived = true; s.updated = 6000; s.used_at = 5500; });
    change(d, [](Spool &s) { s.used_at = 9000; });
    CHECK((ids(pick::templates(inv, "")) == std::vector<uint32_t>{e, b, d, a2, c}));
    pick::List l = pick::templates(inv, "PLA");
    CHECK((ids(l) == std::vector<uint32_t>{b, d, a2, c, e}) && l.front().material_ok && !l.back().material_ok);
    change(a2, [](Spool &s) { s.used_dg = 100000; s.updated = 7000; });   // used up without being archived
    CHECK(ids(pick::templates(inv, "PLA")).front() == a2);
    CHECK(pick::templates(Inventory(), "PLA").empty());
}

TEST(test_price)
{
    Spool s;
    CHECK(!parse(R"({"material":"PLA","price":24.99})", s) && s.price_ct == 2499);
    JsonDocument doc;
    to_json(s, doc.to<JsonObject>());
    CHECK(doc["price"] == 24.99);
    CHECK(duplicate_of(s).price_ct == 2499);
    CHECK(!parse(R"({"note":"x"})", s) && s.price_ct == 2499);      // missing: stays
    CHECK(!parse(R"({"price":0.29})", s) && s.price_ct == 29);
    CHECK(!parse(R"({"price":20})", s) && s.price_ct == 2000);
    s.label_g = 750;
    CHECK(s.cost_of(75) == 2 && s.cost_of(0) == 0);
    s.label_g = 0;
    CHECK(s.cost_of(75) == 0);
    CHECK(parse(R"({"price":-1})", s) && parse(R"({"price":"20"})", s) && parse(R"({"price":1e9})", s) && s.price_ct == 2000);
    CHECK(!parse(R"({"price":0})", s) && s.price_ct == 0);
    doc.clear();
    to_json(s, doc.to<JsonObject>());
    CHECK(doc["price"].isNull());
}

TEST(test_changes)
{
    using V = std::vector<uint32_t>;
    core::Changes c;
    V ids{9};
    CHECK(!c.since(5, ids) && ids.empty());
    c.note_all(1000);                                  // start: random number
    CHECK(c.since(1000, ids) && ids.empty());          // nothing new
    CHECK(!c.since(999, ids) && !c.since(1001, ids));  // before the start, or of another run
    c.note(1001, 7);
    c.note(1002, 0);                                   // a location: no spool
    c.note(1003, 8);
    c.note(1004, 7);
    CHECK(c.since(1000, ids) && ids == V({7, 8}));     // each once
    CHECK(c.since(1003, ids) && ids == V({7}));
    CHECK(c.since(1001, ids) && ids == V({8, 7}));
    CHECK(c.since(1004, ids) && ids.empty());
    c.note_all(1005);                                  // import
    CHECK(!c.since(1004, ids) && c.since(1005, ids) && ids.empty());
    for (uint32_t i = 1; i <= 100; i++) c.note(1005 + i, i);
    CHECK(!c.since(1105 - core::Changes::kKeep - 1, ids));   // too long ago
    CHECK(c.since(1105 - core::Changes::kKeep, ids) && ids.size() == core::Changes::kKeep && ids.front() == 37 && ids.back() == 100);
    c.note(1200, 3);                                   // a gap: what was before is not known
    CHECK(!c.since(1105, ids) && c.since(1199, ids) && ids == V({3}));
}

// Locations within each other: a room, a shelf in it, its levels and their places.
TEST(test_location_tree)
{
    Inventory inv;
    auto put = [&](const char *name, const char *parent, const char *old = "", int places = 0) {
        Location l;
        if (const Location *cur = inv.find_location(old)) l = *cur;
        strcpy(l.name, name);
        strcpy(l.parent, parent);
        if (places > 0) l.places = static_cast<uint16_t>(places);
        return inv.put_location(l, old, 5);
    };
    // Name(level) of every location, in their order
    auto shown = [](const Inventory &i) {
        std::string out;
        for (const Location &l : i.locations()) {
            int level = 0;
            for (const Location *p = i.find_location(l.parent); p != nullptr; p = i.find_location(p->parent)) level++;
            out += (out.empty() ? "" : " ") + std::string(l.name) + std::to_string(level);
        }
        return out;
    };
    auto arrange = [](Inventory &i, const char *json) {
        JsonDocument d;
        CHECK(!deserializeJson(d, json));
        bool changed = false;
        const Result r = i.arrange_locations(d["names"].as<JsonArrayConst>(), d["parents"].as<JsonArrayConst>(), changed);
        return std::string(result_name(r)) + (changed ? " changed" : "");
    };

    // Fields
    Location l;
    CHECK(!parse_loc(R"({"name":"Regal","parent":" Keller ","kind":"shelf","columns":3})", l));
    CHECK(strcmp(l.parent, "Keller") == 0 && l.kind == LocKind::Shelf && l.columns == 3);
    CHECK(location_line(l) == R"({"loc":{"name":"Regal","places":0,"tag":"","parent":"Keller","kind":"shelf","columns":3}})");
    CHECK(!parse_loc(R"({"places":2})", l) && l.columns == 3 && l.kind == LocKind::Shelf && strcmp(l.parent, "Keller") == 0);   // left out: stays
    CHECK(!parse_loc(R"({"parent":"","kind":"","columns":0})", l) && location_line(l) == R"({"loc":{"name":"Regal","places":2,"tag":""}})");
    Location bad;
    CHECK(strcmp(parse_loc(R"({"name":"X","kind":"house"})", bad).field, "kind") == 0 && strcmp(parse_loc(R"({"name":"X","kind":1})", bad).field, "kind") == 0);
    CHECK(strcmp(parse_loc(R"({"name":"X","columns":7})", bad).reason, "range") == 0 && strcmp(parse_loc(R"({"name":"X","columns":"2"})", bad).reason, "invalid") == 0);
    CHECK(strcmp(parse_loc(R"({"name":"X","parent":"0123456789012345678901234567890123"})", bad).reason, "too_long") == 0);

    // New ones come last within their parent; the list follows the tree
    CHECK(put("Keller", "") == Result::Ok && put("Tisch", "") == Result::Ok && put("Regal", "keller") == Result::Ok);
    CHECK(put("oben", "Regal") == Result::Ok && put("unten", "Regal") == Result::Ok);
    CHECK(put("links", "oben", "", 4) == Result::Ok && put("rechts", "oben", "", 4) == Result::Ok);
    CHECK(shown(inv) == "Keller0 Regal1 oben2 links3 rechts3 unten2 Tisch0");
    CHECK(strcmp(inv.find_location("Regal")->parent, "Keller") == 0);   // stored spelling
    CHECK(inv.is_group("regal") && !inv.is_group("links") && !inv.is_group("") && inv.has_tree());
    CHECK(put("X", "nix") == Result::NotFound && put("X", "X") == Result::NotFound);
    CHECK(put("Regal", "Regal", "Regal") == Result::Invalid && put("Keller", "links", "Keller") == Result::Invalid);   // below itself
    CHECK(put("e", "links") == Result::Ok && put("f", "e") == Result::Ok && put("g", "f") == Result::Invalid);        // too deep
    CHECK(put("Keller", "Tisch", "Keller") == Result::Invalid);
    CHECK(inv.remove_location("f", 6) == Result::Ok && inv.remove_location("e", 6) == Result::Ok && !inv.is_group("links"));

    // Spools lie only where nothing is below
    Spool a = make_spool("PLA", "M", "links", 2), b = make_spool("PLA", "M", "Regal");
    CHECK(inv.add(a, 7) == Result::Ok && inv.add(b, 7) == Result::Group);
    b.location[0] = '\0';
    CHECK(inv.add(b, 7) == Result::Ok && inv.store(b.id, "oben", 0, 8) == Result::Group);
    strcpy(b.location, "Keller");
    CHECK(inv.update(b, 8) == Result::Group && inv.find(b.id)->location[0] == '\0');
    CHECK(strcmp(inv.suggest(b.id).loc->name, "links") == 0);   // never a location that is divided up
    CHECK(put("Fach", "links") == Result::HasSpools && put("Tisch", "links", "Tisch") == Result::HasSpools);
    // A used-up spool does not count. In use again, it has lost the location that has been divided up meanwhile.
    Spool gone = make_spool("ABS", "M", "Tisch");
    CHECK(inv.add(gone, 8) == Result::Ok);
    gone.archived = true;
    CHECK(inv.update(gone, 8) == Result::Ok && put("Lade", "Tisch") == Result::Ok && inv.reuse(gone.id, 9) == Result::Ok);
    CHECK(inv.find(gone.id)->location[0] == '\0' && !inv.find(gone.id)->out);

    // Every change goes into the log together with the order. Applied to the state before and to the one after it, it
    // gives the same result.
    const Inventory before = inv;
    std::vector<std::string> log;
    auto done = [&] { log.push_back(loc_order_line(inv.locations())); };
    CHECK(loc_order_line(inv.locations()) == R"({"op":"loc_order","names":["Keller","Regal","oben","links","rechts","unten","Tisch","Lade"],"parents":[-1,0,1,2,2,1,-1,6]})");
    // Renaming takes the locations below along
    Location ren = *inv.find_location("Regal");
    strcpy(ren.name, "Schrank");
    CHECK(inv.put_location(ren, "Regal", 10) == Result::Ok);
    log.push_back(loc_put_line(ren, "Regal", 10)), done();
    CHECK(shown(inv) == "Keller0 Schrank1 oben2 links3 rechts3 unten2 Tisch0 Lade1");
    // Deleting moves them up one level
    CHECK(inv.remove_location("oben", 11) == Result::Ok);
    log.push_back(loc_del_line("oben", 11)), done();
    CHECK(shown(inv) == "Keller0 Schrank1 links2 rechts2 unten2 Tisch0 Lade1" && inv.find(a.id)->place == 2);
    // Another place in the tree: everything below comes along, and what is left out stays where it is
    CHECK(arrange(inv, R"({"names":["Tisch","Schrank","Zuviel","rechts"],"parents":[-1,0,0,1]})") == "ok changed");
    done();
    CHECK(shown(inv) == "Tisch0 Schrank1 rechts2 links2 unten2 Lade1 Keller0");
    const std::string now = shown(inv);
    CHECK(arrange(inv, R"({"names":["Tisch","Schrank"],"parents":[1,0]})") == "invalid" && shown(inv) == now);       // a circle
    CHECK(arrange(inv, R"({"names":["Tisch"],"parents":[0]})") == "invalid" && shown(inv) == now);
    CHECK(arrange(inv, R"({"names":["links","Keller"],"parents":[-1,0]})") == "location_has_spools" && shown(inv) == now);
    CHECK(arrange(inv, R"({"names":["Tisch","Schrank"],"parents":[-1,0]})") == "ok");
    CHECK(arrange(inv, R"({"names":["Keller","unten","rechts"]})") == "ok changed");   // only the order, as in 0.46.0
    done();
    CHECK(shown(inv) == "Keller0 Tisch0 Schrank1 unten2 rechts2 links2 Lade1");
    for (Inventory start : {before, inv}) {
        for (const auto &line : log) CHECK(apply_log_line(start, line));
        start.mend_tree();
        CHECK(shown(start) == shown(inv));
        for (const Location &x : inv.locations()) CHECK(location_line(*start.find_location(x.name)) == location_line(x));
        for (const Spool &x : inv.all()) CHECK(spool_line(*start.find(x.id)) == spool_line(x));
    }
    // A line without parents (none is in another one, or an older version wrote it) dissolves the tree
    Inventory flat = inv;
    CHECK(apply_log_line(flat, R"({"op":"loc_order","names":["Tisch"]})") && !flat.has_tree());

    // Damaged data: whatever does not lead to the top becomes a topmost location, nothing is lost
    Inventory torn;
    auto raw = [&](const char *name, const char *parent) {
        Location x;
        strcpy(x.name, name);
        strcpy(x.parent, parent);
        torn.put_location_raw(x, "", 0);
    };
    raw("A", "B"), raw("B", "A"), raw("C", "fehlt"), raw("D", "D"), raw("E", "C");
    torn.mend_tree();
    CHECK(shown(torn) == "A0 B1 C0 E1 D0");
    Inventory deep;
    for (int i = 0; i < 100; i++) {
        Location x;
        snprintf(x.name, sizeof(x.name), "%d", i);
        if (i > 0) snprintf(x.parent, sizeof(x.parent), "%d", i - 1);
        deep.put_location_raw(x, "", 0);
    }
    deep.mend_tree();
    CHECK(deep.locations().size() == 100 && shown(deep).find("99") != std::string::npos);
    // The longest order line fits into one line of the log
    Inventory full;
    for (int i = 0; i < 100; i++) {
        Location x;
        strcpy(x.name, ("Ein Lagerort mit langem Namen" + std::to_string(i)).c_str());
        if (i > 0) strcpy(x.parent, "Ein Lagerort mit langem Namen0");
        CHECK(full.put_location(x, "", 0) == Result::Ok);
    }
    CHECK(loc_order_line(full.locations()).size() < 4096);
}
