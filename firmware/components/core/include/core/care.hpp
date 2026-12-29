// When was a spool dried, and has it been kept dry since? Plain C++, testable on the PC.
//
// Rules:
//  - A spool counts as dried once its AMS has heated for half of the usual duration (one stage of the
//    automatic drying, autodry::stage_hours) while the spool was inside, whoever started it. The duration is
//    that of the most sensitive material in the AMS; much colder than recommended for it does not count.
//  - Time in dry air counts only by a quarter (kDryPart): at a storage location marked as dry, or in an AMS
//    whose humidity is low. The spool only stores the minutes spent there; how many days are too many is up
//    to the user and calculated in the web app (webapp/src/lib/care.js).
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/spool.hpp"

namespace core::care {

inline constexpr int kDryPart = 4;                       // a day in dry air counts as a quarter of a day
inline constexpr int kDryRh = 25, kDampRh = 30;          // AMS: dry up to here, no longer from here on
inline constexpr int kSlackMin = 10;                     // a full stage is reported a few minutes short
inline constexpr int kColder = 10;                       // this much below the recommended temperature is still fine
inline constexpr int kMaxSlots = 4;

// Air around the spool. Unknown (printer off, no reading): what applied before goes on.
enum class Air : uint8_t { Open, Dry, Unknown };
// was_dry: the spool was in dry air so far; between the two limits that stays as it is.
Air ams_air(int rh, bool was_dry);

// Enters a drying: starts counting anew.
void dried(Spool &s, int64_t now);
// Brings dry_from and kept_min up to date. true = changed, has to be saved.
bool settle(Spool &s, Air air, int64_t now);

// Watches one AMS while it heats.
class Heat {
public:
    struct Look {
        int left_min = 0;        // remaining minutes, 0 = is not drying
        int set_hours = 0;       // duration of this drying, 0 = not reported
        int temp = 0;            // set temperature, 0 = not reported
        int need_temp = 0;       // recommended for the most sensitive material
        int need_hours = 0;      // this long is enough
        int count = 0;
        uint32_t spools[kMaxSlots] = {};
    };
    // A drying that is over for one spool: it ended, another one began or the spool was taken out.
    struct End {
        uint32_t spool = 0;
        int min = 0;             // heated, however warm it was
        int temp = 0;            // set temperature, 0 = not reported
        bool counts = false;     // it was long and warm enough
        bool cold = false;       // long enough, but too cold
        bool lost = false;       // the end was not seen: at least that long
    };
    struct Ends {
        int count = 0;
        End list[kMaxSlots];
    };
    // Call about once a minute with a current report; up_s: seconds since the start of the device.
    // Returns the number of spools in out that now count as dried: as soon as it was long enough,
    // and once more at the end if the heating went on for a while.
    int feed(const Look &l, int64_t up_s, uint32_t (&out)[kMaxSlots], Ends *ends = nullptr);

private:
    struct Part {
        uint32_t spool = 0;
        int min = 0;             // heated so far, warm enough
        int total = 0;           // … however warm
        int told = 0;            // … when it was last returned, 0 = not yet
    } parts_[kMaxSlots];
    int left_ = 0;               // of the last look
    bool warm_ = false;          // … was it warm enough
    int temp_ = 0;               // … set temperature
    int64_t last_ = 0;
};

}  // namespace core::care
