// Only what the headers in main/ need.
#pragma once
#include <cstdint>
typedef uint32_t TickType_t;
#ifndef pdMS_TO_TICKS
#define pdMS_TO_TICKS(ms) (ms)
#endif
