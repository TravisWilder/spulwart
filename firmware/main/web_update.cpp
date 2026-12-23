// Update from the user's own source (updater.hpp):
//   GET  /api/update            source, status of the search or the installation
//   POST /api/update/source     {"url":"https://…/update.json","key":"PEM, optional"}; url "" = delete
//   POST /api/update/check      searches (result through GET)
//   POST /api/update/install    installs the version found and restarts the device
#include "esp_app_desc.h"
#include "events.hpp"
#include "json_alloc.hpp"
#include "updater.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

esp_err_t get_update(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const updater::Status s = updater::status();
    JsonDocument doc(json_alloc());
    doc["current"] = esp_app_get_description()->version;
    doc["url"] = updater::source();
    doc["key_id"] = updater::key_id();
    doc["phase"] = updater::phase_name(s.phase);
    if (s.phase == updater::Phase::Installing) doc["percent"] = s.percent;
    if (!s.error.empty()) doc["error"] = s.error;
    if (!s.version.empty()) {
        doc["version"] = s.version;
        doc["notes"] = s.notes;
        doc["size"] = s.size;
    }
    return send_json(req, doc);
}

esp_err_t post_source(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 2048) || deserializeJson(in, body) || !in["url"].is<const char *>()) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    if (const char *e = updater::set_source(in["url"].as<std::string>(), in["key"] | "")) return send_error(req, "400 Bad Request", e);
    events::add(events::Kind::Settings);
    return send_ok(req);
}

esp_err_t post_check(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    return updater::check() ? send_ok(req) : send_error(req, "409 Conflict", "busy");
}

esp_err_t post_install(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    return updater::install() ? send_ok(req) : send_error(req, "409 Conflict", "busy");
}

}  // namespace

void register_update(httpd_handle_t server)
{
    add_route(server, "/api/update", HTTP_GET, get_update);
    add_route(server, "/api/update/source", HTTP_POST, post_source);
    add_route(server, "/api/update/check", HTTP_POST, post_check);
    add_route(server, "/api/update/install", HTTP_POST, post_install);
}

}  // namespace web::internal
