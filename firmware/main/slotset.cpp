#include "slotset.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

#include "ams.hpp"
#include "bambu.hpp"
#include "cali.hpp"
#include "core/filament.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "inventory.hpp"
#include "printer.hpp"
#include "state.hpp"
#include "usage.hpp"

namespace slotset {
namespace {

const char *TAG = "slotset";

struct Pending {
    uint16_t slot;
    uint32_t spool;
    int64_t since_us = 0;     // time since the spool is in and no longer being read, 0 = not yet
    bool after_job = false;   // slot is printing: set it only after the print
};
// After insertion the AMS first reads the tag. The printer then knows a Bambu spool by itself.
constexpr int64_t kSettleUs = 5 * 1000 * 1000;
std::mutex g_mutex;
std::vector<Pending> g_pending;   // only in RAM: after a restart the button is still there
// How waiting slots ended, for an open slot card. The oldest one is overwritten.
struct Outcome {
    uint16_t slot = core::slot::kNone;
    Result result = Result::Same;
    uint32_t base_seq = 0;
};
Outcome g_outcomes[8];
size_t g_next_outcome = 0;

void forget(uint16_t slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    std::erase_if(g_pending, [slot](const Pending &p) { return p.slot == slot; });
    for (Outcome &o : g_outcomes) {
        if (o.slot == slot) o = {};
    }
}

void catch_up(uint16_t slot)
{
    Outcome o{.slot = slot};
    o.base_seq = state::read_printer(core::slot::printer_of(slot), [](const state::Printer &p) { return p.cmd_seq; });
    o.result = assigned(slot);
    if (o.result == Result::Waiting || o.result == Result::Printing) return;   // waits again
    std::lock_guard<std::mutex> lock(g_mutex);
    g_outcomes[g_next_outcome++ % std::size(g_outcomes)] = o;
}

bool job_uses(uint16_t slot)
{
    const int printer = core::slot::printer_of(slot);
    const auto [busy, active] = state::read_printer(printer, [slot](const state::Printer &p) {
        bool on = false;
        for (const char *j : {"PREPARE", "SLICING", "RUNNING", "PAUSE"}) on |= strcmp(p.job_state, j) == 0;
        return std::pair(on, p.active_slot == slot);
    });
    if (!busy) return false;
    if (active) return true;
    const usage::Current c = usage::current(printer);
    for (int i = 0; i < c.count; i++) {
        if (c.lines[i].slot == slot) return true;
    }
    return false;
}

void later(uint16_t slot, uint32_t spool, bool after_job)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pending.push_back({slot, spool, 0, after_job});
}

Result apply(uint16_t slot, bool automatic)
{
    if (!printer::can_write(core::slot::printer_of(slot))) return Result::NoSigning;
    const uint32_t id = ams::spool_in(slot);
    core::Spool sp;
    bool found = false;
    if (id != 0) {
        inv::read([&](const core::Inventory &inv) {
            if (const core::Spool *p = inv.find(id)) {
                sp = *p;
                found = true;
            }
        });
    }
    if (!found) return Result::NoSpool;
    state::Tray t;
    const bool known = ams::tray(slot, t);
    if (automatic) {
        bambu::Info bi;
        if (t.loaded && bambu::get(slot, &bi)) return Result::Bambu;
        // External spool holders don't report whether a spool is present: send right away.
        const bool external = core::slot::external(slot);
        if (known && !external && (!t.filled() || t.reading)) {
            later(slot, id, false);
            return Result::Waiting;
        }
    }
    core::filament::Current cur;
    if (t.loaded) cur = {t.material, t.info_idx, t.temp_min, t.temp_max};
    core::filament::Setting set;
    if (!core::filament::setting_for(sp, cur, set)) return Result::NoProfile;
    // Spool without a color: keep the slot's color, otherwise white.
    const uint32_t rgb = sp.color_count > 0 ? sp.colors[0] : (t.loaded ? t.rgb : 0xFFFFFF);
    const bool same = automatic && t.loaded && t.rgb == rgb && strcmp(t.material, set.type) == 0 &&
                      strcmp(t.info_idx, set.idx) == 0 && t.temp_min == set.temp_min && t.temp_max == set.temp_max;
    // Change nothing during the print, not even the K value: catch up afterwards.
    if (automatic && (!same || sp.k_count > 0) && job_uses(slot)) {
        later(slot, id, true);
        return Result::Printing;
    }
    if (same) {
        cali::select(slot, id, set.idx, false);   // the K value can still be missing
        return Result::Same;
    }
    if (!printer::set_ams_filament(slot, set.type, rgb, set.temp_min, set.temp_max, set.idx)) return Result::Failed;
    cali::select(slot, id, set.idx, true);
    return Result::Sent;
}

}  // namespace

const char *result_name(Result r)
{
    switch (r) {
    case Result::Sent: return "sent";
    case Result::Same: return "same";
    case Result::Waiting: return "waiting";
    case Result::Printing: return "printing";
    case Result::Bambu: return "bambu";
    case Result::NoProfile: return "no_profile";
    case Result::NoSpool: return "no_spool";
    case Result::NoSigning: return "no_signing";
    case Result::Failed: return "failed";
    }
    return "?";
}

Result send(uint16_t slot)
{
    forget(slot);
    return apply(slot, false);
}

Result assigned(uint16_t slot)
{
    forget(slot);
    const Result r = apply(slot, true);
    ESP_LOGI(TAG, "Slot %04x assigned: %s", slot, result_name(r));
    return r;
}

void observe()
{
    Pending ready[24];   // no printer has more slots
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_pending.empty()) return;
        // Different spool assigned or assignment removed: nothing left to do.
        std::erase_if(g_pending, [](const Pending &p) { return ams::spool_in(p.slot) != p.spool; });
        const int64_t now = esp_timer_get_time();
        for (Pending &p : g_pending) {
            state::Tray t;
            const bool there = ams::tray(p.slot, t) && (core::slot::external(p.slot) || (t.filled() && !t.reading));
            if (!there) {
                p.since_us = 0;
            } else if (p.since_us == 0) {
                p.since_us = now;
            } else if (now - p.since_us >= kSettleUs && n < std::size(ready)) {
                ready[n++] = p;
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (!ready[i].after_job || !job_uses(ready[i].slot)) catch_up(ready[i].slot);
    }
}

void resume()
{
    for (const ams::Entry &e : ams::all()) {
        if (ams::unfed(e.slot)) later(e.slot, e.spool, false);
    }
}

Progress progress(uint16_t slot)
{
    using Step = Progress::Step;
    bool after_job = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = std::find_if(g_pending.begin(), g_pending.end(), [slot](const Pending &p) { return p.slot == slot; });
        if (it == g_pending.end()) {
            for (const Outcome &o : g_outcomes) {
                if (o.slot == slot) return {Step::Done, o.result, o.base_seq};
            }
            return {};
        }
        after_job = it->after_job;
    }
    if (after_job) return {.step = Step::Printing};
    state::Tray t;
    return {.step = ams::tray(slot, t) && t.filled() ? Step::Reading : Step::NoSpool};
}

}  // namespace slotset
