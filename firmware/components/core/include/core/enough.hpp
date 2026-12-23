// Is there enough filament on the spools for the running print? Compares what the print file demands
// with what is left on each spool, and names the reserve on other spools of the same filament in the
// AMS (they only help with the printer's automatic refill). Plain C++, testable on the PC.
#pragma once

#include <cstdint>

#include "core/refill.hpp"
#include "core/spool.hpp"

namespace core::enough {

// One filament of the job, in the order of usage::Line: a spool that took over by a refill has a line of its
// own behind the one before.
struct Demand {
    uint8_t filament = 0;
    uint16_t slot = core::slot::kNone;
    uint32_t spool = 0;
    float grams = -1;     // of the filament in the whole print, < 0 = unknown
    float used = 0;       // by this spool so far
};
// A spool in the printer.
struct Stock {
    refill::Content content;    // slot and filament
    uint32_t spool = 0;
    int32_t left_g = kUnknown;  // without what the running print has used: that is booked at its end
};
struct Short {
    uint32_t spool = 0;
    uint16_t slot = core::slot::kNone;
    int32_t missing_g = 0;      // more than 0
    int32_t reserve_g = 0;      // on other spools of the same filament that the job does not use
    bool refill_helps() const { return reserve_g >= missing_g; }
};
inline constexpr int kMax = 4;

// Spools that will not last, the ones without a sufficient reserve first. Returns their number (at most kMax).
int check(const Demand *lines, int line_count, const Stock *stock, int stock_count, Short (&out)[kMax]);

}  // namespace core::enough
