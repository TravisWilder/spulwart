// Labels through Home Assistant (labels.cpp):
//   GET  /api/label           {"on","url_set","host","format":{w,h,fields,density},"busy","seq","sent","total","error"}
//   POST /api/label           {"url"} address of the webhook (with http://, https:// or without), empty = off, without a path = the stored ID stays;
//                             only "host" is returned, never the ID
//   GET  /api/label/preview   ?spool=N&w=50&h=30&fields=qr,number -> what would be sent for this spool
//   POST /api/label/print     {"spools":[…],"copies":1,"format":{…}}; the format is kept for the display
//   POST /api/label/test      a test label
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/json_text.hpp"
#include "inventory.hpp"
#include "json_alloc.hpp"
#include "labels.hpp"
#include "psram.hpp"
#include "settings.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

namespace cl = core::label;

esp_err_t get_label(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const labels::Status st = labels::status();
    JsonDocument doc(json_alloc());
    doc["on"] = labels::enabled();
    doc["url_set"] = labels::url_set();
    doc["host"] = labels::host();
    cl::to_json(labels::format(), doc["format"].to<JsonObject>());
    doc["busy"] = st.busy;
    doc["seq"] = st.seq;
    doc["sent"] = st.sent;
    doc["total"] = st.total;
    if (st.error[0] != '\0') doc["error"] = st.error;
    return send_json(req, doc);
}

esp_err_t post_label(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    const bool ok = read_body(req, body, 512) && !deserializeJson(in, body);
    body.assign(body.size(), '\0');   // the ID in it is a secret
    if (!ok || !in["url"].is<const char *>()) return send_error(req, "400 Bad Request", "bad_request");
    const std::string url = labels::with_id(in["url"].as<const char *>());
    if (!url.empty() && !cl::valid_url(url.c_str())) return send_error(req, "400 Bad Request", "label_url");
    return labels::set_url(url) ? send_ok(req) : send_error(req, "500 Internal Server Error", "failed");
}

esp_err_t get_preview(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char query[160], value[96];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "spool", value, sizeof(value)) != ESP_OK) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    const auto id = static_cast<uint32_t>(strtoul(value, nullptr, 10));
    JsonDocument in(json_alloc());
    for (const char *key : {"w", "h"}) {
        if (httpd_query_key_value(query, key, value, sizeof(value)) == ESP_OK) in[key] = atof(value);
    }
    if (httpd_query_key_value(query, "fields", value, sizeof(value)) == ESP_OK) {
        JsonArray fields = in["fields"].to<JsonArray>();
        char *rest = nullptr;
        for (char *f = strtok_r(value, ",", &rest); f != nullptr; f = strtok_r(nullptr, ",", &rest)) fields.add(std::string(f));
    }
    cl::Format format = labels::format();
    if (!cl::from_json(in.as<JsonObjectConst>(), format)) return send_error(req, "400 Bad Request", "invalid_value");
    static core::Spool &sp = keep<core::Spool>();   // one request at a time
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        if (const core::Spool *p = inv.find(id)) {
            sp = *p;
            found = true;
        }
    });
    if (!found) return send_error(req, "404 Not Found", "not_found");
    char host[33];
    state::read([&](const state::Common &s) { strlcpy(host, s.net.hostname, sizeof(host)); });
    JsonDocument doc(json_alloc());
    cl::build(sp, format, host[0] != '\0' ? host : settings::kDefaultHostname, 1, doc.to<JsonObject>());
    return send_json(req, doc);
}

esp_err_t answer(httpd_req_t *req, labels::Order o)
{
    switch (o) {
        case labels::Order::Ok: return send_ok(req);
        case labels::Order::Off: return send_error(req, "409 Conflict", "label_off");
        case labels::Order::Busy: return send_error(req, "409 Conflict", "label_busy");
        default: return send_error(req, "500 Internal Server Error", "failed");
    }
}

esp_err_t post_print(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 1024) || deserializeJson(in, body)) return send_error(req, "400 Bad Request", "bad_request");
    uint32_t ids[cl::kMaxSpools];
    int n = 0;
    const JsonArrayConst list = in["spools"].as<JsonArrayConst>();
    if (list.size() < 1 || list.size() > cl::kMaxSpools) return send_error(req, "400 Bad Request", "label_many");
    for (JsonVariantConst v : list) ids[n++] = v | uint32_t{0};
    const int copies = in["copies"] | 1;
    cl::Format format = labels::format();
    if (copies < 1 || copies > 20 || (!in["format"].isNull() && !cl::from_json(in["format"].as<JsonObjectConst>(), format))) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }
    bool all = true;
    inv::read([&](const core::Inventory &inv) {
        for (int i = 0; i < n; i++) all = all && inv.find(ids[i]) != nullptr;
    });
    if (!all) return send_error(req, "404 Not Found", "not_found");
    if (labels::status().busy) return answer(req, labels::Order::Busy);   // before the format changes
    labels::set_format(format);
    return answer(req, labels::print(ids, n, copies));
}

esp_err_t post_test(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    return answer(req, labels::print_test());
}

}  // namespace

void register_label(httpd_handle_t server)
{
    add_route(server, "/api/label", HTTP_GET, get_label);
    add_route(server, "/api/label", HTTP_POST, post_label);
    add_route(server, "/api/label/preview", HTTP_GET, get_preview);
    add_route(server, "/api/label/print", HTTP_POST, post_print);
    add_route(server, "/api/label/test", HTTP_POST, post_test);
}

}  // namespace web::internal
