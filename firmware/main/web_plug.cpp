// Smart plugs of the printers and their AMS (Shelly on the user's network, plug.cpp):
//   GET  /api/plug          {"plugs":[…]}: address and state for each printer that is set up, and in "units"
//                           for each AMS that can have a power adapter of its own (AMS HT, AMS 2 Pro).
//                           "same": n = it hangs on the plug of AMS n
//   POST /api/plug          {"printer":n,"host":"..","pass":".."}; empty address = remove,
//                           without pass the password is kept, "" deletes it. It is never returned.
//                           For an AMS also {"printer":n,"unit":m,"same":k}: the same plug as AMS k
//   POST /api/plug/switch   {"printer":n,"on":bool}; if the printer is not reachable, turning
//                           it off additionally requires "confirm":true
//   POST /api/plug/after    {"printer":n,"on":bool}: turn off after the print
// With "unit" the first two POST commands apply to that AMS (0 to 3, AMS HT: 128 to 135).
// Only those who may control the job may switch it (may_control).
#include <algorithm>
#include <string>
#include <vector>

#include "ams.hpp"
#include "autodry.hpp"
#include "events.hpp"
#include "json_alloc.hpp"
#include "plug.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

bool read_json(httpd_req_t *req, JsonDocument &in)
{
    std::string body;
    const bool ok = read_body(req, body, 512) && !deserializeJson(in, body) && in.is<JsonObject>();
    body.assign(body.size(), '\0');   // don't keep the password longer than necessary
    return ok;
}

bool is_ht(int unit) { return unit >= 128 && unit < 136; }

// The AMS of a printer that can have a power adapter of their own: those in the last report and those that have a plug.
std::vector<int> adapter_units(int printer)
{
    std::vector<int> out = plug::units(printer);
    state::read_printer(printer, [&](const state::Printer &p) {
        for (int i = 0; i < p.unit_count; i++) {
            const int id = p.units[i].id;
            if (!is_ht(id) && p.units[i].kind != core::dry::Kind::Ams2Pro) continue;
            if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
        }
    });
    std::sort(out.begin(), out.end());
    return out;
}

bool valid_unit(int printer, int unit)
{
    if (unit == plug::kPrinterPlug || is_ht(unit)) return true;
    const std::vector<int> all = adapter_units(printer);
    return std::find(all.begin(), all.end(), unit) != all.end();
}

void put_address(JsonObject o, int printer, int unit)
{
    if (const plug::Info p = plug::info(printer, unit); p.configured && p.unit != unit) {
        o["host"] = "";
        o["pass_set"] = false;
        o["same"] = p.unit;
        return;
    }
    o["host"] = plug::host(printer, unit);
    o["pass_set"] = plug::password_set(printer, unit);
    put_plug(o, printer, unit);
}

esp_err_t get_plug(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    JsonArray list = doc["plugs"].to<JsonArray>();
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (!state::configured(i)) continue;
        JsonObject o = list.add<JsonObject>();
        o["printer"] = i;
        o["name"] = state::read_printer(i, [](const state::Printer &p) { return std::string(p.name); });
        put_address(o, i, plug::kPrinterPlug);
        JsonArray units = o["units"].to<JsonArray>();
        for (const int unit : adapter_units(i)) {
            char name[16];
            ams::unit_name(unit, name, sizeof(name));
            JsonObject u = units.add<JsonObject>();
            u["unit"] = unit;
            u["name"] = name;
            put_address(u, i, unit);
        }
    }
    return send_json(req, doc);
}

esp_err_t post_plug(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in) || in["host"].is<const char *>() == in["same"].is<int>()) return send_error(req, "400 Bad Request", "bad_request");
    const int id = in["printer"] | 0;
    if (!state::configured(id)) return send_error(req, "404 Not Found", "no_printer");
    const int unit = in["unit"] | plug::kPrinterPlug;
    if (!valid_unit(id, unit)) return send_error(req, "400 Bad Request", "invalid_value");
    const std::string host = core::plug::clean_host(in["host"] | "");
    if (!plug::valid_host(host)) return send_error(req, "400 Bad Request", "plug_host_bad");
    std::string pass;
    const bool change = in["pass"].is<const char *>();
    if (change) pass = in["pass"].as<const char *>();
    if (pass.size() > 63) return send_error(req, "400 Bad Request", "invalid_value");
    const bool shared = in["same"].is<int>();
    switch (shared ? plug::share(id, unit, in["same"]) : plug::configure(id, host, change ? &pass : nullptr, unit)) {
    case plug::Set::Ok: break;
    case plug::Set::Invalid: return send_error(req, "400 Bad Request", "invalid_value");
    case plug::Set::Full: return send_error(req, "409 Conflict", "plug_full");
    case plug::Set::Taken: return send_error(req, "409 Conflict", "plug_taken");
    }
    events::add(events::Kind::Settings, {.printer = id});
    return send_ok(req);
}

// Common start of the two switching commands: false = response has been sent (result).
bool may_switch(httpd_req_t *req, JsonDocument &in, int &id, int &unit, esp_err_t &result)
{
    if (!same_origin_post(req)) result = send_error(req, "403 Forbidden", "forbidden");
    else if (!authorized(req)) result = deny(req);
    else if (!may_control(req)) result = send_error(req, "403 Forbidden", "control_locked");
    else if (!read_json(req, in) || !in["on"].is<bool>()) result = send_error(req, "400 Bad Request", "bad_request");
    else if (id = in["printer"] | 0, unit = in["unit"] | plug::kPrinterPlug; !plug::info(id, unit).configured) result = send_error(req, "404 Not Found", "no_plug");
    else return true;
    return false;
}

esp_err_t post_switch(httpd_req_t *req)
{
    JsonDocument in(json_alloc());
    int id = 0, unit = plug::kPrinterPlug;
    esp_err_t result = ESP_OK;
    if (!may_switch(req, in, id, unit, result)) return result;
    const bool on = in["on"];
    const bool online = state::read_printer(id, [](const state::Printer &p) { return p.link == state::PrinterLink::Online; });
    if (!on && !online && !(in["confirm"] | false)) return send_error(req, "409 Conflict", "plug_confirm");
    plug::Block block;
    switch (plug::turn(id, on, &block, unit)) {
    case plug::Result::Sent: return send_ok(req);
    case plug::Result::NotConfigured: return send_error(req, "404 Not Found", "no_plug");
    case plug::Result::SafeMode: return send_error(req, "409 Conflict", "safe_mode");
    case plug::Result::Blocked: break;
    }
    return send_error(req, "409 Conflict", (std::string("plug_block_") + core::plug::block_name(block)).c_str());
}

esp_err_t post_after(httpd_req_t *req)
{
    JsonDocument in(json_alloc());
    int id = 0, unit = plug::kPrinterPlug;
    esp_err_t result = ESP_OK;
    if (!may_switch(req, in, id, unit, result)) return result;
    if (unit != plug::kPrinterPlug) return send_error(req, "400 Bad Request", "invalid_value");
    return plug::after_print(id, in["on"]) ? send_ok(req) : send_error(req, "409 Conflict", "plug_is_off");
}

}  // namespace

void put_plug(JsonObject o, int printer, int unit)
{
    const plug::Info p = plug::info(printer, unit);
    if (!p.configured) return;
    if (unit != plug::kPrinterPlug) o["unit"] = unit;
    o["known"] = p.known;
    if (p.known) {
        o["on"] = p.on;
        if (p.watts >= 0) o["watts"] = p.watts;
        o["gen"] = p.gen;
    }
    if (p.busy) o["busy"] = true;
    if (p.fault) o["fault"] = true;
    if (p.error[0] != '\0') o["error"] = p.error;
    o["after"] = core::plug::state_name(p.after);
    if (p.after != plug::After::Off && (autodry::info(printer).more ||
                                        state::read_printer(printer, [](const state::Printer &s) { return plug::view_of(s).drying; }))) {
        o["after_dry"] = true;   // … and after the drying
    }
    o["block"] = core::plug::block_name(plug::block(printer, unit));
}

void register_plug(httpd_handle_t server)
{
    add_route(server, "/api/plug", HTTP_GET, get_plug);
    add_route(server, "/api/plug", HTTP_POST, post_plug);
    add_route(server, "/api/plug/switch", HTTP_POST, post_switch);
    add_route(server, "/api/plug/after", HTTP_POST, post_after);
}

}  // namespace web::internal
