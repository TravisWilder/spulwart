#include "ha.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#include <ArduinoJson.h>

#include "ams.hpp"
#include "core/ha.hpp"
#include "core/hms.hpp"
#include "core/json_text.hpp"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i18n.hpp"
#include "inventory.hpp"
#include "json_alloc.hpp"
#include "mqtt_client.h"
#include "net.hpp"
#include "safemode.hpp"
#include "settings.hpp"
#include "state.hpp"
#include "psram.hpp"

namespace ha {
namespace {

const char *TAG = "ha";
constexpr uint32_t kNotifyReload = 1u << 0;
constexpr uint32_t kNotifyConnected = 1u << 1;
constexpr uint32_t kNotifyFull = 1u << 2;        // Home Assistant restarted: send everything again
constexpr uint32_t kNotifyRemove = 1u << 3;
constexpr uint32_t kNotifyDisconnected = 1u << 4;
constexpr int kTickMs = 2000;
constexpr int64_t kRefreshUs = 300LL * 1000 * 1000;   // send again after 5 min at the latest

// The task (6 KB of internal RAM) exists only while a broker is configured. g_task_mu is held while it is created
// and while it decides to end, so that no change of the settings gets lost in between.
std::mutex g_task_mu;
TaskHandle_t g_task = nullptr;
std::mutex g_mu;
Status g_status;
std::atomic<bool> g_connected{false};
std::atomic<uint32_t> g_published{0};
std::string g_ha_status_topic;   // "<prefix>/status", set only in the task before the client starts

struct Config {
    std::string host, user, pass, prefix, id, node, base, name, url;
    uint16_t port = core::ha::kDefaultPort;
};

void set_link(Link l, const char *error = nullptr)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_status.link = l;
    if (error != nullptr) {
        strlcpy(g_status.error, error, sizeof(g_status.error));
    } else if (l == Link::Connected || l == Link::Off) {
        g_status.error[0] = '\0';
    }
    if (l == Link::Connected) {
        g_status.connects++;
        g_status.connected_since_us = esp_timer_get_time();
    }
}

void notify(uint32_t bits)
{
    if (g_task != nullptr) xTaskNotify(g_task, bits, eSetBits);
}

void on_mqtt(void *, esp_event_base_t, int32_t id, void *data)
{
    auto *ev = static_cast<esp_mqtt_event_handle_t>(data);
    switch (static_cast<esp_mqtt_event_id_t>(id)) {
        case MQTT_EVENT_CONNECTED:
            g_connected = true;
            set_link(Link::Connected);
            notify(kNotifyConnected);
            break;
        case MQTT_EVENT_DISCONNECTED:
            if (g_connected.exchange(false)) ESP_LOGW(TAG, "Broker disconnected");
            {
                std::lock_guard<std::mutex> lock(g_mu);
                if (g_status.link == Link::Connected) g_status.link = Link::Connecting;
            }
            notify(kNotifyDisconnected);
            break;
        case MQTT_EVENT_DATA:
            // Home Assistant reports "online" after its restart: send discovery again.
            if (ev->topic_len == static_cast<int>(g_ha_status_topic.size()) &&
                memcmp(ev->topic, g_ha_status_topic.data(), ev->topic_len) == 0 && ev->data_len == 6 &&
                memcmp(ev->data, "online", 6) == 0) {
                notify(kNotifyFull);
            }
            break;
        case MQTT_EVENT_ERROR:
            if (ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
                const auto rc = ev->error_handle->connect_return_code;
                const bool auth = rc == MQTT_CONNECTION_REFUSE_BAD_USERNAME || rc == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED;
                set_link(Link::Error, auth ? "auth" : "refused");
                ESP_LOGW(TAG, "Broker refuses (%s)", auth ? "login" : "other reason");
            } else if (ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
                set_link(Link::Error, "connect_failed");
            }
            break;
        default:
            break;
    }
}

Config load_config()
{
    Config c;
    c.host = settings::get_str(settings::kHaHost);
    const int port = atoi(settings::get_str(settings::kHaPort).c_str());
    c.port = (port > 0 && port < 65536) ? static_cast<uint16_t>(port) : core::ha::kDefaultPort;
    c.user = settings::get_str(settings::kHaUser);
    c.pass = settings::get_str(settings::kHaPass);
    c.prefix = settings::get_str(settings::kHaPrefix, core::ha::kDefaultPrefix);
    if (!core::ha::valid_prefix(c.prefix.c_str())) c.prefix = core::ha::kDefaultPrefix;
    c.id = settings::get_str(settings::kHaId);
    if (!core::ha::valid_id(c.id.c_str())) {
        char id[8];
        snprintf(id, sizeof(id), "%06lx", static_cast<unsigned long>(esp_random() & 0xFFFFFF));
        c.id = id;
        settings::set_str(settings::kHaId, c.id);   // kept so that Home Assistant recognizes the device again
    }
    c.node = "spulwart_" + c.id;
    c.base = "spulwart/" + c.id;
    const std::string host = settings::get_str(settings::kHostname, settings::kDefaultHostname);
    c.name = host == settings::kDefaultHostname ? "Spulwart" : "Spulwart " + host;
    c.url = "http://" + host + ".local/";
    return c;
}

// ---- Messages

bool publish(esp_mqtt_client_handle_t client, const std::string &topic, const std::string &payload, bool retain,
             int qos = 0)
{
    const int r = esp_mqtt_client_publish(client, topic.c_str(), payload.data(), static_cast<int>(payload.size()), qos,
                                          retain ? 1 : 0);
    if (r < 0) return false;
    g_published++;
    return true;
}

core::ha::Device device_of(const Config &c)
{
    core::ha::Device d;
    d.node = c.node.c_str();
    d.base = c.base.c_str();
    d.name = c.name.c_str();
    d.version = esp_app_get_description()->version;
    d.url = c.url.c_str();
    return d;
}

std::string serialize(const JsonDocument &doc)
{
    std::string out;
    serializeJson(doc, out);
    return out;
}

void publish_config(esp_mqtt_client_handle_t client, const Config &c, const core::ha::Entity &e)
{
    const core::ha::Device d = device_of(c);
    JsonDocument doc(json_alloc());
    core::ha::config_payload(d, e, i18n::lang() == i18n::Lang::En, doc.to<JsonObject>());
    publish(client, core::ha::config_topic(c.prefix.c_str(), d, e), serialize(doc), true, 1);
}

// State data, in PSRAM (too large for the stack).
struct Work {
    state::Common common;
    state::Printer printers[state::kMaxPrinters];
    std::string last_state;
    std::string last_printer[state::kMaxPrinters];   // separate message from the second printer on
    int64_t last_state_us = 0;
    int32_t last_stable_g = INT32_MIN;
    struct SlotMsg {
        uint16_t slot;
        std::string payload;
    };
    std::vector<SlotMsg> slots;        // last sent
};
Work *g_work = nullptr;

void spool_label(const core::Spool &s, char *out, size_t cap)
{
    snprintf(out, cap, "#%u %s%s%s%s%s", static_cast<unsigned>(s.id), s.material, s.subtype[0] ? " " : "", s.subtype,
             s.brand[0] ? " " : "", s.brand);
}

// Current slots according to the printer, with names.
struct SlotInfo {
    uint16_t slot;
    const state::Tray *tray;
};
std::vector<SlotInfo> current_slots()
{
    std::vector<SlotInfo> out;
    for (int n = 0; n < state::kMaxPrinters; n++) {
        const state::Printer &p = g_work->printers[n];
        for (int u = 0; u < p.unit_count; u++) {
            for (int t = 0; t < p.units[u].tray_count; t++) {
                out.push_back({ams::key(n, p.units[u].id, p.units[u].trays[t].id), &p.units[u].trays[t]});
            }
        }
        for (int i = 0; i < p.external_count; i++) out.push_back({ams::key(n, ams::kExternalUnit, i), &p.external[i]});
    }
    return out;
}

void take_state()
{
    state::read([](const state::Common &s) { g_work->common = s; });
    for (int i = 0; i < state::kMaxPrinters; i++) {
        state::read_printer(i, [i](const state::Printer &p) { g_work->printers[i] = p; });
    }
}

bool online(int printer) { return g_work->printers[printer].link == state::PrinterLink::Online; }

constexpr const char *kNoText = "-";   // placeholder for text sensors without a value

uint32_t spool_of(const std::vector<ams::Entry> &map, uint16_t slot)
{
    for (const ams::Entry &e : map) {
        if (e.slot == slot) return e.spool;
    }
    return 0;
}

// Printer and its active slot. Call without holding the inventory lock.
void put_printer(JsonDocument &doc, int index, const std::vector<ams::Entry> &map)
{
    const state::Printer &p = g_work->printers[index];
    const bool online = p.link == state::PrinterLink::Online;
    JsonObject pr = doc["printer"].to<JsonObject>();
    pr["online"] = online;
    // Text sensors: Home Assistant shows "None" literally there and skips empty values, hence
    // fixed placeholders instead of null (null only for numbers, where it means "unknown").
    if (!online) {
        pr["job_state"] = "OFFLINE";
    } else if (p.job_state[0] != '\0') {
        pr["job_state"] = core::text(p.job_state);
    } else {
        pr["job_state"] = "UNKNOWN";
    }
    if (online && p.job_name[0] != '\0') pr["job_name"] = core::text(p.job_name); else pr["job_name"] = kNoText;
    const bool active = online && (strcmp(p.job_state, "RUNNING") == 0 || strcmp(p.job_state, "PAUSE") == 0 ||
                                   strcmp(p.job_state, "PREPARE") == 0);
    if (active && p.percent >= 0) pr["percent"] = p.percent; else pr["percent"] = nullptr;
    if (active && p.remaining_min >= 0) pr["remaining_min"] = p.remaining_min; else pr["remaining_min"] = nullptr;
    if (active && p.layer >= 0) pr["layer"] = p.layer; else pr["layer"] = nullptr;
    if (active && p.total_layers > 0) pr["total_layers"] = p.total_layers; else pr["total_layers"] = nullptr;
    JsonArray hms = pr["hms"].to<JsonArray>();
    if (online) {
        for (int i = 0; i < p.hms_count; i++) {
            char code[20];
            core::hms::format(p.hms[i], code, sizeof(code));
            JsonObject o = hms.add<JsonObject>();
            o["code"] = code;
            o["level"] = core::hms::level_name(core::hms::level(p.hms[i].code));
        }
    }
    if (online && p.print_error != 0) {
        char err[12];
        core::hms::format_error(p.print_error, err, sizeof(err));
        pr["print_error"] = err;
    } else {
        pr["print_error"] = nullptr;
    }

    JsonObject act = doc["active"].to<JsonObject>();
    const uint16_t slot = online ? p.active_slot : core::slot::kNone;
    act["spool_id"] = nullptr;
    act["remaining_g"] = nullptr;
    if (slot == core::slot::kNone) {
        act["slot"] = kNoText;
        return;
    }
    char name[16];
    ams::slot_name(slot, name, sizeof(name));
    act["slot"] = name;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *sp = inv.find(spool_of(map, slot));
        if (sp == nullptr) return;
        char label[96];
        spool_label(*sp, label, sizeof(label));
        act["spool_id"] = sp->id;
        act["spool"] = label;
        const int32_t r = sp->remaining_g();
        if (r >= 0) act["remaining_g"] = r;
    });
    const state::Tray *t = state::find_tray(p, slot);
    if (t != nullptr && t->loaded) act["material"] = core::text(t->material);
}

// Main message (with the first printer), one per further printer and those of the slots.
void build(const std::vector<SlotInfo> &slots, std::string &state_msg, std::string *printer_msgs,
           std::vector<Work::SlotMsg> &slot_msgs)
{
    const state::Common &s = g_work->common;
    const std::vector<ams::Entry> map = ams::all();
    JsonDocument doc(json_alloc());
    put_printer(doc, 0, map);
    for (int i = 1; i < state::kMaxPrinters; i++) {
        printer_msgs[i].clear();
        if (!state::configured(i)) continue;
        JsonDocument pd(json_alloc());
        put_printer(pd, i, map);
        printer_msgs[i] = serialize(pd);
    }

    // Inventory and slots: a single inventory lock for everything.
    JsonObject invo = doc["inventory"].to<JsonObject>();
    slot_msgs.clear();
    inv::read([&](const core::Inventory &inv) {
        long long rest = 0;
        unsigned count = 0;
        for (const core::Spool &sp : inv.all()) {
            if (sp.archived) continue;
            count += sp.count;
            const int32_t r = sp.remaining_g();
            if (r > 0) rest += static_cast<long long>(r) * sp.count;
        }
        invo["spools"] = count;
        invo["remaining_g"] = rest;

        char name[16], label[96], color[8];
        for (const SlotInfo &si : slots) {
            JsonDocument sd(json_alloc());
            ams::slot_name(si.slot, name, sizeof(name));
            sd["slot"] = name;
            sd["loaded"] = si.tray->loaded;
            if (si.tray->loaded) {
                sd["material"] = core::text(si.tray->material);
                snprintf(color, sizeof(color), "#%06lx", static_cast<unsigned long>(si.tray->rgb & 0xFFFFFF));
                sd["color"] = color;
            }
            const int printer = core::slot::printer_of(si.slot);
            sd["active"] = online(printer) && g_work->printers[printer].active_slot == si.slot;
            const core::Spool *sp = inv.find(spool_of(map, si.slot));
            if (sp != nullptr) {
                spool_label(*sp, label, sizeof(label));
                sd["spool_id"] = sp->id;
                sd["spool"] = label;
                if (sp->color_name[0] != '\0') sd["color_name"] = core::text(sp->color_name);
                const int32_t r = sp->remaining_g();
                if (r >= 0) sd["remaining_g"] = r; else sd["remaining_g"] = nullptr;
                sd["weigh_needed"] = sp->weigh_needed;
            } else {
                sd["spool_id"] = nullptr;
                sd["remaining_g"] = nullptr;
            }
            slot_msgs.push_back({si.slot, serialize(sd)});
        }
    });
    invo["weigh"] = static_cast<unsigned>(inv::weigh_count());

    // Scale: report only stable values (otherwise noise would keep changing the message).
    JsonObject sc = doc["scale"].to<JsonObject>();
    sc["connected"] = s.scale.connected;
    sc["calibrated"] = s.scale.calibrated;
    if (s.scale.connected && s.scale.calibrated) {
        if (s.scale.stable) g_work->last_stable_g = static_cast<int32_t>(lroundf(s.scale.grams));
        if (g_work->last_stable_g != INT32_MIN) sc["grams"] = g_work->last_stable_g; else sc["grams"] = nullptr;
    } else {
        g_work->last_stable_g = INT32_MIN;
        sc["grams"] = nullptr;
    }
    state_msg = serialize(doc);
}

std::vector<uint16_t> g_configured_slots;   // slots whose configuration was sent
// Further printers whose configuration was sent: the name it was sent under.
std::string g_configured_printer[state::kMaxPrinters];
bool g_several = false;                      // slot names include the printer

void remove_printer(esp_mqtt_client_handle_t client, const Config &c, int printer)
{
    if (g_configured_printer[printer].empty()) return;
    const core::ha::Device d = device_of(c);
    static core::ha::PrinterEntity &e = keep<core::ha::PrinterEntity>();
    for (size_t i = 0; i < core::ha::printer_entity_count(); i++) {
        core::ha::printer_entity(i, printer, "", e);
        publish(client, core::ha::config_topic(c.prefix.c_str(), d, e.entity), "", true, 1);
    }
    publish(client, core::ha::state_topic(d, e.entity), "", true, 0);
    g_configured_printer[printer].clear();
    g_work->last_printer[printer].clear();
}

// Further printers are added, renamed or removed.
void sync_printer_configs(esp_mqtt_client_handle_t client, const Config &c)
{
    static core::ha::PrinterEntity &e = keep<core::ha::PrinterEntity>();
    for (int p = 1; p < state::kMaxPrinters; p++) {
        if (!state::configured(p)) {
            remove_printer(client, c, p);
            continue;
        }
        const std::string name = g_work->printers[p].name;
        if (name.empty() || name == g_configured_printer[p]) continue;
        for (size_t i = 0; i < core::ha::printer_entity_count(); i++) {
            core::ha::printer_entity(i, p, name.c_str(), e);
            publish_config(client, c, e.entity);
        }
        g_configured_printer[p] = name;
    }
}

void slot_entity(const Config &c, uint16_t slot, core::ha::Entity &e, char *obj, char *topic, char *name)
{
    // Among the other sensors of a house "B4" alone says nothing: "AMS B4", with several printers "P2 AMS B4".
    char s[12], p[8] = "";
    ams::short_name(slot, s, sizeof(s));
    if (state::several()) snprintf(p, sizeof(p), "P%d ", core::slot::printer_of(slot) + 1);
    snprintf(name, 24, "%s%s%s", p, core::slot::external(slot) ? "" : "AMS ", s);
    e = core::ha::slot_entity(slot, name, obj, 16, topic, 16);
    (void)c;
}

void publish_all_configs(esp_mqtt_client_handle_t client, const Config &c, const std::vector<SlotInfo> &slots)
{
    size_t n = 0;
    const core::ha::Entity *list = core::ha::entities(&n);
    for (size_t i = 0; i < n; i++) publish_config(client, c, list[i]);
    for (std::string &name : g_configured_printer) name.clear();
    sync_printer_configs(client, c);
    g_several = state::several();
    g_configured_slots.clear();
    for (const SlotInfo &si : slots) {
        core::ha::Entity e;
        char obj[16], topic[16], name[24];
        slot_entity(c, si.slot, e, obj, topic, name);
        publish_config(client, c, e);
        g_configured_slots.push_back(si.slot);
    }
}

// Slots are added or removed (AMS connected or disconnected).
void sync_slot_configs(esp_mqtt_client_handle_t client, const Config &c, const std::vector<SlotInfo> &slots)
{
    const core::ha::Device d = device_of(c);
    for (const SlotInfo &si : slots) {
        bool known = false;
        for (uint16_t s : g_configured_slots) known |= s == si.slot;
        if (known) continue;
        core::ha::Entity e;
        char obj[16], topic[16], name[24];
        slot_entity(c, si.slot, e, obj, topic, name);
        publish_config(client, c, e);
        g_configured_slots.push_back(si.slot);
    }
    for (auto it = g_configured_slots.begin(); it != g_configured_slots.end();) {
        bool present = false;
        for (const SlotInfo &si : slots) present |= si.slot == *it;
        // Without a printer connection the slots are outdated: leave them alone.
        const int printer = core::slot::printer_of(*it);
        present |= state::configured(printer) && !online(printer);
        if (present) {
            ++it;
            continue;
        }
        core::ha::Entity e;
        char obj[16], topic[16], name[24];
        slot_entity(c, *it, e, obj, topic, name);
        publish(client, core::ha::config_topic(c.prefix.c_str(), d, e), "", true, 1);
        publish(client, core::ha::state_topic(d, e), "", true, 0);
        for (auto m = g_work->slots.begin(); m != g_work->slots.end();) m = m->slot == *it ? g_work->slots.erase(m) : m + 1;
        it = g_configured_slots.erase(it);
    }
}

void publish_states(esp_mqtt_client_handle_t client, const Config &c, bool force)
{
    take_state();
    const std::vector<SlotInfo> slots = current_slots();
    std::string state_msg, printer_msgs[state::kMaxPrinters];
    std::vector<Work::SlotMsg> slot_msgs;
    build(slots, state_msg, printer_msgs, slot_msgs);
    sync_printer_configs(client, c);
    sync_slot_configs(client, c, slots);

    const int64_t now = esp_timer_get_time();
    const bool stale = now - g_work->last_state_us > kRefreshUs;
    if (force || stale || state_msg != g_work->last_state) {
        if (publish(client, std::string(c.base) + "/state", state_msg, true)) {
            g_work->last_state = state_msg;
            g_work->last_state_us = now;
        }
    }
    for (int i = 1; i < state::kMaxPrinters; i++) {
        std::string &last = g_work->last_printer[i];
        if (printer_msgs[i].empty() || (!force && !stale && printer_msgs[i] == last)) continue;
        if (publish(client, c.base + "/printer/" + std::to_string(i + 1), printer_msgs[i], true)) last = printer_msgs[i];
    }
    for (const Work::SlotMsg &m : slot_msgs) {
        if (!online(core::slot::printer_of(m.slot))) continue;
        Work::SlotMsg *prev = nullptr;
        for (Work::SlotMsg &old : g_work->slots) {
            if (old.slot == m.slot) prev = &old;
        }
        if (!force && !stale && prev != nullptr && prev->payload == m.payload) continue;
        char topic[24];
        snprintf(topic, sizeof(topic), "/slot/%04x", static_cast<unsigned>(m.slot));
        if (!publish(client, c.base + topic, m.payload, true)) continue;
        if (prev != nullptr) {
            prev->payload = m.payload;
        } else {
            g_work->slots.push_back(m);
        }
    }
}

void publish_full(esp_mqtt_client_handle_t client, const Config &c)
{
    take_state();
    const std::vector<SlotInfo> slots = current_slots();
    publish(client, c.base + "/status", "online", true, 1);
    publish_all_configs(client, c, slots);
    publish_states(client, c, true);
    ESP_LOGI(TAG, "Discovery sent (%u slots)", static_cast<unsigned>(slots.size()));
}

// Remove all entities from Home Assistant (empty retained messages).
void unpublish(esp_mqtt_client_handle_t client, const Config &c)
{
    const core::ha::Device d = device_of(c);
    size_t n = 0;
    const core::ha::Entity *list = core::ha::entities(&n);
    for (size_t i = 0; i < n; i++) publish(client, core::ha::config_topic(c.prefix.c_str(), d, list[i]), "", true, 1);
    for (uint16_t slot : g_configured_slots) {
        core::ha::Entity e;
        char obj[16], topic[16], name[24];
        slot_entity(c, slot, e, obj, topic, name);
        publish(client, core::ha::config_topic(c.prefix.c_str(), d, e), "", true, 1);
        publish(client, core::ha::state_topic(d, e), "", true, 0);
    }
    for (int i = 1; i < state::kMaxPrinters; i++) remove_printer(client, c, i);
    publish(client, c.base + "/state", "", true, 0);
    publish(client, c.base + "/status", "", true, 1);
    g_configured_slots.clear();
    ESP_LOGI(TAG, "Entities removed from Home Assistant");
}

// One connection until the next reload. true = turn off afterwards (removal).
bool run(const Config &c)
{
    g_ha_status_topic = c.prefix + "/status";
    const std::string avail = c.base + "/status";
    esp_mqtt_client_config_t cfg = {};
    cfg.broker.address.hostname = c.host.c_str();
    cfg.broker.address.port = c.port;
    cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
    cfg.credentials.client_id = c.node.c_str();
    if (!c.user.empty()) cfg.credentials.username = c.user.c_str();
    if (!c.pass.empty()) cfg.credentials.authentication.password = c.pass.c_str();
    cfg.session.last_will.topic = avail.c_str();
    cfg.session.last_will.msg = "offline";
    cfg.session.last_will.msg_len = 7;
    cfg.session.last_will.qos = 1;
    cfg.session.last_will.retain = 1;
    cfg.session.keepalive = 60;
    cfg.network.reconnect_timeout_ms = 15000;
    cfg.network.timeout_ms = 10000;
    cfg.buffer.size = 1024;
    cfg.buffer.out_size = 2048;
    cfg.task.stack_size = 5120;
    cfg.task.priority = 4;

    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&cfg);
    if (client == nullptr) {
        set_link(Link::Error, "init");
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(30000));
        return (bits & kNotifyRemove) != 0;
    }
    esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, on_mqtt, nullptr);
    g_connected = false;
    set_link(Link::Connecting);
    esp_mqtt_client_start(client);
    bool remove = false;
    for (;;) {
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(kTickMs));
        if (bits & kNotifyRemove) {
            remove = true;
            break;
        }
        if (bits & kNotifyReload) break;
        if (!g_connected) continue;
        if (bits & kNotifyConnected) esp_mqtt_client_subscribe(client, g_ha_status_topic.c_str(), 0);
        // Second printer added or removed: the slot names change, send everything again.
        if ((bits & (kNotifyConnected | kNotifyFull)) || g_several != state::several()) {
            publish_full(client, c);
        } else {
            publish_states(client, c, false);
        }
    }
    if (g_connected) {
        if (remove) {
            unpublish(client, c);
        } else {
            publish(client, avail, "offline", true, 1);   // clean shutdown: no last will
        }
        vTaskDelay(pdMS_TO_TICKS(500));   // let pending messages go out
    }
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
    g_connected = false;
    return remove;
}

// No broker configured any more: true = nothing new has arrived, the task ends.
bool finish()
{
    std::lock_guard<std::mutex> lock(g_task_mu);
    uint32_t bits = 0;
    xTaskNotifyWait(0, UINT32_MAX, &bits, 0);
    if ((bits & kNotifyReload) != 0) return false;   // changed again in the meantime: look at the settings once more
    set_link(Link::Off);
    g_work->~Work();
    heap_caps_free(g_work);
    g_work = nullptr;
    g_task = nullptr;   // from now on reload() starts a new one
    return true;
}

// Runs until the broker is removed from the settings.
void serve()
{
    for (;;) {
        const Config c = load_config();
        if (c.host.empty()) {
            if (finish()) return;
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(g_mu);
            strlcpy(g_status.node, c.node.c_str(), sizeof(g_status.node));
            strlcpy(g_status.base, c.base.c_str(), sizeof(g_status.base));
        }
        g_work->last_state.clear();
        g_work->slots.clear();
        set_link(Link::WaitingForNetwork);
        // Take the bits right away: they are only cleared together with a new notification. Looking first and clearing
        // with a second call leaves them behind, and finish() would take them for a new change again and again.
        uint32_t bits = 0;
        while (!(bits & (kNotifyReload | kNotifyRemove)) && !net::wait_connected(pdMS_TO_TICKS(1000))) {
            xTaskNotifyWait(0, UINT32_MAX, &bits, 0);
        }
        if (bits & (kNotifyReload | kNotifyRemove)) {
            if (bits & kNotifyRemove) settings::erase(settings::kHaHost);
            continue;
        }
        ESP_LOGI(TAG, "connecting to the broker (port %u)", static_cast<unsigned>(c.port));
        if (run(c)) {
            settings::erase(settings::kHaHost);   // off: no new attempt without a host
        }
    }
}

void task(void *)
{
    serve();
    vTaskDelete(nullptr);   // here, not in serve(): its objects have to be gone by then
}

// Call with g_task_mu held. The stack stays in the internal RAM: the task reads and writes the settings.
void start_task()
{
    void *mem = heap_caps_malloc(sizeof(Work), MALLOC_CAP_SPIRAM);
    if (mem != nullptr) {
        g_work = new (mem) Work();
        if (xTaskCreatePinnedToCore(task, "ha", 6144, nullptr, 3, &g_task, 0) == pdPASS) return;
        g_work->~Work();
        heap_caps_free(mem);
        g_work = nullptr;
        g_task = nullptr;
    }
    ESP_LOGE(TAG, "out of memory");
    set_link(Link::Error, "init");
}

}  // namespace

void start() { reload(); }

void reload()
{
    if (safemode::active()) return;
    std::lock_guard<std::mutex> lock(g_task_mu);
    if (g_task != nullptr) {
        notify(kNotifyReload);
    } else if (settings::get_str(settings::kHaHost).empty()) {
        set_link(Link::Off);
    } else {
        start_task();
    }
}

void remove_and_disable()
{
    std::lock_guard<std::mutex> lock(g_task_mu);
    notify(kNotifyRemove);   // without a task no broker is configured
}

Status status()
{
    std::lock_guard<std::mutex> lock(g_mu);
    Status s = g_status;
    s.published = g_published.load();
    return s;
}

const char *link_name(Link l)
{
    switch (l) {
        case Link::Off: return "off";
        case Link::WaitingForNetwork: return "waiting";
        case Link::Connecting: return "connecting";
        case Link::Connected: return "connected";
        case Link::Error: return "error";
    }
    return "off";
}

}  // namespace ha
