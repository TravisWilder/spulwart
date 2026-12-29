// Shelf light: LED strip on the shelf, controlled by a WLED device on the network.
// Which LEDs belong to a storage location is stored with the location (core/location.hpp);
// here are the calculation for a place and the messages to WLED. Plain C++, testable on the PC.
//
// Source: WLED documentation "JSON API" (kno.wled.ge/interfaces/json-api): /json/si,
// /json/state, individual LEDs via seg.i, "frz".
#pragma once

#include <cstddef>
#include <cstdint>

#include <ArduinoJson.h>

#include "core/location.hpp"

namespace core::light {

struct Range {
    uint16_t first = 0, count = 0;   // LEDs, counted from 0; count 0 = none
};
// LEDs of one place (1..places) or of the whole location (place 0 or a location without places).
// count: places in a row, for a stock.
Range range_of(const Location &l, uint16_t place, uint16_t count = 1);

// State before lighting up, to restore it afterwards.
struct Before {
    bool on = false;
    int bri = 128;      // 1..255
    int leds = 0;       // length of the first segment
};
// Reply from /json/si; false = not from WLED.
bool parse_state(JsonObjectConst si, Before &out);

// Only these LEDs on, all others of the segment off. bri 1..255.
int show_body(char *out, size_t cap, const Range &r, int leds, uint32_t rgb, int bri);
int restore_body(char *out, size_t cap, const Before &b);

// Name or IPv4 address, optionally followed by ":port".
bool valid_host(const char *host);

}  // namespace core::light
