// K values (pressure advance) on the printer: read the table and select the profile of the
// assigned spool for a slot. Profiles are never created or changed here.
#pragma once

#include <cstdint>
#include <functional>

#include <ArduinoJson.h>

#include "core/cali.hpp"

namespace cali {

enum class State : uint8_t {
    None,       // spool without K value or nothing to do
    Pending,    // being selected
    Ok,         // printer reports the selected profile
    Missing,    // profile does not exist on the printer (any more)
    NoNozzle,   // K value is for a different nozzle
    Failed,     // printer did not accept it
};
const char *state_name(State s);

// Table of one printer (each has its own profiles).
void read(int printer, const std::function<void(const core::cali::Table &)> &fn);
uint32_t generation();          // increases with every new table and every new slot state
int64_t age_s(int printer);     // age of the table, -1 = none yet
bool refresh(int printer);      // request the table again (read-only); false = no write access or offline

// After setting a slot: select the spool's K profile if it has one.
// filament = profile the slot then has (tray_info_idx). after_write = the command to set
// the slot was just sent (then always send, even if the selection already matches).
void select(uint16_t slot, uint32_t spool, const char *filament, bool after_write);
State state_of(uint16_t slot);

// From the MQTT task: answer from the printer, or after every report (without the state lock).
void on_reply(int printer, JsonObjectConst print);
void observe(int printer);
void forget_printer(int printer);

}  // namespace cali
