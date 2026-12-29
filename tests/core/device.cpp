#include "check.hpp"

TEST(test_light)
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
    CHECK(range_of(l, 9, 2).first == 58 && range_of(l, 9, 2).count == 12 && range_of(l, 9, 5).count == 12);   // a stock
    l.led_reverse = true;
    CHECK(range_of(l, 1).first == 64 && range_of(l, 10).first == 10);
    CHECK(range_of(l, 1, 3).first == 52 && range_of(l, 1, 3).count == 18);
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

TEST(test_label)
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
    bool fits[4] = {};
    parallel(4, [&](int part) {
        const Spool *s = part & 1 ? &b : &a;
        const char *host = part & 2 ? longest : "spulwart";
        JsonDocument d;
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
                    std::string text;
                    serializeJson(d, text);
                    printf("%s %dx%d fields %d\n", text.c_str(), w, h, fields);
                    return;
                }
            }
        }
        fits[part] = true;
    });
    CHECK(fits[0] && fits[1] && fits[2] && fits[3]);
    JsonDocument d;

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

TEST(test_ha)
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

TEST(test_access)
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

TEST(test_update)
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

TEST(test_roam)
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
TEST(test_signing)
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

// Console log in memory: lines in pieces, colour codes, numbering, overflow.
TEST(test_logring)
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

TEST(test_pbkdf2)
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

TEST(test_improv)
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

TEST(test_crashloop)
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
