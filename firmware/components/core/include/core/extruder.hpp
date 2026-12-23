// Which slot is currently loaded in the extruder (filament loaded). Plain C++.
//
// Two forms in the report (sources: OpenBambuAPI mqtt.md for ams.tray_now;
// ha-bambulab issues #1238, #1363, #2428 for device.extruder on H2 printers):
//   - ams.tray_now (older printers with one extruder): AMS * 4 + slot,
//     254 = external spool, 255 = none. On H2 printers only the slot number.
//   - device.extruder (H2D, H2C): state bits 0-3 = number of extruders, bits 4-7 =
//     current extruder; per extruder info[] with id, snow (bits 8-15 = AMS ID,
//     254/255 = external, bits 0-7 = slot, 0xFF = none) and info (bit 1 =
//     filament in the extruder).
#pragma once

#include <cstdint>

namespace core::extruder {

inline constexpr uint16_t kNone = 0xFFFF;

struct Info {
    uint8_t id = 0;
    uint32_t snow = 0xFFFF;
    uint32_t info = 0;
};

// Result: AMS ID * 256 + slot (AMS HT: 128..135), external spool: 254 or
// 255 * 256 (the ID of the external spool holder). kNone = none or unknown.
// state < 0 or n == 0: tray_now applies (< 0 = unknown).
uint16_t active(int32_t state, const Info *info, int n, int tray_now);

// The same for one extruder of a printer with several: the slot whose filament is loaded in it.
// Extruder 0 is the right one, 1 the left one (as in the K profiles, see core/cali.hpp).
inline constexpr uint8_t kRight = 0, kLeft = 1;
uint16_t loaded(const Info *info, int n, uint8_t extruder);

}  // namespace core::extruder
