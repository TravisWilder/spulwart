// List of printers. The first one (number 0) is still in /api/config; further ones
// are added here:
//   GET  /api/printers          all that are set up, plus "max"
//   POST /api/printers/save     {"id":n, "name", "host", "serial", "code"}; without id: new.
//                               The access code is never returned; empty = unchanged.
//   POST /api/printers/options  {"id":n,"hide_external":bool}: do not show the external spools
//   POST /api/printers/delete   {"id":n}, n from 1; also forgets slots and history
#include <cstring>
#include <mutex>
#include <string>

#include "core/json_text.hpp"
#include "events.hpp"
#include "json_alloc.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "settings.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

std::mutex g_mu;   // finding a free number and saving belong together

std::string get(const char *key, int i) { return settings::get_str(settings::printer_key(key, i).c_str()); }
void set(const char *key, int i, const std::string &v) { settings::set_str(settings::printer_key(key, i).c_str(), v); }

bool usable(const std::string &v, size_t max)
{
    if (v.size() > max) return false;
    for (char c : v) {
        if (static_cast<unsigned char>(c) < 0x20) return false;
    }
    return true;
}

esp_err_t get_printers(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["max"] = state::kMaxPrinters;
    JsonArray list = doc["printers"].to<JsonArray>();
    for (int i = 0; i < state::kMaxPrinters; i++) {
        const std::string host = get(settings::kPrinterHost, i);
        if (host.empty()) continue;
        JsonObject o = list.add<JsonObject>();
        o["id"] = i;
        o["name"] = get(settings::kPrinterName, i);
        o["host"] = host;
        o["serial"] = get(settings::kPrinterSerial, i);
        o["code_set"] = !get(settings::kPrinterCode, i).empty();
        o["pin"] = printer::pinned_fingerprint(i);
        o["hide_external"] = get(settings::kHideExternal, i) == "1";
    }
    return send_json(req, doc);
}

esp_err_t post_save(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 1024) || deserializeJson(in, body)) return send_error(req, "400 Bad Request", "bad_request");
    body.assign(body.size(), '\0');   // don't keep the access code longer than necessary
    const std::string name = in["name"] | "", host = in["host"] | "", serial = in["serial"] | "", code = in["code"] | "";
    if (host.empty() || serial.empty() || !usable(name, 31) || !usable(host, 63) || !usable(serial, 31) || !usable(code, 31)) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }
    std::lock_guard<std::mutex> lock(g_mu);
    int id = in["id"] | -1;
    const bool fresh = in["id"].isNull();
    if (fresh) {
        for (int i = 0; i < state::kMaxPrinters && id < 0; i++) {
            if (get(settings::kPrinterHost, i).empty()) id = i;
        }
        if (id < 0) return send_error(req, "409 Conflict", "too_many");
    } else if (!state::valid_printer(id) || get(settings::kPrinterHost, id).empty()) {
        return send_error(req, "404 Not Found", "no_printer");
    }
    if (code.empty() && (fresh || get(settings::kPrinterCode, id).empty())) {
        return send_error(req, "400 Bad Request", "code_required");
    }
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (i != id && !get(settings::kPrinterHost, i).empty() && get(settings::kPrinterSerial, i) == serial) {
            return send_error(req, "409 Conflict", "printer_exists");
        }
    }
    // Different printer under this number: learn its certificate again.
    if (get(settings::kPrinterHost, id) != host || get(settings::kPrinterSerial, id) != serial) {
        settings::erase(settings::printer_key(settings::kPrinterPin, id).c_str());
    }
    // A different serial number is a different printer: nothing dries or switches by itself on a printer
    // it was not set up for. The printer task forgets slots, job and history when it reloads (printer.cpp).
    if (!fresh && get(settings::kPrinterSerial, id) != serial) {
        for (const char *key : {settings::kDryAuto, settings::kDryGoals, settings::kDryPlan}) {
            settings::erase(settings::printer_key(key, id).c_str());
        }
    }
    set(settings::kPrinterName, id, name);
    set(settings::kPrinterSerial, id, serial);
    if (!code.empty()) set(settings::kPrinterCode, id, code);
    set(settings::kPrinterHost, id, host);   // last: it only counts as set up once it has an address
    events::add(events::Kind::Settings);
    printer::reload(id);
    JsonDocument out(json_alloc());
    out["ok"] = true;
    out["id"] = id;
    return send_json(req, out);
}

esp_err_t post_options(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 128) || deserializeJson(in, body) || !in["hide_external"].is<bool>()) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    const int id = in["id"] | 0;
    if (!state::configured(id)) return send_error(req, "404 Not Found", "no_printer");
    const bool hide = in["hide_external"];
    if (hide) set(settings::kHideExternal, id, "1");
    else settings::erase(settings::printer_key(settings::kHideExternal, id).c_str());
    state::update_printer(id, [hide](state::Printer &p) { p.hide_external = hide; });
    events::add(events::Kind::Settings, {.printer = id});
    return send_ok(req);
}

esp_err_t post_delete(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 128) || deserializeJson(in, body)) return send_error(req, "400 Bad Request", "bad_request");
    const int id = in["id"] | -1;
    std::lock_guard<std::mutex> lock(g_mu);
    if (id < 1 || !state::valid_printer(id) || get(settings::kPrinterHost, id).empty()) {
        return send_error(req, "404 Not Found", "no_printer");
    }
    for (const char *key : {settings::kPrinterHost, settings::kPrinterName, settings::kPrinterSerial, settings::kPrinterCode,
                            settings::kPrinterPin, settings::kDryAuto, settings::kDryGoals, settings::kDryPlan,
                            settings::kHideExternal}) {
        settings::erase(settings::printer_key(key, id).c_str());
    }
    plug::forget_printer(id);
    events::add(events::Kind::Settings);
    printer::reload(id);   // disconnects and forgets slots, job and history of this printer
    return send_ok(req);
}

}  // namespace

void register_printers(httpd_handle_t server)
{
    add_route(server, "/api/printers", HTTP_GET, get_printers);
    add_route(server, "/api/printers/save", HTTP_POST, post_save);
    add_route(server, "/api/printers/options", HTTP_POST, post_options);
    add_route(server, "/api/printers/delete", HTTP_POST, post_delete);
}

}  // namespace web::internal
