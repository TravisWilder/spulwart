// Shared state as a snapshot. Every section has exactly one writer
// (network, printer, scale); display and web get copies. Nobody keeps pointers
// into another task's state.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

#include "core/cali.hpp"
#include "core/dry.hpp"
#include "core/enough.hpp"
#include "core/extruder.hpp"
#include "core/hms.hpp"
#include "core/ndef.hpp"
#include "core/signing.hpp"
#include "core/slot.hpp"

namespace state {

inline constexpr int kMaxUnits = 8;
inline constexpr int kTraysPerUnit = 4;
inline constexpr int kMaxExternal = 2;
inline constexpr int kMaxExtruders = 2;
inline constexpr int kMaxPrinters = core::slot::kMaxPrinters;

struct Tray {
    int id = -1;
    bool loaded = false;      // spool loaded (material known)
    char material[16] = {};
    uint32_t rgb = 0;
    int remain_pct = -1;      // only for spools whose remaining amount the printer knows
    char info_idx[12] = {};   // Bambu filament profile (tray_info_idx), for writing it back
    int temp_min = 0;         // nozzle temperature according to the printer
    int temp_max = 0;
    int16_t cali_idx = -1;    // K profile selected at the printer, -1 = default
    int8_t present = -1;      // spool present according to ams.tray_exist_bits: 1/0, -1 = not reported
    bool reading = false;     // AMS is currently reading the spool's tag (ams.tray_reading_bits)
    // Slot filled, also with a spool the printer does not know yet.
    bool filled() const { return loaded || present == 1; }
};

struct Unit {
    int id = -1;
    int8_t extruder = -1;     // fixed extruder, -1 = both reachable or unknown
    int humidity_pct = -1;
    int humidity_level = -1;
    float temp_c = NAN;
    core::dry::Kind kind = core::dry::Kind::Unknown;   // model according to "info"
    int dry_min = 0;          // keeps drying for this many minutes (dry_time)
    int16_t dry_temp = 0;     // current drying: temperature and hours (dry_setting), 0 = not reported
    int16_t dry_hours = 0;
    uint16_t dry_reasons = 0; // core::dry::why
    int tray_count = 0;
    Tray trays[kTraysPerUnit];
};

enum class PrinterLink : uint8_t {
    NotConfigured,
    WaitingForNetwork,
    Connecting,
    Online,
    Offline,
    AuthFailed,
    TrustMismatch,
};

struct Printer {
    PrinterLink link = PrinterLink::NotConfigured;
    char name[32] = {};
    char job_state[12] = {};  // IDLE, PREPARE, RUNNING, PAUSE, FINISH, FAILED …
    bool job_fresh = false;   // reported since the last connect (otherwise state from before)
    char job_name[64] = {};
    int percent = -1;
    int remaining_min = -1;
    int64_t finish_at = 0;    // expected end (seconds since 1970), 0 = unknown or paused
    int layer = -1;
    int total_layers = -1;
    int unit_count = 0;
    Unit units[kMaxUnits];
    int64_t tray_exist = -1;       // ams.tray_exist_bits, -1 = never reported
    int64_t tray_reading = 0;      // ams.tray_reading_bits
    int external_count = 0;
    Tray external[kMaxExternal];
    bool hide_external = false;    // the user's choice; consumption is still counted
    int external_shown() const { return hide_external ? 0 : external_count; }
    uint32_t reports = 0;
    int64_t last_report_us = 0;
    // Connection diagnostics
    uint32_t connects = 0;
    uint32_t disconnects = 0;
    uint32_t heartbeat_acks = 0;   // confirmed subscription renewals (heartbeat)
    int64_t online_since_us = 0;   // esp_timer time of the last connect
    char last_error[24] = {};
    // Write commands: with a stored slicer certificate or in the printer's Developer Mode
    core::signing::Need sign_need = core::signing::Need::Unknown;   // does the printer require a signature?
    bool can_write = false;        // commands are possible (printer::can_write)
    uint32_t cmd_seq = 0;          // increases with every response to a write command
    char last_cmd[24] = {};        // last command that got a response
    char last_cmd_result[48] = {}; // "success" or error reason/HMS
    // Printer messages (from every report that contains "hms")
    core::hms::Entry hms[core::hms::kMax];
    uint8_t hms_count = 0;
    uint32_t hms_seq = 0;          // increases when a new entry appears
    uint8_t hms_new_level = 0;     // core::hms::Level of the entries that appeared last
    uint32_t print_error = 0;      // 0 = no error
    // Slot whose filament is in the extruder (ams::key format), 0xFFFF = none/unknown.
    uint16_t active_slot = 0xFFFF;
    // Printers with two nozzles: the slot loaded for the right (0) and the left one (1), 0xFFFF = none.
    uint16_t nozzle_slot[kMaxExtruders] = {0xFFFF, 0xFFFF};
    // Spools that will not last for the running print (usage.cpp, core/enough.hpp).
    uint8_t short_count = 0;
    core::enough::Short shorts[core::enough::kMax];
    // Raw values for it (reports are changes: merged per extruder), for /api/status.
    int tray_now = -1;             // ams.tray_now
    int32_t ext_state = -1;        // device.extruder.state
    uint8_t ext_count = 0;
    core::extruder::Info ext[4];
    int16_t ext_temp[4] = {-1, -1, -1, -1};   // nozzle per extruder in degrees (same order), -1 = unknown
    int16_t nozzle_c = -1;         // nozzle_temper (the nozzle in use)
    int16_t bed_c = -1;            // heatbed and chamber in degrees, -1 = unknown or not measured
    int16_t chamber_c = -1;
    // What the printer heats to, in degrees, 0 = heater off or unknown.
    int16_t ext_target[4] = {};    // per extruder, same order as ext_temp
    int16_t nozzle_target = 0;     // printers that do not report their extruders
    int16_t bed_target = 0;
    int16_t chamber_target = 0;
    bool updating = false;         // printer firmware update in progress (upgrade_state)
    core::cali::Nozzle nozzle[kMaxExtruders];   // installed nozzles (device.nozzle)
};

struct Net {
    bool sta_configured = false;
    bool sta_connected = false;
    bool ap_active = false;
    bool time_synced = false;
    int rssi = 0;
    int channel = 0;          // with several access points, reveals which one it is
    char ip[16] = {};
    char ssid[33] = {};
    char hostname[33] = {};
    char ap_ssid[33] = {};
    char ap_pass[16] = {};
    char setup_code[9] = {};  // only until a web password is set: signs in to the first setup (web.cpp). Never in /api
};

struct Scale {
    bool connected = false;
    int32_t raw = 0;            // filtered raw value
    bool calibrated = false;
    float grams = 0;            // after tare, only if calibrated
    bool stable = false;
    bool auto_capture = true;   // capture the weight automatically after the scan
    bool cal_zero_set = false;  // calibration: zero point stored, reference missing
    uint32_t target = 0;        // spool whose weight would be captured right now
    uint32_t booked = 0;        // spool that is still on the scale with its weight saved, 0 = none
    uint32_t capture_seq = 0;   // increases with every capture
    uint32_t last_spool = 0;
    int32_t last_g = 0;
    int32_t last_empty = 0;     // empty weight determined along the way (new, full spool), 0 = none
    int32_t last_rest = -1;     // remaining filament after and before this weighing, -1 = unknown
    int32_t last_before = -1;
    bool last_bag = false;      // the bag has already been subtracted
    bool can_undo = false;
    bool undone = false;        // the last weight was taken back
    // The last spool has no empty weight yet (core::empty::Options): new or opened? Both 0 = no question.
    int32_t first_full = 0;     // empty weight if it is new and full
    int32_t first_usual = 0;    // empty weight like the user's other spools of this brand
    bool first_est = false;     // the latter is an estimate
    // A weight that does not fit waits for an answer (core::weigh::Doubt, 0 = no question).
    uint8_t ask = 0;
    uint32_t ask_seq = 0;       // increases with every question
    uint32_t ask_spool = 0;
    int32_t ask_g = 0;
    int32_t ask_expected = -1;
    int32_t bag_g = 0;          // settings
    int32_t margin_g = 15;
    uint8_t finding = 0;        // core::health::Finding from the course of the readings
};

enum class NfcReader : uint8_t { Starting, Ready, NotFound };

struct Nfc {
    NfcReader reader = NfcReader::Starting;
    char firmware[12] = {};   // z. B. "1.6"
    uint32_t scans = 0;       // increases with every new tag on the reader
    bool present = false;     // tag is currently on the reader
    char uid[24] = {};        // identifier of the tag detected last (hex)
    char kind[20] = {};       // NTAG215, MIFARE Classic 1K, ...
    int64_t seen_us = 0;      // esp_timer time of the detection
    core::ndef::TagData tag;  // NDEF content of the tag
    bool writable = false;    // NTAG/Ultralight with NDEF memory, not locked
    uint16_t capacity = 0;    // data area in bytes
    uint32_t write_seq = 0;   // increases with every completed write attempt
    uint8_t write_result = 0; // nfc::WriteResult of the last attempt
    bool write_with_data = false;
};

// Everything except the printers.
struct Common {
    uint32_t version = 0;
    char lang[3] = "de";
    Net net;
    Scale scale;
    Nfc nfc;
};

// Copy for display and web: the common part and one printer.
struct Snapshot : Common {
    int index = 0;      // number of the printer
    Printer printer;
};

namespace detail {
extern std::mutex mutex;
extern Common common;
Printer *printers();                      // kMaxPrinters entries, in PSRAM
extern std::atomic<uint8_t> configured;   // one bit per configured printer
extern const Printer none;                // empty; one for all, a copy per caller cost 2.8 KB of flash each
}  // namespace detail

constexpr bool valid_printer(int i) { return i >= 0 && i < kMaxPrinters; }
// Is the printer configured (address, serial number and access code stored)?
inline bool configured(int i) { return valid_printer(i) && (detail::configured.load() >> i & 1) != 0; }
// More than one printer: display and web then also name the printer.
inline bool several() { const unsigned m = detail::configured.load(); return (m & (m - 1)) != 0; }
void set_configured(int i, bool on);

// Changes the state under the lock. f must not block.
template <typename F>
void update(F &&f)
{
    std::lock_guard<std::mutex> lock(detail::mutex);
    f(detail::common);
    detail::common.version++;
}

// Changes the state of one printer.
template <typename F>
void update_printer(int i, F &&f)
{
    if (!valid_printer(i)) return;
    std::lock_guard<std::mutex> lock(detail::mutex);
    f(detail::printers()[i]);
    detail::common.version++;
}

// Full copy (about 4 KB) with the requested printer: only on stacks with enough room (user interface).
Snapshot get(int printer = 0);
// Same into an object that already exists, e.g. in the PSRAM (web): nothing of it on the stack.
void get(Snapshot &out, int printer);

// Reads under the lock, without a copy; for tasks with a small stack. f must not block.
template <typename F>
auto read(F &&f)
{
    std::lock_guard<std::mutex> lock(detail::mutex);
    return f(static_cast<const Common &>(detail::common));
}

// Same for one printer; an unknown number reads like a printer that is not configured.
template <typename F>
auto read_printer(int i, F &&f)
{
    std::lock_guard<std::mutex> lock(detail::mutex);
    return f(valid_printer(i) ? static_cast<const Printer &>(detail::printers()[i]) : detail::none);
}

// Find a slot in the printer's report (the printer in the key is not checked); nullptr = not reported.
const Tray *find_tray(const Printer &p, uint16_t slot);

}  // namespace state
