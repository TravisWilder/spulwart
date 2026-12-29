// The device's event list: a ring of the latest events (boot, Wi-Fi, printer, prints,
// spools, tags, update). Only kinds, numbers and short identifiers: no addresses, no
// names of networks or people, no keys. Plain C++, testable on the PC.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::events {

enum class Kind : uint8_t {
    Boot,         // text: reason for the restart
    WifiUp,
    WifiDown,     // value: reason given by the Wi-Fi driver
    PrinterUp,
    PrinterDown,
    JobStart,
    JobEnd,       // text: finished, failed; value: percent
    Used,         // spool, value: 0.1 g
    WeighNeeded,  // spool: amount unknown
    Assigned,     // spool, slot
    Unassigned,   // spool, slot
    Command,      // text: the printer's reply to a command, slot = 0
    Weighed,      // spool, value: g
    TagWritten,   // spool
    TagErased,
    Empty,        // spool: marked as used up
    Hms,          // text: code
    LoginFailed,
    Settings,     // text: section
    UpdateOk,     // text: version
    UpdateFailed, // text: reason
    Crash,        // text: task, value: uptime in seconds (recorded after the restart)
    WifiRoam,     // switch to a stronger access point; value: signal before, text: after
    PlugOn,       // smart plug; text: auto (after the print), extern (switched elsewhere). value: 0 = of the printer,
                  // otherwise of an AMS: 1, 2, … or 128, 129, … (AMS HT)
    PlugOff,
    DryStart,     // AMS is drying; text: AMS, value: set temperature (0 = not reported); temp and rh as measured
    DryEnd,       // text: AMS; temp and rh as measured: still warm, so the humidity reads lower than cold
    // Automatic drying; text: AMS, value: humidity in percent
    DryDue,       // too damp, waits for the approval
    DryDone,      // target reached
    DryStuck,     // target not reached in several passes
    DryStopped,   // ended before its time, approval withdrawn
    DryFailed,    // the AMS does not start
    Refill,       // another spool goes on with the filament during a print; spool, slot, value: layer
    WeighUndone,  // spool: the last weight was taken back
    SpoolsDried,  // entered as dried; text: AMS, value: number of spools
    kCount
};
const char *kind_name(Kind k);

inline constexpr uint16_t kNoSlot = 0xFFFF;
inline constexpr int16_t kNoTemp = INT16_MIN;

struct Event {
    int64_t time = 0;       // Unix time, 0 = clock not set yet
    uint32_t uptime_s = 0;
    uint32_t spool = 0;
    int32_t value = 0;
    uint16_t slot = kNoSlot;
    uint16_t repeat = 1;    // number of times in a row (same kind and values)
    Kind kind = Kind::Boot;
    uint8_t printer = 0;    // printer number, 0 = first (or not related to a printer)
    char text[32] = {};
    int8_t rh = -1;         // measured in the AMS: humidity in percent, -1 = unknown
    int16_t temp = kNoTemp; // … and degrees
};
static_assert(sizeof(Event) == 64);   // 150 of them in the PSRAM

class Log {
public:
    static constexpr size_t kMax = 150;
    // Identical events in direct succession count in one row (the latest time applies).
    void add(const Event &e);
    size_t size() const { return count_; }
    // 0 = newest
    const Event &newest(size_t i) const { return ring_[(head_ + kMax - 1 - i) % kMax]; }

private:
    Event ring_[kMax];
    size_t head_ = 0, count_ = 0;
};

}  // namespace core::events
