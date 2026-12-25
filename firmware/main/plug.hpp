// Smart plug of the printer: Shelly Plug in the user's network (core/plug.hpp), one per printer. In
// addition one for each AMS with a power adapter of its own: every AMS HT has one, an AMS 2 Pro may have
// one. unit = kPrinterPlug: the printer's plug, otherwise the identifier of the AMS.
//
// Several AMS of a printer can share one plug. It is then kept once, under one of them, and the others only
// refer to it (share): it is asked once, all of them show its state, and it is not switched off while any
// of them is drying.
//
// One task polls the state and does the switching; callers never wait. Power is only switched
// off when the printer is neither working nor hot (core::plug::off_block); this is checked when
// the request is made and again right before switching. Without a configured plug nothing happens.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "core/plug.hpp"
#include "state.hpp"

namespace plug {

using After = core::plug::AutoOff::State;
using core::plug::Block;

inline constexpr int kPrinterPlug = -1;
inline constexpr int kMaxUnitPlugs = 8;    // AMS, all printers together

inline core::plug::View view_of(const state::Printer &p)
{
    core::plug::View v;
    v.online = p.link == state::PrinterLink::Online;
    v.job = p.job_fresh ? p.job_state : "";
    v.nozzle_c = p.nozzle_c;
    for (int i = 0; i < p.ext_count; i++) v.nozzle_c = std::max(v.nozzle_c, int{p.ext_temp[i]});
    v.updating = p.updating;
    for (int i = 0; i < p.unit_count; i++) v.drying = v.drying || p.units[i].dry_min > 0;
    return v;   // valid only as long as p exists
}

void start();                              // after settings::init(); reads the NVS
std::string host(int printer, int unit = kPrinterPlug);   // empty = no smart plug
bool password_set(int printer, int unit = kPrinterPlug);
bool valid_host(const std::string &host);  // after core::plug::clean_host
enum class Set : uint8_t {
    Ok,
    Invalid,
    Full,      // no room for another AMS
    Taken      // the address already belongs to a printer or to the AMS of another one
};
// Saves and polls right away. password == nullptr: unchanged. Only from tasks with an internal stack (NVS).
// The address of another AMS of the same printer: shares its plug. If the plug of an AMS is removed, another
// one that shares it keeps it.
Set configure(int printer, const std::string &host, const std::string *password, int unit = kPrinterPlug);
Set share(int printer, int unit, int with);   // this AMS hangs on the same plug as the other one
void forget_printer(int printer);          // removes all of its plugs (same restriction)

struct Info {
    bool configured = false;
    bool known = false;        // state known; a few polls without an answer do not change that
    bool on = false;
    bool busy = false;         // switching command in progress
    bool fault = false;        // overload or overtemperature
    float watts = -1;
    uint8_t gen = 0;           // 1 = first generation, 2 = second or later, 0 = not reached yet
    After after = After::Off;  // switch off after the print
    const char *error = "";    // plug_connect, plug_answer, plug_auth, plug_switch, plug_blocked
    int unit = kPrinterPlug;   // under which AMS it is kept: another one if this AMS shares its plug
};
Info info(int printer, int unit = kPrinterPlug);
// The printer's plug says that it is off: nobody to connect to. Without a plug, or while it does not answer, false.
bool cut_off(int printer);
bool asking(int printer);                  // there is a plug, but it has not been asked yet (right after the start)
std::vector<int> units(int printer);       // AMS with a plug, in ascending order
std::vector<int> sharing(int printer, int unit);     // all AMS on the plug of this one, itself included
Block block(int printer, int unit = kPrinterPlug);   // what stands in the way of switching off right now

enum class Result : uint8_t { Sent, NotConfigured, Blocked, SafeMode };
// Switching on always works; switching off only if not blocked (block gives the reason; AMS: only while
// one on this plug is drying). by: who did it, for the event list ("" = the user, "dry" = automatic drying).
Result turn(int printer, bool on, Block *block = nullptr, int unit = kPrinterPlug, const char *by = "");
// Switch off after the current print, once the printer has cooled down and no drying is left. false = no plug, or it is off.
bool after_print(int printer, bool on);

}  // namespace plug
