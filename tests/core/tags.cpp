#include "check.hpp"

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

TEST(test_pn532)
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

static std::vector<uint8_t> mime_record(const std::string &type, const std::string &payload, uint8_t flags = 0xD0)
{
    std::vector<uint8_t> m = {static_cast<uint8_t>(flags | 0x02), static_cast<uint8_t>(type.size()),
                              static_cast<uint8_t>(payload.size())};
    m.insert(m.end(), type.begin(), type.end());
    m.insert(m.end(), payload.begin(), payload.end());
    return m;
}

TEST(test_ndef)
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

TEST(test_bambu_rfid)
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

TEST(test_openprinttag)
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
    for (size_t n = 0; n < sizeof(kOpt1) - 66; n++) {
        std::vector<uint8_t> v(kOpt1 + 66, kOpt1 + 66 + n);
        openprinttag::parse(v.data(), v.size(), d);
    }
    parallel(4, [](int part) {
        TagData any;
        uint32_t rnd = 1 + part;
        for (int i = 0; i < 5000; i++) {
            std::vector<uint8_t> v(kOpt1 + 66, kOpt1 + 66 + 245);
            for (int k = 0; k < 3; k++) {
                rnd = rnd * 1103515245 + 12345;
                v[(rnd >> 8) % (i % 2 ? 40 : 245)] = static_cast<uint8_t>(rnd >> 20);
            }
            openprinttag::parse(v.data(), v.size(), any);
        }
    });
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

// Bambu spool identifier on the spool: check, upper case, unique, dropped when duplicating.
TEST(test_bambu_field)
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

TEST(test_bambu_tags)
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

TEST(test_tag_differences)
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
