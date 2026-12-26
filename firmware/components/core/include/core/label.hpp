// Labels for a label printer that Home Assistant drives (Niimbot B1): what is on them and where.
// The result is the complete "data" of the action niimbot.print, so nothing about the layout has to be
// set up in Home Assistant. Plain C++, testable on the PC.
//
// Sources: README of eigger/hass-niimbot (action niimbot.print, width of the print head) and the
// documentation of imagespec (elements "qrcode" and "text_fit").
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <ArduinoJson.h>

#include "core/spool.hpp"

namespace core::label {

inline constexpr int kDotsPerMm = 8;      // 203 dpi
inline constexpr int kHeadDots = 384;     // the print head is 48 mm wide, rolls up to 50 mm
inline constexpr int kMaxSpools = 20;     // per order: as many as the automation keeps waiting

// Names and order as in webapp/src/lib/labels.js.
enum Field : uint16_t { Qr, Number, Material, Brand, Color, Temps, Weight, Location, Note, kFields };
const char *field_name(int field);
inline constexpr uint16_t bit(int field) { return static_cast<uint16_t>(1u << field); }
inline constexpr uint16_t kDefaultFields = bit(Qr) | bit(Number) | bit(Material) | bit(Brand) | bit(Color) | bit(Temps);

struct Format {
    uint16_t w = 500, h = 300;            // label in 0.1 mm
    uint16_t fields = kDefaultFields;     // bit() of each field
    uint8_t density = 3;                  // 1..5
    bool operator==(const Format &) const = default;
};
bool valid(const Format &f);

// {"w":50,"h":30,"fields":["qr",…],"density":3}; what is missing keeps its value. false = not valid.
bool from_json(JsonObjectConst in, Format &f);
void to_json(const Format &f, JsonObject out);
// One line for the settings: "500,300,63,3".
std::string to_text(const Format &f);
Format from_text(const char *text);       // not valid = default

// Modules per side of the QR code for a text of this length (byte mode, level M), 0 = too long.
int qr_modules(size_t bytes);

// The complete "data" for niimbot.print.
void build(const Spool &s, const Format &f, const char *host, int copies, JsonObject data);
// For "send a test": a label that is recognised as such.
void build_test(const Format &f, JsonObject data);

// "host[:port]/api/webhook/<id>", at most 255 characters, with http:// or https:// in front or without:
// then the sender finds out which one Home Assistant speaks (labels.cpp).
bool valid_url(const char *url);

}  // namespace core::label
