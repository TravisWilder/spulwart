// Console log of the device: GET /api/log?since=<line> (weblog.hpp). The log is shown as it is
// and may name addresses: whoever may open the web app may read it (without a sign-in only if the
// user has turned on web access without a password), but never an access key (core/access).
#include <cstdlib>

#include "core/json_text.hpp"
#include "esp_timer.h"
#include "json_alloc.hpp"
#include "web_internal.hpp"
#include "weblog.hpp"

namespace web::internal {
namespace {

constexpr size_t kPart = 12 * 1024;

esp_err_t get_log(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char query[48] = {}, v[12] = {};
    uint32_t since = 0;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "since", v, sizeof(v)) == ESP_OK) {
        since = static_cast<uint32_t>(strtoul(v, nullptr, 10));
    }
    const weblog::Part p = weblog::read(since, kPart);
    JsonDocument doc(json_alloc());
    doc["first"] = p.first;
    doc["next"] = p.next;
    doc["end"] = p.end;
    doc["uptime_ms"] = esp_timer_get_time() / 1000;
    doc["text"] = p.text;
    return send_json(req, doc);
}

}  // namespace

void register_log(httpd_handle_t server) { add_route(server, "/api/log", HTTP_GET, get_log); }

}  // namespace web::internal
