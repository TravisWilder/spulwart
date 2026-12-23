// Scale:
//   GET  /api/scale             weight, stability, calibration, last capture
//   POST /api/scale/tare        current weight as 0 g
//   POST /api/scale/calibrate   {"step":"zero"} | {"step":"ref","grams":n} | {"step":"clear"}
//   POST /api/scale/auto        {"on": true|false}   capture the weight after the scan automatically
#include <cstring>
#include <string>

#include "json_alloc.hpp"
#include "scale.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

esp_err_t get_scale(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const state::Scale s = state::read([](const state::Common &snap) { return snap.scale; });
    JsonDocument doc(json_alloc());
    doc["connected"] = s.connected;
    doc["calibrated"] = s.calibrated;
    doc["auto"] = s.auto_capture;
    doc["cal_zero_set"] = s.cal_zero_set;
    if (s.connected) {
        doc["raw"] = s.raw;
        const float rate = scale::rate();
        if (rate > 0) doc["rate"] = static_cast<int>(rate + 0.5f);
        if (s.calibrated) {
            doc["grams"] = static_cast<int32_t>(s.grams >= 0 ? s.grams + 0.5f : s.grams - 0.5f);
            doc["stable"] = s.stable;
        }
    }
    if (s.target != 0) doc["target"] = s.target;
    if (s.capture_seq != 0) {
        JsonObject last = doc["last"].to<JsonObject>();
        last["seq"] = s.capture_seq;
        last["spool"] = s.last_spool;
        last["grams"] = s.last_g;
        if (s.last_empty > 0) last["empty"] = s.last_empty;
    }
    return send_json(req, doc);
}

bool read_small(httpd_req_t *req, JsonDocument &doc)
{
    std::string body;
    return read_body(req, body, 256) && !deserializeJson(doc, body);
}

esp_err_t post_tare(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!scale::tare()) return send_error(req, "409 Conflict", "no_signal");
    return send_ok(req);
}

esp_err_t post_calibrate(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    if (!read_small(req, doc)) return send_error(req, "400 Bad Request", "bad_request");
    const char *step = doc["step"] | "";
    if (strcmp(step, "zero") == 0) {
        if (!scale::cal_zero()) return send_error(req, "409 Conflict", "no_signal");
        return send_ok(req);
    }
    if (strcmp(step, "ref") == 0) {
        if (!doc["grams"].is<float>()) return send_error(req, "400 Bad Request", "invalid_value");
        const char *err = scale::cal_ref(doc["grams"].as<float>());
        if (err != nullptr) return send_error(req, "409 Conflict", err);
        return send_ok(req);
    }
    if (strcmp(step, "clear") == 0) {
        scale::clear_calibration();
        return send_ok(req);
    }
    return send_error(req, "400 Bad Request", "invalid_value");
}

esp_err_t post_auto(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    if (!read_small(req, doc) || !doc["on"].is<bool>()) return send_error(req, "400 Bad Request", "invalid_value");
    scale::set_auto_capture(doc["on"].as<bool>());
    return send_ok(req);
}

}  // namespace

void register_scale(httpd_handle_t server)
{
    const struct {
        const char *uri;
        httpd_method_t method;
        esp_err_t (*fn)(httpd_req_t *);
    } routes[] = {
        {"/api/scale", HTTP_GET, get_scale},
        {"/api/scale/tare", HTTP_POST, post_tare},
        {"/api/scale/calibrate", HTTP_POST, post_calibrate},
        {"/api/scale/auto", HTTP_POST, post_auto},
    };
    for (const auto &r : routes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = r.method;
        u.handler = r.fn;
        httpd_register_uri_handler(server, &u);
    }
}

}  // namespace web::internal
