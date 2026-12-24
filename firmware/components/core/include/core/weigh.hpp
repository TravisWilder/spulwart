// Weighing a spool: does the weight fit it, what was there before (undo), and the empty weights the
// user's own spools provide for weighing without adding a spool. Plain C++, tested on the PC.
#pragma once

#include <cstdint>
#include <vector>

#include "core/inventory.hpp"
#include "core/spool.hpp"

namespace core::weigh {

enum class Doubt : uint8_t {
    None,
    Light,   // less than half of the empty spool: it does not lie on the scale properly
    Heavy,   // more than there can be on it: in a bag, or a different spool
};

struct Check {
    Doubt doubt = Doubt::None;
    int32_t expected_g = kUnknown;   // gross weight according to the last weighing and the prints since
};

inline constexpr int32_t kMarginG = 15;      // default: ask from this much above the expected weight
inline constexpr int32_t kMarginMin = 5, kMarginMax = 200;   // 0 = never ask because of too much weight
inline constexpr int32_t kBagMaxG = 1000;    // bag or box with desiccant, 0 = not set

// Does this gross weight fit the spool? usual_empty_g: empty::usual(), for spools whose own empty
// weight is not known. Too heavy only compares with an earlier weighing, never for spools whose
// consumption is unknown. The consumption since then is an estimate: 5 % of it is allowed on top.
Check check(const Spool &s, int32_t gross_g, int32_t usual_empty_g, int32_t margin_g);

// What a weighing overwrites.
struct Before {
    int32_t gross_g = kUnknown;
    int32_t used_dg = 0;
    int32_t empty_g = kUnknown;
    bool empty_est = false;
    bool weigh_needed = false;
    int32_t rest_g = kUnknown;   // remaining filament, for showing the difference
};
Before before(const Spool &s);

// Take a weighing back. Consumption booked since then stays booked. false (nothing changed) if the
// weight has been changed elsewhere in the meantime.
bool undo(Spool &s, const Before &b, int32_t saved_gross_g);

// Empty weights of the user's own spools, the most common first.
struct Empty {
    char name[48] = {};   // brand, or the name of a spool type
    int32_t label_g = kUnknown;
    int32_t g = 0;
    uint16_t n = 0;       // number of spools with it
};
std::vector<Empty> empties(const Inventory &inv, size_t max);
// Spool types the user has entered in the browser ([{"name": …, "g": …}]), in their order; invalid ones are left out.
std::vector<Empty> from_types(JsonVariantConst types, size_t max);

}  // namespace core::weigh
