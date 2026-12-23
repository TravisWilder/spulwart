// Determine a spool's empty weight ourselves, without third-party tables. Plain C++.
// The same rules for the browser: webapp/src/lib/spools.js.
#pragma once

#include <cstdint>

#include "core/inventory.hpp"
#include "core/spool.hpp"

namespace core::empty {

// The most an empty spool weighs for this nominal weight (1 kg: 450 g).
int32_t max_g(int32_t label_g);

// What the user's own spools of the same brand and nominal weight weigh when empty: the most
// common value, on a tie the middle one. Spools weighed empty take precedence. kUnknown = none.
int32_t usual(const Inventory &inv, const Spool &s);

// New, full spool weighed for the first time: gross minus nominal weight. kUnknown if it has
// already been weighed or used, its empty weight is known, or the result does not fit
// a full spool (usual_g: value from usual(), kUnknown = no comparison).
int32_t from_full(const Spool &s, int32_t gross_g, int32_t usual_g);

// Empty spool on the scale: its weight, rounded. kUnknown = cannot be an empty spool.
int32_t from_empty(int32_t label_g, float grams);

}  // namespace core::empty
