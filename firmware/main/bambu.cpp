#include "bambu.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "ams.hpp"
#include "esp_log.h"
#include "inventory.hpp"
#include "state.hpp"
#include "psram.hpp"

namespace bambu {
namespace {

const char *TAG = "bambu";
constexpr size_t kMax = 40;          // per printer: 8 units x 4 + external
constexpr int kRemembered = 8;       // identifiers already announced

struct Entry {
    uint16_t slot;
    core::bambu::TrayTag tag;
};

std::mutex g_mu;
std::vector<Entry, core::PsramAlloc<Entry>> g_slots;
bool g_warm[state::kMaxPrinters] = {};   // first report with an AMS list processed
std::atomic<uint32_t> g_generation{0};
std::atomic<uint32_t> g_announce_seq{0};
std::atomic<uint16_t> g_announce_slot{0};
char g_announced[kRemembered][33] = {};
int g_announced_next = 0;

// Used only in the printer's task (observe): keep it off that task's stack.
core::bambu::TrayTag g_parsed;
core::bambu::TrayTag g_work;

void bump() { g_generation.fetch_add(1, std::memory_order_relaxed); }

Entry *find_locked(uint16_t slot)
{
    for (Entry &e : g_slots) {
        if (e.slot == slot) return &e;
    }
    return nullptr;
}

// Identifier announced before? If not, remember it. With g_mu held.
bool announced_before_locked(const char *uuid)
{
    for (const char *u : g_announced) {
        if (strcmp(u, uuid) == 0) return true;
    }
    memcpy(g_announced[g_announced_next], uuid, 33);
    g_announced_next = (g_announced_next + 1) % kRemembered;
    return false;
}

// Take over a reported slot. true = new identifier (decision needed).
bool update_slot(uint16_t slot, const core::bambu::TrayTag &t)
{
    std::lock_guard<std::mutex> lock(g_mu);
    Entry *e = find_locked(slot);
    if (e == nullptr) {
        if (!t.present()) return false;
        if (g_slots.size() >= kMax * state::kMaxPrinters) return false;
        g_slots.push_back({slot, t});
        bump();
        return true;
    }
    const bool changed = strcmp(e->tag.uuid, t.uuid) != 0;
    if (!t.present()) {
        g_slots.erase(g_slots.begin() + (e - g_slots.data()));
        bump();
        return false;
    }
    if (changed) bump();
    e->tag = t;
    return changed;
}

// Forget slots that the report no longer lists (unit removed).
void drop_missing(int printer, bool externals, const uint16_t *seen, size_t n)
{
    std::lock_guard<std::mutex> lock(g_mu);
    for (auto it = g_slots.begin(); it != g_slots.end();) {
        // Different printer or different kind: not affected
        bool listed = core::slot::printer_of(it->slot) != printer || core::slot::external(it->slot) != externals;
        for (size_t i = 0; i < n && !listed; i++) listed = seen[i] == it->slot;
        if (listed) {
            ++it;
        } else {
            it = g_slots.erase(it);
            bump();
        }
    }
}

const char *action_name(core::bambu::Action a)
{
    switch (a) {
        case core::bambu::Action::None: return "passt";
        case core::bambu::Action::Assign: return "zugeordnet";
        case core::bambu::Action::LinkAssign: return "found by its tag";
        case core::bambu::Action::Link: return "linked";
        case core::bambu::Action::Offer: return "unbekannt";
    }
    return "?";
}

// New identifier in a slot: find the spool and act (without holding the own lock).
void decide(uint16_t slot)
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const Entry *e = find_locked(slot);
        if (e == nullptr) return;
        g_work = e->tag;
    }
    const uint32_t assigned = ams::spool_in(slot);
    core::bambu::Decision d;
    inv::read([&](const core::Inventory &inv) { d = core::bambu::decide(inv, g_work, assigned); });
    char name[16];
    ams::slot_name(slot, name, sizeof(name));
    ESP_LOGI(TAG, "%s: Bambu spool %s, %s", name, g_work.sub_brand[0] ? g_work.sub_brand : g_work.material,
             action_name(d.action));
    switch (d.action) {
        case core::bambu::Action::Assign:
            ams::assign(slot, d.spool);
            break;
        case core::bambu::Action::LinkAssign:
            inv::set_bambu(d.spool, g_work.uuid);
            ams::assign(slot, d.spool);
            break;
        case core::bambu::Action::Link:
            inv::set_bambu(d.spool, g_work.uuid);
            break;
        case core::bambu::Action::Offer: {
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_warm[core::slot::printer_of(slot)] && !announced_before_locked(g_work.uuid)) {
                g_announce_slot.store(slot);
                g_announce_seq.fetch_add(1);
            }
            break;
        }
        case core::bambu::Action::None:
            break;
    }
    if (d.spool != 0) ESP_LOGI(TAG, "%s: spool %u", name, static_cast<unsigned>(d.spool));
    bump();
}

}  // namespace

void observe(int printer, JsonObjectConst p)
{
    uint16_t changed[kMax];
    size_t n_changed = 0;
    uint16_t seen[kMax];
    size_t n_seen = 0;

    JsonArrayConst units = p["ams"]["ams"];
    if (!units.isNull()) {
        for (JsonObjectConst u : units) {
            const char *uid = u["id"] | "";
            const int unit = u["id"].is<const char *>() ? atoi(uid) : (u["id"] | -1);
            if (unit < 0) continue;
            for (JsonObjectConst t : u["tray"].as<JsonArrayConst>()) {
                const int tray = t["id"].is<const char *>() ? atoi(t["id"].as<const char *>()) : (t["id"] | -1);
                if (tray < 0 || n_seen == kMax) continue;
                const uint16_t slot = ams::key(printer, unit, tray);
                seen[n_seen++] = slot;
                core::bambu::parse(t, g_parsed);
                if (update_slot(slot, g_parsed) && n_changed < kMax) changed[n_changed++] = slot;
            }
        }
        drop_missing(printer, false, seen, n_seen);
    }
    JsonArrayConst vir = p["vir_slot"];
    JsonObjectConst vt = p["vt_tray"];
    if (!vir.isNull() || !vt.isNull()) {
        n_seen = 0;
        int i = 0;
        auto one = [&](JsonObjectConst t) {
            const uint16_t slot = ams::key(printer, ams::kExternalUnit, i++);
            seen[n_seen++] = slot;
            core::bambu::parse(t, g_parsed);
            if (update_slot(slot, g_parsed) && n_changed < kMax) changed[n_changed++] = slot;
        };
        if (!vir.isNull()) {
            for (JsonObjectConst t : vir) {
                if (n_seen == 2) break;   // same as state::kMaxExternal
                one(t);
            }
        } else {
            one(vt);
        }
        drop_missing(printer, true, seen, n_seen);
    }

    for (size_t i = 0; i < n_changed; i++) decide(changed[i]);
    if (!units.isNull()) {
        std::lock_guard<std::mutex> lock(g_mu);
        g_warm[printer] = true;   // from now on new identifiers count as newly inserted
    }
}

void forget_printer(int printer)
{
    drop_missing(printer, false, nullptr, 0);
    drop_missing(printer, true, nullptr, 0);
    std::lock_guard<std::mutex> lock(g_mu);
    g_warm[printer] = false;
}

void on_assigned(uint16_t slot, uint32_t spool)
{
    if (spool == 0) return;
    char uuid[33], material[16];
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const Entry *e = find_locked(slot);
        if (e == nullptr) return;
        memcpy(uuid, e->tag.uuid, sizeof(uuid));
        memcpy(material, e->tag.material, sizeof(material));
    }
    bool offer = false, fits = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *holder = inv.find_by_bambu(uuid);
        offer = holder == nullptr || holder->archived;
        const core::Spool *s = inv.find(spool);
        fits = s != nullptr && core::bambu::material_matches(material, s->material);
    });
    if (!offer || !fits) return;
    if (inv::set_bambu(spool, uuid) == core::Result::Ok) {
        char name[16];
        ams::slot_name(slot, name, sizeof(name));
        ESP_LOGI(TAG, "%s: spool %u linked to the Bambu spool", name, static_cast<unsigned>(spool));
        bump();
    }
}

List all()
{
    List out;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        out.reserve(g_slots.size());
        for (const Entry &e : g_slots) {
            Info i;
            i.slot = e.slot;
            i.tag = e.tag;
            out.push_back(i);
        }
    }
    inv::read([&](const core::Inventory &inv) {
        for (Info &i : out) {
            const core::Spool *s = inv.find_by_bambu(i.tag.uuid);
            i.spool = (s != nullptr && !s->archived) ? s->id : 0;
        }
    });
    return out;
}

bool get(uint16_t slot, Info *out)
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        const Entry *e = find_locked(slot);
        if (e == nullptr) return false;
        out->slot = slot;
        out->tag = e->tag;
    }
    uint32_t id = 0;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *s = inv.find_by_bambu(out->tag.uuid);
        id = (s != nullptr && !s->archived) ? s->id : 0;
    });
    out->spool = id;
    return true;
}

uint32_t generation() { return g_generation.load(std::memory_order_relaxed); }

uint32_t announce_seq(uint16_t *slot)
{
    if (slot != nullptr) *slot = g_announce_slot.load();
    return g_announce_seq.load();
}

core::Result create(uint16_t slot, uint32_t *id)
{
    static std::mutex mu;   // web and display; the spool is kept off their stacks
    static Info &info = keep<Info>();
    static core::Spool &s = keep<core::Spool>();
    std::lock_guard<std::mutex> lock(mu);
    if (!get(slot, &info)) return core::Result::NotFound;
    if (info.spool != 0) {
        ams::assign(slot, info.spool);
        *id = info.spool;
        return core::Result::Ok;
    }
    s = core::bambu::spool_from(info.tag);
    s.bambu[0] = '\0';   // a retired spool may still carry the identifier: set_bambu takes it away
    const core::Result r = inv::add(s);
    if (r != core::Result::Ok) return r;
    inv::set_bambu(s.id, info.tag.uuid);
    ams::assign(slot, s.id);
    char name[16];
    ams::slot_name(slot, name, sizeof(name));
    ESP_LOGI(TAG, "%s: spool %u created from the Bambu spool", name, static_cast<unsigned>(s.id));
    bump();
    *id = s.id;
    return core::Result::Ok;
}

std::vector<uint32_t> candidates(uint16_t slot, size_t max)
{
    static std::mutex mu;
    static Info &info = keep<Info>();
    std::lock_guard<std::mutex> lock(mu);
    if (!get(slot, &info)) return {};
    const uint32_t assigned = ams::spool_in(slot);
    // Get the assignment of the other slots first (not while holding the inventory lock).
    const std::vector<ams::Entry> map = ams::all();
    std::vector<uint32_t> out;
    inv::read([&](const core::Inventory &inv) {
        out = core::bambu::candidates(inv, info.tag, assigned, max, [&](uint32_t id) {
            for (const ams::Entry &e : map) {
                if (e.spool == id && e.slot != slot) return true;
            }
            return false;
        });
    });
    return out;
}

}  // namespace bambu
