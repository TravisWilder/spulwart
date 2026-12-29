#include "printer.hpp"
#include "diag.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

#include <ArduinoJson.h>

#include "json_alloc.hpp"
#include "ams.hpp"
#include "bambu.hpp"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "mqtt_client.h"
#include "net.hpp"
#include "psa/crypto.h"
#include "plug.hpp"
#include "safemode.hpp"
#include "settings.hpp"
#include "core/jobctl.hpp"
#include "core/dry.hpp"
#include "core/plug.hpp"
#include "core/signing.hpp"
#include "cali.hpp"
#include "autodry.hpp"
#include "drying.hpp"
#include "events.hpp"
#include "slotset.hpp"
#include "staging.hpp"
#include "state.hpp"
#include "usage.hpp"

namespace printer {
namespace {

const char *TAG = "printer";

constexpr uint32_t kNotifyReload = 1u << 0;
constexpr uint32_t kNotifyConnected = 1u << 1;
constexpr uint32_t kNotifyDisconnected = 1u << 2;
constexpr uint32_t kNotifyUsage = 1u << 3;
constexpr uint32_t kNotifyPowerOff = 1u << 4;   // the printer's smart plug was switched off
constexpr uint32_t kNotifyPowerOn = 1u << 5;
constexpr int kMinBackoffS = 2;
constexpr int kMaxBackoffS = 60;
constexpr int kAuthBackoffS = 300;
constexpr int kHurryS = 5;                 // interval between attempts after the printer got power
constexpr int64_t kHurryUs = 240'000'000;
constexpr int kCertSettleMs = 2000;        // between the certificate and the first command that needs it
constexpr int kAskPlugS = 6;               // after the start: how long to wait for the plug's first answer
constexpr size_t kMaxMessage = 64 * 1024;
// The H2C does not answer MQTT PINGREQ (observed on the device: esp-mqtt disconnected every
// 40 to 46 s with "No PING_RESP"). So there is no MQTT ping; instead, the subscription is
// renewed regularly (the printer confirms with SUBACK), and our own liveness
// check disconnects if neither a confirmation nor a report arrives for a longer time.
constexpr int kHeartbeatS = 20;
constexpr int64_t kSilenceLimitUs = 120LL * 1000000;

struct Config {
    std::string name;
    std::string host;
    std::string serial;
    std::string code;
    bool complete() const { return !host.empty() && !serial.empty() && !code.empty(); }
};

// For signing the write commands, shared by all printers.
struct Slicer {
    std::string cert;   // PEM (empty = read only)
    std::string key;    // PEM
    std::string crl;    // PEM (CRL), for security.app_cert_install (optional)
};
std::mutex g_slicer_mutex;
Slicer g_slicer;
std::atomic<bool> g_have_key{false};   // certificate and key are stored
std::atomic<bool> g_have_crl{false};   // … and the CRL: the certificate can be installed on the printer

// --- Trust on first use -----------------------------------------------------
// The printers present a certificate issued for their serial number.
// On the first successful connection its SHA-256 is stored; from then on it
// must match. Without a stored value, the presented certificate is accepted
// provisionally (trust on first use).
struct Trust {
    bool pinned = false;
    uint8_t pin[32] = {};
    std::atomic<bool> seen{false};
    uint8_t seen_fp[32] = {};
    std::atomic<bool> mismatch{false};
};

// One connection per printer.
struct Conn {
    int index = 0;
    TaskHandle_t task = nullptr;
    std::atomic<bool> auth_failed{false};
    std::atomic<bool> connected{false};
    std::atomic<int64_t> last_rx_us{0};
    std::atomic<bool> silence_abort{false};
    std::atomic<int64_t> hurry_until_us{0};
    esp_err_t last_tls_err = ESP_OK;
    Trust trust;
    Trust files_trust;           // separate copy: a failure with FTPS must not affect MQTT
    std::mutex config_mutex;     // config is also read by the web task
    Config config;
    std::string report_topic;
    std::string request_topic;
    // For write commands: access to the connected client.
    std::mutex client_mutex;
    esp_mqtt_client_handle_t client = nullptr;   // valid only while connected
    // Report that arrives in several parts
    char *buf = nullptr;
    size_t buf_cap = 0;
    size_t buf_len = 0;
    core::signing::Tracker sign; // does the printer accept commands without a signature?
    std::mutex repeat_mutex;
    core::signing::Repeat repeat;   // the last commands, in case the printer does not know the certificate yet
    std::string hms_raw;         // original error list (numbers only), with g_hms_raw_mu
    // Drying per AMS, only from this printer's MQTT task
    struct {
        int unit = -1;
        core::dry::Settled drying;
    } dry_seen[state::kMaxUnits];
    core::dry::Settled &settled(int unit)
    {
        for (auto &d : dry_seen) {
            if (d.unit == unit) return d.drying;
        }
        for (auto &d : dry_seen) {
            if (d.unit < 0) {
                d.unit = unit;
                return d.drying;
            }
        }
        return dry_seen[0].drying;   // more different AMS units than entries: practically never
    }
};
Conn g_conn[state::kMaxPrinters];
Conn *conn(int printer) { return state::valid_printer(printer) ? &g_conn[printer] : nullptr; }

const mbedtls_x509_crt g_empty_ca = {};   // empty CA list; the callback does the verification

int verify_cb(void *ctx, mbedtls_x509_crt *crt, int depth, uint32_t *flags)
{
    auto *trust = static_cast<Trust *>(ctx);
    if (depth > 0) {
        *flags = 0;   // intermediate certificates: the leaf certificate decides
        return 0;
    }
    uint8_t fp[32];
    size_t len = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, crt->raw.p, crt->raw.len, fp, sizeof(fp), &len) != PSA_SUCCESS) {
        *flags = MBEDTLS_X509_BADCERT_OTHER;
        return 0;
    }
    memcpy(trust->seen_fp, fp, sizeof(fp));
    trust->seen = true;
    if (!trust->pinned || memcmp(fp, trust->pin, sizeof(fp)) == 0) {
        *flags = 0;
        trust->mismatch = false;
    } else {
        *flags = MBEDTLS_X509_BADCERT_OTHER;
        trust->mismatch = true;
    }
    return 0;
}

esp_err_t attach(void *conf, Trust &trust)
{
    auto *ssl = static_cast<mbedtls_ssl_config *>(conf);
    mbedtls_ssl_conf_authmode(ssl, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(ssl, const_cast<mbedtls_x509_crt *>(&g_empty_ca), nullptr);
    mbedtls_ssl_conf_verify(ssl, verify_cb, &trust);
    return ESP_OK;
}

// The esp-tls callback gets no context: one function per printer.
template <int I>
esp_err_t mqtt_attach(void *conf) { return attach(conf, g_conn[I].trust); }
template <int I>
esp_err_t files_attach(void *conf) { return attach(conf, g_conn[I].files_trust); }
constexpr TlsAttach kMqttAttach[] = {mqtt_attach<0>, mqtt_attach<1>, mqtt_attach<2>};
constexpr TlsAttach kFilesAttach[] = {files_attach<0>, files_attach<1>, files_attach<2>};
static_assert(sizeof(kMqttAttach) / sizeof(kMqttAttach[0]) == state::kMaxPrinters);
static_assert(sizeof(kFilesAttach) / sizeof(kFilesAttach[0]) == state::kMaxPrinters);

std::string to_hex(const uint8_t *data, size_t len)
{
    std::string out;
    out.reserve(len * 2);
    char buf[3];
    for (size_t i = 0; i < len; i++) {
        snprintf(buf, sizeof(buf), "%02x", data[i]);
        out += buf;
    }
    return out;
}

// --- Parsing the reports ----------------------------------------------------

#if CONFIG_SPULWART_DEV_API
// Copy of the last large report for diagnostics (/api/printer/shape).
constexpr size_t kFullReportMin = 6000;
std::mutex g_full_mutex;
char *g_full = nullptr;
size_t g_full_len = 0;

void keep_full_report(const char *data, size_t len)
{
    std::lock_guard<std::mutex> lock(g_full_mutex);
    char *p = static_cast<char *>(heap_caps_realloc(g_full, len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (p == nullptr) return;
    memcpy(p, data, len);
    g_full = p;
    g_full_len = len;
}

// Latest responses about K values (extrusion_cali_*), also to requests from other programs.
constexpr size_t kCaliKeep = 8;
std::mutex g_cali_mutex;
char *g_cali[kCaliKeep] = {};
size_t g_cali_len[kCaliKeep] = {};
uint32_t g_cali_seq = 0;

void keep_cali_reply(const char *data, size_t len)
{
    static const char kKey[] = "\"extrusion_cali";
    if (memmem(data, len, kKey, sizeof(kKey) - 1) == nullptr) return;
    std::lock_guard<std::mutex> lock(g_cali_mutex);
    const size_t i = g_cali_seq % kCaliKeep;
    char *p = static_cast<char *>(heap_caps_realloc(g_cali[i], len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (p == nullptr) return;
    memcpy(p, data, len);
    g_cali[i] = p;
    g_cali_len[i] = len;
    g_cali_seq++;
}
#endif  // CONFIG_SPULWART_DEV_API

int to_int(JsonVariantConst v, int fallback = -1)
{
    if (v.is<const char *>()) {
        const char *s = v.as<const char *>();
        return (s != nullptr && *s != '\0') ? atoi(s) : fallback;
    }
    return v.is<int>() ? v.as<int>() : fallback;
}

float to_float(JsonVariantConst v)
{
    if (v.is<const char *>()) {
        const char *s = v.as<const char *>();
        return (s != nullptr && *s != '\0') ? strtof(s, nullptr) : NAN;
    }
    return v.is<float>() ? v.as<float>() : NAN;
}

void parse_tray(JsonObjectConst t, state::Tray &out)
{
    out = {};
    out.id = to_int(t["id"]);
    const char *type = t["tray_type"] | "";
    out.loaded = *type != '\0';
    strlcpy(out.material, type, sizeof(out.material));
    const char *color = t["tray_color"] | "";
    if (strlen(color) >= 6) {
        char rgb[7];
        memcpy(rgb, color, 6);
        rgb[6] = '\0';
        out.rgb = strtoul(rgb, nullptr, 16);
    }
    out.remain_pct = out.loaded ? to_int(t["remain"]) : -1;
    strlcpy(out.info_idx, t["tray_info_idx"] | "", sizeof(out.info_idx));
    out.temp_min = to_int(t["nozzle_temp_min"], 0);
    out.temp_max = to_int(t["nozzle_temp_max"], 0);
    out.cali_idx = static_cast<int16_t>(to_int(t["cali_idx"], -1));
}

// Extruder of an AMS: bits 8-11 of "info" (hex), 0xE = connected to both through the switch. Measured on the H2C.
int8_t unit_extruder(const char *info)
{
    if (*info == '\0') return -1;
    const unsigned e = (strtoul(info, nullptr, 16) >> 8) & 0xF;
    return e < state::kMaxExtruders ? static_cast<int8_t>(e) : static_cast<int8_t>(-1);
}

// Drying: model, remaining time, set values (-1 = off), reasons against it.
void apply_drying(JsonObjectConst u, state::Unit &out)
{
    out.kind = core::dry::kind_of(u["info"] | "");
    out.dry_min = std::max(0, to_int(u["dry_time"], 0));
    out.dry_temp = static_cast<int16_t>(std::clamp(to_int(u["dry_setting"]["dry_temperature"], 0), 0, 200));
    out.dry_hours = static_cast<int16_t>(std::clamp(to_int(u["dry_setting"]["dry_duration"], 0), 0, 999));
    for (JsonVariantConst r : u["dry_sf_reason"].as<JsonArrayConst>()) core::dry::add_reason(out.dry_reasons, to_int(r));
}

// Installed nozzles: H2 in device.nozzle.info (id 0/1 = extruder, from 16 on in the magazine),
// older printers only nozzle_diameter.
void apply_nozzles(JsonObjectConst p, state::Printer &pr)
{
    for (JsonObjectConst n : p["device"]["nozzle"]["info"].as<JsonArrayConst>()) {
        const int id = to_int(n["id"], -1);
        if (id < 0 || id >= state::kMaxExtruders || n["diameter"].isNull()) continue;
        core::cali::diameter_text(to_float(n["diameter"]), pr.nozzle[id].diameter);
        pr.nozzle[id].flow = core::cali::flow_of(n["type"] | "");
    }
    if (p["device"]["nozzle"].isNull() && !p["nozzle_diameter"].isNull() && !pr.nozzle[1].known()) {
        core::cali::diameter_text(to_float(p["nozzle_diameter"]), pr.nozzle[0].diameter);
    }
}

JsonDocument make_filter()
{
    JsonDocument f(json_alloc());
    JsonObject p = f["print"].to<JsonObject>();
    for (const char *k : {"command", "gcode_state", "subtask_name", "mc_percent", "mc_remaining_time",
                          "layer_num", "total_layer_num", "mapping", "gcode_file", "subtask_id", "plate_idx",
                          "print_error", "fun", "flag3"}) {
        p[k] = true;
    }
    JsonObject unit = p["ams"]["ams"][0].to<JsonObject>();
    for (const char *k : {"id", "humidity", "humidity_raw", "temp", "info", "dry_time", "dry_setting", "dry_sf_reason"}) {
        unit[k] = true;
    }
    JsonObject tray = unit["tray"][0].to<JsonObject>();
    JsonObject vt = p["vt_tray"].to<JsonObject>();
    JsonObject vs = p["vir_slot"][0].to<JsonObject>();
    // With tag data of the Bambu spools (bambu.cpp): identifier, series, weight, colors.
    for (const char *k : {"id", "tray_type", "tray_color", "remain", "tray_info_idx", "nozzle_temp_min",
                          "nozzle_temp_max", "tray_uuid", "tag_uid", "tray_sub_brands", "tray_weight", "cols", "cali_idx",
                          "tray_id_name"}) {
        tray[k] = true;
        vt[k] = true;
        vs[k] = true;
    }
    // Result of write commands (separate message, not a push_status).
    // url/file: the confirmation of the start command project_file names the print file.
    for (const char *k : {"result", "reason", "errno", "err_code", "sequence_id", "url", "file"}) {
        p[k] = true;
    }
    p["hms"] = true;   // whole entries (diagnostics: hms_raw also shows unknown fields)
    // Active slot: ams.tray_now (older printers) or device.extruder (H2), see core/extruder.hpp.
    p["ams"]["tray_now"] = true;
    p["ams"]["tray_exist_bits"] = true;
    p["ams"]["tray_reading_bits"] = true;
    JsonObject nz = p["device"]["nozzle"]["info"][0].to<JsonObject>();
    for (const char *k : {"id", "diameter", "type"}) nz[k] = true;
    p["nozzle_diameter"] = true;
    // Response to extrusion_cali_get
    JsonObject kf = p["filaments"][0].to<JsonObject>();
    for (const char *k : {"cali_idx", "extruder_id", "filament_id", "k_value", "name", "nozzle_diameter", "nozzle_id"}) kf[k] = true;
    JsonObject ex = p["device"]["extruder"].to<JsonObject>();
    ex["state"] = true;
    JsonObject ei = ex["info"][0].to<JsonObject>();
    for (const char *k : {"id", "snow", "info", "temp"}) ei[k] = true;
    p["nozzle_temper"] = true;
    p["bed_temper"] = true;        // older printers; the H2 packs both like the nozzles
    p["nozzle_target_temper"] = true;
    p["bed_target_temper"] = true;
    p["chamber_temper"] = true;
    p["device"]["bed"]["info"]["temp"] = true;
    p["device"]["ctc"]["info"]["temp"] = true;
    p["upgrade_state"]["status"] = true;
    return f;
}

// Store the result of a write command in the state (the web app shows it).
void set_cmd_result(int printer, const char *command, const char *result)
{
    state::update_printer(printer, [&](state::Printer &p) {
        strlcpy(p.last_cmd, command, sizeof(p.last_cmd));
        strlcpy(p.last_cmd_result, result, sizeof(p.last_cmd_result));
        p.cmd_seq++;
    });
    ESP_LOGI(TAG, "Command %s: %s", command, result);
    events::add(events::Kind::Command, {.printer = printer, .text = result});
}

constexpr char kDryCommand[] = "ams_filament_drying";

// Evaluate the printer's response to a write command.
bool is_write_reply(const char *command)
{
    core::jobctl::Action a;
    return strcmp(command, "ams_filament_setting") == 0 || strcmp(command, "extrusion_cali_set") == 0 ||
           strcmp(command, "extrusion_cali_sel") == 0 || strcmp(command, kDryCommand) == 0 || core::jobctl::parse(command, a);
}

void capture_cmd_reply(int printer, const char *command, JsonObjectConst p)
{
    const char *reason = p["reason"] | "";
    int err = to_int(p["errno"], 0);
    const char *result = p["result"] | "";
    char text[48];
    const bool res_fail = result[0] != '\0' && strcasecmp(result, "success") != 0;
    const bool reason_fail = reason[0] != '\0' && strcasecmp(reason, "success") != 0;
    if (res_fail || reason_fail) {
        // Error reason with errno (e.g. 84033545 = certificate not in the trust store,
        // 84033547 = chain incomplete), so that the cause stays visible.
        const char *base = res_fail ? result : reason;
        if (err != 0) {
            snprintf(text, sizeof(text), "%s errno %d", base, err);
        } else if (const uint32_t code = p["err_code"] | 0u; code != 0) {
            // Drying: error code as on the printer's display ("1800_C06C")
            char c[12];
            core::hms::format_error(code, c, sizeof(c));
            snprintf(text, sizeof(text), "%s %s", base, c);
        } else {
            snprintf(text, sizeof(text), "%s", base);
        }
    } else if (err != 0) {
        snprintf(text, sizeof(text), "errno %d", err);
    } else {
        snprintf(text, sizeof(text), "success");
    }
    set_cmd_result(printer, command, text);
}

// An authorization error shows up as an HMS code in push_status: HMS_0500-0500-0001-0007
// ("MQTT command verification failed"). Encoding: groups from attr and code.
void check_auth_hms(int printer, JsonObjectConst p)
{
    JsonArrayConst hms = p["hms"];
    if (hms.isNull()) return;
    for (JsonObjectConst e : hms) {
        const uint32_t attr = static_cast<uint32_t>(e["attr"] | 0);
        const uint32_t code = static_cast<uint32_t>(e["code"] | 0);
        if (attr == 0x05000500u && code == 0x00010007u) {
            set_cmd_result(printer, "auth", "verification failed");
            return;
        }
    }
}

std::mutex g_hms_raw_mu;   // Conn::hms_raw

// Error list: if the report contains "hms", it replaces the previous list (empty = all resolved);
// if it is missing, the old one stays. Same for print_error.
void apply_hms(Conn &cn, JsonObjectConst p, state::Printer &pr)
{
    if (!p["print_error"].isNull()) pr.print_error = p["print_error"].as<uint32_t>();
    JsonArrayConst list = p["hms"];
    if (list.isNull()) return;
    {
        std::lock_guard<std::mutex> lock(g_hms_raw_mu);
        if (measureJson(list) < 320) {
            serializeJson(list, cn.hms_raw);
        } else {
            cn.hms_raw = "(too long)";
        }
    }
    core::hms::Entry next[core::hms::kMax];
    int n = 0;
    for (JsonObjectConst e : list) {
        if (n == core::hms::kMax) break;
        next[n].attr = e["attr"].as<uint32_t>();
        next[n].code = e["code"].as<uint32_t>();
        if (next[n].attr != 0 || next[n].code != 0) n++;
    }
    core::hms::Level fresh;
    if (core::hms::has_new(pr.hms, pr.hms_count, next, n, &fresh)) {
        pr.hms_seq++;
        pr.hms_new_level = static_cast<uint8_t>(fresh);
        for (int i = 0; i < n; i++) {
            char code[20];
            core::hms::format(next[i], code, sizeof(code));
            ESP_LOGW(TAG, "HMS %s (%s)", code, core::hms::level_name(core::hms::level(next[i].code)));
            bool known = false;
            for (int k = 0; k < pr.hms_count; k++) known |= pr.hms[k].attr == next[i].attr && pr.hms[k].code == next[i].code;
            if (!known) events::add(events::Kind::Hms, {.printer = cn.index, .text = code});
        }
    } else if (n == 0 && pr.hms_count > 0) {
        ESP_LOGI(TAG, "HMS: no more messages");
    }
    for (int i = 0; i < n; i++) pr.hms[i] = next[i];
    pr.hms_count = static_cast<uint8_t>(n);
}

// The printer reports which slots are filled as a bit field, also for spools it does not
// know: bit unit*4 + slot, for the AMS HT 16 + (unit-128). External ones are not included.
void apply_present(JsonObjectConst p, state::Printer &pr)
{
    const auto read_bits = [&](const char *key, int64_t &to) {
        const char *bits = p["ams"][key] | "";
        if (*bits != '\0') to = static_cast<int64_t>(strtoull(bits, nullptr, 16) & INT64_MAX);
    };
    read_bits("tray_exist_bits", pr.tray_exist);
    read_bits("tray_reading_bits", pr.tray_reading);
    if (pr.tray_exist < 0) return;
    for (int u = 0; u < pr.unit_count; u++) {
        const int unit = pr.units[u].id;
        for (int i = 0; i < pr.units[u].tray_count; i++) {
            state::Tray &t = pr.units[u].trays[i];
            const int bit = unit >= 128 ? 16 + (unit - 128) + t.id : unit * 4 + t.id;
            const bool mapped = t.id >= 0 && ((unit >= 0 && unit < 4) || (unit >= 128 && unit < 136));
            t.present = mapped ? static_cast<int8_t>((pr.tray_exist >> bit) & 1) : -1;
            t.reading = mapped && ((pr.tray_reading >> bit) & 1) != 0;
        }
    }
}

// Slot key for what core/extruder.hpp returns; 0xFFFF = none.
uint16_t slot_of_extruder(int printer, uint16_t a, const state::Printer &pr)
{
    if (a == core::extruder::kNone) return 0xFFFF;
    const unsigned unit = a >> 8;
    if (unit < 254) return core::slot::from_printer(a, printer);
    // External spool holders: the slot key is the index in the printer's list.
    for (int i = 0; i < pr.external_count; i++) {
        if (pr.external[i].id == static_cast<int>(unit)) return ams::key(printer, ams::kExternalUnit, i);
    }
    return pr.external_count == 1 ? ams::key(printer, ams::kExternalUnit, 0) : 0xFFFF;
}

// Active slot from ams.tray_now or device.extruder; missing fields keep their value.
// Actual and target temperature in one number (H2 printers: extruders, bed, chamber).
void heat_from_packed(JsonVariantConst v, int16_t &now, int16_t &target)
{
    const int64_t raw = v.as<int64_t>();
    now = static_cast<int16_t>(core::plug::temp_from_packed(raw));
    target = static_cast<int16_t>(core::plug::target_from_packed(raw));
}

// A target in a field of its own (older printers); reports are often only changes.
void heat_target(JsonVariantConst v, int16_t &target)
{
    if (!v.isNull()) target = static_cast<int16_t>(std::max(core::plug::temp_from_plain(to_float(v)), 0));
}

void apply_active(int printer, JsonObjectConst p, state::Printer &pr)
{
    JsonVariantConst tn = p["ams"]["tray_now"];
    if (!tn.isNull()) pr.tray_now = to_int(tn, -1);
    JsonObjectConst ex = p["device"]["extruder"];
    if (!ex.isNull()) {
        if (!ex["state"].isNull()) pr.ext_state = ex["state"].as<int32_t>();
        for (JsonObjectConst e : ex["info"].as<JsonArrayConst>()) {
            const int id = to_int(e["id"], -1);
            if (id < 0 || id > 15) continue;
            int k = 0;
            while (k < pr.ext_count && pr.ext[k].id != id) k++;
            if (k == pr.ext_count) {
                if (pr.ext_count == sizeof(pr.ext) / sizeof(pr.ext[0])) continue;
                pr.ext[k] = {};
                pr.ext[k].id = static_cast<uint8_t>(id);
                pr.ext_count++;
            }
            if (!e["snow"].isNull()) pr.ext[k].snow = e["snow"].as<uint32_t>();
            if (!e["info"].isNull()) pr.ext[k].info = e["info"].as<uint32_t>();
            if (!e["temp"].isNull()) heat_from_packed(e["temp"], pr.ext_temp[k], pr.ext_target[k]);
        }
    }
    pr.active_slot = slot_of_extruder(printer, core::extruder::active(pr.ext_state, pr.ext, pr.ext_count, pr.tray_now), pr);
    // With two nozzles both can be loaded, whichever is in use.
    static_assert(state::kMaxExtruders == 2 && core::extruder::kRight == 0 && core::extruder::kLeft == 1);
    for (uint8_t e = 0; e < state::kMaxExtruders; e++) {
        pr.nozzle_slot[e] = pr.ext_count < 2 ? 0xFFFF
                                             : slot_of_extruder(printer, core::extruder::loaded(pr.ext, pr.ext_count, e), pr);
    }
}

bool publish(Conn &cn, const std::string &json);
bool queue_repeat(int printer);

// The printer has told us whether it accepts commands without a signature (or has rejected one).
void apply_sign_need(Conn &cn)
{
    const core::signing::Need need = cn.sign.need();
    ESP_LOGI(TAG, "Printer %d: signature of commands: %s", cn.index + 1, core::signing::name(need));
    state::update_printer(cn.index, [&](state::Printer &p) {
        p.sign_need = need;
        p.can_write = printer::can_write(cn.index);
    });
}

// The printer does not know the certificate (it was still starting when it was sent): have the certificate and the
// command sent again. true = the reply does not count, another one follows.
bool send_again(Conn &cn, const char *command, JsonObjectConst p)
{
    const int err = to_int(p["errno"], 0);
    const char *reason = p["reason"] | "";
    if (!core::signing::cert_refused(err, reason) || !g_have_key || !g_have_crl) return false;
    const int seq = to_int(p["sequence_id"]);
    {
        std::lock_guard<std::mutex> lock(cn.repeat_mutex);
        if (!cn.repeat.refused(seq, esp_timer_get_time() / 1'000'000)) return false;
    }
    if (!queue_repeat(cn.index)) {
        std::lock_guard<std::mutex> lock(cn.repeat_mutex);
        cn.repeat.clear();
        return false;
    }
    ESP_LOGW(TAG, "Printer %d does not know the certificate (%s, errno %d): sending it and %s again", cn.index + 1, reason, err, command);
    return true;
}

// Reports are often only changes: missing fields keep their value.
void apply_report(Conn &cn, const char *data, size_t len)
{
    // Every printer has its own MQTT task. The processing (also in ams, bambu, staging,
    // slotset, cali, usage) still runs one at a time.
    static std::mutex one;
    std::lock_guard<std::mutex> lock(one);
    const int printer = cn.index;
    static const JsonDocument filter = make_filter();
    JsonDocument doc(json_alloc());
    const DeserializationError err =
        deserializeJson(doc, data, len, DeserializationOption::Filter(filter));
    if (err) {
        ESP_LOGW(TAG, "Report not readable: %s", err.c_str());
        return;
    }
    JsonObjectConst p = doc["print"];
    if (p.isNull()) {
        return;
    }
    const char *command = p["command"] | "";
    if ((is_write_reply(command) || strcmp(command, "extrusion_cali_get") == 0) && send_again(cn, command, p)) return;
    if (is_write_reply(command)) {
        if (to_int(p["errno"], 0) == core::signing::kUnsignedRejected && cn.sign.rejected()) apply_sign_need(cn);
        capture_cmd_reply(printer, command, p);
        return;
    }
    if (strcmp(command, "extrusion_cali_get") == 0) {
        cali::on_reply(printer, p);
        return;
    }
    if (strcmp(command, "project_file") == 0) {
        // For cloud prints, url is a temporary internet address: never log or show it.
        usage::on_print_command(printer, p["url"] | "", p["file"] | "");
        return;
    }
    if (strcmp(command, "push_status") != 0) {
        return;
    }
    check_auth_hms(printer, p);
    const int64_t flag3 = p["flag3"] | int64_t{0};
    if (cn.sign.feed(p["fun"].as<const char *>(), p["flag3"].is<int64_t>() ? &flag3 : nullptr)) apply_sign_need(cn);

    // Start and end of drying for the event list (add them only after the lock is released).
    struct DryChange {
        int unit = -1;
        bool drying = false;
        int set_temp = 0;
        int temp = core::events::kNoTemp, rh = -1;   // measured in the AMS
    } dry_changed[state::kMaxUnits];
    int dry_changes = 0;
    const bool clock = state::read([](const state::Common &s) { return s.net.time_synced; });
    state::update_printer(printer, [&](state::Printer &pr) {
        pr.reports++;
        pr.last_report_us = esp_timer_get_time();
        if (p["gcode_state"].is<const char *>()) {
            strlcpy(pr.job_state, p["gcode_state"].as<const char *>(), sizeof(pr.job_state));
            pr.job_fresh = true;
        }
        if (!p["nozzle_temper"].isNull()) {
            pr.nozzle_c = static_cast<int16_t>(core::plug::temp_from_plain(to_float(p["nozzle_temper"])));
        }
        heat_target(p["nozzle_target_temper"], pr.nozzle_target);
        // Source of the field names: ha-bambulab (H2), OpenBambuAPI (older printers).
        if (JsonVariantConst v = p["device"]["bed"]["info"]["temp"]; !v.isNull()) {
            heat_from_packed(v, pr.bed_c, pr.bed_target);
        } else {
            if (!p["bed_temper"].isNull()) pr.bed_c = static_cast<int16_t>(core::plug::temp_from_plain(to_float(p["bed_temper"])));
            heat_target(p["bed_target_temper"], pr.bed_target);
        }
        if (JsonVariantConst v = p["device"]["ctc"]["info"]["temp"]; !v.isNull()) {
            heat_from_packed(v, pr.chamber_c, pr.chamber_target);
        } else if (!p["chamber_temper"].isNull()) {
            const int c = core::plug::temp_from_plain(to_float(p["chamber_temper"]));
            pr.chamber_c = static_cast<int16_t>(c == 5 ? core::plug::kUnknownC : c);   // constant 5: a printer without this sensor
        }
        if (p["upgrade_state"]["status"].is<const char *>()) {
            pr.updating = core::plug::updating(p["upgrade_state"]["status"].as<const char *>());
        }
        // Without a name usage.cpp shows the one of the print file.
        if (const char *name = p["subtask_name"]; name != nullptr && core::job::name_counts(name, pr.job_state)) {
            strlcpy(pr.job_name, name, sizeof(pr.job_name));
        }
        if (!p["mc_percent"].isNull()) pr.percent = to_int(p["mc_percent"]);
        if (!p["mc_remaining_time"].isNull()) pr.remaining_min = to_int(p["mc_remaining_time"]);
        pr.finish_at = clock && core::jobctl::progressing(pr.job_state)
                           ? core::jobctl::finish_at(time(nullptr), pr.remaining_min, pr.finish_at)
                           : 0;
        if (!p["layer_num"].isNull()) pr.layer = to_int(p["layer_num"]);
        if (!p["total_layer_num"].isNull()) pr.total_layers = to_int(p["total_layer_num"]);

        JsonArrayConst units = p["ams"]["ams"];
        if (!units.isNull()) {
            pr.unit_count = 0;
            for (JsonObjectConst u : units) {
                if (pr.unit_count >= state::kMaxUnits) break;
                state::Unit &dst = pr.units[pr.unit_count++];
                dst = {};
                dst.id = to_int(u["id"]);
                dst.extruder = unit_extruder(u["info"] | "");
                dst.humidity_pct = to_int(u["humidity_raw"]);
                dst.humidity_level = to_int(u["humidity"]);
                dst.temp_c = to_float(u["temp"]);
                apply_drying(u, dst);
                if (cn.settled(dst.id).feed(dst.dry_min > 0, pr.last_report_us)) {
                    dry_changed[dry_changes++] = {
                        .unit = dst.id, .drying = dst.dry_min > 0, .set_temp = dst.dry_temp,
                        .temp = std::isnan(dst.temp_c) ? core::events::kNoTemp : static_cast<int>(lroundf(dst.temp_c)),
                        .rh = dst.humidity_pct > 0 && dst.humidity_pct <= 100 ? dst.humidity_pct : -1};   // 0 % is no measurement
                }
                for (JsonObjectConst t : u["tray"].as<JsonArrayConst>()) {
                    if (dst.tray_count >= state::kTraysPerUnit) break;
                    parse_tray(t, dst.trays[dst.tray_count++]);
                }
            }
        }

        apply_present(p, pr);

        JsonArrayConst slots = p["vir_slot"];
        if (!slots.isNull()) {
            pr.external_count = 0;
            for (JsonObjectConst t : slots) {
                if (pr.external_count >= state::kMaxExternal) break;
                parse_tray(t, pr.external[pr.external_count++]);
            }
        } else if (p["vt_tray"].is<JsonObjectConst>()) {
            pr.external_count = 1;
            parse_tray(p["vt_tray"].as<JsonObjectConst>(), pr.external[0]);
        }
        apply_hms(cn, p, pr);
        apply_active(printer, p, pr);
        apply_nozzles(p, pr);
        ams::observe(printer, pr);   // takes only its own lock, never the state lock
    });
    for (int i = 0; i < dry_changes; i++) {
        const DryChange &d = dry_changed[i];
        char name[16], temp[24] = "? degrees", rh[16] = "? %";
        ams::unit_name(d.unit, name, sizeof(name));
        if (d.temp != core::events::kNoTemp) snprintf(temp, sizeof(temp), "%d degrees", d.temp);
        if (d.rh >= 0) snprintf(rh, sizeof(rh), "%d %%", d.rh);
        ESP_LOGI(TAG, "%s: drying %s, %s, %s in the AMS", name, d.drying ? "started" : "ended", temp, rh);
        events::add(d.drying ? events::Kind::DryStart : events::Kind::DryEnd,
                    {.value = d.drying ? d.set_temp : 0, .printer = printer, .text = name, .rh = d.rh, .temp = d.temp});
    }
    // Spools removed from the AMS that were used for printing: mark them for weighing
    // (outside the state lock, the inventory has its own).
    ams::process_removed();
    // Detect and assign Bambu spools (tag data from the AMS), also without the state lock.
    bambu::observe(printer, p);
    // Spool just scanned or removed: which slot did it go into?
    staging::observe(printer, !p["ams"]["ams"].isNull());
    // Slots that were still empty when assigned and are filled now: set them at the printer.
    slotset::observe();
    // K profiles: read the table, select after setting the slot.
    cali::observe(printer);

    // Consumption: outside the state lock (usage reads the state itself).
    core::job::Report r;
    if (p["gcode_state"].is<const char *>()) {
        r.has_state = true;
        strlcpy(r.state, p["gcode_state"].as<const char *>(), sizeof(r.state));
    }
    if (p["gcode_file"].is<const char *>()) {
        r.has_file = true;
        strlcpy(r.gcode_file, p["gcode_file"].as<const char *>(), sizeof(r.gcode_file));
    }
    if (p["subtask_name"].is<const char *>()) {
        r.has_name = true;
        strlcpy(r.name, p["subtask_name"].as<const char *>(), sizeof(r.name));
    }
    if (!p["subtask_id"].isNull()) {
        r.has_task = true;
        if (p["subtask_id"].is<const char *>()) {
            strlcpy(r.task, p["subtask_id"].as<const char *>(), sizeof(r.task));
        } else {
            snprintf(r.task, sizeof(r.task), "%lld", p["subtask_id"].as<long long>());
        }
    }
    JsonArrayConst mapping = p["mapping"];
    if (!mapping.isNull()) {
        r.has_mapping = true;
        for (JsonVariantConst v : mapping) {
            if (r.mapping_count >= core::job::kMaxFilaments) break;
            const int m = to_int(v);
            r.mapping[r.mapping_count++] = (m < 0 || m > 0xFFFF) ? core::job::kNoSlot : static_cast<uint16_t>(m);
        }
    }
    if (!p["mc_percent"].isNull()) r.percent = to_int(p["mc_percent"]);
    if (!p["plate_idx"].isNull()) r.plate_idx = to_int(p["plate_idx"]);
    if (!p["layer_num"].isNull()) r.layer = to_int(p["layer_num"]);
    usage::on_report(printer, r);
}

// --- MQTT --------------------------------------------------------------------

std::atomic<uint32_t> g_seq{20000};            // sequence_id of the write commands (>=2000 for signed commands)

void set_link(Conn &cn, state::PrinterLink link)
{
    state::update_printer(cn.index, [&](state::Printer &p) { p.link = link; });
}

void set_error(Conn &cn, const char *reason)
{
    state::update_printer(cn.index, [&](state::Printer &p) { strlcpy(p.last_error, reason, sizeof(p.last_error)); });
}

void on_data(Conn &cn, const esp_mqtt_event_t *ev)
{
    if (ev->total_data_len <= 0 || static_cast<size_t>(ev->total_data_len) > kMaxMessage) {
        return;
    }
    const size_t total = ev->total_data_len;
    if (ev->current_data_offset == 0) {
        if (cn.buf_cap < total) {
            heap_caps_free(cn.buf);
            cn.buf = static_cast<char *>(heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            cn.buf_cap = cn.buf != nullptr ? total : 0;
        }
        cn.buf_len = 0;
    }
    if (cn.buf == nullptr || static_cast<size_t>(ev->current_data_offset) != cn.buf_len ||
        cn.buf_len + ev->data_len > cn.buf_cap) {
        return;
    }
    memcpy(cn.buf + cn.buf_len, ev->data, ev->data_len);
    cn.buf_len += ev->data_len;
    cn.last_rx_us = esp_timer_get_time();
    if (cn.buf_len == total) {
        apply_report(cn, cn.buf, cn.buf_len);
#if CONFIG_SPULWART_DEV_API
        if (total >= kFullReportMin) keep_full_report(cn.buf, cn.buf_len);
        keep_cali_reply(cn.buf, cn.buf_len);
#endif
    }
}

void on_mqtt(void *arg, esp_event_base_t, int32_t id, void *data)
{
    Conn &cn = *static_cast<Conn *>(arg);
    auto *ev = static_cast<esp_mqtt_event_t *>(data);
    switch (static_cast<esp_mqtt_event_id_t>(id)) {
    case MQTT_EVENT_CONNECTED: {
        ESP_LOGI(TAG, "Printer connected");
        events::add(events::Kind::PrinterUp, {.printer = cn.index});
        diag::mark("mqtt_connected");
        cn.auth_failed = false;
        if (!cn.trust.pinned && cn.trust.seen) {
            {
                std::lock_guard<std::mutex> lock(cn.config_mutex);   // files_access reads the pin
                memcpy(cn.trust.pin, cn.trust.seen_fp, sizeof(cn.trust.pin));
                cn.trust.pinned = true;
            }
            settings::set_blob(settings::printer_key(settings::kPrinterPin, cn.index).c_str(), cn.trust.pin, sizeof(cn.trust.pin));
            ESP_LOGI(TAG, "Printer certificate stored");
        }
        esp_mqtt_client_subscribe(ev->client, cn.report_topic.c_str(), 0);
        static const char kPushAll[] =
            R"({"pushing":{"sequence_id":"1","command":"pushall","version":1,"push_target":1}})";
        esp_mqtt_client_publish(ev->client, cn.request_topic.c_str(), kPushAll, 0, 0, 0);
        {
            std::lock_guard<std::mutex> lock(cn.client_mutex);
            cn.client = ev->client;
        }
        cn.connected = true;
        cn.last_rx_us = esp_timer_get_time();
        cn.sign.reset();   // the mode may have been changed in the meantime: the first report tells
        state::update_printer(cn.index, [&cn](state::Printer &p) {
            p.sign_need = cn.sign.need();
            p.can_write = printer::can_write(cn.index);
            p.link = state::PrinterLink::Online;
            p.connects++;
            p.online_since_us = esp_timer_get_time();
            // Switching off the smart plug depends on these being correct: only valid again after a report.
            p.job_fresh = p.updating = false;
            p.nozzle_c = p.bed_c = p.chamber_c = -1;
            for (int16_t &t : p.ext_temp) t = -1;
            p.nozzle_target = p.bed_target = p.chamber_target = 0;
            for (int16_t &t : p.ext_target) t = 0;
        });
        xTaskNotify(cn.task, kNotifyConnected, eSetBits);
        break;
    }
    case MQTT_EVENT_SUBSCRIBED:
        cn.last_rx_us = esp_timer_get_time();
        state::update_printer(cn.index, [](state::Printer &p) { p.heartbeat_acks++; });
        break;
    case MQTT_EVENT_DISCONNECTED: {
        {
            std::lock_guard<std::mutex> lock(cn.client_mutex);
            cn.client = nullptr;
        }
        const bool was_connected = cn.connected.exchange(false);
        if (was_connected) {
            ESP_LOGW(TAG, "Printer disconnected");
            events::add(events::Kind::PrinterDown, {.printer = cn.index});
            state::update_printer(cn.index, [](state::Printer &p) { p.disconnects++; });
            if (cn.silence_abort.exchange(false)) {
                set_error(cn, "silence");
            } else if (cn.last_tls_err != ESP_OK) {
                set_error(cn, "transport");
            } else {
                set_error(cn, "closed");
            }
        }
        xTaskNotify(cn.task, kNotifyDisconnected, eSetBits);
        break;
    }
    case MQTT_EVENT_ERROR:
        if (ev->error_handle == nullptr) {
            break;
        }
        if (ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            cn.auth_failed = true;
            set_error(cn, "refused");
        } else if (ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            cn.last_tls_err = ev->error_handle->esp_tls_last_esp_err;
            if (!cn.connected) {
                set_error(cn, cn.trust.mismatch ? "certificate" : "connect_failed");
            }
        }
        break;
    case MQTT_EVENT_DATA:
        on_data(cn, ev);
        break;
    default:
        break;
    }
}

// Call with config_mutex held.
Config load_config(Conn &cn)
{
    const auto get = [&](const char *key) { return settings::get_str(settings::printer_key(key, cn.index).c_str()); };
    Config c;
    c.name = get(settings::kPrinterName);
    c.host = get(settings::kPrinterHost);
    c.serial = get(settings::kPrinterSerial);
    c.code = get(settings::kPrinterCode);
    cn.trust.pinned = settings::get_blob(settings::printer_key(settings::kPrinterPin, cn.index).c_str(), cn.trust.pin,
                                         sizeof(cn.trust.pin));
    cn.trust.seen = false;
    cn.trust.mismatch = false;
    return c;
}

void load_slicer()
{
    std::lock_guard<std::mutex> lock(g_slicer_mutex);
    g_slicer.cert = settings::get_str(settings::kSlicerCert);
    g_slicer.key = settings::get_str(settings::kSlicerKey);
    g_slicer.crl = settings::get_str(settings::kSlicerCrl);
    g_have_key = !g_slicer.cert.empty() && !g_slicer.key.empty();
    g_have_crl = !g_slicer.crl.empty();
}

// Waits up to `seconds` seconds. true if a reload was requested in the meantime.
bool sleep_or_reload(int seconds)
{
    uint32_t bits = 0;
    const TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(seconds * 1000);
    while (true) {
        const TickType_t now = xTaskGetTickCount();
        if (static_cast<int32_t>(until - now) <= 0) return false;
        if (xTaskNotifyWait(0, kNotifyReload, &bits, until - now) == pdTRUE && (bits & kNotifyReload)) {
            return true;
        }
    }
}

// While the printer's smart plug is off, nobody can answer: no attempts to connect until it is on again.
// The plug itself is asked all the time (plug.cpp), so switching it on elsewhere is noticed as well; if it
// does not answer, or without a plug, everything goes on as usual. true = reload the settings.
bool wait_for_power(Conn &cn)
{
    if (!plug::cut_off(cn.index)) return false;
    ESP_LOGI(TAG, "Printer %d has no power, waiting for its smart plug", cn.index + 1);
    set_link(cn, state::PrinterLink::Offline);
    while (plug::cut_off(cn.index)) {
        // What the schedule for drying needs to switch the printer on, and what is left of the last print.
        usage::poll(cn.index);
        autodry::poll(cn.index);
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(kHeartbeatS * 1000));
        if (bits & kNotifyReload) return true;
    }
    ESP_LOGI(TAG, "Printer %d: connecting again", cn.index + 1);
    return false;
}

// Installs the app certificate chain (3 PEMs) + CRL in the trust store, which is empty
// after a printer reboot, so that signed write commands are accepted without
// Bambu Studio having to run. Sent unsigned (it only bootstraps the trust),
// idempotent, and sent again on every connect. Protocol derived from
// public documentation (OBN §10.2/§8.4.7); the keys are never logged.
bool install_app_cert(Conn &cn)
{
    std::string cert, crl;
    {
        std::lock_guard<std::mutex> lock(g_slicer_mutex);
        cert = g_slicer.cert;
        crl = g_slicer.crl;
    }
    if (cert.empty() || crl.empty()) return false;   // no installation without a CRL
    JsonDocument doc(json_alloc());
    JsonObject s = doc["security"].to<JsonObject>();
    s["command"] = "app_cert_install";
    s["sequence_id"] = std::to_string(g_seq.fetch_add(1));
    s["app_cert"] = cert;   // leaf + intermediate + application_root (3 PEMs)
    s["crl"] = crl;         // one X509 CRL
    s["c_type"] = "studio";
    s["c_capability"] = 1;
    std::string out;
    serializeJson(doc, out);
    if (!publish(cn, out)) return false;
    ESP_LOGI(TAG, "app_cert_install sent (%u bytes)", static_cast<unsigned>(out.size()));
    return true;
}

void run_connection(Conn &cn, const Config &c)
{
    cn.report_topic = "device/" + c.serial + "/report";
    cn.request_topic = "device/" + c.serial + "/request";
    for (int i = 0; i < kAskPlugS && plug::asking(cn.index); i++) {
        if (sleep_or_reload(1)) return;
    }
    if (wait_for_power(cn)) return;

    char client_id[24];
    snprintf(client_id, sizeof(client_id), "spulwart-%08lx", static_cast<unsigned long>(esp_random()));

    esp_mqtt_client_config_t cfg = {};
    cfg.broker.address.hostname = c.host.c_str();
    cfg.broker.address.port = 8883;
    cfg.broker.address.transport = MQTT_TRANSPORT_OVER_SSL;
    cfg.broker.verification.crt_bundle_attach = kMqttAttach[cn.index];
    cfg.credentials.username = "bblp";
    cfg.credentials.client_id = client_id;
    cfg.credentials.authentication.password = c.code.c_str();
    // No TLS client certificate: the LAN connection authenticates with the user
    // "bblp" + access code. Write authorization is handled entirely in the
    // application layer (install_app_cert() fills the trust store, every write command
    // is signed by build_signed_envelope()). Presenting the slicer certificate as the TLS
    // client identity as well would be the same identity as Bambu Studio and
    // leads to a client conflict ("Retrieving printer information…" in Studio).
    cfg.session.disable_keepalive = true;   // see kHeartbeatS
    cfg.network.tcp_keep_alive_cfg.keep_alive_enable = true;
    cfg.network.tcp_keep_alive_cfg.keep_alive_idle = 15;
    cfg.network.tcp_keep_alive_cfg.keep_alive_interval = 5;
    cfg.network.tcp_keep_alive_cfg.keep_alive_count = 3;
    cfg.network.timeout_ms = 10000;
    cfg.network.disable_auto_reconnect = true;
    cfg.buffer.size = 8192;
    cfg.buffer.out_size = 1024;
    cfg.task.stack_size = 10240;
    cfg.task.priority = 5;

    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&cfg);
    if (client == nullptr) {
        ESP_LOGE(TAG, "MQTT not initialized");
        sleep_or_reload(kMaxBackoffS);
        return;
    }
    esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, on_mqtt, &cn);
    cn.connected = false;
    cn.silence_abort = false;
    cn.last_tls_err = ESP_OK;
    set_link(cn, state::PrinterLink::Connecting);
    diag::mark("mqtt_start");
    esp_mqtt_client_start(client);

    int backoff = kMinBackoffS;
    for (;;) {
        uint32_t bits = 0;
        if (xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(kHeartbeatS * 1000)) != pdTRUE) {
            usage::poll(cn.index);
            autodry::poll(cn.index);
            // Time for a heartbeat
            if (cn.connected) {
                if (esp_timer_get_time() - cn.last_rx_us > kSilenceLimitUs) {
                    ESP_LOGW(TAG, "Printer is silent, reconnecting");
                    cn.silence_abort = true;
                    esp_mqtt_client_disconnect(client);
                } else {
                    esp_mqtt_client_subscribe(client, cn.report_topic.c_str(), 0);
                }
            }
            continue;
        }
        if (bits & kNotifyUsage) {
            usage::poll(cn.index);
            autodry::poll(cn.index);
        }
        if (bits & kNotifyReload) break;
        if ((bits & kNotifyPowerOff) && cn.connected) {
            // Without power the printer does not sign off: don't wait for the silence timeout.
            cn.silence_abort = true;
            esp_mqtt_client_disconnect(client);
        }
        if (bits & kNotifyConnected) {
            backoff = kMinBackoffS;
            install_app_cert(cn);   // fill the trust store after a (re)connect
        }
        if (!(bits & kNotifyDisconnected)) continue;

        int wait_s = backoff;
        if (cn.trust.mismatch) {
            // Different certificate than the stored one: don't try again until the user
            // resets the trust or changes the settings.
            ESP_LOGW(TAG, "Printer certificate differs from the stored one");
            set_link(cn, state::PrinterLink::TrustMismatch);
            uint32_t b = 0;
            while (!(b & kNotifyReload)) {
                b = 0;
                if (xTaskNotifyWait(0, UINT32_MAX, &b, pdMS_TO_TICKS(60000)) != pdTRUE) autodry::poll(cn.index);   // switches off what it switched on
            }
            break;
        }
        if (cn.auth_failed) {
            set_link(cn, state::PrinterLink::AuthFailed);
            wait_s = kAuthBackoffS;
        } else {
            set_link(cn, net::connected() ? state::PrinterLink::Offline : state::PrinterLink::WaitingForNetwork);
            backoff = std::min(backoff * 2, kMaxBackoffS);
        }
        // Also while the printer is off: the schedule for drying may switch it on.
        usage::poll(cn.index);
        autodry::poll(cn.index);
        // Just switched on: the printer needs about a minute, then it should connect quickly.
        if (esp_timer_get_time() < cn.hurry_until_us) wait_s = std::min(wait_s, kHurryS);
        if (!plug::cut_off(cn.index) && sleep_or_reload(wait_s)) break;
        if (plug::cut_off(cn.index)) {
            if (wait_for_power(cn)) break;
            backoff = kMinBackoffS;
        }
        while (!net::connected()) {
            if (sleep_or_reload(2)) goto done;
        }
        set_link(cn, state::PrinterLink::Connecting);
        cn.last_tls_err = ESP_OK;
        esp_mqtt_client_reconnect(client);
    }
done:
    {
        std::lock_guard<std::mutex> lock(cn.client_mutex);
        cn.client = nullptr;
    }
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
}

void task(void *arg)
{
    Conn &cn = *static_cast<Conn *>(arg);
    bool first = true;
    for (;;) {
        load_slicer();
        const std::string serial_before = cn.config.serial;
        {
            std::lock_guard<std::mutex> lock(cn.config_mutex);   // load_config also sets cn.trust
            cn.config = load_config(cn);
        }
        const bool replaced = !serial_before.empty() && cn.config.complete() && cn.config.serial != serial_before;
        cn.sign.reset();
        state::set_configured(cn.index, cn.config.complete());
        const bool hide = settings::get_str(settings::printer_key(settings::kHideExternal, cn.index).c_str()) == "1";
        static const state::Printer empty;   // about 2 KB: not on the stack
        state::update_printer(cn.index, [&](state::Printer &p) {
            p = empty;
            const std::string &n = cn.config.name.empty() ? cn.config.serial : cn.config.name;
            strlcpy(p.name, n.c_str(), sizeof(p.name));
            p.can_write = g_have_key;
            p.hide_external = hide;
        });
        if (replaced) ESP_LOGW(TAG, "Another printer under number %d: slots, job, history and drying forgotten", cn.index + 1);
        if (!cn.config.complete() || replaced) {
            if (cn.index > 0 || replaced) {
                // Removed, or a different serial number: whatever was stored for its slots no longer belongs
                // to anything, and nothing may dry or switch by itself on a printer it was not set up for.
                ams::forget_printer(cn.index);
                bambu::forget_printer(cn.index);
                cali::forget_printer(cn.index);
                usage::forget_printer(cn.index);
                autodry::forget_printer(cn.index);
            }
        }
        if (!cn.config.complete()) {
            set_link(cn, state::PrinterLink::NotConfigured);
            uint32_t bits = 0;
            while (!(bits & kNotifyReload)) xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);
            continue;
        }
        set_link(cn, state::PrinterLink::WaitingForNetwork);
        bool reload = false;
        while (!net::wait_connected(pdMS_TO_TICKS(1000))) {
            uint32_t bits = 0;
            if (xTaskNotifyWait(0, kNotifyReload, &bits, 0) == pdTRUE && (bits & kNotifyReload)) {
                reload = true;
                break;
            }
        }
        // Stagger the connections after startup: every TLS setup temporarily needs a lot of memory.
        if (!reload && first && cn.index > 0) reload = sleep_or_reload(cn.index * 8);
        first = false;
        if (!reload) {
            run_connection(cn, cn.config);
        }
    }
}

bool start_task(Conn &cn)
{
    static std::mutex one;
    std::lock_guard<std::mutex> lock(one);
    if (cn.task != nullptr) return true;
    return xTaskCreatePinnedToCore(task, "printer", 6144, &cn, 5, &cn.task, 0) == pdPASS;
}

struct TrayWrite {
    uint16_t slot;
    char type[24];
    char idx[12];
    uint32_t rgb;
    int temp_min, temp_max;
};
struct DryWrite {
    int unit;
    int temp, hours;     // temp 0 = stop
    char filament[16];   // material with the lowest limit
};
// A job for write_task: set a slot, control the print, dry filament.
struct Write {
    enum class Kind : uint8_t { Tray, Job, CaliGet, CaliSel, Dry, Repeat } kind;
    int printer = 0;
    TrayWrite tray = {};
    core::jobctl::Action action = {};
    CaliQuery cali = {};
    CaliSelect select = {};
    DryWrite dry = {};
};
QueueHandle_t g_writes = nullptr;
void write_task(void *);

}  // namespace

void start()
{
    // Register all of them first, starting with the first one: otherwise the display would briefly show another.
    for (int i = 0; i < state::kMaxPrinters; i++) {
        g_conn[i].index = i;
        std::lock_guard<std::mutex> lock(g_conn[i].config_mutex);
        g_conn[i].config = load_config(g_conn[i]);
        state::set_configured(i, g_conn[i].config.complete());
    }
    if (safemode::active()) return;   // configured, but never connected
    for (int i = 0; i < state::kMaxPrinters; i++) {
        // Further printers only cost memory if they are configured.
        if (i > 0 && settings::get_str(settings::printer_key(settings::kPrinterHost, i).c_str()).empty()) continue;
        if (!start_task(g_conn[i])) ESP_LOGE(TAG, "Task for printer %d not started", i + 1);
    }
    // Signing and sending need about 5 KB of stack (measured), and sending can wait for the network: neither belongs
    // in the caller's task (display, MQTT, web). No NVS/flash here, the stack is in PSRAM.
    // Not bound to a core: a signature is up to a second of pure computing. Bound to core 0, next to Wi-Fi and
    // web server, it took the idle task's last time there under load, and the watchdog restarted the device.
    g_writes = xQueueCreate(8, sizeof(Write));
    if (g_writes == nullptr || xTaskCreatePinnedToCoreWithCaps(write_task, "prn_write", 12288, nullptr, 4, nullptr,
                                                               tskNO_AFFINITY, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "Write task not started");
    }
}

void reload(int printer)
{
    for (Conn &cn : g_conn) {
        if (printer >= 0 && cn.index != printer) continue;
        if (cn.task != nullptr) {
            xTaskNotify(cn.task, kNotifyReload, eSetBits);
        } else if (printer >= 0 && !safemode::active() && !start_task(cn)) {
            ESP_LOGE(TAG, "Task for printer %d not started", printer + 1);
        }
    }
}

void power_changed(int printer, bool on)
{
    Conn *cn = conn(printer);
    if (cn == nullptr || cn->task == nullptr) return;
    if (on) cn->hurry_until_us = esp_timer_get_time() + kHurryUs;
    xTaskNotify(cn->task, on ? kNotifyPowerOn : kNotifyPowerOff, eSetBits);
}

void notify_usage(int printer)
{
    if (Conn *cn = conn(printer); cn != nullptr && cn->task != nullptr) xTaskNotify(cn->task, kNotifyUsage, eSetBits);
}

void reset_trust(int printer)
{
    if (!state::valid_printer(printer)) return;
    settings::erase(settings::printer_key(settings::kPrinterPin, printer).c_str());
    reload(printer);
}

bool can_write(int printer)
{
    const Conn *cn = conn(printer);
    return cn != nullptr && (g_have_key || cn->sign.need() == core::signing::Need::Open);
}

namespace {
// Publishes a command on the request topic if the printer is connected.
bool publish(Conn &cn, const std::string &json)
{
    std::lock_guard<std::mutex> lock(cn.client_mutex);
    if (cn.client == nullptr) return false;
    const int id = esp_mqtt_client_publish(cn.client, cn.request_topic.c_str(), json.c_str(),
                                           static_cast<int>(json.size()), 0, 0);
    return id >= 0;
}

// --- Signature for cloud mode -----------------------------------------------
// A printer with active authorization control (cloud, no Developer Mode)
// accepts write commands only if the command is signed. The signed
// command carries a header object:
//   header.sign_ver    "v1.0"
//   header.sign_alg    "RSA_SHA256"
//   header.sign_string RSA signature (PKCS#1 v1.5), base64
//   header.cert_id     serial no. (hex, lowercase) ‖ issuer (RFC4514), no separator
//   header.payload_len UTF-8 length of the signed string
// What gets signed is the byte string {"print":<print_text>}, and EXACTLY these bytes
// also go over the wire (after the header): no canonicalization, the printer
// checks byte for byte. Protocol derived from public documentation (OBN §10.4),
// independent implementation; the key is never logged.

// cert_id = serial number (hex, lowercase) ‖ issuer (RFC4514), no separator.
std::string compute_cert_id(const std::string &cert_pem)
{
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    std::string id;
    if (mbedtls_x509_crt_parse(&crt, reinterpret_cast<const unsigned char *>(cert_pem.c_str()),
                               cert_pem.size() + 1) == 0) {
        size_t i = (crt.serial.len > 1 && crt.serial.p[0] == 0x00) ? 1 : 0;  // drop the DER padding byte
        static const char H[] = "0123456789abcdef";
        for (; i < crt.serial.len; i++) {
            id.push_back(H[crt.serial.p[i] >> 4]);
            id.push_back(H[crt.serial.p[i] & 0x0F]);
        }
        char issuer[256];
        int n = mbedtls_x509_dn_gets(issuer, sizeof(issuer), &crt.issuer);
        if (n > 0) id.append(issuer, static_cast<size_t>(n));
    }
    mbedtls_x509_crt_free(&crt);
    return id;
}

// Builds the signed wire envelope from the already serialized print value.
// An empty return string = error.
std::string build_signed_envelope(const std::string &print_text)
{
    std::string cert, key;
    {
        std::lock_guard<std::mutex> lock(g_slicer_mutex);
        cert = g_slicer.cert;
        key = g_slicer.key;
    }
    if (cert.empty() || key.empty()) return {};

    const std::string to_sign = "{\"print\":" + print_text + "}";

    psa_crypto_init();   // idempotent; PSA is already used in the project
    unsigned char hash[32];
    size_t hash_len = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const unsigned char *>(to_sign.data()),
                         to_sign.size(), hash, sizeof(hash), &hash_len) != PSA_SUCCESS ||
        hash_len != sizeof(hash)) {
        return {};
    }

    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    std::string env;
    unsigned char sig[MBEDTLS_PK_SIGNATURE_MAX_SIZE];
    size_t sig_len = 0;
    if (mbedtls_pk_parse_key(&pk, reinterpret_cast<const unsigned char *>(key.c_str()),
                             key.size() + 1, nullptr, 0) == 0 &&
        mbedtls_pk_sign(&pk, MBEDTLS_MD_SHA256, hash, sizeof(hash), sig, sizeof(sig),
                        &sig_len) == 0) {
        size_t b64_len = 0;
        mbedtls_base64_encode(nullptr, 0, &b64_len, sig, sig_len);
        std::string sign_string(b64_len, '\0');
        if (mbedtls_base64_encode(reinterpret_cast<unsigned char *>(sign_string.data()),
                                  sign_string.size(), &b64_len, sig, sig_len) == 0) {
            sign_string.resize(b64_len);
            JsonDocument hdr(json_alloc());
            hdr["sign_ver"] = "v1.0";
            hdr["sign_alg"] = "RSA_SHA256";
            hdr["sign_string"] = sign_string;
            hdr["cert_id"] = compute_cert_id(cert);
            hdr["payload_len"] = to_sign.size();
            std::string header_text;
            serializeJson(hdr, header_text);
            env = "{\"header\":" + header_text + ",\"print\":" + print_text + "}";
        }
    }
    mbedtls_pk_free(&pk);
    if (!key.empty()) {   // wipe the key from the local buffer
        volatile char *kp = key.data();
        for (size_t i = 0; i < key.size(); i++) kp[i] = 0;
    }
    return env;
}
}  // namespace

namespace {
// Sends a finished print command (only in write_task). If the printer requires no signature
// (Developer Mode), it is sent as is, otherwise signed. The print value is serialized exactly
// once: the same bytes are signed and go over the wire (the printer checks byte for byte).
bool send_text(Conn *cn, const std::string &print_text)
{
    if (cn->sign.need() == core::signing::Need::Open) {
        ESP_LOGI(TAG, "Command without a signature (Developer Mode)");
        return publish(*cn, "{\"print\":" + print_text + "}");
    }
    const std::string env = build_signed_envelope(print_text);
    if (env.empty()) {
        ESP_LOGE(TAG, "Signing failed, command not sent");
        return false;
    }
    return publish(*cn, env);
}

// group: core::signing::Repeat::Group. Remembered before sending: the reply can be faster than this task.
bool send_print(int printer, JsonObjectConst p, int group)
{
    Conn *cn = conn(printer);
    if (cn == nullptr) return false;
    std::string text;
    serializeJson(p, text);
    {
        std::lock_guard<std::mutex> lock(cn->repeat_mutex);
        cn->repeat.sent(to_int(p["sequence_id"]), group, text, esp_timer_get_time() / 1'000'000);
    }
    return send_text(cn, text);
}

// Sends the certificate and then what the printer refused because of it (send_again).
void repeat_refused(Conn &cn)
{
    if (install_app_cert(cn)) vTaskDelay(pdMS_TO_TICKS(kCertSettleMs));
    for (;;) {
        core::signing::Repeat::Item item;
        {
            std::lock_guard<std::mutex> lock(cn.repeat_mutex);
            if (!cn.repeat.take(item)) return;
        }
        JsonDocument doc(json_alloc());
        if (deserializeJson(doc, item.text)) continue;
        const std::string command = doc["command"] | "";
        const int seq = static_cast<int>(g_seq.fetch_add(1));
        doc["sequence_id"] = std::to_string(seq);   // a new number, so that it is not taken for a duplicate
        item.text.clear();
        serializeJson(doc, item.text);
        const std::string text = item.text;
        {
            std::lock_guard<std::mutex> lock(cn.repeat_mutex);
            cn.repeat.again(seq, std::move(item));
        }
        if (!send_text(&cn, text) && is_write_reply(command.c_str())) set_cmd_result(cn.index, command.c_str(), "not_sent");
    }
}

bool send_job(int printer, core::jobctl::Action a)
{
    JsonDocument doc(json_alloc());
    JsonObject p = doc["print"].to<JsonObject>();
    p["command"] = core::jobctl::name(a);
    p["sequence_id"] = std::to_string(g_seq.fetch_add(1));
    p["param"] = "";
    ESP_LOGI(TAG, "Print: %s", core::jobctl::name(a));
    // QoS 0 like all commands: if the printer does not acknowledge QoS 1 (it does not answer
    // PINGREQ either), the client would repeat "resume" or "pause".
    return send_print(printer, p, core::signing::Repeat::kJob);
}

// Request the table of K values (read only, but sent like a write command). Empty
// filament_id = all profiles for this nozzle diameter; the printer responds with the same
// command name and the list "filaments". Source: public bug reports from the community
// (ScadBuddy 9268, bambuddy 1164/3828), structure of the response measured on the H2C.
bool send_cali_get(int printer, const CaliQuery &q)
{
    JsonDocument doc(json_alloc());
    JsonObject p = doc["print"].to<JsonObject>();
    p["command"] = "extrusion_cali_get";
    p["sequence_id"] = std::to_string(g_seq.fetch_add(1));
    p["filament_id"] = q.filament;
    p["nozzle_diameter"] = q.diameter;
    if (q.extruder >= 0) p["extruder_id"] = q.extruder;
    if (q.nozzle[0] != '\0') p["nozzle_id"] = q.nozzle;
    return send_print(printer, p, core::signing::Repeat::kNone);
}

// Select the K profile of a slot. Structure based on public bug reports from the community
// (bambino 315/470): tray_id counts across all AMS, slot_id within the AMS; cali_idx in the report shows if it worked.
bool send_cali_sel(const CaliSelect &s)
{
    int ams_id = core::slot::unit_of(s.slot), slot_id = core::slot::tray_of(s.slot);
    if (core::slot::external(s.slot)) {
        state::Tray t;
        if (!ams::tray(s.slot, t) || t.id < 0) return false;
        ams_id = t.id;
        slot_id = 0;
    }
    JsonDocument doc(json_alloc());
    JsonObject p = doc["print"].to<JsonObject>();
    p["command"] = "extrusion_cali_sel";
    p["sequence_id"] = std::to_string(g_seq.fetch_add(1));
    p["ams_id"] = ams_id;
    p["tray_id"] = core::cali::tray_id(ams_id, slot_id);
    p["slot_id"] = ams_id >= 128 ? 0 : slot_id;
    p["cali_idx"] = s.idx;
    p["filament_id"] = s.filament;
    p["nozzle_diameter"] = s.diameter;
    ESP_LOGI(TAG, "Slot %04x <- K profile %d", s.slot, s.idx);
    return send_print(core::slot::printer_of(s.slot), p, core::signing::Repeat::kProfile + s.slot);
}

bool send_tray(const TrayWrite &w)
{
    const uint16_t slot = w.slot;
    int ams_id = core::slot::unit_of(slot);
    int tray_id = core::slot::tray_of(slot);
    const bool external = core::slot::external(slot);
    if (external) {
        // External spool holders: ams_id is the number from the report (254/255), tray_id is always 254.
        state::Tray t;
        if (!ams::tray(slot, t) || t.id < 0) return false;
        ams_id = t.id;
        tray_id = 254;
    }
    char color[9];
    snprintf(color, sizeof(color), "%06lX%s", static_cast<unsigned long>(w.rgb & 0xFFFFFF), "FF");
    JsonDocument doc(json_alloc());
    JsonObject p = doc["print"].to<JsonObject>();
    p["command"] = "ams_filament_setting";
    p["sequence_id"] = std::to_string(g_seq.fetch_add(1));
    p["ams_id"] = ams_id;
    p["tray_id"] = tray_id;
    if (external) p["slot_id"] = 0;
    p["tray_info_idx"] = w.idx;
    p["tray_color"] = color;
    p["nozzle_temp_min"] = w.temp_min;
    p["nozzle_temp_max"] = w.temp_max;
    p["tray_type"] = w.type;
    char name[16];
    ams::slot_name(slot, name, sizeof(name));
    ESP_LOGI(TAG, "%s <- %s", name, w.type);
    return send_print(core::slot::printer_of(slot), p, core::signing::Repeat::kTray + slot);
}

// Start or stop drying. Structure based on public reports from the community (ha-bambulab
// 1448, 1997, 2052): without filament and close_power_conflict, newer printer firmware silently
// ignores the command. cooling_temp is the value used throughout there.
bool send_dry(int printer, const DryWrite &w)
{
    const bool on = w.temp > 0;
    JsonDocument doc(json_alloc());
    JsonObject p = doc["print"].to<JsonObject>();
    p["command"] = kDryCommand;
    p["sequence_id"] = std::to_string(g_seq.fetch_add(1));
    p["ams_id"] = w.unit;
    p["mode"] = on ? 1 : 0;
    p["filament"] = w.filament;
    p["temp"] = w.temp;
    p["cooling_temp"] = on ? 45 : 40;
    p["duration"] = on ? w.hours : 0;
    p["humidity"] = 0;
    p["rotate_tray"] = false;          // rotate only with retracted filament: not tested
    p["close_power_conflict"] = false;
    char name[16];
    ams::unit_name(w.unit, name, sizeof(name));
    ESP_LOGI(TAG, "%s: drying at %d degrees, %d h", name, w.temp, w.hours);
    return send_print(printer, p, core::signing::Repeat::kDry);
}

void write_task(void *)
{
    static Write w = {.kind = Write::Kind::Tray};
    for (;;) {
        if (xQueueReceive(g_writes, &w, portMAX_DELAY) != pdTRUE) continue;
        // If it was not sent, there is no response from the printer: report it ourselves.
        if (w.kind == Write::Kind::Repeat) {
            if (Conn *cn = conn(w.printer); cn != nullptr) repeat_refused(*cn);
        } else if (w.kind == Write::Kind::CaliGet) {
            if (!send_cali_get(w.printer, w.cali)) ESP_LOGW(TAG, "K values: query not sent");
        } else if (w.kind == Write::Kind::CaliSel) {
            if (!send_cali_sel(w.select)) set_cmd_result(w.printer, "extrusion_cali_sel", "not_sent");
        } else if (w.kind == Write::Kind::Tray) {
            if (!send_tray(w.tray)) set_cmd_result(w.printer, "ams_filament_setting", "not_sent");
        } else if (w.kind == Write::Kind::Dry) {
            if (!send_dry(w.printer, w.dry)) set_cmd_result(w.printer, kDryCommand, "not_sent");
        } else if (!send_job(w.printer, w.action)) {
            set_cmd_result(w.printer, core::jobctl::name(w.action), "not_sent");
        }
    }
}
// Queue a job if the printer is connected and write access is set up.
bool enqueue(const Write &w)
{
    const Conn *cn = conn(w.printer);
    if (g_writes == nullptr || cn == nullptr || !cn->connected || !can_write(w.printer)) return false;
    return xQueueSend(g_writes, &w, 0) == pdTRUE;
}
bool queue_repeat(int printer)
{
    static Write w = {.kind = Write::Kind::Repeat};   // under the lock of apply_report; too large for the MQTT task's stack
    w.printer = printer;
    return enqueue(w);
}
}  // namespace

bool set_ams_filament(uint16_t slot, const char *tray_type, uint32_t rgb, int temp_min, int temp_max,
                      const char *info_idx)
{
    Write job = {.kind = Write::Kind::Tray, .printer = core::slot::printer_of(slot)};
    TrayWrite &w = job.tray;
    w.slot = slot;
    strlcpy(w.type, tray_type ? tray_type : "", sizeof(w.type));
    strlcpy(w.idx, info_idx ? info_idx : "", sizeof(w.idx));
    w.rgb = rgb;
    w.temp_min = temp_min;
    w.temp_max = temp_max;
    return enqueue(job);
}

bool request_cali(int printer, const CaliQuery &q)
{
    return enqueue({.kind = Write::Kind::CaliGet, .printer = printer, .cali = q});
}

bool select_cali(const CaliSelect &s)
{
    return enqueue({.kind = Write::Kind::CaliSel, .printer = core::slot::printer_of(s.slot), .select = s});
}

Control job_control(int printer, core::jobctl::Action a)
{
    if (!can_write(printer)) return Control::NoSigning;
    const Conn *cn = conn(printer);
    if (cn == nullptr || !cn->connected) return Control::Offline;
    if (!state::read_printer(printer, [a](const state::Printer &p) { return core::jobctl::allowed(a, p.job_state); })) {
        return Control::NotAllowed;
    }
    return enqueue({.kind = Write::Kind::Job, .printer = printer, .action = a}) ? Control::Sent : Control::Offline;
}

Dry dry_start(int printer, int unit, int temp, int hours)
{
    if (!can_write(printer)) return Dry::NoSigning;
    const Conn *cn = conn(printer);
    if (cn == nullptr || !cn->connected) return Dry::Offline;
    Write w = {.kind = Write::Kind::Dry, .printer = printer, .dry = {.unit = unit, .temp = temp, .hours = hours, .filament = ""}};
    const Dry r = state::read_printer(printer, [&](const state::Printer &p) {
        const state::Unit *u = drying::find(p, unit);
        if (u == nullptr) return Dry::NoUnit;
        const drying::Load load(printer, *u);
        const core::dry::Plan plan = drying::plan(*u, load);
        switch (core::dry::check(plan, temp, hours)) {
        case core::dry::Check::Unsupported: return Dry::Unsupported;
        case core::dry::Check::Range: return Dry::Range;
        case core::dry::Check::TooHot: return Dry::TooHot;
        case core::dry::Check::Ok: break;
        }
        for (size_t i = 0; i < load.count; i++) {
            const core::dry::Loaded &t = load.list[i];
            if (t.material[0] != '\0' && (w.dry.filament[0] == '\0' || t.tray == plan.limit_tray)) strlcpy(w.dry.filament, t.material, sizeof(w.dry.filament));
        }
        return Dry::Sent;
    });
    if (r != Dry::Sent) return r;
    return enqueue(w) ? Dry::Sent : Dry::Offline;
}

Dry dry_stop(int printer, int unit)
{
    if (!can_write(printer)) return Dry::NoSigning;
    if (!state::read_printer(printer, [unit](const state::Printer &p) { return drying::find(p, unit) != nullptr; })) return Dry::NoUnit;
    return enqueue({.kind = Write::Kind::Dry, .printer = printer, .dry = {.unit = unit, .temp = 0, .hours = 0, .filament = ""}}) ? Dry::Sent
                                                                                                                                : Dry::Offline;
}

bool echo_ams_filament(uint16_t slot)
{
    state::Tray t;
    if (!ams::tray(slot, t) || !t.loaded) return false;
    return set_ams_filament(slot, t.material, t.rgb, t.temp_min, t.temp_max, t.info_idx);
}

bool files_access(int printer, std::string &host, std::string &code)
{
    Conn *cn = conn(printer);
    if (cn == nullptr) return false;
    // No NVS access: also called from tasks with a stack in PSRAM (usage),
    // which must not perform flash operations.
    std::lock_guard<std::mutex> lock(cn->config_mutex);
    if (!cn->config.complete() || !cn->trust.pinned) return false;
    memcpy(cn->files_trust.pin, cn->trust.pin, sizeof(cn->files_trust.pin));
    cn->files_trust.pinned = true;
    host = cn->config.host;
    code = cn->config.code;
    return true;
}

TlsAttach files_tls_attach(int printer) { return kFilesAttach[state::valid_printer(printer) ? printer : 0]; }

std::string hms_raw(int printer)
{
    const Conn *cn = conn(printer);
    if (cn == nullptr) return {};
    std::lock_guard<std::mutex> lock(g_hms_raw_mu);
    return cn->hms_raw;
}

#if CONFIG_SPULWART_DEV_API
std::string last_full_report()
{
    std::lock_guard<std::mutex> lock(g_full_mutex);
    return g_full != nullptr ? std::string(g_full, g_full_len) : std::string();
}

uint32_t cali_replies(std::vector<std::string> &out)
{
    std::lock_guard<std::mutex> lock(g_cali_mutex);
    for (uint32_t i = g_cali_seq > kCaliKeep ? g_cali_seq - kCaliKeep : 0; i < g_cali_seq; i++) {
        out.emplace_back(g_cali[i % kCaliKeep], g_cali_len[i % kCaliKeep]);
    }
    return g_cali_seq;
}
#endif

std::string pinned_fingerprint(int printer)
{
    uint8_t pin[32];
    if (!settings::get_blob(settings::printer_key(settings::kPrinterPin, printer).c_str(), pin, sizeof(pin))) {
        return {};
    }
    return to_hex(pin, sizeof(pin));
}

}  // namespace printer
