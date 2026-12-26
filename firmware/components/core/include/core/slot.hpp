// Key of a slot, unique across all printers: unit * 256 + printer * 16 + slot.
// For the first printer (number 0) this is the same number the printer itself uses
// (unit * 256 + slot), so stored assignments from the time with only one
// printer stay valid. External spool holders: unit 255, slot = index in the printer's list.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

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
constexpr bool ht(uint16_t slot) { return unit_of(slot) >= 128 && unit_of(slot) != kExternal; }   // of an AMS HT

// Convert a value from the printer ("snow", "mapping", active slot); kNone stays kNone.
constexpr uint16_t from_printer(uint16_t raw, int printer)
{
    return raw == kNone ? kNone : make(printer, raw >> 8, raw & 0xFF);
}

// If the key comes from outside (web): are printer and slot possible?
constexpr bool valid(uint16_t slot) { return slot != kNone && printer_of(slot) < kMaxPrinters && tray_of(slot) < 4; }

// Names as on the printer's own display (user, 2026-12-25): the units are AMS-A, AMS-B, … and AMS HT-A, …,
// their slots A1 to A4, B1, …; an AMS HT has only one slot, HT-A. The external spool holders are Ext 1 and Ext 2.
// Everything that names a unit or a slot takes it from here, the web app has a copy of unit_name (lib/tile.js).
inline void unit_name(int unit, char *out, size_t cap)
{
    const int u = unit & 0xFF;
    snprintf(out, cap, u >= 128 ? "AMS HT-%c" : "AMS-%c", 'A' + (u & 0x7F) % 26);
}
inline void name(uint16_t slot, char *out, size_t cap)
{
    const int unit = unit_of(slot), tray = tray_of(slot);
    if (unit == kExternal) snprintf(out, cap, "Ext %d", tray + 1);
    else if (unit >= 128) snprintf(out, cap, "HT-%c", 'A' + (unit - 128) % 26);
    else snprintf(out, cap, "%c%d", 'A' + unit % 26, tray + 1);
}

}  // namespace core::slot
