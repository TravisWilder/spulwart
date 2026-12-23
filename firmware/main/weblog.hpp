// Console log for the web UI: the latest lines of the ESP-IDF log output in PSRAM, since the
// last boot (core/logring.hpp). The console keeps working. Nothing is written to flash, so
// tasks with a stack in PSRAM may log as before.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace weblog {

void start();   // first thing in app_main

struct Part {
    uint32_t first = 0;   // oldest line still kept
    uint32_t next = 0;    // line after the last one in `text`
    uint32_t end = 0;     // line the next message will get
    std::string text;     // lines ending with '\n'
};
// Lines from `since` on, at most about `max` bytes.
Part read(uint32_t since, size_t max);

}  // namespace weblog
