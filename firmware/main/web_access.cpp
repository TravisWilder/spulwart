// Access: keys for other programs, and HTTPS.
//   GET  /api/keys               names and permissions, never the keys themselves
//   POST /api/keys               {"name":"…","write":false} -> {"id":1,"key":"swk_…"}, only this one time
//   POST /api/keys/delete        {"id":1}
//   GET  /api/https              on/off, fingerprint and expiry of the certificate
//   POST /api/https              {"enabled":true} or {"renew":true}; restarts the device
//   GET  /api/openapi.json       description of the API (without sign-in, nothing secret)
// In open mode, creating a key requires the password: the key remains valid
// even after access has been closed again.
#include "apikeys.hpp"
#include "core/access.hpp"
#include "events.hpp"
#include "https.hpp"
#include "json_alloc.hpp"
#include "settings.hpp"
#include "web.hpp"
#include "web_internal.hpp"

extern const char openapi_start[] asm("_binary_openapi_json_start");
extern const char openapi_end[] asm("_binary_openapi_json_end");

namespace web::internal {
namespace {

esp_err_t get_keys(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["max"] = apikeys::kMax;
    doc["need_password"] = !signed_in(req);
    JsonArray a = doc["keys"].to<JsonArray>();
    for (const apikeys::Info &k : apikeys::list()) {
        JsonObject o = a.add<JsonObject>();
        o["id"] = k.id;
        o["name"] = k.name;
        o["write"] = k.write;
        if (k.created > 0) o["created"] = k.created;
        if (k.last_used > 0) o["last_used"] = k.last_used;
    }
    return send_json(req, doc);
}

esp_err_t post_key(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 512) || deserializeJson(in, body) || !in["name"].is<const char *>()) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    if (!settings::password_set()) return send_error(req, "409 Conflict", "password_required");
    const std::string name = in["name"];
    if (!core::access::valid_name(name)) return send_error(req, "400 Bad Request", "key_name");
    if (apikeys::list().size() >= apikeys::kMax) return send_error(req, "409 Conflict", "key_full");
    if (!signed_in(req)) {
        esp_err_t result = ESP_OK;
        if (!password_ok(req, in["password"] | "", "403 Forbidden", result)) return result;
    }
    const std::string token = apikeys::create(name, in["write"] | false);
    if (token.empty()) return send_error(req, "500 Internal Server Error", "storage");
    events::add(events::Kind::Settings);
    JsonDocument doc(json_alloc());
    doc["key"] = token;
    return send_json(req, doc);
}

esp_err_t post_key_delete(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 256) || deserializeJson(in, body)) return send_error(req, "400 Bad Request", "bad_request");
    if (!apikeys::remove(in["id"] | 0u)) return send_error(req, "404 Not Found", "not_found");
    events::add(events::Kind::Settings);
    return send_ok(req);
}

esp_err_t get_https(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    const https::Info i = https::info();
    doc["enabled"] = https::enabled();
    doc["active"] = secure();
    doc["host"] = settings::get_str(settings::kHostname, settings::kDefaultHostname) + ".local";
    if (!i.fingerprint.empty()) {
        doc["fingerprint"] = i.fingerprint;
        doc["until"] = i.until;
    }
    return send_json(req, doc);
}

esp_err_t post_https(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 256) || deserializeJson(in, body)) return send_error(req, "400 Bad Request", "bad_request");
    if (!settings::password_set()) return send_error(req, "409 Conflict", "password_required");
    if (in["renew"] | false) {
        https::forget();
    } else if (!in["enabled"].is<bool>()) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    const bool on = in["enabled"].is<bool>() ? in["enabled"].as<bool>() : https::enabled();
    if (on) {   // create it right away: errors show up before the restart
        https::Identity id;
        const bool ok = https::identity(id);
        id.key.assign(id.key.size(), '\0');
        if (!ok) return send_error(req, "500 Internal Server Error", "https_cert");
    }
    if (https::set_enabled(on) != ESP_OK) return send_error(req, "500 Internal Server Error", "storage");
    events::add(events::Kind::Settings);
    schedule_restart();
    return send_ok(req);
}

esp_err_t get_openapi(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, openapi_start, openapi_end - openapi_start);
}

}  // namespace

void register_access(httpd_handle_t server)
{
    add_route(server, "/api/keys", HTTP_GET, get_keys);
    add_route(server, "/api/keys", HTTP_POST, post_key);
    add_route(server, "/api/keys/delete", HTTP_POST, post_key_delete);
    add_route(server, "/api/https", HTTP_GET, get_https);
    add_route(server, "/api/https", HTTP_POST, post_https);
    add_route(server, "/api/openapi.json", HTTP_GET, get_openapi);
}

}  // namespace web::internal
