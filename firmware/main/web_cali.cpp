// K profiles of the printer and selectable filament profiles:
//   Both with ?printer=n for a further printer.
//   GET  /api/cali           table, installed nozzles, generic profiles and those seen on the printer
//   POST /api/cali/refresh   read the table from the printer again
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "ams.hpp"
#include "cali.hpp"
#include "core/filament.hpp"
#include "core/json_text.hpp"
#include "json_alloc.hpp"
#include "printer.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

void put_flow(JsonObject o, char flow)
{
    const char f[2] = {flow, '\0'};
    o["flow"] = core::text(f);
}

esp_err_t get_cali(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const int printer = printer_arg(req);
    if (printer < 0) return send_error(req, "404 Not Found", "no_printer");
    JsonDocument doc(json_alloc());
    doc["printer"] = printer;
    doc["signing"] = printer::can_write(printer);
    doc["age_s"] = cali::age_s(printer);
    doc["generation"] = cali::generation();
    struct Seen {
        char id[12], type[16];
        uint16_t slot;
    };
    std::vector<Seen> seen;
    core::cali::Nozzle nozzle[state::kMaxExtruders];
    state::read_printer(printer, [&](const state::Printer &p) {
        for (int i = 0; i < state::kMaxExtruders; i++) nozzle[i] = p.nozzle[i];
        const auto add = [&](const state::Tray &t, uint16_t slot) {
            if (!t.loaded || t.info_idx[0] == '\0') return;
            Seen e = {};
            strlcpy(e.id, t.info_idx, sizeof(e.id));
            strlcpy(e.type, t.material, sizeof(e.type));
            e.slot = slot;
            seen.push_back(e);
        };
        for (int u = 0; u < p.unit_count; u++) {
            for (int i = 0; i < p.units[u].tray_count; i++) {
                const state::Tray &t = p.units[u].trays[i];
                add(t, ams::key(printer, p.units[u].id, t.id));
            }
        }
        for (int i = 0; i < p.external_count; i++) add(p.external[i], ams::key(printer, ams::kExternalUnit, i));
    });
    JsonArray nz = doc["nozzles"].to<JsonArray>();
    for (int i = 0; i < state::kMaxExtruders; i++) {
        if (!nozzle[i].known()) continue;
        JsonObject o = nz.add<JsonObject>();
        o["extruder"] = i;
        o["diameter"] = core::text(nozzle[i].diameter);
        put_flow(o, nozzle[i].flow != 0 ? nozzle[i].flow : 'S');
    }
    JsonArray rows = doc["rows"].to<JsonArray>();
    cali::read(printer, [&](const core::cali::Table &t) {
        for (int i = 0; i < t.size(); i++) {
            JsonObject o = rows.add<JsonObject>();
            o["idx"] = t[i].idx;
            o["extruder"] = t[i].extruder;
            put_flow(o, t[i].flow);
            o["diameter"] = core::text(t[i].diameter);
            o["filament"] = core::text(t[i].filament);
            o["name"] = core::text(t[i].name);
            o["k"] = t[i].k_e6 / 1e6;
        }
    });
    JsonArray gen = doc["generic"].to<JsonArray>();
    const char *type, *idx;
    for (int i = 0; core::filament::generic(i, &type, &idx); i++) {
        JsonObject o = gen.add<JsonObject>();
        o["id"] = idx;
        o["type"] = type;
    }
    JsonArray sn = doc["seen"].to<JsonArray>();
    for (const Seen &e : seen) {
        char name[16];
        ams::slot_name(e.slot, name, sizeof(name));
        JsonObject o = sn.add<JsonObject>();
        o["id"] = core::text(e.id);
        o["type"] = core::text(e.type);
        o["slot"] = e.slot;
        o["name"] = core::text(name);
    }
    return send_json(req, doc);
}

esp_err_t post_refresh(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    const int printer = printer_arg(req);
    if (printer < 0) return send_error(req, "404 Not Found", "no_printer");
    if (!printer::can_write(printer)) return send_error(req, "409 Conflict", "no_signing");
    if (!cali::refresh(printer)) return send_error(req, "409 Conflict", "offline");
    return send_ok(req);
}

}  // namespace

void register_cali(httpd_handle_t server)
{
    httpd_uri_t g = {};
    g.uri = "/api/cali";
    g.method = HTTP_GET;
    g.handler = get_cali;
    httpd_register_uri_handler(server, &g);
    httpd_uri_t r = {};
    r.uri = "/api/cali/refresh";
    r.method = HTTP_POST;
    r.handler = post_refresh;
    httpd_register_uri_handler(server, &r);
}

}  // namespace web::internal
