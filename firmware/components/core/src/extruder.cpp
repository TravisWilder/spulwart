#include "core/extruder.hpp"

namespace core::extruder {

uint16_t active(int32_t state, const Info *info, int n, int tray_now)
{
    if (state >= 0 && n > 0) {
        const unsigned cur = (static_cast<uint32_t>(state) >> 4) & 0xF;
        for (int i = 0; i < n; i++) {
            if (info[i].id != cur) continue;
            if ((info[i].info & 0x2) == 0) return kNone;   // no filament in the extruder
            const unsigned unit = (info[i].snow >> 8) & 0xFF, tray = info[i].snow & 0xFF;
            if (tray == 0xFF) return kNone;
            return static_cast<uint16_t>(unit << 8 | tray);
        }
        return kNone;
    }
    if (tray_now < 0 || tray_now == 255) return kNone;
    if (tray_now == 254) return static_cast<uint16_t>(254u << 8);
    if (tray_now >= 128) return static_cast<uint16_t>(static_cast<unsigned>(tray_now) << 8);   // AMS HT, one slot
    return static_cast<uint16_t>((tray_now / 4) << 8 | (tray_now % 4));
}

}  // namespace core::extruder
