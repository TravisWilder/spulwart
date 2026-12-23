#include "staging.hpp"

#include <cstring>
#include <mutex>
#include <new>

#include "ams.hpp"
#include "bambu.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "inventory.hpp"
#include "scale.hpp"
#include "state.hpp"
#include "psram.hpp"

namespace staging {
namespace {

namespace cs = core::staging;

const char *TAG = "staging";

std::mutex g_mutex;
// One tracker per printer, but a shared hand. In PSRAM, with g_mutex.
struct Per {
    cs::Tracker tracker;
    int64_t online_since = 0;
};
cs::Hand g_hand;
Per *per(int printer)
{
    static Per *const list = [] {
        void *mem = heap_caps_malloc(sizeof(Per) * state::kMaxPrinters, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        Per *l = mem != nullptr ? new (mem) Per[state::kMaxPrinters] : new Per[state::kMaxPrinters];
        for (int i = 0; i < state::kMaxPrinters; i++) l[i].tracker.share(&g_hand);
        return l;
    }();
    return &list[printer];
}
template <typename F>
void each(F &&f)
{
    for (int i = 0; i < state::kMaxPrinters; i++) f(per(i)->tracker);
}
// Scanned tag that does not belong to any spool (yet)
char g_uid[24] = {};
uint32_t g_tag_spool = 0;       // number according to the tag content
int64_t g_uid_us = 0;
constexpr int kNotices = 8;
Notice g_notices[kNotices];
int g_notice_n = 0;

// Only in observe.
cs::Slot g_obs[cs::kMaxSlots];

void push(const Notice &n)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_notice_n == kNotices) {   // the display is not collecting them: the oldest one is dropped
        memmove(g_notices, g_notices + 1, sizeof(g_notices) - sizeof(g_notices[0]));
        g_notice_n--;
    }
    g_notices[g_notice_n++] = n;
}

// Has a spool with the scanned tag been added in the meantime?
void resolve_tag()
{
    char uid[24];
    uint32_t tag_spool;
    int64_t at;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_uid[0] == '\0') return;
        if (esp_timer_get_time() - g_uid_us >= cs::kWindowUs) {
            g_uid[0] = '\0';
            return;
        }
        strlcpy(uid, g_uid, sizeof(uid));
        tag_spool = g_tag_spool;
        at = g_uid_us;
    }
    const uint32_t id = inv::spool_for_tag(uid, tag_spool);
    if (id == 0) return;
    // Already assigned to a slot when it was added: nothing left to do.
    uint16_t slot;
    const bool placed = ams::slot_of(id, &slot);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_uid_us != at) return;   // already the next tag
    g_uid[0] = '\0';
    if (!placed) per(0)->tracker.scanned(id, at);   // the hand applies to all printers
}

bool job_running(const char *s)
{
    // While paused (e.g. spool empty), the printing slot may be refilled.
    return strcmp(s, "RUNNING") == 0 || strcmp(s, "PREPARE") == 0 || strcmp(s, "SLICING") == 0;
}

int collect(int printer, const state::Printer &p)
{
    const bool running = job_running(p.job_state);
    const auto in_extruder = [&](uint16_t slot) {
        if (p.active_slot == slot) return true;
        for (int i = 0; i < p.ext_count; i++) {
            if ((p.ext[i].info & 0x2) != 0 && core::slot::from_printer(static_cast<uint16_t>(p.ext[i].snow), printer) == slot) return true;
        }
        return false;
    };
    int n = 0;
    for (int u = 0; u < p.unit_count; u++) {
        for (int i = 0; i < p.units[u].tray_count && n < cs::kMaxSlots; i++) {
            const state::Tray &t = p.units[u].trays[i];
            cs::Slot &o = g_obs[n++];
            o = {};
            o.slot = ams::key(printer, p.units[u].id, t.id);
            o.filled = t.present >= 0 ? t.present == 1 : t.loaded;
            o.reading = t.reading;
            o.in_use = running && in_extruder(o.slot);
        }
    }
    return n;
}

void handle(const cs::Event &e)
{
    Notice n;
    n.event = e;
    switch (e.kind) {
    case cs::Event::Kind::Assign: {
        bool usable = false;
        inv::read([&](const core::Inventory &inv) {
            const core::Spool *s = inv.find(e.spool);
            usable = s != nullptr && !s->archived;
        });
        if (!usable) return;
        n.base_seq = state::read_printer(core::slot::printer_of(e.slot), [](const state::Printer &p) { return p.cmd_seq; });
        if (ams::spool_in(e.slot) != e.spool) ams::assign(e.slot, e.spool);
        n.result = slotset::assigned(e.slot);
        ESP_LOGI(TAG, "Spool %u is in slot %04x", static_cast<unsigned>(e.spool), e.slot);
        break;
    }
    case cs::Event::Kind::Removed:
        ESP_LOGI(TAG, "Spool %u taken out of slot %04x", static_cast<unsigned>(e.spool), e.slot);
        scale::set_target(e.spool);
        break;
    case cs::Event::Kind::Ask:
        ESP_LOGI(TAG, "Spool %u: several slots filled", static_cast<unsigned>(e.spool));
        break;
    }
    push(n);
}

}  // namespace

void scanned(const char *uid, const core::ndef::TagData &tag)
{
    const uint32_t tag_spool = tag.format == core::ndef::Format::Spulwart ? tag.spool_id : 0;
    const uint32_t id = inv::spool_for_tag(uid, tag_spool);
    const int64_t now = esp_timer_get_time();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_uid[0] = '\0';
    if (id != 0) {
        per(0)->tracker.scanned(id, now);
        return;
    }
    strlcpy(g_uid, uid, sizeof(g_uid));
    g_tag_spool = tag_spool;
    g_uid_us = now;
}

void forget(uint32_t spool)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    each([&](cs::Tracker &t) { t.forget(spool); });
}

void on_assigned(uint16_t slot, uint32_t spool)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    each([&](cs::Tracker &t) { t.assigned(slot, spool); });
}

void touch(uint32_t spool)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    per(0)->tracker.touch(spool, esp_timer_get_time());
}

void observe(int printer, bool full)
{
    int n = 0;
    int64_t since = 0;
    const bool online = state::read_printer(printer, [&](const state::Printer &p) {
        since = p.online_since_us;
        if (p.link != state::PrinterLink::Online) return false;
        n = collect(printer, p);
        return true;
    });
    if (!online) return;
    resolve_tag();
    bool ask[cs::kMaxSlots];
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Per &own = *per(printer);
        if (since != own.online_since) {   // newly connected
            own.online_since = since;
            own.tracker.reset();
        }
        // Until the first complete list, the state still shows the time before the disconnect.
        if (!own.tracker.warm() && !full) return;
        for (int i = 0; i < n; i++) ask[i] = own.tracker.pending(g_obs[i].slot);
    }
    static bambu::Info &bi = keep<bambu::Info>();
    for (int i = 0; i < n; i++) {
        cs::Slot &o = g_obs[i];
        o.assigned = ams::spool_in(o.slot);
        o.reserved = ams::reserved(o.slot);
        o.bambu_offer = ask[i] && bambu::get(o.slot, &bi) && bi.spool == 0;
    }
    cs::Event ev[cs::kMaxEvents];
    int events;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        events = per(printer)->tracker.observe(g_obs, n, esp_timer_get_time(), ev);
    }
    for (int i = 0; i < events; i++) handle(ev[i]);
}

cs::Info info()
{
    resolve_tag();
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < state::kMaxPrinters; i++) {
        const bool online = state::read_printer(i, [](const state::Printer &p) {
            return p.link == state::PrinterLink::Online && p.unit_count > 0;
        });
        if (!online) continue;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!per(i)->tracker.warm()) continue;
        if (const cs::Info f = per(i)->tracker.info(now); f.spool != 0) return f;
    }
    return {};
}

bool next(Notice &out)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_notice_n == 0) return false;
    out = g_notices[0];
    memmove(g_notices, g_notices + 1, sizeof(g_notices) - sizeof(g_notices[0]));
    g_notice_n--;
    return true;
}

}  // namespace staging
