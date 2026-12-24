// Diagnostics (GET /api/diag):
//  - When the minimum of free internal memory occurs: a timer checks the
//    minimum every 20 ms and records every drop of at least 256 bytes;
//    plus marks for the startup steps (Wi-Fi, printer, file search, ...).
//  - CPU time per task in percent of one core over the last 5 s, plus the
//    smallest free stack ever measured.
//  - Longest time a core did not get to idle (the task watchdog triggers after 5 s).
//  - Duration of the last web update (erase, receive, write, verify). Kept in
//    RTC memory, which survives the restart after the update.
//
// mark() is allowed from any task, even with its stack in PSRAM (RAM only, no flash).
#pragma once

#include <cstddef>
#include <cstdint>

namespace diag {

void start();

// name must stay valid permanently (string literal).
void mark(const char *name);

struct Mark {
    uint32_t t_ms;
    uint32_t free;
    uint32_t min;
    const char *name;
};

struct Drop {
    uint32_t t_ms;
    uint32_t min;
    uint32_t largest;   // largest free block at that moment
};

constexpr size_t kMaxMarks = 32;
constexpr size_t kMaxDrops = 32;

size_t marks(Mark *out, size_t cap);
size_t drops(Drop *out, size_t cap);

struct Load {
    char name[16];
    uint16_t pct_x10;      // share of one core in 0.1 %
    uint32_t stack_free;   // smallest free stack so far (bytes)
};
constexpr size_t kMaxTasks = 40;

// Returns the tasks by CPU time, descending; window_ms = length of the measuring window (0 = none yet).
size_t load(Load *out, size_t cap, uint32_t &window_ms);

// Periods of 300 ms or more in which the idle task of a core did not get to run.
struct Gap {
    uint32_t t_ms;   // end
    uint32_t ms;
    uint8_t core;
};
constexpr size_t kMaxGaps = 16;
// The last entries, oldest first; longest_ms = longest period per core since boot.
size_t gaps(Gap *out, size_t cap, uint32_t (&longest_ms)[2]);
void gaps_reset();   // before a measurement

struct Ota {
    uint32_t bytes;
    uint32_t erase_ms;
    uint32_t recv_ms;    // waiting for data from the network
    uint32_t write_ms;   // esp_ota_write
    uint32_t verify_ms;  // esp_ota_end (reads and verifies the image)
    uint32_t total_ms;
    char result[16];     // "ok" or error code
    char version[28];
    uint32_t stack_free; // smallest reserve of the writing task; 0 = written by a firmware before 0.41.5
};

void set_ota(const Ota &o);
bool last_ota(Ota &out);

}  // namespace diag
