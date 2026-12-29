#include "web.hpp"
#include "updater.hpp"

#include "crash.hpp"
#include "diag.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <ArduinoJson.h>

#include "drying.hpp"
#include "json_alloc.hpp"
#include "core/access.hpp"
#include "core/extruder.hpp"
#include "core/health.hpp"
#include "core/json_text.hpp"
#include "ams.hpp"
#include "apikeys.hpp"
#include "breathe.hpp"
#include "backup.hpp"
#include "events.hpp"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "https.hpp"
#include "psram.hpp"
#include "i18n.hpp"
#include "net.hpp"
#include "nfc.hpp"
#include "ota.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "psa/crypto.h"
#include "safemode.hpp"
#include "settings.hpp"
#include "state.hpp"
#include "ui.hpp"
#include "inventory.hpp"
#include "lwip/sockets.h"
#include "web_internal.hpp"

// Web app (Svelte, one file, gzip), built from webapp/ by docker/run.sh.
extern const char index_html_start[] asm("_binary_index_html_gz_start");
extern const char index_html_end[] asm("_binary_index_html_gz_end");
extern const char licenses_start[] asm("_binary_licenses_txt_gz_start");
extern const char licenses_end[] asm("_binary_licenses_txt_gz_end");
extern const char icon_png_start[] asm("_binary_icon_png_start");
extern const char icon_png_end[] asm("_binary_icon_png_end");
extern const char inter_start[] asm("_binary_inter_woff2_start");
extern const char inter_end[] asm("_binary_inter_woff2_end");

namespace web {
namespace {

const char *TAG = "web";
constexpr int kMaxSessions = 8;
constexpr int64_t kSessionLifetimeS = 180LL * 24 * 3600;   // 180 days
constexpr size_t kMaxBody = 4096;

// Signed-in browsers. Only the SHA-256 of the session identifier is stored, in NVS,
// so that a sign-in survives restarts and updates. The identifier itself is
// only in the browser's cookie.
struct Session {
    uint8_t hash[32];
    uint32_t created;   // Unix time; 0 = the clock was not set yet at sign-in
};
static_assert(sizeof(Session) == 36, "session format in NVS");

// The HTTP server handles requests in a single task; no lock needed.
Session g_sessions[kMaxSessions] = {};

bool clock_set() { return time(nullptr) > 1700000000; }

bool session_used(const Session &s)
{
    for (uint8_t b : s.hash) {
        if (b != 0) return true;
    }
    return false;
}

void save_sessions()
{
    if (settings::store_sessions(g_sessions, sizeof(g_sessions)) != ESP_OK) {
        ESP_LOGW(TAG, "Sessions not saved");
    }
}

void clear_sessions()
{
    memset(g_sessions, 0, sizeof(g_sessions));
    save_sessions();
}

void token_hash(const char *token, uint8_t out[32])
{
    size_t n = 0;
    psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t *>(token), strlen(token), out, 32, &n);
}
core::access::LoginGuard g_login_guard;   // HTTP server task only
esp_timer_handle_t g_restart_timer = nullptr;

// ---------------------------------------------------------------- Helpers

void schedule_restart()
{
    if (g_restart_timer == nullptr) {
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { esp_restart(); };
        args.name = "restart";
        esp_timer_create(&args, &g_restart_timer);
    }
    esp_timer_stop(g_restart_timer);
    esp_timer_start_once(g_restart_timer, 1500 * 1000);
}

esp_err_t send_json(httpd_req_t *req, const JsonDocument &doc)
{
    std::string out;
    serializeJson(doc, out);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, out.data(), out.size());
}

esp_err_t send_error(httpd_req_t *req, const char *status, const char *code)
{
    JsonDocument doc(json_alloc());
    doc["error"] = code;
    httpd_resp_set_status(req, status);
    return send_json(req, doc);
}

esp_err_t send_ok(httpd_req_t *req)
{
    JsonDocument doc(json_alloc());
    doc["ok"] = true;
    return send_json(req, doc);
}

bool read_body(httpd_req_t *req, std::string &body, size_t max_len = kMaxBody)
{
    if (req->content_len > max_len) {
        return false;
    }
    body.resize(req->content_len);
    size_t got = 0;
    int silent = 0;
    while (got < req->content_len) {
        const int n = httpd_req_recv(req, body.data() + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++silent < internal::kMaxSilent) continue;
        if (n <= 0) return false;
        silent = 0;
        got += n;
    }
    return true;
}

// Protection against foreign pages that send forms to the device: foreign pages cannot
// set a custom header without permission. The same applies to
// "Authorization" (API key); whether the key is correct is checked by authorized().
bool same_origin_post(httpd_req_t *req)
{
    if (apikeys::present(req)) return true;
    char value[4] = {};
    return httpd_req_get_hdr_value_str(req, "X-Spulwart", value, sizeof(value)) == ESP_OK &&
           strcmp(value, "1") == 0;
}

Session *find_session(httpd_req_t *req)
{
    char token[40] = {};
    size_t len = sizeof(token);
    if (httpd_req_get_cookie_val(req, "sid", token, &len) != ESP_OK || strlen(token) != 32) {
        return nullptr;
    }
    uint8_t hash[32];
    token_hash(token, hash);
    const int64_t now = time(nullptr);
    for (Session &s : g_sessions) {
        if (!session_used(s)) continue;
        uint8_t diff = 0;
        for (int i = 0; i < 32; i++) diff |= s.hash[i] ^ hash[i];
        if (diff != 0) continue;
        if (clock_set() && s.created == 0) {   // signed in before the clock was set: it ages from now on
            s.created = static_cast<uint32_t>(now);
            save_sessions();
        }
        if (clock_set() && s.created != 0 && now - static_cast<int64_t>(s.created) > kSessionLifetimeS) {
            s = {};
            save_sessions();
            return nullptr;
        }
        return &s;
    }
    return nullptr;
}

// Without a password set, the device is in initial setup. Through its own access point (its password is
// on the display) it is open. In the home network, after Wi-Fi was entered over USB (improv.cpp), the
// setup asks for the code on the display, so that nobody else on the network can take the device over.
bool open_setup()
{
    return !settings::password_set() && state::read([](const state::Common &s) { return !s.net.sta_configured && !s.net.sta_connected; });
}

void make_setup_code()
{
    // Without characters that are easily confused (0/O, 1/l/I).
    static const char kAlphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    state::update([](state::Common &s) {
        for (size_t i = 0; i + 1 < sizeof(s.net.setup_code); i++) s.net.setup_code[i] = kAlphabet[esp_random() % (sizeof(kAlphabet) - 1)];
    });
}

bool setup_code_ok(const std::string &code)
{
    char want[sizeof(state::Net::setup_code)];
    state::read([&](const state::Common &s) { memcpy(want, s.net.setup_code, sizeof(want)); return 0; });
    if (want[0] == '\0' || code.size() != strlen(want)) return false;
    unsigned diff = 0;
    for (size_t i = 0; i < code.size(); i++) diff |= static_cast<unsigned char>(code[i]) ^ static_cast<unsigned char>(want[i]);
    return diff == 0;
}

// Web access without a password (explicitly turned on by the user). A password
// stays stored and applies again as soon as the setting is off.
std::atomic<bool> g_web_open{false};

bool authorized(httpd_req_t *req)
{
    if (apikeys::present(req)) return apikeys::check(req) == apikeys::Check::Ok;
    return open_setup() || g_web_open.load() || find_session(req) != nullptr;
}

std::atomic<bool> g_web_control{false};

bool may_control(httpd_req_t *req)
{
    if (apikeys::present(req)) return false;   // never with an API key
    return (g_web_open.load() && g_web_control.load()) || find_session(req) != nullptr;
}

esp_err_t deny(httpd_req_t *req)
{
    if (apikeys::present(req) && apikeys::check(req) == apikeys::Check::NotAllowed) return send_error(req, "403 Forbidden", "key_scope");
    return send_error(req, "401 Unauthorized", "unauthorized");
}

std::atomic<bool> g_secure{false};   // web UI runs over HTTPS

// ---------------------------------------------------------------- Pages

// Icon and data for "Add to Home Screen"; without sign-in, nothing secret.
esp_err_t get_icon(httpd_req_t *req)
{
    httpd_resp_set_type(req, "image/png");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, icon_png_start, icon_png_end - icon_png_start);
}

// Font of the web app for systems without Apple's; without sign-in, nothing secret. The address carries the
// version of the font, so a browser may keep the file: it is fetched once, not on every visit.
esp_err_t get_font(httpd_req_t *req)
{
    httpd_resp_set_type(req, "font/woff2");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=31536000, immutable");
    return httpd_resp_send(req, inter_start, inter_end - inter_start);
}

// License notices of the bundled third-party parts (THIRD-PARTY.txt); without sign-in, nothing secret.
esp_err_t get_licenses(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, licenses_start, licenses_end - licenses_start);
}

esp_err_t get_manifest(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/manifest+json");
    static const char kManifest[] =
        R"({"name":"Spulwart","short_name":"Spulwart","start_url":"/","display":"standalone",)"
        R"("background_color":"#101418","theme_color":"#1a2027",)"
        R"("icons":[{"src":"/icon.png","sizes":"192x192","type":"image/png"}]})";
    return httpd_resp_send(req, kManifest, sizeof(kManifest) - 1);
}

esp_err_t get_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}

esp_err_t get_session(httpd_req_t *req)
{
    JsonDocument doc(json_alloc());
    doc["password_set"] = settings::password_set();
    doc["open"] = g_web_open.load();
    doc["authorized"] = authorized(req);
    doc["control"] = may_control(req);
    doc["control_open"] = g_web_open.load() && g_web_control.load();   // also without sign-in
    doc["lang"] = i18n::code(i18n::lang());
    return send_json(req, doc);
}

// The sender of a request as a number: the same address gives the same number. Only for counting
// failed sign-ins per sender; the address itself is neither kept nor logged.
uint32_t sender(httpd_req_t *req)
{
    sockaddr_storage addr = {};
    socklen_t len = sizeof(addr);
    const int fd = httpd_req_to_sockfd(req);
    if (fd < 0 || getpeername(fd, reinterpret_cast<sockaddr *>(&addr), &len) != 0) return 0;
    const uint8_t *p = nullptr;
    size_t n = 0;
    if (addr.ss_family == AF_INET) {
        p = reinterpret_cast<const uint8_t *>(&reinterpret_cast<const sockaddr_in *>(&addr)->sin_addr);
        n = 4;
    }
#if LWIP_IPV6
    if (addr.ss_family == AF_INET6) {
        p = reinterpret_cast<const uint8_t *>(&reinterpret_cast<const sockaddr_in6 *>(&addr)->sin6_addr);
        n = 16;
    }
#endif
    uint32_t h = 2166136261u;   // FNV-1a
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return n > 0 ? h : 0;
}

// Check the password, with an increasing delay after failed attempts (per sender, core::access::LoginGuard).
// true = correct; otherwise the response has already been sent (wrong_status: 401 signs the web app out).
bool password_ok(httpd_req_t *req, const std::string &password, const char *wrong_status, esp_err_t &result)
{
    const int64_t now = esp_timer_get_time() / 1000;
    const uint32_t who = sender(req);
    if (g_login_guard.blocked(who, now)) {
        result = send_error(req, "429 Too Many Requests", "wait");
        return false;
    }
    if (settings::password_set() ? !settings::check_password(password) : !setup_code_ok(password)) {
        g_login_guard.failed(who, now);
        ESP_LOGW(TAG, "Login failed");
        events::add(events::Kind::LoginFailed);
        result = send_error(req, wrong_status, "wrong_password");
        return false;
    }
    g_login_guard.passed(who);
    return true;
}

// Job control with web access without a password: {"allow":true,"password":"..."} or {"allow":false}.
// Protects against accidents and curious clicks, not against intent: in open mode anyone
// on the network can also change the password or install a firmware.
esp_err_t post_control_access(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body, 512) || deserializeJson(in, body) || !in["allow"].is<bool>()) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    const bool allow = in["allow"];
    if (allow && find_session(req) == nullptr) {
        esp_err_t result = ESP_OK;
        if (!password_ok(req, in["password"] | "", "403 Forbidden", result)) return result;
    }
    settings::set_str(settings::kWebControl, allow ? "1" : "");
    g_web_control = allow;
    ESP_LOGW(TAG, "Controlling a print without login: %s", allow ? "allowed" : "blocked");
    return send_ok(req);
}

esp_err_t post_login(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body) || deserializeJson(in, body)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    esp_err_t result = ESP_OK;
    if (!password_ok(req, in["password"] | "", "401 Unauthorized", result)) return result;

    // Free entry, otherwise replace the oldest sign-in.
    Session *slot = &g_sessions[0];
    for (Session &s : g_sessions) {
        if (!session_used(s)) {
            slot = &s;
            break;
        }
        if (s.created < slot->created) slot = &s;
    }
    uint8_t raw[16];
    char token[33] = {};
    esp_fill_random(raw, sizeof(raw));
    for (int i = 0; i < 16; i++) {
        snprintf(token + i * 2, 3, "%02x", raw[i]);
    }
    token_hash(token, slot->hash);
    slot->created = clock_set() ? static_cast<uint32_t>(time(nullptr)) : 0;
    save_sessions();

    char cookie[120];
    snprintf(cookie, sizeof(cookie), "sid=%.32s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%lld%s", token,
             static_cast<long long>(kSessionLifetimeS), g_secure.load() ? "; Secure" : "");
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    return send_ok(req);
}

esp_err_t post_logout(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (Session *s = find_session(req)) {
        *s = {};
        save_sessions();
    }
    httpd_resp_set_hdr(req, "Set-Cookie", "sid=; Path=/; Max-Age=0");
    return send_ok(req);
}

const char *link_name(state::PrinterLink l)
{
    switch (l) {
    case state::PrinterLink::NotConfigured: return "not_configured";
    case state::PrinterLink::WaitingForNetwork: return "waiting_for_network";
    case state::PrinterLink::Connecting: return "connecting";
    case state::PrinterLink::Online: return "online";
    case state::PrinterLink::Offline: return "offline";
    case state::PrinterLink::AuthFailed: return "auth_failed";
    case state::PrinterLink::TrustMismatch: return "trust_mismatch";
    }
    return "unknown";
}

void put_tray(JsonObject o, const state::Tray &t, uint16_t slot)
{
    char name[16];
    ams::short_name(slot, name, sizeof(name));
    o["id"] = t.id;
    o["slot"] = slot;
    o["name"] = name;
    const uint32_t spool = ams::spool_in(slot);
    const bool unfed = !t.filled() && ams::unfed(slot);   // lies in an AMS HT, its filament is not in the feeder
    if (spool != 0) {
        o["spool_id"] = spool;
        inv::read([&](const core::Inventory &inv) {
            const core::Spool *s = inv.find(spool);
            if (s == nullptr) return;
            if (const int rest = s->remaining_g(); rest >= 0) {
                o["spool_g"] = rest;
                if (s->empty_est) o["spool_est"] = true;   // the empty weight is only estimated
            }
            if (s->label_g > 0) o["spool_full"] = s->label_g;
            if (s->color_name[0] != '\0') o["spool_color"] = core::text(s->color_name);
            if (!unfed) return;
            // The printer knows nothing about it: material and color of the spool instead.
            o["material"] = core::text(s->material);
            if (s->color_count > 0) {
                char color[8];
                snprintf(color, sizeof(color), "#%06lx", static_cast<unsigned long>(s->colors[0] & 0xFFFFFF));
                o["color"] = core::text(color);
            }
        });
    }
    if (unfed) o["unfed"] = true;
    o["loaded"] = t.loaded;
    if (t.present >= 0) o["present"] = t.present == 1;   // inserted, even if the printer does not know the spool
    if (t.loaded) {
        char color[8];
        snprintf(color, sizeof(color), "#%06lx", static_cast<unsigned long>(t.rgb & 0xFFFFFF));
        o["material"] = t.material;
        o["color"] = color;
        if (t.remain_pct >= 0) o["remain_pct"] = t.remain_pct;
    }
}

// Type and drying of an AMS. Proposal and limit only if it can dry.
void put_drying(JsonObject unit, int printer, const state::Unit &u)
{
    unit["kind"] = core::dry::kind_name(u.kind);
    if (!drying::shown(u)) return;
    JsonObject o = unit["dry"].to<JsonObject>();
    const drying::Load load(printer, u);
    const core::dry::Plan plan = drying::plan(u, load);
    if (plan.max_temp > 0) {
        o["temp"] = plan.temp;
        o["hours"] = plan.hours;
        o["min_temp"] = core::dry::kMinTemp;
        o["max_temp"] = plan.max_temp;
        for (int i = 0; i < u.tray_count; i++) {
            if (u.trays[i].id != plan.limit_tray) continue;
            char where[16];
            ams::short_name(ams::key(printer, u.id, plan.limit_tray), where, sizeof(where));
            o["limit_slot"] = where;
            o["limit_material"] = core::text(load.material(plan.limit_tray));
        }
    }
    if (u.dry_min > 0) {
        o["left_min"] = u.dry_min;
        if (u.dry_temp > 0) o["set_temp"] = u.dry_temp;
        if (u.dry_hours > 0) o["set_hours"] = u.dry_hours;
    } else if (const core::dry::Why w = core::dry::why(u.dry_reasons); w != core::dry::Why::None) {
        o["why"] = core::dry::why_name(w);
    }
    if (u.dry_reasons != 0) o["reasons"] = u.dry_reasons;   // bit set, for diagnostics
}

esp_err_t get_status(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const int printer = internal::printer_arg(req);
    if (printer < 0) return send_error(req, "404 Not Found", "no_printer");
    static state::Snapshot &s = keep<state::Snapshot>();   // 4 KB; the server's task answers one request at a time
    state::get(s, printer);
    JsonDocument doc(json_alloc());

    JsonObject dev = doc["device"].to<JsonObject>();
    dev["version"] = esp_app_get_description()->version;
    dev["idf"] = esp_app_get_description()->idf_ver;
    dev["uptime_s"] = esp_timer_get_time() / 1000000;
    dev["heap_internal"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    dev["heap_internal_min"] = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    dev["heap_psram"] = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    dev["partition"] = esp_ota_get_running_partition()->label;
    dev["own_layout"] = own_layout();
    ota::Slot slots[2];
    const int places = ota::slots(slots);
    JsonArray list = dev["slots"].to<JsonArray>();
    for (int i = 0; i < places; i++) {
        JsonObject o = list.add<JsonObject>();
        o["label"] = core::text(slots[i].label);
        o["version"] = core::text(slots[i].version);
        o["state"] = ota::slot_state_name(slots[i].state);
    }

    JsonObject net = doc["net"].to<JsonObject>();
    if (!apikeys::present(req)) {   // other programs don't need this
        net["ssid"] = s.net.ssid;
        net["ip"] = s.net.ip;
    }
    net["rssi"] = s.net.rssi;
    if (s.net.channel > 0) net["channel"] = s.net.channel;
    net["hostname"] = s.net.hostname;
    net["ap_active"] = s.net.ap_active;
    net["time_synced"] = s.net.time_synced;
    if (s.net.time_synced) {
        char buf[32];
        const time_t now = time(nullptr);
        struct tm tm_local;
        localtime_r(&now, &tm_local);
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_local);
        net["time"] = buf;
    }

    internal::put_printers(doc["printers"].to<JsonArray>());

    JsonObject pr = doc["printer"].to<JsonObject>();
    pr["id"] = printer;
    pr["link"] = link_name(s.printer.link);
    pr["name"] = s.printer.name;
    pr["job_state"] = s.printer.job_state;
    pr["job_name"] = s.printer.job_name;
    pr["percent"] = s.printer.percent;
    pr["remaining_min"] = s.printer.remaining_min;
    if (s.printer.finish_at > 0) {   // estimated end, local time of the device
        char buf[24];
        const time_t end = static_cast<time_t>(s.printer.finish_at);
        struct tm tm_local;
        localtime_r(&end, &tm_local);
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm_local);
        pr["finish"] = core::text(buf);
    }
    pr["layer"] = s.printer.layer;
    pr["total_layers"] = s.printer.total_layers;
    pr["reports"] = s.printer.reports;
    pr["connects"] = s.printer.connects;
    pr["disconnects"] = s.printer.disconnects;
    pr["heartbeat_acks"] = s.printer.heartbeat_acks;
    pr["last_error"] = s.printer.last_error;
    pr["signing"] = s.printer.can_write;
    pr["sign_need"] = core::signing::name(s.printer.sign_need);   // "open": Developer Mode, no certificate needed
    if (plug::info(s.index).configured) {
        internal::put_plug(pr["plug"].to<JsonObject>(), s.index);
        pr["plug"]["control"] = may_control(req);
    }
    if (const std::vector<int> units = plug::units(s.index); !units.empty()) {   // AMS with a plug of their own
        JsonArray list = pr["ht_plugs"].to<JsonArray>();
        for (const int unit : units) {
            if (plug::info(s.index, unit).unit != unit) continue;   // shares the plug of another one
            JsonObject o = list.add<JsonObject>();
            internal::put_plug(o, s.index, unit);
            JsonArray on_it = o["units"].to<JsonArray>();
            for (const int u : plug::sharing(s.index, unit)) on_it.add(u);
            o["control"] = may_control(req);
        }
    }
    if (const int c = plug::view_of(s.printer).nozzle_c; c >= 0) pr["nozzle_c"] = c;   // the hottest one
    // "targets" has the same keys, but only for what is heating.
    JsonObject temps = pr["temps"].to<JsonObject>();
    const auto temp = [&](const char *key, int c, int target) {
        if (c < 0) return;
        temps[key] = c;
        if (target > 0) pr["targets"][key] = target;
    };
    if (s.printer.ext_count > 1) {
        for (int i = 0; i < s.printer.ext_count; i++) {
            const uint8_t id = s.printer.ext[i].id;
            if (id > core::extruder::kLeft) continue;
            temp(id == core::extruder::kRight ? "nozzle_right" : "nozzle_left", s.printer.ext_temp[i], s.printer.ext_target[i]);
        }
    } else {
        const bool reported = s.printer.ext_count == 1 && s.printer.ext_temp[0] >= 0;
        temp("nozzle", plug::view_of(s.printer).nozzle_c, reported ? s.printer.ext_target[0] : s.printer.nozzle_target);
    }
    temp("bed", s.printer.bed_c, s.printer.bed_target);
    temp("chamber", s.printer.chamber_c, s.printer.chamber_target);
    pr["control"] = !s.printer.can_write ? "no_signing" : (may_control(req) ? "ok" : "locked");
    if (s.printer.cmd_seq > 0) {
        pr["cmd_seq"] = s.printer.cmd_seq;
        pr["last_cmd"] = s.printer.last_cmd;
        pr["last_cmd_result"] = s.printer.last_cmd_result;
    }
    if (s.printer.last_report_us > 0) {
        pr["last_report_age_s"] = (esp_timer_get_time() - s.printer.last_report_us) / 1000000;
    }
    // Printer messages (HMS); description through the link to the manufacturer's wiki (H2 series).
    JsonArray hms = pr["hms"].to<JsonArray>();
    for (int i = 0; i < s.printer.hms_count; i++) {
        const core::hms::Entry &e = s.printer.hms[i];
        char code[20], url[96];
        core::hms::format(e, code, sizeof(code));
        core::hms::wiki_url(e, i18n::code(i18n::lang()), url, sizeof(url));
        JsonObject o = hms.add<JsonObject>();
        o["code"] = code;   // buffer on the stack: ArduinoJson copies it (not const)
        o["level"] = core::hms::level_name(core::hms::level(e.code));
        o["url"] = url;
        int unit, tray;
        if (core::hms::ams_place(e, &unit, &tray)) {
            char where[16];
            if (tray >= 0) {
                ams::short_name(ams::key(printer, unit, tray), where, sizeof(where));
            } else {
                ams::unit_name(unit, where, sizeof(where));
            }
            o["where"] = where;
        }
    }
    if (s.printer.hms_count > 0) {
        const std::string raw = printer::hms_raw(printer);
        pr["hms_raw"] = raw;   // std::string: is copied
    }
    if (s.printer.print_error != 0) {
        char err[12];
        core::hms::format_error(s.printer.print_error, err, sizeof(err));
        pr["print_error"] = err;
    }
    if (s.printer.active_slot != 0xFFFF) {
        char where[16];
        ams::short_name(s.printer.active_slot, where, sizeof(where));
        pr["active_slot"] = s.printer.active_slot;
        pr["active"] = where;
    }
    // Two nozzles: the slot each one has loaded.
    for (int e = 0; e < state::kMaxExtruders; e++) {
        if (s.printer.nozzle_slot[e] == 0xFFFF) continue;
        pr["loaded"][e == core::extruder::kRight ? "right" : "left"] = s.printer.nozzle_slot[e];
    }
    // Spools that will not last for the running print.
    if (s.printer.short_count > 0) {
        JsonArray list = pr["short"].to<JsonArray>();
        for (int i = 0; i < s.printer.short_count; i++) {
            const core::enough::Short &x = s.printer.shorts[i];
            char where[16];
            ams::short_name(x.slot, where, sizeof(where));
            JsonObject o = list.add<JsonObject>();
            o["spool"] = x.spool;
            o["slot"] = x.slot;
            o["where"] = where;
            o["missing_g"] = x.missing_g;
            o["reserve_g"] = x.reserve_g;   // on other spools of the same filament in the AMS
            o["refill"] = x.refill_helps();
        }
    }
    // Raw values for the active slot (diagnostics).
    JsonObject ex = pr["extruder_raw"].to<JsonObject>();
    ex["tray_now"] = s.printer.tray_now;
    ex["state"] = s.printer.ext_state;
    JsonArray exi = ex["info"].to<JsonArray>();
    for (int i = 0; i < s.printer.ext_count; i++) {
        JsonObject o = exi.add<JsonObject>();
        o["id"] = s.printer.ext[i].id;
        o["snow"] = s.printer.ext[i].snow;
        o["info"] = s.printer.ext[i].info;
    }
    JsonArray units = pr["units"].to<JsonArray>();
    for (int i = 0; i < s.printer.unit_count; i++) {
        const state::Unit &u = s.printer.units[i];
        JsonObject o = units.add<JsonObject>();
        o["id"] = u.id;
        if (u.humidity_pct >= 0) o["humidity_pct"] = u.humidity_pct;
        if (u.humidity_level >= 0) o["humidity_level"] = u.humidity_level;
        if (!std::isnan(u.temp_c)) o["temp_c"] = u.temp_c;
        put_drying(o, printer, u);
        JsonArray trays = o["trays"].to<JsonArray>();
        for (int t = 0; t < u.tray_count; t++) {
            put_tray(trays.add<JsonObject>(), u.trays[t], ams::key(printer, u.id, u.trays[t].id));
        }
    }
    internal::put_autodry(pr, printer);
    JsonArray ext = pr["external"].to<JsonArray>();
    for (int i = 0; i < s.printer.external_shown(); i++) {
        put_tray(ext.add<JsonObject>(), s.printer.external[i], ams::key(printer, ams::kExternalUnit, i));
    }

    const backup::SdInfo sd = backup::sd_info();
    JsonObject sdo = doc["sd"].to<JsonObject>();
    sdo["mounted"] = sd.mounted;
    sdo["backup_present"] = sd.backup_present;
    sdo["pending"] = sd.pending;
    sdo["last_failed"] = sd.last_failed;
    if (sd.last_write_age_s >= 0) sdo["last_write_age_s"] = sd.last_write_age_s;
    sdo["restored_at_boot"] = backup::restored_at_boot();

    const inv::Info ii = inv::info();
    JsonObject invo = doc["inventory"].to<JsonObject>();
    invo["mounted"] = ii.mounted;
    invo["spools"] = ii.spools;
    invo["bad_lines"] = ii.bad_lines;
    invo["fs_used"] = ii.fs_used;
    invo["fs_total"] = ii.fs_total;
    invo["weigh"] = inv::weigh_count();

    JsonObject nfco = doc["nfc"].to<JsonObject>();
    nfco["reader"] = s.nfc.reader == state::NfcReader::Ready      ? "ready"
                     : s.nfc.reader == state::NfcReader::NotFound ? "not_found"
                                                                  : "starting";
    nfco["firmware"] = s.nfc.firmware;
    nfco["scans"] = s.nfc.scans;

    JsonObject scale = doc["scale"].to<JsonObject>();
    scale["connected"] = s.scale.connected;
    scale["calibrated"] = s.scale.calibrated;
    if (s.scale.connected) {
        scale["raw"] = s.scale.raw;
        if (s.scale.calibrated) {
            scale["grams"] = static_cast<int32_t>(s.scale.grams >= 0 ? s.scale.grams + 0.5f : s.scale.grams - 0.5f);
            scale["stable"] = s.scale.stable;
        }
    }
    // What is wrong with the reader or the scale, like on the display.
    using core::health::Finding;
    if (const Finding f = core::health::find(s.nfc.reader == state::NfcReader::NotFound, s.scale.connected, s.scale.calibrated,
                                             static_cast<Finding>(s.scale.finding)); f != Finding::None) {
        doc["finding"] = core::health::name(f);
    }
    return send_json(req, doc);
}

esp_err_t get_config(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["wifi_ssid"] = settings::get_str(settings::kWifiSsid);
    doc["wifi_pass_set"] = !settings::get_str(settings::kWifiPass).empty();
    doc["hostname"] = settings::get_str(settings::kHostname, settings::kDefaultHostname);
    doc["timezone"] = settings::get_str(settings::kTimezone, settings::kDefaultTimezone);
    doc["timezone_name"] = settings::get_str(settings::kTimezoneName);
    doc["lang"] = i18n::code(i18n::lang());
    doc["printer_name"] = settings::get_str(settings::kPrinterName);
    doc["printer_host"] = settings::get_str(settings::kPrinterHost);
    doc["printer_serial"] = settings::get_str(settings::kPrinterSerial);
    doc["printer_code_set"] = !settings::get_str(settings::kPrinterCode).empty();
    doc["printer_pin"] = printer::pinned_fingerprint(0);
    doc["slicer_set"] = !settings::get_str(settings::kSlicerCert).empty() &&
                        !settings::get_str(settings::kSlicerKey).empty();
    doc["slicer_crl_set"] = !settings::get_str(settings::kSlicerCrl).empty();
    doc["bambu_key_set"] = nfc::bambu_key_set();
    doc["web_open"] = g_web_open.load();
    doc["screen_off"] = ui::screen_off();
    doc["brightness"] = ui::brightness();
    doc["rotated"] = ui::rotated();
    doc["ask_second"] = ui::ask_second();
    doc["ask_place"] = ui::ask_place();
    doc["reuse_numbers"] = inv::reuse_numbers();
    return send_json(req, doc);
}

bool valid_hostname(const std::string &h)
{
    if (h.empty() || h.size() > 32 || h.front() == '-' || h.back() == '-') return false;
    for (char c : h) {
        if (!(islower(static_cast<unsigned char>(c)) || isdigit(static_cast<unsigned char>(c)) || c == '-')) {
            return false;
        }
    }
    return true;
}

bool printable(const std::string &v, size_t max_len)
{
    if (v.size() > max_len) return false;
    for (char c : v) {
        if (static_cast<unsigned char>(c) < 0x20) return false;
    }
    return true;
}

// More than just the language (which the web app sends when it is switched)?
bool more_than_lang(const JsonDocument &in) { return in.size() > (in["lang"].isNull() ? 0u : 1u); }

esp_err_t post_config(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body) || deserializeJson(in, body)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    body.assign(body.size(), '\0');   // don't keep plain text secrets longer than necessary

    const bool first_setup = !settings::password_set();
    const std::string new_password = in["web_password"] | "";
    if (first_setup && new_password.empty()) {
        return send_error(req, "400 Bad Request", "password_required");
    }
    if (!new_password.empty() && (new_password.size() < 8 || new_password.size() > 64)) {
        return send_error(req, "400 Bad Request", "password_length");
    }
    const bool has_open = in["web_open"].is<bool>();
    const bool want_open = has_open && in["web_open"].as<bool>();
    const bool has_screen_off = !in["screen_off"].isNull();
    const uint32_t screen_off = in["screen_off"] | UINT32_MAX;
    const bool has_brightness = !in["brightness"].isNull();
    const int brightness = in["brightness"] | -1;

    // Check everything first, then save.
    auto str = [&](const char *key) -> const char * { return in[key].is<const char *>() ? in[key].as<const char *>() : nullptr; };
    const char *ssid = str("wifi_ssid");
    const char *wpass = str("wifi_pass");
    const char *host = str("hostname");
    const char *tz = str("timezone");
    const char *tz_name = str("timezone_name");
    const char *lang = str("lang");
    const char *pname = str("printer_name");
    const char *phost = str("printer_host");
    const char *pserial = str("printer_serial");
    const char *pcode = str("printer_code");

    if ((ssid && !printable(ssid, 32)) || (wpass && *wpass && (strlen(wpass) < 8 || !printable(wpass, 63))) ||
        (host && !valid_hostname(host)) || (tz && !printable(tz, 63)) ||
        (tz_name && !printable(tz_name, 47)) ||
        (lang && strcmp(lang, "de") != 0 && strcmp(lang, "en") != 0) || (pname && !printable(pname, 31)) ||
        (phost && !printable(phost, 63)) || (pserial && !printable(pserial, 31)) ||
        (pcode && !printable(pcode, 31)) || (has_screen_off && !ui::valid_screen_off(screen_off)) ||
        (has_brightness && !ui::valid_brightness(brightness))) {
        return send_error(req, "400 Bad Request", "invalid_value");
    }

    // What could not be stored is reported at the end; a response "saved" for something that is gone
    // after the next start helps nobody.
    bool stored = true;
    const auto put = [&stored](const char *key, const std::string &value) {
        stored = settings::set_str(key, value) == ESP_OK && stored;
    };
    if (!new_password.empty()) {
        if (settings::set_password(new_password) != ESP_OK) return send_error(req, "500 Internal Server Error", "storage");
        clear_sessions();   // end all sessions
        state::update([](state::Common &s) { s.net.setup_code[0] = '\0'; });
    }
    // Can only be turned off after a password has been set (never open during initial setup).
    if (has_open && want_open != g_web_open.load() && settings::password_set()) {
        put(settings::kWebOpen, want_open ? "1" : "");
        g_web_open = want_open;
        put(settings::kWebControl, "");   // must be allowed anew each time
        g_web_control = false;
        ESP_LOGW(TAG, "Web access %s", want_open ? "WITHOUT a password" : "with a password again");
    }

    bool restart = false;
    bool printer_changed = false;
    if (ssid && settings::get_str(settings::kWifiSsid) != ssid) {
        put(settings::kWifiSsid, ssid);
        restart = true;
    }
    if (wpass && *wpass) {
        put(settings::kWifiPass, wpass);
        restart = true;
    }
    if (host && settings::get_str(settings::kHostname, settings::kDefaultHostname) != host) {
        put(settings::kHostname, host);
        restart = true;
    }
    if (tz) {
        put(settings::kTimezone, tz);
        put(settings::kTimezoneName, tz_name ? tz_name : "");   // the city belongs to the rule
        setenv("TZ", tz, 1);
        tzset();
    }
    if (has_screen_off) stored = ui::set_screen_off(screen_off) && stored;
    if (has_brightness) stored = ui::set_brightness(brightness) && stored;
    if (in["rotated"].is<bool>()) stored = ui::set_rotated(in["rotated"].as<bool>()) && stored;   // false: display busy
    if (in["ask_second"].is<bool>()) stored = ui::set_ask_second(in["ask_second"].as<bool>()) && stored;
    if (in["ask_place"].is<bool>()) stored = ui::set_ask_place(in["ask_place"].as<bool>()) && stored;
    if (in["reuse_numbers"].is<bool>()) stored = inv::set_reuse_numbers(in["reuse_numbers"].as<bool>()) && stored;
    if (lang) {
        put(settings::kLanguage, lang);
        i18n::set_lang(i18n::parse(lang));
        state::update([&](state::Common &s) { strlcpy(s.lang, lang, sizeof(s.lang)); });
    }
    if (pname && settings::get_str(settings::kPrinterName) != pname) {
        put(settings::kPrinterName, pname);
        printer_changed = true;
    }
    const bool endpoint_changed = (phost && settings::get_str(settings::kPrinterHost) != phost) ||
                                  (pserial && settings::get_str(settings::kPrinterSerial) != pserial);
    // A different serial number is a different printer: nothing dries by itself on it (see web_printers.cpp).
    if (const std::string old = settings::get_str(settings::kPrinterSerial); pserial && !old.empty() && old != pserial) {
        for (const char *key : {settings::kDryAuto, settings::kDryGoals, settings::kDryPlan}) settings::erase(key);
    }
    if (phost) put(settings::kPrinterHost, phost);
    if (pserial) put(settings::kPrinterSerial, pserial);
    if (pcode && *pcode) {
        put(settings::kPrinterCode, pcode);
        printer_changed = true;
    }
    if (endpoint_changed) {
        settings::erase(settings::kPrinterPin);   // different printer: learn its certificate again
        printer_changed = true;
    }
    if (more_than_lang(in)) events::add(events::Kind::Settings);
    if (printer_changed && !restart) {
        printer::reload(0);
    }
    if (restart) {
        schedule_restart();
    }
    if (!stored) return send_error(req, "500 Internal Server Error", "storage");

    JsonDocument out(json_alloc());
    out["ok"] = true;
    out["restart"] = restart;
    out["logged_out"] = !new_password.empty() && !first_setup;
    return send_json(req, out);
}

esp_err_t post_trust_reset(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    const int printer = internal::printer_arg(req);
    if (printer < 0) return send_error(req, "404 Not Found", "no_printer");
    printer::reset_trust(printer);
    return send_ok(req);
}

esp_err_t post_reboot(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (ota::busy()) return send_error(req, "409 Conflict", "update_running");
    schedule_restart();
    return send_ok(req);
}

esp_err_t post_wifi_reconnect(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (ota::busy()) return send_error(req, "409 Conflict", "update_running");
    net::reconnect();
    return send_ok(req);
}

bool valid_passphrase(const std::string &p) { return p.size() >= 8 && p.size() <= 128; }

// Export: settings as a file, encrypted with a password chosen by the user.
esp_err_t post_backup_export(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!settings::password_set()) return send_error(req, "409 Conflict", "password_required");
    std::string body;
    JsonDocument in(json_alloc());
    if (!read_body(req, body) || deserializeJson(in, body)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    body.assign(body.size(), '\0');
    std::string passphrase = in["passphrase"] | "";
    if (!valid_passphrase(passphrase)) return send_error(req, "400 Bad Request", "passphrase_length");
    std::string file;
    const esp_err_t err = backup::export_file(passphrase, file);
    passphrase.assign(passphrase.size(), '\0');
    if (err != ESP_OK) return send_error(req, "500 Internal Server Error", "export_failed");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"spulwart-settings.json\"");
    return httpd_resp_send(req, file.data(), file.size());
}

// Import: file plus password; replaces all settings and restarts.
// Also allowed during initial setup (the device is open then anyway).
esp_err_t post_backup_import(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    std::string body;
    JsonDocument in(json_alloc());
    // The file travels as a JSON string: a little larger than the file itself.
    if (!read_body(req, body, backup::kMaxFile + 2048) || deserializeJson(in, body)) {
        return send_error(req, "400 Bad Request", "bad_request");
    }
    body.assign(body.size(), '\0');
    std::string passphrase = in["passphrase"] | "";
    const std::string file = in["file"] | "";
    if (!valid_passphrase(passphrase)) return send_error(req, "400 Bad Request", "passphrase_length");
    const backup::ImportResult r = backup::import_file(file, passphrase);
    passphrase.assign(passphrase.size(), '\0');
    switch (r) {
    case backup::ImportResult::Ok: break;
    case backup::ImportResult::BadFile: return send_error(req, "400 Bad Request", "bad_file");
    case backup::ImportResult::WrongPassphrase: return send_error(req, "400 Bad Request", "wrong_passphrase");
    case backup::ImportResult::Failed: return send_error(req, "500 Internal Server Error", "import_failed");
    }
    clear_sessions();
    schedule_restart();
    return send_ok(req);
}

#if CONFIG_SPULWART_DIAG
// Diagnostics: boot marks, drops of the memory low-water mark, last update.
esp_err_t get_diag(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["uptime_ms"] = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    JsonObject heap = doc["heap"].to<JsonObject>();
    heap["free"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    heap["min"] = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    heap["largest"] = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (static crash::Info c; crash::last(c)) {
        JsonObject o = doc["crash"].to<JsonObject>();
        o["reason"] = c.reason;
        o["version"] = c.version;
        o["uptime_ms"] = c.uptime_ms;
        o["core"] = c.core;
        for (const auto &t : c.task) o["tasks"].add(t);
        for (uint32_t i = 0; i < c.count; i++) o["pc"].add(c.pc[i]);
    }
    {
        EXT_RAM_BSS_ATTR static diag::Mark m[diag::kMaxMarks];   // httpd serves one request after the other
        const size_t n = diag::marks(m, diag::kMaxMarks);
        JsonArray a = doc["marks"].to<JsonArray>();
        for (size_t i = 0; i < n; i++) {
            JsonObject o = a.add<JsonObject>();
            o["t"] = m[i].t_ms;
            o["name"] = m[i].name;
            o["free"] = m[i].free;
            o["min"] = m[i].min;
        }
    }
    {
        EXT_RAM_BSS_ATTR static diag::Drop d[diag::kMaxDrops];
        const size_t n = diag::drops(d, diag::kMaxDrops);
        JsonArray a = doc["drops"].to<JsonArray>();
        for (size_t i = 0; i < n; i++) {
            JsonObject o = a.add<JsonObject>();
            o["t"] = d[i].t_ms;
            o["min"] = d[i].min;
            o["largest"] = d[i].largest;
        }
    }
    {
        EXT_RAM_BSS_ATTR static diag::Gap g[diag::kMaxGaps];
        uint32_t longest[2] = {};
        const size_t n = diag::gaps(g, diag::kMaxGaps, longest);
        JsonObject o = doc["idle"].to<JsonObject>();
        for (const uint32_t ms : longest) o["longest_ms"].add(ms);
        JsonArray a = o["gaps"].to<JsonArray>();
        for (size_t i = 0; i < n; i++) {
            JsonObject x = a.add<JsonObject>();
            x["t"] = g[i].t_ms;
            x["ms"] = g[i].ms;
            x["core"] = g[i].core;
        }
    }
    {
        const ui::Scrolling s = ui::scrolling();
        JsonObject o = doc["scrolling"].to<JsonObject>();
        o["pictures"] = s.pictures;
        o["avg_us"] = s.avg_us;
        o["max_us"] = s.max_us;
    }
    {
        EXT_RAM_BSS_ATTR static diag::Load l[diag::kMaxTasks];
        uint32_t window_ms = 0;
        const size_t n = diag::load(l, diag::kMaxTasks, window_ms);
        JsonObject load = doc["load"].to<JsonObject>();
        load["window_ms"] = window_ms;
        JsonArray a = load["tasks"].to<JsonArray>();
        for (size_t i = 0; i < n; i++) {
            JsonObject o = a.add<JsonObject>();
            o["name"] = l[i].name;
            o["pct"] = l[i].pct_x10 / 10.0;
            o["stack_free"] = l[i].stack_free;
        }
    }
    diag::Ota ota;
    if (diag::last_ota(ota)) {
        JsonObject o = doc["last_ota"].to<JsonObject>();
        o["version"] = ota.version;
        o["result"] = ota.result;
        o["bytes"] = ota.bytes;
        o["erase_ms"] = ota.erase_ms;
        o["recv_ms"] = ota.recv_ms;
        o["write_ms"] = ota.write_ms;
        o["verify_ms"] = ota.verify_ms;
        o["total_ms"] = ota.total_ms;
        if (ota.stack_free != 0) o["stack_free"] = ota.stack_free;
    }
    return send_json(req, doc);
}
#endif  // CONFIG_SPULWART_DIAG

// Receives the image and responds. false = connection lost.
bool receive_image(httpd_req_t *req)
{
    constexpr size_t kChunk = 4096;
    char *buf = static_cast<char *>(heap_caps_malloc(kChunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (buf == nullptr) {
        send_error(req, "500 Internal Server Error", "no_memory");
        return false;
    }
    ota::Writer w;
    const size_t total = req->content_len;
    const char *status = "400 Bad Request";
    const char *failure = w.open(total);
    if (failure != nullptr) status = strcmp(failure, "size") == 0 ? "413 Payload Too Large" : "409 Conflict";
    int64_t recv_us = 0;
    size_t got = 0;
    bool lost = false;
    while (got < total && !lost) {
        // Full blocks: the first one must contain the whole header of the image.
        const size_t want = std::min(kChunk, total - got);
        size_t fill = 0;
        int silent = 0;
        const int64_t t0 = esp_timer_get_time();
        while (fill < want && !lost) {
            const int n = httpd_req_recv(req, buf + fill, want - fill);
            if (n > 0) {
                fill += static_cast<size_t>(n);
                silent = 0;
            } else if (n != HTTPD_SOCK_ERR_TIMEOUT || ++silent >= internal::kMaxSilent) {
                lost = true;
            }
        }
        recv_us += esp_timer_get_time() - t0;
        w.recv_ms = static_cast<uint32_t>(recv_us / 1000);
        got += fill;
        if (failure != nullptr) continue;   // only drain the rest, otherwise the browser does not see the response
        failure = lost ? "receive" : w.write(buf, fill);
        if (failure != nullptr) w.close(failure);   // releases the display and the partition right away
    }
    heap_caps_free(buf);
    if (lost) return false;
    if (failure == nullptr) {
        failure = w.finish();
        w.close(failure);
    }
    if (failure != nullptr) {
        send_error(req, status, failure);
        return true;
    }
    send_ok(req);
    schedule_restart();
    return true;
}

void ota_task(void *arg)
{
    httpd_req_t *req = static_cast<httpd_req_t *>(arg);
    const httpd_handle_t server = req->handle;
    const int fd = httpd_req_to_sockfd(req);
    const bool intact = receive_image(req);
    httpd_req_async_handler_complete(req);
    if (!intact) httpd_sess_trigger_close(server, fd);
    vTaskDelete(nullptr);
}

// Update: raw data of the app image in the request body. Runs in its own task so that the
// server keeps responding: this way other browsers show the running update (/api/live).
esp_err_t post_ota(httpd_req_t *req)
{
    if (!same_origin_post(req)) return send_error(req, "403 Forbidden", "forbidden");
    if (!authorized(req)) return deny(req);
    if (!own_layout()) return send_error(req, "409 Conflict", "foreign_layout");
    if (ota::busy()) {
        send_error(req, "409 Conflict", "busy");
        return ESP_FAIL;   // close the connection instead of reading the image (that would hold up the server)
    }
    httpd_req_t *copy = nullptr;
    if (httpd_req_async_handler_begin(req, &copy) != ESP_OK) return send_error(req, "500 Internal Server Error", "no_memory");
    // Stack in internal RAM: the task writes to flash.
    if (xTaskCreatePinnedToCore(ota_task, "ota", 8192, copy, 4, nullptr, 0) != pdPASS) {
        send_error(copy, "500 Internal Server Error", "no_memory");
        httpd_req_async_handler_complete(copy);
        return ESP_FAIL;
    }
    return ESP_OK;
}

// Short status for the header of the web app: printer connected? update running?
esp_err_t get_live(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    JsonDocument doc(json_alloc());
    doc["version"] = esp_app_get_description()->version;
    doc["uptime_s"] = esp_timer_get_time() / 1000000;
    doc["inventory"] = inv::generation();   // changed: the open page fetches the spools again
    internal::put_printers(doc["printers"].to<JsonArray>());
    if (safemode::active()) doc["safe"] = true;
    char found[24];
    updater::available(found, sizeof(found));
    if (found[0] != '\0') doc["new_version"] = core::text(found);   // announced only, installed on request
    const ota::Progress p = ota::progress();
    if (p.phase != ota::Phase::Idle) {
        JsonObject u = doc["update"].to<JsonObject>();
        u["phase"] = ota::phase_name(p.phase);
        u["percent"] = p.percent;
        u["version"] = core::text(p.version);
        if (p.error != nullptr) u["error"] = p.error;
    }
    return send_json(req, doc);
}

// Port 80 with HTTPS turned on: redirects every request to the same address with https.
// The part after "#" (e.g. #spool=17 from a tag) is kept by the browser.
esp_err_t redirect(httpd_req_t *req)
{
    char host[64] = {};
    httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
    host[strcspn(host, ":")] = '\0';
    for (const char *c = host; *c; c++) {
        if (!isalnum(static_cast<unsigned char>(*c)) && *c != '.' && *c != '-') host[0] = '\0';
    }
    if (host[0] == '\0') return send_error(req, "400 Bad Request", "bad_request");
    const std::string to = std::string("https://") + host + req->uri;
    httpd_resp_set_status(req, "307 Temporary Redirect");
    httpd_resp_set_hdr(req, "Location", to.c_str());
    return httpd_resp_send(req, nullptr, 0);
}

}  // namespace

namespace internal {
esp_err_t send_json(httpd_req_t *req, const JsonDocument &doc) { return web::send_json(req, doc); }
esp_err_t send_error(httpd_req_t *req, const char *status, const char *code) { return web::send_error(req, status, code); }
esp_err_t send_ok(httpd_req_t *req) { return web::send_ok(req); }
bool read_body(httpd_req_t *req, std::string &body, size_t max_len) { return web::read_body(req, body, max_len); }
bool same_origin_post(httpd_req_t *req) { return web::same_origin_post(req); }
bool authorized(httpd_req_t *req) { return web::authorized(req); }
bool may_control(httpd_req_t *req) { return web::may_control(req); }
esp_err_t deny(httpd_req_t *req) { return web::deny(req); }
bool signed_in(httpd_req_t *req) { return find_session(req) != nullptr; }
bool password_ok(httpd_req_t *req, const std::string &password, const char *wrong_status, esp_err_t &result)
{
    return web::password_ok(req, password, wrong_status, result);
}
void put_printers(JsonArray list)
{
    for (int i = 0; i < state::kMaxPrinters; i++) {
        if (!state::configured(i)) continue;
        JsonObject o = list.add<JsonObject>();
        o["id"] = i;
        state::read_printer(i, [&](const state::Printer &p) {
            o["name"] = core::text(p.name);
            o["link"] = link_name(p.link);
            o["job_state"] = core::text(p.job_state);
            o["percent"] = p.percent;
            o["problem"] = p.hms_count > 0 || p.print_error != 0;
        });
    }
}

int printer_arg(httpd_req_t *req)
{
    char query[96] = {}, v[8] = {};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "printer", v, sizeof(v)) == ESP_ERR_NOT_FOUND) {
        return 0;
    }
    return v[0] >= '0' && v[0] <= '9' && v[1] == '\0' && state::valid_printer(v[0] - '0') ? v[0] - '0' : -1;
}
bool secure() { return g_secure.load(); }
void schedule_restart() { web::schedule_restart(); }

using Handler = esp_err_t (*)(httpd_req_t *);
// With several browsers asking without a pause, the next request always waits already: Wi-Fi, TCP/IP
// and web server then kept core 0 busy until the watchdog restarted the device (up to 0.42.0).
static esp_err_t paced(httpd_req_t *req)
{
    static int64_t rested = 0;   // one task answers all requests
    breathe(rested);
    return reinterpret_cast<Handler>(req->user_ctx)(req);
}

void add_route(httpd_handle_t server, const char *uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t *))
{
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = method;
    u.handler = paced;
    u.user_ctx = reinterpret_cast<void *>(handler);
    if (httpd_register_uri_handler(server, &u) != ESP_OK) ESP_LOGE(TAG, "Address not registered: %s", uri);
}
}  // namespace internal

bool own_layout()
{
    static const bool own =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, "storage") != nullptr &&
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, "ota_1") != nullptr;
    return own;
}

namespace {

void common_config(httpd_config_t &cfg)
{
    cfg.stack_size = 10240;
    cfg.max_uri_handlers = 112;   // tests/openapi.test.mjs counts them
    // The browser opens up to 6 connections, plus polling every second.
    // With too few sockets, the LRU rule closes connections with a pending request
    // (in the browser: ERR_CONNECTION_RESET). Leave room for MQTT, FTPS, mDNS, SNTP, DNS
    // (CONFIG_LWIP_MAX_SOCKETS = 20; the server itself needs 3 more).
    cfg.max_open_sockets = 10;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 15;   // see kMaxSilent
    cfg.send_wait_timeout = 15;
    cfg.core_id = 0;
}

esp_err_t start_https(httpd_handle_t &server)
{
    https::Identity id;
    if (!https::identity(id)) return ESP_FAIL;
    httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
    common_config(cfg.httpd);
    cfg.httpd.max_open_sockets = 7;   // the redirect server needs sockets too
    cfg.servercert = reinterpret_cast<const uint8_t *>(id.cert.c_str());
    cfg.servercert_len = id.cert.size() + 1;
    cfg.prvtkey_pem = reinterpret_cast<const uint8_t *>(id.key.c_str());
    cfg.prvtkey_len = id.key.size() + 1;
    cfg.session_tickets = true;       // saves the expensive part of the handshake on the next visit
    cfg.tls_handshake_timeout_ms = 5000;
    esp_err_t err = httpd_ssl_start(&server, &cfg);   // copies certificate and key
    id.key.assign(id.key.size(), '\0');
    if (err != ESP_OK) return err;

    httpd_config_t plain = HTTPD_DEFAULT_CONFIG();
    plain.stack_size = 4096;
    plain.max_open_sockets = 2;
    plain.lru_purge_enable = true;
    plain.core_id = 0;
    plain.uri_match_fn = httpd_uri_match_wildcard;
    httpd_handle_t forward = nullptr;
    if (httpd_start(&forward, &plain) == ESP_OK) {
        internal::add_route(forward, "/*", HTTP_GET, redirect);
    } else {
        ESP_LOGW(TAG, "Redirect from port 80 does not start");
    }
    return ESP_OK;
}

}  // namespace

esp_err_t start()
{
    g_web_open = settings::get_str(settings::kWebOpen) == "1";
    g_web_control = settings::get_str(settings::kWebControl) == "1";
    if (!settings::load_sessions(g_sessions, sizeof(g_sessions))) {
        memset(g_sessions, 0, sizeof(g_sessions));
    }
    apikeys::load();
    if (!settings::password_set()) make_setup_code();
    httpd_handle_t server = nullptr;
    // During setup (no Wi-Fi yet) always without HTTPS: the browser would show a warning there.
    const bool want_https = https::enabled() && settings::password_set() && !settings::get_str(settings::kWifiSsid).empty();
    if (want_https && start_https(server) == ESP_OK) {
        g_secure = true;
    } else {
        if (want_https) ESP_LOGE(TAG, "HTTPS does not start, continuing with HTTP");
        httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
        common_config(cfg);
        const esp_err_t err = httpd_start(&server, &cfg);
        if (err != ESP_OK) return err;
    }
    struct Route {
        const char *uri;
        httpd_method_t method;
        esp_err_t (*handler)(httpd_req_t *);
    };
    const Route routes[] = {
        {"/", HTTP_GET, get_index},
        {"/icon.png", HTTP_GET, get_icon},
        {"/inter-4.1.woff2", HTTP_GET, get_font},
        {"/manifest.webmanifest", HTTP_GET, get_manifest},
        {"/licenses", HTTP_GET, get_licenses},
        {"/api/session", HTTP_GET, get_session},
        {"/api/login", HTTP_POST, post_login},
        {"/api/session/control", HTTP_POST, post_control_access},
        {"/api/logout", HTTP_POST, post_logout},
        {"/api/status", HTTP_GET, get_status},
        {"/api/live", HTTP_GET, get_live},
#if CONFIG_SPULWART_DIAG
        {"/api/diag", HTTP_GET, get_diag},
#endif
        {"/api/config", HTTP_GET, get_config},
        {"/api/config", HTTP_POST, post_config},
        {"/api/printer/trust-reset", HTTP_POST, post_trust_reset},
        {"/api/reboot", HTTP_POST, post_reboot},
        {"/api/wifi/reconnect", HTTP_POST, post_wifi_reconnect},
        {"/api/ota", HTTP_POST, post_ota},
        {"/api/backup/export", HTTP_POST, post_backup_export},
        {"/api/backup/import", HTTP_POST, post_backup_import},
    };
    for (const Route &r : routes) {
        internal::add_route(server, r.uri, r.method, r.handler);
    }
    internal::register_inventory(server);
    internal::register_sd(server);
    internal::register_nfc(server);
    internal::register_ams(server);
    internal::register_printer(server);
    internal::register_printers(server);
    internal::register_light(server);
    internal::register_label(server);
    internal::register_plug(server);
    internal::register_drying(server);
    internal::register_scale(server);
    internal::register_ha(server);
    internal::register_cali(server);
    internal::register_store(server);
    internal::register_events(server);
    internal::register_access(server);
    internal::register_update(server);
    internal::register_log(server);
    return ESP_OK;
}

}  // namespace web
