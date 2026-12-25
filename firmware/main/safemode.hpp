// Safe mode: after three crashes in a row, each within 5 minutes after the start, only Wi-Fi, web app,
// inventory, log and update run. Printer connection, smart plugs, drying, scale, reader, Home Assistant,
// shelf light and SD card stay off, all settings can be changed. A restart on purpose (button, update) or
// a power cut ends it. If safe mode crashes three times as well, the version in the other place is started.
// Rules: core/crashloop.hpp. The count is kept in RTC memory.
#pragma once

#include <atomic>

namespace safemode {

inline std::atomic<bool> g_active{false};

// First thing at the start, before anything that can crash. May restart into the other version.
void start();
// Whoever starts a task or a connection on demand has to ask.
inline bool active() { return g_active.load(); }

}  // namespace safemode
