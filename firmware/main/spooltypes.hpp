// Empty weights to choose from on the display: the spool types entered in the browser
// (/data/web_spooltypes.json), then what the user's own spools provide.
#pragma once

#include <cstddef>
#include <vector>

#include "core/weigh.hpp"

namespace spooltypes {

// Reads the flash: only from a task with its stack in internal memory (LVGL, web).
std::vector<core::weigh::Empty> list(size_t max);

}  // namespace spooltypes
