// Scale:
//   GET  /api/scale             weight, stability, calibration, last capture
//   POST /api/scale/tare        current weight as 0 g
//   POST /api/scale/calibrate   {"step":"zero"} | {"step":"ref","grams":n} | {"step":"clear"}
//   POST /api/scale/auto        {"on": true|false}   capture the weight after the scan automatically
//   POST /api/scale/options     {"bag_g":n,"margin_g":n}   weight of the bag, ask from this much too heavy (0 = never)
//   POST /api/scale/answer      {"do":"save"|"bag"|"drop"|"other"}   the question about a weight that does not fit
//   POST /api/scale/last        {"do":"undo"|"bag"}   take the last weight back, subtract the bag
//                               {"do":"full"|"usual"|"later"}   its spool has no empty weight yet: new, opened, not known
#include <cstring>
#include <string>

#include "core/weigh.hpp"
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
    doc["bag_g"] = s.bag_g;
    doc["margin_g"] = s.margin_g;
    if (s.ask != 0) {
        JsonObject ask = doc["ask"].to<JsonObject>();
        ask["kind"] = s.ask == static_cast<uint8_t>(core::weigh::Doubt::Light) ? "light" : "heavy";
        ask["spool"] = s.ask_spool;
        ask["grams"] = s.ask_g;
        if (s.ask_expected >= 0) ask["expected"] = s.ask_expected;
    }
    if (s.capture_seq != 0 && !s.undone) {
        JsonObject last = doc["last"].to<JsonObject>();
        last["seq"] = s.capture_seq;
        last["spool"] = s.last_spool;
        last["grams"] = s.last_g;
        if (s.last_empty > 0) last["empty"] = s.last_empty;
        if (s.last_rest >= 0) last["rest"] = s.last_rest;
        if (s.last_before >= 0) last["before"] = s.last_before;
        last["undo"] = s.can_undo;
        last["bag"] = s.last_bag;
        if (s.first_full > 0 || s.first_usual > 0) {   // new or opened?
            JsonObject first = last["first"].to<JsonObject>();
            if (s.first_full > 0) first["full"] = s.first_full;
            if (s.first_usual > 0) first["usual"] = s.first_usual;
            if (s.first_est) first["estimated"] = true;
        }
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

esp_err_t post_options(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    if (!read_small(req, doc) || !doc["bag_g"].is<int32_t>() || !doc["margin_g"].is<int32_t>()) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }
    const int32_t bag = doc["bag_g"], margin = doc["margin_g"];
    if (bag < 0 || bag > core::weigh::kBagMaxG ||
        (margin != 0 && (margin < core::weigh::kMarginMin || margin > core::weigh::kMarginMax))) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }
    if (!scale::set_options(bag, margin)) return send_error(req, "500 Internal Server Error", "storage");
    return send_ok(req);
}

// Both report 409 if there is nothing to answer or take back any more (answered on the display, taken off).
esp_err_t post_answer(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    if (!read_small(req, doc)) return send_error(req, "400 Bad Request", "bad_request");
    const char *what = doc["do"] | "";
    scale::Answer a;
    if (strcmp(what, "save") == 0) a = scale::Answer::Save;
    else if (strcmp(what, "bag") == 0) a = scale::Answer::Bag;
    else if (strcmp(what, "drop") == 0) a = scale::Answer::Drop;
    else if (strcmp(what, "other") == 0) a = scale::Answer::Other;
    else return send_error(req, "400 Bad Request", "invalid_value");
    return scale::answer(a) ? send_ok(req) : send_error(req, "409 Conflict", "gone");
}

esp_err_t post_last(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    if (!read_small(req, doc)) return send_error(req, "400 Bad Request", "bad_request");
    const char *what = doc["do"] | "";
    bool ok;
    if (strcmp(what, "undo") == 0) ok = scale::undo();
    else if (strcmp(what, "bag") == 0) ok = scale::in_bag();
    else if (strcmp(what, "full") == 0) ok = scale::first(scale::First::Full);
    else if (strcmp(what, "usual") == 0) ok = scale::first(scale::First::Usual);
    else if (strcmp(what, "later") == 0) ok = scale::first(scale::First::Later);
    else return send_error(req, "400 Bad Request", "invalid_value");
    return ok ? send_ok(req) : send_error(req, "409 Conflict", "gone");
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
        {"/api/scale/options", HTTP_POST, post_options},
        {"/api/scale/answer", HTTP_POST, post_answer},
        {"/api/scale/last", HTTP_POST, post_last},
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
