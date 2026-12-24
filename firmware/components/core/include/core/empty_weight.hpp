// Determine a spool's empty weight ourselves, without third-party tables. Plain C++.
// The same rules for the browser: webapp/src/lib/spools.js.
#pragma once

#include <cstdint>
#include <vector>

#include "core/inventory.hpp"
#include "core/spool.hpp"

namespace core::empty {

// The most an empty spool weighs for this nominal weight (1 kg: 450 g).
int32_t max_g(int32_t label_g);

// What the user's own spools of the same brand and nominal weight weigh when empty: the most
// common value, on a tie the middle one. Spools weighed empty come first, then entered and
// calculated values, estimates (Spool::empty_est) only if there is nothing else. g = kUnknown: none.
struct Usual {
    int32_t g = kUnknown;
    bool estimated = false;
};
Usual usual(const Inventory &inv, const Spool &s);

// New, full spool weighed for the first time: gross minus nominal weight. kUnknown if it has
// already been weighed or used, its empty weight is known, or the result does not fit
// a full spool (usual_g: value from usual(), kUnknown = no comparison).
int32_t from_full(const Spool &s, int32_t gross_g, int32_t usual_g);

// Weighed while the empty weight is unknown: new or opened? A spool that has already been opened can
// look like a new one, so ask instead of guessing. s = the spool as it was before the weighing.
struct Options {
    int32_t full_g = kUnknown;    // empty weight if it is new and full
    int32_t usual_g = kUnknown;   // if it is opened: what the user's other spools of this brand weigh
    bool estimated = false;       // usual_g is an estimate
    bool sure = false;            // both say the same: take full_g without asking
    bool any() const { return full_g != kUnknown || usual_g != kUnknown; }
};
Options options(const Spool &s, int32_t gross_g, const Usual &usual);

// Spools of the same brand and nominal weight that have been weighed, but whose empty weight is
// missing (or only estimated, while s has a real one): what is left on them is unknown until they
// get the one of s.
std::vector<uint32_t> lacking(const Inventory &inv, const Spool &s);

// Empty spool on the scale: its weight, rounded. kUnknown = cannot be an empty spool.
int32_t from_empty(int32_t label_g, float grams);

}  // namespace core::empty
