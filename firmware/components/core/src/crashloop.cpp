#include "core/crashloop.hpp"

namespace core::crashloop {
namespace {

constexpr uint32_t kMagic = 0x5357'4C50;   // "SWLP"

uint32_t checksum(const Memory &m) { return (m.magic ^ (m.crashes * 0x01000193u) ^ (m.safe << 16)) + 0x9E3779B9u; }

void store(Memory &m, uint32_t crashes, bool safe)
{
    m.magic = kMagic;
    m.crashes = crashes;
    m.safe = safe ? 1 : 0;
    m.check = checksum(m);
}

}  // namespace

Start boot(Memory &m, Reset why)
{
    if (m.magic != kMagic || m.check != checksum(m) || m.crashes >= kCrashes || m.safe > 1) store(m, 0, false);
    const bool safe = m.safe != 0;
    switch (why) {
        case Reset::PowerOn:
        case Reset::Restart:
            store(m, 0, false);
            return Start::Normal;
        case Reset::Brownout:
            return safe ? Start::Safe : Start::Normal;
        case Reset::Crash:
            break;
    }
    if (m.crashes + 1 < kCrashes) {
        store(m, m.crashes + 1, safe);
        return safe ? Start::Safe : Start::Normal;
    }
    store(m, 0, !safe);
    return safe ? Start::OtherSlot : Start::Safe;
}

void no_other(Memory &m) { store(m, 0, true); }

void settled(Memory &m) { store(m, 0, m.safe != 0); }

}  // namespace core::crashloop
