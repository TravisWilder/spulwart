// When the device looks for a stronger access point. The Wi-Fi driver never switches by itself
// as long as the connection holds. Rule: search only when the signal stays weak, switch only
// for a clear gain, and wait longer and longer after unsuccessful searches.
// With a good signal nothing happens. Plain C++, testable on the PC.
#pragma once

#include <cstdint>

namespace core {

class Roam {
public:
    static constexpr int kWeakDbm = -75;      // below this the signal counts as weak
    static constexpr int kGainDb = 8;         // how much stronger the other one must be
    static constexpr uint32_t kWeakForS = 30;
    static constexpr uint32_t kWaitS = 300, kMaxWaitS = 3600;

    // Every few seconds with the signal of the connection (0 = none). true: search now.
    bool sample(int rssi, uint32_t now_s);
    // Search result: strongest other access point (0 = none). true: switch.
    static bool worth(int current, int best) { return best != 0 && best - current >= kGainDb; }

private:
    bool weak_ = false;
    uint32_t weak_since_ = 0, next_at_ = 0, wait_ = kWaitS;
};

}  // namespace core
