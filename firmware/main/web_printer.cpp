// Consumption (GET /api/usage, POST /api/usage/refetch; ?printer=n for a further printer) and, only with
// CONFIG_SPULWART_DEV_API, printer diagnostics (for developing the consumption feature):
//   GET /api/printer/shape            structure of the last complete report:
//                                     key paths and types, values only for
//                                     harmless fields (no addresses,
//                                     serial numbers, names)
//   GET /api/printer/files?path=/     directory listing on the printer (FTPS)
//   GET /api/printer/job?path=…&plate=n[&layers=1]
//                                     filament needed according to a print file,
//                                     with layers=1 also the evaluation of the G-code
//   GET /api/printer/readtest?path=…&runs=n   the same n times in the task "usage"
#include <cmath>
#include <cstring>
#include <new>
#include <string>

#include "esp_timer.h"

#include "json_alloc.hpp"
#include "sdkconfig.h"
#include "core/slice_info.hpp"
#include "core/json_text.hpp"
#include "ftps.hpp"
#include "printer.hpp"
#include "ams.hpp"
#include "inventory.hpp"
#include "printjob.hpp"
#include "settings.hpp"
#include "usage.hpp"
#include "web_internal.hpp"
#include "psram.hpp"

namespace web::internal {
namespace {

#if CONFIG_SPULWART_DEV_API
// Fields whose values may be shown. Everything else only as a type.
bool show_value(const char *key)
{
    static const char *const kShow[] = {
        "command", "gcode_state", "gcode_file", "print_type", "mc_percent", "mc_print_stage", "mc_stage",
        "layer_num", "total_layer_num", "stg_cur", "tray_now", "tray_tar", "tray_pre", "snow", "spre", "star",
        "hnow", "hpre", "htar", "filam_bak", "ams_status", "ams_exist_bits", "tray_exist_bits", "state", "stat",
        "id", "tray_type", "tray_color", "remain", "tray_weight", "total_len", "nozzle_temp_min",
        "nozzle_temp_max", "cali_idx", "print_error", "use_ams", "info", "type",
        // K values and nozzles
        "tray_info_idx", "filament_id", "nozzle_id", "nozzle_pos", "nozzle_diameter", "nozzle_type", "nozzle_volume_type",
        "extruder_id", "k_value", "n_coef", "k", "n", "cali_version", "diameter", "exist", "src", "tar", "wear",
        "result", "reason", "errno", "err_code",
    };
    for (const char *k : kShow) {
        if (strcmp(key, k) == 0) return true;
    }
    return strstr(key, "map") != nullptr;
}

const char *type_of(JsonVariantConst v)
{
    if (v.is<bool>()) return "bool";
    if (v.is<long>()) return "int";
    if (v.is<double>()) return "number";
    if (v.is<const char *>()) return *v.as<const char *>() != '\0' ? "string" : "string (empty)";
    return "null";
}

void walk(JsonVariantConst v, const std::string &path, const char *key, std::string &out, int depth)
{
    if (depth > 8) return;
    if (v.is<JsonObjectConst>()) {
        for (JsonPairConst kv : v.as<JsonObjectConst>()) {
            walk(kv.value(), path.empty() ? kv.key().c_str() : path + "." + kv.key().c_str(), kv.key().c_str(), out,
                 depth + 1);
        }
        return;
    }
    if (v.is<JsonArrayConst>()) {
        JsonArrayConst a = v.as<JsonArrayConst>();
        const bool scalars = a.size() > 0 && !a[0].is<JsonObjectConst>() && !a[0].is<JsonArrayConst>();
        if (scalars && show_value(key)) {
            std::string vals;
            serializeJson(a, vals);
            out += path + " = " + vals + "\n";
            return;
        }
        out += path + " [" + std::to_string(a.size()) + "]\n";
        // For objects all elements (AMS units, slots), otherwise only the first
        const size_t n = scalars ? (a.size() > 0 ? 1 : 0) : a.size();
        for (size_t i = 0; i < n && i < 40; i++) {
            walk(a[i], path + "[" + std::to_string(i) + "]", key, out, depth + 1);
        }
        return;
    }
    if (show_value(key)) {
        std::string val;
        serializeJson(v, val);
        if (val.size() > 80) val = val.substr(0, 80) + "…";
        out += path + " = " + val + "\n";
    } else {
        out += path + " : " + type_of(v) + "\n";
    }
}

esp_err_t get_shape(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const std::string raw = printer::last_full_report();
    if (raw.empty()) return send_error(req, "404 Not Found", "no_report");
    JsonDocument doc(json_alloc());
    if (deserializeJson(doc, raw)) return send_error(req, "500 Internal Server Error", "parse");
    std::string out;
    walk(doc.as<JsonVariantConst>(), "", "", out, 0);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, out.data(), out.size());
}

std::string query_param(httpd_req_t *req, const char *key, const char *fallback);

// Measure K values: ?d=0.4 queries the printer (read-only) and waits for the reply; without d,
// the last replies seen. Free text (names, serial numbers) appears only as a type.
esp_err_t get_cali(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    printer::CaliQuery q;
    const std::string d = query_param(req, "d", "");
    std::vector<std::string> msgs;
    if (!d.empty()) {
        strlcpy(q.diameter, d.c_str(), sizeof(q.diameter));
        strlcpy(q.filament, query_param(req, "filament", "").c_str(), sizeof(q.filament));
        strlcpy(q.nozzle, query_param(req, "nozzle", "").c_str(), sizeof(q.nozzle));
        q.extruder = static_cast<int8_t>(atoi(query_param(req, "extruder", "-1").c_str()));
        const uint32_t before = printer::cali_replies(msgs);
        if (!printer::request_cali(printer_arg(req), q)) return send_error(req, "409 Conflict", "offline");
        for (int i = 0; i < 60; i++) {
            vTaskDelay(pdMS_TO_TICKS(100));
            msgs.clear();
            if (printer::cali_replies(msgs) != before) break;
            if (i == 59) return send_error(req, "504 Gateway Timeout", "no_reply");
        }
        msgs.erase(msgs.begin(), msgs.end() - 1);
    } else {
        printer::cali_replies(msgs);
    }
    std::string out;
    for (const std::string &m : msgs) {
        JsonDocument doc(json_alloc());
        out += "--- " + std::to_string(m.size()) + " Byte\n";
        if (deserializeJson(doc, m)) out += "(not readable)\n";
        else walk(doc.as<JsonVariantConst>(), "", "", out, 0);
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, out.data(), out.size());
}

std::string url_decode(const char *s)
{
    std::string out;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '%' && s[i + 1] && s[i + 2]) {
            const char hex[3] = {s[i + 1], s[i + 2], 0};
            out += static_cast<char>(strtol(hex, nullptr, 16));
            i += 2;
        } else {
            out += s[i] == '+' ? ' ' : s[i];
        }
    }
    return out;
}

std::string query_param(httpd_req_t *req, const char *key, const char *fallback)
{
    char query[400] = {};
    char raw[300] = {};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, key, raw, sizeof(raw)) != ESP_OK) {
        return fallback;
    }
    return url_decode(raw);
}

bool open_session(ftps::Session &s, httpd_req_t *req, esp_err_t &result)
{
    std::string host, code;
    const int printer = printer_arg(req);
    if (!printer::files_access(printer, host, code)) {
        result = send_error(req, "409 Conflict", "printer_not_ready");
        return false;
    }
    const bool ok = s.open(host.c_str(), "bblp", code.c_str(), printer::files_tls_attach(printer));
    code.assign(code.size(), '\0');
    if (!ok) {
        JsonDocument doc(json_alloc());
        doc["error"] = "ftp";
        doc["step"] = s.error();
        httpd_resp_set_status(req, "502 Bad Gateway");
        result = send_json(req, doc);
        return false;
    }
    return true;
}

esp_err_t get_files(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const std::string path = query_param(req, "path", "/");
    if (!printjob::safe_path(path)) return send_error(req, "400 Bad Request", "invalid_value");
    ftps::Session s;
    esp_err_t r = ESP_OK;
    if (!open_session(s, req, r)) return r;
    std::string listing;
    JsonDocument doc(json_alloc());
    if (s.list(path.c_str(), listing, 16 * 1024)) {
        doc["listing"] = listing;
    } else {
        doc["error"] = "ftp";
        doc["step"] = s.error();
    }
    s.close();
    return send_json(req, doc);
}

// Layer table of the G-code, summarized: sums and shares at 25/50/75 % of the layers.
void put_layers(ftps::Session &s, const char *path, const core::slice::Plate &p, JsonObject out)
{
    auto *tab = new (std::nothrow) core::gcode::Layers();
    if (tab == nullptr) {
        out["error"] = "memory";
        return;
    }
    std::string err;
    const int64_t t0 = esp_timer_get_time();
    if (!printjob::read_layers(s, path, p, *tab, err)) {
        out["error"] = err;
    } else {
        out["ms"] = static_cast<int>((esp_timer_get_time() - t0) / 1000);
        out["usable"] = tab->usable();
        out["layer_count"] = tab->layer_count();
        out["m73"] = tab->uses_m73();
        out["header_layers"] = tab->stats().header_layers;
        out["lines"] = tab->stats().lines;
        out["tool_changes"] = tab->stats().tool_changes;
        out["special_tools"] = tab->stats().special_tools;
        out["other_m"] = tab->stats().other_mm / 1000;
        out["absolute_e"] = tab->stats().absolute_e;
        JsonArray cols = out["filaments"].to<JsonArray>();
        const int n = tab->layer_count();
        for (int c = 0; c < tab->columns(); c++) {
            JsonObject o = cols.add<JsonObject>();
            o["id"] = tab->id_of(c);
            o["total_m"] = tab->total_mm(c) / 1000;
            o["at_25"] = tab->fraction(c, n / 4);
            o["at_50"] = tab->fraction(c, n / 2);
            o["at_75"] = tab->fraction(c, n * 3 / 4);
        }
    }
    delete tab;
}

esp_err_t get_job(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const std::string path = query_param(req, "path", "");
    const int plate = atoi(query_param(req, "plate", "0").c_str());
    if (!printjob::safe_path(path)) return send_error(req, "400 Bad Request", "invalid_value");
    ftps::Session s;
    esp_err_t r = ESP_OK;
    if (!open_session(s, req, r)) return r;
    static core::slice::Plate &p = keep<core::slice::Plate>();   // 16 filaments: not on the stack
    const bool layers = query_param(req, "layers", "0") == "1";
    std::string err;
    JsonDocument doc(json_alloc());
    if (printjob::read_plate(s, path.c_str(), plate, p, err)) {
        doc["plate"] = p.index;
        doc["weight_g"] = p.weight_g;
        JsonArray fs = doc["filaments"].to<JsonArray>();
        for (int i = 0; i < p.count; i++) {
            JsonObject f = fs.add<JsonObject>();
            f["id"] = p.filaments[i].id;
            f["type"] = p.filaments[i].type;
            if (p.filaments[i].has_color) {
                char hex[8];
                snprintf(hex, sizeof(hex), "#%06x", static_cast<unsigned>(p.filaments[i].rgb));
                f["color"] = hex;
            }
            f["used_g"] = p.filaments[i].used_g;
            f["used_m"] = p.filaments[i].used_m;
        }
        if (layers) put_layers(s, path.c_str(), p, doc["layers"].to<JsonObject>());
    } else {
        doc["error"] = err;
    }
    s.close();
    return send_json(req, doc);
}

// Test run in the task "usage": ?path=…&plate=n&runs=n&prio=n starts it, without path only the status.
esp_err_t get_read_test(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const std::string path = query_param(req, "path", "");
    if (!path.empty()) {
        const int plate = atoi(query_param(req, "plate", "0").c_str());
        const int runs = atoi(query_param(req, "runs", "1").c_str());
        const int prio = atoi(query_param(req, "prio", "0").c_str());
        if (!printjob::safe_path(path) || runs < 1 || runs > 20 || prio < 0 || prio > 5) {
            return send_error(req, "400 Bad Request", "invalid_value");
        }
        if (!usage::start_read_test(printer_arg(req), path, plate, runs, prio)) return send_error(req, "409 Conflict", "busy");
        return send_ok(req);
    }
    static usage::ReadTest t;
    JsonDocument doc(json_alloc());
    if (usage::read_test(printer_arg(req), t)) {
        doc["runs"] = t.runs;
        doc["done"] = t.done;
        doc["ok"] = t.ok;
        doc["prio"] = t.prio;
        doc["layers"] = t.layers;
        doc["ms"] = t.ms;
        doc["longest_ms"] = t.longest_ms;
        doc["error"] = t.error;
        doc["max_prio"] = t.max_prio;
    }
    return send_json(req, doc);
}
#endif  // CONFIG_SPULWART_DEV_API

// What this much filament of the spool cost, from the price of the full spool. Nothing if that is unknown.
void put_cost(JsonObject o, uint32_t spool, double grams)
{
    double cost = 0;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *s = inv.find(spool)) cost = s->cost_of(grams);
    });
    if (cost > 0) o["cost"] = std::round(cost * 100) / 100;
}

// Consumption: running job and the last ones accounted for.
esp_err_t get_usage(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const int printer = printer_arg(req);
    if (printer < 0) return send_error(req, "404 Not Found", "no_printer");
    const usage::Current c = usage::current(printer);
    JsonDocument doc(json_alloc());
    doc["printer"] = printer;
    JsonObject cur = doc["current"].to<JsonObject>();
    cur["active"] = c.active;
    if (c.active) {
        cur["name"] = c.name;
        cur["plate"] = c.plate;
        cur["percent"] = c.percent;
        cur["source"] = usage::source_name(c.source);
        if (c.file[0] != '\0') cur["file"] = c.file;
        if (c.gcode_file[0] != '\0') cur["gcode_file"] = core::text(c.gcode_file);
        cur["from_command"] = c.from_command;
        if (c.scan_checked > 0) {
            cur["scan_checked"] = c.scan_checked;
            cur["scan_matches"] = c.scan_matches;
            cur["scan_titled"] = c.scan_titled;
        }
        JsonArray lines = cur["lines"].to<JsonArray>();
        for (int i = 0; i < c.count; i++) {
            const usage::Line &l = c.lines[i];
            JsonObject o = lines.add<JsonObject>();
            char name[16];
            ams::short_name(l.slot, name, sizeof(name));
            o["slot"] = l.slot;
            o["slot_name"] = name;
            o["filament"] = l.filament;
            if (l.spool != 0) o["spool"] = l.spool;
            if (l.flags & usage::kRefill) {   // took over during the print
                o["from_layer"] = l.from_layer;
                o["from_percent"] = l.from_percent;
                if (l.flags & usage::kRunout) o["runout"] = true;
            }
            if (l.grams >= 0) {
                o["grams"] = l.grams;
                o["live_g"] = c.live[i];
                if (c.live_exact[i]) o["exact"] = true;
                put_cost(o, l.spool, l.grams);
            }
        }
        cur["layers"] = usage::layer_state_name(c.layers);
        if (c.layer > 0) cur["layer"] = c.layer;
        if (c.layer_count > 0) cur["layer_count"] = c.layer_count;
        JsonArray m = cur["mapping"].to<JsonArray>();
        for (int i = 0; i < c.mapping_count; i++) m.add(c.mapping[i]);
        // Changes of the slot that feeds the extruder (the latest ones), for diagnostics.
        if (c.switches_total > 0) cur["switches_total"] = c.switches_total;
        JsonArray sw = cur["switches"].to<JsonArray>();
        for (int i = 0; i < c.switch_count; i++) {
            const usage::Switch &w = c.switches[i];
            JsonObject o = sw.add<JsonObject>();
            char name[16];
            if (w.from != 0xFFFF) {
                ams::short_name(w.from, name, sizeof(name));
                o["from"] = core::text(name);
            }
            if (w.to != 0xFFFF) {
                ams::short_name(w.to, name, sizeof(name));
                o["to"] = core::text(name);
            }
            o["layer"] = w.layer;
            o["percent"] = w.percent;
            if (w.refill) o["refill"] = true;
            if (w.refill & usage::kRunout) o["runout"] = true;
        }
    }
    JsonArray hist = doc["history"].to<JsonArray>();
    for (const usage::Record &r : usage::history(printer)) {
        JsonObject o = hist.add<JsonObject>();
        if (r.time > 0) o["time"] = r.time;
        o["name"] = core::text(r.name);
        o["outcome"] = usage::outcome_name(r.outcome);
        o["source"] = usage::source_name(r.source);
        o["percent"] = r.percent;
        JsonArray items = o["items"].to<JsonArray>();
        for (int i = 0; i < r.count && i < usage::kMaxItems; i++) {
            JsonObject it = items.add<JsonObject>();
            it["spool"] = r.items[i].spool;
            if (r.items[i].dg < 0) {
                it["weigh"] = true;
            } else {
                it["g"] = r.items[i].dg / 10.0;
                put_cost(it, r.items[i].spool, r.items[i].dg / 10.0);
                if (r.items[i].flags & usage::kItemWeigh) it["weigh"] = true;   // estimated
            }
            if (r.items[i].flags & usage::kItemRefill) it["from_layer"] = r.items[i].from_layer;
            if (r.items[i].flags & usage::kItemEmptied) it["emptied"] = true;
        }
    }
    return send_json(req, doc);
}

esp_err_t post_usage_refetch(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!usage::refetch(printer_arg(req))) return send_error(req, "409 Conflict", "no_job");
    return send_ok(req);
}

// Store (write-only) or delete the user's slicer certificate and key.
// With them Spulwart signs its write commands to the printer.
constexpr size_t kMaxPem = 3999;   // the settings hold texts of at most 4000 bytes including the end mark
esp_err_t post_slicer(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 3 * kMaxPem + 1024) || deserializeJson(in, body)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    if (in["clear"].is<bool>() && in["clear"].as<bool>()) {
        settings::erase(settings::kSlicerCert);
        settings::erase(settings::kSlicerKey);
        settings::erase(settings::kSlicerCrl);
        printer::reload();
        return send_ok(req);
    }
    const char *cert = in["cert"] | "";
    const char *key = in["key"] | "";
    const char *crl = in["crl"] | "";
    const bool ck_attempt = *cert != '\0' || *key != '\0';
    const bool crl_attempt = *crl != '\0';
    if (strlen(cert) > kMaxPem || strlen(key) > kMaxPem || strlen(crl) > kMaxPem) {
        body.assign(body.size(), '\0');
        return send_error(req, "400 Bad Request", "pem_too_long");
    }
    const bool ck_ok = strstr(cert, "-----BEGIN") != nullptr && strstr(key, "-----BEGIN") != nullptr;
    const bool crl_ok = strstr(crl, "-----BEGIN") != nullptr;
    // The CRL may be added later on its own; otherwise cert AND key must be valid.
    if ((ck_attempt && !ck_ok) || (crl_attempt && !crl_ok) || (!ck_attempt && !crl_attempt)) {
        body.assign(body.size(), '\0');
        return send_error(req, "400 Bad Request", "invalid_pem");
    }
    // All or nothing: a new key next to the old certificate would be worse than an error.
    struct Part {
        const char *name;
        const char *value;
        bool wanted;
        std::string before;
    } parts[] = {{settings::kSlicerCert, cert, ck_ok, {}}, {settings::kSlicerKey, key, ck_ok, {}}, {settings::kSlicerCrl, crl, crl_ok, {}}};
    bool stored = true;
    for (Part &p : parts) {
        if (!p.wanted || !stored) continue;
        p.before = settings::get_str(p.name);
        stored = settings::set_str(p.name, p.value) == ESP_OK;
    }
    if (!stored) {
        for (Part &p : parts) {
            if (!p.wanted) continue;
            if (p.before.empty()) settings::erase(p.name);
            else settings::set_str(p.name, p.before);
        }
    }
    for (Part &p : parts) p.before.assign(p.before.size(), '\0');
    body.assign(body.size(), '\0');   // don't keep the keys longer than necessary
    if (!stored) return send_error(req, "500 Internal Server Error", "storage");
    printer::reload();
    return send_ok(req);
}

// Set the filament of an AMS slot, or with {"echo":true} write the current values
// back unchanged (authorization test).
esp_err_t post_ams_filament(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 1024) || deserializeJson(in, body)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    if (!in["slot"].is<int>()) return send_error(req, "400 Bad Request", "bad_slot");
    const uint16_t slot = static_cast<uint16_t>(in["slot"].as<int>());
    if (!core::slot::valid(slot)) return send_error(req, "400 Bad Request", "bad_slot");
    if (!printer::can_write(core::slot::printer_of(slot))) return send_error(req, "409 Conflict", "no_signing");
    bool sent;
    if (in["echo"].is<bool>() && in["echo"].as<bool>()) {
        sent = printer::echo_ams_filament(slot);
    } else {
        const char *type = in["tray_type"] | "";
        const char *idx = in["tray_info_idx"] | "";
        const uint32_t rgb = static_cast<uint32_t>(strtoul(in["color"] | "0", nullptr, 16)) & 0xFFFFFF;
        const int tmin = in["temp_min"] | 0;
        const int tmax = in["temp_max"] | 0;
        if (*type == '\0') return send_error(req, "400 Bad Request", "bad_type");
        sent = printer::set_ams_filament(slot, type, rgb, tmin, tmax, idx);
    }
    if (!sent) return send_error(req, "409 Conflict", "offline");
    return send_ok(req);
}

// Job control: {"action":"pause"|"resume"|"stop"}. Whether the printer accepts it is shown afterwards
// in /api/status (cmd_seq, last_cmd_result).
esp_err_t post_control(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!may_control(req)) return send_error(req, "403 Forbidden", "control_locked");
    std::string body;
    JsonDocument in(json_alloc());
    core::jobctl::Action action;
    if (!read_body(req, body, 256) || deserializeJson(in, body) || !core::jobctl::parse(in["action"] | "", action)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    switch (printer::job_control(printer_arg(req), action)) {
    case printer::Control::Sent: return send_ok(req);
    case printer::Control::NotAllowed: return send_error(req, "409 Conflict", "not_allowed");
    case printer::Control::NoSigning: return send_error(req, "409 Conflict", "no_signing");
    case printer::Control::Offline: break;
    }
    return send_error(req, "409 Conflict", "offline");
}

// Dry filament in the AMS: {"unit":n,"temp":45,"hours":12} or {"unit":n,"stop":true}. The device
// checks this against the inserted material; whether it is running is shown afterwards in
// /api/status (units[].dry.left_min).
esp_err_t post_drying(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!may_control(req)) return send_error(req, "403 Forbidden", "control_locked");
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 256) || deserializeJson(in, body) || !in["unit"].is<int>()) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    const int unit = in["unit"], id = printer_arg(req);
    const printer::Dry r = in["stop"] | false ? printer::dry_stop(id, unit) : printer::dry_start(id, unit, in["temp"] | 0, in["hours"] | 0);
    switch (r) {
    case printer::Dry::Sent: return send_ok(req);
    case printer::Dry::NoSigning: return send_error(req, "409 Conflict", "no_signing");
    case printer::Dry::NoUnit: return send_error(req, "404 Not Found", "dry_no_unit");
    case printer::Dry::Unsupported: return send_error(req, "409 Conflict", "dry_unsupported");
    case printer::Dry::Range: return send_error(req, "400 Bad Request", "dry_range");
    case printer::Dry::TooHot: return send_error(req, "409 Conflict", "dry_too_hot");
    case printer::Dry::Offline: break;
    }
    return send_error(req, "409 Conflict", "offline");
}

}  // namespace

void register_printer(httpd_handle_t server)
{
    const struct {
        const char *uri;
        esp_err_t (*fn)(httpd_req_t *);
    } routes[] = {
#if CONFIG_SPULWART_DEV_API
        {"/api/printer/shape", get_shape},
        {"/api/printer/cali", get_cali},
        {"/api/printer/files", get_files},
        {"/api/printer/job", get_job},
        {"/api/printer/readtest", get_read_test},
#endif
        {"/api/usage", get_usage},
    };
    for (const auto &r : routes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = HTTP_GET;
        u.handler = r.fn;
        httpd_register_uri_handler(server, &u);
    }
    const struct {
        const char *uri;
        esp_err_t (*fn)(httpd_req_t *);
    } posts[] = {
        {"/api/usage/refetch", post_usage_refetch},
        {"/api/printer/slicer", post_slicer},
        {"/api/printer/control", post_control},
        {"/api/printer/drying", post_drying},
        {"/api/printer/ams-filament", post_ams_filament},
    };
    for (const auto &r : posts) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = HTTP_POST;
        u.handler = r.fn;
        httpd_register_uri_handler(server, &u);
    }
}

}  // namespace web::internal
