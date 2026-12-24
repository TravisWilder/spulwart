// Values for "Set at the printer": type, Bambu profile and nozzle temperatures from
// the spool. Plain C++, testable on the PC.
#pragma once

#include "core/spool.hpp"

namespace core::filament {

struct Setting {
    char type[16] = {};   // tray_type
    char idx[12] = {};    // tray_info_idx (filament profile)
    int temp_min = 0;
    int temp_max = 0;
};

// The slot as reported by the printer; empty type = slot without details.
struct Current {
    const char *type = "";
    const char *idx = "";
    int temp_min = 0;
    int temp_max = 0;
};

// If the spool has its own profile (profile_id), that one applies. Otherwise:
// if the printer already reports the same material, its profile is kept (it may be
// more specific than the generic one), but the type follows the spool: "PLA+" becomes "PLA"
// unless the spool says "PLA+" too. Otherwise the generic Bambu profile for the
// spool's material. The spool's temperatures always take precedence.
// false: material unknown, then send nothing.
bool setting_for(const Spool &sp, const Current &cur, Setting &out);

// Generic profiles for the selection in the web app. Index from 0; false = end of the list.
bool generic(int i, const char **type, const char **idx);

}  // namespace core::filament
