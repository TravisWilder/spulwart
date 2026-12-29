// UI on the PC: the real ui.cpp with LVGL, plus slotset.cpp, staging.cpp, state.cpp, i18n.cpp and
// the core logic. Printer, inventory, NFC and scale are simulated (made-up data).
// Taps go through coordinates as on the device, and only to buttons that are really visible.
// Draws the images to .cache/ui-host (see tests/ui.sh).
#include "../../firmware/main/ui.cpp"

#include <chrono>
#include <map>
#include <memory>

#include "core/spool.hpp"

#ifndef UI_VERSION
#define UI_VERSION "test"
#endif

namespace fake {
int64_t now_us = 1000000;
std::map<uint16_t, uint32_t> slots, prev;
uint32_t scale_target = 0, scale_here = 0, weigh_now = 0;
int scale_forgot = 0;
int first = -1, filled = 0;                // scale::First, inv::fill_empty
int answer = -1, undone = 0, bagged = 0;   // scale::Answer of the last tap
bool undo_ok = true;
std::vector<core::weigh::Empty> types;     // spool types from the browser
uint32_t gen = 1;
std::unique_ptr<core::Inventory> invent = std::make_unique<core::Inventory>();
struct Sent {
    int count = 0;
    uint16_t slot = 0;
    std::string type, idx;
    uint32_t rgb = 0;
    int tmin = 0, tmax = 0;
} sent;
std::vector<core::jobctl::Action> jobs;
int job_printer = -1;
struct { int count = 0, printer = -1, unit = -1, temp = 0, hours = 0; } dry;   // last drying command, temp 0 = stop
std::vector<std::pair<uint32_t, light::Why>> lights;
bool label_on = false;                     // labels::enabled
std::vector<uint32_t> labels_sent;         // spools whose label was asked for
labels::Status label_state;
int cali_reads = 0;
bool cali_answer = false;
std::vector<printer::CaliSelect> selected;
bool link_ok = true;
int light = -1;
std::map<std::string, std::string> nvs;
bool store_ok = true;   // false: saving a setting fails
std::string nfc_job;
std::vector<std::pair<events::Kind, uint32_t>> events;
plug::Info socket;
autodry::Info autodry;
int approved = 0, halted = 0, retried = -1;
bool halt_ok = true;
usage::Current usage;
std::string update;   // newer version found at the update source
updater::Status search;     // state of the search and the installation
bool printing = false;      // updater::job_running
int installs = 0, searches = 0, rejoined = 0;
std::vector<bool> turned;
}  // namespace fake

int64_t esp_timer_get_time(void) { return fake::now_us; }
const esp_app_desc_t *esp_app_get_description(void)
{
    static esp_app_desc_t d = {UI_VERSION};
    return &d;
}
esp_err_t board_backlight_set(int p) { fake::light = p; return ESP_OK; }

namespace ams {
uint32_t generation() { return fake::gen; }
uint32_t spool_in(uint16_t s) { return fake::slots.count(s) ? fake::slots[s] : 0; }
bool slot_of(uint32_t spool, uint16_t *slot)
{
    for (auto &[s, id] : fake::slots) {
        if (id == spool) {
            *slot = s;
            return true;
        }
    }
    return false;
}
void assign(uint16_t slot, uint32_t spool)
{
    uint16_t old;
    if (uint32_t before = spool_in(slot); before != 0 && before != spool) fake::prev[slot] = before;
    if (spool != 0 && slot_of(spool, &old)) fake::slots.erase(old);
    if (spool != 0) fake::slots[slot] = spool;
    else fake::slots.erase(slot);
    fake::gen++;
    staging::on_assigned(slot, spool);
}
uint32_t previous(uint16_t slot) { return fake::prev.count(slot) ? fake::prev[slot] : 0; }
bool reserved(uint16_t) { return false; }
bool unfed(uint16_t slot, char *material, size_t cap)
{
    const core::Spool *s = core::slot::ht(slot) ? fake::invent->find(spool_in(slot)) : nullptr;
    if (s != nullptr && material != nullptr) strlcpy(material, s->material, cap);
    return s != nullptr;
}
void forget_spool(uint32_t spool) { staging::forget(spool); }
bool tray(uint16_t slot, state::Tray &out)
{
    return state::read_printer(core::slot::printer_of(slot), [&](const state::Printer &p) {
        const state::Tray *t = state::find_tray(p, slot);
        if (t != nullptr) out = *t;
        return t != nullptr;
    });
}
void unit_name(int unit, char *out, size_t cap) { core::slot::unit_name(unit, out, cap); }
void short_name(uint16_t slot, char *out, size_t cap) { core::slot::name(slot, out, cap); }
void slot_name(uint16_t slot, char *out, size_t cap)
{
    char s[16];
    short_name(slot, s, sizeof(s));
    if (state::several()) snprintf(out, cap, "P%d %s", core::slot::printer_of(slot) + 1, s);
    else strlcpy(out, s, cap);
}
std::vector<Entry> all()
{
    std::vector<Entry> v;
    for (auto &[s, id] : fake::slots) v.push_back({s, id});
    return v;
}
}  // namespace ams

namespace bambu {
bool get(uint16_t, Info *) { return false; }
uint32_t generation() { return 1; }
uint32_t announce_seq(uint16_t *) { return 0; }
core::Result create(uint16_t, uint32_t *) { return core::Result::Invalid; }
std::vector<uint32_t> candidates(uint16_t, size_t) { return {}; }
}  // namespace bambu

namespace inv {
void read(const std::function<void(const core::Inventory &)> &fn) { fn(*fake::invent); }
core::Result add(core::Spool &s, int64_t)
{
    fake::gen++;
    return fake::invent->add(s, 1);
}
core::Result update(core::Spool &s, bool undone) { return fake::invent->update(s, 1, undone); }
bool copy_of(uint32_t id, core::Spool &out)
{
    const core::Spool *s = fake::invent->find(id);
    if (s != nullptr) out = core::duplicate_of(*s);
    return s != nullptr;
}
core::Result split(uint32_t id, const char *tag, core::Spool &out)
{
    fake::gen++;
    return fake::invent->split(id, tag, 1, out);
}
core::Result set_bambu(uint32_t id, const char *uuid)
{
    core::Spool s = *fake::invent->find(id);
    strlcpy(s.bambu, uuid, sizeof(s.bambu));
    return fake::invent->update(s, 1);
}
core::Result mark_empty(uint32_t id, int32_t empty_g)
{
    core::Spool s = *fake::invent->find(id);
    s.archived = true;
    if (empty_g > 0) s.empty_g = s.gross_g = empty_g;
    fake::gen++;
    return fake::invent->update(s, 1);
}
core::Result reuse(uint32_t id)
{
    fake::gen++;
    return fake::invent->reuse(id, 1);
}
core::Result remove(uint32_t id)
{
    fake::gen++;
    return fake::invent->remove(id);
}
int fill_empty(uint32_t id)
{
    int n = 0;
    const core::Spool from = *fake::invent->find(id);
    for (uint32_t other : core::empty::lacking(*fake::invent, from)) {
        core::Spool s = *fake::invent->find(other);
        s.empty_g = from.empty_g;
        fake::invent->update(s, 1);
        n++;
    }
    fake::filled = n;
    return n;
}
void learn_bambu(const char *uid, const char *uuid)
{
    core::Spool s;
    if (core::bambu::learn(*fake::invent, uid, uuid, s)) fake::invent->update(s, 1);
}
uint32_t spool_for_tag(const char *uid)
{
    const core::Spool *s = fake::invent->find_by_tag(uid);
    return s != nullptr ? s->id : 0;
}
core::Result store(uint32_t id, const char *location, uint16_t place, core::Spool *out)
{
    const core::Result r = fake::invent->store(id, location, place, 1);
    if (const core::Spool *s = fake::invent->find(id); s != nullptr && out != nullptr) *out = *s;
    return r;
}
std::vector<uint32_t> weigh_list() { return {}; }
size_t weigh_count() { return 0; }
uint32_t generation() { return fake::gen; }
}  // namespace inv

namespace printer {
bool can_write(int) { return state::get().printer.can_write; }
bool set_ams_filament(uint16_t slot, const char *type, uint32_t rgb, int tmin, int tmax, const char *idx)
{
    if (!fake::link_ok) return false;
    fake::sent = {fake::sent.count + 1, slot, type, idx, rgb, tmin, tmax};
    return true;
}
// K table of a made-up printer: the reply comes at once, the selection appears in the next report.
bool request_cali(int, const CaliQuery &)
{
    fake::cali_reads++;
    fake::cali_answer = true;
    return fake::link_ok;
}
bool select_cali(const CaliSelect &s)
{
    fake::selected.push_back(s);
    return fake::link_ok;
}
Control job_control(int n, core::jobctl::Action a)
{
    if (!can_write(n)) return Control::NoSigning;
    if (!fake::link_ok) return Control::Offline;
    if (!core::jobctl::allowed(a, state::get(n).printer.job_state)) return Control::NotAllowed;
    fake::jobs.push_back(a);
    fake::job_printer = n;
    return Control::Sent;
}
Dry dry_start(int n, int unit, int temp, int hours)
{
    if (!can_write(n)) return Dry::NoSigning;
    if (!fake::link_ok) return Dry::Offline;
    fake::dry = {fake::dry.count + 1, n, unit, temp, hours};
    return Dry::Sent;
}
Dry dry_stop(int n, int unit)
{
    fake::dry = {fake::dry.count + 1, n, unit, 0, 0};
    return Dry::Sent;
}
}  // namespace printer

namespace settings {
std::string get_str(const char *k, const char *f) { return fake::nvs.count(k) ? fake::nvs[k] : f; }
esp_err_t set_str(const char *k, const std::string &v)
{
    if (!fake::store_ok) return ESP_FAIL;
    fake::nvs[k] = v;
    return ESP_OK;
}
esp_err_t erase_all() { return ESP_OK; }
}  // namespace settings
namespace nfc {
WriteResult request_write(uint32_t, const char *) { return WriteResult::Ok; }
WriteResult request_write_location(const char *name, const char *) { fake::nfc_job = std::string("ort ") + name; return WriteResult::None; }
WriteResult request_erase(const char *uid) { fake::nfc_job = std::string("leeren ") + uid; return WriteResult::None; }
}
namespace labels {
bool enabled() { return fake::label_on; }
Order print(const uint32_t *spools, int count, int copies)
{
    if (fake::label_state.busy) return Order::Busy;
    for (int i = 0; i < count * copies; i++) fake::labels_sent.push_back(spools[i]);
    fake::label_state.busy = true;
    return Order::Ok;
}
Status status() { return fake::label_state; }
}
namespace light {
bool show_spool(uint32_t spool, Why why) { fake::lights.push_back({spool, why}); return true; }
}
namespace plug {
Info info(int n, int) { return n == 0 ? fake::socket : Info{}; }
Result turn(int n, bool on, Block *block, int, const char *)
{
    const Block b = on ? Block::None : state::read_printer(n, [](const state::Printer &p) { return core::plug::off_block(view_of(p)); });
    if (block != nullptr) *block = b;
    if (b != Block::None) return Result::Blocked;
    fake::turned.push_back(on);
    fake::socket.busy = true;
    return Result::Sent;
}
bool after_print(int n, bool on)
{
    core::plug::AutoOff a;
    if (on) state::read_printer(n, [&](const state::Printer &p) { a.arm(view_of(p)); });
    fake::socket.after = a.state();
    return true;
}
}  // namespace plug
namespace autodry {
Info info(int n) { return n == 0 ? fake::autodry : Info{}; }
int approve(int) { fake::approved++; return fake::autodry.due; }
bool halt(int) { fake::halted++; return fake::halt_ok; }
bool retry(int, int unit) { fake::retried = unit; return true; }
}  // namespace autodry
namespace events { void add(Kind k, const With &w) { fake::events.push_back({k, w.spool}); } }
namespace scale {
void set_target(uint32_t spool) { fake::scale_target = spool; }
void set_target_here(uint32_t spool) { fake::scale_here = spool; }
bool tare() { return true; }
bool cal_zero() { return true; }
const char *cal_ref(float) { return nullptr; }
void weigh_now(uint32_t spool) { fake::weigh_now = spool; }
void forget() { fake::scale_forgot++; }
bool answer(Answer a) { fake::answer = static_cast<int>(a); return true; }
bool undo() { fake::undone++; return fake::undo_ok; }
bool first(First a)
{
    fake::first = static_cast<int>(a);
    uint32_t id = 0;
    int32_t g = 0;
    state::update([&](state::Common &s) {
        id = s.scale.last_spool;
        g = a == First::Full ? s.scale.first_full : a == First::Usual ? s.scale.first_usual : 0;
        s.scale.first_full = s.scale.first_usual = 0;
        s.scale.last_empty = g;
    });
    if (g > 0) {
        core::Spool s = *fake::invent->find(id);
        s.empty_g = g;
        fake::invent->update(s, 1);
    }
    return true;
}
bool in_bag() { fake::bagged++; return true; }
}
namespace spooltypes {
std::vector<core::weigh::Empty> list(size_t max)
{
    std::vector<core::weigh::Empty> out;
    inv::read([&](const core::Inventory &i) { out = core::weigh::empties(i, max); });
    for (core::weigh::Empty e : fake::types) out.insert(out.begin(), e);
    if (out.size() > max) out.resize(max);
    return out;
}
}
namespace usage { Current current(int) { return fake::usage; } }
namespace updater {
void available(char *out, size_t cap) { snprintf(out, cap, "%s", fake::update.c_str()); }
bool job_running() { return fake::printing; }
bool install() { return ++fake::installs > 0; }
Status status() { return fake::search; }
bool check() { return ++fake::searches > 0; }
}
namespace net { void reconnect() { fake::rejoined++; } }
namespace ota {
int slots(Slot (&out)[2])
{
    out[0] = {"ota_0", "0.39.0", SlotState::Ready};
    out[1] = {"ota_1", UI_VERSION, SlotState::Active};
    return 2;
}
}
namespace backup { void forget_sd() {} }

// ------------------------------------------------------------ interaction

namespace {
constexpr int W = 480, H = 320;
uint16_t g_fb[W * H];
bool g_down = false;
lv_point_t g_at;
int g_fail = 0, g_checks = 0;
std::string g_dir;

#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

// Scrolls an object up and down, one picture per step. Returns the time to draw one (ms on this PC, only good for comparing).
double scroll_ms(lv_obj_t *o, int steps = 120)
{
    lv_refr_now(nullptr);
    double sum = 0;
    int dir = -9;
    for (int i = 0; i < steps; i++) {
        if ((dir < 0 && lv_obj_get_scroll_bottom(o) <= 0) || (dir > 0 && lv_obj_get_scroll_top(o) <= 0)) dir = -dir;
        lv_obj_scroll_by(o, 0, dir, LV_ANIM_OFF);
        const auto t = std::chrono::steady_clock::now();
        lv_refr_now(nullptr);
        sum += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    }
    return sum / steps;
}

void run(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        fake::now_us += 10000;
        lv_timer_handler();
    }
}

// While another task waits, the display task works (unless it hangs).
bool g_display_works = false, g_display_hangs = false, g_watch_drawing = false;
int g_drawn_elsewhere = 0, g_waited_ms = 0;
}  // namespace
void vTaskDelay(TickType_t ms)
{
    fake::now_us += static_cast<int64_t>(ms) * 1000;
    g_waited_ms += static_cast<int>(ms);
    if (g_display_hangs) return;
    g_display_works = true;
    lv_timer_handler();
    g_display_works = false;
}
namespace {

bool visible_area(lv_obj_t *o, lv_area_t &a);

// Drawing takes 640 bytes of stack per level, plus about 3 KB. The display task has 12 KB.
constexpr int kMaxLevels = 10;
int levels(lv_obj_t *o)
{
    lv_area_t a;
    if (lv_obj_is_hidden(o) || !visible_area(o, a)) return 0;
    int deepest = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) deepest = std::max(deepest, levels(lv_obj_get_child(o, i)));
    return deepest + 1;
}

// Every picture also checks that no visible text is cut off at the side.
void check_text_width(lv_obj_t *o, const char *name)
{
    if (lv_obj_is_hidden(o)) return;
    if (lv_obj_check_type(o, &lv_label_class)) {
        lv_area_t full, seen;
        lv_obj_get_coords(o, &full);
        if (visible_area(o, seen)) {
            g_checks++;
            if (seen.x1 > full.x1 || seen.x2 < full.x2) {
                g_fail++;
                printf("FAILED picture %s: text cut off at the side: %s\n", name, lv_label_get_text(o));
            }
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) check_text_width(lv_obj_get_child(o, i), name);
}

// Every card has its X at the top right, in front of everything else, and no text or button lies below it.
void check_x(const char *name)
{
    if (ui::g_card == nullptr) return;
    g_checks++;
    lv_obj_t *x = lv_obj_get_child(ui::g_card, -1);
    lv_obj_t *l = lv_obj_get_child_count(x) == 1 ? lv_obj_get_child(x, 0) : nullptr;
    if (l == nullptr || !lv_obj_check_type(l, &lv_label_class) || strcmp(lv_label_get_text(l), LV_SYMBOL_CLOSE) != 0) {
        g_fail++;
        printf("FAILED picture %s: card without an X\n", name);
        return;
    }
    if (lv_obj_get_scroll_y(ui::g_card) != 0 || (ui::g_card_body != nullptr && lv_obj_get_scroll_y(ui::g_card_body) != 0)) return;
    // The printer next to it: nothing below it either.
    lv_obj_t *icon = lv_obj_get_child_count(ui::g_card) > 1 ? lv_obj_get_child(ui::g_card, -2) : nullptr;
    if (icon != nullptr && !lv_obj_is_floating(icon)) icon = nullptr;
    lv_area_t a;
    lv_obj_get_coords(x, &a);
    if (icon != nullptr) {
        lv_area_t b;
        lv_obj_get_coords(icon, &b);
        if (b.x2 >= a.x1) {
            g_fail++;
            printf("FAILED picture %s: the printer covers the X\n", name);
        }
        a.x1 = b.x1;
    }
    if (a.x1 < 0 || a.y1 < 0 || a.x2 >= W || a.y2 >= H) {
        g_fail++;
        printf("FAILED picture %s: the X sticks out\n", name);
    }
    const std::function<void(lv_obj_t *)> look = [&](lv_obj_t *o) {
        for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
            lv_obj_t *k = lv_obj_get_child(o, i);
            if (k == x || k == icon || lv_obj_is_hidden(k)) continue;
            lv_area_t v;
            const bool text = lv_obj_check_type(k, &lv_label_class) && lv_label_get_text(k)[0] != '\0';
            const bool drawn = text || lv_obj_get_style_bg_opa(k, LV_PART_MAIN) > 0;
            if (drawn && visible_area(k, v) && v.x2 >= a.x1 && v.x1 <= a.x2 && v.y2 >= a.y1 && v.y1 <= a.y2) {
                g_fail++;
                printf("FAILED picture %s: below the X: %s\n", name, text ? lv_label_get_text(k) : "(area)");
            }
            look(k);
        }
    };
    look(ui::g_card);
}

void shot(const char *name)
{
    run(300);
    check_text_width(lv_screen_active(), name);
    check_x(name);
    for (lv_obj_t *o : {lv_screen_active(), lv_layer_top()}) {
        g_checks++;
        if (levels(o) > kMaxLevels) {
            g_fail++;
            printf("FAILED picture %s: %d levels of nested objects\n", name, levels(o));
        }
    }
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(nullptr);
    if (ui::g_card != nullptr && lv_screen_active() == ui::g_main) {
        // Skipping what lies behind the card must not change the picture.
        static uint16_t skipped[W * H];
        memcpy(skipped, g_fb, sizeof(g_fb));
        lv_obj_t *hider = lv_obj_get_child(ui::g_main, -1);
        lv_obj_set_hidden(hider, true);
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(nullptr);
        lv_obj_set_hidden(hider, false);
        g_checks++;
        if (memcmp(skipped, g_fb, sizeof(g_fb)) != 0) {
            g_fail++;
            printf("FAILED picture %s: differs if everything is drawn\n", name);
        }
    }
    FILE *f = fopen((g_dir + "/" + name + ".565").c_str(), "wb");
    fwrite(g_fb, 1, sizeof(g_fb), f);
    fclose(f);
}

// Visible part of an object (clipped by all its parents).
bool visible_area(lv_obj_t *o, lv_area_t &a)
{
    lv_obj_get_coords(o, &a);
    for (lv_obj_t *p = o; p != nullptr; p = lv_obj_get_parent(p)) {
        if (lv_obj_is_hidden(p)) return false;
        lv_area_t c;
        lv_obj_get_coords(p, &c);
        if (p != o && lv_obj_is_overflow_visible(p)) continue;
        a.x1 = LV_MAX(a.x1, c.x1);
        a.y1 = LV_MAX(a.y1, c.y1);
        a.x2 = LV_MIN(a.x2, c.x2);
        a.y2 = LV_MIN(a.y2, c.y2);
    }
    return a.x1 <= a.x2 && a.y1 <= a.y2;
}

lv_obj_t *find_text(lv_obj_t *o, const char *text)
{
    if (lv_obj_check_type(o, &lv_label_class) && !lv_obj_is_hidden(o) && strstr(lv_label_get_text(o), text)) return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        if (lv_obj_t *r = find_text(lv_obj_get_child(o, i), text)) return r;
    }
    return nullptr;
}
// Label of a button (the same text can also appear in a hint).
lv_obj_t *find_button(lv_obj_t *o, const char *text)
{
    if (lv_obj_check_type(o, &lv_label_class) && strcmp(lv_label_get_text(o), text) == 0 &&
        lv_obj_check_type(lv_obj_get_parent(o), &lv_button_class)) {
        return o;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        if (lv_obj_t *r = find_button(lv_obj_get_child(o, i), text)) return r;
    }
    return nullptr;
}
bool on_card(const char *text) { return ui::g_card != nullptr && find_text(ui::g_card, text) != nullptr; }

// Is the button fully visible and does its text fit inside?
bool fully_visible(const char *text)
{
    lv_obj_t *l = ui::g_card ? find_button(ui::g_card, text) : nullptr;
    if (l == nullptr) return false;
    lv_obj_t *b = lv_obj_get_parent(l);
    lv_area_t v, full;
    lv_obj_get_coords(b, &full);
    if (!visible_area(b, v)) return false;
    return v.x1 == full.x1 && v.x2 == full.x2 && v.y1 == full.y1 && v.y2 == full.y2 && full.x1 >= 0 && full.y1 >= 0 &&
           full.x2 < W && full.y2 < H && lv_obj_get_width(l) <= lv_obj_get_width(b);
}

// Single-line label without "…": the whole text fits its width.
bool whole_line(lv_obj_t *root, const char *text)
{
    lv_obj_t *l = root ? find_text(root, text) : nullptr;
    if (l == nullptr) return false;
    lv_point_t size;
    lv_text_get_size(&size, lv_label_get_text(l), lv_obj_get_style_text_font(l, LV_PART_MAIN),
                     lv_obj_get_style_text_letter_space(l, LV_PART_MAIN), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (strstr(lv_label_get_text(l), "...") == nullptr || strstr(text, "...") != nullptr) && size.x <= lv_obj_get_content_width(l);
}

void tap_at(int x, int y)
{
    g_at = {x, y};
    g_down = true;
    run(80);
    g_down = false;
    run(80);
}
bool tap(lv_obj_t *root, const char *text)
{
    lv_obj_t *l = root ? find_button(root, text) : nullptr;
    // Slots and the rows of the spool picker are not lv_button objects
    if (l == nullptr && (root == ui::g_main || root == ui::g_settings || ui::g_card_kind == ui::CardKind::SpoolPick)) l = find_text(root, text);
    lv_area_t a;
    if (l == nullptr || !visible_area(l, a)) {
        printf("not visible: \"%s\"\n", text);
        return false;
    }
    tap_at((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
    return true;
}

// Printer reports, one per second.
void reports(int seconds)
{
    for (int i = 0; i < seconds; i++) {
        staging::observe(0, true);
        slotset::observe();
        if (fake::cali_answer) {
            fake::cali_answer = false;
            JsonDocument d;
            deserializeJson(d, R"({"nozzle_diameter":"0.4","result":"success","filaments":[
                {"cali_idx":4,"extruder_id":1,"filament_id":"GFG99","k_value":"0.020000","name":"PETG Beispiel","nozzle_id":"HS00-0.4"},
                {"cali_idx":7,"extruder_id":0,"filament_id":"GFG99","k_value":"0.022000","name":"PETG Beispiel","nozzle_id":"HS00-0.4"}]})");
            cali::on_reply(0, d.as<JsonObjectConst>());
        }
        cali::observe(0);
        run(1000);
    }
}

void scan(const char *uid, const core::ndef::TagData &d = {}, bool writable = true)
{
    staging::scanned(uid);
    state::update([&](state::Common &s) {
        s.nfc.scans++;
        s.nfc.present = true;
        strlcpy(s.nfc.uid, uid, sizeof(s.nfc.uid));
        strlcpy(s.nfc.kind, "NTAG215", sizeof(s.nfc.kind));
        s.nfc.writable = writable;
        s.nfc.tag = d;
    });
    run(600);
}
void answer(const char *result)
{
    state::update_printer(0, [&](state::Printer &p) {
        p.cmd_seq++;
        strlcpy(p.last_cmd_result, result, sizeof(p.last_cmd_result));
    });
    run(600);
}
state::Tray *tray_of(state::Printer &p, int u, int t) { return &p.units[u].trays[t]; }
void set_tray(int u, int t, const char *mat, uint32_t rgb, int present)
{
    state::update_printer(0, [&](state::Printer &p) {
        state::Tray *x = tray_of(p, u, t);
        x->loaded = mat[0] != '\0';
        strlcpy(x->material, mat, sizeof(x->material));
        x->rgb = rgb;
        x->present = static_cast<int8_t>(present);
        x->info_idx[0] = '\0';
        x->temp_min = x->temp_max = 0;
    });
    run(600);
}
uint32_t add_spool(const char *mat, const char *sub, const char *brand, const char *color, uint32_t rgb,
                   const char *loc, uint16_t place, const char *tag, bool out)
{
    core::Spool s;
    strlcpy(s.material, mat, sizeof(s.material));
    strlcpy(s.subtype, sub, sizeof(s.subtype));
    strlcpy(s.brand, brand, sizeof(s.brand));
    strlcpy(s.color_name, color, sizeof(s.color_name));
    strlcpy(s.location, loc, sizeof(s.location));
    strlcpy(s.tag, tag, sizeof(s.tag));
    s.place = place;
    s.colors[0] = rgb;
    s.color_count = 1;
    s.label_g = 1000;
    s.used_dg = 0;
    s.out = out;
    CHECK(fake::invent->add(s, 1) == core::Result::Ok);
    return s.id;
}
void reset()
{
    ui::close_card();
    fake::slots.clear();
    fake::prev.clear();
    fake::scale_target = 0;
    for (uint32_t id = 1; id <= 3; id++) staging::forget(id);
    fake::gen++;
    fake::sent = {};
    fake::link_ok = true;
    ui::g_store_until_ms = 0;
    ui::g_saved_ms = 0;   // the last weight is long ago
    ui::g_target_slot = ui::kNoSlot;
    set_tray(0, 0, "PETG", 0x2255cc, 1);
    set_tray(0, 1, "PLA", 0xffffff, 1);
    set_tray(0, 2, "", 0, 0);
    set_tray(0, 3, "", 0, 1);
}
// Open the card of a slot like on_tray does (step 3 really taps the slot once).
void tap_slot(uint16_t slot)
{
    ui::reopen_slot_card(slot);
    ui::slot_takes_scan();   // like on_tray
    run(300);
}
}  // namespace

int main(int argc, char **argv)
{
    using ui::CardKind;
    g_dir = argc > 1 ? argv[1] : ".";
    lv_init();
    lv_tick_set_cb([]() { return static_cast<uint32_t>(fake::now_us / 1000); });
    lv_display_t *d = lv_display_create(W, H);
    // Drawn in strips of 20 lines like on the device: what a strip leaves out would show up in the picture.
    static uint16_t draw[2][W * 20];
    lv_display_set_buffers(d, draw[0], draw[1], sizeof(draw[0]), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, [](lv_display_t *disp, const lv_area_t *a, uint8_t *px) {
        const int w = lv_area_get_width(a);
        for (int y = a->y1; y <= a->y2; y++, px += w * 2) memcpy(&g_fb[y * W + a->x1], px, w * 2);
        if (g_watch_drawing && !g_display_works) g_drawn_elsewhere++;
        lv_display_flush_ready(disp);
    });
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, [](lv_indev_t *, lv_indev_data_t *data) {
        data->point = g_at;
        data->state = g_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });

    const uint32_t pla = add_spool("PLA", "", "Beispiel", "Mitternachtsblau", 0x203070, "Regal Nord Oben", 0, "04AA01", false);
    const uint32_t petg = add_spool("PETG", "Basic", "Musterfilament", "Rot", 0xcc2222, "Regal Nord Oben", 12, "04AA02", true);
    const uint32_t odd = add_spool("WOOD-X", "", "", "", 0x996633, "", 0, "04AA03", true);
    CHECK(pla == 1 && petg == 2 && odd == 3);

    state::update([](state::Common &s) {
        s.net.sta_configured = s.net.sta_connected = true;
        strlcpy(s.net.hostname, "spulwart", sizeof(s.net.hostname));
    });
    state::set_configured(0, true);
    state::update_printer(0, [](state::Printer &p) {
        p.link = state::PrinterLink::Online;
        strlcpy(p.name, "Testdrucker", sizeof(p.name));
        strlcpy(p.job_state, "IDLE", sizeof(p.job_state));
        p.can_write = true;
        p.unit_count = 1;
        p.units[0].id = 0;
        p.units[0].tray_count = 4;
        for (int i = 0; i < 4; i++) p.units[0].trays[i].id = i;
        p.external_count = 1;
        p.external[0].id = 255;
    });
    ui::start(d);
    reset();
    shot("01-main");
    CHECK(find_text(ui::g_main, i18n::tr(i18n::kExternal)));
    state::update_printer(0, [](state::Printer &p) { p.hide_external = true; });
    run(600);
    CHECK(!find_text(ui::g_main, i18n::tr(i18n::kExternal)));
    state::update_printer(0, [](state::Printer &p) { p.hide_external = false; });
    run(600);
    CHECK(find_text(ui::g_main, i18n::tr(i18n::kExternal)));

    const uint16_t s1 = ams::key(0, 0, 0), s3 = ams::key(0, 0, 2), s4 = ams::key(0, 0, 3), ext = ams::key(0, ams::kExternalUnit, 0);

    // 1. Slot with an assigned spool: all four buttons fully visible, also with a feedback line.
    for (const char *lang : {"de", "en"}) {
        reset();
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
        i18n::set_lang(i18n::parse(lang));
        run(600);
        ams::assign(s1, pla);
        tap_slot(s1);
        for (i18n::Key k : {i18n::kSetAtPrinter, i18n::kOtherSpool, i18n::kUnassign, i18n::kClose}) {
            CHECK(fully_visible(i18n::tr(k)));
        }
        shot(lang[0] == 'd' ? "02-fach-de" : "02-fach-en");
    }
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    i18n::set_lang(i18n::Lang::De);

    // 2. The "Set at the printer" button sends the values of the spool (PLA), not those of the slot (PETG).
    reset();
    ams::assign(s1, pla);
    tap_slot(s1);
    CHECK(tap(ui::g_card, i18n::tr(i18n::kSetAtPrinter)));
    CHECK(fake::sent.count == 1 && fake::sent.slot == s1 && fake::sent.type == "PLA" && fake::sent.rgb == 0x203070);
    CHECK(on_card(i18n::tr(i18n::kSetSending)));
    answer("success");
    CHECK(on_card(i18n::tr(i18n::kSetDone)));
    set_tray(0, 0, "PLA", 0x203070, 1);   // printer reports the new material
    CHECK(on_card("A1  ·  PLA") && on_card(i18n::tr(i18n::kSetDone)) && !on_card("Drucker meldet"));
    shot("03-set");

    // 3. Slot first, then scan: assigned without a further question and sent to the printer.
    reset();
    CHECK(tap(ui::g_main, "PETG"));
    CHECK(ui::g_card_kind == CardKind::Slot && ui::g_card_slot == s1);
    shot("04-slot-free");
    scan("04AA01");
    CHECK(ams::spool_in(s1) == pla && ui::g_card_kind == CardKind::Slot);
    CHECK(fake::sent.count == 1 && fake::sent.type == "PLA");
    CHECK(on_card("Spule 1 zugeordnet"));
    CHECK(fully_visible(i18n::tr(i18n::kClose)));
    shot("05-after-scan");
    // The next spool no longer belongs in this slot.
    scan("04AA02");
    CHECK(ui::g_card_kind == CardKind::Tag && ams::spool_in(s1) == pla && ui::g_target_slot == ui::kNoSlot);
    CHECK(fully_visible(i18n::tr(i18n::kPutInAms)) && fully_visible(i18n::tr(i18n::kTagView)));
    shot("06-tag");

    // 3b. Also from within the slot's spool picker.
    reset();
    tap_slot(s1);
    CHECK(tap(ui::g_card, i18n::tr(i18n::kChooseSpool)));
    CHECK(ui::g_card_kind == CardKind::SpoolPick);
    scan("04AA01");
    CHECK(ams::spool_in(s1) == pla && ui::g_card_kind == CardKind::Slot);

    // 4. Slot already has another spool: the button names the selected slot, no second question.
    reset();
    ams::assign(s1, petg);
    tap_slot(s1);
    scan("04AA01");
    CHECK(ui::g_card_kind == CardKind::Tag && ams::spool_in(s1) == petg);
    for (const char *t : {"In A1 legen", "Einlagern", "Fach wählen", "Tag ansehen"}) CHECK(fully_visible(t));
    shot("07-tag-with-slot");
    CHECK(tap(ui::g_card, "In A1 legen"));
    CHECK(ams::spool_in(s1) == pla && ui::g_card_kind == CardKind::Slot && fake::sent.count == 1);

    // 5. Without a slot selected first, as before: ask, then send.
    reset();
    scan("04AA02");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kPutInAms)));
    CHECK(ui::g_card_kind == CardKind::Picker);
    shot("08-choose-slot");
    ui::assign_from_card(ams::key(0, 0, 1), petg);
    CHECK(fake::sent.count == 1 && fake::sent.type == "PETG" && ui::g_card_kind == CardKind::Slot);

    // 6. Empty slot: wait, send after the spool was inserted (and read).
    reset();
    tap_slot(s3);
    scan("04AA01");
    CHECK(ams::spool_in(s3) == pla && fake::sent.count == 0 && on_card(i18n::tr(i18n::kSetWaiting)));
    shot("09-empty-waiting");
    set_tray(0, 2, "", 0, 1);
    state::update_printer(0, [](state::Printer &p) { tray_of(p, 0, 2)->reading = true; });
    answer("success");              // some other command in the meantime does not concern the slot
    for (int i = 0; i < 10; i++) { slotset::observe(); run(1000); }
    CHECK(fake::sent.count == 0 && on_card(i18n::tr(i18n::kSetReading)) && !on_card(i18n::tr(i18n::kSetWaiting)));   // AMS is still reading
    shot("09-reading");
    state::update_printer(0, [](state::Printer &p) { tray_of(p, 0, 2)->reading = false; });
    for (int i = 0; i < 8; i++) { slotset::observe(); run(1000); }
    CHECK(fake::sent.count == 1 && fake::sent.slot == s3 && fake::sent.type == "PLA" && on_card(i18n::tr(i18n::kSetSending)));
    answer("success");
    CHECK(on_card(i18n::tr(i18n::kSetDone)));

    // 6b. The printer still knows the right values from before: nothing is sent, the card says so
    // instead of waiting for ever. Without a spool in the slot nothing is left to wait for.
    reset();
    tap_slot(s3);
    scan("04AA01");
    CHECK(on_card(i18n::tr(i18n::kSetWaiting)));
    set_tray(0, 2, "PLA", 0xF2F2F2, 1);
    state::update_printer(0, [](state::Printer &p) {
        state::Tray *t = tray_of(p, 0, 2);
        const core::Spool *s = fake::invent->find_by_tag("04AA01");
        t->rgb = s->color_count > 0 ? s->colors[0] : t->rgb;
        strlcpy(t->info_idx, "GFL99", sizeof(t->info_idx));
        t->temp_min = s->nozzle_min_c > 0 ? s->nozzle_min_c : 190;
        t->temp_max = s->nozzle_max_c > 0 ? s->nozzle_max_c : 240;
        t->reading = true;
    });
    for (int i = 0; i < 3; i++) { slotset::observe(); run(1000); }
    CHECK(on_card(i18n::tr(i18n::kSetReading)));
    state::update_printer(0, [](state::Printer &p) { tray_of(p, 0, 2)->reading = false; });
    for (int i = 0; i < 8; i++) { slotset::observe(); run(1000); }
    CHECK(fake::sent.count == 0 && on_card(i18n::tr(i18n::kSetSame)) && !on_card(i18n::tr(i18n::kSetReading)) && !ui::g_cmd_later);
    reset();
    tap_slot(s3);
    scan("04AA01");
    CHECK(on_card(i18n::tr(i18n::kSetWaiting)));
    ams::assign(s3, 0);
    for (int i = 0; i < 3; i++) { slotset::observe(); run(1000); }
    CHECK(!on_card(i18n::tr(i18n::kSetWaiting)) && !ui::g_cmd_later);

    // 6c. Card that opened by itself: it stays while the AMS reads and shows the result.
    reset();
    tap_slot(s3);
    scan("04AA01");
    set_tray(0, 2, "", 0, 1);
    state::update_printer(0, [](state::Printer &p) { tray_of(p, 0, 2)->reading = true; });
    ui::g_auto_close_ms = lv_tick_get() + 5000;
    lv_display_trigger_activity(nullptr);
    for (int i = 0; i < 50; i++) { slotset::observe(); run(1000); }
    CHECK(ui::g_card_kind == CardKind::Slot && on_card(i18n::tr(i18n::kSetReading)));
    state::update_printer(0, [](state::Printer &p) { tray_of(p, 0, 2)->reading = false; });
    for (int i = 0; i < 6; i++) { slotset::observe(); run(1000); }
    CHECK(fake::sent.count == 1);
    answer("success");
    CHECK(ui::g_card_kind == CardKind::Slot && on_card(i18n::tr(i18n::kSetDone)));
    for (int i = 0; i < 45; i++) { slotset::observe(); run(1000); }
    CHECK(ui::g_card_kind == CardKind::None);

    // 7. Spool is inserted but unknown to the printer: counts as occupied and gets set.
    reset();
    tap_slot(s4);
    CHECK(on_card(i18n::tr(i18n::kSlotUnset)) && fully_visible(i18n::tr(i18n::kChooseSpool)));
    scan("04AA02");
    CHECK(fake::sent.count == 1 && fake::sent.slot == s4 && fake::sent.type == "PETG");

    // 8. The external spool holder does not report whether a spool is present: send at once.
    reset();
    tap_slot(ext);
    scan("04AA01");
    CHECK(fake::sent.count == 1 && fake::sent.slot == ext);

    // 9. Slot is printing, unknown material, no connection, rejected.
    reset();
    state::update_printer(0, [&](state::Printer &p) { strlcpy(p.job_state, "RUNNING", sizeof(p.job_state)); p.active_slot = s1; });
    tap_slot(s1);
    scan("04AA01");
    CHECK(fake::sent.count == 0 && on_card(i18n::tr(i18n::kSetPrinting)));
    shot("10-printing");
    for (int i = 0; i < 10; i++) { slotset::observe(); run(1000); }
    CHECK(fake::sent.count == 0);   // change nothing while the print is running
    state::update_printer(0, [](state::Printer &p) { strlcpy(p.job_state, "FINISH", sizeof(p.job_state)); p.active_slot = 0xFFFF; });
    for (int i = 0; i < 3; i++) { slotset::observe(); run(1000); }
    CHECK(fake::sent.count == 1 && fake::sent.slot == s1 && fake::sent.type == "PLA");
    answer("success");
    CHECK(on_card(i18n::tr(i18n::kSetDone)));
    // A changed spool in the slot: the new color goes to the printer, equal values are not sent again.
    {
        core::Spool c = *fake::invent->find(pla);
        const core::Spool before = c;
        state::update_printer(0, [&](state::Printer &p) {
            state::Tray *t = tray_of(p, 0, 0);
            t->loaded = true;
            t->rgb = fake::sent.rgb;
            t->temp_min = fake::sent.tmin;
            t->temp_max = fake::sent.tmax;
            strlcpy(t->material, fake::sent.type.c_str(), sizeof(t->material));
            strlcpy(t->info_idx, fake::sent.idx.c_str(), sizeof(t->info_idx));
        });
        CHECK(slotset::assigned(s1) == slotset::Result::Same && fake::sent.count == 1);
        c.color_count = 1;
        c.colors[0] = 0x123456;
        fake::invent->update(c, 1);
        CHECK(slotset::assigned(s1) == slotset::Result::Sent && fake::sent.count == 2 && fake::sent.rgb == 0x123456);
        c = before;
        fake::invent->update(c, 1);
    }
    state::update_printer(0, [](state::Printer &p) { strlcpy(p.job_state, "IDLE", sizeof(p.job_state)); });
    reset();
    tap_slot(s1);
    scan("04AA03");
    CHECK(fake::sent.count == 0 && on_card(i18n::tr(i18n::kSetNoProfile)));
    CHECK(!on_card(i18n::tr(i18n::kNotStored)));
    shot("10-no-profile");
    reset();
    fake::link_ok = false;
    tap_slot(s1);
    scan("04AA01");
    CHECK(on_card(i18n::tr(i18n::kSetOffline)));
    reset();
    tap_slot(s1);
    scan("04AA01");
    answer("MQTT Command verification failed");
    CHECK(on_card(i18n::tr(i18n::kSetAuthFail)) && fully_visible(i18n::tr(i18n::kSetAtPrinter)));
    shot("11-rejected");
    reset();
    tap_slot(s1);
    scan("04AA01");
    run(16000);
    CHECK(on_card(i18n::tr(i18n::kSetNoAnswer)));
    reset();
    tap_slot(s1);
    scan("04AA01");
    answer("not_sent");
    CHECK(on_card(i18n::tr(i18n::kSetNotSent)));

    // 10. "not in storage" only for spools with a storage location.
    reset();
    scan("04AA02");
    CHECK(on_card(i18n::tr(i18n::kNotStored)));
    shot("12-not-in-storage");
    scan("04AA03");
    CHECK(!on_card(i18n::tr(i18n::kNotStored)));

    // 11. Unknown tag while a slot is selected: the slot stays remembered.
    reset();
    tap_slot(s1);
    scan("04FF99");
    CHECK(ui::g_card_kind == CardKind::Tag && ui::g_target_slot == s1);
    CHECK(fully_visible(i18n::tr(i18n::kNewSpool)) && fully_visible(i18n::tr(i18n::kExistingSpool)));
    shot("13-unknown");

    // 12. Weighed automatically while the slot card of this spool is open: the card stays.
    reset();
    tap_slot(s1);
    scan("04AA01");
    state::update([&](state::Common &s) { s.scale.capture_seq++; s.scale.last_spool = pla; s.scale.last_g = 700; });
    run(600);
    CHECK(ui::g_card_kind == CardKind::Slot && on_card(i18n::tr(i18n::kSetSending)));

    // 13. A tap next to the text closes the card.
    tap_at(240, lv_obj_get_y(ui::g_card) + 5);
    CHECK(ui::g_card == nullptr);

    // 14. Scan and insert without tapping anything.
    for (const char *lang : {"de", "en"}) {
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
        i18n::set_lang(i18n::parse(lang));
        reset();
        set_tray(0, 2, "", 0, 0);
        reports(4);
        CHECK(ui::g_card == nullptr);
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Tag && on_card(i18n::tr(i18n::kStageHint)));
        for (i18n::Key k : {i18n::kPutInAms, i18n::kStore, i18n::kSpoolEmpty, i18n::kTagView}) CHECK(fully_visible(i18n::tr(k)));
        shot(lang[0] == 'd' ? "14-gescannt-de" : "14-gescannt-en");
        set_tray(0, 2, "", 0, 1);
        reports(2);
        CHECK(on_card("A3") && fake::sent.count == 0 && ams::spool_in(s3) == 0);
        shot(lang[0] == 'd' ? "15-steckt-de" : "15-steckt-en");
        reports(6);
        CHECK(ams::spool_in(s3) == pla && fake::sent.count == 1 && fake::sent.slot == s3 && fake::sent.type == "PLA");
        CHECK(ui::g_card_kind == CardKind::Slot && ui::g_card_slot == s3 && on_card(i18n::tr(i18n::kSetSending)));
        answer("success");
        CHECK(on_card(i18n::tr(i18n::kSetDone)));
        shot(lang[0] == 'd' ? "16-eingelegt-de" : "16-eingelegt-en");
        run(31000);
        CHECK(ui::g_card == nullptr);   // closes by itself
        reports(3);
        CHECK(fake::sent.count == 1);
    }
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    i18n::set_lang(i18n::Lang::De);

    // 15. Tag card already closed: the hint in the printer view stays and opens the card again.
    reset();
    set_tray(0, 2, "", 0, 0);
    reports(4);
    scan("04AA02");
    ui::close_card();
    run(600);
    shot("17-ready");
    CHECK(tap(ui::g_main, "Spule #2 bereit: ins AMS stecken"));
    CHECK(ui::g_card_kind == CardKind::Staged && ui::g_card_spool == petg);
    for (i18n::Key k : {i18n::kStore, i18n::kStageDiscard, i18n::kClose}) CHECK(fully_visible(i18n::tr(k)));
    shot("18-ready-card");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kStageDiscard)));
    CHECK(ui::g_card == nullptr && staging::info().spool == 0);
    run(600);
    CHECK(find_text(ui::g_main, "bereit") == nullptr);
    set_tray(0, 2, "", 0, 1);
    reports(10);
    CHECK(ams::spool_in(s3) == 0 && ui::g_card == nullptr);

    // 16. Remove: card with scale and storing; insert into another slot.
    reset();
    ams::assign(s1, pla);
    state::update([](state::Common &s) { s.scale.connected = s.scale.calibrated = true; s.scale.grams = 0; });
    reports(4);
    set_tray(0, 0, "", 0, 0);
    reports(6);
    CHECK(ui::g_card_kind == CardKind::Staged && ui::g_card_spool == pla && fake::scale_target == pla);
    CHECK(on_card("A1 ist leer"));
    state::update([&](state::Common &s) { s.scale.target = pla; });
    run(600);
    CHECK(on_card(i18n::tr(i18n::kPlaceOnScale)));
    shot("19-taken-out");
    state::update([&](state::Common &s) { s.scale.capture_seq++; s.scale.last_spool = pla; s.scale.last_g = 612; s.scale.grams = 612; });
    run(600);
    CHECK(ui::g_card_kind == CardKind::Staged && on_card("612"));
    shot("20-taken-out-weighed");
    state::update([&](state::Common &s) { s.scale.capture_seq++; s.scale.last_g = 1172; s.scale.last_empty = 172; });
    run(600);
    CHECK(on_card("Übernommen: 1172 g, Leergewicht 172 g"));
    shot("20-new-weighed");
    state::update([&](state::Common &s) { s.scale.last_g = 612; s.scale.last_empty = 0; });
    set_tray(0, 2, "", 0, 1);
    reports(8);
    CHECK(ams::spool_in(s3) == pla && ams::spool_in(s1) == 0 && ui::g_card_kind == CardKind::Slot);

    // 17. Back into the same slot: the card closes, nothing is sent.
    reset();
    ams::assign(s1, pla);
    reports(4);
    set_tray(0, 0, "", 0, 0);
    reports(6);
    CHECK(ui::g_card_kind == CardKind::Staged);
    set_tray(0, 0, "PLA", 0x203070, 1);
    reports(8);
    CHECK(ui::g_card == nullptr && fake::sent.count == 0 && ams::spool_in(s1) == pla);

    // 18. The user is busy with something else: assign, but don't put a card on top.
    reset();
    set_tray(0, 2, "", 0, 0);
    reports(4);
    scan("04AA01");
    ui::open_calibrate_card(nullptr);
    set_tray(0, 2, "", 0, 1);
    reports(9);
    CHECK(ams::spool_in(s3) == pla && ui::g_card_kind == CardKind::Calibrate);

    // 19. Two slots at once: ask.
    reset();
    set_tray(0, 2, "", 0, 0);
    set_tray(0, 3, "", 0, 0);
    reports(4);
    scan("04AA01");
    state::update_printer(0, [](state::Printer &p) { tray_of(p, 0, 2)->present = tray_of(p, 0, 3)->present = 1; });
    reports(2);
    CHECK(ui::g_card_kind == CardKind::Picker && fake::sent.count == 0);

    // 20. Manual selection: the previous spool of the slot is at the top.
    reset();
    ams::assign(s1, odd);
    ams::assign(s1, 0);
    fake::prev[s1] = odd;
    tap_slot(s1);
    CHECK(tap(ui::g_card, i18n::tr(i18n::kChooseSpool)));
    CHECK(!ui::g_pick.empty() && ui::g_pick[0].id == odd && on_card(i18n::tr(i18n::kLastHere)));
    shot("21-previous-spool");

    // 21. Job control: tap the header, pause, resume, stop with confirmation.
    using core::jobctl::Action;
    const auto job = [](const char *st) {
        state::update_printer(0, [&](state::Printer &p) { strlcpy(p.job_state, st, sizeof(p.job_state)); });
        run(600);
    };
    for (const char *lang : {"en", "de"}) {
        state::update([&](state::Common &s) {
            strlcpy(s.lang, lang, sizeof(s.lang));
        });
        state::update_printer(0, [&](state::Printer &p) {
            strlcpy(p.job_name, "Beispielteil mit einem ziemlich langen Namen, Platte 3", sizeof(p.job_name));
            p.percent = 25;
            p.layer = 216;
            p.total_layers = 995;
            p.remaining_min = 188;
            p.finish_at = time(nullptr) + 188 * 60;
        });
        i18n::set_lang(i18n::parse(lang));
        reset();
        fake::jobs.clear();
        job("RUNNING");
        shot(lang[0] == 'd' ? "22-druckt-de" : "22-druckt-en");
        // Progress, layer, remaining time and clock time are shown in full, only the name may be shortened.
        char end[40], at[20];
        ui::finish_text(state::read_printer(0, [](const state::Printer &p) { return p.finish_at; }), at, sizeof(at));
        snprintf(end, sizeof(end), i18n::tr(i18n::kFinishAt), at);
        CHECK(whole_line(ui::g_main, end));
        CHECK(whole_line(ui::g_main, "25 %"));
        CHECK(tap(ui::g_main, "Testdrucker"));
        CHECK(ui::g_card_kind == CardKind::Job);
        for (i18n::Key k : {i18n::kJobPauseBtn, i18n::kJobStopBtn, i18n::kClose}) CHECK(fully_visible(i18n::tr(k)));
        shot(lang[0] == 'd' ? "23-auftrag-de" : "23-auftrag-en");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kJobPauseBtn)));
        CHECK(fake::jobs.size() == 1 && fake::jobs[0] == Action::Pause && on_card(i18n::tr(i18n::kJobSending)));
        answer("success");
        CHECK(on_card(i18n::tr(i18n::kJobAccepted)));
        job("PAUSE");
        CHECK(whole_line(ui::g_main, "25 %"));
        CHECK(fully_visible(i18n::tr(i18n::kJobResumeBtn)) && !find_button(ui::g_card, i18n::tr(i18n::kJobPauseBtn)));
        CHECK(on_card(i18n::tr(i18n::kJobAccepted)));   // feedback stays when redrawn
        CHECK(tap(ui::g_card, i18n::tr(i18n::kJobStopBtn)));
        CHECK(fake::jobs.size() == 1 && on_card(i18n::tr(i18n::kJobStopAsk)));   // ask first
        CHECK(fully_visible(i18n::tr(i18n::kJobStopYes)) && fully_visible(i18n::tr(i18n::kBack)));
        shot(lang[0] == 'd' ? "24-stopp-de" : "24-stopp-en");
        state::update_printer(0, [&](state::Printer &p) { p.remaining_min--; });
        run(600);
        CHECK(on_card(i18n::tr(i18n::kJobStopAsk)));    // a report does not close the confirmation
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)));
        CHECK(fake::jobs.size() == 1 && fully_visible(i18n::tr(i18n::kJobResumeBtn)));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kJobResumeBtn)));
        CHECK(fake::jobs.size() == 2 && fake::jobs[1] == Action::Resume);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kJobStopBtn)) && tap(ui::g_card, i18n::tr(i18n::kJobStopYes)));
        CHECK(fake::jobs.size() == 3 && fake::jobs[2] == Action::Stop && on_card(i18n::tr(i18n::kJobSending)));
        answer("verification failed errno 84033545");
        CHECK(on_card(i18n::tr(i18n::kSetAuthFail)));
    }
    // The print ends during the confirmation: nothing left to cancel.
    CHECK(tap(ui::g_card, i18n::tr(i18n::kJobStopBtn)));
    job("FINISH");
    CHECK(!on_card(i18n::tr(i18n::kJobStopAsk)) && !find_button(ui::g_card, i18n::tr(i18n::kJobStopBtn)));
    CHECK(fully_visible(i18n::tr(i18n::kClose)) && fake::jobs.size() == 3);
    // Without write access: only the details and the hint.
    reset();
    job("RUNNING");
    state::update_printer(0, [](state::Printer &p) { p.can_write = false; });
    run(600);
    CHECK(tap(ui::g_main, "Testdrucker"));
    CHECK(on_card(i18n::tr(i18n::kJobNeedsSigning)) && !find_button(ui::g_card, i18n::tr(i18n::kJobPauseBtn)));
    shot("25-no-write-access");
    state::update_printer(0, [](state::Printer &p) { p.can_write = true; });
    // Without a running print the header leads nowhere.
    reset();
    job("IDLE");
    CHECK(tap(ui::g_main, "Testdrucker"));
    CHECK(ui::g_card == nullptr);
    // After a cancelled print the printer goes on reporting FAILED: it is ready, without the name of that job.
    state::update_printer(0, [](state::Printer &p) { strlcpy(p.job_name, "Halter", sizeof(p.job_name)); });
    job("FINISH");
    CHECK(find_text(ui::g_main, "Halter") != nullptr && find_text(ui::g_main, i18n::tr(i18n::kJobFinish)) != nullptr);
    job("FAILED");
    CHECK(find_text(ui::g_main, i18n::tr(i18n::kJobIdle)) != nullptr && find_text(ui::g_main, "Halter") == nullptr);
    CHECK(state::read_printer(0, ui::printer_color) == ui::kOk);
    shot("25-cancelled");
    job("IDLE");

    // 21b. Smart plug of the printer (Shelly): on with one tap, off with confirmation and only when cold.
    const auto socket = [&](bool on, float watts) {
        fake::socket = {};
        fake::socket.configured = fake::socket.known = true;
        fake::socket.on = on;
        fake::socket.watts = watts;
        run(600);
    };
    const auto nozzle = [&](const char *state, int c, bool online = true) {
        state::update_printer(0, [&](state::Printer &p) {
            strlcpy(p.job_state, state, sizeof(p.job_state));
            p.link = online ? state::PrinterLink::Online : state::PrinterLink::Offline;
            p.job_fresh = true;
            p.nozzle_c = static_cast<int16_t>(c);
        });
        run(600);
    };
    for (const char *lang : {"de", "en"}) {
        const bool de = lang[0] == 'd';
        i18n::set_lang(de ? i18n::Lang::De : i18n::Lang::En);
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
        reset();
        fake::turned.clear();
        // Off: the printer is not reachable, one tap in the view switches it on.
        nozzle("FINISH", 30, false);
        socket(false, 0);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugIsOff)) && whole_line(ui::g_main, i18n::tr(i18n::kPlugTurnOn)));
        shot(de ? "40-strom-aus-de" : "40-strom-aus-en");
        CHECK(tap(ui::g_main, i18n::tr(i18n::kPlugTurnOn)) && fake::turned == std::vector<bool>{true});
        run(600);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugBusy)));
        socket(true, 21.8f);
        CHECK(find_text(ui::g_main, i18n::tr(i18n::kPlugTurnOn)) == nullptr);
        // Not reachable but powered: confirmation with a warning.
        CHECK(tap(ui::g_main, "Testdrucker") && ui::g_card_kind == CardKind::Job && on_card("22 W"));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPlugTurnOff)) && on_card(i18n::tr(i18n::kPlugAskGone)));
        CHECK(!on_card(i18n::tr(i18n::kPlugAskLast)) && fully_visible(i18n::tr(i18n::kPlugYes)) && fake::turned.size() == 1);
        shot(de ? "41-aus-ohne-kontakt-de" : "41-aus-ohne-kontakt-en");
        nozzle("RUNNING", 30, false);
        CHECK(on_card(i18n::tr(i18n::kPlugAskLast)));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)) && fake::turned.size() == 1);
        ui::close_card();
        // Printing: no switching off, only "after the print".
        nozzle("RUNNING", 220);
        CHECK(tap(ui::g_main, "Testdrucker"));
        CHECK(!find_button(ui::g_card, i18n::tr(i18n::kPlugTurnOff)));
        for (i18n::Key k : {i18n::kJobPauseBtn, i18n::kJobStopBtn, i18n::kPlugAfter, i18n::kClose}) CHECK(fully_visible(i18n::tr(k)));
        shot(de ? "42-druckt-mit-dose-de" : "42-druckt-mit-dose-en");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPlugAfter)) && fake::socket.after == plug::After::WaitEnd);
        CHECK(on_card(i18n::tr(i18n::kPlugAfterSet)) && fully_visible(i18n::tr(i18n::kPlugKeepOn)));
        // An AMS dries during the print: the card says at once that it waits for this, too.
        const auto drying = [&](int min) { state::update_printer(0, [&](state::Printer &p) { p.units[0].dry_min = min; }); };
        drying(90);
        run(1500);
        CHECK(on_card(i18n::tr(i18n::kPlugAfterDrySet)) && !on_card(i18n::tr(i18n::kPlugAfterSet)));
        drying(0);
        run(1500);
        CHECK(on_card(i18n::tr(i18n::kPlugAfterSet)));
        shot(de ? "43-nach-dem-druck-de" : "43-nach-dem-druck-en");
        ui::close_card();
        run(600);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugAfterSet)));
        // Finished and hot: wait, or leave it on after all. The state follows the printer.
        fake::socket.after = plug::After::WaitCool;
        nozzle("FINISH", 180);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugCoolSet)));
        // Waits for the drying: while an AMS heats, and between two stages of the automatic drying.
        drying(90);
        nozzle("FINISH", 40);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugDrySet)) && !find_text(ui::g_main, i18n::tr(i18n::kPlugCoolSet)));
        shot(de ? "44a-aus-nach-trocknen-de" : "44a-aus-nach-trocknen-en");
        drying(0);
        fake::autodry.more = true;
        nozzle("FINISH", 40);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugDrySet)));
        fake::autodry.more = false;
        nozzle("FINISH", 180);
        CHECK(whole_line(ui::g_main, i18n::tr(i18n::kPlugCoolSet)));
        CHECK(tap(ui::g_main, "Testdrucker") && on_card("180 °C") && !find_button(ui::g_card, i18n::tr(i18n::kPlugTurnOff)));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPlugKeepOn)) && fake::socket.after == plug::After::Off);
        CHECK(fully_visible(i18n::tr(i18n::kPlugWhenCool)));
        shot(de ? "44-heiss-de" : "44-heiss-en");
        // Cold, but the AMS is drying: again only "when possible".
        drying(90);
        nozzle("FINISH", 40);
        CHECK(on_card(i18n::tr(i18n::kPlugDrying)) && !find_button(ui::g_card, i18n::tr(i18n::kPlugTurnOff)));
        CHECK(fully_visible(i18n::tr(i18n::kPlugWhenCool)));
        drying(0);
        // Cold: switch off with confirmation; if it gets warm meanwhile, the confirmation disappears.
        nozzle("FINISH", 40);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPlugTurnOff)) && on_card(i18n::tr(i18n::kPlugAsk)) && !on_card(i18n::tr(i18n::kPlugAskGone)));
        shot(de ? "45-aus-fragen-de" : "45-aus-fragen-en");
        nozzle("FINISH", 60);
        CHECK(!on_card(i18n::tr(i18n::kPlugAsk)));
        nozzle("FINISH", 40);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPlugTurnOff)) && tap(ui::g_card, i18n::tr(i18n::kPlugYes)));
        CHECK(fake::turned == (std::vector<bool>{true, false}) && on_card(i18n::tr(i18n::kPlugBusy)));
        // Plug does not answer: this is shown, switching is not possible.
        fake::socket = {};
        fake::socket.configured = true;
        fake::socket.error = "plug_connect";
        run(600);
        CHECK(on_card(i18n::tr(i18n::kPlugConnect)) && !find_button(ui::g_card, i18n::tr(i18n::kPlugTurnOff)));
        shot(de ? "46-dose-weg-de" : "46-dose-weg-en");
        ui::close_card();
    }
    fake::socket = {};
    i18n::set_lang(i18n::Lang::De);
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    nozzle("IDLE", 25);

    // 21b. Drying: drop symbol in the AMS header, card with temperature and duration, limit set by the most
    // heat-sensitive material, feedback, while running the remaining time and a stop button.
    static state::Printer before;
    state::read_printer(0, [](const state::Printer &p) { before = p; });
    for (const char *lang : {"de", "en"}) {
        const bool de = lang[0] == 'd';
        i18n::set_lang(de ? i18n::Lang::De : i18n::Lang::En);
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
        const auto with = [&](auto &&f) {
            state::update_printer(0, f);
            run(600);
        };
        with([](state::Printer &p) {
            p.link = state::PrinterLink::Online;
            p.can_write = true;
            p.unit_count = 4;
            const char *mats[4][4] = {{"PETG", "ABS", "ABS", "PETG"}, {"ABS", "ABS", "ABS", "PLA+"}, {"PLA", "", "", ""}, {"PA6-CF", "", "", ""}};
            for (int u = 0; u < 4; u++) {
                state::Unit &x = p.units[u];
                x = {};
                x.id = u < 3 ? u : 128;
                x.kind = u == 2 ? core::dry::Kind::Ams : u == 3 ? core::dry::Kind::AmsHt : core::dry::Kind::Ams2Pro;
                x.temp_c = 24.0f + u;
                x.humidity_pct = 40 + u;
                x.tray_count = u < 3 ? 4 : 1;
                for (int i = 0; i < x.tray_count; i++) {
                    x.trays[i].id = i;
                    x.trays[i].present = mats[u][i][0] != 0;
                    x.trays[i].loaded = mats[u][i][0] != 0;
                    strlcpy(x.trays[i].material, mats[u][i], sizeof(x.trays[i].material));
                    x.trays[i].rgb = 0x40a060;
                }
            }
        });
        shot(de ? "47-ams-trocknen-de" : "47-ams-trocknen-en");
        // AMS without heater: no drop symbol, a tap on its name opens nothing.
        CHECK(!tap(ui::g_main, "AMS-C  ") || ui::g_card == nullptr);
        ui::close_card();
        // AMS-A: PETG and ABS, so 65 degrees.
        CHECK(tap(ui::g_main, "AMS-A  ") && ui::g_card_kind == CardKind::Dry && on_card("65 °C") && on_card("12 h"));
        const int sent = fake::dry.count;
        CHECK(tap(ui::g_card, LV_SYMBOL_MINUS) && on_card("60 °C"));
        CHECK(tap(ui::g_card, LV_SYMBOL_PLUS) && tap(ui::g_card, LV_SYMBOL_PLUS) && on_card("65 °C") && !on_card("70 °C"));
        CHECK(fake::dry.count == sent && fully_visible(i18n::tr(i18n::kDryStart)));
        ui::close_card();
        // AMS-B: PLA+ in slot 4 limits it to 50 degrees.
        CHECK(tap(ui::g_main, "AMS-B  ") && on_card("45 °C") && on_card("PLA+") && on_card("50 °C"));
        shot(de ? "48-trocknen-grenze-de" : "48-trocknen-grenze-en");
        // A report in between leaves the selection alone.
        CHECK(tap(ui::g_card, LV_SYMBOL_PLUS));
        with([](state::Printer &p) { p.units[1].humidity_pct = 39; });
        CHECK(ui::g_dry_temp == 50 && on_card("39 %"));
        ui::close_card();
        // AMS HT with a spool whose filament is not in the feeder: the printer calls the slot empty, the material of
        // the spool sets the limit all the same. Nothing assigned: a spool can be chosen, but nothing is sent.
        {
            const state::Tray before = state::get(0).printer.units[3].trays[0];
            const uint16_t ht = ams::key(0, 128, 0);
            with([](state::Printer &p) { p.units[3].trays[0] = {.id = 0, .present = 0}; });
            tap_slot(ht);
            CHECK(on_card(i18n::tr(i18n::kEmptySlot)) && fully_visible(i18n::tr(i18n::kChooseSpool)) && !on_card(i18n::tr(i18n::kSlotUnfed)));
            ui::close_card();
            CHECK(tap(ui::g_main, "AMS HT-A") && !on_card("50 °C"));
            ui::close_card();
            ams::assign(ht, pla);
            run(600);
            tap_slot(ht);
            CHECK(on_card(i18n::tr(i18n::kSlotUnfed)) && fully_visible(i18n::tr(i18n::kUnassign)) && !on_card(i18n::tr(i18n::kSetAtPrinter)));
            shot(de ? "48a-nicht-eingefaedelt-de" : "48a-nicht-eingefaedelt-en");
            ui::close_card();
            CHECK(tap(ui::g_main, "AMS HT-A") && on_card("45 °C") && on_card("50 °C") && on_card("PLA"));
            ui::close_card();
            ams::assign(ht, 0);
            with([&](state::Printer &p) { p.units[3].trays[0] = before; });
        }
        // Choosing a slot: names as on the printer, the widest one fits into its column.
        ui::open_picker(1);
        run(80);
        CHECK(whole_line(ui::g_card, "AMS HT-A") && whole_line(ui::g_card, "AMS-C"));
        CHECK(find_button(ui::g_card, "B4\nPLA+") && find_button(ui::g_card, "C1\nPLA") && find_button(ui::g_card, "HT-A\nPA6-CF"));
        shot(de ? "48b-fach-waehlen-de" : "48b-fach-waehlen-en");
        // The heat-sensitive material is added while the card is open: the selection gets limited.
        ui::close_card();
        CHECK(tap(ui::g_main, "AMS HT-A") && on_card("85 °C"));
        shot(de ? "49-trocknen-ht-de" : "49-trocknen-ht-en");
        with([](state::Printer &p) { strlcpy(p.units[3].trays[0].material, "PLA", 16); });
        CHECK(ui::g_dry_temp == 50 && !on_card("85 °C"));
        with([](state::Printer &p) { p.units[3].trays[0].loaded = false; });   // inserted but unknown
        CHECK(on_card(de ? "nicht bekannt" : "is unknown"));
        with([](state::Printer &p) { p.units[3].trays[0].loaded = true; core::dry::add_reason(p.units[3].dry_reasons, 8); });
        CHECK(on_card(i18n::tr(i18n::kDryWhyAdapter)) && fully_visible(i18n::tr(i18n::kDryStart)));
        shot(de ? "50-trocknen-netzteil-de" : "50-trocknen-netzteil-en");
        // Send, rejection and acceptance.
        CHECK(tap(ui::g_card, i18n::tr(i18n::kDryStart)) && fake::dry.count == sent + 1 && fake::dry.unit == 128 && fake::dry.temp == 50 && fake::dry.hours == 12);
        CHECK(on_card(i18n::tr(i18n::kJobSending)));
        with([](state::Printer &p) { p.cmd_seq++; strlcpy(p.last_cmd_result, "fail 1800_C06C", sizeof(p.last_cmd_result)); });
        CHECK(on_card("1800_C06C"));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kDryStart)));
        with([](state::Printer &p) { p.cmd_seq++; strlcpy(p.last_cmd_result, "success", sizeof(p.last_cmd_result)); });
        CHECK(on_card(i18n::tr(i18n::kDryAccepted)));
        // The AMS starts: remaining time instead of the feedback.
        with([](state::Printer &p) { p.units[3].dry_reasons = 1 << 6; p.units[3].dry_min = 719; p.units[3].dry_temp = 50; p.units[3].dry_hours = 12; });
        CHECK(on_card("11:59") && !on_card(i18n::tr(i18n::kDryAccepted)) && !on_card(i18n::tr(i18n::kDryStart)));
        shot(de ? "51-trocknet-de" : "51-trocknet-en");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kDryStop)) && fake::dry.unit == 128 && fake::dry.temp == 0);
        ui::close_card();
        CHECK(whole_line(ui::g_main, LV_SYMBOL_TINT " 11:59"));
        shot(de ? "52-trocknet-ansicht-de" : "52-trocknet-ansicht-en");
        // Automatic drying: a line in the view, the card approves, stops and follows what happens.
        const auto automatic = [&](std::initializer_list<autodry::Phase> phases, bool ready = true) {
            autodry::Info a;
            a.on = true;
            a.ready = ready;
            for (autodry::Phase ph : phases) {
                const int id = a.count < 3 ? a.count : 128;
                a.units[a.count++] = {.id = id, .can_dry = true, .rh = 43, .suggested = 30, .goal = 30, .pass = ph == autodry::Phase::Cooling, .phase = ph};
                a.units[a.count - 1].heating = ph == autodry::Phase::Drying;
                a.heating += ph == autodry::Phase::Drying;
                a.due += ph == autodry::Phase::Due;
                a.queued += ph == autodry::Phase::Queued;
                a.stuck += ph == autodry::Phase::Stuck;
            }
            fake::autodry = a;
            run(600);
        };
        using P = autodry::Phase;
        with([](state::Printer &p) { p.units[3].dry_min = 0; });
        automatic({P::Idle, P::Idle});
        CHECK(!find_text(ui::g_main, LV_SYMBOL_TINT "  "));
        automatic({P::Due, P::Idle, P::Due, P::Due});
        CHECK(find_text(ui::g_main, de ? "Zu feucht: AMS-A, AMS-C, AMS HT-A. Freigeben?" : "Too damp: AMS-A, AMS-C, AMS HT-A. Approve?"));
        automatic({P::Due, P::Due, P::Due, P::Due});   // all four fit into the line
        CHECK(whole_line(ui::g_main, de ? LV_SYMBOL_TINT "  Zu feucht: AMS-A, AMS-B, AMS-C, AMS HT-A. Freigeben?" : LV_SYMBOL_TINT "  Too damp: AMS-A, AMS-B, AMS-C, AMS HT-A. Approve?"));
        shot(de ? "52a-automatik-ansicht-de" : "52a-automatik-ansicht-en");
        automatic({P::Due, P::Idle, P::Due, P::Due});
        CHECK(tap(ui::g_main, de ? "Zu feucht" : "Too damp") && ui::g_card_kind == CardKind::AutoDry && !on_card("AMS-B"));
        CHECK(on_card(de ? "43 %, Ziel 30 %" : "43 %, target 30 %") && fully_visible(i18n::tr(i18n::kAutoGo)) && !on_card(i18n::tr(i18n::kAutoStop)));
        shot(de ? "52b-automatik-freigeben-de" : "52b-automatik-freigeben-en");
        fake::approved = fake::halted = 0;
        CHECK(tap(ui::g_card, i18n::tr(i18n::kAutoGo)) && fake::approved == 1);
        automatic({P::Queued, P::Idle, P::Queued, P::Queued}, false);
        CHECK(on_card(i18n::tr(i18n::kAutoWaitPrinter)) && !on_card(i18n::tr(i18n::kAutoGo)));
        // With a schedule: waits for the window, whose times are on the card.
        fake::autodry.wait_window = fake::autodry.plan.on = true;
        struct tm at = {.tm_min = 0, .tm_hour = 23, .tm_mday = 5, .tm_mon = 0, .tm_year = 126, .tm_isdst = -1};
        fake::autodry.window.start = mktime(&at);
        fake::autodry.window.end = fake::autodry.window.start + 7 * 3600;
        run(600);
        CHECK(on_card(i18n::tr(i18n::kAutoWaitWindow)) && !on_card(i18n::tr(i18n::kAutoWaitPrinter)));
        CHECK(on_card(de ? "Zeitplan: 05.01. 23:00 bis 06:00 Uhr" : "Schedule: 01/05 23:00 to 06:00"));
        CHECK(fully_visible(i18n::tr(i18n::kAutoStop)) && fully_visible(i18n::tr(i18n::kClose)));
        shot(de ? "52e-automatik-zeitplan-de" : "52e-automatik-zeitplan-en");
        // Several at the same time: all are named, in the line and on the card.
        automatic({P::Drying, P::Drying, P::Queued, P::Drying});
        CHECK(whole_line(ui::g_main, de ? LV_SYMBOL_TINT "  Automatik trocknet: AMS-A, AMS-B, AMS HT-A" : LV_SYMBOL_TINT "  Automatic drying: AMS-A, AMS-B, AMS HT-A"));
        CHECK(on_card("AMS-A") && on_card("AMS-B") && on_card("AMS HT-A") && !on_card(i18n::tr(i18n::kAutoWaitPrinter)));
        automatic({P::Cooling, P::Due, P::Drying, P::Queued});
        fake::autodry.units[3].blocked = true;
        run(600);
        CHECK(on_card(i18n::tr(i18n::kAutoBlocked)));
        CHECK(on_card(i18n::tr(i18n::kAutoCooling)) && on_card(i18n::tr(i18n::kAutoDrying)) && on_card(i18n::tr(i18n::kAutoDue)));
        CHECK(fully_visible(i18n::tr(i18n::kAutoGo)) && fully_visible(i18n::tr(i18n::kAutoStop)) && fully_visible(i18n::tr(i18n::kClose)));
        shot(de ? "52c-automatik-laeuft-de" : "52c-automatik-laeuft-en");
        fake::halt_ok = false;
        CHECK(tap(ui::g_card, i18n::tr(i18n::kAutoStop)) && fake::halted == 1 && on_card(i18n::tr(i18n::kAutoNotStopped)));
        fake::halt_ok = true;
        automatic({P::Idle, P::Stuck});
        CHECK(on_card(i18n::tr(i18n::kAutoStuck)) && tap(ui::g_card, i18n::tr(i18n::kAutoRetry)) && fake::retried == 1);
        shot(de ? "52d-automatik-trockenmittel-de" : "52d-automatik-trockenmittel-en");
        // Nothing left to say: the card closes. Without write access it explains instead of approving.
        automatic({P::Idle, P::Idle});
        CHECK(ui::g_card == nullptr);
        automatic({P::Due});
        with([](state::Printer &p) { p.can_write = false; });
        CHECK(tap(ui::g_main, de ? "Zu feucht" : "Too damp") && on_card(i18n::tr(i18n::kJobNeedsSigning)) && !on_card(i18n::tr(i18n::kAutoGo)));
        ui::close_card();
        fake::autodry = {};
        run(600);
        // Without write access: hint instead of the start button.
        with([](state::Printer &p) { p.can_write = false; });
        CHECK(tap(ui::g_main, "AMS-A  ") && on_card(i18n::tr(i18n::kJobNeedsSigning)) && !on_card(i18n::tr(i18n::kDryStart)));
        // AMS unplugged while the card is open: the card closes.
        with([](state::Printer &p) { p.unit_count = 0; });
        CHECK(ui::g_card == nullptr);
    }
    i18n::set_lang(i18n::Lang::De);
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    state::update_printer(0, [](state::Printer &p) { p = before; });
    run(600);

    // 22. K value: after assigning, read the table, select the spool's profile, show the result on the slot card.
    reset();
    const uint16_t k1 = ams::key(0, 0, 0);
    const auto set_k = [&](uint8_t ext, int32_t e6) {
        core::Spool sp = *fake::invent->find(petg);
        sp.k_count = 1;
        sp.k[0].extruder = ext;
        sp.k[0].k_e6 = e6;
        strlcpy(sp.k[0].name, "PETG Beispiel", sizeof(sp.k[0].name));
        CHECK(fake::invent->update(sp, 2) == core::Result::Ok);
    };
    const auto report_idx = [&](int idx) {
        state::update_printer(0, [&](state::Printer &p) {
            strlcpy(tray_of(p, 0, 0)->info_idx, "GFG99", 12);
            tray_of(p, 0, 0)->cali_idx = static_cast<int16_t>(idx);
        });
    };
    set_k(1, 20000);
    report_idx(-1);
    fake::cali_reads = 0;
    ui::assign_from_card(k1, petg);
    CHECK(cali::state_of(k1) == cali::State::Pending && on_card(i18n::tr(i18n::kKPending)));
    reports(3);
    CHECK(fake::cali_reads == 1 && fake::selected.size() == 1);
    CHECK(fake::selected[0].idx == 4 && fake::selected[0].slot == k1 && strcmp(fake::selected[0].filament, "GFG99") == 0);
    report_idx(4);
    reports(5);
    CHECK(cali::state_of(k1) == cali::State::Ok && on_card("K 0,020") && on_card("PETG Beispiel"));
    shot("26-k-value");
    // Assigned once more, everything already matches: send nothing (color and material are the same).
    // After a printer restart the selection is gone and is restored once.
    ui::close_card();
    fake::selected.clear();
    report_idx(-1);
    state::update_printer(0, [](state::Printer &p) {
        p.connects++;
        p.online_since_us = fake::now_us;
    });
    reports(50);
    CHECK(fake::selected.empty() && fake::cali_reads == 2);
    reports(20);
    CHECK(fake::selected.size() == 1 && fake::selected[0].idx == 4);
    reports(30);   // printer does not report it: show as not applied, don't keep sending forever
    CHECK(fake::selected.size() == 1 && cali::state_of(k1) == cali::State::Failed);
    // Profile no longer exists
    set_k(1, 50000);
    fake::selected.clear();
    ui::assign_from_card(k1, petg);
    reports(5);
    CHECK(fake::selected.empty() && on_card(i18n::tr(i18n::kKMissing)));
    shot("27-k-missing");
    // Different nozzle installed
    state::update_printer(0, [](state::Printer &p) { p.nozzle[1] = {'S', "0.6"}; });
    ui::assign_from_card(k1, petg);
    reports(5);
    CHECK(cali::state_of(k1) == cali::State::NoNozzle);
    state::update_printer(0, [](state::Printer &p) { p.nozzle[1] = {}; });

    // 23. Unknown tag, spool from stock: one is split off and gets the tag.
    reset();
    {
        core::Spool st;
        strlcpy(st.material, "PLA", sizeof(st.material));
        strlcpy(st.brand, "Vorratsmarke", sizeof(st.brand));
        st.count = 3;
        st.label_g = 1000;
        CHECK(fake::invent->add(st, 1) == core::Result::Ok);
        scan("04bb01");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kExistingSpool)));
        CHECK(on_card("Vorrat: 3"));
        shot("28-stock");
        char row[64];
        snprintf(row, sizeof(row), "#%u  PLA  ·  Vorratsmarke", static_cast<unsigned>(st.id));
        CHECK(tap(ui::g_card, row));
        const core::Spool *n = fake::invent->find_by_tag("04bb01");
        CHECK(n != nullptr && n->id != st.id && !n->stock() && fake::invent->find(st.id)->count == 2);
        CHECK(ui::g_card_kind == CardKind::SecondTag && on_card("Vorratsmarke"));   // more: section 60
        fake::invent->remove(st.id);
        if (n != nullptr) fake::invent->remove(n->id);
    }

    // 24. Open a spool by its number, then mark it as empty.
    reset();
    {
        const uint32_t id = add_spool("ABS", "", "Leermarke", "", 0x808080, "", 0, "", false);
        ams::assign(s1, id);
        CHECK(tap(ui::g_main, i18n::tr(i18n::kNumberShort)));
        CHECK(ui::g_card_kind == ui::CardKind::Number);
        lv_textarea_set_text(ui::g_num_ta, "999");
        ui::on_number_ok(nullptr);
        CHECK(on_card("Spule 999 gibt es nicht."));
        shot("29-number");
        lv_textarea_set_text(ui::g_num_ta, std::to_string(id).c_str());
        ui::on_number_ok(nullptr);
        run(300);
        CHECK(ui::g_card_kind == ui::CardKind::Spool && on_card("Leermarke"));
        shot("30-spool");
        // Label through Home Assistant: no printer without an address; then the answer appears on the card.
        CHECK(!lv_obj_is_floating(lv_obj_get_child(ui::g_card, -2)));
        fake::label_on = true;
        const auto press_printer = [] {
            lv_area_t a;
            lv_obj_get_coords(lv_obj_get_child(ui::g_card, -2), &a);
            tap_at((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
        };
        const auto answered = [](const char *error) {
            fake::label_state.busy = false;
            fake::label_state.seq++;
            fake::label_state.error = error;
            run(600);
        };
        for (const char *lang : {"de", "en"}) {
            const bool de = lang[0] == 'd';
            i18n::set_lang(i18n::parse(lang));
            fake::labels_sent.clear();
            ui::show_spool_card(id);
            run(300);
            shot(de ? "30a-label-de" : "30a-label-en");
            press_printer();
            CHECK(fake::labels_sent == std::vector<uint32_t>{id} && on_card(i18n::tr(i18n::kLabelSending)));
            press_printer();   // the first one is not done yet
            CHECK(fake::labels_sent.size() == 1 && on_card(i18n::tr(i18n::kLabelBusy)));
            answered("");
            CHECK(on_card(i18n::tr(i18n::kLabelSent)) && ui::g_card_kind == ui::CardKind::Spool);
            shot(de ? "30b-label-sent-de" : "30b-label-sent-en");
            press_printer();
            answered("label_connect");
            CHECK(on_card(i18n::tr(i18n::kLabelConnect)));
            press_printer();
            answered("label_answer");
            CHECK(on_card(i18n::tr(i18n::kLabelAnswer)));
            shot(de ? "30c-label-failed-de" : "30c-label-failed-en");
        }
        i18n::set_lang(i18n::parse("de"));
        // The card was closed meanwhile: the answer appears nowhere, also not on the card of another spool.
        press_printer();
        ui::close_card();
        answered("");
        CHECK(ui::g_card == nullptr && ui::g_label_spool == 0);
        {   // The card after scanning: long name, four digits, all lines; the rows of buttons stay as they are.
            core::Spool l = *fake::invent->find(id);
            const core::Spool before = l;
            strcpy(l.tag, "0b1b2b3b");
            strcpy(l.material, "PETG-CF");
            strcpy(l.subtype, "High Speed");
            l.label_g = 1000;
            l.gross_g = l.empty_g = core::kUnknown;
            CHECK(fake::invent->update(l, 1) == core::Result::Ok);
            state::update([](state::Common &s) {
                strcpy(s.nfc.uid, "0b1b2b3b");
                s.nfc.present = s.nfc.writable = true;
                s.nfc.tag = {};
                s.nfc.tag.format = core::ndef::Format::Spulwart;
                s.nfc.scans++;
            });
            run(600);
            CHECK(ui::g_card_kind == ui::CardKind::Tag);
            shot("30d-label-tag");
            fake::labels_sent.clear();
            press_printer();
            answered("");
            CHECK(fake::labels_sent == std::vector<uint32_t>{id} && on_card(i18n::tr(i18n::kLabelSent)));
            shot("30e-label-tag-sent");
            ui::close_card();
            state::update([](state::Common &s) { s.nfc.present = false; });
            run(300);
            core::Spool back = before;
            CHECK(fake::invent->update(back, 1) == core::Result::Ok);
        }
        fake::label_on = false;
        ui::show_spool_card(id);
        run(300);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kSpoolEmpty)));
        CHECK(on_card(i18n::tr(i18n::kEmptyAsk)) && !fake::invent->find(id)->archived);
        state::update([](state::Common &s) { s.scale.connected = s.scale.calibrated = s.scale.stable = true; s.scale.grams = 0; });
        run(600);
        CHECK(on_card(i18n::tr(i18n::kEmptyPut)));
        state::update([](state::Common &s) { s.scale.grams = 640; });   // too heavy for an empty spool
        run(600);
        CHECK(on_card(i18n::tr(i18n::kEmptyPut)));
        shot("31-empty-question");
        state::update([](state::Common &s) { s.scale.grams = 163.3f; });
        run(600);
        CHECK(on_card("163 g"));
        shot("31-empty-weighed");
        state::update([](state::Common &s) { s.scale.stable = false; s.scale.grams = 171; });   // tapping shakes the scale
        CHECK(tap(ui::g_card, i18n::tr(i18n::kEmptyYes)));
        CHECK(fake::invent->find(id)->archived && ams::spool_in(s1) == 0);
        CHECK(fake::invent->find(id)->empty_g == 163 && fake::invent->find(id)->remaining_g() == 0);
        state::update([](state::Common &s) { const uint32_t seq = s.scale.capture_seq; s.scale = {}; s.scale.capture_seq = seq; });
        CHECK(!fake::events.empty() && fake::events.back().first == events::Kind::Empty && fake::events.back().second == id);
        shot("32-empty");
        run(8000);
        CHECK(ui::g_card == nullptr);
        fake::invent->remove(id);
    }

    // 25. "View tag" on the tag card: erase the tag. Location tag: write the address.
    reset();
    scan("04AA01");
    CHECK(fully_visible(i18n::tr(i18n::kTagView)) && tap(ui::g_card, i18n::tr(i18n::kTagView)));
    CHECK(tap(ui::g_card, i18n::tr(i18n::kEraseTag)));
    CHECK(fake::nfc_job.empty() && ui::g_card_kind == CardKind::EraseAsk && fully_visible(i18n::tr(i18n::kBack)));   // asks first
    shot("33-erase-ask");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kEraseYes)));
    CHECK(fake::nfc_job == "leeren 04AA01" && on_card(i18n::tr(i18n::kWriting)));
    state::update([](state::Common &s) {
        s.nfc.write_seq++;
        s.nfc.write_result = static_cast<uint8_t>(nfc::WriteResult::Ok);
    });
    run(600);
    CHECK(on_card(i18n::tr(i18n::kTagErased)));
    reset();
    {
        core::Location l;
        strlcpy(l.name, "Regal A", sizeof(l.name));
        strlcpy(l.tag, "04cc01", sizeof(l.tag));
        CHECK(fake::invent->put_location(l, "", 1) == core::Result::Ok);
        scan("04cc01");
        CHECK(ui::g_card_kind == ui::CardKind::Location && tap(ui::g_card, i18n::tr(i18n::kWriteTag)));
        CHECK(fake::nfc_job == "ort Regal A");
        shot("34-location-tag");
        // A stock takes one place per spool
        l.places = 12;
        CHECK(fake::invent->put_location(l, "Regal A", 1) == core::Result::Ok);
        core::Spool st;
        strlcpy(st.material, "ABS", sizeof(st.material));
        strlcpy(st.location, "Regal A", sizeof(st.location));
        st.place = 9;
        st.count = 4;
        CHECK(fake::invent->add(st, 1) == core::Result::Ok);
        reset();
        scan("04cc01");
        char line[32];
        snprintf(line, sizeof(line), "9-12: #%u ABS", static_cast<unsigned>(st.id));
        CHECK(ui::g_card_kind == ui::CardKind::Location && on_card(line));
        shot("34b-location-stock");
        ui::show_stored_card(st);
        run(300);
        CHECK(on_card("9-12"));
        shot("34c-stock-stored");
        CHECK(fake::invent->remove(st.id) == core::Result::Ok);
        // Divided up: its tag shows it, but nothing is stored there, and it is not offered either
        core::Location part;
        strlcpy(part.name, "Regal A links", sizeof(part.name));
        strlcpy(part.parent, "Regal A", sizeof(part.parent));
        CHECK(fake::invent->put_location(part, "", 1) == core::Result::Ok);
        reset();
        scan("04cc01");
        snprintf(line, sizeof(line), i18n::tr(i18n::kPlacesBelow), "Regal A");
        CHECK(ui::g_card_kind == ui::CardKind::Location && on_card(line) && !on_card(i18n::tr(i18n::kStoreScanHint)));
        shot("34d-location-divided");
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Tag && fake::invent->count_at("Regal A") == 0);
        memset(ui::g_pick_names, 0, sizeof(ui::g_pick_names));
        ui::open_loc_picker(pla, CardKind::Tag);
        run(300);
        CHECK(on_card("Regal A links"));
        for (const char *name : ui::g_pick_names) CHECK(strcmp(name, "Regal A") != 0);
        scan("04cc01");   // choosing with the tag of the divided one: says why not
        CHECK(on_card(line));
        reset();
        fake::invent->remove_location("Regal A links", 1);
        fake::invent->remove_location("Regal A", 1);
    }

    // 26. Brightness and rotation: take effect at once, stay saved, touch rotates along.
    reset();
    ui::open_settings(nullptr);
    run(300);
    shot("35-settings");
    CHECK(!ui::set_brightness(5) && ui::set_brightness(50) && fake::light == 50 && fake::nvs["bright"] == "50");
    CHECK(ui::set_rotated(true) && lv_display_get_rotation(lv_display_get_default()) == LV_DISPLAY_ROTATION_180);
    CHECK(fake::nvs["rotated"] == "1" && ui::set_rotated(false) && fake::nvs["rotated"].empty());
    // Display busy or storage failing: neither the picture nor the setting changes, and the caller hears it.
    // Saved without turning, the picture would stand on its head after the next start.
    fake_lvgl_lock_ok = false;
    CHECK(!ui::set_rotated(true) && fake::nvs["rotated"].empty());
    fake_lvgl_lock_ok = true;
    CHECK(lv_display_get_rotation(lv_display_get_default()) == LV_DISPLAY_ROTATION_0);
    fake::store_ok = false;
    CHECK(!ui::set_rotated(true) && lv_display_get_rotation(lv_display_get_default()) == LV_DISPLAY_ROTATION_0);
    fake::store_ok = true;
    CHECK(ui::set_rotated(true) && fake::nvs["rotated"] == "1" && ui::set_rotated(false));
    lv_screen_load(ui::g_main);
    run(300);

    // 27. Bambu tag on the own reader: a hint without the key, otherwise create a spool with its identifier.
    reset();
    {
        core::ndef::TagData d;
        d.format = core::ndef::Format::NoKey;
        scan("0a0b0c0d", d, false);
        CHECK(on_card(i18n::tr(i18n::kTagNoKey)) && fully_visible(i18n::tr(i18n::kNewSpool)));
        shot("36-bambu-no-key");
        d.format = core::ndef::Format::Bambu;
        strlcpy(d.material, "PLA", sizeof(d.material));
        strlcpy(d.subtype, "Basic", sizeof(d.subtype));
        strlcpy(d.brand, "Bambu Lab", sizeof(d.brand));
        strlcpy(d.uuid, "A0A1A2A3A4A5A6A7A8A9AAABACADAEAF", sizeof(d.uuid));
        d.colors[0] = 0x112233;
        d.colors[1] = 0x445566;
        d.color_count = 2;
        d.weight_g = 1000;
        scan("0a0b0c0d", d, false);
        shot("37-bambu-tag");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)));
        shot("38-bambu-new");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kUseTagData)));
        const core::Spool *s = fake::invent->find_by_tag("0a0b0c0d");
        CHECK(s != nullptr && strcmp(s->bambu, d.uuid) == 0 && s->color_count == 2 && s->label_g == 1000);
        CHECK(ui::g_card_kind == CardKind::Tag && on_card("Bambu Lab"));
        shot("39-bambu-added");
        inv::learn_bambu("0a0b0c0e", d.uuid);   // like nfc.cpp when reading the other side
        CHECK(fake::invent->find_by_tag("0a0b0c0e") == s);
        scan("0a0b0c0e", d, false);
        shot("40-other-side");
        CHECK(s != nullptr && ui::g_card_spool == s->id);
        if (s != nullptr) fake::invent->remove(s->id);
    }

    // 27b. Shelf light: a chosen spool in storage and a number searched for light up, one taken out does not.
    reset();
    fake::lights.clear();
    tap_slot(s1);
    CHECK(tap(ui::g_card, i18n::tr(i18n::kChooseSpool)));
    ui::light_if_stored(petg);                 // taken out
    CHECK(fake::lights.empty());
    ui::light_if_stored(pla);
    CHECK(fake::lights.size() == 1 && fake::lights[0] == std::pair(pla, light::Why::Find));
    {
        core::Location l;
        strcpy(l.name, "Regal Nord Oben");
        CHECK(fake::invent->put_location(l, "", 1) == core::Result::Ok);
    }
    ui::do_store(pla, "Regal Nord Oben");
    CHECK(fake::lights.size() == 2 && fake::lights[1].second == light::Why::Store);

    // 28. Two printers: switch in the header, slots and job belong to the one shown,
    // a pause of the other one brings it to the front.
    reset();
    job("RUNNING");
    state::set_configured(1, true);
    state::update_printer(1, [](state::Printer &p) {
        p.link = state::PrinterLink::Online;
        strlcpy(p.name, "Zweitdrucker mit langem Namen", sizeof(p.name));
        strlcpy(p.job_state, "RUNNING", sizeof(p.job_state));
        strlcpy(p.job_name, "Anderes Teil", sizeof(p.job_name));
        p.percent = 60;
        p.layer = 1216;
        p.total_layers = 1995;
        p.remaining_min = 13 * 60 + 38;
        p.can_write = true;
        p.unit_count = 1;
        p.units[0].id = 0;
        p.units[0].tray_count = 4;
        for (int i = 0; i < 4; i++) {
            p.units[0].trays[i].id = i;
            p.units[0].trays[i].loaded = p.units[0].trays[i].present = 1;
            strlcpy(p.units[0].trays[i].material, i == 0 ? "ABS" : "PLA", sizeof(p.units[0].trays[i].material));
            p.units[0].trays[i].rgb = 0x40a060;
        }
    });
    run(600);
    CHECK(whole_line(ui::g_main, "25 %") && find_text(ui::g_main, "Testdrucker") != nullptr);
    shot("41-two-printers");
    ams::assign(ams::key(1, 0, 0), petg);
    CHECK(tap(ui::g_main, "Testdrucker"));   // switches the printer, does not open the job
    CHECK(ui::g_card == nullptr && ui::g_shown_printer == 1);
    run(600);
    CHECK(whole_line(ui::g_main, "60 %"));
    // The slot shows the material of its spool and what is left, not the number.
    CHECK(find_text(ui::g_main, "PETG") != nullptr && find_text(ui::g_main, "#2") == nullptr);
    shot("42-second-printer");
    fake::jobs.clear();
    CHECK(tap(ui::g_main, "60 %") && ui::g_card_kind == CardKind::Job && on_card("Anderes Teil"));
    CHECK(tap(ui::g_card, i18n::tr(i18n::kJobPauseBtn)));
    CHECK(fake::jobs.size() == 1 && fake::job_printer == 1);
    state::update_printer(0, [](state::Printer &p) {   // a reply from the other printer does not count here
        p.cmd_seq++;
        strlcpy(p.last_cmd_result, "success", sizeof(p.last_cmd_result));
    });
    run(600);
    CHECK(on_card(i18n::tr(i18n::kJobSending)));
    state::update_printer(1, [](state::Printer &p) {
        p.cmd_seq++;
        strlcpy(p.last_cmd_result, "success", sizeof(p.last_cmd_result));
    });
    run(600);
    CHECK(on_card(i18n::tr(i18n::kJobAccepted)));
    ui::close_card();
    ui::reopen_slot_card(ams::key(1, 0, 0));
    CHECK(on_card("P2 A1") && on_card("Musterfilament"));
    shot("43-slot-p2");
    ui::close_card();
    scan("04AA01");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kPutInAms)));
    CHECK(ui::g_card_kind == CardKind::Picker && on_card("Zweitdrucker mit langem Namen") && on_card("Testdrucker"));
    shot("44-choose-slot");
    ui::close_card();
    job("PAUSE");
    CHECK(ui::g_shown_printer == 0 && find_text(ui::g_main, "Testdrucker") != nullptr);
    // The second one is removed while its job card is open.
    ui::show_printer(1);
    run(600);
    CHECK(tap(ui::g_main, "60 %") && ui::g_card_kind == CardKind::Job);
    state::set_configured(1, false);
    run(600);
    CHECK(ui::g_card == nullptr && ui::g_shown_printer == 0);
    CHECK(tap(ui::g_main, "Testdrucker") && ui::g_card_kind == CardKind::Job);   // same as with one printer again

    // 29. A newer version at the update source is announced, but not in the way of a running print.
    fake::update = "9.9.9";
    run(600);
    CHECK(find_text(ui::g_main, "9.9.9") == nullptr);
    job("IDLE");
    CHECK(find_text(ui::g_main, "9.9.9") != nullptr && fake::installs == 0);
    shot("45-update-found");
    fake::update.clear();
    run(600);
    CHECK(find_text(ui::g_main, "9.9.9") == nullptr);

    // 30. A weight that does not fit: question, nothing hides it, every answer reaches the scale.
    using core::weigh::Doubt;
    const auto ask = [&](Doubt d, int32_t g, int32_t expected) {
        state::update([&](state::Common &s) {
            s.scale.connected = s.scale.calibrated = s.scale.stable = true;
            s.scale.grams = g;
            s.scale.target = pla;
            s.scale.ask = static_cast<uint8_t>(d);
            s.scale.ask_seq++;
            s.scale.ask_spool = pla;
            s.scale.ask_g = g;
            s.scale.ask_expected = expected;
        });
        run(600);
    };
    const auto answered = [&] { state::update([](state::Common &s) { s.scale.ask = 0; }); run(600); };
    const auto weighed = [&](int32_t g, int32_t before, int32_t rest) {
        state::update([&](state::Common &s) {
            s.scale.ask = 0;
            s.scale.capture_seq++;
            s.scale.last_spool = pla;
            s.scale.last_g = g;
            s.scale.last_before = before;
            s.scale.last_rest = rest;
            s.scale.can_undo = true;
            s.scale.undone = s.scale.last_bag = false;
        });
        run(600);
    };
    for (const char *lang : {"de", "en"}) {
        const bool de = lang[0] == 'd';
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); s.scale.bag_g = 0; });
        i18n::set_lang(i18n::parse(lang));
        reset();
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Tag);
        ask(Doubt::Heavy, 874, 836);
        CHECK(ui::g_card_kind == CardKind::WeighAsk && on_card(de ? "38 g schwerer als erwartet" : "38 g heavier than expected"));
        CHECK(on_card("874 g") && on_card("836 g") && on_card(i18n::tr(i18n::kAskBagHint)) && !on_card(i18n::tr(i18n::kWeighBag)));
        for (i18n::Key k : {i18n::kAskOther, i18n::kAskSave}) CHECK(fully_visible(i18n::tr(k)));
        shot(de ? "46-too-heavy-de" : "46-too-heavy-en");
        tap_at(240, lv_obj_get_y(ui::g_card) + 5);               // next to the text: stays
        CHECK(ui::g_card_kind == CardKind::WeighAsk);
        answered();                                             // taken off: back to the card of the tag
        CHECK(ui::g_card_kind == CardKind::Tag);
        state::update([](state::Common &s) { s.scale.bag_g = 38; });
        ask(Doubt::Heavy, 874, 836);
        for (i18n::Key k : {i18n::kWeighBag, i18n::kAskOther, i18n::kAskSave}) CHECK(fully_visible(i18n::tr(k)));
        shot(de ? "47-too-heavy-bag-de" : "47-too-heavy-bag-en");
        fake::answer = -1;
        CHECK(tap(ui::g_card, i18n::tr(i18n::kWeighBag)) && fake::answer == static_cast<int>(scale::Answer::Bag));
        weighed(836, 612, 586);
        CHECK(ui::g_card_kind == CardKind::Weighed && on_card("836 g") && on_card("612 g") && on_card("-26 g"));
        for (i18n::Key k : {i18n::kDone, i18n::kWeighUndo, i18n::kWeighBag}) CHECK(fully_visible(i18n::tr(k)));
        shot(de ? "48-weighed-de" : "48-weighed-en");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kDone)) && ui::g_card_kind == CardKind::Tag);   // tag still on the reader
        ask(Doubt::Light, 84, -1);
        CHECK(on_card(i18n::tr(i18n::kAskLight)) && !on_card(i18n::tr(i18n::kAskExpected)) && !on_card(i18n::tr(i18n::kWeighBag)));
        shot(de ? "49-too-light-de" : "49-too-light-en");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kAskDrop)) && fake::answer == static_cast<int>(scale::Answer::Drop));
        answered();
        CHECK(ui::g_card_kind == CardKind::Tag);
        ask(Doubt::Light, 84, -1);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kAskSave)) && fake::answer == static_cast<int>(scale::Answer::Save));
        answered();
    }
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    i18n::set_lang(i18n::Lang::De);

    // A card opened on top of the question does not lose it.
    reset();
    ask(Doubt::Heavy, 874, 836);
    ui::open_weigh_card(nullptr);
    run(600);
    CHECK(ui::g_card_kind == CardKind::WeighList);
    ui::close_card();
    run(600);
    CHECK(ui::g_card_kind == CardKind::WeighAsk);
    // A different spool: its number, then the scale knows.
    CHECK(tap(ui::g_card, i18n::tr(i18n::kAskOther)) && fake::answer == static_cast<int>(scale::Answer::Other));
    answered();
    CHECK(ui::g_card_kind == CardKind::Number && on_card(i18n::tr(i18n::kWhichTitle)));
    shot("50-which-spool");
    lv_textarea_set_text(ui::g_num_ta, "2");
    ui::on_number_ok(nullptr);
    CHECK(fake::weigh_now == petg && ui::g_card == nullptr);
    ui::open_number_card(nullptr);                              // the ordinary card still opens the spool
    CHECK(on_card(i18n::tr(i18n::kNumberTitle)));
    fake::weigh_now = 0;
    lv_textarea_set_text(ui::g_num_ta, "2");
    ui::on_number_ok(nullptr);
    CHECK(fake::weigh_now == 0 && ui::g_card_kind == CardKind::Spool);

    // 31. Saved while the tag card is open: "Change" leads to undo.
    reset();
    scan("04AA01");
    CHECK(!fully_visible(i18n::tr(i18n::kWeighChange)));
    weighed(836, 612, 586);
    CHECK(ui::g_card_kind == CardKind::Tag && on_card("836 g") && fully_visible(i18n::tr(i18n::kWeighChange)));
    shot("51-saved-on-tag-card");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kWeighChange)) && ui::g_card_kind == CardKind::Weighed);
    fake::undone = 0;
    state::update([](state::Common &s) { s.scale.undone = true; s.scale.can_undo = false; });
    CHECK(tap(ui::g_card, i18n::tr(i18n::kWeighUndo)) && fake::undone == 1);
    CHECK(on_card(i18n::tr(i18n::kWeighUndone)) && find_button(ui::g_card, i18n::tr(i18n::kWeighUndo)) == nullptr && !on_card(i18n::tr(i18n::kWeighBag)));
    shot("52-undone");
    run(16000);
    CHECK(ui::g_card_kind == CardKind::Tag);                    // closes by itself
    weighed(836, 612, 586);
    CHECK(tap(ui::g_card, i18n::tr(i18n::kWeighChange)));
    fake::undo_ok = false;
    CHECK(tap(ui::g_card, i18n::tr(i18n::kWeighUndo)) && on_card(i18n::tr(i18n::kWeighUndoLate)));
    fake::undo_ok = true;

    // 31b. Weighed without an empty weight: new or opened? The others of the brand get it with one tap.
    for (const char *lang : {"de", "en"}) {
        const bool de = lang[0] == 'd';
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
        i18n::set_lang(i18n::parse(lang));
        reset();
        std::vector<uint32_t> ids;
        const auto put = [&](int32_t gross) {
            core::Spool s;
            strcpy(s.material, "PETG");
            strcpy(s.subtype, "HF");
            strcpy(s.brand, "Filamentwerk Beispielstadt");
            strcpy(s.color_name, "Moosgrün");
            s.label_g = 1000;
            s.gross_g = gross;
            s.colors[0] = 0x445522;
            s.color_count = 1;
            CHECK(fake::invent->add(s, 1) == core::Result::Ok);
            ids.push_back(s.id);
        };
        for (int32_t g : {1238, 612, 540}) put(g);
        const auto first = [&](int32_t g, int32_t full, int32_t usual, bool est = false) {
            state::update([&](state::Common &s) {
                s.scale.connected = s.scale.calibrated = s.scale.stable = true;
                s.scale.grams = g;
                s.scale.capture_seq++;
                s.scale.last_spool = ids[0];
                s.scale.last_g = g;
                s.scale.last_empty = 0;
                s.scale.last_before = s.scale.last_rest = -1;
                s.scale.can_undo = true;
                s.scale.undone = s.scale.last_bag = false;
                s.scale.first_full = full;
                s.scale.first_usual = usual;
                s.scale.first_est = est;
            });
            run(600);
        };
        first(1238, 238, 240);
        CHECK(ui::g_card_kind == CardKind::FirstWeigh && on_card(i18n::tr(i18n::kFirstAsk)));
        CHECK(on_card("1238 g") && on_card("238 g") && on_card("240 g"));
        for (i18n::Key k : {i18n::kFirstFull, i18n::kFirstOpened, i18n::kBambuLater}) CHECK(fully_visible(i18n::tr(k)));
        shot(de ? "60-new-or-opened-de" : "60-new-or-opened-en");
        tap_at(240, lv_obj_get_y(ui::g_card) + 5);               // next to the text: stays
        CHECK(ui::g_card_kind == CardKind::FirstWeigh);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kFirstFull)) && fake::first == static_cast<int>(scale::First::Full));
        run(600);
        CHECK(ui::g_card_kind == CardKind::Weighed && on_card("1238 g") && on_card("238 g"));
        char others[64], wide[64];
        snprintf(others, sizeof(others), i18n::tr(i18n::kFillOthers), 2);
        snprintf(wide, sizeof(wide), i18n::tr(i18n::kFillWide), 2);
        CHECK(fully_visible(wide) && fully_visible(i18n::tr(i18n::kDone)) && fully_visible(i18n::tr(i18n::kWeighUndo)));
        shot(de ? "61-others-too-de" : "61-others-too-en");
        CHECK(tap(ui::g_card, wide) && fake::filled == 2 && fake::invent->find(ids[1])->empty_g == 238);
        shot(de ? "62-others-done-de" : "62-others-done-en");
        run(7000);
        CHECK(ui::g_card == nullptr);

        // Nothing to compare with: opened means "not known yet"
        const auto forget = [&] {
            for (uint32_t id : ids) {
                core::Spool s = *fake::invent->find(id);
                s.empty_g = core::kUnknown;
                fake::invent->update(s, 1);
            }
        };
        forget();
        first(1238, 238, 0);
        CHECK(fully_visible(i18n::tr(i18n::kFirstOpened)) && find_button(ui::g_card, i18n::tr(i18n::kBambuLater)) == nullptr);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kFirstOpened)) && fake::first == static_cast<int>(scale::First::Later));
        CHECK(ui::g_card_kind == CardKind::Weighed && on_card(i18n::tr(i18n::kEmptyMissing)));
        shot(de ? "63-empty-unknown-de" : "63-empty-unknown-en");
        // Certainly opened: take the value of the others, here an estimate
        first(612, 0, 190, true);
        CHECK(on_card(i18n::tr(i18n::kFirstTake)) && on_card(i18n::tr(i18n::kFirstUsualEst)) && !on_card(i18n::tr(i18n::kFirstFull)));
        shot(de ? "64-take-empty-de" : "64-take-empty-en");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kUseTagData)) && fake::first == static_cast<int>(scale::First::Usual));
        // Answered in the browser: the card follows
        forget();
        first(1238, 238, 240);
        state::update([](state::Common &s) { s.scale.first_full = s.scale.first_usual = 0; });
        run(600);
        CHECK(ui::g_card_kind == CardKind::Weighed);
        // Nobody answers: it goes away, the weight is saved anyway
        first(1238, 238, 240);
        run(62000);
        CHECK(ui::g_card == nullptr);
        ui::wake_up();                                          // the display has gone dark meanwhile
        run(300);

        // Used up and weighed: its weight for the others as well
        ui::show_spool_card(ids[0]);
        run(300);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kSpoolEmpty)));
        state::update([](state::Common &s) { s.scale.grams = 236; });
        run(600);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kEmptyYes)) && ui::g_card_kind == CardKind::Stored && fully_visible(others));
        shot(de ? "65-used-up-others-de" : "65-used-up-others-en");
        CHECK(tap(ui::g_card, others) && fake::invent->find(ids[2])->empty_g == 236);
        ui::close_card();
        state::update([](state::Common &s) { s.scale.first_full = s.scale.first_usual = s.scale.last_empty = 0; s.scale.grams = 0; });
        run(600);
        ui::close_card();
        for (uint32_t id : ids) fake::invent->remove(id);
        run(300);
    }
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    i18n::set_lang(i18n::Lang::De);

    // 32. Weighing without adding a spool: empty spool from the browser's types or the user's own spools.
    reset();
    core::weigh::Empty type;
    strlcpy(type.name, "Pappspule", sizeof(type.name));
    type.g = 163;
    fake::types = {type};
    state::update([](state::Common &s) { s.scale.grams = 575; s.scale.target = 0; });
    ui::on_scale_line(nullptr);
    run(600);
    CHECK(ui::g_card_kind == CardKind::Weight && ui::g_net_label == nullptr);
    for (i18n::Key k : {i18n::kTare, i18n::kNetPick, i18n::kCalibrateShort, i18n::kClose}) CHECK(fully_visible(i18n::tr(k)));
    shot("53-scale");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kNetPick)) && on_card("Pappspule: 163 g"));
    shot("54-empty-spools");
    CHECK(tap(ui::g_card, "Pappspule: 163 g") && ui::g_card_kind == CardKind::Weight && on_card("Filament: 412 g"));
    shot("55-net");
    state::update([](state::Common &s) { s.scale.grams = 100; });
    run(600);
    CHECK(!on_card("Filament: -63 g"));                         // less than the empty spool: nothing to show
    ui::open_weight_card(nullptr);
    CHECK(ui::g_net_label == nullptr);                          // opened anew: nothing is subtracted
    fake::types.clear();

    // 33. Calibration ends with a check.
    ui::open_calibrate_card(nullptr);
    lv_textarea_set_text(ui::g_cal_ta, "1000");
    state::update([](state::Common &s) { s.scale.grams = 1001; });
    ui::on_cal_ref(nullptr);
    run(600);
    CHECK(ui::g_card_kind == CardKind::CalCheck && on_card("1001 g") && fully_visible(i18n::tr(i18n::kCalFits)));
    shot("56-calibration-check");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kCalAgain)) && ui::g_card_kind == CardKind::Calibrate);
    ui::close_card();

    // 34. Self-diagnosis: one line, a tap says what helps.
    using core::health::Finding;
    const auto line = [&](i18n::Key k) { run(600); return find_text(ui::g_main, i18n::tr(k)) != nullptr; };
    state::update([](state::Common &s) { s.nfc.reader = state::NfcReader::NotFound; });
    CHECK(line(i18n::kDiagReader));
    shot("57-reader-missing");
    CHECK(tap(ui::g_main, i18n::tr(i18n::kDiagReader)) && ui::g_card_kind == CardKind::Diag && on_card(i18n::tr(i18n::kDiagReaderFix)));
    shot("58-reader-missing-card");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kShowScale)) && ui::g_card_kind == CardKind::Weight);
    ui::close_card();
    state::update([](state::Common &s) {
        s.nfc.reader = state::NfcReader::Ready;
        s.scale.grams = -640;
        s.scale.finding = static_cast<uint8_t>(Finding::ScaleOffZero);
    });
    run(600);
    ui::on_scale_line(nullptr);
    run(300);
    CHECK(on_card(i18n::tr(i18n::kDiagZeroFix)) && tap(ui::g_card, i18n::tr(i18n::kTare)) && ui::g_card_kind == CardKind::Weight);
    ui::close_card();
    for (const auto &[f, k] : {std::pair{Finding::ScaleLoose, i18n::kDiagLoose}, {Finding::ScaleRestless, i18n::kDiagRestless}}) {
        state::update([f](state::Common &s) { s.scale.finding = static_cast<uint8_t>(f); });
        CHECK(line(k));
    }
    state::update([](state::Common &s) { s.scale.finding = 0; s.scale.calibrated = false; });
    run(600);
    ui::on_scale_line(nullptr);
    run(300);
    CHECK(tap(ui::g_card, i18n::tr(i18n::kCalibrateShort)) && ui::g_card_kind == CardKind::Calibrate);
    ui::close_card();
    state::update([](state::Common &s) { s.scale.calibrated = true; s.scale.grams = 0; });
    run(600);
    ui::on_scale_line(nullptr);
    CHECK(ui::g_card_kind == CardKind::Weight);
    ui::close_card();

    // 35. Nozzles: L and R mark the slots that are loaded. A print that needs more than is on the spool warns.
    reset();
    state::update([](state::Common &s) { s.scale = {}; });
    run(600);
    state::update_printer(0, [&](state::Printer &p) {
        p.nozzle_slot[0] = s1;
        p.nozzle_slot[1] = ams::key(0, 0, 1);
        p.active_slot = s1;
        strlcpy(p.job_state, "RUNNING", sizeof(p.job_state));
        p.percent = 60;
        p.short_count = 2;
        p.shorts[0] = {petg, s1, 85, 0};
        p.shorts[1] = {pla, ams::key(0, 0, 1), 20, 500};
    });
    ams::assign(s1, petg);
    run(600);
    const auto exact = [&](lv_obj_t *o, const char *text) {
        const auto find = [&](auto &&self, lv_obj_t *x) -> lv_obj_t * {
            if (lv_obj_check_type(x, &lv_label_class) && !lv_obj_is_hidden(x) && strcmp(lv_label_get_text(x), text) == 0) return x;
            for (uint32_t i = 0; i < lv_obj_get_child_count(x); i++) {
                if (lv_obj_t *f = self(self, lv_obj_get_child(x, i))) return f;
            }
            return nullptr;
        };
        return find(find, o);
    };
    lv_area_t mark;
    for (const char *t : {"L", "R"}) CHECK(exact(ui::g_main, t) != nullptr && visible_area(exact(ui::g_main, t), mark));
    CHECK(find_text(ui::g_main, "Spule #2 reicht nicht, es fehlen 85 g  (+1)") != nullptr);
    shot("60-short");
    // Firmware update: the notice is drawn by the display task. The task that writes the update has too
    // little stack for a view as deeply nested as this one (crash of 0.41.2).
    {
        const auto notice = []() { return find_text(lv_layer_top(), i18n::tr(i18n::kUpdating)) != nullptr; };
        CHECK(levels(ui::g_main) == 8);
        g_watch_drawing = true;
        ui::update_begin();
        CHECK(g_drawn_elsewhere == 0 && ui::g_update_shown && fake_lvgl_stopped && notice() && g_waited_ms <= 100);
        g_watch_drawing = false;
        shot("60-short-update");
        ui::update_end();
        CHECK(!fake_lvgl_stopped && !notice());
        // The display task does not get to it: the update goes on after 2 s, the display stands still all
        // the same, and what was asked for does not stop it later.
        g_display_hangs = true;
        g_waited_ms = 0;
        ui::update_begin();
        CHECK(g_waited_ms == 2000 && fake_lvgl_stopped && notice());
        g_display_hangs = false;
        ui::update_end();
        run(600);
        CHECK(!fake_lvgl_stopped && !notice());
    }
    CHECK(tap(ui::g_main, "Spule #2 reicht nicht"));
    CHECK(ui::g_card_kind == CardKind::Short && on_card("85 g") && on_card("0 g") && on_card(i18n::tr(i18n::kShortHint)));
    CHECK(on_card("Spule #1 wird leer, Ersatz ist im AMS") && fully_visible(i18n::tr(i18n::kShortSlot)));
    shot("61-short-card");
    CHECK(tap(ui::g_card, i18n::tr(i18n::kShortSlot)) && ui::g_card_kind == CardKind::Slot && ui::g_card_slot == s1);
    ui::close_card();
    state::update_printer(0, [&](state::Printer &p) {
        p.short_count = 1;
        p.shorts[0] = p.shorts[1];
    });
    run(600);
    CHECK(tap(ui::g_main, "Spule #1 wird leer") && on_card("Auto-Refill") && on_card("500 g"));
    shot("62-short-refill");
    ui::close_card();
    state::update_printer(0, [&](state::Printer &p) {
        p.short_count = 0;
        p.nozzle_slot[0] = p.nozzle_slot[1] = p.active_slot = 0xFFFF;
        strlcpy(p.job_state, "IDLE", sizeof(p.job_state));
    });
    run(600);
    CHECK(exact(ui::g_main, "L") == nullptr && find_text(ui::g_main, "wird leer") == nullptr);

    // 36. Settings: tiles, one page each; what a page shows follows the state while it is open.
    state::update([](state::Common &s) {
        s.scale.connected = s.scale.calibrated = s.scale.stable = true;
        s.scale.grams = 0;
        strlcpy(s.net.ssid, "Beispielnetz", sizeof(s.net.ssid));
        strlcpy(s.net.ip, "192.0.2.10", sizeof(s.net.ip));
        s.net.rssi = -52;
    });
    for (const char *lang : {"de", "en"}) {
        const bool de = lang[0] == 'd';
        const auto name = [&](const char *n) { static char b[48]; snprintf(b, sizeof(b), "%s-%s", n, lang); return b; };
        i18n::set_lang(de ? i18n::Lang::De : i18n::Lang::En);
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
        ui::open_settings(nullptr);
        run(300);
        for (i18n::Key k : {i18n::kSetDisplay, i18n::kScale, i18n::kSetNetwork, i18n::kDevice}) CHECK(whole_line(ui::g_settings, i18n::tr(k)));
        CHECK(find_text(ui::g_settings, i18n::tr(i18n::kSetAllFine)) != nullptr);
        shot(name("63-settings"));
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kSetDisplay)) && find_button(ui::g_settings, "Deutsch") != nullptr);
        shot(name("64-settings-display"));
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kBack)) && tap(ui::g_settings, i18n::tr(i18n::kScale)));
        shot(name("65-settings-scale"));
        state::update([](state::Common &s) { s.scale.grams = 812; });
        run(600);
        CHECK(find_text(ui::g_settings, "812 g") != nullptr);
        state::update([](state::Common &s) { s.scale.grams = 0; });
        CHECK(ui::ask_second() && tap(ui::g_settings, i18n::tr(i18n::kSetNoAsk)) && !ui::ask_second() && fake::nvs["ask_second"] == "0");
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kSetAsk)) && ui::ask_second() && fake::nvs["ask_second"] == "1");
        CHECK(ui::ask_place() && ui::set_ask_place(false) && !ui::ask_place() && fake::nvs["ask_place"] == "0" && ui::set_ask_place(true));
        fake::store_ok = false;
        CHECK(!ui::set_ask_place(false) && ui::ask_place());
        fake::store_ok = true;
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kBack)) && tap(ui::g_settings, i18n::tr(i18n::kSetNetwork)));
        CHECK(find_text(ui::g_settings, "http://192.0.2.10") != nullptr && find_text(ui::g_settings, "Beispielnetz") != nullptr);
        shot(name("66-settings-network"));
        const int rejoined = fake::rejoined;
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kSetRejoin)) && fake::rejoined == rejoined + 1);
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kBack)) && tap(ui::g_settings, i18n::tr(i18n::kDevice)));
        char place[80];
        snprintf(place, sizeof(place), "ota_1:  %s, %s", UI_VERSION, i18n::tr(i18n::kSlotActive));
        CHECK(find_text(ui::g_settings, place) != nullptr);
        snprintf(place, sizeof(place), "ota_0:  0.39.0, %s", i18n::tr(i18n::kSlotReady));
        CHECK(find_text(ui::g_settings, place) != nullptr);
        shot(name("67-settings-device"));
        // Update: search, found, connecting; no button that would do nothing or harm.
        const int searches = fake::searches, installs = fake::installs;
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kSetSearch)) && fake::searches == searches + 1);
        fake::search.phase = updater::Phase::Checking;
        run(600);
        CHECK(find_text(ui::g_settings, i18n::tr(i18n::kUpdChecking)) != nullptr && find_button(ui::g_settings, i18n::tr(i18n::kSetSearch)) == nullptr);
        fake::search.phase = updater::Phase::Available;
        fake::search.version = "9.9.9";
        fake::printing = true;
        run(600);
        CHECK(find_button(ui::g_settings, i18n::tr(i18n::kUpdateInstall)) == nullptr && find_text(ui::g_settings, i18n::tr(i18n::kUpdNotNow)) != nullptr);
        fake::printing = false;
        run(600);
        shot(name("68-settings-update"));
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kUpdateInstall)) && fake::installs == installs + 1);
        fake::search.phase = updater::Phase::Installing;
        run(600);
        CHECK(find_text(ui::g_settings, i18n::tr(i18n::kUpdConnecting)) != nullptr && find_button(ui::g_settings, i18n::tr(i18n::kUpdateInstall)) == nullptr &&
              find_button(ui::g_settings, i18n::tr(i18n::kRestart)) == nullptr);
        shot(name("69-settings-installing"));
        fake::search.phase = updater::Phase::Failed;
        run(600);
        CHECK(find_text(ui::g_settings, i18n::tr(i18n::kUpdFailed)) != nullptr && find_button(ui::g_settings, i18n::tr(i18n::kSetSearch)) != nullptr);
        fake::search = {};
        run(600);
        CHECK(tap(ui::g_settings, i18n::tr(i18n::kBack)) && tap(ui::g_settings, i18n::tr(i18n::kBack)) && lv_screen_active() == ui::g_main);
    }
    i18n::set_lang(i18n::Lang::De);
    state::update([&](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
    // The line about a new version leads straight to its page.
    fake::update = "9.9.9";
    run(600);
    CHECK(tap(ui::g_main, "9.9.9") && ui::g_page == ui::Page::Device);
    fake::update.clear();
    lv_screen_load(ui::g_main);
    run(600);

    // 37. Two tags per spool: after the first one the display asks for the other side.
    reset();
    core::ndef::TagData data;
    data.format = core::ndef::Format::OpenSpool;
    strlcpy(data.material, "PETG", sizeof(data.material));
    strlcpy(data.brand, "Tagmarke", sizeof(data.brand));
    data.colors[0] = 0x3355aa;
    data.color_count = 1;
    const auto count = [] { return fake::invent->all().size(); };
    {
        const size_t before = count();
        scan("04dd01", data);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kUseTagData)));
        const core::Spool *n = fake::invent->find_by_tag("04dd01");
        CHECK(n != nullptr && ui::g_card_kind == CardKind::SecondTag && on_card(i18n::tr(i18n::kSecondTitle)) && fully_visible(i18n::tr(i18n::kDone)));
        shot("70-second-tag");
        const uint32_t id = n != nullptr ? n->id : 0;
        scan("04dd01", data);                          // the same side once more
        CHECK(ui::g_card_kind == CardKind::SecondTag);
        state::update([&](state::Common &s) { s.scale.grams = 700; s.scale.capture_seq++; s.scale.last_spool = id; s.scale.last_g = 700; });
        run(600);
        CHECK(ui::g_card_kind == CardKind::SecondTag);   // weighed meanwhile: the question stays
        state::update([](state::Common &s) { s.scale.grams = 0; });
        run(600);
        CHECK(ui::g_card_kind == CardKind::SecondTag);   // turning the spool lifts it off: no question about its place
        // An unknown tag may also be the next new spool: ask instead of linking it (F4 of the review, 0.44.12).
        scan("04dd02");
        CHECK(ui::g_card_kind == CardKind::SecondAsk && fake::invent->find_by_tag("04dd02") == nullptr && staging::info().spool == 0);
        CHECK(fully_visible(i18n::tr(i18n::kSecondYes)) && fully_visible(i18n::tr(i18n::kSecondNo)));
        shot("71a-second-tag-ask");
        scan("04dd02");                                // lost and found again
        CHECK(ui::g_card_kind == CardKind::SecondAsk);
        scan("04dd01", data);                          // turned back: the question stays
        CHECK(ui::g_card_kind == CardKind::SecondAsk && ui::g_card_spool == id);
        fake::scale_here = 0;
        CHECK(tap(ui::g_card, i18n::tr(i18n::kSecondYes)) && fake::scale_here == id);
        run(600);
        CHECK(fake::invent->find_by_tag("04dd02") != nullptr && fake::invent->find_by_tag("04dd02")->id == id && count() == before + 1);
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == id && on_card("Zweiter Tag mit Spule"));
        shot("71-second-tag-linked");
        scan("04dd01", data);
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == id && !on_card("Zweiter Tag"));
        // Without the second one: "Done", or the card closes by itself after a minute.
        scan("04dd03");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kNewLike)));
        CHECK(ui::g_card_kind == CardKind::SpoolPick && on_card(i18n::tr(i18n::kPickTemplate)));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)) && ui::g_card_kind == CardKind::NewSpool);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewLike)) && tap(ui::g_card, "PETG  ·  Tagmarke"));
        const core::Spool *copy = fake::invent->find_by_tag("04dd03");
        CHECK(copy != nullptr && copy->id != id && strcmp(copy->brand, "Tagmarke") == 0 && copy->colors[0] == 0x3355aa && copy->gross_g < 0 &&
              copy->tags[0][0] == '\0' && count() == before + 2);
        CHECK(ui::g_card_kind == CardKind::SecondTag && tap(ui::g_card, i18n::tr(i18n::kDone)) && ui::g_card_kind == CardKind::Tag);
        if (copy != nullptr) fake::invent->remove(copy->id);
        // The next new spool without "Done": "No" leads to the card of its own tag, the first spool stays as it is.
        scan("04dd07", data);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kUseTagData)) && ui::g_card_kind == CardKind::SecondTag);
        scan("04dd08");
        CHECK(ui::g_card_kind == CardKind::SecondAsk && tap(ui::g_card, i18n::tr(i18n::kSecondNo)));
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == 0 && on_card("04dd08") && fake::invent->find_by_tag("04dd08") == nullptr);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, "PETG"));
        {
            const core::Spool *first = fake::invent->find_by_tag("04dd07"), *next = fake::invent->find_by_tag("04dd08");
            CHECK(first != nullptr && next != nullptr && first->id != next->id && first->tags[0][0] == '\0');
            if (next != nullptr) fake::invent->remove(next->id);
            if (first != nullptr) fake::invent->remove(fake::invent->find_by_tag("04dd07")->id);
        }
        CHECK(ui::g_card_kind == CardKind::SecondTag && tap(ui::g_card, i18n::tr(i18n::kDone)));
        // A tag that belongs to another spool is handled as always.
        scan("04dd04", data);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kUseTagData)) && ui::g_card_kind == CardKind::SecondTag);
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == pla && fake::invent->find(pla)->tags[0][0] == '\0');
        fake::invent->remove(fake::invent->find_by_tag("04dd04")->id);
        // Switched off: straight to the card of the spool.
        CHECK(ui::set_ask_second(false));
        scan("04dd05", data);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kUseTagData)) && ui::g_card_kind == CardKind::Tag);
        fake::invent->remove(fake::invent->find_by_tag("04dd05")->id);
        CHECK(ui::set_ask_second(true));
        scan("04dd06", data);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kUseTagData)) && ui::g_card_kind == CardKind::SecondTag);
        run(59000);
        CHECK(ui::g_card_kind == CardKind::SecondTag);
        run(2000);
        CHECK(ui::g_card_kind == CardKind::Tag);   // the tag is still there (U5)
        fake::invent->remove(fake::invent->find_by_tag("04dd06")->id);

        // 38. A new spool like one that is used up: those come first, with everything but the weight and the tag.
        core::Spool old = *fake::invent->find(id);
        old.archived = true;
        old.nozzle_min_c = 230;
        old.nozzle_max_c = 250;
        old.empty_g = 210;
        CHECK(fake::invent->update(old, 1) == core::Result::Ok);
        scan("04dd07");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)));
        shot("72-new-spool");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewFromSlot)));
        shot("72-new-from-slot");
        {   // Slot 3 is empty: it keeps its place, but there is nothing to take over.
            const size_t before = count();
            const char *in_row[] = {"A1\nPETG", "A2\nPLA", "A3\n-", "A4\n?"};
            int x = 0;
            for (const char *t : in_row) {
                lv_obj_t *l = find_button(ui::g_card, t);
                CHECK(l != nullptr);
                if (l == nullptr) continue;
                lv_area_t a;
                lv_obj_get_coords(lv_obj_get_parent(l), &a);
                CHECK(a.x1 > x && (x == 0 || a.x1 - x < 12));   // next to each other, in order
                x = a.x2;
            }
            CHECK(tap(ui::g_card, "A3\n-") && tap(ui::g_card, "A4\n?"));
            CHECK(ui::g_card_kind == CardKind::NewFromSlot && count() == before);
        }
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)) && ui::g_card_kind == CardKind::NewSpool);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewLike)) && on_card(i18n::tr(i18n::kPickUsedUp)));
        shot("73-template");
        CHECK(tap(ui::g_card, "PETG  ·  Tagmarke"));
        copy = fake::invent->find_by_tag("04dd07");
        CHECK(copy != nullptr && !copy->archived && copy->nozzle_max_c == 250 && copy->empty_g == 210);
        const uint32_t fresh = copy != nullptr ? copy->id : 0;
        fake::invent->remove(id);

        // 39. Facts on the card: how full, nozzle, dried, used. Little left: orange.
        core::Spool f = *fake::invent->find(fresh);
        f.gross_g = 330;
        f.dried = time(nullptr);
        f.used_at = time(nullptr) - 86400;
        CHECK(fake::invent->update(f, time(nullptr)) == core::Result::Ok);
        ui::close_card();
        core::ndef::TagData blank;
        blank.format = core::ndef::Format::Blank;
        scan("04dd07", blank);
        CHECK(on_card("Düse 230-250 °C  ·  getrocknet heute  ·  benutzt gestern") && on_card("120 g"));
        for (const char *t : {"Einlagern", "Fach wählen", "Spule ist leer", "Tag beschreiben"}) CHECK(fully_visible(t));
        CHECK(whole_line(ui::g_card, "Düse 230-250"));
        shot("74-facts-low");

        // 40. View tag: what is on it, does it match, write and erase.
        state::update([](state::Common &s) { s.nfc.tag.format = core::ndef::Format::Url; });
        ui::show_tag_card(state::read([](const state::Common &s) { return s.nfc; }));
        run(100);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kTagView)) && ui::g_card_kind == CardKind::TagView);
        CHECK(on_card("NTAG215") && on_card(i18n::tr(i18n::kFmtUrl)));
        for (i18n::Key k : {i18n::kWriteTag, i18n::kEraseTag, i18n::kBack}) CHECK(fully_visible(i18n::tr(k)));
        data.nozzle_min_c = 230;
        data.nozzle_max_c = 250;
        CHECK(tap(ui::g_card, i18n::tr(i18n::kWriteTag)));
        state::update([&](state::Common &s) { s.nfc.tag = data; s.nfc.write_seq++; s.nfc.write_result = static_cast<uint8_t>(nfc::WriteResult::Ok); });
        run(600);
        CHECK(on_card("OpenSpool") && on_card("Stimmt mit Spule") && on_card(i18n::tr(i18n::kWriteOk)));
        shot("75-tag-view");
        data.colors[0] = 0x00ff00;
        strlcpy(data.material, "PLA", sizeof(data.material));
        state::update([&](state::Common &s) { s.nfc.tag = data; });
        ui::on_tag_view(nullptr);
        CHECK(on_card("Material, Farbe"));
        data.format = core::ndef::Format::Spulwart;
        data.spool_id = 77;
        state::update([&](state::Common &s) { s.nfc.tag = data; });
        ui::on_tag_view(nullptr);
        CHECK(on_card("Gehört laut Inhalt zu Spule #77."));
        shot("76-tag-view-other");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)) && ui::g_card_kind == CardKind::Tag);
        // Unknown tag that cannot be written: only looking.
        data.format = core::ndef::Format::Other;
        strlcpy(data.material, "PETG", sizeof(data.material));
        scan("04dd08", data, false);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kTagView)) && find_button(ui::g_card, i18n::tr(i18n::kEraseTag)) == nullptr &&
              find_button(ui::g_card, i18n::tr(i18n::kWriteTag)) == nullptr);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)) && ui::g_card_kind == CardKind::Tag && on_card(i18n::tr(i18n::kTagUnknown)));

        // 41. Existing spool for a tag while one is on the scale: the one with this weight first.
        f.gross_g = 612;
        f.tag[0] = '\0';
        CHECK(fake::invent->update(f, 1) == core::Result::Ok);
        const uint32_t far = add_spool("ABS", "", "Schwermarke", "", 0x999999, "", 0, "", false);
        state::update([](state::Common &s) { s.scale.stable = true; s.scale.grams = 615; });
        run(300);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kExistingSpool)) && on_card(i18n::tr(i18n::kPickFits)));
        CHECK(!ui::g_pick.empty() && ui::g_pick[0].id == fresh);
        shot("77-fits-weight");
        // Just added in the browser and then scanned: at the top and marked, not on the last page.
        const uint32_t added = add_spool("PETG", "", "Schwermarke", "", 0x999999, "", 0, "", false);
        const auto added_at = [](uint32_t id, int64_t t) { const_cast<core::Spool *>(fake::invent->find(id))->created = t; };
        added_at(added, time(nullptr) - 60);
        added_at(fresh, 1);
        added_at(far, 1);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)) && tap(ui::g_card, i18n::tr(i18n::kExistingSpool)));
        CHECK(!ui::g_pick.empty() && ui::g_pick[0].id == added && ui::g_pick[0].fresh && ui::g_pick[1].id == fresh);
        CHECK(on_card(i18n::tr(i18n::kPickNew)) && on_card(i18n::tr(i18n::kPickFits)));
        shot("77b-just-added");
        fake::invent->remove(added);
        ui::close_card();
        fake::invent->remove(far);
        state::update([](state::Common &s) { s.scale.grams = 0; });
        run(600);

        // 42. Weighed and lifted off: where does it go? Only if that is open.
        core::Location shelf;
        strlcpy(shelf.name, "Regal B", sizeof(shelf.name));
        CHECK(fake::invent->put_location(shelf, "", 1) == core::Result::Ok);
        const auto weigh = [&](uint32_t spool) {
            ui::close_card();
            state::update([&](state::Common &s) { s.scale.grams = 612; s.scale.capture_seq++; s.scale.last_spool = spool; s.scale.last_g = 612; });
            run(600);
            state::update([](state::Common &s) { s.scale.grams = 1; });
            run(600);
        };
        weigh(fresh);
        CHECK(ui::g_card_kind == CardKind::LocPicker && ui::g_card_spool == fresh && fully_visible(i18n::tr(i18n::kPutInAms)));
        shot("78-ask-place");
        run(31000);
        CHECK(ui::g_card == nullptr);
        weigh(pla);                                       // has its place
        CHECK(ui::g_card_kind != CardKind::LocPicker);
        ams::assign(s1, fresh);
        weigh(fresh);                                     // is in the AMS
        CHECK(ui::g_card_kind != CardKind::LocPicker);
        fake::slots.clear();
        CHECK(ui::set_ask_place(false));
        weigh(fresh);
        CHECK(ui::g_card_kind != CardKind::LocPicker);
        CHECK(ui::set_ask_place(true));
        weigh(fresh);
        CHECK(ui::g_card_kind == CardKind::LocPicker && tap(ui::g_card, i18n::tr(i18n::kPutInAms)) && ui::g_card_kind == CardKind::Picker);
        ui::close_card();
        run(16000);
        // Opened by hand it stays.
        ui::open_loc_picker(fresh);
        run(20000);
        CHECK(ui::g_card_kind == CardKind::LocPicker);
        ui::close_card();
        fake::invent->remove_location("Regal B", 1);
        fake::invent->remove(fresh);
    }

    // 43. First dimmer, then off; a touch in the dimmed seconds keeps the display on.
    reset();
    CHECK(ui::set_brightness(80) && ui::set_screen_off(60));
    tap_at(5, 200);
    CHECK(fake::light == 80);
    run(43000);
    CHECK(fake::light == 80);
    run(4000);
    CHECK(fake::light == 20 && !ui::g_asleep);
    tap_at(5, 200);
    run(300);
    CHECK(fake::light == 80);
    run(47000);
    CHECK(fake::light == 20 && !ui::g_asleep);
    run(15000);
    CHECK(fake::light == 0 && ui::g_asleep);
    tap_at(5, 200);
    CHECK(fake::light == 80 && !ui::g_asleep);
    CHECK(ui::set_screen_off(0));
    run(120000);
    CHECK(fake::light == 80);

    // 44. Wi-Fi came over USB and there is no password yet: address and code for the browser, until it is set.
    reset();
    {
        const auto shows = [](const char *text) { return find_text(ui::g_content, text) != nullptr; };
        state::update([](state::Common &s) { strlcpy(s.net.setup_code, "ab3cd4ef", sizeof(s.net.setup_code)); });
        run(1500);
        CHECK(shows(i18n::tr(i18n::kFinishTitle)) && shows("Code: ab3cd4ef"));
        shot("79-finish-setup");
        state::update([](state::Common &s) { s.net.setup_code[0] = '\0'; });
        run(1500);
        CHECK(!shows(i18n::tr(i18n::kFinishTitle)));
    }

    // 45. Scrolling a long card over a full main view.
    reset();
    {
        state::update_printer(0, [](state::Printer &p) {
            p.unit_count = 4;
            for (int u = 0; u < 4; u++) {
                p.units[u].id = u;
                p.units[u].tray_count = 4;
                for (int i = 0; i < 4; i++) p.units[u].trays[i].id = i;
            }
        });
        for (int u = 0; u < 4; u++) {
            for (int i = 0; i < 4; i++) set_tray(u, i, i % 2 ? "PETG" : "PLA", 0x2255cc + 0x301000 * i, 1);
        }
        const auto name = [](int i) { return "Regal Nr. " + std::to_string(i); };
        for (int i = 1; i <= 14; i++) {
            core::Location l;
            strlcpy(l.name, name(i).c_str(), sizeof(l.name));
            CHECK(fake::invent->put_location(l, "", 1) == core::Result::Ok);
        }
        scan("04AA01");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kStore)) && ui::g_card_kind == CardKind::LocPicker);
        run(1000);
        printf("Scrolling a long card: %.2f ms per picture\n", scroll_ms(ui::g_card_body));
        // With the finger: the text moves, the buttons and the X stay, nothing is tapped, and the pictures are counted.
        lv_obj_scroll_to_y(ui::g_card_body, 0, LV_ANIM_OFF);
        const uint32_t drawn = ui::scrolling().pictures;
        g_at = {240, 230};
        g_down = true;
        run(60);
        for (int y = 230; y > 100; y -= 5) {
            g_at.y = y;
            run(20);
        }
        g_down = false;
        run(1500);
        CHECK(ui::g_card_kind == CardKind::LocPicker && lv_obj_get_scroll_y(ui::g_card_body) > 80);
        CHECK(ui::scrolling().pictures > drawn + 15 && fully_visible(i18n::tr(i18n::kBack)) && fully_visible(LV_SYMBOL_CLOSE));
        shot("80-long-card-scrolled");
        for (int i = 1; i <= 14; i++) CHECK(fake::invent->remove_location(name(i).c_str(), 1) == core::Result::Ok);
        ui::close_card();
        // All slots of four AMS on one card, without scrolling.
        scan("04AA01");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPutInAms)));
        for (const char *t : {"A1\nPLA", "D4\nPETG"}) CHECK(fully_visible(t));
        shot("80-slots-of-four-ams");
        scan("04dd09");
        ui::close_card();
        scan("04dd09");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)) && tap(ui::g_card, i18n::tr(i18n::kNewFromSlot)));
        for (const char *t : {"A1\nPLA", "D4\nPETG"}) CHECK(fully_visible(t));
        shot("80-new-from-four-ams");
        ui::close_card();
        state::update_printer(0, [](state::Printer &p) { p.unit_count = 1; });
    }

    // 46. A card must not vanish while the user is busy with it.
    reset();
    {
        const auto lifted = [] { state::update([](state::Common &s) { s.nfc.present = false; }); };
        const auto weight = [](uint32_t spool) {
            state::update([&](state::Common &s) { s.scale.grams = 836; s.scale.capture_seq++; s.scale.last_spool = spool; s.scale.last_g = 836; });
            run(600);
        };
        // The tag card stays 30 s after the tag is gone, and 30 s after the last touch.
        scan("04AA01");
        lifted();
        run(20000);
        CHECK(ui::g_card_kind == CardKind::Tag);
        tap_at(240, lv_obj_get_y(ui::g_card) / 2);   // beside the card
        CHECK(ui::g_card_kind == CardKind::Tag);
        run(25000);
        CHECK(ui::g_card_kind == CardKind::Tag);
        run(6000);
        CHECK(ui::g_card == nullptr);
        // A tap just below a button changes nothing, one on the text closes the card.
        scan("04AA01");
        lv_area_t a;
        lv_obj_get_coords(ui::g_card, &a);
        tap_at((a.x1 + a.x2) / 2, a.y2 - 5);
        CHECK(ui::g_card_kind == CardKind::Tag);
        tap_at((a.x1 + a.x2) / 2, a.y1 + 5);
        CHECK(ui::g_card == nullptr);
        // Choosing: no tap beside the rows closes it, the same tag found again neither, and it waits.
        scan("04AA01");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPutInAms)) && ui::g_card_kind == CardKind::Picker);
        lv_obj_get_coords(ui::g_card, &a);
        tap_at((a.x1 + a.x2) / 2, a.y1 + 5);
        CHECK(ui::g_card_kind == CardKind::Picker);
        lifted();
        run(600);
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Picker && ui::g_card_spool == pla);
        lifted();
        run(120000);
        CHECK(ui::g_card_kind == CardKind::Picker);
        // A weight saved meanwhile waits until the user is done.
        weight(pla);
        CHECK(ui::g_card_kind == CardKind::Picker);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)));
        run(600);
        CHECK(ui::g_card_kind == CardKind::Tag && on_card("836 g"));
        ui::close_card();
        state::update([](state::Common &s) { s.scale.grams = 0; });
        run(600);
        // Another spool is something new.
        scan("04AA01");
        scan("04AA02");
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == petg);
        // New spool: the list of materials and the one to pick from survive a second look at the tag.
        scan("04dd0a");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewSpool)));
        scan("04dd0a");
        CHECK(ui::g_card_kind == CardKind::NewSpool);
        lv_obj_t *head = find_text(ui::g_card, i18n::tr(i18n::kNewSpoolTitle));
        CHECK(head != nullptr);
        if (head != nullptr) lv_obj_get_coords(head, &a);
        tap_at(a.x1 + 10, (a.y1 + a.y2) / 2);
        CHECK(ui::g_card_kind == CardKind::NewSpool);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kNewLike)) && ui::g_card_kind == CardKind::SpoolPick);
        scan("04dd0a");
        CHECK(ui::g_card_kind == CardKind::SpoolPick);
        ui::close_card();
        // The question opened from the tag stays, opened by its number the tag brings its card.
        scan("04AA01");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kSpoolEmpty)) && ui::g_card_kind == CardKind::Spool);
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Spool && on_card(i18n::tr(i18n::kEmptyAsk)));
        ui::show_spool_card(pla);
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Tag);
        // A question about the weight waits too, and comes as soon as the user is back at the card of the tag.
        CHECK(tap(ui::g_card, i18n::tr(i18n::kTagView)));
        CHECK(ui::g_card_kind == CardKind::TagView);
        state::update([&](state::Common &s) {
            s.scale.ask = static_cast<uint8_t>(core::weigh::Doubt::Heavy);
            s.scale.ask_seq++;
            s.scale.ask_spool = pla;
            s.scale.ask_g = 1400;
            s.scale.ask_expected = 836;
        });
        run(600);
        CHECK(ui::g_card_kind == CardKind::TagView);
        CHECK(tap(ui::g_card, i18n::tr(i18n::kBack)));
        run(600);
        CHECK(ui::g_card_kind == CardKind::WeighAsk);
        state::update([](state::Common &s) { s.scale.ask = 0; });
        run(600);
        ui::close_card();
        // Storing: the card of the stored spool ends with it, a touch does not keep it.
        ui::g_store_until_ms = lv_tick_get() + 3000;
        strlcpy(ui::g_store_loc, "Regal Nord Oben", sizeof(ui::g_store_loc));
        ui::do_store(pla, ui::g_store_loc);
        CHECK(ui::g_card_kind == CardKind::Stored);
        run(1000);
        tap_at(470, 160);
        run(2500);
        CHECK(ui::g_card == nullptr && ui::g_store_until_ms == 0);
        scan("04AA01");
        // A result that waits does not turn up after the display was off.
        CHECK(tap(ui::g_card, i18n::tr(i18n::kPutInAms)));
        weight(pla);
        ui::go_to_sleep();
        run(1000);
        CHECK(ui::g_card == nullptr);
        ui::wake_up();
        run(1000);
        CHECK(ui::g_card == nullptr);
        state::update([](state::Common &s) { s.scale.grams = 0; });
    }

    // 47. The faults found when the flow after a scan was reviewed (0.44.12): F1 to F10. F1 and the scale's part of
    // F3 are in tests/scale, F4 is in 37.
    state::update([](state::Common &s) {
        strlcpy(s.lang, "de", sizeof(s.lang));
        s.scale.ask = 0;
        s.scale.grams = 0;
    });
    i18n::set_lang(i18n::Lang::De);
    {
        const auto lifted = [] { state::update([](state::Common &s) { s.nfc.present = false; }); run(600); };
        const auto on_scale = [](uint32_t target, uint32_t booked, float g) {
            state::update([&](state::Common &s) {
                s.scale.connected = s.scale.calibrated = true;
                s.scale.target = target;
                s.scale.booked = booked;
                s.scale.grams = g;
            });
            run(600);
        };
        const auto seen = [](const char *text) {   // the whole line, not only its upper half
            lv_obj_t *l = ui::g_card ? find_text(ui::g_card, text) : nullptr;
            lv_area_t v, full;
            if (l == nullptr || !visible_area(l, v)) return false;
            lv_obj_get_coords(l, &full);
            return v.y1 == full.y1 && v.y2 == full.y2;
        };
        const auto slot_empty = [&] {
            reset();
            lifted();
            set_tray(0, 2, "", 0, 0);
            reports(4);
        };
        const auto slot_filled = [&] {   // returns the spool Spulwart puts there
            set_tray(0, 2, "", 0, 1);
            reports(9);
            return ams::spool_in(s3);
        };
        const auto tag_of = [](uint32_t id) {
            core::ndef::TagData t;
            t.format = core::ndef::Format::Spulwart;
            t.spool_id = id;
            strlcpy(t.material, "PLA", sizeof(t.material));
            return t;
        };
        {
            core::Location l;
            strlcpy(l.name, "Regal Test", sizeof(l.name));
            strlcpy(l.tag, "04ee47", sizeof(l.tag));
            CHECK(fake::invent->put_location(l, "", 1) == core::Result::Ok);
        }

        // F2: a spool, then an unknown tag or that of a location, then a slot is filled: the spool is not what went in.
        for (const char *next : {"04ff99", "04ee47"}) {
            slot_empty();
            scan("04AA01");
            CHECK(staging::info().spool == pla);
            lifted();
            scan(next);
            CHECK(staging::info().spool == 0 && slot_filled() == 0);
        }
        slot_empty();
        scan("04AA01");
        lifted();
        CHECK(slot_filled() == pla);   // without anything in between it still works

        // F3: the spool weighed before is still on the scale.
        slot_empty();
        scan("04AA01");
        on_scale(pla, petg, 690);
        CHECK(seen("Auf der Waage liegt noch Spule 2") && !on_card("690 g"));
        shot("81-other-spool-on-scale");
        on_scale(pla, 0, 690);
        CHECK(!on_card("Auf der Waage liegt noch") && on_card("690 g"));
        on_scale(0, 0, 0);

        // F5: weight and "Change" can be seen on every card, however much text and however many buttons it has.
        const core::Spool kept = *fake::invent->find(pla);
        const auto restore = [&] { core::Spool s = kept; CHECK(fake::invent->update(s, 1) == core::Result::Ok); };
        for (const char *lang : {"de", "en"}) {
            state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
            i18n::set_lang(i18n::parse(lang));
            for (int v = 0; v < 32; v++) {
                restore();
                if (v & 1) {   // long names, all facts
                    core::Spool sp = kept;
                    strlcpy(sp.subtype, "Silk", sizeof(sp.subtype));
                    strlcpy(sp.brand, "Filamentwerk Beispielstadt", sizeof(sp.brand));
                    sp.nozzle_min_c = 190;
                    sp.nozzle_max_c = 230;
                    sp.dried = sp.used_at = 1766000000;
                    sp.gross_g = 900;
                    sp.empty_g = 200;
                    CHECK(fake::invent->update(sp, 1) == core::Result::Ok);
                }
                reset();
                lifted();
                if (v & 2) ams::assign(s1, pla);
                if (v & 16) {   // really taken out of A1
                    ams::assign(s1, pla);
                    reports(4);
                    set_tray(0, 0, "", 0, 0);
                    reports(5);
                } else {
                    if (v & 4) {                              // from the card of a slot that is taken: one more button
                        ams::assign(s4, petg);
                        tap_slot(s4);
                    }
                    scan("04AA01", v & 8 ? tag_of(pla) : core::ndef::TagData{});
                }
                CHECK(ui::g_card_kind == (v & 16 ? CardKind::Staged : CardKind::Tag));
                on_scale(pla, 0, 0);
                weighed(836, 612, 586);
                g_checks++;
                if (!seen("836 g") || !fully_visible(i18n::tr(i18n::kWeighChange))) {
                    g_fail++;
                    printf("FAILED weight not visible: card %d %s\n", v, lang);
                }
                if (v == 7 || v == 17) shot((std::string("82-weight-") + std::to_string(v) + "-" + lang).c_str());
            }
        }
        state::update([](state::Common &s) { strlcpy(s.lang, "de", sizeof(s.lang)); });
        i18n::set_lang(i18n::Lang::De);
        restore();

        // F6: the tag is lost for a moment and found again. The weight and "Change" are still there, for two minutes.
        reset();
        scan("04AA01");
        on_scale(pla, 0, 836);
        weighed(836, 612, 586);
        lifted();
        scan("04AA01");
        CHECK(ui::g_card_kind == CardKind::Tag && seen("836 g") && fully_visible(i18n::tr(i18n::kWeighChange)));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kWeighChange)) && ui::g_card_kind == CardKind::Weighed);
        scan("04AA02");                                // another spool does not get it
        CHECK(ui::g_card_spool == petg && !on_card("836 g") && !fully_visible(i18n::tr(i18n::kWeighChange)));
        run(121000);
        on_scale(pla, 0, 0);
        scan("04AA01");
        CHECK(ui::g_card_spool == pla && !on_card("836 g") && !fully_visible(i18n::tr(i18n::kWeighChange)));

        // F7: the content of an unknown tag names a spool. That is an offer, for the display, the AMS and the scale alike.
        slot_empty();
        scan("04dd70", tag_of(pla));
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == 0 && staging::info().spool == 0);
        CHECK(fully_visible("Mit Spule 1 verknüpfen") && fully_visible(i18n::tr(i18n::kNewSpool)) &&
              fully_visible(i18n::tr(i18n::kExistingSpool)) && fully_visible(i18n::tr(i18n::kTagView)));
        shot("83-relink");
        CHECK(slot_filled() == 0);
        scan("04dd70", tag_of(pla));
        fake::scale_here = 0;
        CHECK(tap(ui::g_card, "Mit Spule 1 verknüpfen") && fake::scale_here == pla);
        CHECK(fake::invent->find_by_tag("04dd70") != nullptr && fake::invent->find_by_tag("04dd70")->id == pla);
        restore();
        scan("04dd70", tag_of(999));                   // no such spool: nothing to offer
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == 0 && !on_card("verknüpfen"));

        // F8: a spool marked as used up says so, goes nowhere by itself, and can be used again.
        slot_empty();
        const core::Spool red = *fake::invent->find(petg);
        CHECK(inv::mark_empty(petg, 0) == core::Result::Ok);
        scan("04AA02");
        CHECK(ui::g_card_spool == petg && on_card(i18n::tr(i18n::kIsEmpty)) && staging::info().spool == 0);
        CHECK(fully_visible(i18n::tr(i18n::kReuse)) && find_button(ui::g_card, i18n::tr(i18n::kPutInAms)) == nullptr &&
              find_button(ui::g_card, i18n::tr(i18n::kStore)) == nullptr);
        shot("84-used-up");
        CHECK(slot_filled() == 0);
        tap_slot(s4);                                  // the card of an empty slot does not take it either
        scan("04AA02");
        CHECK(ams::spool_in(s4) == 0 && fake::invent->find(petg)->archived);
        ui::close_card();
        scan("04ee47");                                // nor does the storage
        lifted();
        scan("04AA02");
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_store_until_ms == 0 && strcmp(fake::invent->find(petg)->location, red.location) == 0);
        slot_empty();
        scan("04AA02");
        fake::scale_here = 0;
        CHECK(tap(ui::g_card, i18n::tr(i18n::kReuse)) && !fake::invent->find(petg)->archived && fake::scale_here == petg);
        CHECK(ui::g_card_kind == CardKind::Tag && fully_visible(i18n::tr(i18n::kPutInAms)) && !on_card(i18n::tr(i18n::kIsEmpty)));
        CHECK(staging::info().spool == petg && slot_filled() == petg);
        { core::Spool s = red; CHECK(fake::invent->update(s, 1) == core::Result::Ok); }

        // F9: storing ends as soon as the user does something else.
        reset();
        lifted();
        scan("04ee47");
        lifted();
        CHECK(ui::g_card_kind == CardKind::Location && ui::g_store_until_ms != 0);
        tap_slot(s1);
        CHECK(ui::g_card_kind == CardKind::Slot && ui::g_store_until_ms == 0);
        scan("04AA02");
        CHECK(ams::spool_in(s1) == petg);
        reset();
        lifted();
        scan("04ee47");
        lifted();
        scan("04AA02");                                // without anything in between it is stored
        CHECK(ui::g_card_kind == CardKind::Stored && strcmp(fake::invent->find(petg)->location, "Regal Test") == 0 && ui::g_store_until_ms != 0);
        { core::Spool s = red; CHECK(fake::invent->update(s, 1) == core::Result::Ok); }

        // F10: "Back" on "Used up?" leads to where it was tapped.
        reset();
        scan("04AA01");
        CHECK(tap(ui::g_card, i18n::tr(i18n::kSpoolEmpty)) && tap(ui::g_card, i18n::tr(i18n::kBack)));
        CHECK(ui::g_card_kind == CardKind::Tag && ui::g_card_spool == pla && fully_visible(i18n::tr(i18n::kTagView)));
        reset();
        lifted();
        ams::assign(s1, pla);
        reports(4);
        set_tray(0, 0, "", 0, 0);
        reports(5);
        CHECK(ui::g_card_kind == CardKind::Staged && on_card("A1"));
        CHECK(tap(ui::g_card, i18n::tr(i18n::kSpoolEmpty)) && tap(ui::g_card, i18n::tr(i18n::kBack)));
        CHECK(ui::g_card_kind == CardKind::Staged && ui::g_card_spool == pla && on_card("A1") && fully_visible(i18n::tr(i18n::kStore)));
        reset();
        lifted();
        CHECK(fake::invent->remove_location("Regal Test", 1) == core::Result::Ok);
    }

    // 48. The clumsy spots of the same review and what the user asked for with them (0.44.13): U1 to U12.
    reset();
    {
        using i18n::tr;
        const auto lifted = [] { state::update([](state::Common &s) { s.nfc.present = false; }); run(600); };
        const auto text = [](i18n::Key k, unsigned a, unsigned b = 0) {
            char buf[96];
            snprintf(buf, sizeof(buf), tr(k), a, b);
            return std::string(buf);
        };
        const auto kind = [](CardKind k) { return ui::g_card_kind == k; };
        uint16_t nowhere;
        const auto blue = [] {   // texts of the blue buttons at the bottom of the card
            std::string t;
            lv_obj_t *g = lv_obj_get_child(ui::g_card, -2);   // the last one is the X
            for (uint32_t i = 0; i < lv_obj_get_child_count(g); i++) {
                lv_obj_t *b = lv_obj_get_child(g, i);
                if (lv_color_to_u32(lv_obj_get_style_bg_color(b, LV_PART_MAIN)) != lv_color_to_u32(lv_color_hex(ui::kAccent))) continue;
                t += std::string(t.empty() ? "" : "|") + lv_label_get_text(lv_obj_get_child(b, 0));
            }
            return t;
        };
        const auto still = [] { return ui::g_card_body != nullptr && lv_obj_get_scroll_bottom(ui::g_card_body) <= 0; };   // nothing to scroll
        const auto count = [] { return fake::invent->all().size(); };
        core::ndef::TagData blank;
        blank.format = core::ndef::Format::Blank;
        const core::Spool kept_pla = *fake::invent->find(pla), kept_petg = *fake::invent->find(petg);
        const auto restore = [&] {
            for (core::Spool s : {kept_pla, kept_petg}) CHECK(fake::invent->update(s, 1) == core::Result::Ok);
        };
        {
            core::Location l;
            strlcpy(l.name, "Regal Test", sizeof(l.name));
            strlcpy(l.tag, "04ee48", sizeof(l.tag));
            CHECK(fake::invent->put_location(l, "", 1) == core::Result::Ok);
        }

        // U1: "Back" leads to the card on which the choice was opened.
        for (i18n::Key k : {i18n::kPutInAms, i18n::kStore}) {
            reset();
            scan("04AA01");
            CHECK(tap(ui::g_card, tr(k)) && fully_visible(tr(i18n::kBack)) && tap(ui::g_card, tr(i18n::kBack)));
            CHECK(kind(CardKind::Tag) && ui::g_card_spool == pla && !ams::slot_of(pla, &nowhere));
        }
        reset();
        ui::show_spool_card(pla);
        run(100);
        CHECK(tap(ui::g_card, tr(i18n::kStore)) && tap(ui::g_card, tr(i18n::kBack)) && kind(CardKind::Spool) && ui::g_card_spool == pla);
        CHECK(tap(ui::g_card, tr(i18n::kPutInAms)) && tap(ui::g_card, tr(i18n::kBack)) && kind(CardKind::Spool));
        reset();
        lifted();
        ams::assign(s1, pla);
        reports(4);
        set_tray(0, 0, "", 0, 0);
        reports(5);
        CHECK(kind(CardKind::Staged) && tap(ui::g_card, tr(i18n::kStore)) && tap(ui::g_card, tr(i18n::kBack)));
        CHECK(kind(CardKind::Staged) && ui::g_card_spool == pla && on_card("A1"));
        // The question that came by itself: the choice of a slot leads back to it, "Close" closes it.
        reset();
        ui::open_loc_picker(pla);
        ui::g_loc_close_ms = lv_tick_get() + 30000;
        run(100);
        CHECK(fully_visible(tr(i18n::kClose)) && tap(ui::g_card, tr(i18n::kPutInAms)) && kind(CardKind::Picker));
        CHECK(tap(ui::g_card, tr(i18n::kBack)) && kind(CardKind::LocPicker) && ui::g_loc_close_ms != 0);
        CHECK(tap(ui::g_card, tr(i18n::kClose)) && ui::g_card == nullptr);

        // U2: a tap has replaced a spool. No question, but "Undo" for two minutes.
        reset();
        ams::assign(s1, petg);
        ams::assign(s4, pla);
        tap_slot(s1);
        scan("04AA01");
        CHECK(tap(ui::g_card, "In A1 legen") && ams::spool_in(s1) == pla && ams::spool_in(s4) == 0);
        CHECK(kind(CardKind::Slot) && on_card(text(i18n::kReplaced, pla, petg).c_str()) && fully_visible(tr(i18n::kWeighUndo)) &&
              find_button(ui::g_card, tr(i18n::kUnassign)) == nullptr);
        shot("85-replaced");
        CHECK(tap(ui::g_card, tr(i18n::kWeighUndo)) && ams::spool_in(s1) == petg && ams::spool_in(s4) == pla);
        CHECK(kind(CardKind::Slot) && ui::g_card_slot == s1 && ui::g_card_spool != pla && fully_visible(tr(i18n::kUnassign)));
        reset();
        ams::assign(s1, petg);
        tap_slot(s1);
        scan("04AA01");
        CHECK(tap(ui::g_card, "In A1 legen"));
        ui::close_card();
        run(121000);
        ui::wake_up();
        run(300);
        tap_slot(s1);
        CHECK(kind(CardKind::Slot) && fully_visible(tr(i18n::kUnassign)) && find_button(ui::g_card, tr(i18n::kWeighUndo)) == nullptr);
        // Into an empty slot nothing was replaced.
        reset();
        scan("04AA01");
        CHECK(tap(ui::g_card, tr(i18n::kPutInAms)) && tap(ui::g_card, "A2\nPLA") && ams::spool_in(ams::key(0, 0, 1)) == pla);
        CHECK(kind(CardKind::Slot) && fully_visible(tr(i18n::kUnassign)) && find_button(ui::g_card, tr(i18n::kWeighUndo)) == nullptr);

        // U9: such a card closes after 30 s, one opened by a tap on a slot stays.
        run(25000);
        CHECK(kind(CardKind::Slot));
        run(6000);
        CHECK(ui::g_card == nullptr);
        tap_slot(s1);
        run(60000);
        CHECK(kind(CardKind::Slot));

        // U3: everything on the card "New spool" at a glance, however much the tag says and however many AMS there are.
        core::ndef::TagData told;
        told.format = core::ndef::Format::OpenSpool;
        strlcpy(told.material, "PETG", sizeof(told.material));
        strlcpy(told.subtype, "Silk Glow", sizeof(told.subtype));
        strlcpy(told.brand, "Filamentwerk Beispielstadt", sizeof(told.brand));
        state::update_printer(0, [](state::Printer &p) {
            p.unit_count = 4;
            for (int u = 0; u < 4; u++) {
                p.units[u].id = u < 3 ? u : 128;
                p.units[u].tray_count = u < 3 ? 4 : 1;
                for (int i = 0; i < 4; i++) p.units[u].trays[i].id = i;
            }
        });
        for (int u = 0; u < 4; u++) {
            for (int i = 0; i < (u < 3 ? 4 : 1); i++) set_tray(u, i, "PLA", 0x2255cc, 1);
        }
        for (const char *lang : {"en", "de"}) {
            state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
            i18n::set_lang(i18n::parse(lang));
            ui::close_card();
            lifted();
            scan("04dd48", told);
            CHECK(tap(ui::g_card, tr(i18n::kNewSpool)) && still());
            for (const char *m : ui::kQuickMaterials) CHECK(fully_visible(m));
            for (i18n::Key k : {i18n::kUseTagData, i18n::kNewLike, i18n::kNewFromSlot, i18n::kBack}) CHECK(fully_visible(tr(k)));
            CHECK(on_card("PETG Silk Glow  ·  Filamentwerk Beispielstadt"));
            shot((std::string("86-new-spool-") + lang).c_str());
            CHECK(tap(ui::g_card, tr(i18n::kNewFromSlot)) && still() && fully_visible("A1\nPLA") && fully_visible("HT-A\nPLA"));
            shot((std::string("86-from-slot-") + lang).c_str());
            CHECK(tap(ui::g_card, tr(i18n::kBack)) && kind(CardKind::NewSpool));
        }
        // Added by mistake: one tap takes it back, also out of the slot, and the tag can be used as if nothing had been.
        const size_t before = count();
        for (const bool from_slot : {false, true}) {
            const int forgot = fake::scale_forgot;
            if (from_slot) CHECK(tap(ui::g_card, tr(i18n::kNewFromSlot)) && tap(ui::g_card, "B2\nPLA"));
            else CHECK(tap(ui::g_card, "PETG"));
            const core::Spool *made = fake::invent->find_by_tag("04dd48");
            CHECK(count() == before + 1 && made != nullptr && kind(CardKind::SecondTag));
            CHECK(ams::spool_in(ams::key(0, 1, 1)) == (from_slot && made ? made->id : 0));
            CHECK(fully_visible(tr(i18n::kWeighUndo)));
            shot(from_slot ? "87-added-from-slot" : "87-added");
            CHECK(tap(ui::g_card, tr(i18n::kWeighUndo)) && count() == before && fake::invent->find_by_tag("04dd48") == nullptr);
            CHECK(kind(CardKind::NewSpool) && ams::spool_in(ams::key(0, 1, 1)) == 0 && fake::scale_forgot == forgot + 1 && staging::info().spool == 0);
        }

        // U5: a minute after adding, the card of the spool comes if its tag is still there, otherwise the card closes.
        CHECK(tap(ui::g_card, "PETG") && kind(CardKind::SecondTag));
        lifted();
        run(62000);
        CHECK(ui::g_card == nullptr);
        ui::wake_up();
        run(300);
        fake::invent->remove(fake::invent->find_by_tag("04dd48")->id);
        state::update_printer(0, [](state::Printer &p) { p.unit_count = 1; });

        // U4 and U7: always the same two rows, at most one button is blue.
        struct { bool blank, stored, in_slot, target; const char *first, *want; } const looks[] = {
            {true, true, false, false, "Einlagern", "Tag beschreiben"}, {false, false, false, false, "Einlagern", "Einlagern"},
            {false, true, false, false, "Einlagern", ""},               {false, false, true, false, "Einlagern", ""},
            {false, true, false, true, "In A4 legen", "In A4 legen"},   {true, false, false, true, "In A4 legen", "In A4 legen"},
        };
        for (const auto &l : looks) {
            reset();
            core::Spool s = kept_pla;
            if (!l.stored) s.location[0] = '\0';
            CHECK(fake::invent->update(s, 1) == core::Result::Ok);
            if (l.in_slot) ams::assign(s1, pla);
            if (l.target) {   // tapped a slot that is taken, then scanned
                ams::assign(s4, petg);
                tap_slot(s4);
            }
            scan("04AA01", l.blank ? blank : core::ndef::TagData{});
            CHECK(fully_visible(l.first) && fully_visible("Einlagern") && fully_visible("Fach wählen"));
            CHECK(l.target || fully_visible("Spule ist leer"));
            CHECK(fully_visible(l.blank ? "Tag beschreiben" : "Tag ansehen"));
            CHECK(blue() == l.want);
            shot((std::string("88-tag-") + std::to_string(&l - looks)).c_str());
        }
        restore();
        // Written: the card shows it, and the tag can be looked at now.
        reset();
        scan("04AA01", blank);
        CHECK(tap(ui::g_card, tr(i18n::kWriteTag)));
        state::update([](state::Common &s) {
            s.nfc.tag.format = core::ndef::Format::Spulwart;
            s.nfc.write_seq++;
            s.nfc.write_result = static_cast<uint8_t>(nfc::WriteResult::Ok);
        });
        run(600);
        CHECK(kind(CardKind::Tag) && on_card(tr(i18n::kWriteOk)) && fully_visible(tr(i18n::kTagView)));

        // U6: another tag does not take a choice away, the title mentions it for a moment.
        reset();
        scan("04AA01");
        CHECK(tap(ui::g_card, tr(i18n::kPutInAms)));
        lifted();
        scan("04AA02");
        CHECK(kind(CardKind::Picker) && ui::g_card_spool == pla && on_card(text(i18n::kKeepSpool, petg).c_str()));
        CHECK(staging::info().spool == petg);
        shot("89-other-spool");
        run(6000);
        CHECK(kind(CardKind::Picker) && on_card(text(i18n::kWhichSlot, pla).c_str()) && !on_card(text(i18n::kKeepSpool, petg).c_str()));
        CHECK(tap(ui::g_card, tr(i18n::kBack)) && kind(CardKind::Tag) && ui::g_card_spool == pla);   // this spool counts again
        CHECK(staging::info().spool == pla && fake::scale_target == pla);
        reset();
        scan("04dd48");
        CHECK(tap(ui::g_card, tr(i18n::kNewSpool)));
        lifted();
        scan("04dd49");
        CHECK(kind(CardKind::NewSpool) && on_card(tr(i18n::kKeepUnknown)));
        shot("89-unknown-tag");
        CHECK(tap(ui::g_card, "TPU") && fake::invent->find_by_tag("04dd48") != nullptr && fake::invent->find_by_tag("04dd49") == nullptr);
        CHECK(tap(ui::g_card, tr(i18n::kWeighUndo)));
        // Where the tag is an answer, it counts as one: a spool for the slot, a place for the spool.
        reset();
        tap_slot(s1);
        CHECK(tap(ui::g_card, tr(i18n::kChooseSpool)));
        ui::g_slot_takes_scan = false;
        scan("04AA02");
        CHECK(kind(CardKind::Slot) && ams::spool_in(s1) == petg);
        reset();
        scan("04AA02");
        CHECK(tap(ui::g_card, tr(i18n::kStore)));
        lifted();
        scan("04ee48");
        CHECK(kind(CardKind::Stored) && strcmp(fake::invent->find(petg)->location, "Regal Test") == 0);
        restore();
        // The question that came by itself gives way.
        reset();
        ui::open_loc_picker(pla);
        ui::g_loc_close_ms = lv_tick_get() + 30000;
        lifted();
        scan("04AA02");
        CHECK(kind(CardKind::Tag) && ui::g_card_spool == petg);

        // U8: erasing asks first, and the same tag found again does not take the question away.
        reset();
        scan("04AA01");
        fake::nfc_job.clear();
        CHECK(tap(ui::g_card, tr(i18n::kTagView)) && tap(ui::g_card, tr(i18n::kEraseTag)) && kind(CardKind::EraseAsk));
        CHECK(on_card(text(i18n::kEraseUnlinks, pla).c_str()) && fake::nfc_job.empty());
        scan("04AA01");
        CHECK(kind(CardKind::EraseAsk) && tap(ui::g_card, tr(i18n::kBack)) && kind(CardKind::TagView) && fake::nfc_job.empty());
        CHECK(tap(ui::g_card, tr(i18n::kEraseTag)) && tap(ui::g_card, tr(i18n::kEraseYes)) && fake::nfc_job == "leeren 04AA01");

        // U10: "Spool is empty" says what it does and asks; a used-up spool opened by its number can be used again.
        reset();
        scan("04AA01");
        CHECK(tap(ui::g_card, tr(i18n::kSpoolEmpty)) && on_card(tr(i18n::kEmptyAsk)) && on_card(tr(i18n::kEmptyMeans)));
        CHECK(!fake::invent->find(pla)->archived && tap(ui::g_card, tr(i18n::kEmptyYes)) && fake::invent->find(pla)->archived);
        ui::show_spool_card(pla);
        run(100);
        CHECK(fully_visible(tr(i18n::kReuse)) && find_button(ui::g_card, tr(i18n::kStore)) == nullptr);
        shot("90-number-used-up");
        CHECK(tap(ui::g_card, tr(i18n::kReuse)) && !fake::invent->find(pla)->archived && kind(CardKind::Spool) && fully_visible(tr(i18n::kStore)));
        restore();

        // U11: the X closes every card, from any depth, and saves nothing. U12: a card uses the display nearly up to its edges.
        const auto x = [&](CardKind k) {
            run(100);
            lv_area_t a;
            lv_obj_get_coords(ui::g_card, &a);
            const bool size = lv_area_get_width(&a) == ui::kCardW && a.x1 >= 0 && a.y1 >= 0 && a.x2 < W && a.y2 < H;
            const bool ok = kind(k) && size && fully_visible(LV_SYMBOL_CLOSE) && tap(ui::g_card, LV_SYMBOL_CLOSE) && ui::g_card == nullptr;
            run(1500);
            return ok && ui::g_card == nullptr;
        };
        reset();
        scan("04AA01");
        CHECK(x(CardKind::Tag));
        const std::pair<i18n::Key, CardKind> ways[] = {{i18n::kPutInAms, CardKind::Picker}, {i18n::kStore, CardKind::LocPicker},
                                                       {i18n::kSpoolEmpty, CardKind::Spool}, {i18n::kTagView, CardKind::TagView}};
        for (const auto &[key, k] : ways) {
            scan("04AA01");
            CHECK(tap(ui::g_card, tr(key)) && x(k));
        }
        CHECK(!fake::invent->find(pla)->archived && !ams::slot_of(pla, &nowhere));
        scan("04dd48");
        CHECK(tap(ui::g_card, tr(i18n::kNewSpool)) && x(CardKind::NewSpool) && count() == before);
        scan("04dd48");
        CHECK(tap(ui::g_card, tr(i18n::kExistingSpool)) && x(CardKind::SpoolPick));
        tap_slot(s1);
        CHECK(x(CardKind::Slot));
        ui::open_number_card(nullptr);
        CHECK(x(CardKind::Number));
        ui::open_weight_card(nullptr);
        CHECK(x(CardKind::Weight));
        ui::open_calibrate_card(nullptr);
        CHECK(x(CardKind::Calibrate));
        scan("04ee48");
        CHECK(ui::g_store_until_ms != 0 && x(CardKind::Location) && ui::g_store_until_ms == 0);
        // A weight that does not fit the spool: without an answer it is not saved.
        fake::answer = -1;
        state::update([&](state::Common &s) {
            s.scale.connected = s.scale.calibrated = true;
            s.scale.ask = static_cast<uint8_t>(core::weigh::Doubt::Heavy);
            s.scale.ask_seq++;
            s.scale.ask_spool = pla;
            s.scale.ask_g = 1400;
            s.scale.ask_expected = 836;
            s.scale.grams = 1400;
        });
        run(600);
        CHECK(kind(CardKind::WeighAsk) && fully_visible(LV_SYMBOL_CLOSE) && tap(ui::g_card, LV_SYMBOL_CLOSE));
        CHECK(fake::answer == static_cast<int>(scale::Answer::Drop));
        state::update([](state::Common &s) { s.scale.ask = 0; s.scale.grams = 0; });
        run(600);
        reset();
        lifted();
        CHECK(fake::invent->remove_location("Regal Test", 1) == core::Result::Ok);
    }

    // Safe mode: one plain page, in both languages, with the address as soon as there is one. The notice of
    // an update has to work there as well.
    for (const i18n::Lang lang : {i18n::Lang::De, i18n::Lang::En}) {
        i18n::set_lang(lang);
        state::update([](state::Common &s) {
            s.net.ip[0] = '\0';
            s.net.sta_configured = true;
        });
        lv_obj_t *page = lv_obj_create(nullptr);
        lv_screen_load(page);
        ui::start_safe(d);
        run(300);
        CHECK(find_text(page, i18n::tr(i18n::kSafeTitle)) && find_text(page, i18n::tr(i18n::kWifiConnecting)));
        state::update([](state::Common &s) { strlcpy(s.net.ip, "192.0.2.10", sizeof(s.net.ip)); });
        run(1200);
        CHECK(find_text(page, "http://192.0.2.10"));
        CHECK(levels(page) <= 3);
        // Nothing overlaps and nothing sticks out.
        const uint32_t n = lv_obj_get_child_count(page);
        CHECK(n == 4);
        for (uint32_t i = 0; i < n; i++) {
            lv_area_t p, q;
            lv_obj_get_coords(lv_obj_get_child(page, i), &p);
            CHECK(p.x1 >= 0 && p.y1 >= 0 && p.x2 < W && p.y2 < H);
            for (uint32_t k = i + 1; k < n; k++) {
                lv_obj_get_coords(lv_obj_get_child(page, k), &q);
                CHECK(p.x2 < q.x1 || q.x2 < p.x1 || p.y2 < q.y1 || q.y2 < p.y1);
            }
        }
        shot(lang == i18n::Lang::De ? "90-safe-mode-de" : "90-safe-mode-en");
        ui::update_begin();
        CHECK(ui::g_update_shown && find_text(lv_layer_top(), i18n::tr(i18n::kUpdating)));
        ui::update_end();
        CHECK(tap(page, i18n::tr(i18n::kSafeLeave)));
    }

    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
