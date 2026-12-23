// Remembers a crash across the restart (RTC memory): reason, running tasks and the
// call chain. This allows investigating it without a USB log:
//   tools/api.sh /api/diag | python3 tools/diag_view.py   (addresses: addr2line with the ELF)
//
// Hooks in before esp_panic_handler (linker option --wrap, see CMakeLists.txt).
#pragma once

#include <cstddef>
#include <cstdint>

namespace crash {

struct Info {
    char reason[48];
    char version[16];
    char task[2][16];      // running task per core
    uint32_t uptime_ms;
    int32_t core;          // core on which it happened
    uint32_t pc[20];
    uint32_t count;
};

// Once at boot: takes over the entry and clears it in RTC memory.
void start();
// false = the last restart was not a crash.
bool last(Info &out);

}  // namespace crash
