// Set a slot at the printer to the values of the assigned spool: manually (button on
// the slot card) and automatically when the user assigns a spool to a slot.
#pragma once

#include <cstdint>

namespace slotset {

enum class Result : uint8_t {
    Sent,        // command was sent, the response arrives through the printer's cmd_seq
    Same,        // printer already reports exactly these values
    Waiting,     // slot is empty or the AMS is still reading the tag: sent afterwards
    Printing,    // slot belongs to the current print: set afterwards
    Bambu,       // Bambu spool with a tag: the printer knows it by itself
    NoProfile,   // no Bambu profile known for this material
    NoSpool,     // no spool assigned
    NoSigning,   // write access not set up
    Failed,      // printer not connected or signing failed
};
const char *result_name(Result r);

// Button "Set at the printer": always send.
Result send(uint16_t slot);

// After an assignment by the user (not after the silent one of a Bambu spool) and
// after the user has changed a spool that is in a slot.
Result assigned(uint16_t slot);

// After every report, outside the state lock: catch up on waiting slots.
void observe();
// At the start, after ams::start(): a spool that lies in an AMS HT without being fed waits on.
void resume();

// For the slot card: what a slot that had to wait (Waiting, Printing) waits for now, or how it ended.
struct Progress {
    enum class Step : uint8_t {
        None,       // nothing known: did not wait, or the assignment is gone
        NoSpool,    // waits for the spool
        Reading,    // the spool is in, the AMS is still busy with it
        Printing,   // waits for the end of the print
        Done,       // caught up, see result
    };
    Step step = Step::None;
    Result result = Result::Same;
    uint32_t base_seq = 0;   // the printer's cmd_seq before sending
};
Progress progress(uint16_t slot);

}  // namespace slotset
