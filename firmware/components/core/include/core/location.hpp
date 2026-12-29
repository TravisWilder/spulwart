// Storage location: shelf, compartment, box. Plain C++, testable on the PC.
//
// Spools refer to their location by name (field location). This keeps old data,
// exports and imports from other programs valid without conversion.
// Names are unique regardless of case.
//
// Locations form a tree: a room with a shelf, its levels, their places. Each one names the location it is in, so the
// spools keep their short reference and older firmware simply shows the flat list. Spools lie only in locations that
// have no others below them.
#pragma once

#include <cstdint>

#include <ArduinoJson.h>

#include "core/spool.hpp"

namespace core {

inline constexpr uint16_t kMaxPlaces = 999;
inline constexpr uint16_t kMaxLeds = 4096;
inline constexpr int kMaxLevels = 6;         // depth of the tree, the topmost location included
inline constexpr uint8_t kMaxColumns = 6;

// What a location is. Only for the eye; everything also works without it.
enum class LocKind : uint8_t { None, Room, Shelf, Level };

struct Location {
    char name[32] = {};
    uint16_t places = 0;   // numbered places; 0 = without numbers (box, compartment)
    char tag[24] = {};     // NFC tag at the location (hex), empty = none
    // Shelf light (core/light.hpp): the location's LEDs on the strip, counted from 0; count 0 = none
    uint16_t led_first = 0, led_count = 0;
    bool led_reverse = false;   // place 1 is at the far end
    bool dry = false;           // dry air, e.g. a box with desiccant (core/care.hpp)
    char parent[32] = {};       // name of the location this one is in, empty = topmost
    LocKind kind = LocKind::None;
    uint8_t columns = 0;        // the locations below it are shown in that many columns, 0 = automatically
};

// Same name: case-insensitive (ASCII).
bool same_name(const char *a, const char *b);

void to_json(const Location &l, JsonObject out);
// name is required, places 0..kMaxPlaces, tag as for spools, LEDs within kMaxLeds, columns 0..kMaxColumns.
// Whether parent exists and fits is checked by Inventory::put_location.
ParseError from_json(JsonObjectConst in, Location &l);

}  // namespace core
