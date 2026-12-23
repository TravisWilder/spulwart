#include "ams.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>

#include "bambu.hpp"
#include "events.hpp"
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
constexpr int64_t kEmptyClearUs = 30 * 1000 * 1000;
constexpr int64_t kInsertUs = 180 * 1000 * 1000;   // time to insert the spool after assigning an empty slot

struct Stored {
    uint16_t slot;
    uint16_t pad;
    uint32_t spool;
};

std::mutex g_mutex;
std::vector<Entry> g_map;
std::vector<Entry> g_prev;         // last spool in this slot (one per slot), for manual selection
std::atomic<uint32_t> g_generation{0};
struct EmptySince {
    uint16_t slot;
    int64_t since_us;
    bool fresh = false;   // just assigned, never filled since
};
std::vector<EmptySince> g_empty;
std::vector<uint32_t> g_removed;   // removed from the AMS, inventory not asked yet

// Incremented on every assignment change, so that the display only redraws then.
void bump_locked() { g_generation.fetch_add(1, std::memory_order_relaxed); }

void save_list(nvs_handle_t h, const char *key, const std::vector<Entry> &list)
{
    Stored buf[kMax] = {};
    size_t n = 0;
    for (const Entry &e : list) {
        if (n == kMax) break;
        buf[n++] = {e.slot, 0, e.spool};
    }
    const esp_err_t err = n ? nvs_set_blob(h, key, buf, n * sizeof(Stored)) : nvs_erase_key(h, key);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) ESP_LOGW(TAG, "%s not saved (%d)", key, err);
}

void load_list(nvs_handle_t h, const char *key, std::vector<Entry> &list)
{
    Stored buf[kMax];
    size_t len = sizeof(buf);
    list.clear();
    if (nvs_get_blob(h, key, buf, &len) != ESP_OK) return;
    for (size_t i = 0; i < len / sizeof(Stored); i++) {
        if (buf[i].spool != 0) list.push_back({buf[i].slot, buf[i].spool});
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

}  // namespace

void start()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
    load_list(h, "map", g_map);
    load_list(h, "prev", g_prev);
    nvs_close(h);
    ESP_LOGI(TAG, "%u assignments loaded", static_cast<unsigned>(g_map.size()));
}

uint32_t generation() { return g_generation.load(std::memory_order_relaxed); }

uint32_t spool_in(uint16_t slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Entry &e : g_map) {
        if (e.slot == slot) return e.spool;
    }
    return 0;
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
    for (const EmptySince &e : g_empty) {
        if (e.slot == slot) return e.fresh;
    }
    return false;
}

bool slot_of(uint32_t spool, uint16_t *slot)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Entry &e : g_map) {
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
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const Entry &e : g_map) {
            if (e.slot == slot && e.spool != spool) displaced = e.spool;
            if (e.slot != slot && e.spool == spool) remember_locked(e.slot, spool);   // moves to another slot
        }
        if (displaced != 0) remember_locked(slot, displaced);
        remove_locked(slot);
        if (spool != 0) {
            for (auto it = g_map.begin(); it != g_map.end();) {
                it = it->spool == spool ? g_map.erase(it) : it + 1;
            }
            if (g_map.size() < kMax) g_map.push_back({slot, spool});
        }
        for (auto it = g_empty.begin(); it != g_empty.end();) {
            it = it->slot == slot ? g_empty.erase(it) : it + 1;
        }
        if (spool != 0) g_empty.push_back({slot, 0, true});
        save_locked();
    }
    if (spool != 0) {
        events::add(events::Kind::Assigned, {.spool = spool, .slot = slot});
    } else if (displaced != 0) {
        events::add(events::Kind::Unassigned, {.spool = displaced, .slot = slot});
    }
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
    if (g_map.empty()) {
        g_empty.clear();
        return;
    }
    bool changed = false;
    for (auto it = g_map.begin(); it != g_map.end();) {
        if (core::slot::printer_of(it->slot) != printer) {
            ++it;
            continue;
        }
        // Only reported slots count (not reported = unknown).
        const state::Tray *t = state::find_tray(p, it->slot);
        const bool known = t != nullptr, full = known && t->filled();
        EmptySince *es = nullptr;
        for (EmptySince &e : g_empty) {
            if (e.slot == it->slot) es = &e;
        }
        if (!known || full) {
            if (es != nullptr) {
                es->since_us = 0;
                if (full) es->fresh = false;
            }
            ++it;
            continue;
        }
        if (es == nullptr) {
            g_empty.push_back({it->slot, now, false});
            ++it;
            continue;
        }
        if (es->since_us == 0) es->since_us = now;
        if (now - es->since_us >= (es->fresh ? kInsertUs : kEmptyClearUs)) {
            ESP_LOGI(TAG, "Slot %04x empty, assignment cleared", it->slot);
            events::add(events::Kind::Unassigned, {.spool = it->spool, .slot = it->slot});
            if (g_removed.size() < kMax) g_removed.push_back(it->spool);
            remember_locked(it->slot, it->spool);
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
        for (const Entry &e : g_map) {
            if (here(e)) removed.push_back(e.spool);
        }
        const size_t before = g_map.size() + g_prev.size();
        std::erase_if(g_map, here);
        std::erase_if(g_prev, here);
        std::erase_if(g_empty, here);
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

void short_name(uint16_t slot, char *out, size_t cap)
{
    const int unit = core::slot::unit_of(slot), tray = core::slot::tray_of(slot);
    if (unit == kExternalUnit) {
        snprintf(out, cap, "Ext %d", tray + 1);
    } else if (unit >= 128) {
        snprintf(out, cap, "AMS HT %d", unit - 127);
    } else {
        snprintf(out, cap, "AMS %d-%d", unit + 1, tray + 1);
    }
}

void unit_name(int unit, char *out, size_t cap)
{
    const unsigned u = static_cast<unsigned>(unit) & 0xFF;
    if (u >= 128) {
        snprintf(out, cap, "AMS HT %u", u - 127);
    } else {
        snprintf(out, cap, "AMS %u", u + 1);
    }
}

std::vector<Entry> all()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_map;
}

}  // namespace ams
