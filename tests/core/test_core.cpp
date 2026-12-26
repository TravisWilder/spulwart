// Tests for the core logic on the PC. Run with: tests/run.sh
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/care.hpp"
#include "core/changes.hpp"
#include "core/crashloop.hpp"
#include "core/access.hpp"
#include "core/update.hpp"
#include "core/filament.hpp"
#include "core/bambu.hpp"
#include "core/extruder.hpp"
#include "core/gcode_layers.hpp"
#include "core/ha.hpp"
#include "core/hms.hpp"
#include "core/empty_weight.hpp"
#include "core/inventory.hpp"
#include "core/job.hpp"
#include "core/jobctl.hpp"
#include "core/autodry.hpp"
#include "core/dry.hpp"
#include "core/plug.hpp"
#include "core/json_text.hpp"
#include "core/label.hpp"
#include "core/light.hpp"
#include "core/location.hpp"
#include "core/logring.hpp"
#include "core/refill.hpp"
#include "core/ndef.hpp"
#include "core/night.hpp"
#include "core/bambu_rfid.hpp"
#include "core/events.hpp"
#include "core/openprinttag.hpp"
#include "core/pick.hpp"
#include "core/pn532.hpp"
#include "core/scale.hpp"
#include "core/ftp_list.hpp"
#include "core/slice_info.hpp"
#include "core/slot.hpp"
#include "core/staging.hpp"
#include "core/zipdir.hpp"
#include "core/roam.hpp"
#include "core/signing.hpp"
#include "core/spool.hpp"
#include "core/weigh.hpp"
#include "core/health.hpp"
#include "core/improv.hpp"
#include "core/pbkdf2.hpp"
#include "core/enough.hpp"

using namespace core;

static int g_failed = 0;
static int g_checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_failed++;                                                          \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

static ParseError parse(const char *json, Spool &s, bool meta = false)
{
    JsonDocument doc;
    if (deserializeJson(doc, json)) return {"<json>", "invalid"};
    return from_json(doc.as<JsonObjectConst>(), s, meta);
}

static void test_parse_valid()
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

static void test_parse_errors()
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

static void test_partial_update()
{
    Spool s;
    CHECK(!parse(R"({"material":"PLA","brand":"A","label_g":1000})", s));
    CHECK(!parse(R"({"brand":"B"})", s));     // material is missing but stays set
    CHECK(strcmp(s.material, "PLA") == 0 && strcmp(s.brand, "B") == 0 && s.label_g == 1000);
    CHECK(!parse(R"({"gross_g":-1})", s));    // -1 = unknown
    CHECK(s.gross_g == kUnknown && s.remaining_g() == 1000);
}

static void test_inventory_ops()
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

static void test_roundtrip_and_replay()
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

static void test_limits()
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

// Build PN532 -> host response frames for the tests.
static std::vector<uint8_t> pn_frame(std::vector<uint8_t> data)
{
    data.insert(data.begin(), pn532::kTfiPn);
    std::vector<uint8_t> f = {0x00, 0x00, 0xFF, static_cast<uint8_t>(data.size()), static_cast<uint8_t>(0x100 - data.size())};
    uint8_t sum = 0;
    for (uint8_t b : data) { f.push_back(b); sum = static_cast<uint8_t>(sum + b); }
    f.push_back(static_cast<uint8_t>(0x100 - sum));
    f.push_back(0x00);
    return f;
}

static void test_pn532()
{
    using namespace core::pn532;
    // Example from UM0701: GetFirmwareVersion
    uint8_t out[16];
    const uint8_t cmd[] = {kGetFirmwareVersion};
    const size_t n = build_frame(cmd, 1, out, sizeof(out));
    const uint8_t want[] = {0x00, 0x00, 0xFF, 0x02, 0xFE, 0xD4, 0x02, 0x2A, 0x00};
    CHECK(n == sizeof(want) && memcmp(out, want, n) == 0);
    CHECK(build_frame(cmd, 1, out, 8) == 0);
    CHECK(build_frame(cmd, 0, out, sizeof(out)) == 0);

    // ACK, also with leading zeros; anything else is not an ACK
    const uint8_t ack2[] = {0x00, 0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    CHECK(is_ack(kAck, sizeof(kAck)));
    CHECK(is_ack(ack2, sizeof(ack2)));
    const uint8_t nack[] = {0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00};
    CHECK(!is_ack(nack, sizeof(nack)));
    const uint8_t junk[] = {0x01, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    CHECK(!is_ack(junk, sizeof(junk)));

    // Response from UM0701: 00 00 FF 06 FA D5 03 32 01 06 07 E8 00
    const uint8_t fw[] = {0x00, 0x00, 0xFF, 0x06, 0xFA, 0xD5, 0x03, 0x32, 0x01, 0x06, 0x07, 0xE8, 0x00};
    const uint8_t *p = nullptr;
    size_t len = 0;
    CHECK(parse_response(fw, sizeof(fw), kGetFirmwareVersion, &p, &len) == Parse::Ok);
    CHECK(len == 4 && p[0] == 0x32 && p[1] == 0x01 && p[2] == 0x06);
    // wrong command, wrong checksum, truncated, error frame
    CHECK(parse_response(fw, sizeof(fw), kSamConfiguration, &p, &len) == Parse::Bad);
    uint8_t bad[sizeof(fw)];
    memcpy(bad, fw, sizeof(fw));
    bad[11] ^= 1;
    CHECK(parse_response(bad, sizeof(bad), kGetFirmwareVersion, &p, &len) == Parse::Bad);
    memcpy(bad, fw, sizeof(fw));
    bad[4] ^= 1;
    CHECK(parse_response(bad, sizeof(bad), kGetFirmwareVersion, &p, &len) == Parse::Bad);
    CHECK(parse_response(fw, 9, kGetFirmwareVersion, &p, &len) == Parse::Incomplete);
    const uint8_t err[] = {0x00, 0x00, 0xFF, 0x01, 0xFF, 0x7F, 0x81, 0x00};
    CHECK(parse_response(err, sizeof(err), kGetFirmwareVersion, &p, &len) == Parse::ErrorFrame);
    const uint8_t zeros[8] = {};
    CHECK(parse_response(zeros, sizeof(zeros), kGetFirmwareVersion, &p, &len) == Parse::Bad);

    // InListPassiveTarget with an NTAG (7-byte UID)
    const auto il = pn_frame({0x4B, 0x01, 0x01, 0x00, 0x44, 0x00, 0x07, 0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80});
    CHECK(parse_response(il.data(), il.size(), kInListPassiveTarget, &p, &len) == Parse::Ok);
    TargetA t;
    CHECK(parse_target_a(p, len, t));
    CHECK(t.tg == 1 && t.atqa == 0x0044 && t.sak == 0x00 && t.uid_len == 7);
    char hex[24];
    uid_hex(t.uid, t.uid_len, hex, sizeof(hex));
    CHECK(strcmp(hex, "04a1b2c3d4e580") == 0);
    CHECK(valid_tag(hex));
    uid_hex(t.uid, t.uid_len, hex, 5);
    CHECK(strcmp(hex, "04a1") == 0);
    // no target, wrong UID length, too short
    const uint8_t none[] = {0x00};
    CHECK(!parse_target_a(none, 1, t));
    const uint8_t badlen[] = {0x01, 0x01, 0x00, 0x04, 0x08, 0x05, 1, 2, 3, 4, 5};
    CHECK(!parse_target_a(badlen, sizeof(badlen), t));
    const uint8_t shortuid[] = {0x01, 0x01, 0x00, 0x04, 0x08, 0x07, 1, 2, 3};
    CHECK(!parse_target_a(shortuid, sizeof(shortuid), t));
    const uint8_t classic[] = {0x01, 0x01, 0x00, 0x04, 0x08, 0x04, 0xDE, 0xAD, 0xBE, 0xEF};
    CHECK(parse_target_a(classic, sizeof(classic), t) && t.uid_len == 4 && t.sak == 0x08);

    // Tag type
    const uint8_t v213[] = {0x00, 0x04, 0x04, 0x02, 0x01, 0x00, 0x0F, 0x03};
    const uint8_t v215[] = {0x00, 0x04, 0x04, 0x02, 0x01, 0x00, 0x11, 0x03};
    const uint8_t v216[] = {0x00, 0x04, 0x04, 0x02, 0x01, 0x00, 0x13, 0x03};
    const uint8_t vul[] = {0x00, 0x04, 0x03, 0x01, 0x01, 0x00, 0x0B, 0x03};
    CHECK(kind_from(0x00, v213, 8) == TagKind::Ntag213);
    CHECK(kind_from(0x00, v215, 8) == TagKind::Ntag215);
    CHECK(kind_from(0x00, v216, 8) == TagKind::Ntag216);
    CHECK(kind_from(0x00, vul, 8) == TagKind::Ultralight);
    CHECK(kind_from(0x00, nullptr, 0) == TagKind::Ultralight);
    CHECK(kind_from(0x08, nullptr, 0) == TagKind::MifareClassic1k);
    CHECK(kind_from(0x18, nullptr, 0) == TagKind::MifareClassic4k);
    CHECK(kind_from(0x20, nullptr, 0) == TagKind::Iso14443_4);
    CHECK(kind_from(0x44, nullptr, 0) == TagKind::Unknown);
    CHECK(user_bytes(TagKind::Ntag215) == 504);
    // What the tag claims counts only up to what the chip has; an unknown chip keeps its claim.
    CHECK(usable_bytes(TagKind::Ntag213, 144) == 144 && usable_bytes(TagKind::Ntag213, 2040) == 144);
    CHECK(usable_bytes(TagKind::Ntag215, 96) == 96 && usable_bytes(TagKind::Ntag216, 889) == 888);
    CHECK(usable_bytes(TagKind::Ultralight, 48) == 48 && usable_bytes(TagKind::Ntag215, 0) == 0);
    CHECK(strcmp(kind_name(TagKind::Ntag216), "NTAG216") == 0);
}

static std::vector<uint8_t> bytes(std::initializer_list<int> l)
{
    std::vector<uint8_t> v;
    for (int b : l) v.push_back(static_cast<uint8_t>(b));
    return v;
}

static std::vector<uint8_t> mime_record(const std::string &type, const std::string &payload, uint8_t flags = 0xD0)
{
    std::vector<uint8_t> m = {static_cast<uint8_t>(flags | 0x02), static_cast<uint8_t>(type.size()),
                              static_cast<uint8_t>(payload.size())};
    m.insert(m.end(), type.begin(), type.end());
    m.insert(m.end(), payload.begin(), payload.end());
    return m;
}

static void test_ndef()
{
    using namespace core::ndef;

    // Capability Container
    const uint8_t cc215[4] = {0xE1, 0x10, 0x3E, 0x00};
    const uint8_t cc_ro[4] = {0xE1, 0x10, 0x12, 0x0F};   // read-only
    const uint8_t cc_none[4] = {0x00, 0x00, 0x00, 0x00};
    CHECK(parse_cc(cc215).ndef && parse_cc(cc215).data_bytes == 496 && parse_cc(cc215).writable);
    CHECK(parse_cc(cc_ro).ndef && parse_cc(cc_ro).data_bytes == 144 && !parse_cc(cc_ro).writable);
    CHECK(!parse_cc(cc_none).ndef && !parse_cc(cc_none).writable);

    // TLV search
    size_t off = 0, len = 0, need = 0;
    auto a = bytes({0x01, 0x03, 0xA0, 0x0C, 0x34, 0x03, 0x02, 0xAA, 0xBB, 0xFE});
    CHECK(find_message(a.data(), a.size(), &off, &len, &need) == Tlv::Found && off == 7 && len == 2);
    a = bytes({0x00, 0x00, 0x03, 0x00, 0xFE});
    CHECK(find_message(a.data(), a.size(), &off, &len, &need) == Tlv::Empty);
    a = bytes({0xFE, 0x00});
    CHECK(find_message(a.data(), a.size(), &off, &len, &need) == Tlv::Empty);
    a = bytes({0x03, 0x20, 0xD1});
    CHECK(find_message(a.data(), a.size(), &off, &len, &need) == Tlv::Incomplete && need == 34);
    a = bytes({0x03});
    CHECK(find_message(a.data(), a.size(), &off, &len, &need) == Tlv::Incomplete && need >= 2);
    std::vector<uint8_t> big = {0x03, 0xFF, 0x01, 0x2C};
    big.resize(4 + 300, 0x55);
    CHECK(find_message(big.data(), big.size(), &off, &len, &need) == Tlv::Found && off == 4 && len == 300);
    a = bytes({0x03, 0xFF, 0x00, 0x10});   // long form below 255: broken
    CHECK(find_message(a.data(), a.size(), &off, &len, &need) == Tlv::Bad);

    // Write a spool and read it back (NTAG215)
    Spool s;
    s.id = 17;
    strcpy(s.material, "PETG");
    strcpy(s.subtype, "Matte");
    strcpy(s.brand, "Beispielmarke");
    s.colors[0] = 0xFF0000;
    s.color_count = 1;
    s.nozzle_min_c = 230;
    s.nozzle_max_c = 250;
    uint8_t area[kMaxArea];
    bool with_data = false;
    size_t n = build_spool_area(s, "spulwart", 496, area, sizeof(area), &with_data);
    CHECK(n > 0 && n % 4 == 0 && n <= 496 && with_data);
    CHECK(find_message(area, n, &off, &len, &need) == Tlv::Found);
    TagData d;
    interpret(area + off, len, d);
    CHECK(d.format == Format::Spulwart && d.spool_id == 17);
    CHECK(strcmp(d.material, "PETG") == 0 && strcmp(d.subtype, "Matte") == 0 && strcmp(d.brand, "Beispielmarke") == 0);
    CHECK(d.color_count == 1 && d.colors[0] == 0xFF0000 && d.nozzle_min_c == 230 && d.nozzle_max_c == 250);
    CHECK(strcmp(d.url, "http://spulwart.local/") == 0);
    Record recs[4];
    CHECK(parse_message(area + off, len, recs, 4) == 2 && recs[0].tnf == kTnfWellKnown && recs[1].tnf == kTnfMime);

    // NTAG213 (144 bytes): only the address if the data no longer fits
    strcpy(s.brand, "Eine ziemlich lange Marke");
    n = build_spool_area(s, "spulwart", 144, area, sizeof(area), &with_data);
    CHECK(n > 0 && n <= 144 && !with_data);
    CHECK(find_message(area, n, &off, &len, &need) == Tlv::Found);
    interpret(area + off, len, d);
    CHECK(d.format == Format::Spulwart && d.spool_id == 17 && d.material[0] == '\0');
    CHECK(build_spool_area(s, "spulwart", 8, area, sizeof(area), &with_data) == 0);
    s.id = 123456;
    n = build_spool_area(s, "spulwart.example", 496, area, sizeof(area), &with_data);
    CHECK(find_message(area, n, &off, &len, &need) == Tlv::Found);
    interpret(area + off, len, d);
    CHECK(d.spool_id == 123456 && strcmp(d.url, "http://spulwart.example/") == 0);

    // OpenSpool (example from the specification)
    const std::string os = R"({"protocol":"openspool","version":"1.0","type":"PLA","color_hex":"FFAABB","brand":"Generic","min_temp":"220","max_temp":"240"})";
    auto m = mime_record("application/json", os);
    interpret(m.data(), m.size(), d);
    CHECK(d.format == Format::OpenSpool && d.spool_id == 0 && strcmp(d.material, "PLA") == 0);
    CHECK(d.color_count == 1 && d.colors[0] == 0xFFAABB && d.nozzle_min_c == 220 && d.nozzle_max_c == 240);
    m = mime_record("application/json", R"({"protocol":"openspool","type":"PLA","color_hex":"#12345678","min_temp":215})");
    interpret(m.data(), m.size(), d);
    CHECK(d.format == Format::OpenSpool && d.colors[0] == 0x123456 && d.nozzle_min_c == 215 && d.nozzle_max_c == 0);
    m = mime_record("application/json", R"({"protocol":"other","type":"PLA"})");
    interpret(m.data(), m.size(), d);
    CHECK(d.format == Format::Other && d.material[0] == '\0');
    m = mime_record("application/json", "{kaputt");
    interpret(m.data(), m.size(), d);
    CHECK(d.format == Format::Other);
    m = mime_record("application/json", R"({"protocol":"openspool","type":"PLA","color_hex":"XYZ","min_temp":"9999"})");
    interpret(m.data(), m.size(), d);
    CHECK(d.format == Format::OpenSpool && d.color_count == 0 && d.nozzle_min_c == 0);

    // Foreign address: the part after '#' is dropped
    std::string uri = "\x04" "example.com/x?a=1#geheim";
    m = {0xD1, 0x01, static_cast<uint8_t>(uri.size()), 'U'};
    m.insert(m.end(), uri.begin(), uri.end());
    interpret(m.data(), m.size(), d);
    CHECK(d.format == Format::Url && strcmp(d.url, "https://example.com/x?a=1") == 0 && d.spool_id == 0);
    std::string out;
    const uint8_t bad_prefix[] = {0x30, 'a'};
    CHECK(!decode_uri(bad_prefix, 2, out));

    // Broken messages
    a = bytes({0xD1, 0x01, 0x20, 'U', 0x03});   // payload longer than what is left
    CHECK(parse_message(a.data(), a.size(), recs, 4) == -1);
    a = bytes({0xB1, 0x01, 0x01, 'U', 0x03});   // chunk
    CHECK(parse_message(a.data(), a.size(), recs, 4) == -1);
    a = bytes({0x91, 0x01, 0x01, 'U', 0x03});   // without ME
    CHECK(parse_message(a.data(), a.size(), recs, 4) == -1);
    a = bytes({0x51, 0x01, 0x01, 'U', 0x03});   // without MB
    CHECK(parse_message(a.data(), a.size(), recs, 4) == -1);
    interpret(a.data(), a.size(), d);
    CHECK(d.format == Format::Other);
    a = bytes({0xD0, 0x00, 0x00});               // empty record
    interpret(a.data(), a.size(), d);
    CHECK(d.format == Format::Other);
    // Long record (without SR)
    std::vector<uint8_t> lr = {0xC2, 0x01, 0x00, 0x00, 0x01, 0x2C, 'x'};
    lr.resize(lr.size() + 300, 'a');
    CHECK(parse_message(lr.data(), lr.size(), recs, 4) == 1 && recs[0].payload_len == 300);
    lr.pop_back();
    CHECK(parse_message(lr.data(), lr.size(), recs, 4) == -1);

    // Address with spool number
    CHECK(spool_url("spulwart", 5) == "http://spulwart.local/#spool=5");
    CHECK(spool_id_from_url("http://x/#spool=5") == 5);
    CHECK(spool_id_from_url("http://x/#spool=5x") == 0);
    CHECK(spool_id_from_url("http://x/#spool=") == 0);
    CHECK(spool_id_from_url("http://x/?spool=5") == 0);

    // Long texts are shortened at UTF-8 boundaries
    m = mime_record("application/json",
                    R"({"protocol":"openspool","type":"PLA","brand":"123456789012345678901234567890Ü"})");
    interpret(m.data(), m.size(), d);
    CHECK(strlen(d.brand) == 30);   // only half of the Ü would have fitted

    // Random bytes must not break anything (ASan checks too)
    uint32_t seed = 12345;
    for (int round = 0; round < 2000; round++) {
        uint8_t buf[64];
        for (uint8_t &b : buf) {
            seed = seed * 1103515245u + 12345u;
            b = static_cast<uint8_t>(seed >> 16);
        }
        buf[0] = static_cast<uint8_t>((buf[0] & 0x1F) | 0xC0);
        const size_t len2 = 1 + (seed % 63);
        interpret(buf, len2, d);
        find_message(buf, len2, &off, &len, &need);
    }
}

static void put16(std::vector<uint8_t> &v, uint16_t x) { v.push_back(x & 0xFF); v.push_back(x >> 8); }
static void put32(std::vector<uint8_t> &v, uint32_t x)
{
    for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xFF);
}

// Simple ZIP ("stored" only) for the tests.
static std::vector<uint8_t> make_zip(const std::vector<std::pair<std::string, std::string>> &files,
                                     const std::string &comment = "")
{
    std::vector<uint8_t> z, cd;
    for (const auto &[name, data] : files) {
        const uint32_t off = static_cast<uint32_t>(z.size());
        const uint32_t crc = core::zip::crc32(reinterpret_cast<const uint8_t *>(data.data()), data.size());
        put32(z, 0x04034b50); put16(z, 20); put16(z, 0); put16(z, 0); put16(z, 0); put16(z, 0);
        put32(z, crc); put32(z, data.size()); put32(z, data.size());
        put16(z, name.size()); put16(z, 3);
        z.insert(z.end(), name.begin(), name.end());
        z.push_back(1); z.push_back(2); z.push_back(3);   // extra field
        z.insert(z.end(), data.begin(), data.end());
        put32(cd, 0x02014b50); put16(cd, 20); put16(cd, 20); put16(cd, 0); put16(cd, 0); put16(cd, 0); put16(cd, 0);
        put32(cd, crc); put32(cd, data.size()); put32(cd, data.size());
        put16(cd, name.size()); put16(cd, 0); put16(cd, 0); put16(cd, 0); put16(cd, 0); put32(cd, 0); put32(cd, off);
        cd.insert(cd.end(), name.begin(), name.end());
    }
    const uint32_t cd_off = static_cast<uint32_t>(z.size());
    z.insert(z.end(), cd.begin(), cd.end());
    put32(z, 0x06054b50); put16(z, 0); put16(z, 0); put16(z, files.size()); put16(z, files.size());
    put32(z, cd.size()); put32(z, cd_off); put16(z, comment.size());
    z.insert(z.end(), comment.begin(), comment.end());
    return z;
}

static void test_zip_and_slice()
{
    using namespace core;
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(zip::crc32(check, 9) == 0xCBF43926u);

    const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<config>
  <header><header_item key="X-Client" value="slicer"/></header>
  <plate>
    <metadata key="index" value="1"/>
    <metadata key="weight" value="12.50"/>
    <filament id="1" tray_info_idx="X1" type="PLA" color="#FF8000" used_m="4.10" used_g="12.50" />
  </plate>
  <plate>
    <metadata key="index" value="2"/>
    <metadata key="weight" value="30.00"/>
    <object identify_id="7" name="Teil &amp; Halter" skipped="false" />
    <filament id="2" type="PETG" color="#00FF00FF" used_m="5" used_g="20.25"/>
    <filament id='4' type='PLA' color='#0000ff' used_m='2.5' used_g='9.75'/>
    <warning msg="x" />
  </plate>
</config>)";
    // ZIP with a comment, entry in the middle
    const auto z = make_zip({{"3D/3dmodel.model", "<model/>"}, {"Metadata/slice_info.config", xml}, {"x", "y"}}, "Kommentar");
    zip::Eocd e;
    const size_t tail = z.size() < 100 ? z.size() : 100;
    CHECK(zip::find_eocd(z.data() + z.size() - tail, tail, e) && e.entries == 3);
    zip::Entry en;
    CHECK(zip::find_entry(z.data() + e.cd_offset, e.cd_size, "Metadata/slice_info.config", en));
    CHECK(en.method == 0 && en.size == xml.size() && en.compressed == xml.size());
    // A stored entry that claims to unpack to more than it holds must not be copied.
    {
        zip::Entry odd = en;
        CHECK(zip::sizes_fit(odd));
        odd.size = odd.compressed + 1;
        CHECK(!zip::sizes_fit(odd));
        odd.method = 8;
        CHECK(zip::sizes_fit(odd));
        odd.method = 12;
        CHECK(!zip::sizes_fit(odd));
    }
    const size_t lh = zip::local_header_size(z.data() + en.local_offset, z.size() - en.local_offset);
    CHECK(lh == zip::kLocalHeaderSize + 26 + 3);
    const uint8_t *data = z.data() + en.local_offset + lh;
    CHECK(memcmp(data, xml.data(), xml.size()) == 0 && zip::crc32(data, en.size) == en.crc);
    CHECK(!zip::find_entry(z.data() + e.cd_offset, e.cd_size, "Metadata/slice_info", en));
    CHECK(!zip::find_entry(z.data() + e.cd_offset, e.cd_size - 1, "x", en));
    // Broken end records
    CHECK(!zip::find_eocd(z.data(), 10, e));
    auto bad = z;
    bad.pop_back();   // comment length no longer matches
    CHECK(!zip::find_eocd(bad.data(), bad.size(), e));
    CHECK(zip::local_header_size(z.data() + 1, 40) == 0);

    slice::Plate p;
    CHECK(slice::parse(xml.data(), xml.size(), 2, p));
    CHECK(p.index == 2 && p.count == 2 && p.weight_g > 29.9f && p.weight_g < 30.1f);
    CHECK(p.filaments[0].id == 2 && strcmp(p.filaments[0].type, "PETG") == 0 && p.filaments[0].rgb == 0x00FF00);
    CHECK(p.filaments[1].id == 4 && p.filaments[1].rgb == 0x0000FF && p.filaments[1].used_g > 9.7f);
    CHECK(p.total_g() > 29.9f && p.total_g() < 30.1f);
    CHECK(slice::parse(xml.data(), xml.size(), 0, p) && p.index == 1 && p.count == 1 && p.filaments[0].used_m > 4.0f);
    CHECK(!slice::parse(xml.data(), xml.size(), 3, p));
    CHECK(!slice::parse("<config></config>", 17, 0, p));
    CHECK(!slice::parse("<plate", 6, 0, p));
    CHECK(slice::plate_from_gcode_path("Metadata/plate_2.gcode") == 2);
    CHECK(slice::plate_from_gcode_path("/data/Metadata/plate_12.gcode") == 12);
    CHECK(slice::plate_from_gcode_path("plate_x.gcode") == 0);
    CHECK(slice::plate_from_gcode_path("Druck.gcode.3mf") == 0);

    // Random bytes (ASan)
    uint32_t seed = 777;
    for (int round = 0; round < 2000; round++) {
        uint8_t buf[80];
        for (uint8_t &b : buf) {
            seed = seed * 1103515245u + 12345u;
            b = static_cast<uint8_t>(seed >> 16);
        }
        const size_t n = 1 + seed % 79;
        zip::find_eocd(buf, n, e);
        zip::find_entry(buf, n, "a", en);
        slice::parse(reinterpret_cast<const char *>(buf), n, 0, p);
    }
}

static void test_usage()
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

static void test_spool_extras()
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

static void test_stock()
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

static void test_small_items()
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
    for (int i = 0; i < 400; i++) {
        e.value = 1000 + i;
        log.add(e);
    }
    CHECK(log.size() == events::Log::kMax && log.newest(0).value == 1399 && log.newest(events::Log::kMax - 1).value == 1250);
    CHECK(strcmp(events::kind_name(events::Kind::UpdateFailed), "update_failed") == 0);
}

// Small SHA-256 and HMAC for the test only (FIPS 180-4, RFC 2104); on the device PSA does the math.
static void sha256(const std::vector<uint8_t> &in, uint8_t out[32])
{
    static uint32_t k[64], h0[8];
    if (k[0] == 0) {   // constants: fractional parts of the roots of the first primes
        int n = 0;
        for (int p = 2; n < 64; p++) {
            bool prime = true;
            for (int q = 2; q * q <= p; q++) prime = prime && p % q != 0;
            if (!prime) continue;
            const long double c = cbrtl(p), s = sqrtl(p);
            k[n] = static_cast<uint32_t>((c - floorl(c)) * 4294967296.0L);
            if (n < 8) h0[n] = static_cast<uint32_t>((s - floorl(s)) * 4294967296.0L);
            n++;
        }
    }
    std::vector<uint8_t> m = in;
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; i--) m.push_back(static_cast<uint8_t>(static_cast<uint64_t>(in.size()) * 8 >> (8 * i)));
    uint32_t h[8];
    memcpy(h, h0, sizeof(h));
    const auto rr = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    for (size_t b = 0; b < m.size(); b += 64) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++) w[i] = static_cast<uint32_t>(m[b + 4 * i]) << 24 | m[b + 4 * i + 1] << 16 | m[b + 4 * i + 2] << 8 | m[b + 4 * i + 3];
        for (int i = 16; i < 64; i++) {
            w[i] = w[i - 16] + (rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ w[i - 2] >> 10);
        }
        memcpy(v, h, sizeof(v));
        for (int i = 0; i < 64; i++) {
            const uint32_t t1 = v[7] + (rr(v[4], 6) ^ rr(v[4], 11) ^ rr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t t2 = (rr(v[0], 2) ^ rr(v[0], 13) ^ rr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof(v[0]));
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    for (int i = 0; i < 32; i++) out[i] = static_cast<uint8_t>(h[i / 4] >> (24 - 8 * (i % 4)));
}
static bool test_hmac(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t len, uint8_t out[32])
{
    std::vector<uint8_t> a(64, 0x36), b(64, 0x5c);
    for (size_t i = 0; i < key_len; i++) {
        a[i] ^= key[i];
        b[i] ^= key[i];
    }
    a.insert(a.end(), msg, msg + len);
    uint8_t inner[32];
    sha256(a, inner);
    b.insert(b.end(), inner, inner + 32);
    sha256(b, out);
    return true;
}

static void test_bambu_rfid()
{
    namespace rf = bambu_rfid;
    // RFC 5869, test case 1
    uint8_t ikm[22], salt[13], info[10], okm[42];
    memset(ikm, 0x0b, sizeof(ikm));
    for (int i = 0; i < 13; i++) salt[i] = static_cast<uint8_t>(i);
    for (int i = 0; i < 10; i++) info[i] = static_cast<uint8_t>(0xf0 + i);
    CHECK(rf::hkdf(test_hmac, salt, 13, ikm, 22, info, 10, okm, 42));
    char hex[97];
    for (int i = 0; i < 42; i++) snprintf(hex + 2 * i, 3, "%02x", okm[i]);
    CHECK(strcmp(hex, "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865") == 0);

    // Base key: different notations (made-up key)
    uint8_t base[16], same[16];
    CHECK(rf::parse_base_key("000102030405060708090a0b0c0d0e0f", base) && base[15] == 15);
    CHECK(rf::parse_base_key(" 0x00, 0x01, 0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F\n", same) && memcmp(base, same, 16) == 0);
    CHECK(rf::parse_base_key("00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F", same) && memcmp(base, same, 16) == 0);
    CHECK(!rf::parse_base_key("", same) && !rf::parse_base_key("0001", same) && !rf::parse_base_key("000102030405060708090a0b0c0d0e0f00", same));
    CHECK(!rf::parse_base_key("zz0102030405060708090a0b0c0d0e0f", same));
    const uint8_t uid[4] = {1, 2, 3, 4};
    uint8_t keys[rf::kSectors][6];
    CHECK(rf::derive_keys(test_hmac, base, uid, 4, keys));
    for (int i = 0; i < 6; i++) snprintf(hex + 2 * i, 3, "%02x", keys[0][i]);
    for (int i = 0; i < 6; i++) snprintf(hex + 12 + 2 * i, 3, "%02x", keys[15][i]);
    CHECK(strcmp(hex, "af3520b7bdb2ddd41d0b2621") == 0);

    // Blocks 1, 2, 4, 5, 6, 9, 16 (made up, layout according to the RFID-Tag-Guide)
    rf::Blocks b;
    memcpy(b.data[0], "A00-K0\0\0GFA00\0\0\0", 16);
    memcpy(b.data[1], "PLA", 3);
    memcpy(b.data[2], "PLA Basic", 9);
    const uint8_t b5[] = {0x11, 0x22, 0x33, 0xFF, 0xE8, 0x03}, b6[] = {55, 0, 8, 0, 1, 0, 35, 0, 230, 0, 190, 0};
    memcpy(b.data[3], b5, sizeof(b5));
    memcpy(b.data[4], b6, sizeof(b6));
    bambu::TrayTag t;
    CHECK(!rf::parse(b, t));   // without spool identifier
    for (int i = 0; i < 16; i++) b.data[5][i] = static_cast<uint8_t>(0xA0 + i);
    CHECK(rf::parse(b, t) && strcmp(t.uuid, "A0A1A2A3A4A5A6A7A8A9AAABACADAEAF") == 0 && valid_bambu(t.uuid));
    CHECK(strcmp(t.material, "PLA") == 0 && strcmp(t.info_idx, "GFA00") == 0 && t.weight_g == 1000 && t.temp_min == 190 && t.temp_max == 230);
    CHECK(t.color_count == 1 && t.colors[0] == 0x112233);
    const uint8_t b16[] = {2, 0, 2, 0, 0xFF, 0x66, 0x55, 0x44};
    memcpy(b.data[6], b16, sizeof(b16));
    CHECK(rf::parse(b, t) && t.color_count == 2 && t.colors[1] == 0x445566);
    const Spool s = bambu::spool_from(t);
    CHECK(strcmp(s.subtype, "Basic") == 0 && strcmp(s.brand, "Bambu Lab") == 0 && strcmp(s.profile_id, "GFA00") == 0 && s.label_g == 1000);
    ndef::TagData d;
    ndef::fill(d, s);
    const Spool again = ndef::spool_from(d);
    CHECK(strcmp(d.uuid, t.uuid) == 0 && again.bambu[0] == '\0' && again.color_count == 2 && again.nozzle_max_c == 230 && strcmp(again.subtype, "Basic") == 0);
    b.data[1][0] = 0x01;   // not text: wrong key or foreign content
    CHECK(!rf::parse(b, t));

    // Two tags of one spool
    Inventory inv;
    Spool sp, out;
    CHECK(!parse(R"({"material":"PLA","tag":"04a1"})", sp));
    CHECK(inv.add(sp, 1) == Result::Ok);
    const char *uuid = "A0A1A2A3A4A5A6A7A8A9AAABACADAEAF";
    CHECK(!bambu::learn(inv, "04a2", uuid, out));                      // both unknown
    CHECK(bambu::learn(inv, "04a1", uuid, out) && strcmp(out.bambu, uuid) == 0 && inv.update(out, 1) == Result::Ok);
    CHECK(!bambu::learn(inv, "04a1", uuid, out));                      // already known
    CHECK(bambu::learn(inv, "04a2", uuid, out) && inv.update(out, 1) == Result::Ok);
    CHECK(inv.find_by_tag("04a2") != nullptr && inv.find_by_tag("04a2")->id == sp.id);
    CHECK(!bambu::learn(inv, "04a3", "", out) && !bambu::learn(inv, "", uuid, out));
}

// Examples from the OpenPrintTag specification (tests/encode_decode, MIT license)
static const uint8_t kOpt1[] = {
    0xe1, 0x40, 0x27, 0x01, 0x03, 0xff, 0x01, 0x2f, 0x91, 0x01, 0x17, 0x55, 0x04, 0x33, 0x64, 0x74, 0x61, 0x67, 0x2e, 0x6f,
    0x72, 0x67, 0x2f, 0x73, 0x2f, 0x33, 0x33, 0x34, 0x63, 0x35, 0x34, 0x66, 0x30, 0x38, 0x38, 0x52, 0x1c, 0xf5, 0x61, 0x70,
    0x70, 0x6c, 0x69, 0x63, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x2f, 0x76, 0x6e, 0x64, 0x2e, 0x6f, 0x70, 0x65, 0x6e, 0x70, 0x72,
    0x69, 0x6e, 0x74, 0x74, 0x61, 0x67, 0xa1, 0x02, 0x18, 0xd2, 0xbf, 0x04, 0x1b, 0x00, 0x00, 0x07, 0xd0, 0xfc, 0xab, 0x45,
    0xf9, 0x05, 0x6a, 0x33, 0x33, 0x34, 0x63, 0x35, 0x34, 0x66, 0x30, 0x38, 0x38, 0x08, 0x00, 0x09, 0x00, 0x0a, 0x76, 0x50,
    0x4c, 0x41, 0x20, 0x50, 0x72, 0x75, 0x73, 0x61, 0x20, 0x47, 0x61, 0x6c, 0x61, 0x78, 0x79, 0x20, 0x42, 0x6c, 0x61, 0x63,
    0x6b, 0x0b, 0x69, 0x50, 0x72, 0x75, 0x73, 0x61, 0x6d, 0x65, 0x6e, 0x74, 0x0e, 0x1a, 0x68, 0xd3, 0xc7, 0xd7, 0x10, 0x19,
    0x03, 0xe8, 0x11, 0x19, 0x03, 0xf4, 0x12, 0x19, 0x01, 0x18, 0x13, 0x44, 0x3d, 0x3e, 0x3d, 0xff, 0x18, 0x1c, 0x9f, 0x17,
    0xff, 0x18, 0x1d, 0xf9, 0x3c, 0xf6, 0x18, 0x22, 0x18, 0xcd, 0x18, 0x23, 0x18, 0xe1, 0x18, 0x24, 0x18, 0xaa, 0x18, 0x25,
    0x18, 0x28, 0x18, 0x26, 0x18, 0x3c, 0x18, 0x27, 0x12, 0x18, 0x28, 0x18, 0x28, 0x18, 0x29, 0x14, 0x18, 0x2a, 0x18, 0x40,
    0x18, 0x2b, 0x18, 0xc8, 0x18, 0x2c, 0x18, 0x64, 0x18, 0x2d, 0x18, 0x34, 0x18, 0x38, 0x9f, 0x00, 0x01, 0xff, 0x18, 0x3b,
    0x83, 0x18, 0x32, 0xfa, 0x41, 0x34, 0xcc, 0xcd, 0xfa, 0x43, 0x01, 0x4c, 0xcd, 0x18, 0x3c, 0x69, 0x32, 0x37, 0x30, 0x20,
    0x33, 0x30, 0x20, 0x32, 0x30, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xa0, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfe};
static const uint8_t kOpt3[] = {
    0xe1, 0x40, 0x27, 0x01, 0x03, 0xff, 0x01, 0x2f, 0xc2, 0x1c, 0x00, 0x00, 0x01, 0x0d, 0x61, 0x70, 0x70, 0x6c, 0x69, 0x63,
    0x61, 0x74, 0x69, 0x6f, 0x6e, 0x2f, 0x76, 0x6e, 0x64, 0x2e, 0x6f, 0x70, 0x65, 0x6e, 0x70, 0x72, 0x69, 0x6e, 0x74, 0x74,
    0x61, 0x67, 0xa1, 0x02, 0x18, 0xea, 0xbf, 0x04, 0x1b, 0x00, 0x00, 0x07, 0xd0, 0xfc, 0xab, 0x46, 0x5c, 0x05, 0x6a, 0x37,
    0x61, 0x62, 0x32, 0x61, 0x63, 0x62, 0x35, 0x30, 0x39, 0x08, 0x00, 0x09, 0x01, 0x0a, 0x6e, 0x50, 0x45, 0x54, 0x47, 0x20,
    0x4a, 0x65, 0x74, 0x20, 0x42, 0x6c, 0x61, 0x63, 0x6b, 0x0e, 0x1a, 0x68, 0xc0, 0x1a, 0xe7, 0x10, 0x19, 0x03, 0xe8, 0x11,
    0x19, 0x04, 0x1a, 0x12, 0x19, 0x01, 0x18, 0x13, 0x43, 0x24, 0x29, 0x2a, 0x18, 0x1c, 0x9f, 0xff, 0x18, 0x1d, 0xf9, 0x3d,
    0x14, 0x18, 0x22, 0x18, 0xf0, 0x18, 0x23, 0x18, 0xd2, 0x18, 0x24, 0x19, 0x01, 0x2c, 0x18, 0x25, 0x18, 0x46, 0x18, 0x26,
    0x18, 0x5a, 0x18, 0x27, 0x18, 0x5a, 0x18, 0x28, 0x18, 0x3c, 0x18, 0x29, 0x18, 0x23, 0x18, 0x2a, 0x18, 0x40, 0x18, 0x2b,
    0x18, 0xc8, 0x18, 0x2c, 0x18, 0x64, 0x18, 0x2d, 0x18, 0xd2, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xbf, 0x00, 0x19, 0x01,
    0xbc, 0x01, 0x66, 0x6d, 0x79, 0x68, 0x6f, 0x6d, 0x65, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfe};

static void test_openprinttag()
{
    using namespace ndef;
    const auto load = [](const uint8_t *tag, size_t n, TagData &d) {   // from byte 4 on: TLV blocks
        size_t off = 0, len = 0, need = 0;
        if (find_message(tag + 4, n - 4, &off, &len, &need) != Tlv::Found) return false;
        interpret(tag + 4 + off, len, d);
        return true;
    };
    TagData d;
    CHECK(load(kOpt1, sizeof(kOpt1), d) && d.format == Format::OpenPrintTag);
    CHECK(strcmp(d.material, "PLA") == 0 && strcmp(d.brand, "Prusament") == 0 && strcmp(d.subtype, "Prusa Galaxy Black") == 0);
    CHECK(d.weight_g == 1012 && d.empty_g == 280 && d.nozzle_min_c == 205 && d.nozzle_max_c == 225);
    CHECK(d.color_count == 1 && d.colors[0] == 0x3d3e3d && d.used_dg == 0);
    const Spool s = spool_from(d);
    CHECK(s.label_g == 1012 && s.empty_g == 280 && s.remaining_g() == 1012);
    CHECK(load(kOpt3, sizeof(kOpt3), d) && d.format == Format::OpenPrintTag && d.material[0] != '\0');

    // Truncated or corrupted: never read past the end (AddressSanitizer)
    uint32_t rnd = 1;
    for (size_t n = 0; n < sizeof(kOpt1) - 66; n++) {
        std::vector<uint8_t> v(kOpt1 + 66, kOpt1 + 66 + n);
        openprinttag::parse(v.data(), v.size(), d);
    }
    for (int i = 0; i < 20000; i++) {
        std::vector<uint8_t> v(kOpt1 + 66, kOpt1 + 66 + 245);
        for (int k = 0; k < 3; k++) {
            rnd = rnd * 1103515245 + 12345;
            v[(rnd >> 8) % (i % 2 ? 40 : 245)] = static_cast<uint8_t>(rnd >> 20);
        }
        openprinttag::parse(v.data(), v.size(), d);
    }
    // Fixed-length maps, half floats, amount used from the auxiliary section, second color before the first
    const uint8_t own[] = {0xA1, 0x02, 0x18, 0x24,                                    // auxiliary section from 36 on
                           0xA6, 0x09, 0x01, 0x10, 0x19, 0x03, 0xE8, 0x14, 0x43, 4, 5, 6, 0x13, 0x43, 1, 2, 3,
                           0x18, 0x1B, 0xF9, 0x41, 0x00, 0x19, 0x12, 0x34, 0x82, 0x01, 0xA1, 0x01, 0x61, 'x', 0,
                           0xBF, 0x00, 0xFA, 0x42, 0xF6, 0x80, 0x00, 0xFF};           // 123,25 g
    static_assert(sizeof(own) == 44);
    CHECK(openprinttag::parse(own, sizeof(own), d) && strcmp(d.material, "PETG") == 0 && d.weight_g == 1000 && d.td_e2 == 250);
    CHECK(d.color_count == 2 && d.colors[0] == 0x010203 && d.colors[1] == 0x040506);
    CHECK(d.used_dg == 1233 && spool_from(d).remaining_g() == 877);
}

static job::Report rep(const char *state, int percent = -1)
{
    job::Report r;
    if (state) {
        r.has_state = true;
        std::strncpy(r.state, state, sizeof(r.state) - 1);
    }
    r.percent = percent;
    return r;
}

// Layer of the running job. The numbers are the print of 2026-12-26 on the H2C: 94 layers, right after one with 104.
static void test_job_layer()
{
    using job::Event;
    constexpr int64_t kS = 1'000'000;
    const auto start = [](const char *task, int layer) {
        job::Report r = rep("PREPARE", 0);
        r.has_task = r.has_name = r.has_file = true;
        std::strcpy(r.task, task);
        std::strcpy(r.name, "Teil");
        std::strcpy(r.gcode_file, "/data/Metadata/plate_2.gcode");
        r.layer = layer;
        return r;
    };
    const auto at = [](int layer, const char *state = nullptr) {
        job::Report r = rep(state);
        r.layer = layer;
        return r;
    };
    // The first print goes to its end, the second one still reports its layer
    job::Tracker t;
    t.apply(start("1", 0), 0);
    CHECK(t.layer() == 0);
    t.apply(at(1), 10 * kS);
    t.apply(at(104), 20 * kS);
    CHECK(t.layer() == 104);
    CHECK(t.apply(rep("FINISH", 100), 30 * kS) == Event::Finished);
    CHECK(t.layer() == 104);                                  // still needed to settle the job
    for (int with : {104, -1}) {                              // in the report of the start, or only known from before
        job::Tracker n = t;
        CHECK(n.apply(start("2", with), 40 * kS) == Event::Started);
        CHECK(n.layer() == 0);                                // was 104
        n.apply(at(104), 45 * kS);                            // a complete report repeats it
        n.apply(rep(nullptr, 20), 300 * kS);
        CHECK(n.layer() == 0);
        n.apply(at(0), 310 * kS);
        n.apply(rep(nullptr, 43), 700 * kS);
        CHECK(n.layer() == 0);
        n.apply(at(1, "RUNNING"), 720 * kS);
        CHECK(n.layer() == 1);
        n.apply(at(94), 2000 * kS);
        n.apply(at(0), 2001 * kS);                            // 0 at the end does not count
        n.apply(rep(nullptr), 2100 * kS);
        CHECK(n.layer() == 94);
        CHECK(n.apply(at(0, "FAILED"), 2101 * kS) == Event::Failed && n.layer() == 94);
    }
    // No 0 in between; and cancelled while the old layer is still shown
    {
        job::Tracker n = t;
        n.apply(start("2", 104), 40 * kS);
        n.apply(at(1), 50 * kS);
        CHECK(n.layer() == 1);
        job::Tracker c = t;
        c.apply(start("2", 104), 40 * kS);
        CHECK(c.apply(at(104, "FAILED"), 42 * kS) == Event::Failed);
        CHECK(c.layer() == 0);
    }
    // The next job comes without an end in between: the layer of the old one stays out of it
    {
        job::Tracker n;
        n.apply(start("1", 0), 0);
        n.apply(at(5), kS);
        CHECK(n.apply(start("2", 5), 2 * kS) == Event::Started && n.layer() == 0);
        CHECK(n.apply(start("3", 0), 3 * kS) == Event::Started && n.layer() == 0);
    }
    // The report that ends the job brings one more layer
    {
        job::Tracker n;
        n.apply(start("1", 0), 0);
        n.apply(at(5), kS);
        CHECK(n.apply(at(6, "FAILED"), 2 * kS) == Event::Failed && n.layer() == 6);
    }
    // The device restarts in the middle of a print: the first layer reported counts
    const job::Job saved = t.job();
    {
        job::Tracker n;
        n.resume(saved);
        CHECK(n.layer() == job::LayerTrack::kUnknown);
        n.apply(start("1", 40), 0);
        CHECK(n.layer() == 40);
        job::Tracker c = n;
        c.apply(at(0), 5 * kS);                               // cancelled right afterwards, the 0 comes first
        CHECK(c.apply(rep("FAILED"), 8 * kS) == Event::Failed && c.layer() == 40);
        n.apply(at(41), 10 * kS);
        n.apply(at(0), 20 * kS);
        n.apply(rep(nullptr), 200 * kS);
        CHECK(n.layer() == 41);
    }
    // ... while the printer still shows the layer of the print before
    for (bool rises : {false, true}) {
        job::Tracker n;
        n.resume(saved);
        n.apply(start("1", 104), 0);
        CHECK(n.layer() == 104);                              // cannot be told yet
        n.apply(at(0), 10 * kS);
        if (rises) {
            n.apply(at(1), 20 * kS);
            CHECK(n.layer() == 1);
        } else {
            n.apply(rep(nullptr, 5), 69 * kS);
            CHECK(n.layer() == 104);
            n.apply(rep(nullptr, 6), 70 * kS);                // reports without a layer are enough
            CHECK(n.layer() == 0);
        }
    }
    // The device starts during a print it has not seen: layer and names in separate reports
    {
        job::Tracker n;
        CHECK(n.apply(at(40), 0) == Event::None);
        CHECK(n.apply(start("9", -1), kS) == Event::Started && n.layer() == 40);
    }
    // A printer that never reports layers
    {
        job::Tracker n;
        n.apply(start("1", -1), 0);
        CHECK(n.layer() == job::LayerTrack::kUnknown);
        n.apply(rep("FINISH"), kS);
        n.apply(start("2", -1), 2 * kS);
        CHECK(n.layer() == job::LayerTrack::kUnknown);
    }
}

static void test_job_tracker()
{
    using job::Event;
    job::Tracker t;
    // Idle: nothing
    CHECK(t.apply(rep("IDLE")) == Event::None);
    CHECK(!t.active());

    // No events yet without a name and file
    CHECK(t.apply(rep("RUNNING", 5)) == Event::None);
    CHECK(!t.active());

    // Start with all fields
    job::Report r = rep("PREPARE", 0);
    r.has_file = true;
    std::strcpy(r.gcode_file, "/data/Metadata/plate_2.gcode");
    r.has_name = true;
    std::strcpy(r.name, "Teil");
    r.has_task = true;
    std::strcpy(r.task, "123");
    CHECK(t.apply(r) == Event::Started);
    CHECK(t.active());
    CHECK(t.job().plate == 2);
    CHECK(t.job().mapping_count == 0);
    CHECK(std::strcmp(t.job().name, "Teil") == 0);

    // The slot mapping arrives later
    job::Report m = rep(nullptr);
    m.has_mapping = true;
    m.mapping_count = 2;
    m.mapping[0] = 259;
    m.mapping[1] = job::kNoSlot;
    CHECK(t.apply(m) == Event::MappingChanged);
    CHECK(t.job().mapping_count == 2 && t.job().mapping[0] == 259);
    CHECK(t.apply(m) == Event::None);   // same mapping: no event

    // Progress without a state
    CHECK(t.apply(rep(nullptr, 40)) == Event::None);
    CHECK(t.job().percent == 40);
    CHECK(t.apply(rep("RUNNING", 55)) == Event::None);
    CHECK(t.apply(rep("PAUSE")) == Event::None);
    CHECK(t.job().percent == 55);

    // Cancel
    CHECK(t.apply(rep("FAILED")) == Event::Failed);
    CHECK(!t.active());
    CHECK(t.job().percent == 55);
    CHECK(t.job().mapping[0] == 259);
    CHECK(t.apply(rep("FAILED")) == Event::None);   // not twice

    // New job with a different name, the mapping is still known from the last report
    job::Report r2 = rep("RUNNING", 1);
    r2.has_name = true;
    std::strcpy(r2.name, "Zweites");
    r2.has_task = true;
    std::strcpy(r2.task, "124");
    r2.has_file = true;
    std::strcpy(r2.gcode_file, "/data/Metadata/plate_1.gcode");
    CHECK(t.apply(r2) == Event::Started);
    CHECK(t.job().plate == 1);
    CHECK(t.job().mapping_count == 2);
    CHECK(t.job().percent == 1);
    // Changing directly to another job (without an end in between) is a new start
    job::Report r3 = rep("RUNNING", 0);
    r3.has_task = true;
    std::strcpy(r3.task, "125");
    CHECK(t.apply(r3) == Event::Started);
    // Finished
    CHECK(t.apply(rep("FINISH", 100)) == Event::Finished);
    CHECK(t.job().percent == 100);
    CHECK(t.apply(rep("IDLE")) == Event::None);

    // An end without FINISH (e.g. IDLE after a cancel) counts as cancelled
    CHECK(t.apply(rep("RUNNING", 10)) == Event::Started);
    CHECK(t.apply(rep("IDLE")) == Event::Failed);

    // Invalid progress is ignored
    CHECK(t.apply(rep("RUNNING", 20)) == Event::Started);
    CHECK(t.apply(rep(nullptr, 250)) == Event::None);
    CHECK(t.job().percent == 20);

    // Resume after a restart: the first report with the same key continues the job
    {
        const job::Job saved = t.job();
        job::Tracker t2;
        t2.resume(saved);
        CHECK(t2.active());
        CHECK(t2.apply(rep("RUNNING", 30)) == Event::None);   // fields still unknown
        job::Report full = rep("RUNNING", 31);
        full.has_task = true;
        std::strcpy(full.task, "125");
        full.has_name = true;
        std::strcpy(full.name, "Zweites");
        full.has_file = true;
        std::strcpy(full.gcode_file, "/data/Metadata/plate_1.gcode");
        CHECK(t2.apply(full) == Event::None);
        CHECK(t2.job().percent == 31);
        CHECK(t2.apply(rep("FINISH")) == Event::Finished);

        // Resumed job, but the printer reports a different one that has already ended
        job::Tracker t3;
        t3.resume(saved);
        job::Report other = full;
        std::strcpy(other.state, "FINISH");
        std::strcpy(other.task, "999");
        CHECK(t3.apply(other) == Event::Unknown);
        CHECK(!t3.active());
        // … or a different one that is running: new start (the old one counts as lost)
        job::Tracker t4;
        t4.resume(saved);
        other = full;
        std::strcpy(other.task, "999");
        CHECK(t4.apply(other) == Event::Started);
    }

    // Plate
    CHECK(job::plate_of("/data/Metadata/plate_3.gcode", 1) == 3);
    CHECK(job::plate_of("", 2) == 2);
    CHECK(job::plate_of("", 0) == 0);
    CHECK(job::plate_of("x.gcode", -1) == 0);
    CHECK(job::is_active_state("RUNNING") && !job::is_active_state("FINISH") && !job::is_active_state(""));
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

static void test_plug()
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

static void test_light()
{
    using namespace core::light;
    Location l;
    strcpy(l.name, "Regal");
    CHECK(range_of(l, 1).count == 0);              // without LEDs
    l.led_first = 10;
    l.led_count = 60;
    CHECK(range_of(l, 3).first == 10 && range_of(l, 3).count == 60);   // without places: the whole location
    l.places = 10;
    CHECK(range_of(l, 1).first == 10 && range_of(l, 1).count == 6);
    CHECK(range_of(l, 10).first == 64 && range_of(l, 10).count == 6);
    CHECK(range_of(l, 0).count == 60 && range_of(l, 11).count == 60);
    l.led_reverse = true;
    CHECK(range_of(l, 1).first == 64 && range_of(l, 10).first == 10);
    l.places = 7;   // does not divide evenly: no gaps, no overlap, in both directions
    for (bool rev : {false, true}) {
        l.led_reverse = rev;
        int sum = 0;
        for (int p = 1; p <= 7; p++) sum += range_of(l, static_cast<uint16_t>(p)).count;
        CHECK(sum == 60);
    }
    l.places = 100;   // more places than LEDs
    for (int p = 1; p <= 100; p++) {
        const Range r = range_of(l, static_cast<uint16_t>(p));
        CHECK(r.count == 1 && r.first >= 10 && r.first < 70);
    }

    // Location as JSON: LEDs only if there are any; impossible values rejected
    JsonDocument d;
    to_json(l, d.to<JsonObject>());
    Location back;
    CHECK(!from_json(d.as<JsonObjectConst>(), back) && back.led_first == 10 && back.led_count == 60 && back.led_reverse);
    deserializeJson(d, R"({"led_count":0})");
    CHECK(!from_json(d.as<JsonObjectConst>(), back) && back.led_first == 0 && !back.led_reverse);
    to_json(back, d.to<JsonObject>());
    CHECK(d["led_first"].isNull() && d["led_count"].isNull());
    deserializeJson(d, R"({"led_first":4000,"led_count":200})");
    CHECK(from_json(d.as<JsonObjectConst>(), back) && back.led_count == 0);
    deserializeJson(d, R"({"led_first":-1})");
    CHECK(static_cast<bool>(from_json(d.as<JsonObjectConst>(), back)));

    // Reply from WLED and the messages sent to it
    Before b;
    deserializeJson(d, R"({"state":{"on":true,"bri":77,"seg":[{"id":0,"len":120}]},"info":{"leds":{"count":150}}})");
    CHECK(parse_state(d.as<JsonObjectConst>(), b) && b.on && b.bri == 77 && b.leds == 120);
    deserializeJson(d, R"({"state":{"on":false,"bri":0},"info":{"leds":{"count":150}}})");
    CHECK(parse_state(d.as<JsonObjectConst>(), b) && !b.on && b.bri == 1 && b.leds == 150);
    deserializeJson(d, R"({"error":3})");
    CHECK(!parse_state(d.as<JsonObjectConst>(), b));
    char body[192];
    CHECK(show_body(body, sizeof(body), {4000, 90}, 4096, 0xFFFFFF, 255) < static_cast<int>(sizeof(body)));
    CHECK(show_body(body, sizeof(body), {12, 6}, 120, 0x00FF00, 154) > 0);
    CHECK(!deserializeJson(d, body) && d["on"] == true && d["bri"] == 154);
    CHECK(d["seg"]["i"].size() == 6 && d["seg"]["i"][1] == 120 && d["seg"]["i"][3] == 12 && d["seg"]["i"][4] == 18 &&
          d["seg"]["i"][5] == "00FF00");
    b.on = false;
    b.bri = 77;
    CHECK(restore_body(body, sizeof(body), b) > 0 && !deserializeJson(d, body) && d["on"] == false && d["seg"]["frz"] == false);

    for (const char *h : {"wled.example", "wled-regal.local", "a:80", "WLED"}) CHECK(valid_host(h));
    for (const char *h : {"", "a/b", "a:0", "a:70000", "a:8x", "a b", ":80", "-a", "a@b", "a?b"}) CHECK(!valid_host(h));
}

static void test_label()
{
    using namespace core::label;
    Spool a;
    a.id = 17;
    strcpy(a.material, "PLA");
    strcpy(a.subtype, "Matte");
    strcpy(a.brand, "Sunlu");
    strcpy(a.color_name, "Weiß");
    a.nozzle_min_c = 190;
    a.nozzle_max_c = 230;
    a.label_g = 1000;
    strcpy(a.location, "Regal 1");
    a.place = 4;
    strcpy(a.note, "trocken lagern");
    Spool b = a;   // everything as long as it gets
    b.id = 123456;
    memset(b.material, 'W', sizeof(b.material) - 1);
    memset(b.subtype, 'W', sizeof(b.subtype) - 1);
    memset(b.brand, 'M', sizeof(b.brand) - 1);
    memset(b.color_name, '@', sizeof(b.color_name) - 1);
    memset(b.location, 'W', sizeof(b.location) - 1);
    memset(b.note, 'W', sizeof(b.note) - 1);
    const char *longest = "ein-sehr-langer-name-fuer-geraet";

    // Nothing sticks out, no two lines overlap, the code is as large as announced: all sizes, fields and names
    JsonDocument d;
    for (const Spool *s : {&a, &b}) {
        for (const char *host : {"spulwart", longest}) {
            for (auto [w, h] : {std::pair<int, int>{500, 300}, {400, 300}, {400, 200}, {300, 200}, {200, 150}, {500, 150}, {200, 2000}, {500, 800}, {250, 250}, {305, 211}}) {
                for (uint16_t fields = 1; fields < bit(kFields); fields += 5) {   // a step without a common factor: every field is on and off
                    const Format f = {static_cast<uint16_t>(w), static_cast<uint16_t>(h), fields, 3};
                    if (!valid(f)) continue;
                    build(*s, f, host, 1, d.to<JsonObject>());
                    const int W = d["width"], H = d["height"];
                    bool ok = W <= kHeadDots && W >= 160 && H == (h * 8 + 5) / 10 && d["payload"].size() > 0;
                    int end = 0, code_right = 0, code_bottom = 0;
                    for (JsonObjectConst e : d["payload"].as<JsonArrayConst>()) {
                        const int x = e["x"], y = e["y"];
                        if (e["type"] == "qrcode") {
                            const int side = qr_modules(strlen(e["data"].as<const char *>())) * e["boxsize"].as<int>();
                            ok = ok && e["boxsize"].as<int>() >= 2 && x >= 8 && y >= 8 && x + side <= W - 8 && y + side <= H - 8;
                            code_right = x + side;
                            code_bottom = y + side;
                            continue;
                        }
                        const int size = e["size"], box = e["height"];
                        const int top = y + (box - static_cast<int>(size * 1.2 + 0.5)) / 2;
                        ok = ok && size >= 14 && x >= 8 && x + e["width"].as<int>() <= W - 8 && top >= 6 && top + size * 1.2 <= H - 6;
                        ok = ok && top >= end - 1 && (code_right == 0 || x > code_right || top >= code_bottom);
                        end = top + static_cast<int>(size * 1.2);
                    }
                    if (!ok) {
                        serializeJson(d, std::cout);
                        std::cout << " " << w << "x" << h << " fields " << fields << "\n";
                        CHECK(false);
                        return;
                    }
                }
            }
        }
    }
    CHECK(true);

    // As in the prototype that was rendered and read back in Home Assistant
    build(a, {}, "spulwart", 2, d.to<JsonObject>());
    CHECK(d["width"] == 384 && d["height"] == 240 && d["density"] == 3 && d["copies"] == 2 && d["payload"].size() == 6);
    CHECK(d["payload"][0]["data"] == "http://spulwart.local/#spool=17" && d["payload"][0]["boxsize"] == 5 && d["payload"][0]["border"] == 0);
    CHECK(d["payload"][1]["value"] == "#17" && d["payload"][2]["value"] == "PLA Matte" && d["payload"][5]["value"] == "190–230 °C");
    CHECK(d["payload"][1]["size"].as<int>() > d["payload"][3]["size"].as<int>());
    build(a, {500, 300, bit(core::label::Location) | bit(Weight), 3}, "spulwart", 1, d.to<JsonObject>());
    CHECK(d["payload"][0]["value"] == "1000 g" && d["payload"][1]["value"] == "Regal 1 · 4");

    // What is missing leaves no gap; never an empty label
    Spool c;
    c.id = 5;
    strcpy(c.material, "PETG");
    c.nozzle_max_c = 250;
    build(c, {500, 300, bit(Brand) | bit(Note), 3}, "spulwart", 1, d.to<JsonObject>());
    CHECK(d["payload"].size() == 1 && d["payload"][0]["value"] == "#5");
    build(c, {500, 300, bit(Material) | bit(Temps) | bit(core::label::Location), 3}, "spulwart", 1, d.to<JsonObject>());
    CHECK(d["payload"].size() == 2 && d["payload"][0]["value"] == "PETG" && d["payload"][1]["value"] == "250 °C");
    build_test({}, d.to<JsonObject>());
    CHECK(d["payload"].size() == 2 && d["payload"][0]["value"] == "Spulwart" && d["width"] == 384);

    // Format: JSON and settings
    Format f;
    f.density = 5;
    f.w = 305;
    to_json(f, d.to<JsonObject>());
    CHECK(d["w"] == 30.5 && d["h"] == 30 && d["fields"].size() == 6 && d["fields"][0] == "qr");
    Format g;
    CHECK(from_json(d.as<JsonObjectConst>(), g) && g == f && from_text(to_text(f).c_str()) == f);
    for (const char *bad : {R"({"w":51})", R"({"w":10})", R"({"h":201})", R"({"h":-1})", R"({"w":"50"})", R"({"density":0})", R"({"density":6})",
                            R"({"density":300})", R"({"fields":[]})", R"({"fields":["qr","x"]})", R"({"fields":"qr"})", R"({"w":1e9})"}) {
        deserializeJson(d, bad);
        CHECK(!from_json(d.as<JsonObjectConst>(), g) && g == f);
    }
    deserializeJson(d, R"({"h":20,"fields":["note","qr"]})");
    CHECK(from_json(d.as<JsonObjectConst>(), g) && g.h == 200 && g.w == 305 && g.fields == (bit(Note) | bit(Qr)));
    for (const char *bad : {"", "x", "1,2,3,4", "500,300,63", "500,300,0,3", "500,300,65535,3", "99999,300,63,3"}) CHECK(from_text(bad) == Format{});

    // Versions of the QR code (capacity in byte mode, level M)
    CHECK(qr_modules(14) == 21 && qr_modules(15) == 25 && qr_modules(31) == 29 && qr_modules(106) == 41 && qr_modules(107) == 0);

    const std::string id(180, 'a');
    for (const std::string &u : {std::string("http://ha.local:8123/api/webhook/spulwart-abc_1"), std::string("https://ha.local/api/webhook/a"), std::string("192.0.2.7:8123/api/webhook/a"), "http://192.0.2.7:8123/api/webhook/" + id}) CHECK(valid_url(u.c_str()));
    for (const std::string &u : {std::string(""), std::string("ftp://ha.local/api/webhook/a"), std::string("https://http://ha.local/api/webhook/a"), std::string("/api/webhook/a"), std::string("http://ha.local/"), std::string("http:///api/webhook/a"),
                                 std::string("http://ha.local/api/webhook/"), std::string("http://ha.local/api/webhook/a b"), std::string("http://ha.local/api/webhook/a/b"),
                                 std::string("http://ha.local/api/webhook/a?b"), std::string("http://u:p@ha.test/api/webhook/a"), std::string("http://ha.local/api/services/x"),
                                 "http://ha.local/api/webhook/" + id + id}) {
        CHECK(!valid_url(u.c_str()));
    }

    // For the check with Home Assistant (LABEL_CASES=file): the labels that the console would send
    if (const char *file = getenv("LABEL_CASES")) {
        JsonDocument all;
        strcpy(b.material, "PETG-CF");
        strcpy(b.subtype, "High Speed");
        strcpy(b.brand, "Beispielhersteller Süd");
        strcpy(b.color_name, "Dunkelgrün metallic");
        strcpy(b.location, "Trockenschrank unten");
        strcpy(b.note, "für {{ 1 + 1 }} \"Tests\" & Größen");
        b.id = 1234;
        for (auto [w, h] : {std::pair<int, int>{500, 300}, {400, 300}, {400, 200}, {300, 200}, {300, 500}}) {
            for (int k = 0; k < 4; k++) {   // 20 in all: more at once the automation would drop
                const uint16_t some = w == 400 ? bit(Number) | bit(Material) | bit(Color) : bit(Qr) | bit(Number);
                const uint16_t fields[] = {kDefaultFields, kDefaultFields, bit(kFields) - 1, some};
                JsonObject o = all.add<JsonObject>();
                o["name"] = std::to_string(w / 10) + "x" + std::to_string(h / 10) + " " + std::to_string(k);
                o["w"] = w / 10;
                o["h"] = h / 10;
                build(k == 1 || k == 2 ? b : a, {static_cast<uint16_t>(w), static_cast<uint16_t>(h), fields[k], 3}, "spulwart", 1, o["data"].to<JsonObject>());
            }
        }
        std::ofstream(file) << all.as<std::string>();
    }
}

static void test_locations()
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

    // Snapshot with locations
    std::vector<std::string> snap{snapshot_header(inv.next_id())};
    for (const Location &x : inv.locations()) snap.push_back(location_line(x));
    for (const Spool &x : inv.all()) snap.push_back(spool_line(x));
    Inventory r;
    for (const auto &line : snap) CHECK(apply_snapshot_line(r, line));
    CHECK(r.locations().size() == 2 && r.find_location("regal nord") != nullptr);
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

static void test_weigh()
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

static void test_health()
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

static void test_scale()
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

// ArduinoJson 7 stores const char arrays only as a pointer. to_json has to copy
// the texts: the source (inventory, temporary copy) may be gone before
// serialization. With ASan, a pointer to freed memory
// shows up immediately.
static void test_json_copies_text()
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

// Printer errors: notation, severity, link, comparison of the lists.
static void test_hms()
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

// Bambu spool identifier on the spool: check, upper case, unique, dropped when duplicating.
static void test_bambu_field()
{
    Inventory inv;
    Spool a;
    JsonDocument d;
    deserializeJson(d, R"({"material":"PLA","bambu":"0123456789abcdef0123456789abcdef"})");
    CHECK(!from_json(d.as<JsonObjectConst>(), a, false));
    CHECK(strcmp(a.bambu, "0123456789ABCDEF0123456789ABCDEF") == 0);
    CHECK(inv.add(a, 1) == Result::Ok);
    CHECK(inv.find_by_bambu("0123456789ABCDEF0123456789ABCDEF") != nullptr);
    Spool b;
    std::strcpy(b.material, "PETG");
    std::strcpy(b.bambu, a.bambu);
    CHECK(inv.add(b, 2) == Result::TagInUse);       // the same Bambu spool twice
    b.bambu[0] = '\0';
    CHECK(inv.add(b, 2) == Result::Ok);
    std::strcpy(b.bambu, a.bambu);
    CHECK(inv.update(b, 3) == Result::TagInUse);
    Spool same = *inv.find(a.id);
    CHECK(inv.update(same, 3) == Result::Ok);       // keeping its own identifier works
    CHECK(duplicate_of(same).bambu[0] == '\0');
    for (const char *bad : {"00000000000000000000000000000000", "0123", "0123456789ABCDEF0123456789ABCDEG"}) {
        JsonDocument e;
        e["material"] = "PLA";
        e["bambu"] = bad;
        Spool c;
        CHECK(from_json(e.as<JsonObjectConst>(), c, false));
    }
    std::string line = spool_line(*inv.find(a.id));
    CHECK(line.find("\"bambu\":\"0123456789ABCDEF0123456789ABCDEF\"") != std::string::npos);
}

static void test_bambu_tags()
{
    using namespace core::bambu;
    // Tray object as in the report (values made up)
    JsonDocument d;
    deserializeJson(d, R"({"id":"1","tag_uid":"A1B2C3D400000000","tray_uuid":"00112233445566778899aabbccddeeff",
        "tray_type":"PLA","tray_sub_brands":"PLA Basic","tray_id_name":"A00-W1","tray_info_idx":"GFA00",
        "tray_weight":"1000","tray_color":"FFFFFFFF","cols":["F0F0F0FF","000000FF"],
        "nozzle_temp_min":"190","nozzle_temp_max":"230","remain":80})");
    TrayTag t;
    parse(d.as<JsonObjectConst>(), t);
    CHECK(t.present());
    CHECK(strcmp(t.uuid, "00112233445566778899AABBCCDDEEFF") == 0);
    CHECK(strcmp(t.tag_uid, "a1b2c3d400000000") == 0);
    CHECK(strcmp(t.material, "PLA") == 0);
    CHECK(strcmp(t.sub_brand, "PLA Basic") == 0);
    CHECK(strcmp(t.id_name, "A00-W1") == 0);
    CHECK(strcmp(t.info_idx, "GFA00") == 0);
    CHECK(t.weight_g == 1000);
    CHECK(t.color_count == 2 && t.colors[0] == 0xF0F0F0 && t.colors[1] == 0x000000);
    CHECK(t.temp_min == 190 && t.temp_max == 230);
    CHECK(t.remain_pct == 80);

    // Third-party spool: zeros, number instead of text, without cols
    JsonDocument f;
    deserializeJson(f, R"({"id":"2","tag_uid":"0000000000000000","tray_uuid":"00000000000000000000000000000000",
        "tray_type":"PETG","tray_weight":500,"tray_color":"FF0000FF","remain":-1})");
    TrayTag o;
    parse(f.as<JsonObjectConst>(), o);
    CHECK(!o.present());
    CHECK(o.tag_uid[0] == '\0');
    CHECK(o.weight_g == 500);
    CHECK(o.color_count == 1 && o.colors[0] == 0xFF0000);
    CHECK(o.remain_pct == -1);
    // Empty slot, broken values
    JsonDocument e;
    deserializeJson(e, R"({"id":"3","tray_uuid":"XYZ","tag_uid":"12","tray_weight":"abc","cols":["nope"]})");
    TrayTag x;
    parse(e.as<JsonObjectConst>(), x);
    CHECK(!x.present() && x.tag_uid[0] == '\0' && x.weight_g == kUnknown && x.color_count == 0);

    // Subtype from the product line
    char sub[24];
    subtype_of(t, sub, sizeof(sub));
    CHECK(strcmp(sub, "Basic") == 0);
    TrayTag v = t;
    std::strcpy(v.material, "PETG");
    std::strcpy(v.sub_brand, "PETG HF");
    subtype_of(v, sub, sizeof(sub));
    CHECK(strcmp(sub, "HF") == 0);
    std::strcpy(v.sub_brand, "Support for PLA");
    std::strcpy(v.material, "PLA-S");
    subtype_of(v, sub, sizeof(sub));
    CHECK(strcmp(sub, "Support for PLA") == 0);
    std::strcpy(v.material, "PLA");
    std::strcpy(v.sub_brand, "pla");
    subtype_of(v, sub, sizeof(sub));
    CHECK(sub[0] == '\0');

    // New spool from the tag
    Spool s = spool_from(t);
    CHECK(strcmp(s.material, "PLA") == 0 && strcmp(s.subtype, "Basic") == 0);
    CHECK(strcmp(s.brand, "Bambu Lab") == 0);
    CHECK(strcmp(s.slicer_profile, "Bambu PLA Basic") == 0);
    CHECK(strcmp(s.bambu, t.uuid) == 0);
    CHECK(s.label_g == 1000 && s.remaining_g() == 800);   // 80 % according to the printer
    CHECK(s.color_count == 2 && s.nozzle_min_c == 190 && s.nozzle_max_c == 230);
    TrayTag full = t;
    full.remain_pct = 100;
    CHECK(spool_from(full).used_dg == 0);
    full.remain_pct = 0;   // often "unknown"
    CHECK(spool_from(full).used_dg == 0);

    // Matching in the inventory
    Inventory inv;
    Spool linked = spool_from(t);
    CHECK(inv.add(linked, 1) == Result::Ok);
    Match m = match(inv, t);
    CHECK(m.kind == MatchKind::Uuid && m.spool == linked.id);
    Decision dc = decide(inv, t, linked.id);
    CHECK(dc.action == Action::None && dc.spool == linked.id);
    dc = decide(inv, t, 0);
    CHECK(dc.action == Action::Assign && dc.spool == linked.id);
    Spool arch = *inv.find(linked.id);
    arch.archived = true;
    CHECK(inv.update(arch, 2) == Result::Ok);
    CHECK(match(inv, t).kind == MatchKind::None);   // archived ones do not count

    Inventory i2;
    Spool tagged;
    std::strcpy(tagged.material, "PLA");
    std::strcpy(tagged.tag, "a1b2c3d4");
    CHECK(i2.add(tagged, 1) == Result::Ok);
    m = match(i2, t);
    CHECK(m.kind == MatchKind::Tag && m.spool == tagged.id);
    dc = decide(i2, t, 0);
    CHECK(dc.action == Action::LinkAssign && dc.spool == tagged.id);
    Spool shorttag;
    std::strcpy(shorttag.material, "PLA");
    std::strcpy(shorttag.tag, "a1b2");
    Inventory i3;
    CHECK(i3.add(shorttag, 1) == Result::Ok);
    CHECK(match(i3, t).kind == MatchKind::None);     // too short for a reliable comparison

    // Assigned spool without an identifier: link silently only if everything matches
    Inventory i4;
    Spool white;
    std::strcpy(white.material, "PLA");
    std::strcpy(white.brand, "Bambu Lab");
    white.colors[0] = 0xFFFFFF;
    white.color_count = 1;
    CHECK(i4.add(white, 1) == Result::Ok);
    CHECK(decide(i4, t, white.id).action == Action::Link);
    Spool other = white;
    std::strcpy(other.brand, "Sunlu");
    CHECK(!silent_link_ok(t, other));                 // different brand
    other = white;
    other.colors[0] = 0x202020;
    CHECK(!silent_link_ok(t, other));                 // different color
    other = white;
    std::strcpy(other.subtype, "Matte");
    CHECK(!silent_link_ok(t, other));                 // different subtype
    std::strcpy(other.subtype, "basic");
    CHECK(silent_link_ok(t, other));
    other = white;
    std::strcpy(other.material, "PETG");
    CHECK(!silent_link_ok(t, other));
    other = white;
    other.brand[0] = '\0';
    other.color_count = 0;
    CHECK(silent_link_ok(t, other));                  // without brand and color: the material is enough
    std::strcpy(other.bambu, "FFEEDDCCBBAA99887766554433221100");
    CHECK(!silent_link_ok(t, other));                 // already has a different identifier
    CHECK(decide(i4, t, 0).action == Action::Offer);
    TrayTag none;
    CHECK(decide(i4, none, white.id).action == Action::None);

    // Suggestions: same material, without an identifier; preferred ones first, then Bambu, then color
    Inventory i5;
    auto add = [&](const char *mat, const char *brand, uint32_t color, bool with_color = true) {
        Spool p;
        std::strcpy(p.material, mat);
        std::strcpy(p.brand, brand);
        if (with_color) {
            p.colors[0] = color;
            p.color_count = 1;
        }
        CHECK(i5.add(p, 1) == Result::Ok);
        return p.id;
    };
    const uint32_t a_black = add("PLA", "Sunlu", 0x000000);
    const uint32_t a_white = add("PLA", "Sunlu", 0xFFFFFF);
    const uint32_t b_grey = add("PLA", "Bambu Lab", 0x808080);
    const uint32_t b_nocol = add("PLA+", "Bambu Lab", 0, false);
    add("PETG", "Bambu Lab", 0xF0F0F0);
    const uint32_t taken = add("PLA", "Bambu Lab", 0xF0F0F0);
    auto list = candidates(i5, t, a_black, 10, [&](uint32_t id) { return id == taken; });
    CHECK(list.size() == 4);   // not PETG, not the skipped one
    CHECK(list.size() == 4 && list[0] == a_black && list[1] == b_grey && list[2] == b_nocol && list[3] == a_white);
    list = candidates(i5, t, 0, 2, [](uint32_t) { return false; });
    CHECK(list.size() == 2 && list[0] == taken && list[1] == b_grey);
    CHECK(color_distance(0x123456, 0x123456) == 0);
    CHECK(color_distance(0xFF0000, 0x000000) > color_distance(0x100000, 0x000000));
}

static void test_extruder()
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

static void test_ha()
{
    using namespace core::ha;
    Device d;
    d.node = "spulwart_1a2b3c";
    d.base = "spulwart/1a2b3c";
    d.version = "0.13.0";
    d.url = "http://spulwart.local/";
    size_t n = 0;
    const Entity *list = entities(&n);
    CHECK(n >= 10);
    // Identifiers unique, each with a template and names in both languages
    for (size_t i = 0; i < n; i++) {
        CHECK(list[i].value_template[0] != '\0' && list[i].name_de[0] != '\0' && list[i].name_en[0] != '\0');
        for (size_t k = i + 1; k < n; k++) CHECK(strcmp(list[i].object, list[k].object) != 0);
    }
    const Entity &online = list[0];
    CHECK(config_topic("homeassistant", d, online) == "homeassistant/binary_sensor/spulwart_1a2b3c/printer_online/config");
    CHECK(availability_topic(d) == "spulwart/1a2b3c/status");
    JsonDocument doc;
    config_payload(d, online, false, doc.to<JsonObject>());
    CHECK(strcmp(doc["name"] | "", "Drucker verbunden") == 0);
    CHECK(strcmp(doc["unique_id"] | "", "spulwart_1a2b3c_printer_online") == 0);
    CHECK(strcmp(doc["state_topic"] | "", "spulwart/1a2b3c/state") == 0);
    CHECK(strcmp(doc["availability_topic"] | "", "spulwart/1a2b3c/status") == 0);
    CHECK(strcmp(doc["device_class"] | "", "connectivity") == 0);
    CHECK(doc["has_entity_name"] == true);
    CHECK(doc["unit_of_measurement"].isNull());
    CHECK(strcmp(doc["device"]["identifiers"][0] | "", "spulwart_1a2b3c") == 0);
    CHECK(strcmp(doc["device"]["sw_version"] | "", "0.13.0") == 0);
    CHECK(strcmp(doc["device"]["configuration_url"] | "", "http://spulwart.local/") == 0);
    CHECK(strcmp(doc["origin"]["name"] | "", "Spulwart") == 0);
    // English, and attributes through a template
    const Entity *job = nullptr;
    for (size_t i = 0; i < n; i++) if (strcmp(list[i].object, "job_state") == 0) job = &list[i];
    CHECK(job != nullptr);
    if (job != nullptr) {
        JsonDocument j;
        config_payload(d, *job, true, j.to<JsonObject>());
        CHECK(strcmp(j["name"] | "", "Print state") == 0);
        CHECK(strcmp(j["json_attributes_topic"] | "", "spulwart/1a2b3c/state") == 0);
        CHECK(!j["json_attributes_template"].isNull());
        CHECK(config_topic("ha", d, *job) == "ha/sensor/spulwart_1a2b3c/job_state/config");
    }
    // Slot entity
    char obj[16], topic[16];
    Entity se = slot_entity(0x0103, "AMS B4", obj, sizeof(obj), topic, sizeof(topic));
    CHECK(strcmp(obj, "slot_0103") == 0 && strcmp(topic, "slot/0103") == 0);
    CHECK(state_topic(d, se) == "spulwart/1a2b3c/slot/0103");
    JsonDocument sd;
    config_payload(d, se, false, sd.to<JsonObject>());
    CHECK(strcmp(sd["name"] | "", "AMS B4") == 0);
    CHECK(strcmp(sd["unit_of_measurement"] | "", "g") == 0);
    CHECK(strcmp(sd["json_attributes_topic"] | "", "spulwart/1a2b3c/slot/0103") == 0);
    CHECK(sd["json_attributes_template"].isNull());
    CHECK(strcmp(sd["unique_id"] | "", "spulwart_1a2b3c_slot_0103") == 0);
    // Further printer: its own identifiers and its own topic, name in front
    CHECK(printer_entity_count() < n);
    static PrinterEntity pe;   // points into itself
    for (size_t i = 0; i < printer_entity_count(); i++) {
        printer_entity(i, 1, "Werkstatt", pe);
        CHECK(strcmp(pe.entity.topic, "printer/2") == 0);
        CHECK(strncmp(pe.entity.object, "p2_", 3) == 0 && strcmp(pe.entity.object + 3, list[i].object) == 0);
        CHECK(strstr(pe.entity.value_template, ".printer.") != nullptr || strstr(pe.entity.value_template, ".active.") != nullptr);
    }
    printer_entity(1, 1, "Werkstatt", pe);
    JsonDocument pd;
    config_payload(d, pe.entity, false, pd.to<JsonObject>());
    CHECK(strcmp(pd["name"] | "", "Werkstatt: Druckzustand") == 0);
    CHECK(strcmp(pd["state_topic"] | "", "spulwart/1a2b3c/printer/2") == 0);
    CHECK(strcmp(pd["unique_id"] | "", "spulwart_1a2b3c_p2_job_state") == 0);
    for (size_t i = printer_entity_count(); i < n; i++) {   // the rest has nothing to do with the printer
        CHECK(strstr(list[i].value_template, ".printer.") == nullptr && strstr(list[i].value_template, ".active.") == nullptr);
    }
    // Checks
    CHECK(valid_prefix("homeassistant") && valid_prefix("ha/test-1"));
    CHECK(!valid_prefix("") && !valid_prefix("/ha") && !valid_prefix("ha/") && !valid_prefix("h a") && !valid_prefix("ha#"));
    CHECK(!valid_prefix("abcdefghijklmnopqrstuvwxyz012345"));   // 32 characters
    CHECK(valid_id("1a2b3c") && !valid_id("1A2B3C") && !valid_id("1a2b3") && !valid_id("1a2b3g"));
}

static bool near(float a, float b) { return a > b - 0.001f && a < b + 0.001f; }

static void test_gcode_layers()
{
    using core::gcode::Layers;
    // Two filaments, structured as in Bambu Studio (made-up values).
    const char *g =
        "; HEADER_BLOCK_START\n"
        "; total layer number: 3\n"
        "; HEADER_BLOCK_END\n"
        "M83\n"
        "M620 S0A\nT0\nM621 S0A\n"
        "G1 E5 F300 ; Startlinie\n"
        "; CHANGE_LAYER\n"
        "M73 L1\n"
        "G1 X1 Y1 E10\n"
        "G1 E-0.8 F1800\n"
        "; CHANGE_LAYER\n"
        "M73 L2\n"
        "G1 E.8\n"
        "G1 X2 Y2 E20\n"
        "M620 S1A\nT1\nM621 S1A\n"
        "G1 E30\n"
        "; CHANGE_LAYER\n"
        "M73 L3\n"
        "G1 E40\n"
        "T1000\n"
        "G1 E1\n"
        "T0\n"
        "G1 E4";   // last line without a line ending
    const int ids[] = {1, 2};
    static Layers a, b;   // tables in static memory, not on the stack
    a.reset(ids, 2);
    a.feed(g, strlen(g));
    a.finish();
    b.reset(ids, 2);
    for (size_t i = 0; i < strlen(g); i++) b.feed(g + i, 1);   // piece by piece
    b.finish();
    for (const Layers *l : {&a, &b}) {
        CHECK(l->usable());
        CHECK(l->uses_m73());
        CHECK(l->layer_count() == 3);
        CHECK(l->stats().header_layers == 3);
        CHECK(l->stats().tool_changes == 3);
        CHECK(l->stats().special_tools == 1);
        CHECK(l->column_of(1) == 0 && l->column_of(2) == 1 && l->column_of(3) == -1);
        CHECK(near(l->total_mm(0), 39.0f));
        CHECK(near(l->total_mm(1), 71.0f));
        CHECK(near(l->done_mm(0, 0), 5.0f));
        CHECK(near(l->done_mm(0, 1), 14.2f));
        CHECK(near(l->done_mm(0, 2), 35.0f));
        CHECK(near(l->done_mm(1, 1), 0.0f));
        CHECK(near(l->done_mm(1, 9), 71.0f));   // beyond the last layer: everything
        CHECK(near(l->fraction(0, 2), (14.2f + 35.0f) / 2 / 39.0f));
        CHECK(near(l->fraction(1, 3), (30.0f + 71.0f) / 2 / 71.0f));
        CHECK(near(l->fraction(1, 1), 0.0f));
        CHECK(near(l->fraction(0, 7), 1.0f));
        CHECK(l->fraction(0, 0) < 0);            // before the first layer: unknown
        CHECK(l->fraction(5, 2) < 0);
    }
    // Share of a spool: by layers, otherwise by progress
    {
        using core::gcode::share;
        bool exact = false;
        const float two = a.fraction(0, 2);
        CHECK(near(share(&a, 0, {.to_layer = 2, .to_percent = 90, .counts_layers = true}, &exact), two) && exact);
        // 43 % before the first layer: nothing printed yet, with and without the table
        CHECK(share(&a, 0, {.to_layer = 0, .to_percent = 43, .counts_layers = true}, &exact) == 0 && exact);
        CHECK(share(nullptr, 0, {.to_layer = 0, .to_percent = 43, .counts_layers = true}, &exact) == 0);
        // G-code without layers stays at 0 of 0, layer not known (yet), no table: progress
        CHECK(near(share(&a, 0, {.to_layer = 0, .to_percent = 43}, &exact), 0.43f) && !exact);
        CHECK(near(share(&a, 0, {.to_layer = -1, .to_percent = 43, .counts_layers = true}, &exact), 0.43f) && !exact);
        CHECK(near(share(nullptr, 0, {.to_layer = 2, .to_percent = 43, .counts_layers = true}, &exact), 0.43f) && !exact);
        // Finished: everything, whatever the layer says
        for (int layer : {-1, 0, 3}) {
            CHECK(near(share(&a, 0, {.to_layer = layer, .to_percent = 100, .finished = true, .counts_layers = true}, &exact), 1.0f) && exact);
        }
        // Refill at layer 2: both parts together are the whole
        const float first = share(&a, 0, {.to_layer = 2, .to_percent = 50, .handed_over = true, .finished = true, .counts_layers = true}, &exact);
        const float second = share(&a, 0, {.from_layer = 2, .from_percent = 50, .to_layer = 3, .to_percent = 100, .finished = true, .counts_layers = true}, &exact);
        CHECK(near(first, two) && near(first + second, 1.0f));
        CHECK(near(share(nullptr, 0, {.from_layer = 2, .from_percent = 50, .to_layer = 3, .to_percent = 80, .counts_layers = true}, &exact), 0.3f) && !exact);
        CHECK(share(&a, 0, {.from_layer = 3, .from_percent = 50, .to_layer = 2, .to_percent = 40, .counts_layers = true}, &exact) == 0);
    }
    // CRC over several pieces equals the CRC over the whole (G-code arrives in pieces)
    {
        const uint8_t *d = reinterpret_cast<const uint8_t *>("123456789");
        CHECK(core::zip::crc32(d + 4, 5, core::zip::crc32(d, 4)) == 0xCBF43926u);
    }
    // Layer comments only (no M73 L), Windows line endings, long line
    {
        std::string long_line(300, 'x');
        std::string t = ";" + long_line + "\r\nT0\r\nG1 E2\r\n;LAYER_CHANGE\r\nG1 X1 E3\r\n;LAYER_CHANGE\r\nG1 E5\r\n";
        static Layers c;
        const int one[] = {1};
        c.reset(one, 1);
        c.feed(t.data(), t.size());
        c.finish();
        CHECK(c.usable());
        CHECK(!c.uses_m73());
        CHECK(c.layer_count() == 2);
        CHECK(near(c.total_mm(0), 10.0f));
        CHECK(near(c.done_mm(0, 1), 5.0f));
        CHECK(c.stats().lines == 7);
    }
    // Absolute extrusion with G92
    {
        const char *t = "M82\nG92 E0\nM73 L1\nG1 E5\nG1 X3 E8\nG92 E0\nM73 L2\nG1 E2\nG92\nG1 E1\n";
        static Layers c;
        const int one[] = {1};
        c.reset(one, 1);
        c.feed(t, strlen(t));
        c.finish();
        CHECK(c.stats().absolute_e);
        CHECK(near(c.total_mm(0), 11.0f));
        CHECK(near(c.done_mm(0, 1), 8.0f));
    }
    // Filament that is not on the plate; before the first T the first filament counts
    {
        const char *t = "M73 L1\nG1 E3\nT5\nG1 E7\nT2\nG1 E1\n";
        static Layers c;
        const int ids3[] = {3, 0, 3, -1};   // 0, negative and duplicate ones are skipped
        c.reset(ids3, 4);
        CHECK(c.columns() == 1);
        c.feed(t, strlen(t));
        c.finish();
        CHECK(near(c.total_mm(0), 4.0f));
        CHECK(near(c.stats().other_mm, 7.0f));
    }
    // Layers going backwards (printing object by object) and overflow: unusable
    {
        const char *t = "M73 L1\nG1 E1\nM73 L2\nG1 E1\nM73 L1\nG1 E1\n";
        static Layers c;
        const int one[] = {1};
        c.reset(one, 1);
        c.feed(t, strlen(t));
        c.finish();
        CHECK(!c.usable());
        CHECK(c.fraction(0, 1) < 0);
        const char *o = "M73 L1\nG1 E1\nM73 L50000\nG1 E1\n";
        c.reset(one, 1);
        c.feed(o, strlen(o));
        c.finish();
        CHECK(!c.usable());
        // Without layers: unusable, the total is still there
        const char *n = "G1 E4\nG10\nG1E9\nM73 P50 R3\n";
        c.reset(one, 1);
        c.feed(n, strlen(n));
        c.finish();
        CHECK(!c.usable());
        CHECK(near(c.total_mm(0), 4.0f));
    }
}

static void test_pick()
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

static void test_file_scan()
{
    const std::string list =
        "drwxrwxrwx   1 root     root        4096 Dec 22 09:00 cache\r\n"
        "-rw-rw-rw-   1 root     root     1234567 Dec 21 18:01 Teil A.gcode.3mf\r\n"
        "-rw-rw-rw-   1 root     root     7654321 Dec 22 11:20 Teil B (hoch).gcode.3mf\r\n"
        "-rw-rw-rw-   1 root     root         100 Dec 22 11:30 notiz.txt\r\n"
        "-rw-rw-rw-   1 root     root         200 Mar  3  2025 alt.3MF\r\n"
        "kaputte Zeile\r\n-rw\r\n"
        "-rw-rw-rw-   1 root     root         300 Dec 22 11:40 abgeschn";
    auto f = core::ftp::parse_3mf(list.data(), list.size(), 2026, 12);
    CHECK(f.size() == 3);
    CHECK(f[0].name == "Teil B (hoch).gcode.3mf" && f[0].size == 7654321);
    CHECK(f[1].name == "Teil A.gcode.3mf" && f[2].name == "alt.3MF");
    // January: December without a year is the previous year.
    const std::string jan = "-rw-r--r-- 1 u g 1 Dec 30 10:00 a.3mf\n-rw-r--r-- 1 u g 1 Jan  2 10:00 b.3mf\n";
    f = core::ftp::parse_3mf(jan.data(), jan.size(), 2027, 1);
    CHECK(f.size() == 2 && f[0].name == "b.3mf");
    CHECK(core::ftp::parse_3mf("", 0, 0, 0).empty());

    core::slice::Plate p;
    p.count = 3;
    p.filaments[0].id = 1;                      // in the project, not used on the plate
    p.filaments[1].id = 2;
    p.filaments[1].used_g = 65.1f;
    p.filaments[2].id = 4;
    const uint16_t no = core::job::kNoSlot;
    const uint16_t only2[] = {no, 3}, only1[] = {3, no}, both[] = {1, 3}, none[] = {no, no};
    CHECK(core::slice::same_filaments(p, only2, 2, no));
    CHECK(!core::slice::same_filaments(p, only1, 2, no));
    CHECK(!core::slice::same_filaments(p, both, 2, no));
    CHECK(!core::slice::same_filaments(p, none, 2, no));
    CHECK(!core::slice::same_filaments(core::slice::Plate{}, none, 2, no));

    std::string t;
    const std::string model = "<?xml version=\"1.0\"?>\n<model unit=\"millimeter\">\n <metadata name=\"Application\">Slicer</metadata>\n"
                              " <metadata name=\"Description\">Title</metadata>\n <metadata name=\"Title\">Halter &amp; Fuß &lt;v2&gt; &x</metadata>\n <resources>";
    CHECK(core::slice::model_title(model.data(), model.size(), t) && t == "Halter & Fuß <v2> &x");
    CHECK(!core::slice::model_title(model.data(), model.find("Halter") + 8, t));   // truncated
    const std::string empty = "<model><metadata name=\"Title\"></metadata><metadata name=\"Title\"/><resources/></model>";
    CHECK(!core::slice::model_title(empty.data(), empty.size(), t) && t.empty());

    const std::string head = "; HEADER_BLOCK_START\n; Slicer\n; total layer number: 995\n; x\n";
    CHECK(core::gcode::header_layers(head.data(), head.size()) == 995);
    CHECK(core::gcode::header_layers(head.data(), head.find("995") + 2) == 0);   // truncated
    CHECK(core::gcode::header_layers("G1 X1\n", 6) == 0);
}

void test_job_title()
{
    const auto title = [](const char *file, size_t cap = 64) {
        char out[64];
        core::job::file_title(file, out, cap);
        return std::string(out);
    };
    CHECK(title("Halter rechts.gcode.3mf") == "Halter rechts" && title("Halter.3mf") == "Halter" && title("plate_1.gcode") == "plate_1");
    CHECK(title("") == "" && title("Halter") == "Halter" && title(".3mf") == ".3mf" && title("a.3mf.gcode.3mf") == "a.3mf");
    CHECK(title("Halter rechts.gcode.3mf", 7) == "Halter");
    // A print without a name keeps the title from its file until the printer is idle.
    CHECK(core::job::name_counts("Halter", "RUNNING") && core::job::name_counts("", "IDLE"));
    CHECK(!core::job::name_counts("", "RUNNING") && !core::job::name_counts("", "FAILED") && !core::job::name_counts("", "FINISH"));
}

void test_search_retry()
{
    constexpr int64_t s1 = 1'000'000;
    core::job::SearchRetry r;
    int64_t t = 5 * s1;
    CHECK(!r.due(t, false));
    // If it is still missing: search after 1, 3, 10 and 30 min, then no more.
    for (int wait : {60, 180, 600, 1800}) {
        CHECK(!r.due(t, true));
        CHECK(!r.due(t + (wait - 1) * s1, true));
        t += wait * s1;
        CHECK(r.due(t, true));
        CHECK(!r.due(t + s1, false));   // search in progress (Pending)
        t += 5 * s1;
    }
    CHECK(!r.due(t, true));
    CHECK(!r.due(t + 100000 * s1, true));
    // New job: start over. Found in the meantime: no further search.
    r.reset();
    CHECK(!r.due(t, true));
    CHECK(!r.due(t + 10 * s1, false));
    CHECK(!r.due(t + 100 * s1, false));
}

void test_filament()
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

// Table as measured on the H2C, with made-up names.
void test_empty_weight()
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

void test_cali()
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

static void test_slot()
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
static void test_staging_two()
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

static void test_staging()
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

static void test_jobctl()
{
    using namespace core::jobctl;
    Action a = Action::Stop;
    CHECK(parse("pause", a) && a == Action::Pause);
    CHECK(parse("resume", a) && a == Action::Resume);
    CHECK(parse("stop", a) && a == Action::Stop);
    CHECK(!parse("", a) && !parse(nullptr, a) && !parse("STOP", a) && !parse("stop ", a));
    CHECK(allowed(Action::Pause, "RUNNING") && !allowed(Action::Pause, "PAUSE") && !allowed(Action::Pause, "PREPARE"));
    CHECK(allowed(Action::Resume, "PAUSE") && !allowed(Action::Resume, "RUNNING"));
    for (const char *s : {"RUNNING", "PAUSE", "PREPARE", "SLICING"}) CHECK(allowed(Action::Stop, s));
    for (const char *s : {"IDLE", "FINISH", "FAILED", ""}) {
        for (Action x : {Action::Pause, Action::Resume, Action::Stop}) CHECK(!allowed(x, s));
        CHECK(!progressing(s));
    }
    CHECK(!progressing("PAUSE") && progressing("RUNNING"));
    CHECK(finish_at(1000000, 10, 0) == 1000600);
    CHECK(finish_at(1000059, 9, 1000600) == 1000600);    // counted down one minute, value stays
    CHECK(finish_at(1000059, 10, 1000600) == 1000600);
    CHECK(finish_at(1000059, 13, 1000600) == 1000839);   // the printer recalculates
    CHECK(finish_at(1000000, -1, 1000600) == 0 && finish_at(0, 5, 0) == 0);
}

void test_access()
{
    using namespace core::access;
    CHECK(need_for("/api/spools", false) == Need::Read);
    CHECK(need_for("/api/spools?x=1", false) == Need::Read);
    CHECK(need_for("/api/spools", true) == Need::Never);          // the method counts
    CHECK(need_for("/api/spool/save", true) == Need::Write);
    CHECK(need_for("/api/spools/", false) == Need::Never);
    CHECK(need_for("/API/spools", false) == Need::Never);
    CHECK(need_for("", false) == Need::Never);
    // Never with a key: credentials, settings, backup, update, SD card, job control.
    for (const char *p : {"/api/config", "/api/ota", "/api/backup/export", "/api/backup/import", "/api/keys", "/api/keys/delete",
                          "/api/https", "/api/update", "/api/update/install", "/api/update/source", "/api/reboot", "/api/login",
                          "/api/session/control", "/api/printer/slicer", "/api/printer/control", "/api/printer/ams-filament",
                          "/api/printer/trust-reset", "/api/nfc/bambu-key", "/api/ha", "/api/sd/list", "/api/sd/file", "/api/store",
                          "/api/diag", "/api/log", "/api/spools/import"}) {
        CHECK(!allowed(p, false, true));
        CHECK(!allowed(p, true, true));
    }
    CHECK(allowed("/api/status", false, false));
    CHECK(!allowed("/api/spool/save", true, false));
    CHECK(allowed("/api/spool/save", true, true));
    size_t n = 0;
    const Route *r = routes(n);
    for (size_t i = 0; i < n; i++) {   // read = GET, write = POST
        CHECK(r[i].post == (r[i].need == Need::Write));
    }

    const std::string tok = "swk_00112233445566778899aabbccddeeff";
    CHECK(bearer("Bearer " + tok) == tok);
    CHECK(bearer("bearer  " + tok + " ") == tok);
    CHECK(bearer(tok).empty());
    CHECK(bearer("Basic " + tok).empty());
    CHECK(bearer("Bearer " + tok + "0").empty());
    CHECK(bearer("Bearer SWK_00112233445566778899aabbccddeeff").empty());
    CHECK(bearer("Bearer").empty());
    {
        // Wrong passwords: the pause belongs to the sender. Nobody else on the network can keep the owner out.
        LoginGuard g;
        int64_t ms = 1000000;
        const uint32_t owner = 7, other = 9;
        CHECK(!g.blocked(owner, ms) && !g.blocked(other, ms));
        g.failed(other, ms);
        CHECK(g.blocked(other, ms + 1999) && !g.blocked(other, ms + 2000) && !g.blocked(owner, ms));
        g.failed(other, ms += 2000);
        g.failed(other, ms += 4000);
        CHECK(g.blocked(other, ms + 7999) && !g.blocked(other, ms + 8000) && !g.blocked(owner, ms));
        for (int i = 0; i < 6; i++) g.failed(other, ms += 61000);      // one a minute, for ever
        CHECK(g.blocked(other, ms + 59999) && !g.blocked(other, ms + 60000));
        CHECK(g.blocked(owner, ms + 3999) && !g.blocked(owner, ms + 4000));   // only the short pause for everyone
        g.passed(owner);                                               // the owner signs in: the count starts anew
        g.failed(other, ms += 61000);
        CHECK(!g.blocked(owner, ms) && g.blocked(other, ms + 59999));
        g.passed(other);
        CHECK(!g.blocked(other, ms));
        g.failed(other, ms);                                           // forgotten after a quiet quarter of an hour
        g.failed(other, ms += 3000);
        g.failed(other, ms += LoginGuard::kForgetMs + 1);
        CHECK(!g.blocked(other, ms + 2000));
        // A sender that changes its address with every attempt: the short pause for everyone limits it.
        LoginGuard many;
        ms = 5000000;
        for (uint32_t who = 100; who < 130; who++) {
            many.failed(who, ms);
            ms += LoginGuard::kAllWaitS * 1000;
        }
        CHECK(many.blocked(1000, ms - 1) && !many.blocked(1000, ms));
        many.failed(1000, ms);
        CHECK(many.blocked(2000, ms + 3999) && !many.blocked(2000, ms + 4000));
        LoginGuard none;                                               // no address known: one shared place
        none.failed(0, 0);
        CHECK(none.blocked(0, 1999) && none.blocked(1, 1999) && !none.blocked(2, 1999) && !none.blocked(0, 2000));
    }
    CHECK(valid_name("Hausautomation"));
    CHECK(!valid_name(""));
    CHECK(!valid_name(" x"));
    CHECK(!valid_name("a\nb"));
    CHECK(!valid_name(std::string(25, 'a')));
}

// Drying per spool: heating in the AMS, dry air, storage format.
void test_care()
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
    {   // empty slots, another spool in between
        cc::Heat h;
        int64_t t = 0;
        int n = 0;
        for (int left = 359; left >= 0; left--) n += h.feed(look(left, {0, left > 180 ? 8u : 9u, 0}), t += 60, out);
        CHECK(n == 0);
    }
}

void test_update()
{
    using namespace core::update;
    CHECK(valid_version("0.28.0"));
    for (const char *v : {"", "1", "1.2", "1.2.3.4", "1.2.x", "v1.2.3", "1..3", "123456.0.0", "1.2.3 "}) CHECK(!valid_version(v));
    CHECK(compare("0.9.0", "0.10.0") < 0);
    CHECK(compare("1.0.0", "0.99.99") > 0);
    CHECK(compare("0.28.0", "0.28.0") == 0);
    CHECK(compare("abc", "0.0.1") < 0);
    CHECK(compare("0.0.1", "abc") > 0);
    CHECK(compare("abc", "def") == 0);

    const std::string sha(64, 'a');
    auto json = [&](const std::string &ver, const std::string &size, const std::string &hash, const std::string &rest) {
        return "{\"version\":\"" + ver + "\",\"url\":\"spulwart.bin\",\"size\":" + size + ",\"sha256\":\"" + hash + "\"" + rest + "}";
    };
    Manifest m;
    CHECK(parse(json("1.2.3", "2000", sha, ",\"signature\":\"QUJD\",\"notes\":\"Neu\\nDazu\""), 4000, m));
    CHECK(m.version == "1.2.3" && m.size == 2000 && m.url == "spulwart.bin" && m.notes == "Neu\nDazu");
    // Same text as in tools/release.py (selftest)
    CHECK(signed_text(m) == "spulwart-update-1\n1.2.3\n2000\n" + sha + "\nNeu\nDazu");
    CHECK(!parse(json("1.2.3", "5000", sha, ",\"signature\":\"QUJD\""), 4000, m));     // larger than the partition
    CHECK(!parse(json("1.2.3", "0", sha, ",\"signature\":\"QUJD\""), 4000, m));
    CHECK(!parse(json("1.2.3", "-5", sha, ",\"signature\":\"QUJD\""), 4000, m));
    CHECK(!parse(json("1.2.3", "2000", sha, ""), 4000, m));                             // without a signature
    CHECK(!parse(json("1.2", "2000", sha, ",\"signature\":\"QUJD\""), 4000, m));
    CHECK(!parse(json("1.2.3", "2000", std::string(64, 'A'), ",\"signature\":\"QUJD\""), 4000, m));
    CHECK(!parse(json("1.2.3", "2000", sha, ",\"signature\":\"QUJD\",\"notes\":\"a\\u0007\""), 4000, m));
    CHECK(!parse("[]", 4000, m));
    CHECK(!parse("", 4000, m));
    CHECK(m.version == "1.2.3");   // unchanged on errors

    CHECK(valid_url("https://example.com/a/update.json"));
    CHECK(valid_url("https://example.com:8443/x"));
    CHECK(!valid_url("http://example.com/update.json"));
    CHECK(!valid_url("https://"));
    CHECK(!valid_url("https:///x"));
    CHECK(!valid_url("https://user:pw@example.com/x"));
    CHECK(!valid_url("https://example.com/a b"));
    CHECK(!valid_url("https://example.com/" + std::string(200, 'a')));
    const std::string base = "https://example.com/r/update.json?x=/y";
    CHECK(resolve(base, "spulwart.bin") == "https://example.com/r/spulwart.bin");
    CHECK(resolve("https://example.com", "a.bin") == "https://example.com/a.bin");
    CHECK(resolve(base, "https://cdn.example.com/a.bin") == "https://cdn.example.com/a.bin");
    CHECK(resolve(base, "http://example.com/a.bin").empty());
    CHECK(resolve(base, "../a.bin").empty());
    CHECK(resolve(base, "/a.bin").empty());
    CHECK(resolve(base, "").empty());
}

static void test_roam()
{
    core::Roam r;
    uint32_t t = 0;
    int scans = 0;
    for (int i = 0; i < 1000; i++, t += 5) scans += r.sample(-60, t);
    CHECK(scans == 0);                       // good signal: never search
    CHECK(!r.sample(-80, t));                // has only just become weak
    CHECK(!r.sample(-80, t + 25));
    CHECK(!r.sample(-70, t + 28));           // briefly good again: start over
    CHECK(!r.sample(-80, t + 35));
    CHECK(!r.sample(0, t + 40));             // disconnected does not count
    CHECK(!r.sample(-80, t + 45));
    CHECK(r.sample(-80, t + 75));
    CHECK(!r.sample(-80, t + 80));           // in vain: 5 min pause, then 10, 20, …
    CHECK(!r.sample(-80, t + 370));
    CHECK(r.sample(-80, t + 375));
    CHECK(!r.sample(-80, t + 970));
    CHECK(r.sample(-80, t + 975));
    uint32_t last = t + 975;
    for (uint32_t x = last + 5, end = last + 40000; x < end; x += 5) {
        if (!r.sample(-80, x)) continue;
        CHECK(x - last <= core::Roam::kMaxWaitS);
        last = x;
    }
    CHECK(!r.sample(-60, last + 5));         // good again: the wait time starts over at 5 min
    CHECK(core::Roam::worth(-80, -50));
    CHECK(core::Roam::worth(-80, -72));
    CHECK(!core::Roam::worth(-80, -73));     // no clear gain
    CHECK(!core::Roam::worth(-80, -85));
    CHECK(!core::Roam::worth(-80, 0));       // none found
}

// Developer Mode: the printer itself says whether it accepts commands without a signature.
void test_signing()
{
    using namespace core::signing;
    // Public example values: H2D and H2C, each with and without Developer Mode.
    CHECK(from_fun("3EC1AFFF9CFF") == Need::Signed && from_fun("3EC18FFF9CFF") == Need::Open);
    CHECK(from_fun("14027FF1AFFF9CB7") == Need::Signed && from_fun("14027FF18FFF9CB7") == Need::Open);
    CHECK(from_fun("0x20000000") == Need::Signed && from_fun("dfffffff") == Need::Open);
    CHECK(from_fun("1234567890A000000000") == Need::Open && from_fun("F000000000000020000000") == Need::Signed);   // longer than 64 bits
    // Nothing usable: never interpret it as "without a signature".
    CHECK(from_fun(nullptr) == Need::Unknown && from_fun("") == Need::Unknown && from_fun("0x") == Need::Unknown);
    CHECK(from_fun("8FFF 9CFF") == Need::Unknown && from_fun("-1") == Need::Unknown);
    CHECK(from_flag3(15) == Need::Open && from_flag3(0x10010) == Need::Signed && from_flag3(0x10000) == Need::Open);
    CHECK(from_flag3(-1) == Need::Unknown);
    CHECK(strcmp(name(Need::Unknown), "unknown") == 0 && strcmp(name(Need::Signed), "signed") == 0 && strcmp(name(Need::Open), "open") == 0);

    const int64_t on = 0x10010, off = 0x10000;
    Tracker t;
    CHECK(t.need() == Need::Unknown && !t.feed(nullptr, nullptr) && t.need() == Need::Unknown);
    CHECK(t.feed("3EC1AFFF9CFF", nullptr) && t.need() == Need::Signed);
    CHECK(!t.feed(nullptr, nullptr) && t.need() == Need::Signed);      // fields missing: remains valid
    CHECK(!t.feed(nullptr, &off) && t.need() == Need::Signed);         // "fun" has been reported and takes precedence
    CHECK(t.feed("3EC18FFF9CFF", &on) && t.need() == Need::Open);
    CHECK(!t.feed("3EC18FFF9CFF", nullptr) && t.need() == Need::Open);
    // Rejected because the signature is missing: valid until the next statement.
    CHECK(t.rejected() && t.need() == Need::Signed && !t.rejected());
    CHECK(t.feed("3EC18FFF9CFF", nullptr) && t.need() == Need::Open);
    t.reset();
    CHECK(t.need() == Need::Unknown);
    // Firmware with an empty "fun": then flag3 counts, in both directions.
    CHECK(t.feed("", &on) && t.need() == Need::Signed);
    CHECK(t.feed("", &off) && t.need() == Need::Open);
    CHECK(!t.feed("", nullptr) && t.need() == Need::Open);
    CHECK(t.feed(nullptr, &on) && t.need() == Need::Signed);
}

// Switched on a moment ago, the printer does not know the certificate: which commands are sent once more?
void test_repeat()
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

// Drying in the AMS: model, suggestion by material, limits, obstacles.
void test_dry()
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
void test_autodry()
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
void test_night()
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

// Console log in memory: lines in pieces, colour codes, numbering, overflow.
void test_logring()
{
    using core::logring::Ring;
    std::vector<char> mem(600);
    Ring r(mem.data(), mem.size());
    std::string out;
    CHECK(r.read(0, out, 100) == 0 && out.empty());
    const char *a = "\x1b[0;32mI (12) net: up";
    r.write(a, strlen(a));
    CHECK(r.next() == 0);                                   // not complete yet
    const char *b = "\x1b[0m\r\n\nW (13) x: a\tb\n";
    r.write(b, strlen(b));
    CHECK(r.next() == 2 && r.first() == 0);                 // the empty line is not stored
    CHECK(r.read(0, out, 1000) == 2 && out == "I (12) net: up\nW (13) x: a b\n");
    out.clear();
    CHECK(r.read(1, out, 1000) == 2 && out == "W (13) x: a b\n");
    out.clear();
    CHECK(r.read(0, out, 5) == 1 && out == "I (12) net: up\n");   // at least one line
    CHECK(r.read(2, out, 1000) == 2 && r.read(99, out, 1000) == 2);
    const std::string big(400, 'x');
    r.write((big + "\n").c_str(), 401);                    // cut to kMaxLine
    out.clear();
    CHECK(r.read(2, out, 1000) == 3 && out.size() == core::logring::kMaxLine + 1);
    for (int i = 0; i < 200; i++) {                         // wraps around many times
        const std::string line = "line " + std::to_string(i) + "\n";
        r.write(line.c_str(), line.size());
    }
    CHECK(r.next() == 203 && r.first() > 3 && r.first() < 203);
    out.clear();
    CHECK(r.read(0, out, 100000) == 203);                   // older lines are skipped
    CHECK(out.rfind("line " + std::to_string(r.first() - 3) + "\n", 0) == 0);
    CHECK(out.size() <= mem.size() && out.substr(out.size() - 9) == "line 199\n");
    out.clear();
    uint32_t n = r.first(), lines = 0;
    while (n < r.next()) {                                  // in portions
        const size_t before = out.size();
        n = r.read(n, out, 40);
        CHECK(out.size() - before <= 40);
        lines++;
    }
    std::string all;
    r.read(0, all, 100000);
    CHECK(out == all && lines > 5);
    std::vector<char> tiny(100);
    Ring t(tiny.data(), tiny.size());
    t.write("a\n", 2);
    CHECK(t.next() == 0);                                   // too small: stays empty
}

// Automatic refill: which change of the active slot is a refill?
void test_refill()
{
    using namespace core::refill;
    const auto c = [](uint16_t slot, const char *material, uint32_t rgb) {
        Content x;
        x.slot = slot;
        x.rgb = rgb;
        snprintf(x.material, sizeof(x.material), "%s", material);
        return x;
    };
    int unit = -1, tray = -1;
    CHECK(runout({0x07002000, 0x00030001}, &unit, &tray) && unit == 0 && tray == 0);
    CHECK(runout({0x07012300, 0x00030002}, &unit, &tray) && unit == 1 && tray == 3);
    CHECK(runout({0x18002000, 0x00030001}, &unit, &tray) && unit == 128 && tray == 0);
    CHECK(!runout({0x07002000, 0x00020001}, &unit, &tray));    // another AMS message
    CHECK(!runout({0x03002000, 0x00030001}, &unit, &tray));    // not an AMS
    CHECK(!runout({0x07000000, 0x00030001}, &unit, &tray));    // no slot named
    CHECK(same_filament(c(1, "PLA", 0xFF0000), c(2, "pla", 0xFF0000)));
    CHECK(!same_filament(c(1, "PLA", 0xFF0000), c(2, "PETG", 0xFF0000)) && !same_filament(c(1, "PLA", 1), c(2, "PLA", 2)));
    CHECK(!same_filament(c(1, "", 5), c(2, "", 5)));           // unknown content is never "the same"

    // One colour: slot 0x0000 runs empty, 0x0100 (not in the job) takes over.
    Content one[] = {c(0x0000, "PLA", 0xFFFFFF)};
    Detector d;
    CHECK(d.active(one, 1, one[0]).line == -1 && d.last() == 0x0000);
    CHECK(d.active(one, 1, one[0]).line == -1);                 // no change
    Found f = d.active(one, 1, c(0x0100, "PLA", 0xFFFFFF));
    CHECK(f.line == 0 && !f.runout);                            // without the message: likely
    CHECK(d.active(one, 1, c(0x0100, "PLA", 0xFFFFFF)).line == -1);
    d.reset();
    d.active(one, 1, one[0]);
    d.ran_out(0x0000);
    CHECK(d.is_out(0x0000) && !d.is_out(0x0100));
    f = d.active(one, 1, c(0x0100, "PLA", 0xFFFFFF));
    CHECK(f.line == 0 && f.runout && !d.is_out(0x0000));        // with the message: certain, used up once
    // Another material or colour in the foreign slot: not a refill.
    d.reset();
    d.active(one, 1, one[0]);
    CHECK(d.active(one, 1, c(0x0100, "PETG", 0xFFFFFF)).line == -1);
    d.reset();
    d.active(one, 1, one[0]);
    CHECK(d.active(one, 1, c(0x0100, "PLA", 0x000000)).line == -1);

    // Two colours: changing between the job's slots is never a refill.
    Content two[] = {c(0x0000, "PLA", 0xFFFFFF), c(0x0001, "PLA", 0x000000)};
    d.reset();
    CHECK(d.active(two, 2, two[0]).line == -1 && d.active(two, 2, two[1]).line == -1 && d.active(two, 2, two[0]).line == -1);
    // White is replaced while black was the last one printed: the only matching filament.
    d.active(two, 2, two[1]);
    f = d.active(two, 2, c(0x0102, "PLA", 0xFFFFFF));
    CHECK(f.line == 0 && !f.runout);
    // The same filament twice in the job: the one that fed the extruder before is meant, otherwise nobody knows.
    Content twice[] = {c(0x0000, "PLA", 0xFFFFFF), c(0x0001, "PLA", 0xFFFFFF), c(0x0002, "PLA", 0x00FF00)};
    d.reset();
    d.active(twice, 3, twice[1]);
    CHECK(d.active(twice, 3, c(0x0103, "PLA", 0xFFFFFF)).line == 1);
    d.reset();
    d.active(twice, 3, twice[2]);
    CHECK(d.active(twice, 3, c(0x0103, "PLA", 0xFFFFFF)).line == -1);
    d.reset();
    d.active(twice, 3, twice[2]);
    d.ran_out(0x0000);
    f = d.active(twice, 3, c(0x0103, "PLA", 0xFFFFFF));
    CHECK(f.line == 0 && f.runout);                             // the message settles it
    // The refill spool is a slot of the job itself: only with the message.
    d.reset();
    d.active(twice, 3, twice[0]);
    CHECK(d.active(twice, 3, twice[1]).line == -1);
    d.reset();
    d.active(twice, 3, twice[0]);
    d.ran_out(0x0000);
    f = d.active(twice, 3, twice[1]);
    CHECK(f.line == 0 && f.runout);
    // "None" in between (the printer reports 255 while it changes) is not passed in: nothing is lost.
    d.reset();
    d.active(one, 1, one[0]);
    CHECK(d.active(one, 1, c(core::slot::kNone, "", 0)).line == -1 && d.last() == 0x0000);
    // The first slot seen is never a refill, whatever it holds.
    d.reset();
    CHECK(d.active(one, 1, c(0x0100, "PLA", 0xFFFFFF)).line == -1 && d.last() == 0x0100);
    CHECK(d.active(one, 1, one[0]).line == -1);
    // As the H2C reports it: the slot becomes empty (and then says nothing about its filament), the
    // extruder names no AMS slot for minutes, then the new one. No message.
    const auto gone = [&](uint16_t slot) {
        Content x = c(slot, "", 0);
        x.empty = true;
        return x;
    };
    Content line[] = {c(0x0003, "PETG", 0xFFFFFF)};
    d.reset();
    d.slots(line, 1, true);
    d.active(line, 1, line[0]);
    d.slots(line, 1, true);
    CHECK(!d.is_out(0x0003));
    for (int i = 0; i < 3; i++) {
        line[0] = gone(0x0003);
        d.slots(line, 1, true);
        CHECK(d.is_out(0x0003) && strcmp(line[0].material, "PETG") == 0 && line[0].rgb == 0xFFFFFF);
        CHECK(d.active(line, 1, c(core::slot::kNone, "", 0)).line == -1);
    }
    f = d.active(line, 1, c(0x0200, "PETG", 0xFFFFFF));
    CHECK(f.line == 0 && f.runout && !d.is_out(0x0003));
    // Something else in the new slot is no refill.
    const auto run_empty = [&] {
        d.reset();
        line[0] = c(0x0003, "PETG", 0xFFFFFF);
        d.slots(line, 1, true);
        d.active(line, 1, line[0]);
        line[0] = gone(0x0003);
        d.slots(line, 1, true);
    };
    run_empty();
    CHECK(d.active(line, 1, c(0x0200, "PETG", 0x000000)).line == -1);
    // No other slot: a new spool in the same one goes on, whatever the printer knows about it.
    run_empty();
    CHECK(d.active(line, 1, line[0]).line == -1);                // still empty: nothing has changed
    line[0] = c(0x0003, "PETG", 0x000000);
    d.slots(line, 1, true);
    CHECK(d.is_out(0x0003) && line[0].rgb == 0xFFFFFF);          // the line still means the old filament
    f = d.active(line, 1, c(0x0003, "PETG", 0x000000));
    CHECK(f.line == 0 && f.runout && !d.is_out(0x0003));
    line[0] = c(0x0003, "PETG", 0x000000);
    d.slots(line, 1, true);
    CHECK(line[0].rgb == 0x000000 && d.active(line, 1, line[0]).line == -1);
    // The new spool is in the old slot, but the printer goes on from another one.
    run_empty();
    line[0] = c(0x0003, "PLA", 0x123456);
    d.slots(line, 1, true);
    f = d.active(line, 1, c(0x0200, "PETG", 0xFFFFFF));
    CHECK(f.line == 0 && f.runout);
    // The mapping named the new slot first (H2C): its line is there before the slot becomes active, no second refill.
    run_empty();
    d.replaced(0x0003);
    Content next[] = {c(0x0200, "PETG", 0xFFFFFF)};
    d.slots(next, 1, true);
    CHECK(!d.is_out(0x0003) && d.active(next, 1, next[0]).line == -1 && d.last() == 0x0200);
    // Later that spool runs empty as well and a new one in the first slot takes over.
    next[0] = gone(0x0200);
    d.slots(next, 1, true);
    CHECK(d.is_out(0x0200));
    f = d.active(next, 1, c(0x0003, "PETG", 0xFFFFFF));
    CHECK(f.line == 0 && f.runout && d.last() == 0x0003);
    // Taken out by hand: during a pause, or a slot that does not feed the extruder.
    d.reset();
    line[0] = c(0x0003, "PETG", 0xFFFFFF);
    d.slots(line, 1, true);
    d.active(line, 1, line[0]);
    line[0] = gone(0x0003);
    d.slots(line, 1, false);
    CHECK(!d.is_out(0x0003) && strcmp(line[0].material, "PETG") == 0);
    d.slots(line, 1, true);                                      // the print goes on with the rest in the tube
    CHECK(!d.is_out(0x0003));
    f = d.active(line, 1, c(0x0200, "PETG", 0xFFFFFF));
    CHECK(f.line == 0 && !f.runout);                             // a refill, but that spool is not empty
    d.reset();
    line[0] = gone(0x0003);
    d.slots(line, 1, true);                                      // empty from the start (device restarted): unknown
    CHECK(!d.is_out(0x0003) && line[0].material[0] == '\0');
    d.reset();
    Content pair[] = {c(0x0000, "PLA", 0xFFFFFF), c(0x0001, "PLA", 0x000000)};
    d.slots(pair, 2, true);
    d.active(pair, 2, pair[0]);
    pair[1] = gone(0x0001);
    d.slots(pair, 2, true);
    CHECK(!d.is_out(0x0001) && !d.is_out(0x0000));
    // More messages than places: the oldest is forgotten.
    d.reset();
    for (uint16_t s = 1; s <= 5; s++) d.ran_out(s);
    CHECK(!d.is_out(1) && d.is_out(2) && d.is_out(5));
}


static void test_tag_differences()
{
    using namespace core::ndef;
    core::Spool s;
    strcpy(s.material, "PETG");
    strcpy(s.subtype, "HF");
    strcpy(s.brand, "Beispiel");
    s.colors[0] = 0x203070;
    s.color_count = 1;
    s.nozzle_min_c = 230;
    s.nozzle_max_c = 250;
    s.label_g = 1000;
    TagData d;
    CHECK(differences(d, s) == 0);   // an empty tag says nothing
    fill(d, s);
    CHECK(differences(d, s) == 0);
    strcpy(d.material, "petg");
    d.colors[0] |= 0xFF000000;       // opacity is not a colour
    CHECK(differences(d, s) == 0);
    strcpy(d.material, "PLA");
    strcpy(d.brand, "Andere");
    CHECK(differences(d, s) == (kDiffMaterial | kDiffBrand));
    strcpy(d.subtype, "Matt");
    d.colors[0] = 0x203071;
    d.nozzle_max_c = 260;
    d.weight_g = 750;
    CHECK(differences(d, s) == (kDiffMaterial | kDiffType | kDiffBrand | kDiffColor | kDiffTemp | kDiffWeight));
}

void test_pick_new_spool()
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

static void test_price()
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

static void test_enough()
{
    using namespace enough;
    const auto stock = [](uint16_t slot, const char *mat, uint32_t rgb, uint32_t spool, int32_t left) {
        Stock s;
        s.content.slot = slot;
        s.content.rgb = rgb;
        strcpy(s.content.material, mat);
        s.spool = spool;
        s.left_g = left;
        return s;
    };
    Stock st[] = {stock(0, "PLA", 0xFF0000, 1, 100), stock(1, "PLA", 0xFF0000, 2, 60), stock(2, "PETG", 0x00FF00, 3, 500),
                  stock(3, "PLA", 0x0000FF, 4, kUnknown), stock(256, "PLA", 0xFF0000, 5, 30)};
    Short out[kMax];
    Demand one[] = {{1, 0, 1, 100.0f, 0}};
    CHECK(check(one, 1, st, 5, out) == 0);                       // exactly enough
    one[0].grams = 100.4f;                                       // rounded up
    CHECK(check(one, 1, st, 5, out) == 1 && out[0].spool == 1 && out[0].slot == 0 && out[0].missing_g == 1);
    CHECK(out[0].reserve_g == 90 && out[0].refill_helps());      // spools 2 and 5: same material and color
    one[0].grams = 250;
    CHECK(check(one, 1, st, 5, out) == 1 && out[0].missing_g == 150 && !out[0].refill_helps());
    one[0].used = 80;                                            // progress does not change what is missing
    CHECK(check(one, 1, st, 5, out) == 1 && out[0].missing_g == 150);
    one[0].grams = -1;
    CHECK(check(one, 1, st, 5, out) == 0);                       // unknown demand
    one[0] = {1, 0, 0, 500, 0};
    CHECK(check(one, 1, st, 5, out) == 0);                       // no spool assigned
    one[0] = {1, 3, 4, 500, 0};
    CHECK(check(one, 1, st, 5, out) == 0);                       // weight unknown
    CHECK(check(nullptr, 0, st, 5, out) == 0);

    // Two filaments of the job from the same spool count together, and are reported once.
    const Demand both[] = {{1, 0, 1, 70, 0}, {2, 0, 1, 50, 0}, {3, 2, 3, 100, 0}};
    CHECK(check(both, 3, st, 5, out) == 1 && out[0].missing_g == 20);
    // A spool the job uses itself is no reserve.
    const Demand two[] = {{1, 0, 1, 150, 0}, {2, 1, 2, 10, 0}};
    CHECK(check(two, 2, st, 5, out) == 1 && out[0].missing_g == 50 && out[0].reserve_g == 30 && !out[0].refill_helps());

    // After a refill the new spool needs only what is left of the filament.
    const Demand refilled[] = {{1, 0, 1, 170, 100}, {1, 1, 2, 170, 5}};
    CHECK(check(refilled, 2, st, 5, out) == 1 && out[0].spool == 2 && out[0].missing_g == 10 && out[0].reserve_g == 30);
    const Demand fine[] = {{1, 0, 1, 150, 100}, {1, 1, 2, 150, 5}};
    CHECK(check(fine, 2, st, 5, out) == 0);

    // The worse case first.
    const Demand many[] = {{1, 1, 2, 80, 0}, {2, 2, 3, 700, 0}};
    CHECK(check(many, 2, st, 5, out) == 2 && out[0].spool == 3 && out[1].spool == 2 && out[1].refill_helps());
}

// SHA-256 block function (FIPS 180-4) in place of the hardware of the device.
struct SoftSha {
    static uint32_t rot(uint32_t x, int n) { return x >> n | x << (32 - n); }
    void block(const core::pbkdf2::State *from, const core::pbkdf2::Block &data, core::pbkdf2::State &to)
    {
        static const std::vector<uint32_t> k = [] {   // fractions of the cube roots of the first 64 primes
            std::vector<uint32_t> r;
            for (int p = 2; r.size() < 64; p++) {
                bool prime = true;
                for (int d = 2; d * d <= p; d++) prime = prime && p % d != 0;
                if (prime) r.push_back(static_cast<uint32_t>(static_cast<uint64_t>(cbrtl(p) * 4294967296.0L)));
            }
            return r;
        }();
        uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        const auto get = [](const uint8_t *p) { return static_cast<uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; };
        if (from) for (int i = 0; i < 8; i++) h[i] = get(from->b + 4 * i);
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++) w[i] = get(data.b + 4 * i);
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + w[i - 7] + (rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ w[i - 15] >> 3) + (rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ w[i - 2] >> 10);
        std::copy(h, h + 8, v);
        for (int i = 0; i < 64; i++) {
            const uint32_t a = v[7] + (rot(v[4], 6) ^ rot(v[4], 11) ^ rot(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t b = (rot(v[0], 2) ^ rot(v[0], 13) ^ rot(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; j--) v[j] = v[j - 1];
            v[4] += a;
            v[0] = a + b;
        }
        for (int i = 0; i < 8; i++) for (int j = 0; j < 4; j++) to.b[4 * i + j] = static_cast<uint8_t>((h[i] + v[i]) >> (24 - 8 * j));
        blocks++;
    }
    int blocks = 0;
};

static void test_pbkdf2()
{
    const auto derive = [](SoftSha &sha, const std::string &pw, const std::string &salt, uint32_t rounds, int *waits = nullptr) {
        uint8_t out[32];
        core::pbkdf2::derive(sha, reinterpret_cast<const uint8_t *>(pw.data()), pw.size(), reinterpret_cast<const uint8_t *>(salt.data()),
                             salt.size(), rounds, out, [&] { if (waits) ++*waits; });
        std::string hex;
        for (const uint8_t b : out) { char t[3]; snprintf(t, sizeof(t), "%02x", b); hex += t; }
        return hex;
    };
    SoftSha sha;
    // RFC 7914, section 11
    CHECK(derive(sha, "passwd", "salt", 1) == "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc");
    // Lengths at the edges of a block; expected values from Python (hashlib.pbkdf2_hmac)
    const struct { size_t pw, salt; uint32_t rounds; const char *want; } rows[] = {
        {6, 4, 1, "85481a78e92d8cde699f39f742ef44c0fd7015b51401381453f20742a96f2724"},
        {8, 16, 1000, "1b4eb876f63b5221a6f51d3247d72e1b6ef7cb80bf87e95efa89686151c15eae"},
        {63, 51, 2, "7d70abc91937de3f7f8876881917feb272f41d1b630d7ab39d554fbd4cfeccef"},
        {64, 52, 3, "5849f28e39722d93843894429044d51920049efa6b8561fcf42a817be2d7fef8"},
        {65, 59, 2, "e63fff631baac838445d1e71c36bf5899a400ee41e5bd81f17f577346ee699bf"},
        {128, 60, 5, "dda534259b0c57f232079097aaa67f27f3ac9310b1ffc75b6f86f37ce2ff900f"},
        {20, 64, 2, "2c3e21eb978060c749c53876cb990c9e0763e1d159301690993000485cb73576"},
        {9, 124, 4, "b088e51ea092dcc76071855e7c335b2a2750e25a1ca975e2a86daaed074e1ccd"},
    };
    for (const auto &r : rows) {
        std::string pw, salt;
        for (size_t i = 0; i < r.pw; i++) pw += static_cast<char>((i * 7 + 33) % 94 + 33);
        for (size_t i = 0; i < r.salt; i++) salt += static_cast<char>((i * 31 + 5) % 256);
        CHECK(derive(sha, pw, salt, r.rounds) == r.want);
    }
    // Two blocks per round, and a chance for a break in every one.
    sha.blocks = 0;
    int waits = 0;
    derive(sha, "abc", "12345678", 1001, &waits);
    CHECK(sha.blocks == 2 + 2 + 2 * 1000 && waits == 1000);
}

static void test_improv()
{
    using namespace improv;
    const auto packet = [](uint8_t type, const std::string &data) {
        std::string p = std::string("IMPROV\x01", 7) + static_cast<char>(type) + static_cast<char>(data.size()) + data;
        uint8_t sum = 0;
        for (const char c : p) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(c));
        return p + static_cast<char>(sum);
    };
    const auto send = [](Reader &r, const std::string &bytes, Request &out) {
        int n = 0;
        for (const char c : bytes) n += r.feed(static_cast<uint8_t>(c), out);
        return n;
    };
    // The example of the description: network MyWirelessAP, password mysecurepassword.
    const std::string wifi = std::string("\x01\x1e\x0c", 3) + "MyWirelessAP" + "\x10" + "mysecurepassword";
    Reader r;
    Request q;
    CHECK(send(r, packet(3, wifi), q) == 1 && q.valid && q.command == 1 && q.ssid == "MyWirelessAP" && q.password == "mysecurepassword");
    // Between other text, a broken beginning before it, and the line break the page appends.
    CHECK(send(r, "log line\nIMPIMPROX" + packet(3, std::string("\x02\x00", 2)) + "\nmore\n", q) == 1 && q.valid && q.command == 2 && q.ssid.empty());
    CHECK(send(r, packet(3, std::string("\x01\x07\x05", 3) + "Offen" + std::string("\0", 1)), q) == 1 && q.valid && q.ssid == "Offen" && q.password.empty());
    // Wrong checksum, wrong lengths, names that are too long: reported as invalid, nothing is taken over.
    std::string bad = packet(3, wifi);
    bad.back() ^= 1;
    CHECK(send(r, bad, q) == 1 && !q.valid && q.ssid.empty());
    std::string longer = wifi;
    longer[2] = 0x20;
    CHECK(send(r, packet(3, longer), q) == 1 && !q.valid && q.ssid.empty());
    CHECK(send(r, packet(3, std::string("\x01\x00", 2)), q) == 1 && !q.valid);
    CHECK(send(r, packet(3, std::string("\x02\x05", 2)), q) == 1 && !q.valid);
    CHECK(send(r, packet(3, "\x02"), q) == 1 && !q.valid);
    CHECK(send(r, packet(3, std::string("\x01\x23\x21", 3) + std::string(33, 'a') + std::string("\0", 1)), q) == 1 && !q.valid);
    // Packets of other types and versions are not for the device.
    CHECK(send(r, packet(1, "\x02"), q) == 0);
    std::string v2 = packet(3, std::string("\x02\x00", 2));
    v2[6] = 2;
    CHECK(send(r, v2, q) == 0);
    CHECK(send(r, packet(3, std::string(255, 'x')), q) == 1 && !q.valid);   // the largest one fits
    CHECK(send(r, packet(3, std::string("\x04\x00", 2)), q) == 1 && q.valid && q.command == 4);

    // Answers: line break, packet with the checksum, line break.
    CHECK(state_packet(State::Connected) == "\n" + packet(1, "\x04") + "\n");
    CHECK(error_packet(Error::CannotConnect) == "\n" + packet(2, "\x03") + "\n");
    CHECK(result_packet(4, {"Netz", "-61", "YES"}) == "\n" + packet(4, std::string("\x04\x0d\x04", 3) + "Netz" + "\x03" + "-61" + "\x03" + "YES") + "\n");
    CHECK(result_packet(4, {}) == "\n" + packet(4, std::string("\x04\x00", 2)) + "\n");
    const std::string big = result_packet(3, {std::string(300, 'a'), "b"});
    CHECK(big.size() == 1 + 9 + 255 + 1 + 1 && static_cast<uint8_t>(big[1 + 8]) == 255);
    std::string umlaut(251, 'a');
    umlaut += "\u00e4";                                                // would be cut in the middle
    CHECK(static_cast<uint8_t>(result_packet(3, {umlaut})[1 + 9 + 2]) == 251);
}

static void test_changes()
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

static void test_crashloop()
{
    using namespace core::crashloop;
    Memory m;
    memset(&m, 0xA5, sizeof(m));   // RAM after a power cut: anything
    CHECK(boot(m, Reset::PowerOn) == Start::Normal);
    CHECK(m.crashes == 0 && m.safe == 0);
    // Garbage after a crash of a version that did not know this memory: counts as the first crash.
    memset(&m, 0x5A, sizeof(m));
    CHECK(boot(m, Reset::Crash) == Start::Normal && m.crashes == 1);

    // Three quick crashes in a row: safe mode. The row starts again there.
    boot(m, Reset::Restart);
    CHECK(boot(m, Reset::Crash) == Start::Normal);
    CHECK(boot(m, Reset::Crash) == Start::Normal);
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    CHECK(m.crashes == 0);
    // It stays through single crashes and after the 5 minutes, and ends with a restart on purpose.
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    settled(m);
    CHECK(m.crashes == 0 && m.safe == 1);
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    CHECK(boot(m, Reset::Brownout) == Start::Safe);
    CHECK(boot(m, Reset::Restart) == Start::Normal);
    CHECK(m.crashes == 0 && m.safe == 0);

    // A start that lasts ends the row, a restart on purpose and a power cut do as well.
    boot(m, Reset::Crash);
    boot(m, Reset::Crash);
    settled(m);
    CHECK(boot(m, Reset::Crash) == Start::Normal && m.crashes == 1);
    boot(m, Reset::Crash);
    CHECK(boot(m, Reset::Restart) == Start::Normal && m.crashes == 0);
    boot(m, Reset::Crash);
    boot(m, Reset::Crash);
    CHECK(boot(m, Reset::PowerOn) == Start::Normal && m.crashes == 0);
    // A weak supply neither counts nor ends the row.
    boot(m, Reset::Crash);
    boot(m, Reset::Crash);
    CHECK(boot(m, Reset::Brownout) == Start::Normal && m.crashes == 2);
    CHECK(boot(m, Reset::Crash) == Start::Safe);

    // Safe mode crashes three times too: the other version, which starts with a clean count.
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    CHECK(boot(m, Reset::Crash) == Start::OtherSlot);
    Memory other = m;
    CHECK(boot(other, Reset::Restart) == Start::Normal && other.crashes == 0 && other.safe == 0);
    // There is none: safe mode again, and the next try only after three more crashes.
    no_other(m);
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    CHECK(boot(m, Reset::Crash) == Start::Safe);
    CHECK(boot(m, Reset::Crash) == Start::OtherSlot);

    // A flipped bit: start afresh instead of believing it.
    no_other(m);
    m.crashes ^= 2;
    CHECK(boot(m, Reset::Crash) == Start::Normal && m.crashes == 1);
}

int main()
{
    test_changes();
    test_crashloop();
    test_refill();
    test_logring();
    test_roam();
    test_parse_valid();
    test_parse_errors();
    test_partial_update();
    test_inventory_ops();
    test_roundtrip_and_replay();
    test_limits();
    test_pn532();
    test_ndef();
    test_zip_and_slice();
    test_usage();
    test_spool_extras();
    test_stock();
    test_small_items();
    test_bambu_rfid();
    test_openprinttag();
    test_job_tracker();
    test_job_layer();
    test_scale();
    test_weigh();
    test_health();
    test_care();
    test_locations();
    test_light();
    test_label();
    test_plug();
    test_dry();
    test_autodry();
    test_night();
    test_signing();
    test_repeat();
    test_json_copies_text();
    test_hms();
    test_bambu_field();
    test_bambu_tags();
    test_extruder();
    test_ha();
    test_gcode_layers();
    test_pick();
    test_tag_differences();
    test_pick_new_spool();
    test_price();
    test_enough();
    test_improv();
    test_pbkdf2();
    test_job_title();
    test_search_retry();
    test_file_scan();
    test_filament();
    test_empty_weight();
    test_cali();
    test_slot();
    test_staging();
    test_staging_two();
    test_jobctl();
    test_access();
    test_update();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
