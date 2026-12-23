// Automatic drying (autodry.cpp); the state is part of /api/status (printer.dry_auto, units[].auto):
//   GET  /api/drying                     {"printers":[…]}: switch and target per AMS, for the settings
//   POST /api/drying/settings            {"printer":n,"on":bool} or {"printer":n,"unit":u,"goal":g};
//                                        goal: 10 to 60 in steps of 5, 0 = by material, -1 = never;
//                                        {"printer":n,"plan":{"on","ask","days","from","to","margin"}}: schedule
//                                        (core::night::Plan; days: bit 0 = Monday, times in minutes since midnight)
//   POST /api/drying/run                 {"printer":n,"go":true} approves the AMS that are due, false stops
//                                        everything; {"printer":n,"unit":u,"retry":true}: desiccant replaced
//   GET  /api/drying/history?printer=n&unit=u   humidity of the last seven days
// Everything that changes something only for those who may control the job (may_control): switching it
// off stops what is drying, and with a schedule the device heats by itself.
#include <memory>
#include <string>

#include "ams.hpp"
#include "autodry.hpp"
#include "events.hpp"
#include "json_alloc.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

namespace ca = core::autodry;

bool read_json(httpd_req_t *req, JsonDocument &in)
{
    std::string body;
    return read_body(req, body, 256) && !deserializeJson(in, body) && in.is<JsonObject>();
}

esp_err_t get_drying(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    JsonArray list = doc["printers"].to<JsonArray>();
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (!state::configured(i)) continue;
        const autodry::Info a = autodry::info(i);
        JsonObject o = list.add<JsonObject>();
        o["printer"] = i;
        o["name"] = state::read_printer(i, [](const state::Printer &p) { return std::string(p.name); });
        o["on"] = a.on;
        o["plug"] = plug::info(i).configured;
        JsonObject pl = o["plan"].to<JsonObject>();
        pl["on"] = a.plan.on;
        pl["ask"] = a.plan.ask;
        pl["days"] = a.plan.days;
        pl["from"] = a.plan.from;
        pl["to"] = a.plan.to;
        pl["margin"] = a.plan.margin;
        JsonArray units = o["units"].to<JsonArray>();
        for (int k = 0; k < a.count; k++) {
            if (!a.units[k].can_dry) continue;
            char name[16];
            ams::unit_name(a.units[k].id, name, sizeof(name));
            JsonObject u = units.add<JsonObject>();
            u["id"] = a.units[k].id;
            u["name"] = name;
            u["chosen"] = a.units[k].chosen;
            u["suggested"] = a.units[k].suggested;
            if (a.units[k].rh >= 0) u["humidity_pct"] = a.units[k].rh;
        }
    }
    return send_json(req, doc);
}

esp_err_t post_settings(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!may_control(req)) return send_error(req, "403 Forbidden", "control_locked");
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const int id = in["printer"] | 0;
    if (!state::configured(id)) return send_error(req, "404 Not Found", "no_printer");
    if (in["on"].is<bool>()) {
        if (!autodry::set_on(id, in["on"])) return send_error(req, "409 Conflict", "auto_not_stopped");
    } else if (in["unit"].is<int>() && in["goal"].is<int>()) {
        if (!autodry::set_goal(id, in["unit"], in["goal"])) return send_error(req, "400 Bad Request", "invalid_value");
    } else if (const JsonObjectConst pl = in["plan"]; pl["on"].is<bool>()) {
        core::night::Plan p;
        p.on = pl["on"];
        p.ask = pl["ask"] | false;
        const int days = pl["days"] | 0x7F;
        p.days = static_cast<uint8_t>(days);
        p.from = pl["from"] | p.from;
        p.to = pl["to"] | p.to;
        p.margin = pl["margin"] | p.margin;
        if (days < 0 || days > 0x7F || !autodry::set_plan(id, p)) return send_error(req, "400 Bad Request", "invalid_value");
    } else {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    events::add(events::Kind::Settings, {.printer = id});
    return send_ok(req);
}

esp_err_t post_run(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!may_control(req)) return send_error(req, "403 Forbidden", "control_locked");
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const int id = in["printer"] | 0;
    if (!state::configured(id)) return send_error(req, "404 Not Found", "no_printer");
    if (in["retry"] | false) {
        return autodry::retry(id, in["unit"] | -1) ? send_ok(req) : send_error(req, "409 Conflict", "auto_nothing");
    }
    if (!in["go"].is<bool>()) return send_error(req, "400 Bad Request", "bad_request");
    if (!in["go"].as<bool>()) return autodry::halt(id) ? send_ok(req) : send_error(req, "409 Conflict", "auto_not_stopped");
    if (!printer::can_write(id)) return send_error(req, "409 Conflict", "no_signing");
    return autodry::approve(id) > 0 ? send_ok(req) : send_error(req, "409 Conflict", "auto_nothing");
}

esp_err_t get_history(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const int id = printer_arg(req);
    char query[48] = "", value[8] = "";
    if (id < 0 || httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "unit", value, sizeof(value)) != ESP_OK) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    const auto h = std::make_unique<ca::History>();
    JsonDocument doc(json_alloc());
    doc["step_s"] = ca::History::kStepS;
    JsonArray rh = doc["rh"].to<JsonArray>(), heat = doc["heating"].to<JsonArray>();
    if (autodry::history(id, atoi(value), *h) && h->size() > 0) {
        doc["end"] = h->end();
        for (int i = 0; i < h->size(); i++) {
            if (h->rh(i) >= 0) rh.add(h->rh(i));
            else rh.add(nullptr);
            heat.add(h->heating(i) ? 1 : 0);
        }
    }
    return send_json(req, doc);
}

}  // namespace

void put_autodry(JsonObject pr, int printer)
{
    const autodry::Info a = autodry::info(printer);
    JsonObject o = pr["dry_auto"].to<JsonObject>();
    o["on"] = a.on;
    if (!a.on) return;
    o["due"] = a.due;
    o["queued"] = a.queued;
    o["stuck"] = a.stuck;
    o["cooling"] = a.cooling;
    o["ready"] = a.ready;
    if (a.plan.on) {
        o["plan"] = a.plan.ask ? "ask" : "auto";
        o["margin"] = a.plan.margin;
        if (a.window.start > 0) {
            o["from"] = a.window.start;
            o["to"] = a.window.end;
        }
        if (a.wait_window) o["wait_window"] = true;
        if (a.powered) o["powered"] = true;
    }
    for (JsonObject unit : pr["units"].as<JsonArray>()) {
        for (int i = 0; i < a.count; i++) {
            const autodry::UnitInfo &u = a.units[i];
            if (u.id != unit["id"].as<int>() || !u.can_dry) continue;
            JsonObject d = unit["auto"].to<JsonObject>();
            d["phase"] = ca::phase_name(u.phase);
            d["goal"] = u.goal;
            if (u.heating) d["heating"] = true;
            if (u.pass > 0) d["pass"] = u.pass;
            if (u.due_at > 0) d["due_at"] = u.due_at;
            if (u.note != ca::Note::None) d["note"] = ca::note_name(u.note);
        }
    }
}

void register_drying(httpd_handle_t server)
{
    add_route(server, "/api/drying", HTTP_GET, get_drying);
    add_route(server, "/api/drying/settings", HTTP_POST, post_settings);
    add_route(server, "/api/drying/run", HTTP_POST, post_run);
    add_route(server, "/api/drying/history", HTTP_GET, get_history);
}

}  // namespace web::internal
