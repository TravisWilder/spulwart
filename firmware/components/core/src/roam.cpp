#include "core/roam.hpp"

namespace core {

bool Roam::sample(int rssi, uint32_t now_s)
{
    if (rssi == 0 || rssi >= kWeakDbm) {
        weak_ = false;
        if (rssi != 0) wait_ = kWaitS;
        return false;
    }
    if (!weak_) {
        weak_ = true;
        weak_since_ = now_s;
    }
    if (now_s - weak_since_ < kWeakForS || now_s < next_at_) return false;
    next_at_ = now_s + wait_;
    wait_ = wait_ * 2 > kMaxWaitS ? kMaxWaitS : wait_ * 2;
    return true;
}

}  // namespace core
