// Event list (core/events.hpp) on the device: only in PSRAM, since the last boot.
// Can be called from any task; does not write to flash.
#pragma once

#include <vector>

#include "core/events.hpp"

namespace events {

using Kind = core::events::Kind;

struct With {   // named details, all optional
    uint32_t spool = 0;
    uint16_t slot = core::events::kNoSlot;
    int32_t value = 0;
    int printer = 0;
    const char *text = "";
    int rh = -1;                                 // measured in the AMS, -1 = unknown
    int temp = core::events::kNoTemp;
};
void add(Kind kind, const With &w = {});
// Newest first.
std::vector<core::events::Event> list();

}  // namespace events
