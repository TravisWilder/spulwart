// Home Assistant via MQTT Discovery: topics and configuration messages.
// Plain C++, testable on the PC.
//
// Source: Home Assistant, MQTT integration, section "MQTT Discovery"
// (topic <prefix>/<component>/<node_id>/<object_id>/config, retained message;
// an empty message removes the entity; <prefix>/status reports "online" after
// Home Assistant restarts). Spulwart only reports values, it accepts no commands.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <ArduinoJson.h>

namespace core::ha {

inline constexpr const char *kDefaultPrefix = "homeassistant";
inline constexpr uint16_t kDefaultPort = 1883;

struct Device {
    const char *node = "";      // "spulwart_1a2b3c": identifier of the device in Home Assistant
    const char *base = "";      // "spulwart/1a2b3c": root of our own topics
    const char *name = "Spulwart";
    const char *version = "";
    const char *url = "";       // address of the web interface, empty = none
};

enum class Component : uint8_t { Sensor, BinarySensor };

struct Entity {
    Component component = Component::Sensor;
    const char *object = "";          // unique per device, e.g. "job_progress"
    const char *name_de = "";
    const char *name_en = "";
    const char *topic = "state";      // below Device::base
    const char *value_template = "";
    const char *unit = nullptr;
    const char *device_class = nullptr;
    const char *state_class = nullptr;
    const char *icon = nullptr;
    const char *attr_template = nullptr;   // json_attributes_template (same topic)
    bool attributes = false;               // whole message as attributes (without a template)
    bool diagnostic = false;
};

// Fixed entities of the device (printer, job, active slot, inventory, scale).
const Entity *entities(size_t *count);

// Entity of a further printer (number from 1): the same as for the first one, with its own
// topic ("printer/2") and the printer's name in front. i runs up to
// printer_entity_count(); the texts are stored in e.
struct PrinterEntity {
    Entity entity;
    char object[32];
    char topic[16];
    char name_de[80];
    char name_en[80];
};
size_t printer_entity_count();
void printer_entity(size_t i, int printer, const char *printer_name, PrinterEntity &e);

// Entity of a slot ("AMS 1-4"): remaining weight of the assigned spool in grams, the whole
// slot message as attributes. object and topic are written to the buffers.
Entity slot_entity(uint16_t slot, const char *name, char *object, size_t ocap, char *topic, size_t tcap);

const char *component_name(Component c);
std::string config_topic(const char *prefix, const Device &d, const Entity &e);
std::string availability_topic(const Device &d);
std::string state_topic(const Device &d, const Entity &e);
// Configuration message of the entity; english = names in English.
void config_payload(const Device &d, const Entity &e, bool english, JsonObject out);

// Discovery prefix: 1 to 31 characters from a-z, A-Z, 0-9, _, -, / (not at the start or end).
bool valid_prefix(const char *p);
// Identifier "1a2b3c": 6 lowercase hex digits.
bool valid_id(const char *id);

}  // namespace core::ha
