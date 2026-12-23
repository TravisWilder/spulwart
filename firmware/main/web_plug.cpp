// Smart plug of the printer (Shelly on the user's network, plug.cpp):
//   GET  /api/plug          {"plugs":[…]}: address and state for each printer that is set up
//   POST /api/plug          {"printer":n,"host":"..","pass":".."}; empty address = remove,
//                           without pass the password is kept, "" deletes it. It is never returned.
//   POST /api/plug/switch   {"printer":n,"on":bool}; if the printer is not reachable, turning
//                           it off additionally requires "confirm":true
//   POST /api/plug/after    {"printer":n,"on":bool}: turn off after the print
// Only those who may control the job may switch it (may_control).
#include <string>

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
        o["host"] = plug::host(i);
        o["pass_set"] = plug::password_set(i);
        put_plug(o, i);
    }
    return send_json(req, doc);
}

esp_err_t post_plug(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in) || !in["host"].is<const char *>()) return send_error(req, "400 Bad Request", "bad_request");
    const int id = in["printer"] | 0;
    if (!state::configured(id)) return send_error(req, "404 Not Found", "no_printer");
    const std::string host = core::plug::clean_host(in["host"]);
    if (!plug::valid_host(host)) return send_error(req, "400 Bad Request", "plug_host_bad");
    std::string pass;
    const bool change = in["pass"].is<const char *>();
    if (change) pass = in["pass"].as<const char *>();
    if (pass.size() > 63) return send_error(req, "400 Bad Request", "invalid_value");
    plug::configure(id, host, change ? &pass : nullptr);
    events::add(events::Kind::Settings, {.printer = id});
    return send_ok(req);
}

// Common start of the two switching commands: false = response has been sent (result).
bool may_switch(httpd_req_t *req, JsonDocument &in, int &id, esp_err_t &result)
{
    if (!same_origin_post(req)) result = send_error(req, "403 Forbidden", "forbidden");
    else if (!authorized(req)) result = deny(req);
    else if (!may_control(req)) result = send_error(req, "403 Forbidden", "control_locked");
    else if (!read_json(req, in) || !in["on"].is<bool>()) result = send_error(req, "400 Bad Request", "bad_request");
    else if (id = in["printer"] | 0; !plug::info(id).configured) result = send_error(req, "404 Not Found", "no_plug");
    else return true;
    return false;
}

esp_err_t post_switch(httpd_req_t *req)
{
    JsonDocument in(json_alloc());
    int id = 0;
    esp_err_t result = ESP_OK;
    if (!may_switch(req, in, id, result)) return result;
    const bool on = in["on"];
    const bool online = state::read_printer(id, [](const state::Printer &p) { return p.link == state::PrinterLink::Online; });
    if (!on && !online && !(in["confirm"] | false)) return send_error(req, "409 Conflict", "plug_confirm");
    plug::Block block;
    switch (plug::turn(id, on, &block)) {
    case plug::Result::Sent: return send_ok(req);
    case plug::Result::NotConfigured: return send_error(req, "404 Not Found", "no_plug");
    case plug::Result::Blocked: break;
    }
    return send_error(req, "409 Conflict", (std::string("plug_block_") + core::plug::block_name(block)).c_str());
}

esp_err_t post_after(httpd_req_t *req)
{
    JsonDocument in(json_alloc());
    int id = 0;
    esp_err_t result = ESP_OK;
    if (!may_switch(req, in, id, result)) return result;
    return plug::after_print(id, in["on"]) ? send_ok(req) : send_error(req, "409 Conflict", "plug_is_off");
}

}  // namespace

void put_plug(JsonObject o, int printer)
{
    const plug::Info p = plug::info(printer);
    if (!p.configured) return;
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
    o["block"] = core::plug::block_name(
        state::read_printer(printer, [](const state::Printer &pr) { return core::plug::off_block(plug::view_of(pr)); }));
}

void register_plug(httpd_handle_t server)
{
    add_route(server, "/api/plug", HTTP_GET, get_plug);
    add_route(server, "/api/plug", HTTP_POST, post_plug);
    add_route(server, "/api/plug/switch", HTTP_POST, post_switch);
    add_route(server, "/api/plug/after", HTTP_POST, post_after);
}

}  // namespace web::internal
