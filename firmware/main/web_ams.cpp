// Slots of the printer with assigned spools:
//   GET  /api/ams[?printer=n]   units and slots as reported by the printer, with the spool per slot
//   POST /api/ams/assign   {"slot": n, "spool_id": n}   (spool_id 0 = clear the slot)
//   POST /api/bambu/create {"slot": n}   create a spool from the tag data of a Bambu spool
#include <cstdio>
#include <cstring>
#include <strings.h>

#include "json_alloc.hpp"
#include "ams.hpp"
#include "bambu.hpp"
#include "cali.hpp"
#include "core/inventory.hpp"
#include "core/json_text.hpp"
#include "inventory.hpp"
#include "light.hpp"
#include "psram.hpp"
#include "slotset.hpp"
#include "staging.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

struct BambuSlot {
    bambu::Info info;
    std::vector<uint32_t> candidates;   // only for unknown ones
};
using BambuList = std::vector<BambuSlot, core::PsramAlloc<BambuSlot>>;

void put_bambu(JsonObject o, const BambuSlot &b)
{
    const core::bambu::TrayTag &t = b.info.tag;
    char sub[24], color[8];
    core::bambu::subtype_of(t, sub, sizeof(sub));
    o["material"] = core::text(t.material);
    o["subtype"] = core::text(sub);
    o["series"] = core::text(t.sub_brand);
    if (t.weight_g > 0) o["weight_g"] = t.weight_g;
    if (t.color_count > 0) {
        snprintf(color, sizeof(color), "#%06lx", static_cast<unsigned long>(t.colors[0]));
        o["color"] = core::text(color);
    }
    o["spool_id"] = b.info.spool;
    o["offer"] = b.info.spool == 0;
    if (b.info.spool == 0) {
        JsonArray c = o["candidates"].to<JsonArray>();
        for (uint32_t id : b.candidates) c.add(id);
    }
}

void put_slot(JsonObject o, const state::Tray &t, uint16_t slot, const core::Inventory &inv, const BambuList &bl,
              uint16_t active, int extruder)
{
    char name[16];
    ams::short_name(slot, name, sizeof(name));
    o["slot"] = slot;
    o["name"] = name;
    o["loaded"] = t.loaded;
    if (t.present >= 0) o["present"] = t.present == 1;   // inserted, even if the printer does not know the spool
    if (!t.filled() && ams::unfed(slot)) o["unfed"] = true;   // its spool lies in an AMS HT, not in the feeder
    if (slot == active) o["active"] = true;   // filament is loaded in the extruder
    if (t.loaded) {
        char color[8];
        snprintf(color, sizeof(color), "#%06lx", static_cast<unsigned long>(t.rgb & 0xFFFFFF));
        o["material"] = t.material;
        o["color"] = color;
        if (t.remain_pct >= 0) o["remain_pct"] = t.remain_pct;
    }
    for (const BambuSlot &b : bl) {
        if (b.info.slot == slot) put_bambu(o["bambu"].to<JsonObject>(), b);
    }
    // K profile: what the printer reports, and how the choice for the spool turned out.
    const cali::State ks = cali::state_of(slot);
    if (t.cali_idx >= 0 || ks != cali::State::None) {
        JsonObject k = o["k"].to<JsonObject>();
        k["state"] = cali::state_name(ks);
        k["idx"] = t.cali_idx;
        cali::read(core::slot::printer_of(slot), [&](const core::cali::Table &tab) {
            if (const core::cali::Row *r = tab.by_idx(t.cali_idx, t.info_idx, extruder)) {
                k["value"] = r->k_e6 / 1e6;
                k["name"] = core::text(r->name);
            }
        });
    }
    const uint32_t id = ams::spool_in(slot);
    const core::Spool *s = id ? inv.find(id) : nullptr;
    if (s == nullptr) {
        o["spool"] = nullptr;
        return;
    }
    core::to_json(*s, o["spool"].to<JsonObject>());
    const size_t a = strlen(t.material), b = strlen(s->material), n = a < b ? a : b;
    o["mismatch"] = t.loaded && n > 0 && strncasecmp(t.material, s->material, n) != 0;
}

esp_err_t get_ams(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const int printer = printer_arg(req);
    if (printer < 0) return send_error(req, "404 Not Found", "no_printer");
    static state::Printer &p = keep<state::Printer>();   // too big for the stack; one request at a time
    state::read_printer(printer, [](const state::Printer &from) { p = from; });
    JsonDocument doc(json_alloc());
    doc["printer"] = printer;
    put_printers(doc["printers"].to<JsonArray>());
    doc["online"] = p.link == state::PrinterLink::Online;
    // Get the Bambu spools first: bambu takes the inventory lock itself.
    BambuList bl;
    for (const bambu::Info &i : bambu::all()) {
        if (core::slot::printer_of(i.slot) != printer) continue;
        BambuSlot b;
        b.info = i;
        if (i.spool == 0) b.candidates = bambu::candidates(i.slot, 6);
        bl.push_back(std::move(b));
    }
    inv::read([&](const core::Inventory &inv) {
        JsonArray units = doc["units"].to<JsonArray>();
        for (int u = 0; u < p.unit_count; u++) {
            const state::Unit &unit = p.units[u];
            JsonObject uo = units.add<JsonObject>();
            uo["id"] = unit.id;
            char title[16];
            ams::unit_name(unit.id, title, sizeof(title));
            uo["name"] = title;
            uo["number"] = unit.id >= 128 ? unit.id - 127 : unit.id + 1;
            JsonArray trays = uo["trays"].to<JsonArray>();
            for (int t = 0; t < unit.tray_count; t++) {
                put_slot(trays.add<JsonObject>(), unit.trays[t], ams::key(printer, unit.id, unit.trays[t].id), inv, bl, p.active_slot, unit.extruder);
            }
        }
        JsonArray ext = doc["external"].to<JsonArray>();
        for (int i = 0; i < p.external_shown(); i++) {
            put_slot(ext.add<JsonObject>(), p.external[i], ams::key(printer, ams::kExternalUnit, i), inv, bl, p.active_slot, -1);
        }
    });
    // Spool currently waiting for its slot (scanned or removed)
    if (const core::staging::Info st = staging::info(); st.spool != 0) {
        JsonObject o = doc["staged"].to<JsonObject>();
        o["spool_id"] = st.spool;
        o["source"] = st.source == core::staging::Source::Removed ? "removed" : "scanned";
        if (st.slot != core::staging::kNoSlot) {
            char name[16];
            ams::slot_name(st.slot, name, sizeof(name));
            o["slot"] = st.slot;
            o["name"] = name;
        }
    }
    // All assignments of all printers, including slots that are not being reported right now.
    JsonArray assigned = doc["assigned"].to<JsonArray>();
    for (const ams::Entry &e : ams::all()) {
        char name[16];
        ams::slot_name(e.slot, name, sizeof(name));
        JsonObject o = assigned.add<JsonObject>();
        o["slot"] = e.slot;
        o["name"] = name;
        o["spool_id"] = e.spool;
    }
    return send_json(req, doc);
}

esp_err_t post_assign(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    if (!read_body(req, body, 256)) return send_error(req, "400 Bad Request", "body");
    JsonDocument doc(json_alloc());
    if (deserializeJson(doc, body) || !doc["slot"].is<uint16_t>() || !doc["spool_id"].is<uint32_t>()) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }
    const uint16_t slot = doc["slot"];
    const uint32_t spool = doc["spool_id"];
    if (!core::slot::valid(slot)) return send_error(req, "400 Bad Request", "invalid_value");
    if (spool != 0) {
        bool found = false, stock = false, stored = false;
        inv::read([&](const core::Inventory &inv) {
            const core::Spool *s = inv.find(spool);
            found = s != nullptr;
            stock = found && s->stock();
            stored = found && !s->out;
        });
        if (!found) return send_error(req, "404 Not Found", "not_found");
        if (stock) return send_error(req, "409 Conflict", "is_stock");
        if (stored) light::show_spool(spool, light::Why::Find);   // still on the shelf: show where
    }
    ams::assign(slot, spool);
    JsonDocument out(json_alloc());
    out["ok"] = true;
    // As on the device: pass the values of the spool to the printer right away.
    if (spool != 0) out["printer"] = slotset::result_name(slotset::assigned(slot));
    return send_json(req, out);
}

esp_err_t post_bambu_create(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    if (!read_body(req, body, 128)) return send_error(req, "400 Bad Request", "body");
    JsonDocument doc(json_alloc());
    if (deserializeJson(doc, body) || !doc["slot"].is<uint16_t>()) return send_error(req, "400 Bad Request", "invalid_value");
    uint32_t id = 0;
    const core::Result r = bambu::create(doc["slot"].as<uint16_t>(), &id);
    if (r == core::Result::NotFound) return send_error(req, "404 Not Found", "not_found");
    if (r != core::Result::Ok) return send_error(req, "409 Conflict", core::result_name(r));
    JsonDocument out(json_alloc());
    out["ok"] = true;
    out["id"] = id;
    return send_json(req, out);
}

}  // namespace

void register_ams(httpd_handle_t server)
{
    add_route(server, "/api/ams", HTTP_GET, get_ams);
    add_route(server, "/api/ams/assign", HTTP_POST, post_assign);
    add_route(server, "/api/bambu/create", HTTP_POST, post_bambu_create);
}

}  // namespace web::internal
