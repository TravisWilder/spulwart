// Storage location: shelf, compartment, box. Plain C++, testable on the PC.
//
// Spools refer to their location by name (field location). This keeps old data,
// exports and imports from other programs valid without conversion.
// Names are unique regardless of case.
#pragma once

#include <cstdint>

#include <ArduinoJson.h>

#include "core/spool.hpp"

namespace core {

inline constexpr uint16_t kMaxPlaces = 999;
inline constexpr uint16_t kMaxLeds = 4096;

struct Location {
    char name[32] = {};
    uint16_t places = 0;   // numbered places; 0 = without numbers (box, compartment)
    char tag[24] = {};     // NFC tag at the location (hex), empty = none
    // Shelf light (core/light.hpp): the location's LEDs on the strip, counted from 0; count 0 = none
    uint16_t led_first = 0, led_count = 0;
    bool led_reverse = false;   // place 1 is at the far end
    bool dry = false;           // dry air, e.g. a box with desiccant (core/care.hpp)
};

// Same name: case-insensitive (ASCII).
bool same_name(const char *a, const char *b);

void to_json(const Location &l, JsonObject out);
// name is required, places 0..kMaxPlaces, tag as for spools, LEDs within kMaxLeds.
ParseError from_json(JsonObjectConst in, Location &l);

}  // namespace core
