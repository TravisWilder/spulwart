// Connections to Bambu Lab printers in the local network: one MQTT connection per
// configured printer (printer = number from 0, at most state::kMaxPrinters).
//
// Sources: public descriptions of the LAN MQTT protocol of the Bambu printers
// by the community (e.g. OpenBambuAPI, ha-bambulab).
#pragma once

#include <string>
#include <vector>

#include "core/jobctl.hpp"
#include "esp_err.h"

namespace printer {

void start();

// Latest error list of the printer as it was in the report (JSON, numbers only).
std::string hms_raw(int printer);

// Read the settings again and reconnect; -1 = all. This also starts a new printer.
void reload(int printer = -1);

// The printer's smart plug was switched (plug.cpp): close the connection right away and leave the printer
// alone until it has power again; after switching on, try more often for a while.
void power_changed(int printer, bool on);

// Wakes the printer task for usage::poll() and autodry::poll() (work that needs an internal stack).
void notify_usage(int printer);

// Discard the stored certificate fingerprint; on the next connection
// the certificate presented then is stored as the new one.
void reset_trust(int printer);

// SHA-256 of the stored printer certificate as hex, empty if none is stored.
std::string pinned_fingerprint(int printer);

// Access to files on the printer (FTPS). false = printer not configured
// or its certificate not stored yet (only after the first MQTT connection).
bool files_access(int printer, std::string &host, std::string &code);
// Certificate verification for FTPS: only the stored printer certificate is valid.
using TlsAttach = esp_err_t (*)(void *mbedtls_conf);
TlsAttach files_tls_attach(int printer);

// Last complete report (after pushall, large; from whichever printer), empty if there was none yet.
// Only with CONFIG_SPULWART_DEV_API.
std::string last_full_report();
// Latest original responses about K values; returns their total number since startup.
uint32_t cali_replies(std::vector<std::string> &out);

// --- Write commands to the printer ------------------------------------------
// Which printer is meant is given by the slot (core/slot.hpp) or by printer.
// Bambu requires authorization for write commands (AMS, calibration, print control).
// Two ways: the printer runs in Developer Mode, which it reports itself (core/signing.hpp); then
// the commands are sent without a signature. Or the user stores the certificate and key of their
// own Bambu Studio, and every command is signed with them. They apply to all printers
// and are never logged and never returned. Without either, Spulwart stays read-only.
bool can_write(int printer);

// Set the filament of an AMS slot (material, color RRGGBB, nozzle temperature).
// info_idx = Bambu filament profile, may be empty. slot as in ams::key().
// false if the printer is not connected. The result then appears in
// state::Printer::last_cmd_result (cmd_seq increases).
bool set_ams_filament(uint16_t slot, const char *tray_type, uint32_t rgb, int temp_min, int temp_max,
                      const char *info_idx);

// Sends the currently reported values of a slot back unchanged (a test whether
// the authorization works, without changing anything). false if the slot is unknown
// or the printer is not connected.
bool echo_ams_filament(uint16_t slot);

// Request the table of K values (pressure advance). The response arrives as a separate report.
struct CaliQuery {
    char diameter[8] = "0.4";   // text as the printer expects it
    char filament[12] = "";     // profile (tray_info_idx), empty = all
    char nozzle[16] = "";       // nozzle identifier (H2), empty = omit
    int8_t extruder = -1;       // extruder (H2), -1 = omit
};
bool request_cali(int printer, const CaliQuery &q);
// Select a K profile (cali_idx from the table) for a slot.
struct CaliSelect {
    uint16_t slot = 0;
    int16_t idx = -1;
    char filament[12] = "";
    char diameter[5] = "0.4";
};
bool select_cali(const CaliSelect &s);

// Pause, resume, cancel the print. Only in a suitable state (core::jobctl::allowed);
// the printer's response appears in last_cmd_result as above.
enum class Control : uint8_t { Sent, NotAllowed, Offline, NoSigning };
Control job_control(int printer, core::jobctl::Action a);

// Dry filament in an AMS (AMS 2 Pro, AMS HT): degrees and hours, checked against the
// loaded material (drying.hpp). Response in last_cmd_result as above; whether it is really
// running only shows in state::Unit::dry_min.
enum class Dry : uint8_t { Sent, Offline, NoSigning, NoUnit, Unsupported, Range, TooHot };
Dry dry_start(int printer, int unit, int temp, int hours);
Dry dry_stop(int printer, int unit);

}  // namespace printer
