#include "check.hpp"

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

TEST(test_zip_and_slice)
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
TEST(test_job_layer)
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

TEST(test_job_tracker)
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

static bool near(float a, float b) { return a > b - 0.001f && a < b + 0.001f; }

TEST(test_gcode_layers)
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

TEST(test_file_scan)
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

TEST(test_job_title)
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

TEST(test_search_retry)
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

TEST(test_jobctl)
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

// Automatic refill: which change of the active slot is a refill?
TEST(test_refill)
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

TEST(test_enough)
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
