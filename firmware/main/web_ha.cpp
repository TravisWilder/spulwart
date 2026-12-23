// Home Assistant (the user's MQTT broker):
//   GET  /api/ha          settings (without the password) and connection state
//   POST /api/ha          {"host","port","user","pass","pass_clear","prefix"}; empty host = off
//   POST /api/ha/remove   remove the entities from Home Assistant and turn it off
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/ha.hpp"
#include "core/json_text.hpp"
#include "esp_timer.h"
#include "ha.hpp"
#include "json_alloc.hpp"
#include "settings.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

bool printable(const char *v, size_t max_len)
{
    const size_t n = strlen(v);
    if (n > max_len) return false;
    for (size_t i = 0; i < n; i++) {
        if (static_cast<unsigned char>(v[i]) < 0x20) return false;
    }
    return true;
}

// Host name or address: letters, digits, dot, hyphen, colon (IPv6).
bool valid_host(const char *h)
{
    const size_t n = strlen(h);
    if (n > 63) return false;
    for (size_t i = 0; i < n; i++) {
        const char c = h[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
              c == ':')) {
            return false;
        }
    }
    return true;
}

esp_err_t get_ha(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["host"] = settings::get_str(settings::kHaHost);
    const int port = atoi(settings::get_str(settings::kHaPort).c_str());
    doc["port"] = port > 0 ? port : core::ha::kDefaultPort;
    doc["user"] = settings::get_str(settings::kHaUser);
    doc["pass_set"] = !settings::get_str(settings::kHaPass).empty();
    doc["prefix"] = settings::get_str(settings::kHaPrefix, core::ha::kDefaultPrefix);
    const ha::Status st = ha::status();
    JsonObject s = doc["status"].to<JsonObject>();
    s["link"] = ha::link_name(st.link);
    if (st.error[0] != '\0') s["error"] = core::text(st.error);
    s["published"] = st.published;
    s["connects"] = st.connects;
    if (st.link == ha::Link::Connected && st.connected_since_us > 0) {
        s["since_s"] = static_cast<int64_t>((esp_timer_get_time() - st.connected_since_us) / 1000000);
    }
    if (st.node[0] != '\0') s["node"] = core::text(st.node);
    if (st.base[0] != '\0') s["base"] = core::text(st.base);
    return send_json(req, doc);
}

esp_err_t post_ha(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 1024) || deserializeJson(in, body)) return send_error(req, "400 Bad Request", "bad_request");
    body.assign(body.size(), '\0');   // don't keep the password in memory longer than necessary
    auto str = [&](const char *key) -> const char * {
        return in[key].is<const char *>() ? in[key].as<const char *>() : nullptr;
    };
    const char *host = str("host");
    const char *user = str("user");
    const char *pass = str("pass");
    const char *prefix = str("prefix");
    const bool has_port = !in["port"].isNull();
    const long port = in["port"] | -1L;
    const bool pass_clear = in["pass_clear"] | false;
    if ((host && !valid_host(host)) || (user && !printable(user, 63)) || (pass && !printable(pass, 63)) ||
        (prefix && *prefix && !core::ha::valid_prefix(prefix)) || (has_port && (port < 1 || port > 65535))) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }
    if (host) settings::set_str(settings::kHaHost, host);
    if (has_port) settings::set_str(settings::kHaPort, std::to_string(port));
    if (user) settings::set_str(settings::kHaUser, user);
    if (pass && *pass) settings::set_str(settings::kHaPass, pass);
    if (pass_clear) settings::erase(settings::kHaPass);
    if (prefix) settings::set_str(settings::kHaPrefix, *prefix ? prefix : core::ha::kDefaultPrefix);
    ha::reload();
    return send_ok(req);
}

esp_err_t post_ha_remove(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    ha::remove_and_disable();
    return send_ok(req);
}

}  // namespace

void register_ha(httpd_handle_t server)
{
    struct Route {
        const char *uri;
        httpd_method_t method;
        esp_err_t (*handler)(httpd_req_t *);
    };
    const Route routes[] = {
        {"/api/ha", HTTP_GET, get_ha},
        {"/api/ha", HTTP_POST, post_ha},
        {"/api/ha/remove", HTTP_POST, post_ha_remove},
    };
    for (const Route &r : routes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = r.method;
        u.handler = r.handler;
        httpd_register_uri_handler(server, &u);
    }
}

}  // namespace web::internal
