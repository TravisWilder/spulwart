// Key of a slot, unique across all printers: unit * 256 + printer * 16 + slot.
// For the first printer (number 0) this is the same number the printer itself uses
// (unit * 256 + slot), so stored assignments from the time with only one
// printer stay valid. External spool holders: unit 255, slot = index in the printer's list.
#pragma once

#include <cstdint>

namespace core::slot {

inline constexpr uint16_t kNone = 0xFFFF;
inline constexpr int kExternal = 255;
inline constexpr int kMaxPrinters = 3;

constexpr uint16_t make(int printer, int unit, int tray)
{
    return static_cast<uint16_t>((unit & 0xFF) << 8 | (printer & 0xF) << 4 | (tray & 0xF));
}
constexpr int printer_of(uint16_t slot) { return (slot >> 4) & 0xF; }
constexpr int unit_of(uint16_t slot) { return slot >> 8; }
constexpr int tray_of(uint16_t slot) { return slot & 0xF; }
constexpr bool external(uint16_t slot) { return slot != kNone && unit_of(slot) == kExternal; }

// Convert a value from the printer ("snow", "mapping", active slot); kNone stays kNone.
constexpr uint16_t from_printer(uint16_t raw, int printer)
{
    return raw == kNone ? kNone : make(printer, raw >> 8, raw & 0xFF);
}

// If the key comes from outside (web): are printer and slot possible?
constexpr bool valid(uint16_t slot) { return slot != kNone && printer_of(slot) < kMaxPrinters && tray_of(slot) < 4; }

}  // namespace core::slot
