// Spools in the slots on the PC: the real ams.cpp, care.cpp, slotset.cpp, staging.cpp and state.cpp with a made-up
// printer, inventory, NVS and clock. Mostly about a spool that lies in an AMS HT without its filament in the
// feeder: it is turned while drying, but the printer reports the slot as empty.
#include "../../firmware/main/ams.cpp"
#include "../../firmware/main/care.cpp"
#include "../../firmware/main/slotset.cpp"

#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include "scale.hpp"
#include "staging.hpp"

namespace fake {
int64_t now_us = 1000000;
std::unique_ptr<core::Inventory> invent = std::make_unique<core::Inventory>();
uint32_t gen = 1;
std::map<std::string, std::string> nvs;
int writes = 0;
std::vector<uint32_t> weigh, dried;
struct { int count = 0; uint16_t slot = 0; std::string type; } sent;
bool woken = false;
core::autodry::History course;       // humidity of the AMS HT
}  // namespace fake

int64_t esp_timer_get_time(void) { return fake::now_us; }
void vTaskDelay(TickType_t) {}

esp_err_t nvs_open(const char *, nvs_open_mode_t, nvs_handle_t *h) { *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_commit(nvs_handle_t) { fake::writes++; return ESP_OK; }
esp_err_t nvs_set_blob(nvs_handle_t, const char *key, const void *data, size_t len)
{
    fake::nvs[key].assign(static_cast<const char *>(data), len);
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t, const char *key, void *data, size_t *len)
{
    if (!fake::nvs.count(key) || fake::nvs[key].size() > *len) return ESP_ERR_NVS_NOT_FOUND;
    *len = fake::nvs[key].size();
    memcpy(data, fake::nvs[key].data(), *len);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char *key) { return fake::nvs.erase(key) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND; }

namespace inv {
void read(const std::function<void(const core::Inventory &)> &fn) { fn(*fake::invent); }
uint32_t generation() { return fake::gen; }
core::Result set_out(uint32_t, bool) { return core::Result::Ok; }
bool weigh_after_removal(uint32_t id) { fake::weigh.push_back(id); return true; }
uint32_t spool_for_tag(const char *uid)
{
    const core::Spool *s = fake::invent->find_by_tag(uid);
    return s != nullptr ? s->id : 0;
}
int mark_dried(const uint32_t *spools, int count)
{
    fake::dried.insert(fake::dried.end(), spools, spools + count);
    return count;
}
bool settle_air(const std::function<core::care::Air(const core::Inventory &, const core::Spool &)> &, int) { return false; }
}  // namespace inv
namespace bambu {
bool get(uint16_t, Info *) { return false; }
void on_assigned(uint16_t, uint32_t) {}
}  // namespace bambu
namespace events {
void add(Kind, const With &) {}
}
namespace autodry {
bool history(int, int unit, core::autodry::History &out)
{
    out = fake::course;
    return unit == 128;
}
}  // namespace autodry
namespace scale {
void set_target(uint32_t) {}
}
namespace usage {
Current current(int) { return {}; }
}
namespace cali {
void select(uint16_t, uint32_t, const char *, bool) {}
}
namespace printer {
bool can_write(int) { return true; }
bool set_ams_filament(uint16_t slot, const char *type, uint32_t, int, int, const char *)
{
    fake::sent = {fake::sent.count + 1, slot, type};
    return true;
}
}  // namespace printer

namespace {

int g_checks = 0, g_failed = 0;
#define CHECK(x) (g_checks++, (x) ? (void)0 : (g_failed++, (void)printf("FAILED line %d: %s\n", __LINE__, #x)))

constexpr uint16_t A1 = 0x0000, A4 = 0x0003, HT = 0x8000;

state::Tray &tray_at(state::Printer &p, uint16_t slot)
{
    for (int u = 0; u < p.unit_count; u++) {
        for (state::Tray &t : p.units[u].trays) {
            if (p.units[u].id == core::slot::unit_of(slot) && t.id == core::slot::tray_of(slot)) return t;
        }
    }
    abort();
}
// nullptr = empty, "" = inserted, the printer does not know the filament
void put(uint16_t slot, const char *material)
{
    state::update_printer(0, [&](state::Printer &p) {
        state::Tray &t = tray_at(p, slot);
        t.present = material != nullptr;
        t.loaded = material != nullptr && *material != '\0';
        strlcpy(t.material, material != nullptr ? material : "", sizeof(t.material));
    });
}
// Reports as printer.cpp handles them, one per second.
void run(int seconds)
{
    for (int i = 0; i < seconds; i++) {
        fake::now_us += 1000000;
        state::update_printer(0, [](state::Printer &p) { ams::observe(0, p); });
        ams::process_removed();
        staging::observe(0, true);
        slotset::observe();
        if (std::exchange(fake::woken, false)) history::flush();
    }
}
// The history of a spool in one line: "in A4 < out A4 3" …
std::string told(uint32_t id, bool clear = true)
{
    history::flush();
    static core::history::Book book;
    if (!history::read(id, book)) return "gone";
    std::string out;
    book.each([&](history::Entry &e) {
        char slot[16] = "", text[80];
        if (e.slot != core::history::kNoValue) ams::short_name(static_cast<uint16_t>(e.slot), slot, sizeof(slot));
        snprintf(text, sizeof(text), "%s%s%s%s%s", out.empty() ? "" : ", ", core::history::kind_name(e.kind), *slot ? " " : "", slot, e.from[0] ? (std::string(" < ") + e.from).c_str() : "");
        out += text;
        return false;
    });
    if (clear) std::filesystem::remove("/data/hist/" + std::string(1, "0123456789abcdef"[id % 16]) + "/" + std::to_string(id) + ".bin");
    return out;
}
void scan(const char *uid)
{
    staging::scanned(uid);
}
uint32_t spool(const char *material, const char *tag)
{
    core::Spool s;
    strlcpy(s.material, material, sizeof(s.material));
    strlcpy(s.tag, tag, sizeof(s.tag));
    s.label_g = 1000;
    if (fake::invent->add(s, 1) != core::Result::Ok) abort();
    fake::gen++;
    return s.id;
}
void restart()
{
    ams::g_map.clear();
    ams::g_prev.clear();
    ams::g_removed.clear();
    ams::g_material_gen[0] = ams::g_material_gen[1] = 0;
    slotset::g_pending.clear();
    ams::start();
    slotset::resume();
}
// Drying in the AMS HT, seen by care.cpp once a minute.
void dry(int temp, int hours)
{
    fake::dried.clear();
    for (int left = hours * 60; left >= 0; left--) {
        fake::now_us += 60LL * 1000000;
        state::update_printer(0, [&](state::Printer &p) {
            state::Unit &u = p.units[1];
            u.dry_min = left;
            u.dry_temp = temp;
            u.dry_hours = hours;
            ams::observe(0, p);
        });
        ams::process_removed();
        care::Seen seen[state::kMaxUnits];
        care::watch_heat(0, seen, care::look(0, seen));
    }
}
core::dry::Plan plan_ht()
{
    return state::read_printer(0, [](const state::Printer &p) { return drying::plan(0, p.units[1]); });
}

}  // namespace

int main()
{
    state::set_configured(0, true);
    state::update_printer(0, [](state::Printer &p) {
        p.link = state::PrinterLink::Online;
        p.job_fresh = p.can_write = true;
        p.unit_count = 2;
        p.units[0] = {.id = 0, .kind = core::dry::Kind::Ams2Pro, .tray_count = 4};
        p.units[1] = {.id = 128, .kind = core::dry::Kind::AmsHt, .tray_count = 1};
        for (int i = 0; i < 4; i++) p.units[0].trays[i].id = i;
        p.units[1].trays[0].id = 0;
        for (int u = 0; u < 2; u++) for (state::Tray &t : p.units[u].trays) t.present = 0;
    });
    history::start([] { fake::woken = true; });
    const uint32_t pla = spool("PLA", "04AA01"), abs = spool("ABS", "04AA02"), petg = spool("PETG", "04AA03");
    ams::start();
    run(5);

    // An ordinary slot, as before: 3 min to insert the spool, 30 s after it was taken out.
    ams::assign(A4, petg);
    CHECK(ams::reserved(A4) && !ams::unfed(A4));
    run(175);
    CHECK(ams::spool_in(A4) == petg && ams::reserved(A4));
    run(10);
    CHECK(ams::spool_in(A4) == 0 && ams::previous(A4) == petg && fake::weigh == std::vector<uint32_t>{petg});
    put(A1, "PETG");
    ams::assign(A1, petg);
    run(10);
    CHECK(ams::spool_in(A1) == petg && !ams::reserved(A1));
    put(A1, nullptr);
    run(25);
    CHECK(ams::spool_in(A1) == petg);
    run(10);
    CHECK(ams::spool_in(A1) == 0);
    // Printer off: nothing is known, nothing is released.
    CHECK(told(petg) == "loaded A4, unloaded A4, loaded A1, unloaded A1");
    put(A1, "PETG");
    ams::assign(A1, petg);
    run(5);
    state::update_printer(0, [](state::Printer &p) { p.link = state::PrinterLink::Offline; });
    put(A1, nullptr);
    run(300);
    CHECK(ams::spool_in(A1) == petg);
    state::update_printer(0, [](state::Printer &p) { p.link = state::PrinterLink::Online; });
    put(A1, "PETG");
    run(5);

    // AMS HT, the spool only lies in it: it stays, and is known with its material.
    CHECK(plan_ht().max_temp > 50);   // empty: any temperature
    char material[16] = "?";
    CHECK(!ams::unfed(HT, material, sizeof(material)));
    ams::assign(HT, pla);
    CHECK(slotset::assigned(HT) == slotset::Result::Waiting);
    CHECK(ams::unfed(HT, material, sizeof(material)) && strcmp(material, "PLA") == 0 && ams::reserved(HT));
    const int writes = fake::writes;
    run(3600);
    CHECK(ams::spool_in(HT) == pla && ams::unfed(HT) && !ams::reserved(HT) && fake::writes == writes);
    CHECK(plan_ht().temp == 45 && plan_ht().max_temp == 50 && plan_ht().limit_tray == 0);
    CHECK(slotset::progress(HT).step == slotset::Progress::Step::NoSpool);
    // … over a restart, too, and the slot is still set at the printer once the filament is fed.
    restart();
    CHECK(ams::spool_in(HT) == pla && ams::unfed(HT, material, sizeof(material)) && strcmp(material, "PLA") == 0);
    run(300);
    CHECK(ams::spool_in(HT) == pla && ams::spool_in(A1) == petg && !ams::unfed(A1));
    // Another material in the inventory: known without a new assignment.
    core::Spool edited = *fake::invent->find(pla);
    strlcpy(edited.material, "PLA-CF", sizeof(edited.material));
    CHECK(fake::invent->update(edited, 1) == core::Result::Ok);
    fake::gen++;
    run(1);
    CHECK(ams::unfed(HT, material, sizeof(material)) && strcmp(material, "PLA-CF") == 0);

    // Dried for long enough: gets its date. The slots of the other AMS are not concerned.
    dry(45, 12);
    CHECK(!fake::dried.empty() && fake::dried.front() == pla);
    for (uint32_t id : fake::dried) CHECK(id == pla);
    CHECK(told(pla) == "loaded HT-A, dried HT-A" && told(petg) == "loaded A1");
    // ABS at 45 degrees is not dried, at 80 it is.
    ams::assign(HT, abs);
    dry(45, 12);
    CHECK(fake::dried.empty() && plan_ht().temp == 80);
    dry(80, 8);
    CHECK(!fake::dried.empty() && fake::dried.front() == abs);
    CHECK(told(pla) == "unloaded HT-A" && told(abs, false) == "loaded HT-A, dried HT-A, dried HT-A");
    {
        static core::history::Book book;
        std::vector<history::Entry> l;
        history::read(abs, book);
        book.each([&](history::Entry &e) { l.push_back(e); return false; });
        CHECK(l[1].minutes == 720 && l[1].temp == 45 && l[1].mark == core::history::kCold && l[2].minutes == 480 && l[2].mark == 0);
        // The humidity from the recorded course: before, and once the AMS is cold again. The file gets it with the next entry.
        const int64_t end = l[2].time, step = core::autodry::History::kStepS;
        for (int64_t t = end - 12 * 3600; t < end + 6 * 3600; t += step) fake::course.add(t, t < end - 8 * 3600 ? 38 : t <= end ? 10 : 23, t >= end - 8 * 3600 && t <= end);
        history::check(abs, HT);   // not a week yet: no entry
        told(abs, false);
        fake::course = {};
        l.clear();
        history::read(abs, book);
        book.each([&](history::Entry &e) { l.push_back(e); return false; });
        CHECK(l.size() == 3 && l[2].rh_before == 38 && l[2].rh_after == 23);
        // Another spool with the same number does not inherit it, and a deleted one leaves nothing behind.
        core::Spool other = *fake::invent->find(abs);
        CHECK(fake::invent->remove(abs) == core::Result::Ok && told(abs) == "gone");
        other.created = 2;
        CHECK(fake::invent->put_raw(other) == core::Result::Ok && told(abs).empty());
        history::add(abs, core::history::created(other));
        CHECK(told(abs, false) == "created");
        CHECK(fake::invent->remove(abs) == core::Result::Ok);
        history::remove(abs);
        history::add(petg, core::history::created(other));
        history::flush();
        const auto files = [] {
            int n = 0;
            for (const auto &f : std::filesystem::recursive_directory_iterator("/data/hist")) n += f.is_regular_file();
            return n;
        };
        CHECK(files() == 1);
        // Replaced inventory: only the files of spools that are still there
        for (uint32_t id = 40; id < 44; id++) {
            other.id = id;
            strlcpy(other.tag, ("04BB" + std::to_string(id)).c_str(), sizeof(other.tag));
            fake::invent->put_raw(other);
            history::add(id, core::history::created(other));
        }
        history::flush();
        CHECK(files() == 5);
        for (uint32_t id = 40; id < 44; id++) fake::invent->remove(id);
        history::sweep();
        history::flush();
        CHECK(files() == 1);
        // More at once than there is room for: the rest is missing, nothing breaks.
        for (int i = 0; i < 100; i++) history::add(petg, core::history::created(other));
        const std::string all = told(petg);
        CHECK(std::count(all.begin(), all.end(), ',') == 64);
        other.id = abs;
        strlcpy(other.tag, "04AA02", sizeof(other.tag));
        fake::invent->put_raw(other);
    }
    // In the slot when the recording began
    history::check(abs, HT);
    history::check(abs, HT);
    CHECK(told(abs) == "stay HT-A");

    // Fed: set at the printer, and from now on a slot like any other.
    ams::assign(HT, pla);
    slotset::assigned(HT);
    run(600);
    fake::sent = {};
    restart();
    run(5);
    put(HT, "");
    run(10);
    CHECK(fake::sent.count == 1 && fake::sent.slot == HT && fake::sent.type.starts_with("PLA"));
    CHECK(ams::spool_in(HT) == pla && !ams::unfed(HT));
    restart();
    put(HT, nullptr);
    run(35);
    CHECK(ams::spool_in(HT) == 0);

    // A spool scanned later and fed takes the place of the one that was lying there …
    ams::assign(HT, pla);
    run(400);
    scan("04AA02");
    run(5);
    put(HT, "");
    run(10);
    CHECK(ams::spool_in(HT) == abs && !ams::unfed(HT));
    // … the same one stays, and one that is put elsewhere is gone from here.
    put(HT, nullptr);
    run(40);
    ams::assign(HT, abs);
    run(400);
    scan("04AA02");
    run(5);
    put(HT, "");
    run(10);
    CHECK(ams::spool_in(HT) == abs && !ams::unfed(HT));
    put(HT, nullptr);
    run(40);
    ams::assign(HT, pla);
    run(200);
    scan("04AA01");
    run(5);
    put(A4, "");
    run(10);
    CHECK(ams::spool_in(A4) == pla && ams::spool_in(HT) == 0 && !ams::unfed(HT));
    // Cleared by hand or put back on the shelf.
    ams::assign(HT, abs);
    run(200);
    ams::assign(HT, 0);
    CHECK(ams::spool_in(HT) == 0);
    ams::assign(HT, abs);
    run(200);
    ams::forget_spool(abs);
    CHECK(ams::spool_in(HT) == 0 && !ams::unfed(HT));

    // Stored by an older version (the second number was always 0): as before.
    put(HT, "PLA");
    ams::assign(HT, abs);
    run(5);
    std::string &map = fake::nvs["map"];
    for (size_t i = 0; i < map.size(); i += sizeof(ams::Stored)) CHECK(map[i + 2] == 0 && map[i + 3] == 0);
    restart();
    CHECK(ams::spool_in(HT) == abs && !ams::unfed(HT));
    ams::forget_printer(0);
    CHECK(ams::all().empty());

    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
