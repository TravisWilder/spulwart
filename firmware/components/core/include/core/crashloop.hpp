// Safe mode after several quick crashes: counts crashes across restarts and decides how to start.
// Plain C++, testable on the PC. The memory belongs into RAM that survives a restart, but not a power cut.
#pragma once

#include <cstdint>

namespace core::crashloop {

inline constexpr uint32_t kCrashes = 3;                 // in a row
inline constexpr uint32_t kSettledMs = 5 * 60 * 1000;   // a start that lasts this long ends the row

enum class Reset : uint8_t {
    PowerOn,
    Restart,    // on purpose: button, update, settings
    Crash,      // exception, abort, watchdog
    Brownout,   // supply too weak: not the fault of the firmware, says nothing either way
};

enum class Start : uint8_t {
    Normal,
    Safe,        // only Wi-Fi, web app, inventory and update
    OtherSlot,   // safe mode crashes too: start the version in the other place (if it cannot: no_other())
};

struct Memory {
    uint32_t magic;
    uint32_t crashes;   // in a row
    uint32_t safe;      // 1 = in safe mode
    uint32_t check;
};

// Once per start, before anything that can crash. Broken or empty memory counts as a first start.
Start boot(Memory &m, Reset why);
// The other place holds no version that can be started: safe mode it is.
void no_other(Memory &m);
// Running for kSettledMs. Safe mode stays until a restart on purpose.
void settled(Memory &m);

}  // namespace core::crashloop
