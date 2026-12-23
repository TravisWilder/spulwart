// Dry filament in the AMS: which model can do it, which values suit the inserted
// material, why it is not possible right now. Plain C++, testable on the PC.
//
// Sources: public protocol descriptions from the community (greghesp/ha-bambulab, issues
// 1448, 1997, 2052, 2512 and the description of the actions; vena/bambino, issues 236 and 237)
// and Bambu Lab's recommendations for drying in the AMS 2 Pro and AMS HT.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::dry {

// Model according to bits 0-3 of "info" (hex text in the report).
enum class Kind : uint8_t { Unknown = 0, Ams = 1, AmsLite = 2, Ams2Pro = 3, AmsHt = 4 };
Kind kind_of(const char *info);
const char *kind_name(Kind k);   // "ams", "ams_lite", "ams_2_pro", "ams_ht", "unknown"

inline constexpr int kMinTemp = 45, kTempStep = 5;
inline constexpr int kMinHours = 1, kMaxHours = 24;
int max_temp(Kind k);            // 65 or 85 degrees, 0 = cannot dry

// An inserted spool; empty material = not known to the printer.
struct Loaded {
    int tray = 0;
    const char *material = "";
};

// Proposal and limit for one AMS. The most sensitive material in it decides: everything in
// the same enclosure gets just as warm.
struct Plan {
    int temp = 0;                // proposal, 0 = cannot dry
    int hours = 0;
    int max_temp = 0;            // highest value that can be set
    int limit_tray = -1;         // slot whose material sets the limit, -1 = the AMS model
};
Plan plan(Kind k, const Loaded *l, size_t n);

enum class Check : uint8_t { Ok, Unsupported, Range, TooHot };
Check check(const Plan &p, int temp, int hours);

// The printer's reasons why drying is not possible right now (dry_sf_reason: list of numbers).
// Here as a bit set; 4 "just starting" and 6 "already drying" are not obstacles.
enum class Why : uint8_t { None, PrinterBusy, Power, AmsBusy, Outlet, Mode2d, Updating, Adapter };
void add_reason(uint16_t &set, int code);
Why why(uint16_t set);           // the most important one: first what the user can fix
const char *why_name(Why w);     // "", "printer_busy", "power", …

// Start and end for the event list. When drying stops, the printer alternates between 0 and the
// old remaining time for a few seconds (seen on the H2C): a change only counts once it is stable.
class Settled {
public:
    static constexpr int64_t kHoldUs = 10 * 1000000;
    // true = the state has changed (now on). The first reported state is not a change.
    bool feed(bool on, int64_t now_us);

private:
    int8_t shown_ = -1;
    int64_t since_us_ = -1;      // since when something different has been reported, -1 = nothing
};

}  // namespace core::dry
