// Shelf light (WLED on the user's network):
//   GET  /api/light        settings and state
//   POST /api/light        {"host","brightness","seconds"}; empty host = off
//   POST /api/light/show   {"spool":N} | {"location":"..","place":n} | {"first":n,"count":n}
//   POST /api/light/off    off immediately
#include <cstring>
#include <string>

#include "json_alloc.hpp"
#include "light.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

esp_err_t get_light(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const light::Config c = light::config();
    const light::Status st = light::status();
    JsonDocument doc(json_alloc());
    doc["host"] = c.host;
    doc["brightness"] = c.brightness;
    doc["seconds"] = c.seconds;
    doc["lit"] = st.lit;
    doc["leds"] = st.leds;
    if (st.error[0] != '\0') doc["error"] = st.error;
    return send_json(req, doc);
}

bool read_json(httpd_req_t *req, JsonDocument &in)
{
    std::string body;
    return read_body(req, body, 512) && !deserializeJson(in, body);
}

esp_err_t post_light(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    light::Config c = light::config();
    if (in["host"].is<const char *>()) c.host = in["host"].as<const char *>();
    if (!in["brightness"].isNull()) c.brightness = in["brightness"] | 0;
    if (!in["seconds"].isNull()) c.seconds = in["seconds"] | 0;
    if (!light::valid(c)) return send_error(req, "400 Bad Request", "invalid_value");
    light::configure(c);
    return send_ok(req);
}

esp_err_t post_show(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    if (!light::enabled()) return send_error(req, "409 Conflict", "light_off");
    const light::Why why = light::Why::Find;
    bool ok;
    if (in["spool"].is<uint32_t>()) {
        ok = light::show_spool(in["spool"], why);
    } else if (in["location"].is<const char *>()) {
        ok = light::show_location(in["location"], in["place"] | uint16_t{0}, why);
    } else {
        core::light::Range r;
        r.first = in["first"] | uint16_t{0};
        r.count = in["count"] | uint16_t{0};
        ok = light::show(r, why);
    }
    return ok ? send_ok(req) : send_error(req, "409 Conflict", "light_no_leds");
}

esp_err_t post_off(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    light::off();
    return send_ok(req);
}

}  // namespace

void register_light(httpd_handle_t server)
{
    add_route(server, "/api/light", HTTP_GET, get_light);
    add_route(server, "/api/light", HTTP_POST, post_light);
    add_route(server, "/api/light/show", HTTP_POST, post_show);
    add_route(server, "/api/light/off", HTTP_POST, post_off);
}

}  // namespace web::internal
