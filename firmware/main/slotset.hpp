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

}  // namespace slotset
