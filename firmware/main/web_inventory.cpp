// REST API of the inventory.
//   GET  /api/spools                 all spools; generation = change counter, as inventory in /api/live
//        ?offset=0&limit=20          one page of them (1 to 200); "total" says how many there are
//        ?since=<generation>         only what was changed since then: "since", "spools", "removed":[ids]. Too long
//                                    ago or before a restart: answered like without it, "since" is missing then
//   POST /api/spool/save             create (without id) or change (with id)
//   POST /api/spool/delete           {"id":N}
//   POST /api/spool/duplicate        {"id":N} -> new spool
//   POST /api/spool/fill_empty       {"id":N} -> {"count":n}   its empty weight for all others of this brand without one
//   GET  /api/spools/export          file in the snapshot format
//   POST /api/spools/import?mode=replace|append   the same file
//   GET  /api/locations              storage locations with occupancy
//   POST /api/location/save          {"old":"..", "name":"..", "places":n, "tag":"..", "parent":"..", "kind":"room|shelf|level", "columns":n}
//   POST /api/location/delete        {"name":".."}
//   POST /api/location/order         {"names":["..", ".."], "parents":[-1, 0]}   the order in which /api/locations and
//                                    the display list them; parents: position in names of the location above, -1 = none
//   POST /api/spool/store            {"id":N, "location":"..", "place":n}  (without location: suggestion)
//   GET  /api/spool/suggest?id=N     {"location":"..", "place":n}
//   GET  /api/spool/history?id=N     {"id":N,"entries":[…]}: what happened to it (core/history.hpp), the oldest first;
//                                    where: name of the slot, ams: of its AMS
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "json_alloc.hpp"
#include "ams.hpp"
#include "core/inventory.hpp"
#include "core/json_text.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "history.hpp"
#include "inventory.hpp"
#include "light.hpp"
#include "psram.hpp"
#include "slotset.hpp"
#include "web_internal.hpp"

namespace web::internal {
namespace {

const char *TAG = "web_inv";
constexpr size_t kMaxImport = 4 * 1024 * 1024;

// Collects text and sends it in chunks of about 4 KB.
class ChunkWriter {
public:
    explicit ChunkWriter(httpd_req_t *req) : req_(req) { buf_.reserve(4608); }
    bool add(const std::string &s)
    {
        buf_ += s;
        return buf_.size() < 4096 || flush();
    }
    bool flush()
    {
        if (buf_.empty()) return true;
        const bool ok = httpd_resp_send_chunk(req_, buf_.data(), buf_.size()) == ESP_OK;
        buf_.clear();
        return ok;
    }
    esp_err_t finish()
    {
        if (!flush()) return ESP_FAIL;
        return httpd_resp_send_chunk(req_, nullptr, 0);
    }
private:
    httpd_req_t *req_;
    std::string buf_;
};

std::string spool_json(const core::Spool &s)
{
    JsonDocument doc(json_alloc());
    core::to_json(s, doc.to<JsonObject>());
    std::string out;
    serializeJson(doc, out);
    return out;
}

// printer: what happened at the printer with the slot of this spool, nullptr = nothing to report.
esp_err_t send_spool(httpd_req_t *req, const core::Spool &s, const char *printer = nullptr)
{
    JsonDocument doc(json_alloc());
    core::to_json(s, doc.to<JsonObject>());
    if (printer != nullptr) doc["printer"] = printer;
    return send_json(req, doc);
}

esp_err_t send_result(httpd_req_t *req, core::Result r)
{
    switch (r) {
    case core::Result::NotFound: return send_error(req, "404 Not Found", "not_found");
    case core::Result::TagInUse: return send_error(req, "409 Conflict", "tag_in_use");
    case core::Result::Full: return send_error(req, "507 Insufficient Storage", "full");
    case core::Result::NameInUse: return send_error(req, "409 Conflict", "name_in_use");
    case core::Result::NoPlace: return send_error(req, "409 Conflict", "no_place");
    case core::Result::Group:
    case core::Result::HasSpools: return send_error(req, "409 Conflict", core::result_name(r));
    default: return send_error(req, "400 Bad Request", "invalid_value");
    }
}

esp_err_t send_parse_error(httpd_req_t *req, const core::ParseError &e)
{
    JsonDocument doc(json_alloc());
    doc["error"] = "invalid_field";
    doc["field"] = e.field;
    doc["reason"] = e.reason;
    httpd_resp_set_status(req, "400 Bad Request");
    return send_json(req, doc);
}

bool read_json(httpd_req_t *req, JsonDocument &doc, size_t max_len = 4096)
{
    std::string body;
    return read_body(req, body, max_len) && !deserializeJson(doc, body);
}

// A number in the query. false = present, but none.
bool query_number(const char *query, const char *key, bool &found, uint32_t &out)
{
    char text[16], *end = nullptr;
    const esp_err_t err = httpd_query_key_value(query, key, text, sizeof(text));
    found = err == ESP_OK;
    if (err == ESP_ERR_NOT_FOUND) return true;
    if (!found || !isdigit(static_cast<unsigned char>(text[0]))) return false;
    errno = 0;
    const unsigned long long v = strtoull(text, &end, 10);
    if (*end != '\0' || errno != 0 || v > UINT32_MAX) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

bool add_spools(ChunkWriter &w, const core::Inventory::List &list, bool &first)
{
    for (const core::Spool &s : list) {
        if (!w.add((first ? "" : ",") + spool_json(s))) return false;
        first = false;
    }
    return true;
}

esp_err_t get_spools(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    constexpr uint32_t kMaxLimit = 200, kBlock = 20;
    char query[80] = {};
    const esp_err_t q = httpd_req_get_url_query_str(req, query, sizeof(query));
    uint32_t offset = 0, limit = UINT32_MAX, since = 0;
    bool has_offset, has_limit, has_since;
    if ((q != ESP_OK && q != ESP_ERR_NOT_FOUND) || !query_number(query, "offset", has_offset, offset) || !query_number(query, "limit", has_limit, limit) ||
        !query_number(query, "since", has_since, since) || (has_limit && (limit < 1 || limit > kMaxLimit))) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    std::vector<uint32_t> removed;
    inv::Page p;
    const bool delta = has_since && inv::changes(since, p, removed);
    // Never a copy of the whole inventory: with many spools there is no room for it.
    if (!delta) p = inv::page(offset, std::min(limit, kBlock));
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    ChunkWriter w(req);
    std::string head = "{\"next_id\":" + std::to_string(p.next_id) + ",\"generation\":" + std::to_string(p.generation) + ",\"total\":" + std::to_string(p.total);
    if (delta) {
        head += ",\"since\":" + std::to_string(since) + ",\"removed\":[";
        for (size_t i = 0; i < removed.size(); i++) head += (i ? "," : "") + std::to_string(removed[i]);
        head += ']';
    }
    bool first = true;
    bool ok = w.add(head + ",\"spools\":[") && add_spools(w, p.spools, first);
    // The rest in blocks. If something changes meanwhile, the reader sees it from the generation: it is the one
    // of the first block, so /api/live shows a newer one.
    for (uint32_t sent = p.spools.size(); ok && !delta && !p.spools.empty() && sent < limit; sent += p.spools.size()) {
        const uint32_t last = p.spools.back().id;
        p = inv::page(offset + sent, std::min(limit - sent, kBlock), last);
        ok = add_spools(w, p.spools, first);
    }
    if (ok) ok = w.add("]}");
    return ok ? w.finish() : ESP_FAIL;
}

esp_err_t post_save(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const uint32_t id = in["id"] | 0u;

    core::Spool s;
    if (id != 0) {
        bool found = false;
        inv::read([&](const core::Inventory &i) {
            if (const core::Spool *cur = i.find(id)) {
                s = *cur;
                found = true;
            }
        });
        if (!found) return send_error(req, "404 Not Found", "not_found");
    }
    if (core::ParseError e = core::from_json(in.as<JsonObjectConst>(), s, false)) {
        return send_parse_error(req, e);
    }
    uint16_t slot;
    if (s.stock() && id != 0 && ams::slot_of(id, &slot)) return send_parse_error(req, {"count", "stock"});
    bool print_changed = false;
    if (id != 0) {
        inv::read([&](const core::Inventory &i) {
            const core::Spool *cur = i.find(id);
            print_changed = cur != nullptr && !core::same_print_setting(*cur, s);
        });
    }
    const core::Result r = id != 0 ? inv::update(s) : inv::add(s);
    if (r != core::Result::Ok) return send_result(req, r);
    // If the spool is in a slot, its values apply there right away (in a slot of a running print
    // only after it). Sync even without a change: this way saving makes up for what is missing.
    const char *printer = nullptr;
    if (id != 0 && ams::slot_of(id, &slot)) {
        const slotset::Result set = slotset::assigned(slot);
        if (print_changed || set == slotset::Result::Sent) printer = slotset::result_name(set);
    }
    return send_spool(req, s, printer);
}

esp_err_t post_delete(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const core::Result r = inv::remove(in["id"] | 0u);
    return r == core::Result::Ok ? send_ok(req) : send_result(req, r);
}

esp_err_t post_duplicate(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    core::Spool s;
    if (!inv::copy_of(in["id"] | 0u, s)) return send_error(req, "404 Not Found", "not_found");
    const core::Result r = inv::add(s);
    return r == core::Result::Ok ? send_spool(req, s) : send_result(req, r);
}

esp_err_t post_fill_empty(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    if (!read_json(req, doc)) return send_error(req, "400 Bad Request", "bad_request");
    const int n = inv::fill_empty(doc["id"] | 0u);
    doc.clear();
    doc["count"] = n;
    return send_json(req, doc);
}

esp_err_t post_split(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    core::Spool s;
    const core::Result r = inv::split(in["id"] | 0u, "", s);
    return r == core::Result::Ok ? send_spool(req, s) : send_result(req, r);
}

esp_err_t get_export(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    uint32_t next_id = 0;
    inv::read([&](const core::Inventory &i) { next_id = i.next_id(); });
    httpd_resp_set_type(req, "application/x-ndjson");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"spulwart-inventory.jsonl\"");
    ChunkWriter w(req);
    bool ok = w.add(core::snapshot_header(next_id) + "\n");
    for (const core::Location &l : inv::locations()) {
        if (!ok) break;
        ok = w.add(core::location_line(l) + "\n");
    }
    ok = ok && inv::each_spool([&](const core::Spool &s) { return w.add(core::spool_line(s) + "\n"); });
    return ok ? w.finish() : ESP_FAIL;
}

struct ImportError {
    int line;
    const char *field;
    const char *reason;
};

// Import: read the file line by line, first check and collect everything, then apply
// it in one step. With "replace" the file replaces the inventory; with "append"
// the spools are appended with new identifiers.
esp_err_t post_import(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    char query[32] = {};
    char mode[12] = {};
    httpd_req_get_url_query_str(req, query, sizeof(query));
    httpd_query_key_value(query, "mode", mode, sizeof(mode));
    const bool replace = strcmp(mode, "replace") == 0;
    if (!replace && strcmp(mode, "append") != 0) return send_error(req, "400 Bad Request", "mode");
    if (req->content_len == 0 || req->content_len > kMaxImport) {
        return send_error(req, "413 Payload Too Large", "size");
    }

    core::Inventory::List staged;   // emptied while the spools move on: never three lists at a time
    std::vector<core::Location, core::PsramAlloc<core::Location>> staged_locs;
    std::vector<ImportError> errors;
    int line_no = 0;
    bool header_ok = true;
    uint32_t file_next_id = 1;

    auto handle_line = [&](const std::string &line) {
        line_no++;
        if (line.find_first_not_of(" \r\t") == std::string::npos) return;
        JsonDocument doc(json_alloc());
        if (deserializeJson(doc, line)) {
            errors.push_back({line_no, "", "json"});
            return;
        }
        if (doc["format"].is<const char *>()) {
            header_ok = doc["format"] == "spulwart-inventory" && doc["v"] == 1;
            file_next_id = doc["next_id"] | 1u;
            return;
        }
        if (doc["loc"].is<JsonObjectConst>()) {
            core::Location l;
            if (core::ParseError e = core::from_json(doc["loc"].as<JsonObjectConst>(), l)) {
                errors.push_back({line_no, e.field, e.reason});
            } else if (staged_locs.size() < core::Inventory::kMaxLocations) {
                staged_locs.push_back(l);
            }
            return;
        }
        core::Spool s;
        if (core::ParseError e = core::from_json(doc.as<JsonObjectConst>(), s, false)) {
            errors.push_back({line_no, e.field, e.reason});
            return;
        }
        s.id = replace ? (doc["id"] | 0u) : 0;
        s.created = doc["created"] | static_cast<int64_t>(0);
        s.updated = doc["updated"] | static_cast<int64_t>(0);
        core::history_from_json(doc.as<JsonObjectConst>(), s);
        staged.push_back(s);
    };

    constexpr size_t kChunk = 2048;
    char *buf = static_cast<char *>(heap_caps_malloc(kChunk, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (buf == nullptr) return send_error(req, "500 Internal Server Error", "no_memory");
    std::string pending;
    size_t received = 0;
    int silent = 0;
    bool recv_ok = true;
    while (received < req->content_len) {
        const int n = httpd_req_recv(req, buf, std::min(kChunk, req->content_len - received));
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++silent < kMaxSilent) continue;
        if (n <= 0) {
            recv_ok = false;
            break;
        }
        silent = 0;
        received += n;
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                handle_line(pending);
                pending.clear();
            } else if (pending.size() < 4096) {
                pending += buf[i];
            }
        }
        if (staged.size() > core::Inventory::kMaxSpools) break;
    }
    free(buf);
    if (!recv_ok) return send_error(req, "400 Bad Request", "receive");
    if (!pending.empty()) handle_line(pending);
    if (!header_ok) return send_error(req, "400 Bad Request", "bad_file");

    const int64_t now = time(nullptr) > 1700000000 ? static_cast<int64_t>(time(nullptr)) : 0;
    size_t imported = 0;
    size_t skipped = errors.size();
    if (replace) {
        core::Inventory next;
        next.set_next_id(file_next_id);
        for (const core::Location &l : staged_locs) next.put_location_raw(l, "", 0);
        for (; !staged.empty(); staged.pop_front()) {
            core::Spool &s = staged.front();
            core::Result r;
            if (next.size() >= core::Inventory::kMaxSpools) {
                r = core::Result::Full;
            } else if (s.id != 0 && next.find(s.id) == nullptr && next.tags_free(s, 0)) {
                r = next.put_raw(s);
            } else {
                const int64_t created = s.created;
                r = next.add(s, created != 0 ? created : now);
            }
            if (r == core::Result::Ok) {
                imported++;
            } else {
                skipped++;
                if (errors.size() < 50) errors.push_back({0, "", core::result_name(r)});
            }
        }
        inv::replace_all(std::move(next));
    } else {
        // Append: create missing locations (existing ones stay as they are), then add
        // each spool individually so that the tag check and the log apply. A place that is
        // already occupied is dropped, the spool still goes to its location.
        for (core::Location &l : staged_locs) {
            bool exists = false;
            inv::read([&](const core::Inventory &i) { exists = i.find_location(l.name) != nullptr; });
            if (exists) continue;
            core::Result r = inv::put_location(l, "");
            if (r == core::Result::TagInUse) {
                l.tag[0] = '\0';
                r = inv::put_location(l, "");
            }
            if (r != core::Result::Ok && l.parent[0] != '\0') {   // the location above it does not fit here
                l.parent[0] = '\0';
                inv::put_location(l, "");
            }
        }
        for (; !staged.empty(); staged.pop_front()) {
            core::Spool &s = staged.front();
            core::Result r = inv::add(s, s.created);
            if (((r == core::Result::NoPlace || r == core::Result::Invalid) && s.place != 0) || r == core::Result::Group) {
                s.place = 0;
                if (r == core::Result::Group) s.location[0] = '\0';
                r = inv::add(s, s.created);
            }
            if (r == core::Result::Ok) {
                imported++;
            } else {
                skipped++;
                if (errors.size() < 50) errors.push_back({0, "", core::result_name(r)});
            }
        }
    }
    ESP_LOGI(TAG, "Import (%s): %u imported, %u skipped", replace ? "replace" : "append",
             static_cast<unsigned>(imported), static_cast<unsigned>(skipped));

    JsonDocument out(json_alloc());
    out["ok"] = true;
    out["imported"] = imported;
    out["skipped"] = skipped;
    JsonArray arr = out["errors"].to<JsonArray>();
    for (size_t i = 0; i < errors.size() && i < 20; i++) {
        JsonObject o = arr.add<JsonObject>();
        if (errors[i].line > 0) o["line"] = errors[i].line;
        o["field"] = errors[i].field;
        o["reason"] = errors[i].reason;
    }
    return send_json(req, out);
}

// ---------------------------------------------------------------- Storage locations

esp_err_t get_locations(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    JsonArray arr = doc["locations"].to<JsonArray>();
    inv::read([&](const core::Inventory &i) {
        for (const core::Location &l : i.locations()) {
            JsonObject o = arr.add<JsonObject>();
            core::to_json(l, o);
            o["count"] = i.count_at(l.name);
            o["free"] = i.free_places(l.name);
        }
    });
    doc["light"] = light::enabled();   // shelf light set up: buttons to show where
    return send_json(req, doc);
}

esp_err_t post_location_save(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const char *old_name = in["old"] | "";
    core::Location l;
    if (old_name[0] != '\0') {
        bool found = false;
        inv::read([&](const core::Inventory &i) {
            if (const core::Location *cur = i.find_location(old_name)) {
                l = *cur;
                found = true;
            }
        });
        if (!found) return send_error(req, "404 Not Found", "not_found");
    }
    if (core::ParseError e = core::from_json(in.as<JsonObjectConst>(), l)) return send_parse_error(req, e);
    const core::Result r = inv::put_location(l, old_name);
    if (r != core::Result::Ok) return send_result(req, r);
    JsonDocument out(json_alloc());
    core::to_json(l, out.to<JsonObject>());
    return send_json(req, out);
}

esp_err_t post_location_delete(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const core::Result r = inv::remove_location(in["name"] | "");
    return r == core::Result::Ok ? send_ok(req) : send_result(req, r);
}

esp_err_t post_location_order(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in, 8192) || !in["names"].is<JsonArrayConst>()) return send_error(req, "400 Bad Request", "bad_request");
    const core::Result r = inv::arrange_locations(in["names"].as<JsonArrayConst>(), in["parents"].as<JsonArrayConst>());
    return r == core::Result::Ok ? send_ok(req) : send_result(req, r);
}

esp_err_t post_store(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    JsonDocument in(json_alloc());
    if (!read_json(req, in)) return send_error(req, "400 Bad Request", "bad_request");
    const uint32_t id = in["id"] | 0u;
    const long place = in["place"] | 0L;
    if (place < 0 || place > core::kMaxPlaces) return send_error(req, "400 Bad Request", "invalid_value");
    char where[32] = {};
    strlcpy(where, in["location"] | "", sizeof(where));
    if (where[0] == '\0') {
        inv::read([&](const core::Inventory &i) {
            const core::Inventory::Suggestion sg = i.suggest(id);
            if (sg.loc != nullptr) strlcpy(where, sg.loc->name, sizeof(where));
        });
        if (where[0] == '\0') return send_error(req, "409 Conflict", "no_place");
    }
    core::Spool s;
    const core::Result r = inv::store(id, where, static_cast<uint16_t>(place), &s);
    if (r != core::Result::Ok) return send_result(req, r);
    ams::forget_spool(id);   // is in storage now, no longer in the AMS
    light::show_spool(id, light::Why::Store);
    return send_spool(req, s);
}

esp_err_t get_suggest(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char query[32] = {}, idv[12] = {};
    httpd_req_get_url_query_str(req, query, sizeof(query));
    httpd_query_key_value(query, "id", idv, sizeof(idv));
    const uint32_t id = static_cast<uint32_t>(strtoul(idv, nullptr, 10));
    JsonDocument doc(json_alloc());
    bool found = false;
    inv::read([&](const core::Inventory &i) {
        found = i.find(id) != nullptr;
        const core::Inventory::Suggestion sg = i.suggest(id);
        if (sg.loc != nullptr) {
            doc["location"] = core::text(sg.loc->name);
            doc["place"] = sg.place;
        } else {
            doc["location"] = nullptr;
        }
    });
    if (!found) return send_error(req, "404 Not Found", "not_found");
    return send_json(req, doc);
}

esp_err_t get_spool_history(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char query[32] = {};
    uint32_t id = 0;
    bool found = false;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK || !query_number(query, "id", found, id) || !found) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    static core::history::Book &book = keep<core::history::Book>();   // one request at a time
    if (!history::read(id, book)) return send_error(req, "404 Not Found", "not_found");
    JsonDocument doc(json_alloc());
    doc["id"] = id;
    JsonArray list = doc["entries"].to<JsonArray>();
    book.each([&](history::Entry &e) {
        JsonObject o = list.add<JsonObject>();
        core::history::to_json(e, o);
        if (e.slot == core::history::kNoValue) return false;
        const uint16_t slot = static_cast<uint16_t>(e.slot);
        char name[16];
        ams::slot_name(slot, name, sizeof(name));
        o["where"] = name;
        if (core::slot::external(slot)) return false;
        ams::unit_name(core::slot::unit_of(slot), name, sizeof(name));
        o["ams"] = name;
        return false;
    });
    return send_json(req, doc);
}

}  // namespace

void register_inventory(httpd_handle_t server)
{
    struct Route {
        const char *uri;
        httpd_method_t method;
        esp_err_t (*handler)(httpd_req_t *);
    };
    const Route routes[] = {
        {"/api/spools", HTTP_GET, get_spools},
        {"/api/spool/save", HTTP_POST, post_save},
        {"/api/spool/delete", HTTP_POST, post_delete},
        {"/api/spool/duplicate", HTTP_POST, post_duplicate},
        {"/api/spool/split", HTTP_POST, post_split},
        {"/api/spool/fill_empty", HTTP_POST, post_fill_empty},
        {"/api/spools/export", HTTP_GET, get_export},
        {"/api/spools/import", HTTP_POST, post_import},
        {"/api/locations", HTTP_GET, get_locations},
        {"/api/location/save", HTTP_POST, post_location_save},
        {"/api/location/delete", HTTP_POST, post_location_delete},
        {"/api/location/order", HTTP_POST, post_location_order},
        {"/api/spool/store", HTTP_POST, post_store},
        {"/api/spool/suggest", HTTP_GET, get_suggest},
        {"/api/spool/history", HTTP_GET, get_spool_history},
    };
    for (const Route &r : routes) {
        add_route(server, r.uri, r.method, r.handler);
    }
}

}  // namespace web::internal
