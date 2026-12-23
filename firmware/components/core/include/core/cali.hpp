// K values (pressure advance): the printer's table and the choice per spool. Plain C++.
//
// Sources: our own measurement on the H2C (2026-12-22): "extrusion_cali_get" is answered
// with the list "filaments" (cali_idx, extruder_id, filament_id, k_value as text, name,
// nozzle_diameter, nozzle_id like "HS00-0.4"); without entries result "fail", reason
// "Not find". Public bug reports from the community: second character of
// nozzle_id = nozzle type (S standard, H high flow); cali_idx becomes invalid when
// profiles are deleted on the printer, so always look it up afresh.
#pragma once

#include <cstdint>

#include <ArduinoJson.h>

namespace core {

inline constexpr int kMaxK = 4;

// A spool's choice for one nozzle. Remembers name and value, not the index on the printer.
struct KChoice {
    uint8_t printer = 0;          // printer number (core/slot.hpp): profiles are stored on the printer
    uint8_t extruder = 0;
    char flow = 'S';              // nozzle type
    char diameter[5] = "0.4";
    int32_t k_e6 = 0;             // K * 1 000 000
    char name[32] = {};           // name of the profile on the printer, shortened
};

namespace cali {

inline constexpr int kNone = -1;

struct Row {
    int16_t idx = kNone;
    uint8_t extruder = 0;
    char flow = 'S';
    char diameter[5] = {};
    char filament[12] = {};       // filament profile (tray_info_idx)
    char name[48] = {};
    int32_t k_e6 = 0;
};

struct Nozzle {                   // nozzle mounted on an extruder
    char flow = 0;                // 0 = unknown
    char diameter[5] = {};
    bool known() const { return diameter[0] != '\0'; }
};

class Table {
public:
    static constexpr int kMax = 96;
    // Reply to extrusion_cali_get: replaces all rows of this diameter.
    // An empty list with "Not find" is a valid reply. false: query rejected.
    bool apply(JsonObjectConst print);
    int size() const { return count_; }
    const Row &operator[](int i) const { return rows_[i]; }
    // Row for the choice: same name and value before same value. nullptr = not there (any more).
    const Row *find(const char *filament, const KChoice &c) const;
    // Row for a reported cali_idx. Indexes are assigned per extruder:
    // extruder >= 0 takes precedence.
    const Row *by_idx(int idx, const char *filament, int extruder) const;

private:
    Row rows_[kMax];
    int count_ = 0;
};

// "0.4", "HS00-0.4" -> nozzle type; unknown = 'S'.
char flow_of(const char *nozzle_id);
// Number as text, as in the report ("0.4").
void diameter_text(float d, char (&out)[5]);

// Which of the n entries applies to a slot? Only entries of this printer that match the mounted nozzle.
// slot_extruder: fixed extruder of the AMS, -1 = both can be reached (then the current one takes precedence).
// Returns the index or -1.
int pick(const KChoice *k, int n, int printer, const Nozzle *mounted, int extruders, int slot_extruder, int current);

// tray_id in the select command: AMS * 4 + slot; AMS HT and external spool holders use their own number.
int tray_id(int ams_id, int slot);

}  // namespace cali
}  // namespace core
