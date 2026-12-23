// NFC reader PN532 over SPI. A dedicated task waits for a
// tag, reads its NDEF content, publishes it in the shared state (state::Nfc) and,
// while the tag stays on the reader, checks whether it is still there. Writing
// also runs in this task; other tasks only queue a job.
#pragma once

#include <cstdint>

#include "esp_err.h"

namespace nfc {

esp_err_t start();

// Validate and store the base key for Bambu tags (never returned, never logged).
// Empty = delete. false = not 16 bytes in hex. Not from tasks with a PSRAM stack.
bool store_bambu_key(const char *text);
bool bambu_key_set();

enum class WriteResult : uint8_t {
    None,
    Ok,
    NoTag,         // no tag on the reader
    WrongTag,      // a different tag than the spool's
    NotWritable,   // not an NTAG/Ultralight, no NDEF area, or locked
    TooSmall,
    NoSpool,
    Failed,        // transfer or verification after writing
    Busy,          // another job is running
    Timeout,
};
const char *write_result_name(WriteResult r);

// Job: write spool `spool_id` to the tag with the identifier `uid` that is on the
// reader. Returns immediately; the result is then in state::Nfc
// (write_seq, write_result). Returns None = accepted, otherwise the reason.
WriteResult request_write(uint32_t spool_id, const char *uid);

// Write the address of a storage location to its tag.
WriteResult request_write_location(const char *name, const char *uid);
// Erase the tag (removes the NDEF content). Afterwards it is also unlinked in the inventory.
WriteResult request_erase(const char *uid);

// Like request_write, but waits for the result (do not call it from the
// user interface). with_data: data was written too, or only the address.
WriteResult write_and_wait(uint32_t spool_id, const char *uid, int timeout_ms, bool *with_data);
WriteResult write_location_and_wait(const char *name, const char *uid, int timeout_ms);
WriteResult erase_and_wait(const char *uid, int timeout_ms);

}  // namespace nfc
