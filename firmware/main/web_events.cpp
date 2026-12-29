// Event list of the device: GET /api/events (newest first). Contains no addresses
// and no credentials (see core/events.hpp).
#include "ams.hpp"
#include "core/json_text.hpp"
#include "esp_timer.h"
#include "events.hpp"
#include "json_alloc.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

esp_err_t get_events(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["uptime_s"] = esp_timer_get_time() / 1000000;
    JsonArray list = doc["events"].to<JsonArray>();
    for (const core::events::Event &e : events::list()) {
        JsonObject o = list.add<JsonObject>();
        o["kind"] = core::events::kind_name(e.kind);
        o["up"] = e.uptime_s;
        if (e.time != 0) o["time"] = e.time;
        if (e.repeat > 1) o["repeat"] = e.repeat;
        if (e.spool != 0) o["spool"] = e.spool;
        if (e.value != 0) o["value"] = e.value;
        if (e.temp != core::events::kNoTemp) o["temp"] = e.temp;
        if (e.rh >= 0) o["rh"] = e.rh;
        if (e.printer != 0) o["printer"] = e.printer;
        if (e.slot != core::events::kNoSlot) {
            char name[16];
            ams::slot_name(e.slot, name, sizeof(name));
            o["slot"] = core::text(name);
        }
        if (e.text[0] != '\0') o["text"] = core::text(e.text);
    }
    return send_json(req, doc);
}

}  // namespace

void register_events(httpd_handle_t server)
{
    add_route(server, "/api/events", HTTP_GET, get_events);
}

}  // namespace web::internal
