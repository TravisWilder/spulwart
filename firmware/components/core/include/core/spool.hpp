// Spool: data model of the inventory. Plain C++, without ESP-IDF, testable on the PC.
//
// Texts are stored in fixed-size fields instead of std::string: this keeps a spool in one
// piece in PSRAM and uses no scarce internal memory.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <ArduinoJson.h>

#include "core/cali.hpp"

namespace core {

inline constexpr int kMaxColors = 4;
inline constexpr int kMoreTags = 2;          // additional tags besides the first one
inline constexpr int32_t kUnknown = -1;     // weight unknown
inline constexpr int32_t kMaxWeightG = 20000;
inline constexpr int32_t kMaxKeptMin = 20 * 366 * 24 * 60;
inline constexpr int32_t kMaxPriceCt = 99999999;
inline constexpr int kMaxCount = 999;        // spools in one stock

struct Spool {
    uint32_t id = 0;
    uint16_t count = 1;            // from 2: stock of identical, unused spools (without tag, weighing, AMS)
    char tag[24] = {};             // UID of the NFC tag (hex), empty = none
    char tags[kMoreTags][24] = {}; // additional tags of the same spool (e.g. on the other side), without gaps
    char material[16] = {};        // PLA, PETG, ...; required field
    char subtype[24] = {};         // Matte, Silk, HF, ...
    char brand[32] = {};
    char color_name[32] = {};
    uint32_t colors[kMaxColors] = {};   // 0xRRGGBB
    uint8_t alpha[kMaxColors] = {255, 255, 255, 255};   // opacity per color, 255 = opaque
    uint8_t color_count = 0;
    uint16_t td_e2 = 0;            // TD value (transmission distance in mm, for HueForge) in 1/100, 0 = unknown
    int16_t nozzle_min_c = 0;      // 0 = unknown
    int16_t nozzle_max_c = 0;
    int32_t price_ct = 0;          // what the full spool cost, in 1/100 of the currency, 0 = unknown
    int32_t label_g = kUnknown;    // nominal weight of the filament according to the label
    int32_t empty_g = kUnknown;    // empty weight of the spool
    bool empty_est = false;        // ... only estimated (from the winding), until a weighed one replaces it
    int32_t gross_g = kUnknown;    // last weighed, including the spool
    int32_t used_dg = 0;           // used since the last weighing, in 0.1 g (from print jobs)
    int32_t printed_dg = 0;        // booked from print jobs since the spool was created, in 0.1 g
    bool weigh_needed = false;     // print with an unknown amount: please weigh
    char slicer_profile[48] = {};   // name of the filament profile in the slicer
    char profile_id[12] = {};       // its ID on the printer (tray_info_idx), empty = generic profile
    KChoice k[kMaxK];               // K profile per extruder and nozzle
    uint8_t k_count = 0;
    char location[32] = {};        // name of the storage location (core::Location), empty = none
    uint16_t place = 0;            // place number at the location, 0 = none; a stock takes one per spool from here on
    bool out = false;              // not at its place (removed from the AMS, not stored yet)
    char note[160] = {};
    char bambu[33] = {};           // identifier of a Bambu spool (tray_uuid, 32 hex digits), empty = none
    bool archived = false;         // used up or retired
    // Drying (core/care.hpp). Unix times, 0 = unknown or not
    int64_t dried = 0;             // last dried
    int64_t dry_from = 0;          // in dry air since
    int32_t kept_min = 0;          // minutes in dry air since the drying, without the current stay
    int64_t used_at = 0;           // last print with this spool
    int64_t created = 0;           // Unix time, 0 = unknown
    int64_t updated = 0;

    // Remaining weight in grams: gross minus empty; without a weighing the nominal weight;
    // otherwise unknown. The consumption since the weighing is subtracted from it.
    int32_t remaining_g() const;
    bool stock() const { return count >= 2; }
    uint32_t last_place() const { return place == 0 ? 0 : uint32_t{place} + count - 1; }   // the same as place unless a stock
    double cost_of(double grams) const { return price_ct > 0 && label_g > 0 && grams > 0 ? price_ct / 100.0 * grams / label_g : 0; }   // 0 = unknown
    // Without anything that belongs only to a single spool? Required for a stock.
    bool unused() const;
    // Book the consumption of a print (grams, rounded to 0.1 g).
    void add_usage(float grams);
    // Does the tag belong to this spool (first or additional)?
    bool has_tag(const char *uid) const;
    // Add a tag; false = already kMoreTags + 1 present. A known tag stays where it is.
    bool add_tag(const char *uid);
    // Remove a tag; an additional one moves up. false = did not belong to the spool.
    bool remove_tag(const char *uid);
};

// Equal in everything that is set at the printer: material, first color, profile, temperatures, K values?
bool same_print_setting(const Spool &a, const Spool &b);

// Copy for "Duplicate": without ID, tags, weighing, consumption, drying, place and timestamps.
Spool duplicate_of(const Spool &s);

// Field names and errors when parsing.
struct ParseError {
    const char *field = nullptr;   // nullptr = no error
    const char *reason = nullptr;  // "required", "too_long", "invalid", "range"
    explicit operator bool() const { return field != nullptr; }
};

// Spool -> JSON object (all fields plus remaining_g).
void to_json(const Spool &s, JsonObject out);

// JSON object -> spool. If a field is missing, the value in `s` is kept (for
// partial changes, copy the old spool first). id, created and updated are
// only taken over if with_meta is set (loading from storage).
ParseError from_json(JsonObjectConst in, Spool &s, bool with_meta);
// What only this device records about drying and use (dry_from, kept_min, used_at): from storage or an import.
void history_from_json(JsonObjectConst in, Spool &s);

// Lowercase hex without separators, 4 to 20 hex digits (2 to 10 bytes).
bool valid_tag(const char *tag);
// Bambu spool identifier: 32 hex digits (uppercase), not all zeros.
bool valid_bambu(const char *uuid);

}  // namespace core
