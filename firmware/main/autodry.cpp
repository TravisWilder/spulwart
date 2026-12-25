#include "autodry.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>
#include <memory>
#include <mutex>
#include <new>
#include <string>

#include "ams.hpp"
#include "core/plug.hpp"
#include "drying.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "events.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "settings.hpp"
#include "state.hpp"
#include "unistd.h"
#include "usage.hpp"

namespace autodry {
namespace {

namespace ca = core::autodry;
namespace cn = core::night;
const char *TAG = "autodry";
constexpr uint32_t kSavedVersion = 3;        // same layout; 1 (0.36.0): without the waiting time, up to 2: without "night"
constexpr uint32_t kFileMagic = 0x31485244;   // "DRH1"
constexpr int kSaveEvery = 1;                 // new values, i.e. every half hour: a restart or power failure costs little
constexpr float kLoadW = 50;                  // an idle printer needs less than this
constexpr int64_t kAdapterS = 20;             // from switching on a power adapter until the printer has noticed it

struct Saved {                                // NVS, not part of the backup
    uint32_t version = kSavedVersion;
    ca::Track tracks[ca::kMaxUnits];
};
// The last humidity measured cold: the schedule decides on it while the printer is off.
struct Last {
    int32_t id = -1;
    int8_t rh = -1;
    int8_t suggested = 0;                     // target by material
    uint8_t ht = 0;
    uint8_t spare = 0;
};
struct NightV1 {                              // as stored up to 0.37.1
    uint32_t version = 1;
    cn::Power::Own own;
    Last last[ca::kMaxUnits];
};
struct Night {                                // NVS, not part of the backup
    uint32_t version = 2;
    cn::Power::Own own;
    Last last[ca::kMaxUnits];
    cn::Power::Memo memo;                     // what else a restart within the window must not forget
};
struct Course {
    int32_t unit = -1;
    ca::History data;
};
struct Ctx {
    std::mutex mu;                            // lock order: this one first, then the state lock
    bool on = false;
    ca::Goals goals;
    ca::Auto logic;
    ca::View view;                            // from the last poll
    int suggested[ca::kMaxUnits] = {};
    uint8_t ht[ca::kMaxUnits] = {};           // AMS HT, in the order of view
    Info info;
    bool dirty = false;                       // logic changed, not in NVS yet
    cn::Plan plan;
    cn::Window window;
    cn::Power power;
    Last last[ca::kMaxUnits];
    int64_t fresh_since = 0;                  // 0 = no current report
    int64_t dark_at[ca::kMaxUnits] = {};      // when the plug of the AMS was last seen off, in the order of view
    int new_values = 0;
    Course course[ca::kMaxUnits];
};

// One per printer (PSRAM), created with the first poll or the first setting.
std::atomic<Ctx *> g_ctx[state::kMaxPrinters] = {};
std::mutex g_create_mu;

Ctx *ctx(int printer) { return state::valid_printer(printer) ? g_ctx[printer].load() : nullptr; }
std::string run_key(int printer) { return settings::printer_key("dry_run", printer); }
std::string night_key(int printer) { return settings::printer_key("dry_night", printer); }
std::string path(int printer) { return "/data/dry_" + std::to_string(printer) + ".bin"; }

bool clock_set() { return state::read([](const state::Common &s) { return s.net.time_synced; }); }

void load_course(int printer, Ctx *g)
{
    FILE *f = fopen(path(printer).c_str(), "rb");
    if (f == nullptr) return;
    uint32_t magic = 0;
    bool ok = fread(&magic, sizeof(magic), 1, f) == 1 && magic == kFileMagic &&
              fread(g->course, sizeof(g->course), 1, f) == 1;
    fclose(f);
    for (const Course &c : g->course) ok = ok && c.data.plausible();
    if (ok) return;
    for (Course &c : g->course) c = {};
}

bool save_course(int printer, const Course *course)
{
    const std::string to = path(printer), tmp = to + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) return false;
    bool ok = fwrite(&kFileMagic, sizeof(kFileMagic), 1, f) == 1 && fwrite(course, sizeof(Course) * ca::kMaxUnits, 1, f) == 1;
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp.c_str(), to.c_str()) == 0) return true;
    unlink(tmp.c_str());
    return false;
}

// Reads NVS and the file: only from tasks with an internal stack.
Ctx *ensure(int printer)
{
    if (!state::valid_printer(printer)) return nullptr;
    std::lock_guard<std::mutex> lock(g_create_mu);
    if (Ctx *g = ctx(printer)) return g;
    void *mem = heap_caps_malloc(sizeof(Ctx), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (mem == nullptr) {
        ESP_LOGE(TAG, "out of memory");
        return nullptr;
    }
    Ctx *g = new (mem) Ctx();
    g->on = settings::get_str(settings::printer_key(settings::kDryAuto, printer).c_str()) == "1";
    g->goals.parse(settings::get_str(settings::printer_key(settings::kDryGoals, printer).c_str()));
    const auto s = std::make_unique<Saved>();
    const bool saved = g->on && settings::load_private(run_key(printer).c_str(), s.get(), sizeof(Saved)) &&
                       s->version >= 1 && s->version <= kSavedVersion;
    if (saved) {
        if (s->version < 3) {
            for (ca::Track &t : s->tracks) t.night = 0;
        }
        g->logic.restore(s->tracks);
        // After a power failure nobody expects an AMS to start heating by itself.
        const esp_reset_reason_t why = esp_reset_reason();
        if (why == ESP_RST_POWERON || why == ESP_RST_BROWNOUT) {
            g->logic.drop_approvals();
            g->dirty = true;
        }
    }
    if (g->on && (!saved || s->version < 2)) g->logic.judge_now();   // no waiting time stored: as after switching on
    g->plan.parse(settings::get_str(settings::printer_key(settings::kDryPlan, printer).c_str()));
    if (const auto n = std::make_unique<Night>();
        settings::load_private(night_key(printer).c_str(), n.get(), sizeof(Night)) && n->version == 2) {
        g->power.restore(n->own, n->memo);
        memcpy(g->last, n->last, sizeof(g->last));
    } else if (const auto old = std::make_unique<NightV1>();
               settings::load_private(night_key(printer).c_str(), old.get(), sizeof(NightV1)) && old->version == 1) {
        g->power.restore(old->own);
        memcpy(g->last, old->last, sizeof(g->last));
    }
    load_course(printer, g);
    g->info.on = g->on;
    g->info.plan = g->plan;
    g_ctx[printer] = g;
    return g;
}

// Call with g->mu held.
void refresh_info(Ctx *g)
{
    Info n;
    n.on = g->on;
    n.count = g->view.count;
    n.plan = g->plan;
    n.window = g->window;
    n.powered = g->power.own().printer != 0;
    const int64_t now = time(nullptr);
    bool any_heat = false, any_free = false, any_now = false;
    for (int i = 0; i < n.count; i++) any_heat = any_heat || g->view.units[i].left_min > 0;
    for (int i = 0; i < n.count; i++) {
        const ca::Unit &u = g->view.units[i];
        UnitInfo &o = n.units[i];
        o = {.id = u.id, .can_dry = u.can_dry, .blocked = u.blocked && !(u.power && any_heat), .rh = u.rh, .suggested = g->suggested[i],
             .chosen = g->goals.get(u.id), .goal = u.goal};
        const ca::Track *t = g->on ? g->logic.find(u.id) : nullptr;
        if (t == nullptr) continue;
        o.phase = t->phase;
        o.note = t->note;
        o.pass = t->pass;
        if (t->phase == Phase::Idle && t->above_since > 0) o.due_at = t->above_since + ca::Auto::kDampS;
        if (t->phase == Phase::Due) n.due++;
        if (t->phase == Phase::Queued) {
            n.queued++;
            any_free = any_free || !g->view.held(u);
            any_now = any_now || g->logic.in_time(g->view, *t, now);
        }
        if (t->phase == Phase::Stuck) n.stuck++;
        o.heating = t->phase == Phase::Starting || (t->phase == Phase::Drying && t->own);
        if (o.heating) n.heating++;
        if (t->phase == Phase::Cooling && t->own) n.cooling++;
    }
    n.ready = g->view.ready && (n.queued > 0 ? any_free : !g->view.busy);
    n.wait_window = n.queued > 0 && !any_now;
    n.more = g->on && g->logic.more(g->view, now);
    g->info = n;
}

int goal_in_effect(const Ctx *g, int unit, int suggested)
{
    const int chosen = g->goals.get(unit);
    if (chosen == ca::kNever || suggested == 0) return 0;   // switched off, or no spool inserted
    return chosen == ca::kByMaterial ? suggested : chosen;
}

struct PlanOf {
    int temp = 0, hours = 0, suggested = 0;
    bool ht = false;
};

// The printer as the logic sees it, plus temperature and duration of a stage per AMS.
void look(int printer, ca::View &v, PlanOf (&plan)[ca::kMaxUnits])
{
    static_assert(ca::kMaxUnits == state::kMaxUnits);
    int used[core::job::kMaxFilaments];
    const int used_count = usage::used_units(printer, used);   // before the state lock
    state::read_printer(printer, [&](const state::Printer &p) {
        // Without an AMS in the report nothing is known yet (right after connecting).
        v.fresh = p.link == state::PrinterLink::Online && p.job_fresh && p.unit_count > 0;
        v.ready = v.fresh && p.can_write && !p.updating;
        v.busy = core::plug::working(p.job_state);
        v.use_known = used_count >= 0;
        v.count = p.unit_count;
        for (int i = 0; i < p.unit_count; i++) {
            const state::Unit &u = p.units[i];
            ca::Unit &o = v.units[i];
            const core::dry::Plan pl = drying::plan(u);
            core::dry::Loaded l[state::kTraysPerUnit];
            size_t n = 0;
            for (int k = 0; k < u.tray_count && k < state::kTraysPerUnit; k++) {
                const state::Tray &t = u.trays[k];
                if (t.present != 0 && t.filled()) l[n++] = {t.id, t.loaded ? t.material : ""};
            }
            plan[i] = {pl.temp, ca::stage_hours(pl.hours), ca::goal_for(l, n), u.kind == core::dry::Kind::AmsHt};
            o.id = u.id;
            o.can_dry = pl.max_temp > 0;
            o.rh = u.humidity_pct > 0 ? u.humidity_pct : -1;   // 0 % is no measurement, e.g. an AMS HT without its power supply
            o.temp = std::isnan(u.temp_c) ? ca::Unit::kNoTemp : static_cast<int>(lroundf(u.temp_c));
            o.left_min = u.dry_min;
            const core::dry::Why why = core::dry::why(u.dry_reasons);
            o.blocked = why != core::dry::Why::None;
            o.power = why == core::dry::Why::Power;
            for (int k = 0; k < used_count; k++) o.in_use = o.in_use || used[k] == u.id;
        }
    });
}

// An AMS with a plug of its own is started once that has been on for a moment: without its adapter an AMS 2 Pro
// would take its power from the printer, which is only enough for one. Not if the plug does not answer or does not
// switch, or if someone switched it off: then it goes on without the adapter. Call with g->mu held.
void wait_for_power(int printer, Ctx *g, ca::View &v, int64_t now)
{
    for (int i = 0; i < v.count; i++) {
        const plug::Info s = plug::info(printer, v.units[i].id);
        const bool usable = s.configured && s.known && s.error[0] == '\0' && !g->power.declined(s.unit);
        if (usable && (!s.on || s.busy)) g->dark_at[i] = now;
        v.units[i].dark = usable && now - g->dark_at[i] < kAdapterS;
    }
}

// Call with g->mu held.
void record(Ctx *g, int64_t now)
{
    bool added = false;
    for (int i = 0; i < g->view.count; i++) {
        const ca::Unit &u = g->view.units[i];
        if (u.id < 0 || u.rh < 0) continue;
        Course *place = nullptr;
        for (Course &c : g->course) {
            if (c.unit == u.id) {
                place = &c;
                break;
            }
            // Free, or the oldest course of an AMS that is no longer there
            if (place == nullptr || c.unit < 0 || (place->unit >= 0 && c.data.end() < place->data.end())) place = &c;
        }
        if (place->unit != u.id) *place = {.unit = u.id, .data = {}};
        added = place->data.add(now, u.rh, u.left_min > 0) || added;
    }
    if (added) g->new_values++;
}

events::Kind kind_of(ca::What w)
{
    switch (w) {
    case ca::What::Due: return events::Kind::DryDue;
    case ca::What::Done: return events::Kind::DryDone;
    case ca::What::Stuck: return events::Kind::DryStuck;
    case ca::What::Stopped: return events::Kind::DryStopped;
    case ca::What::StartFailed: break;
    }
    return events::Kind::DryFailed;
}

// Keeps the last cold values and forgets AMS that are gone. Call with g->mu held.
void remember(int printer, Ctx *g, int64_t now)
{
    const ca::View &v = g->view;
    if (!v.fresh) {
        g->fresh_since = 0;
        return;
    }
    if (g->fresh_since == 0) g->fresh_since = now;
    for (int i = 0; i < v.count; i++) {
        const ca::Unit &u = v.units[i];
        const ca::Track *t = g->logic.find(u.id);
        const Phase phase = t != nullptr ? t->phase : Phase::Idle;
        if (!u.can_dry || u.rh < 0 || u.left_min > 0 || phase == Phase::Starting || phase == Phase::Drying || phase == Phase::Cooling) continue;
        const auto place = [&](int id) { return std::find_if(std::begin(g->last), std::end(g->last), [id](const Last &l) { return l.id == id; }); };
        Last *l = place(u.id);
        if (l == std::end(g->last)) l = place(-1);
        if (l == std::end(g->last)) continue;
        *l = {.id = u.id, .rh = static_cast<int8_t>(u.rh), .suggested = static_cast<int8_t>(g->suggested[i]), .ht = g->ht[i]};
    }
    if (now - g->fresh_since < 600) return;
    for (Last &l : g->last) {
        if (l.id < 0) continue;
        bool there = false;
        for (int i = 0; i < v.count; i++) there = there || v.units[i].id == l.id;
        const plug::Info s = l.ht != 0 ? plug::info(printer, l.id) : plug::Info{};
        if (!there && !(s.configured && !(s.known && s.on))) l = {};   // without power an AMS HT may be missing
    }
}

cn::Socket socket_of(const plug::Info &i) { return {.set = i.configured, .known = i.known, .on = i.on, .busy = i.busy}; }

// Power for the drying. Returns whether something has to be saved. Call with g->mu held.
bool serve_power(int printer, Ctx *g, int64_t now)
{
    cn::View n;
    n.window = g->window;
    n.automatic = g->on && g->plan.on && !g->plan.ask;
    n.online = g->view.fresh;
    n.busy = g->view.fresh && g->view.busy;
    const plug::Info socket = plug::info(printer);
    n.printer = socket_of(socket);
    n.load = socket.known && socket.on && socket.watts >= kLoadW;
    for (const Last &l : g->last) {
        if (l.id < 0) continue;
        cn::Unit &u = n.units[n.count++];
        u.id = l.id;
        for (int i = 0; i < g->view.count && g->view.fresh; i++) {
            const ca::Unit &r = g->view.units[i];
            if (r.id != l.id) continue;
            u.reported = r.rh >= 0 || r.left_min > 0;
            u.active = r.left_min > 0;
            u.temp = r.temp;
        }
        const plug::Info own = plug::info(printer, l.id);
        u.socket = socket_of(own);
        u.plug = own.unit;
        const ca::Track *t = g->on ? g->logic.find(l.id) : nullptr;
        const Phase phase = t != nullptr ? t->phase : Phase::Idle;
        const int goal = goal_in_effect(g, l.id, l.suggested);
        u.damp = n.automatic && goal > 0 && l.rh >= goal + g->plan.margin && phase != Phase::Stuck;
        u.wants = g->on && g->logic.wants(g->view, l.id, now);
        u.active = u.active || phase == Phase::Starting || (phase == Phase::Drying && t->own);
        u.cooling = phase == Phase::Cooling && t->own;
    }
    const cn::Step s = g->power.step(n, now);
    if (s.unit >= 0) {
        plug::turn(printer, s.unit_on, nullptr, s.unit, "dry");
        char name[16];
        ams::unit_name(s.unit, name, sizeof(name));
        ESP_LOGI(TAG, "Printer %d, %s: plug %s", printer + 1, name, s.unit_on ? "on" : "off");
    }
    if (s.printer >= 0) {
        plug::turn(printer, s.printer == 1, nullptr, plug::kPrinterPlug, "dry");
        ESP_LOGI(TAG, "Printer %d: %s for drying", printer + 1, s.printer == 1 ? "on" : "off");
    }
    return s.changed;
}

}  // namespace

void poll(int printer)
{
    if (!state::configured(printer)) return;
    // Deadlines are times of day: without a clock nothing is judged and nothing is started.
    const bool clock = clock_set();
    Ctx *g = ensure(printer);
    if (g == nullptr) return;
    const int64_t now = time(nullptr);
    ca::View v;
    PlanOf plan[ca::kMaxUnits];
    look(printer, v, plan);

    ca::Step s;
    std::unique_ptr<Saved> saved;             // not on the stack of the printer task
    std::unique_ptr<Night> night;
    Course *course = nullptr;
    {
        std::lock_guard<std::mutex> lock(g->mu);
        for (int i = 0; i < v.count; i++) {
            g->suggested[i] = plan[i].suggested;
            g->ht[i] = plan[i].ht;
            v.units[i].goal = goal_in_effect(g, v.units[i].id, plan[i].suggested);
        }
        g->window = g->on && clock ? cn::window(g->plan, now) : cn::Window{};
        if (g->window.open(now)) {
            v.window_start = g->window.start;
            v.window_end = g->window.end;
        }
        v.night_margin = g->plan.on && !g->plan.ask ? g->plan.margin : 0;
        v.only_window = g->plan.on && g->plan.ask;
        wait_for_power(printer, g, v, now);
        const bool lost = g->view.fresh && !v.fresh;
        g->view = v;
        if (v.fresh && clock) record(g, now);
        if (g->on && clock) {
            s = g->logic.step(v, now);
            if (s.stop >= 0) {
                const printer::Dry r = printer::dry_stop(printer, s.stop);
                char name[16];
                ams::unit_name(s.stop, name, sizeof(name));
                ESP_LOGI(TAG, "Printer %d, %s: needed for the print, stop %s", printer + 1, name, r == printer::Dry::Sent ? "sent" : "not possible");
            }
            for (int i = 0; i < v.count && s.start >= 0; i++) {
                if (v.units[i].id != s.start) continue;
                // Under the lock: a halt() in between must come after this command, not before it. If it
                // is not sent, the logic notices that the AMS does not start.
                // Within a time window the drying has to be over by its end, even if this device fails.
                const int hours = s.until > 0 ? std::min(plan[i].hours, static_cast<int>((s.until - now) / 3600)) : plan[i].hours;
                const printer::Dry r = printer::dry_start(printer, s.start, plan[i].temp, hours);
                char name[16];
                ams::unit_name(s.start, name, sizeof(name));
                ESP_LOGI(TAG, "Printer %d, %s: start %s", printer + 1, name, r == printer::Dry::Sent ? "sent" : "not possible");
            }
        }
        bool keep = lost;
        if (clock) {
            remember(printer, g, now);
            keep = serve_power(printer, g, now) || keep;
        }
        refresh_info(g);
        if (keep || g->new_values >= kSaveEvery) {
            night = std::make_unique<Night>();
            night->own = g->power.own();
            night->memo = g->power.memo();
            memcpy(night->last, g->last, sizeof(night->last));
        }
        if (s.changed || g->dirty) {
            saved = std::make_unique<Saved>();
            memcpy(saved->tracks, g->logic.tracks(), sizeof(saved->tracks));
            g->dirty = false;
        }
        if (g->new_values >= kSaveEvery) {
            course = static_cast<Course *>(heap_caps_malloc(sizeof(g->course), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (course != nullptr) memcpy(course, g->course, sizeof(g->course));
            g->new_values = 0;
        }
    }
    // Flash access and event list without the lock.
    for (int i = 0; i < s.events; i++) {
        char name[16];
        ams::unit_name(s.event[i].unit, name, sizeof(name));
        events::add(kind_of(s.event[i].what), {.value = s.event[i].rh, .printer = printer, .text = name});
    }
    if (saved != nullptr) settings::store_private(run_key(printer).c_str(), saved.get(), sizeof(Saved));
    if (night != nullptr) settings::store_private(night_key(printer).c_str(), night.get(), sizeof(Night));
    if (course != nullptr) {
        if (!save_course(printer, course)) ESP_LOGW(TAG, "Humidity not saved");
        heap_caps_free(course);
    }
}

void forget_printer(int printer)
{
    if (!state::valid_printer(printer)) return;
    unlink(path(printer).c_str());
    settings::store_private(run_key(printer).c_str(), std::make_unique<Saved>().get(), sizeof(Saved));
    settings::store_private(night_key(printer).c_str(), std::make_unique<Night>().get(), sizeof(Night));
    Ctx *g = ctx(printer);
    if (g == nullptr) return;
    std::lock_guard<std::mutex> lock(g->mu);
    g->on = g->dirty = false;
    g->goals = {};
    g->logic = {};
    g->view = {};
    g->plan = {};
    g->window = {};
    g->power = {};
    for (Last &l : g->last) l = {};
    g->new_values = 0;
    for (Course &c : g->course) c = {};
    refresh_info(g);
}

Info info(int printer)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return {};
    std::lock_guard<std::mutex> lock(g->mu);
    return g->info;
}

int approve(int printer)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return 0;
    int n;
    {
        std::lock_guard<std::mutex> lock(g->mu);
        if (!g->on || !clock_set()) return 0;
        n = g->logic.approve(time(nullptr));
        g->dirty = true;
        refresh_info(g);
    }
    printer::notify_usage(printer);   // start right away, not only with the next heartbeat
    return n;
}

bool halt(int printer)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return true;
    bool ok = true;
    {
        std::lock_guard<std::mutex> lock(g->mu);
        int units[ca::kMaxUnits];
        const int n = g->logic.halt(units);
        for (int i = 0; i < n; i++) ok = printer::dry_stop(printer, units[i]) == printer::Dry::Sent && ok;
        g->dirty = true;
        refresh_info(g);
    }
    printer::notify_usage(printer);
    return ok;
}

bool retry(int printer, int unit)
{
    Ctx *g = ctx(printer);
    if (g == nullptr) return false;
    bool ok;
    {
        std::lock_guard<std::mutex> lock(g->mu);
        ok = g->on && g->logic.retry(unit);
        g->dirty = g->dirty || ok;
        refresh_info(g);
    }
    printer::notify_usage(printer);
    return ok;
}

bool set_on(int printer, bool on)
{
    Ctx *g = ensure(printer);
    if (g == nullptr) return false;
    const std::string key = settings::printer_key(settings::kDryAuto, printer);
    if (on) settings::set_str(key.c_str(), "1");
    else settings::erase(key.c_str());
    const bool ok = on || halt(printer);   // also stops what was started here
    {
        std::lock_guard<std::mutex> lock(g->mu);
        if (g->on != on) {
            g->logic = {};
            if (on) g->logic.judge_now();
        }
        g->on = on;
        g->dirty = true;
        refresh_info(g);
    }
    printer::notify_usage(printer);
    return ok;
}

bool set_plan(int printer, const cn::Plan &plan)
{
    Ctx *g = ensure(printer);
    if (g == nullptr || !plan.valid()) return false;
    settings::set_str(settings::printer_key(settings::kDryPlan, printer).c_str(), plan.text());
    ESP_LOGI(TAG, "Printer %d: schedule changed: %s", printer + 1, plan.text().c_str());
    {
        std::lock_guard<std::mutex> lock(g->mu);
        g->plan = plan;
        const int64_t now = time(nullptr);
        g->window = g->on && clock_set() ? cn::window(plan, now) : cn::Window{};
        refresh_info(g);
    }
    printer::notify_usage(printer);
    return true;
}

bool set_goal(int printer, int unit, int goal)
{
    Ctx *g = ensure(printer);
    if (g == nullptr) return false;
    std::string text;
    {
        std::lock_guard<std::mutex> lock(g->mu);
        if (!g->goals.set(unit, goal)) return false;
        text = g->goals.text();
        for (int i = 0; i < g->view.count; i++) {
            if (g->view.units[i].id == unit) g->view.units[i].goal = goal_in_effect(g, unit, g->suggested[i]);
        }
        refresh_info(g);
    }
    const std::string key = settings::printer_key(settings::kDryGoals, printer);
    if (text.empty()) settings::erase(key.c_str());
    else settings::set_str(key.c_str(), text);
    printer::notify_usage(printer);
    return true;
}

bool history(int printer, int unit, ca::History &out)
{
    Ctx *g = ctx(printer);
    if (g == nullptr || unit < 0) return false;
    std::lock_guard<std::mutex> lock(g->mu);
    for (const Course &c : g->course) {
        if (c.unit != unit) continue;
        out = c.data;
        return true;
    }
    return false;
}

}  // namespace autodry
