// NFC reader in the browser:
//   GET /api/nfc   state of the reader and the last detected tag, with the spool
//                  it belongs to (or null)
//   POST /api/nfc/write {spool_id}
//                  write the spool to the tag on the reader (it must be the tag
//                  of the spool). Waits for the result, at most 5 s.
// The web app polls this about once a second while the inventory is open.
#include <cstdio>
#include <cstring>

#include "events.hpp"
#include "json_alloc.hpp"
#include "core/inventory.hpp"
#include "core/json_text.hpp"
#include "esp_timer.h"
#include "inventory.hpp"
#include "nfc.hpp"
#include "state.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

const char *reader_name(state::NfcReader r)
{
    switch (r) {
        case state::NfcReader::Ready: return "ready";
        case state::NfcReader::NotFound: return "not_found";
        case state::NfcReader::Starting: break;
    }
    return "starting";
}

esp_err_t get_nfc(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const state::Nfc n = state::get().nfc;
    JsonDocument doc(json_alloc());
    doc["reader"] = reader_name(n.reader);
    doc["firmware"] = n.firmware;
    doc["scans"] = n.scans;
    doc["present"] = n.present;
    if (n.scans > 0) {
        doc["uid"] = n.uid;
        doc["kind"] = n.kind;
        doc["age_s"] = (esp_timer_get_time() - n.seen_us) / 1000000;
        bool found = false;
        inv::read([&](const core::Inventory &inv) {
            const core::Spool *s = inv.find_by_tag(n.uid);
            if (s != nullptr) {
                core::to_json(*s, doc["spool"].to<JsonObject>());
                found = true;
            }
            if (const core::Location *l = inv.find_location_by_tag(n.uid)) doc["location"] = core::text(l->name);
        });
        if (!found) doc["spool"] = nullptr;
        doc["writable"] = n.writable;
        doc["capacity"] = n.capacity;
        const core::ndef::TagData &d = n.tag;
        JsonObject t = doc["ndef"].to<JsonObject>();
        t["format"] = core::ndef::format_name(d.format);
        if (d.spool_id != 0) {
            t["spool_id"] = d.spool_id;
            // Written by Spulwart, but not (yet) linked to this spool?
            if (!found) {
                inv::read([&](const core::Inventory &inv) {
                    if (inv.find(d.spool_id) != nullptr) t["spool_known"] = true;
                });
            }
        }
        if (d.material[0]) t["material"] = d.material;
        if (d.subtype[0]) t["subtype"] = d.subtype;
        if (d.brand[0]) t["brand"] = d.brand;
        for (int i = 0; i < d.color_count; i++) {
            char hex[8];
            snprintf(hex, sizeof(hex), "#%06x", static_cast<unsigned>(d.colors[i] & 0xFFFFFF));
            t["colors"].add(core::text(hex));
        }
        if (d.td_e2 > 0) t["td"] = d.td_e2 / 100.0;
        if (d.weight_g != core::kUnknown) t["label_g"] = d.weight_g;
        if (d.empty_g != core::kUnknown) t["empty_g"] = d.empty_g;
        if (d.used_dg > 0) t["used_g"] = d.used_dg / 10.0;
        if (d.uuid[0]) t["bambu"] = core::text(d.uuid);
        if (d.profile_id[0]) t["profile_id"] = core::text(d.profile_id);
        if (d.nozzle_min_c > 0) t["nozzle_min_c"] = d.nozzle_min_c;
        if (d.nozzle_max_c > 0) t["nozzle_max_c"] = d.nozzle_max_c;
        if (d.url[0]) t["url"] = d.url;
    }
    return send_json(req, doc);
}

esp_err_t send_write_result(httpd_req_t *req, nfc::WriteResult r)
{
    if (r == nfc::WriteResult::Ok) return send_ok(req);
    const bool failed = r == nfc::WriteResult::Failed || r == nfc::WriteResult::Timeout;
    return send_error(req, failed ? "500 Internal Server Error" : "409 Conflict", nfc::write_result_name(r));
}

esp_err_t post_write(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    if (!read_body(req, body, 256)) return send_error(req, "400 Bad Request", "body");
    uint32_t id = 0;
    char tag[24] = {};   // requested tag; if omitted, the first one of the spool
    {
        JsonDocument doc(json_alloc());
        if (deserializeJson(doc, body)) return send_error(req, "400 Bad Request", "invalid_value");
        // Erase a tag, or write the address of a location to its tag.
        if (doc["erase"].is<const char *>()) return send_write_result(req, nfc::erase_and_wait(doc["erase"].as<const char *>(), 5000));
        if (doc["location"].is<const char *>()) {
            char name[32] = {};
            inv::read([&](const core::Inventory &inv) {
                const core::Location *l = inv.find_location(doc["location"].as<const char *>());
                if (l == nullptr) return;
                strlcpy(name, l->name, sizeof(name));
                strlcpy(tag, l->tag, sizeof(tag));
            });
            if (name[0] == '\0') return send_error(req, "404 Not Found", "not_found");
            if (tag[0] == '\0') return send_error(req, "409 Conflict", "no_spool_tag");
            return send_write_result(req, nfc::write_location_and_wait(name, tag, 5000));
        }
        if (!doc["spool_id"].is<uint32_t>()) return send_error(req, "400 Bad Request", "invalid_value");
        id = doc["spool_id"];
        strlcpy(tag, doc["uid"] | "", sizeof(tag));
    }
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *s = inv.find(id);
        if (s != nullptr) {
            found = true;
            if (!s->has_tag(tag)) strlcpy(tag, tag[0] == '\0' ? s->tag : "", sizeof(tag));
        }
    });
    if (!found) return send_error(req, "404 Not Found", "not_found");
    if (tag[0] == '\0') return send_error(req, "409 Conflict", "no_spool_tag");
    bool with_data = false;
    const nfc::WriteResult r = nfc::write_and_wait(id, tag, 5000, &with_data);
    if (r != nfc::WriteResult::Ok) return send_write_result(req, r);
    JsonDocument doc(json_alloc());
    doc["ok"] = true;
    doc["with_data"] = with_data;
    return send_json(req, doc);
}

// Base key for Bambu tags: {"key": "<32 hex>"} saves, {"clear": true} deletes.
esp_err_t post_bambu_key(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument doc(json_alloc());
    if (!read_body(req, body, 512) || deserializeJson(doc, body)) return send_error(req, "400 Bad Request", "invalid_value");
    body.assign(body.size(), '\0');
    const char *key = doc["key"] | "";
    if (key[0] == '\0' && !(doc["clear"] | false)) return send_error(req, "400 Bad Request", "invalid_value");
    if (!nfc::store_bambu_key(key)) return send_error(req, "400 Bad Request", "bambu_key_format");
    events::add(events::Kind::Settings);
    return send_ok(req);
}

}  // namespace

void register_nfc(httpd_handle_t server)
{
    httpd_uri_t u = {};
    u.uri = "/api/nfc";
    u.method = HTTP_GET;
    u.handler = get_nfc;
    httpd_register_uri_handler(server, &u);
    httpd_uri_t w = {};
    w.uri = "/api/nfc/write";
    w.method = HTTP_POST;
    w.handler = post_write;
    httpd_register_uri_handler(server, &w);
    w.uri = "/api/nfc/bambu-key";
    w.handler = post_bambu_key;
    httpd_register_uri_handler(server, &w);
}

}  // namespace web::internal
