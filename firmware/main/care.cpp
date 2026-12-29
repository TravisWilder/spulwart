#include "care.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "ams.hpp"
#include "core/autodry.hpp"
#include "core/care.hpp"
#include "drying.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "events.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "history.hpp"
#include "inventory.hpp"
#include "psram.hpp"
#include "state.hpp"

namespace care {
namespace {

const char *TAG = "care";
constexpr int kTickS = 60;
constexpr int kAirEvery = 10;        // ticks: dry air is checked every ten minutes
constexpr int kStayFirst = 5, kStayEvery = 360;   // … whether a spool has been in its AMS for a week, every six hours
constexpr int kAirChanges = 16;      // at a time; the rest with the next tick (the journal queue holds 32)

struct Watch {
    int unit = -1;
    core::care::Heat heat;
};
struct Watches {
    Watch of[state::kMaxPrinters][state::kMaxUnits];
};
// Only for the task; in PSRAM (1.7 KB).
Watch (&watches(int printer))[state::kMaxUnits]
{
    static Watches &w = keep<Watches>();
    return w.of[printer];
}

struct Seen {                        // one AMS in the last report
    int id = -1;
    int rh = -1;
    core::care::Heat::Look look;
    int trays[state::kTraysPerUnit] = {};
    int tray_count = 0;
};

// Returns the number of AMS; 0 = no current report.
int look(int printer, Seen (&out)[state::kMaxUnits])
{
    static_assert(state::kTraysPerUnit <= core::care::kMaxSlots);
    return state::read_printer(printer, [&](const state::Printer &p) {
        if (p.link != state::PrinterLink::Online || !p.job_fresh) return 0;
        int n = 0;
        for (int i = 0; i < p.unit_count && i < state::kMaxUnits; i++) {
            const state::Unit &u = p.units[i];
            Seen &s = out[n++];
            s = {};
            s.id = u.id;
            s.rh = u.humidity_pct;
            const drying::Load load(printer, u);
            const core::dry::Plan plan = drying::plan(u, load);
            s.look.left_min = u.dry_min;
            s.look.set_hours = u.dry_hours;
            s.look.temp = u.dry_temp;
            s.look.need_temp = plan.temp;
            s.look.need_hours = core::autodry::stage_hours(plan.hours);
            for (size_t k = 0; k < load.count; k++) s.trays[s.tray_count++] = load.list[k].tray;
        }
        return n;
    });
}

Watch *watch_of(int printer, int unit)
{
    Watch *free = nullptr;
    for (Watch &w : watches(printer)) {
        if (w.unit == unit) return &w;
        if (free == nullptr && w.unit < 0) free = &w;
    }
    if (free != nullptr) *free = {.unit = unit, .heat = {}};
    return free;
}

void tell_dried(int printer, int unit, const core::care::Heat::End &end)
{
    namespace ch = core::history;
    history::Entry e;
    e.kind = history::Kind::Dried;
    e.slot = ams::key(printer, unit, 0);   // for the whole AMS
    e.minutes = end.min;
    if (end.temp > 0) e.temp = end.temp;
    e.mark = static_cast<uint8_t>((end.counts ? 0 : end.cold ? ch::kCold : ch::kShort) | (end.lost ? ch::kAtLeast : 0));
    history::add(end.spool, e);
}

void watch_heat(int printer, Seen (&seen)[state::kMaxUnits], int count)
{
    for (Watch &w : watches(printer)) {   // an AMS that is no longer there makes room
        if (count > 0 && w.unit >= 0 && std::none_of(seen, seen + count, [&](const Seen &s) { return s.id == w.unit; })) w = {};
    }
    for (int i = 0; i < count; i++) {
        Seen &s = seen[i];
        Watch *w = s.id >= 0 ? watch_of(printer, s.id) : nullptr;
        if (w == nullptr) continue;
        for (int k = 0; k < s.tray_count; k++) {
            const uint16_t slot = ams::key(printer, s.id, s.trays[k]);
            if (ams::unfed(slot) || !ams::reserved(slot)) s.look.spools[s.look.count++] = ams::spool_in(slot);
        }
        uint32_t done[core::care::kMaxSlots];
        core::care::Heat::Ends ends;
        const int n = w->heat.feed(s.look, esp_timer_get_time() / 1000000, done, &ends);
        for (int k = 0; k < ends.count; k++) tell_dried(printer, s.id, ends.list[k]);
        if (n == 0) continue;
        const int known = inv::mark_dried(done, n);
        char name[16];
        ams::unit_name(s.id, name, sizeof(name));
        ESP_LOGI(TAG, "Printer %d, %s: %d spools entered as dried", printer + 1, name, known);
        if (known > 0) events::add(core::events::Kind::SpoolsDried, {.value = known, .printer = printer, .text = name});
    }
}

// true = not everything was entered yet.
bool watch_air()
{
    struct Unit {
        int printer, id, rh;
    };
    std::vector<Unit> units;
    for (int i = 0; i < state::kMaxPrinters; i++) {
        Seen seen[state::kMaxUnits];
        const int n = state::configured(i) ? look(i, seen) : 0;
        for (int k = 0; k < n; k++) units.push_back({i, seen[k].id, seen[k].rh});
    }
    const std::vector<ams::Entry> in_slot = ams::all();
    using core::care::Air;
    return inv::settle_air([&](const core::Inventory &inv, const core::Spool &s) {
        for (const ams::Entry &e : in_slot) {
            if (e.spool != s.id) continue;
            const int unit = core::slot::unit_of(e.slot);
            if (unit == ams::kExternalUnit) return Air::Open;
            for (const Unit &u : units) {
                if (u.printer == core::slot::printer_of(e.slot) && u.id == unit) return core::care::ams_air(u.rh, s.dry_from > 0);
            }
            return Air::Unknown;   // the printer is off
        }
        const core::Location *l = s.out ? nullptr : inv.find_location(s.location);
        return l != nullptr && l->dry ? Air::Dry : Air::Open;
    }, kAirChanges);
}

void task(void *)
{
    for (int tick = 0;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(kTickS * 1000));
        // The date is entered: nothing without a clock.
        if (!state::read([](const state::Common &s) { return s.net.time_synced; })) continue;
        for (int i = 0; i < state::kMaxPrinters; i++) {
            if (!state::configured(i)) continue;
            Seen seen[state::kMaxUnits];
            watch_heat(i, seen, look(i, seen));
        }
        static int stay = kStayFirst;
        if (--stay <= 0) {
            for (const ams::Entry &e : ams::all()) history::check(e.spool, e.slot);
            stay = kStayEvery;
        }
        static bool more = true;
        if (more || tick % kAirEvery == 0) more = watch_air();
    }
}

}  // namespace

void start()
{
    if (xTaskCreatePinnedToCoreWithCaps(task, "care", 6144, nullptr, 1, nullptr, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "out of memory");
    }
}

}  // namespace care
