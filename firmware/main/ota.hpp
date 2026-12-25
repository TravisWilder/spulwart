// Writes a firmware image to the free partition: shared path for the upload in the
// browser (web.cpp) and the download from the own update source (updater.cpp). Only one at a time.
// The calling task needs a stack in internal RAM (flash access).
#pragma once

#include <cstddef>
#include <cstdint>

#include "diag.hpp"
#include "esp_ota_ops.h"

namespace ota {

bool busy();   // is an update (or the restart after it) in progress?

// Progress for the web app: other browsers show the update too (/api/live).
enum class Phase : uint8_t { Idle, Preparing, Writing, Verifying, Restarting, Failed };
struct Progress {
    Phase phase = Phase::Idle;
    int percent = 0;                 // written
    char version[32] = {};           // of the new image, empty while unknown
    const char *error = nullptr;     // error code for Failed (stays for one minute)
};
Progress progress();
const char *phase_name(Phase p);

// The two places for the firmware: one runs, the other keeps the version before and is overwritten by
// the next update. The device goes back to it if a new version does not start.
enum class SlotState : uint8_t {
    Active,    // running
    Ready,     // a complete image, could be started
    Failed,    // was started after an update and did not come up
    Broken,    // incomplete, e.g. after an interrupted update
    Empty,
};
struct Slot {
    char label[17] = {};     // ota_0, ota_1
    char version[32] = {};   // empty if there is none
    SlotState state = SlotState::Empty;
};
// Returns the number (0 to 2), in the order of the partitions. The first call after a start or an update reads
// the whole other image once (~0.3 s). Needs a stack in internal RAM.
int slots(Slot (&out)[2]);
const char *slot_state_name(SlotState s);
// Selects the version in the other place for the next start; false = there is none that could be started.
// It is on trial like after an update: if it does not come up, the device returns to this one.
bool start_other();

class Writer {
public:
    // total: size of the image. Error code or nullptr.
    const char *open(size_t total);
    // The first block must contain the header and the app description (at least 288 bytes).
    const char *write(const void *data, size_t len);
    // Verifies the image and selects it for the next boot.
    const char *finish();
    // Finishes up (also after errors): measurements, event, display. failure = nullptr: success,
    // the caller then restarts the device. failure must be a string literal.
    void close(const char *failure);
    ~Writer();

    size_t written() const { return written_; }
    uint32_t recv_ms = 0;        // filled in by the caller
    const char *version() const { return stats_.version; }

private:
    esp_err_t erase_to(size_t end);

    const esp_partition_t *target_ = nullptr;
    esp_ota_handle_t ota_ = 0;
    size_t total_ = 0, written_ = 0, erased_ = 0;
    bool locked_ = false, started_ = false;
    int64_t t_start_ = 0, write_us_ = 0, erase_us_ = 0;
    int64_t rested_ = 0;     // end of the last break for the idle task
    diag::Ota stats_{};
};

}  // namespace ota
