#include "state.hpp"

#include <new>

#include "esp_heap_caps.h"

namespace state {
namespace detail {
std::mutex mutex;
Common common;
std::atomic<uint8_t> configured{0};
const Printer none{};

Printer *printers()
{
    static Printer *const list = [] {
        void *mem = heap_caps_malloc(sizeof(Printer) * kMaxPrinters, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        return mem != nullptr ? new (mem) Printer[kMaxPrinters] : new Printer[kMaxPrinters];
    }();
    return list;
}
}  // namespace detail

void set_configured(int i, bool on)
{
    if (!valid_printer(i)) return;
    const uint8_t bit = static_cast<uint8_t>(1u << i);
    if (on) {
        detail::configured.fetch_or(bit);
    } else {
        detail::configured.fetch_and(static_cast<uint8_t>(~bit));
    }
}

Snapshot get(int printer)
{
    Snapshot out;
    get(out, printer);
    return out;
}

void get(Snapshot &out, int printer)
{
    std::lock_guard<std::mutex> lock(detail::mutex);
    static_cast<Common &>(out) = detail::common;
    out.index = printer;
    out.printer = valid_printer(printer) ? detail::printers()[printer] : detail::none;   // nothing left from the call before
}

const Tray *find_tray(const Printer &p, uint16_t slot)
{
    const int unit = core::slot::unit_of(slot), tray = core::slot::tray_of(slot);
    if (core::slot::external(slot)) return tray < p.external_count ? &p.external[tray] : nullptr;
    for (int u = 0; u < p.unit_count; u++) {
        if (p.units[u].id != unit) continue;
        for (int t = 0; t < p.units[u].tray_count; t++) {
            if (p.units[u].trays[t].id == tray) return &p.units[u].trays[t];
        }
    }
    return nullptr;
}

}  // namespace state
