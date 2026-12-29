#include "ams.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "bambu.hpp"
#include "core/vacant.hpp"
#include "events.hpp"
#include "history.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "inventory.hpp"
#include "nvs.h"
#include "staging.hpp"

namespace ams {
namespace {

const char *TAG = "ams";
constexpr const char *kNs = "ams";
constexpr size_t kMax = 64;                  // assigned slots of all printers

struct Stored {
    uint16_t slot;
    uint16_t flags;              // up to 0.44.7 always 0 and not read
    uint32_t spool;
};
constexpr uint16_t kUnfed = 1;

struct Place {
    uint16_t slot;
    uint32_t spool;
    bool unfed = false;          // lies in an AMS HT, its filament was not in the feeder yet (core/vacant.hpp)
    core::vacant::Empty empty = {};
    char material[16] = {};      // only of an unfed spool: the printer does not know it
};

std::mutex g_mutex;
std::vector<Place> g_map;
std::vector<Entry> g_prev;         // last spool in this slot (one per slot), for manual selection
std::atomic<uint32_t> g_generation{0};
std::vector<uint32_t> g_removed;   // removed from the AMS, inventory not asked yet
uint32_t g_material_gen[2] = {};   // changes of the assignments and of the inventory when Place::material was read

// Incremented on every assignment change, so that the display only redraws then.
void bump_locked() { g_generation.fetch_add(1, std::memory_order_relaxed); }

uint16_t flags_of(const Entry &) { return 0; }
uint16_t flags_of(const Place &p) { return p.unfed ? kUnfed : 0; }

template <typename List>
void save_list(nvs_handle_t h, const char *key, const List &list)
{
    Stored buf[kMax] = {};
    size_t n = 0;
    for (const auto &e : list) {
        if (n == kMax) break;
        buf[n++] = {e.slot, flags_of(e), e.spool};
    }
    const esp_err_t err = n ? nvs_set_blob(h, key, buf, n * sizeof(Stored)) : nvs_erase_key(h, key);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) ESP_LOGW(TAG, "%s not saved (%d)", key, err);
}

template <typename F>
void load_list(nvs_handle_t h, const char *key, F &&add)
{
    Stored buf[kMax];
    size_t len = sizeof(buf);
    if (nvs_get_blob(h, key, buf, &len) != ESP_OK) return;
    for (size_t i = 0; i < len / sizeof(Stored); i++) {
        if (buf[i].spool != 0) add(buf[i]);
    }
}

void save_locked()
{
    bump_locked();
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    save_list(h, "map", g_map);
    save_list(h, "prev", g_prev);
    nvs_commit(h);
    nvs_close(h);
}

void remember_locked(uint16_t slot, uint32_t spool)
{
    for (Entry &e : g_prev) {
        if (e.slot == slot) {
            e.spool = spool;
            return;
        }
    }
    if (g_prev.size() < kMax) g_prev.push_back({slot, spool});
}

void remove_locked(uint16_t slot)
{
    for (auto it = g_map.begin(); it != g_map.end();) {
        it = it->slot == slot ? g_map.erase(it) : it + 1;
    }
}

// For the history of the spool. It only takes its own short lock.
void tell_out(uint32_t spool, uint16_t slot)
{
    history::Entry e;
    e.kind = history::Kind::Unloaded;
    e.slot = slot;
    history::add(spool, e);
}
// Not while holding a lock: where it comes from is in the inventory.
void tell_in(uint32_t spool, uint16_t slot)
{
    history::Entry e;
    e.kind = history::Kind::Loaded;
    e.slot = slot;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *s = inv.find(spool);
        if (s == nullptr || s->out || s->location[0] == '\0') return;
        strlcpy(e.from, s->location, sizeof(e.from));
        if (s->place != 0) e.from_place = s->place;
    });
    history::add(spool, e);
}

// Not while holding the state lock or the own one: the inventory has its own. Does nothing without a change.
void read_materials()
{
    const uint32_t gen[2] = {generation(), inv::generation()};
    std::vector<Entry> unfed;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (gen[0] == g_material_gen[0] && gen[1] == g_material_gen[1]) return;
        g_material_gen[0] = gen[0];
        g_material_gen[1] = gen[1];
        for (const Place &p : g_map) {
            if (p.unfed) unfed.push_back({p.slot, p.spool});
        }
    }
    for (const Entry &e : unfed) {
        char material[sizeof(Place::material)] = {};
        inv::read([&](const core::Inventory &inv) {
            if (const core::Spool *s = inv.find(e.spool)) strlcpy(material, s->material, sizeof(material));
        });
        std::lock_guard<std::mutex> lock(g_mutex);
        for (Place &p : g_map) {
            if (p.slot == e.slot && p.spool == e.spool) memcpy(p.material, material, sizeof(material));
        }
    }
}

}  // namespace

void start()
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        nvs_handle_t h;
        if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
        load_list(h, "map", [](const Stored &s) { g_map.push_back({.slot = s.slot, .spool = s.spool, .unfed = (s.flags & kUnfed) != 0}); });
        load_list(h, "prev", [](const Stored &s) { g_prev.push_back({s.slot, s.spool}); });
        nvs_close(h);
        ESP_LOGI(TAG, "%u assignments loaded", static_cast<unsigned>(g_map.size()));
    }
    read_materials();
}

uint32_t generation() { return g_generation.load(std::memory_order_relaxed); }

uint32_t spool_in(uint16_t slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Place &e : g_map) {
        if (e.slot == slot) return e.spool;
    }
    return 0;
}

void spools(std::vector<uint32_t> &out)
{
    for (const Entry &e : all()) out.push_back(e.spool);
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Entry &e : g_prev) out.push_back(e.spool);
}

uint32_t previous(uint16_t slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Entry &e : g_prev) {
        if (e.slot == slot) return e.spool;
    }
    return 0;
}

bool reserved(uint16_t slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Place &p : g_map) {
        if (p.slot == slot) return p.empty.fresh;
    }
    return false;
}

bool unfed(uint16_t slot, char *material, size_t cap)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Place &p : g_map) {
        if (p.slot != slot || !p.unfed) continue;
        if (material != nullptr) strlcpy(material, p.material, cap);
        return true;
    }
    return false;
}

bool slot_of(uint32_t spool, uint16_t *slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Place &e : g_map) {
        if (e.spool == spool) {
            *slot = e.slot;
            return true;
        }
    }
    return false;
}

void assign(uint16_t slot, uint32_t spool)
{
    uint32_t displaced = 0;   // spool that was in this slot until now
    bool stays = false;       // it is in this slot already
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const Place &e : g_map) {
            if (e.slot == slot && e.spool != spool) displaced = e.spool;
            if (e.slot == slot && e.spool == spool) stays = true;
            if (e.slot != slot && e.spool == spool) {   // moves to another slot
                remember_locked(e.slot, spool);
                tell_out(spool, e.slot);
            }
        }
        if (displaced != 0) remember_locked(slot, displaced);
        remove_locked(slot);
        if (spool != 0) {
            for (auto it = g_map.begin(); it != g_map.end();) {
                it = it->spool == spool ? g_map.erase(it) : it + 1;
            }
            if (g_map.size() < kMax) {
                g_map.push_back({.slot = slot, .spool = spool, .unfed = core::vacant::may_lie(slot), .empty = {.fresh = true}});
            }
        }
        save_locked();
    }
    read_materials();
    if (spool != 0) {
        events::add(events::Kind::Assigned, {.spool = spool, .slot = slot});
    } else if (displaced != 0) {
        events::add(events::Kind::Unassigned, {.spool = displaced, .slot = slot});
    }
    if (displaced != 0) tell_out(displaced, slot);
    if (spool != 0 && !stays) tell_in(spool, slot);
    // The spool has left its storage place (the place stays reserved for it).
    if (spool != 0) inv::set_out(spool, true);
    // The previous one is out of the AMS (unless it is now in another slot).
    if (displaced != 0) {
        uint16_t other;
        if (!slot_of(displaced, &other)) inv::weigh_after_removal(displaced);
    }
    // Unknown Bambu spool in the slot: the chosen spool gets its identifier.
    bambu::on_assigned(slot, spool);
    staging::on_assigned(slot, spool);
}

void forget_spool(uint32_t spool)
{
    staging::forget(spool);
    std::lock_guard<std::mutex> lock(g_mutex);
    bool changed = false;
    for (auto it = g_map.begin(); it != g_map.end();) {
        if (it->spool == spool) {
            remember_locked(it->slot, spool);
            tell_out(spool, it->slot);
            it = g_map.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) save_locked();
}

void observe(int printer, const state::Printer &p)
{
    if (p.link != state::PrinterLink::Online) return;
    const int64_t now = esp_timer_get_time();
    std::lock_guard<std::mutex> lock(g_mutex);
    bool changed = false;
    for (auto it = g_map.begin(); it != g_map.end();) {
        if (core::slot::printer_of(it->slot) != printer) {
            ++it;
            continue;
        }
        // Only reported slots count (not reported = unknown).
        const state::Tray *t = state::find_tray(p, it->slot);
        const bool was_unfed = it->unfed;
        const bool release = core::vacant::release(t != nullptr, t != nullptr && t->filled(), now, it->empty, it->unfed);
        if (it->unfed != was_unfed) changed = true;
        if (release) {
            ESP_LOGI(TAG, "Slot %04x empty, assignment cleared", it->slot);
            events::add(events::Kind::Unassigned, {.spool = it->spool, .slot = it->slot});
            if (g_removed.size() < kMax) g_removed.push_back(it->spool);
            remember_locked(it->slot, it->spool);
            tell_out(it->spool, it->slot);
            it = g_map.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) save_locked();
}

void process_removed()
{
    read_materials();
    std::vector<uint32_t> list;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_removed.empty()) return;
        list.swap(g_removed);
    }
    for (uint32_t spool : list) {
        if (inv::weigh_after_removal(spool)) ESP_LOGI(TAG, "Spool %u marked for weighing", static_cast<unsigned>(spool));
    }
}

void forget_printer(int printer)
{
    std::vector<uint32_t> removed;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto here = [printer](const auto &e) { return core::slot::printer_of(e.slot) == printer; };
        for (const Place &e : g_map) {
            if (!here(e)) continue;
            removed.push_back(e.spool);
            tell_out(e.spool, e.slot);
        }
        const size_t before = g_map.size() + g_prev.size();
        std::erase_if(g_map, here);
        std::erase_if(g_prev, here);
        if (g_map.size() + g_prev.size() != before) save_locked();
    }
    for (uint32_t spool : removed) inv::weigh_after_removal(spool);
}

bool tray(uint16_t slot, state::Tray &out)
{
    return state::read_printer(core::slot::printer_of(slot), [&](const state::Printer &p) {
        const state::Tray *t = state::find_tray(p, slot);
        if (t != nullptr) out = *t;
        return t != nullptr;
    });
}

void slot_name(uint16_t slot, char *out, size_t cap)
{
    char name[12];
    short_name(slot, name, sizeof(name));
    if (state::several()) {
        snprintf(out, cap, "P%d %s", core::slot::printer_of(slot) + 1, name);
    } else {
        snprintf(out, cap, "%s", name);
    }
}

void short_name(uint16_t slot, char *out, size_t cap) { core::slot::name(slot, out, cap); }
void unit_name(int unit, char *out, size_t cap) { core::slot::unit_name(unit, out, cap); }

std::vector<Entry> all()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<Entry> list;
    list.reserve(g_map.size());
    for (const Place &p : g_map) list.push_back({p.slot, p.spool});
    return list;
}

}  // namespace ams
