#include "core/ha.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace core::ha {
namespace {

// Unknown numbers are null in the message; the template then yields "None", and Home Assistant
// shows "unknown" for sensors with a unit or device class. Text sensors get placeholders from
// the device ("-", "OFFLINE"), because "None" would appear there literally.
// The first kPrinterEntities belong to the printer (repeated for further printers).
constexpr size_t kPrinterEntities = 8;
const Entity kEntities[] = {
    {Component::BinarySensor, "printer_online", "Drucker verbunden", "Printer connected", "state",
     "{{ 'ON' if value_json.printer.online else 'OFF' }}", nullptr, "connectivity", nullptr, nullptr, nullptr, false,
     false},
    {Component::Sensor, "job_state", "Druckzustand", "Print state", "state", "{{ value_json.printer.job_state }}",
     nullptr, nullptr, nullptr, "mdi:printer-3d",
     "{{ {'name': value_json.printer.job_name, 'layer': value_json.printer.layer, 'total_layers': "
     "value_json.printer.total_layers} | tojson }}",
     false, false},
    {Component::Sensor, "job_progress", "Fortschritt", "Progress", "state", "{{ value_json.printer.percent }}", "%",
     nullptr, "measurement", "mdi:progress-clock", nullptr, false, false},
    {Component::Sensor, "job_remaining", "Restzeit", "Time remaining", "state",
     "{{ value_json.printer.remaining_min }}", "min", "duration", nullptr, nullptr, nullptr, false, false},
    {Component::Sensor, "job_name", "Druckauftrag", "Print job", "state", "{{ value_json.printer.job_name }}", nullptr,
     nullptr, nullptr, "mdi:file-outline", nullptr, false, false},
    {Component::Sensor, "active_slot", "Aktives Fach", "Active slot", "state", "{{ value_json.active.slot }}", nullptr,
     nullptr, nullptr, "mdi:tray-arrow-down", "{{ value_json.active | tojson }}", false, false},
    {Component::Sensor, "active_remaining", "Rest aktive Spule", "Active spool remaining", "state",
     "{{ value_json.active.remaining_g }}", "g", "weight", "measurement", "mdi:printer-3d-nozzle", nullptr, false,
     false},
    {Component::Sensor, "messages", "Druckermeldungen", "Printer messages", "state",
     "{{ value_json.printer.hms | count }}", nullptr, nullptr, "measurement", "mdi:alert-outline",
     "{{ {'messages': value_json.printer.hms, 'print_error': value_json.printer.print_error} | tojson }}", false,
     false},
    {Component::Sensor, "weigh", "Bitte wiegen", "Spools to weigh", "state", "{{ value_json.inventory.weigh }}",
     nullptr, nullptr, "measurement", "mdi:scale-balance", nullptr, false, false},
    {Component::Sensor, "spools", "Spulen", "Spools", "state", "{{ value_json.inventory.spools }}", nullptr, nullptr,
     "measurement", "mdi:package-variant", nullptr, false, false},
    {Component::Sensor, "remaining_total", "Filament gesamt", "Filament total", "state",
     "{{ value_json.inventory.remaining_g }}", "g", "weight", "measurement", "mdi:weight-gram", nullptr, false, false},
    {Component::Sensor, "scale", "Waage", "Scale", "state", "{{ value_json.scale.grams }}", "g", "weight",
     "measurement", "mdi:scale", nullptr, false, false},
};

void put_if(JsonObject o, const char *key, const char *value)
{
    if (value != nullptr && *value != '\0') o[key] = value;
}

}  // namespace

const Entity *entities(size_t *count)
{
    *count = sizeof(kEntities) / sizeof(kEntities[0]);
    return kEntities;
}

size_t printer_entity_count() { return kPrinterEntities; }

void printer_entity(size_t i, int printer, const char *printer_name, PrinterEntity &e)
{
    e.entity = kEntities[i < kPrinterEntities ? i : 0];
    const unsigned number = static_cast<unsigned>(printer + 1) % 100;
    snprintf(e.object, sizeof(e.object), "p%u_%s", number, e.entity.object);
    snprintf(e.topic, sizeof(e.topic), "printer/%u", number);
    snprintf(e.name_de, sizeof(e.name_de), "%s: %s", printer_name, e.entity.name_de);
    snprintf(e.name_en, sizeof(e.name_en), "%s: %s", printer_name, e.entity.name_en);
    e.entity.object = e.object;
    e.entity.topic = e.topic;
    e.entity.name_de = e.name_de;
    e.entity.name_en = e.name_en;
}

Entity slot_entity(uint16_t slot, const char *name, char *object, size_t ocap, char *topic, size_t tcap)
{
    snprintf(object, ocap, "slot_%04x", static_cast<unsigned>(slot));
    snprintf(topic, tcap, "slot/%04x", static_cast<unsigned>(slot));
    Entity e;
    e.object = object;
    e.name_de = name;
    e.name_en = name;
    e.topic = topic;
    e.value_template = "{{ value_json.remaining_g }}";
    e.unit = "g";
    e.device_class = "weight";
    e.state_class = "measurement";
    e.icon = "mdi:printer-3d-nozzle-outline";
    e.attributes = true;
    return e;
}

const char *component_name(Component c) { return c == Component::BinarySensor ? "binary_sensor" : "sensor"; }

std::string config_topic(const char *prefix, const Device &d, const Entity &e)
{
    return std::string(prefix) + "/" + component_name(e.component) + "/" + d.node + "/" + e.object + "/config";
}

std::string availability_topic(const Device &d) { return std::string(d.base) + "/status"; }

std::string state_topic(const Device &d, const Entity &e) { return std::string(d.base) + "/" + e.topic; }

void config_payload(const Device &d, const Entity &e, bool english, JsonObject o)
{
    const std::string uid = std::string(d.node) + "_" + e.object;
    const std::string st = state_topic(d, e);
    o["name"] = english ? e.name_en : e.name_de;
    o["has_entity_name"] = true;
    o["unique_id"] = uid;
    o["state_topic"] = st;
    o["value_template"] = e.value_template;
    o["availability_topic"] = availability_topic(d);
    put_if(o, "unit_of_measurement", e.unit);
    put_if(o, "device_class", e.device_class);
    put_if(o, "state_class", e.state_class);
    put_if(o, "icon", e.icon);
    if (e.attr_template != nullptr) {
        o["json_attributes_topic"] = st;
        o["json_attributes_template"] = e.attr_template;
    } else if (e.attributes) {
        o["json_attributes_topic"] = st;
    }
    if (e.diagnostic) o["entity_category"] = "diagnostic";
    JsonObject dev = o["device"].to<JsonObject>();
    dev["identifiers"].to<JsonArray>().add(d.node);
    dev["name"] = d.name;
    dev["manufacturer"] = "Spulwart";
    dev["model"] = "WT32-SC01 Plus";
    put_if(dev, "sw_version", d.version);
    put_if(dev, "configuration_url", d.url);
    JsonObject origin = o["origin"].to<JsonObject>();
    origin["name"] = "Spulwart";
    put_if(origin, "sw_version", d.version);
}

bool valid_prefix(const char *p)
{
    const size_t n = strlen(p);
    if (n == 0 || n > 31 || p[0] == '/' || p[n - 1] == '/') return false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = static_cast<unsigned char>(p[i]);
        if (!(isalnum(c) || c == '_' || c == '-' || c == '/')) return false;
    }
    return true;
}

bool valid_id(const char *id)
{
    if (strlen(id) != 6) return false;
    for (int i = 0; i < 6; i++) {
        const char c = id[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

}  // namespace core::ha
