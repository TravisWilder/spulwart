// The printer's smart plug: a Shelly Plug on the network. This file holds the
// requests and replies of the two APIs, the block against switching off a
// working or hot printer, and "switch off after the print".
// Plain C++, testable on the PC.
//
// Sources: Shelly documentation, Gen1 (shelly-api-docs.shelly.cloud/gen1: /shelly,
// /status, /relay/0) and from Gen2 (…/gen2/ComponentsAndServices/Switch: Switch.Set,
// Switch.GetStatus via /rpc; sign-in: …/gen2/General/Authentication).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <ArduinoJson.h>

namespace core::plug {

enum class Api : uint8_t { Unknown, Gen1, Rpc };   // Rpc: from Gen2

struct Device {
    Api api = Api::Unknown;
    bool auth = false;       // requires a password
};
// Reply from /shelly (always works without sign-in); false = not a Shelly.
bool parse_device(JsonObjectConst shelly, Device &out);

const char *status_path(Api a);
const char *switch_path(Api a, bool on);
// Read only these fields: the rest contains addresses and identifiers of the network.
void status_filter(Api a, JsonDocument &filter);

struct Reading {
    bool on = false;
    float watts = -1;        // < 0 = not reported
    bool fault = false;      // overload or overtemperature
};
bool parse_status(Api a, JsonObjectConst st, Reading &out);

// Name or address as someone copies it from the browser: strips "http://" and slashes.
std::string clean_host(const std::string &text);

// --- May the power be cut? ---

inline constexpr int kCoolC = 50;        // below this the nozzle counts as cold
inline constexpr int kUnknownC = -1;

struct View {                // the printer as it last reported
    bool online = false;     // connected; otherwise the other values do not apply
    const char *job = "";    // gcode_state, empty = no report yet
    int nozzle_c = kUnknownC;   // hottest nozzle
    bool updating = false;   // firmware update in progress
    bool drying = false;     // an AMS is drying filament
    bool dry_more = false;   // the automatic drying goes on: next stage or measurement. Only holds AutoOff back
};
enum class Block : uint8_t {
    None,
    Printing,    // printing, preparing or paused
    Hot,         // nozzle still hot
    Drying,
    Updating,
    Unknown      // connected, but no complete report yet
};
// If the printer cannot be reached, switching off is allowed; the caller then asks for confirmation.
Block off_block(const View &v);
const char *block_name(Block b);         // "", "printing", "hot", "drying", "updating", "unknown"
bool working(const char *job);           // there is a running or paused job

// --- Switch off after the print ---

class AutoOff {
public:
    enum class State : uint8_t { Off, WaitEnd, WaitCool };
    static constexpr int64_t kCoolS = 60;   // how long the nozzle must have been cold

    State state() const { return state_; }
    void restore(State s) { *this = {}; state_ = s; }   // after a restart of the device
    void disarm() { *this = {}; }
    // For the running print, or after it has ended: as soon as it has cooled down and no drying is left.
    void arm(const View &v);
    // Call on every poll. true = switch off now; stays true until the plug is off
    // (then done). A new print during cooldown cancels it.
    bool step(const View &v, bool socket_on, int64_t now_s);

private:
    State state_ = State::Off;
    int64_t cool_since_ = -1;
};
const char *state_name(AutoOff::State s);   // "off", "wait_end", "wait_cool"

// Temperature of a nozzle from device.extruder.info[].temp (H2 printers): upper 16 bits target,
// lower 16 bits actual. Source: ha-bambulab (public description of the report).
int temp_from_packed(int64_t raw);
// The target in the same number; 0 = heater off (or nonsense).
int target_from_packed(int64_t raw);
// The same from a plain number (older printers); NaN and nonsense are kUnknownC.
int temp_from_plain(float c);

// Is an update running according to upgrade_state.status? (OpenBambuAPI: DOWNLOADING, FLASHING …)
bool updating(const char *status);

}  // namespace core::plug
