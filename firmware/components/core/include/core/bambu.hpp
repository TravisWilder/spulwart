// Recognize Bambu Lab spools: the AMS reads their RFID tags itself and reports
// identifier, material, color and weight per slot. Plain C++, testable on the PC.
//
// Sources (field names and meaning): OpenBambuAPI, mqtt.md (tray object with
// tag_uid, tray_uuid, tray_sub_brands, tray_weight, cols, tray_id_name); that
// tray_uuid identifies the spool (both tags of a spool carry the same one) and
// is all zeros for third-party spools: Bambu-Research-Group, RFID-Tag-Guide.
// Spulwart only reads, it never writes to these tags.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <ArduinoJson.h>

#include "core/inventory.hpp"
#include "core/spool.hpp"

namespace core::bambu {

struct TrayTag {
    char uuid[33] = {};        // tray_uuid, uppercase; empty = not a Bambu spool
    char tag_uid[17] = {};     // tag_uid, lowercase; empty = none read
    char material[16] = {};    // tray_type, e.g. "PLA"
    char sub_brand[32] = {};   // tray_sub_brands, e.g. "PLA Basic"
    char id_name[16] = {};     // tray_id_name, material and color code
    char info_idx[12] = {};    // tray_info_idx, the manufacturer's filament profile
    int32_t weight_g = kUnknown;   // tray_weight (nominal weight)
    uint32_t colors[kMaxColors] = {};
    uint8_t color_count = 0;
    int16_t temp_min = 0;
    int16_t temp_max = 0;
    int8_t remain_pct = -1;    // the printer's estimate, -1 = unknown

    bool present() const { return uuid[0] != '\0'; }
};

// Read one tray object from the report (ams.ams[].tray[], vir_slot[] or vt_tray).
// Without a valid tray_uuid, out.uuid stays empty.
void parse(JsonObjectConst tray, TrayTag &out);

// Subtype from the product line: "PLA Basic" with material "PLA" -> "Basic".
// If the product line does not start with the material, it is kept as is.
void subtype_of(const TrayTag &t, char *out, size_t cap);

// New spool from the tag data (brand "Bambu Lab", nominal weight, colors, temperatures,
// profile name "Bambu <product line>"). If the printer reports less than 100 % remaining,
// the missing part is recorded as consumption.
Spool spool_from(const TrayTag &t);

// The printer's material matches the spool if one starts with the other
// ("PLA" and "PLA+"), ignoring case. Empty always matches.
bool material_matches(const char *printer, const char *spool);

// Distance between two colors (0xRRGGBB), roughly weighted by perception; 0 = equal.
uint32_t color_distance(uint32_t a, uint32_t b);
// The spool's color is close enough to the reported one (or one of the two is missing).
bool color_close(const TrayTag &t, const Spool &s);

enum class MatchKind : uint8_t { None, Uuid, Tag };
struct Match {
    uint32_t spool = 0;
    MatchKind kind = MatchKind::None;
};
// Spool in the inventory that belongs to this Bambu spool: first by identifier, otherwise
// by a tag we scanned ourselves (Spool::tag as a prefix of tag_uid, at least 8
// characters). Archived spools do not count.
Match match(const Inventory &inv, const TrayTag &t);

// Our own reader has read a Bambu tag: tag UID and spool identifier definitely belong
// together. Returns the completed spool (identifier or additional tag), false = nothing to do.
bool learn(const Inventory &inv, const char *uid, const char *uuid, Spool &out);

// May an already assigned spool get this identifier without asking? Only if it does not
// have one yet, material, subtype and color match, and the brand is empty or starts
// with "Bambu" (another brand suggests that the spools were mixed up).
bool silent_link_ok(const TrayTag &t, const Spool &s);

// What to do when a Bambu spool is newly detected in a slot?
enum class Action : uint8_t {
    None,         // the matching spool is already in this slot
    Assign,       // assign the matching spool (by identifier) to this slot
    LinkAssign,   // spool found by its tag: store the identifier and assign it
    Link,         // the assigned spool gets the identifier (silent_link_ok)
    Offer,        // unknown: offer to create or assign a spool
};
struct Decision {
    Action action = Action::None;
    uint32_t spool = 0;
};
// assigned: the spool currently assigned to this slot (0 = none).
Decision decide(const Inventory &inv, const TrayTag &t, uint32_t assigned);

// Spools it could be: same material, no Bambu identifier, not archived.
// First `prefer` (e.g. the one already assigned), then brand Bambu, then by
// color distance. `skip(id)` = true leaves a spool out.
template <typename Skip>
std::vector<uint32_t> candidates(const Inventory &inv, const TrayTag &t, uint32_t prefer, size_t max, Skip skip);

// ---- Template implementation

struct Candidate {
    uint32_t id;
    uint32_t rank;
};
uint32_t candidate_rank(const TrayTag &t, const Spool &s, uint32_t prefer);
bool candidate_ok(const TrayTag &t, const Spool &s);
void sort_candidates(std::vector<Candidate> &list);

template <typename Skip>
std::vector<uint32_t> candidates(const Inventory &inv, const TrayTag &t, uint32_t prefer, size_t max, Skip skip)
{
    std::vector<Candidate> list;
    for (const Spool &s : inv.all()) {
        if (!candidate_ok(t, s) || skip(s.id)) continue;
        list.push_back({s.id, candidate_rank(t, s, prefer)});
    }
    sort_candidates(list);
    std::vector<uint32_t> out;
    for (const Candidate &c : list) {
        if (out.size() == max) break;
        out.push_back(c.id);
    }
    return out;
}

}  // namespace core::bambu
