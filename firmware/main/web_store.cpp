// Small storage of the web app on the device, so that all browsers see the same:
//   GET  /api/store?name=profiles    stored JSON, {} if there is nothing yet
//   POST /api/store?name=profiles    replaces it (only valid JSON, at most 24 KB)
// The device does not interpret the content. Names are predefined, never file names from outside.
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include <unistd.h>

#include "esp_log.h"
#include "json_alloc.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

const char *TAG = "web_store";
constexpr size_t kMax = 24 * 1024;
std::mutex g_mutex;

// Allowed name -> file; nullptr = unknown.
const char *file_of(httpd_req_t *req)
{
    char query[48] = {}, name[16] = {};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "name", name, sizeof(name)) != ESP_OK) {
        return nullptr;
    }
    if (strcmp(name, "profiles") == 0) return "/data/web_profiles.json";
    if (strcmp(name, "views") == 0) return "/data/web_views.json";
    if (strcmp(name, "spooltypes") == 0) return "/data/web_spooltypes.json";   // name and empty weight per spool type
    return nullptr;
}

esp_err_t get_store(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const char *path = file_of(req);
    if (path == nullptr) return send_error(req, "404 Not Found", "not_found");
    std::string text;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (FILE *f = fopen(path, "rb")) {
            char buf[512];
            size_t n;
            while (text.size() <= kMax && (n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
            fclose(f);
        }
    }
    if (text.empty()) text = "{}";
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, text.data(), static_cast<ssize_t>(text.size()));
}

esp_err_t post_store(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    const char *path = file_of(req);
    if (path == nullptr) return send_error(req, "404 Not Found", "not_found");
    std::string body;
    if (!read_body(req, body, kMax)) return send_error(req, "413 Payload Too Large", "too_large");
    {
        JsonDocument doc(json_alloc());
        if (deserializeJson(doc, body) || !doc.is<JsonObject>()) return send_error(req, "400 Bad Request", "bad_request");
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const std::string tmp = std::string(path) + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    const bool ok = f != nullptr && fwrite(body.data(), 1, body.size(), f) == body.size();
    const bool closed = f != nullptr && fclose(f) == 0;
    if (!ok || !closed || rename(tmp.c_str(), path) != 0) {
        unlink(tmp.c_str());
        ESP_LOGE(TAG, "Saving failed");
        return send_error(req, "500 Internal Server Error", "storage");
    }
    return send_ok(req);
}

}  // namespace

void register_store(httpd_handle_t server)
{
    httpd_uri_t g = {};
    g.uri = "/api/store";
    g.method = HTTP_GET;
    g.handler = get_store;
    httpd_register_uri_handler(server, &g);
    httpd_uri_t p = {};
    p.uri = "/api/store";
    p.method = HTTP_POST;
    p.handler = post_store;
    httpd_register_uri_handler(server, &p);
}

}  // namespace web::internal
