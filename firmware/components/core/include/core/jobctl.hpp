// Control the running print: which commands exist, when they are allowed, and the
// estimated end time. Plain C++, testable on the PC.
// Source of the commands: public protocol description OpenBambuAPI (mqtt.md).
#pragma once

#include <cstdint>

namespace core::jobctl {

enum class Action : uint8_t { Pause, Resume, Stop };

// "pause", "resume", "stop": name in the protocol and in the web API.
const char *name(Action a);
bool parse(const char *text, Action &out);

// state as reported by the printer (gcode_state).
bool allowed(Action a, const char *state);
// Printing or preparing (not paused): only then is there an end time.
bool progressing(const char *state);

// End time in seconds since 1970. The printer reports the remaining time in whole minutes;
// to keep the display from jumping back and forth by a minute, the previous value
// (0 = none) is kept as long as it differs by less than kKeepS.
inline constexpr int64_t kKeepS = 90;
int64_t finish_at(int64_t now, int remaining_min, int64_t previous);

}  // namespace core::jobctl
