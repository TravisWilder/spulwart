#include "cali.hpp"

#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <new>
#include <vector>

#include "ams.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "inventory.hpp"
#include "printer.hpp"
#include "state.hpp"

namespace cali {
namespace {

const char *TAG = "cali";

constexpr int64_t kSec = 1000 * 1000;
constexpr int64_t kFreshUs = 60 * kSec;      // maximum age of the table when selecting: numbers expire
constexpr int64_t kAskEveryUs = 8 * kSec;    // ask again if there is no answer
constexpr int kAskMax = 3;
constexpr int64_t kConfirmUs = 20 * kSec;    // how long the printer may take to report the selection
constexpr int64_t kFirstReadUs = 40 * kSec;  // after connecting, once the load has settled
constexpr int64_t kRestoreUs = 60 * kSec;

struct Job {
    uint16_t slot;
    uint32_t spool;
    char filament[12];
    bool after_write = false;       // the slot has just been set, which resets the selection
    int asked = 0;
    int64_t asked_us = 0;
    int want = core::cali::kNone;   // selected number while the confirmation is pending
    int64_t sent_us = 0;
};

std::mutex g_mutex;
// Per printer
struct Per {
    core::cali::Table *table = nullptr;
    int64_t table_us = 0;
    uint32_t session = 0;       // connection for which reading or restoring has already been done
    bool read_done = false, restore_done = false;
};
Per g_per[state::kMaxPrinters];
std::vector<Job> g_jobs;
std::map<uint16_t, State> g_states;
std::atomic<uint32_t> g_gen{1};

core::cali::Table *table(int printer)   // with lock held
{
    if (!state::valid_printer(printer)) return nullptr;
    Per &own = g_per[printer];
    if (own.table == nullptr) {
        void *p = heap_caps_malloc(sizeof(core::cali::Table), MALLOC_CAP_SPIRAM);
        if (p != nullptr) own.table = new (p) core::cali::Table();
    }
    return own.table;
}

void set_state(uint16_t slot, State s)   // with lock held
{
    if (g_states[slot] == s) return;
    g_states[slot] = s;
    g_gen++;
}

struct Printer {   // what is needed from the printer here
    int index;
    bool online, busy;
    uint32_t connects;
    int64_t online_since;
    core::cali::Nozzle nozzle[state::kMaxExtruders];
    int extruders, current;
};

Printer printer_now(int index)
{
    return state::read_printer(index, [index](const state::Printer &s) {
        Printer p = {};
        p.index = index;
        p.online = s.link == state::PrinterLink::Online;
        for (const char *j : {"PREPARE", "SLICING", "RUNNING", "PAUSE"}) p.busy |= strcmp(s.job_state, j) == 0;
        p.connects = s.connects;
        p.online_since = s.online_since_us;
        for (int i = 0; i < state::kMaxExtruders; i++) p.nozzle[i] = s.nozzle[i];
        p.extruders = state::kMaxExtruders;
        p.current = s.ext_state >= 0 ? (s.ext_state >> 4) & 0xF : 0;
        return p;
    });
}

int slot_extruder(uint16_t slot)
{
    if (core::slot::external(slot)) {
        // Holder 254 belongs to the second extruder, 255 to the first.
        state::Tray t;
        return ams::tray(slot, t) && t.id == 254 ? 1 : 0;
    }
    return state::read_printer(core::slot::printer_of(slot), [slot](const state::Printer &p) {
        for (int u = 0; u < p.unit_count; u++) {
            if (p.units[u].id == core::slot::unit_of(slot)) return static_cast<int>(p.units[u].extruder);
        }
        return -1;
    });
}

// Request the table for the mounted diameters.
bool request(const Printer &p)
{
    char seen[state::kMaxExtruders + 1][5] = {};
    int n = 0;
    bool ok = false;
    for (int i = 0; i < p.extruders; i++) {
        const char *d = p.nozzle[i].diameter;
        if (*d == '\0') continue;
        bool dup = false;
        for (int j = 0; j < n; j++) dup |= strcmp(seen[j], d) == 0;
        if (dup) continue;
        strlcpy(seen[n++], d, sizeof(seen[0]));
    }
    if (n == 0) strlcpy(seen[n++], "0.4", sizeof(seen[0]));
    for (int i = 0; i < n; i++) {
        printer::CaliQuery q;
        strlcpy(q.diameter, seen[i], sizeof(q.diameter));
        ok |= printer::request_cali(p.index, q);
    }
    return ok;
}

// Advance one job. true = done.
bool step(Job &j, const Printer &p, int64_t now)
{
    if (ams::spool_in(j.slot) != j.spool || !p.online) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_state(j.slot, State::None);
        return true;
    }
    state::Tray t;
    const bool known = ams::tray(j.slot, t);
    if (j.want != core::cali::kNone) {
        // Trust it only after 3 s: until then the state still holds the report from before the command.
        const bool ok = known && t.cali_idx == j.want && now - j.sent_us > 3 * kSec;
        if (!ok && now - j.sent_us < kConfirmUs) return false;
        std::lock_guard<std::mutex> lock(g_mutex);
        set_state(j.slot, ok ? State::Ok : State::Failed);
        if (!ok) ESP_LOGW(TAG, "Slot %04x: K profile %d not accepted (reports %d)", j.slot, j.want, t.cali_idx);
        return true;
    }
    core::KChoice k[core::kMaxK];
    int n = 0;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *s = inv.find(j.spool)) {
            n = s->k_count;
            for (int i = 0; i < n; i++) k[i] = s->k[i];
        }
    });
    const int c = core::cali::pick(k, n, p.index, p.nozzle, p.extruders, slot_extruder(j.slot), p.current);
    int idx = core::cali::kNone;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (n == 0 || c < 0) {
            set_state(j.slot, n == 0 ? State::None : State::NoNozzle);
            return true;
        }
        const Per &own = g_per[p.index];
        const bool fresh = own.table_us != 0 && now - own.table_us < kFreshUs;
        if (fresh) {
            const core::cali::Row *r = own.table != nullptr ? own.table->find(j.filament, k[c]) : nullptr;
            if (r == nullptr) {
                set_state(j.slot, State::Missing);
                return true;
            }
            idx = r->idx;
            if (!j.after_write && known && t.cali_idx == idx && strcmp(t.info_idx, j.filament) == 0) {
                set_state(j.slot, State::Ok);
                return true;
            }
        } else if (j.asked >= kAskMax && now - j.asked_us > kAskEveryUs) {
            set_state(j.slot, State::Failed);
            return true;
        }
    }
    if (idx == core::cali::kNone) {
        if (j.asked == 0 || now - j.asked_us > kAskEveryUs) {
            request(p);
            j.asked++;
            j.asked_us = now;
        }
        return false;
    }
    printer::CaliSelect sel;
    sel.slot = j.slot;
    sel.idx = static_cast<int16_t>(idx);
    strlcpy(sel.filament, j.filament, sizeof(sel.filament));
    strlcpy(sel.diameter, k[c].diameter, sizeof(sel.diameter));
    if (!printer::select_cali(sel)) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_state(j.slot, State::Failed);
        return true;
    }
    j.want = idx;
    j.sent_us = now;
    return false;
}

// After a printer restart the selection per slot is gone (cali_idx -1): select again once per
// connection, as long as nothing is printing.
void restore(int printer)
{
    for (const ams::Entry &e : ams::all()) {
        if (core::slot::printer_of(e.slot) != printer) continue;
        state::Tray t;
        if (!ams::tray(e.slot, t) || !t.loaded || t.cali_idx >= 0 || t.info_idx[0] == '\0') continue;
        bool has = false;
        inv::read([&](const core::Inventory &inv) {
            const core::Spool *s = inv.find(e.spool);
            has = s != nullptr && s->k_count > 0 && (s->profile_id[0] == '\0' || strcmp(s->profile_id, t.info_idx) == 0);
        });
        if (has) select(e.slot, e.spool, t.info_idx, false);
    }
}

}  // namespace

const char *state_name(State s)
{
    switch (s) {
    case State::None: return "none";
    case State::Pending: return "pending";
    case State::Ok: return "ok";
    case State::Missing: return "missing";
    case State::NoNozzle: return "no_nozzle";
    case State::Failed: return "failed";
    }
    return "?";
}

void read(int printer, const std::function<void(const core::cali::Table &)> &fn)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (const core::cali::Table *t = table(printer)) fn(*t);
}

uint32_t generation() { return g_gen.load(); }

int64_t age_s(int printer)
{
    if (!state::valid_printer(printer)) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    const int64_t at = g_per[printer].table_us;
    return at == 0 ? -1 : (esp_timer_get_time() - at) / kSec;
}

bool refresh(int printer) { return state::valid_printer(printer) && request(printer_now(printer)); }

void select(uint16_t slot, uint32_t spool, const char *filament, bool after_write)
{
    bool has = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *s = inv.find(spool);
        has = s != nullptr && s->k_count > 0;
    });
    std::lock_guard<std::mutex> lock(g_mutex);
    std::erase_if(g_jobs, [slot](const Job &j) { return j.slot == slot; });
    if (!has) {
        set_state(slot, State::None);
        return;
    }
    Job j = {};
    j.slot = slot;
    j.spool = spool;
    j.want = core::cali::kNone;
    j.after_write = after_write;
    strlcpy(j.filament, filament, sizeof(j.filament));
    g_jobs.push_back(j);
    set_state(slot, State::Pending);
}

State state_of(uint16_t slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_states.find(slot);
    return it == g_states.end() ? State::None : it->second;
}

void on_reply(int printer, JsonObjectConst print)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    core::cali::Table *t = table(printer);
    if (t == nullptr) return;
    if (!t->apply(print)) {
        ESP_LOGW(TAG, "Table rejected: %s, errno %d", print["reason"] | "?", print["errno"] | 0);
        return;
    }
    g_per[printer].table_us = esp_timer_get_time();
    g_gen++;
    ESP_LOGI(TAG, "%d K profiles on printer %d", t->size(), printer + 1);
}

void forget_printer(int printer)
{
    if (!state::valid_printer(printer)) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto here = [printer](uint16_t slot) { return core::slot::printer_of(slot) == printer; };
    std::erase_if(g_jobs, [&](const Job &j) { return here(j.slot); });
    std::erase_if(g_states, [&](const auto &e) { return here(e.first); });
    if (g_per[printer].table != nullptr) new (g_per[printer].table) core::cali::Table();   // 8 KB: not via the stack
    g_per[printer].table_us = 0;
    g_gen++;
}

void observe(int printer)
{
    const Printer p = printer_now(printer);
    const int64_t now = esp_timer_get_time();
    Per &own = g_per[printer];
    if (p.connects != own.session) {
        own.session = p.connects;
        own.read_done = own.restore_done = false;
    }
    if (p.online && printer::can_write(printer) && p.online_since != 0) {
        if (!own.read_done && now - p.online_since > kFirstReadUs) {
            own.read_done = true;
            request(p);
        }
        if (!own.restore_done && !p.busy && now - p.online_since > kRestoreUs) {
            own.restore_done = true;
            restore(printer);
        }
    }
    std::vector<Job> jobs;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        std::erase_if(g_jobs, [&](const Job &j) {
            if (core::slot::printer_of(j.slot) != printer) return false;
            jobs.push_back(j);
            return true;
        });
        if (jobs.empty()) return;
    }
    // Without lock: step reads state, slots and inventory.
    std::erase_if(jobs, [&](Job &j) { return step(j, p, now); });
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Job &j : jobs) {
        // Requested again in the meantime? Then the new job counts.
        bool replaced = false;
        for (const Job &g : g_jobs) replaced |= g.slot == j.slot;
        if (!replaced) g_jobs.push_back(j);
    }
}

}  // namespace cali
