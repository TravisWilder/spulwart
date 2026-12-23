#include "core/health.hpp"

#include <algorithm>

namespace core::health {

void ScaleWatch::lost(uint32_t now_s)
{
    for (int i = kLosses - 1; i > 0; i--) loss_[i] = loss_[i - 1];
    loss_[0] = now_s;
    losses_ = std::min(losses_ + 1, kLosses);
    started_ = false;   // the readings start over
}

void ScaleWatch::feed(const scale::Reading &r, uint32_t now_s)
{
    if (!r.valid) return;
    if (!started_ || r.calibrated != calibrated_) {
        started_ = true;
        calibrated_ = r.calibrated;
        steady_s_ = not_below_s_ = now_s;
    }
    if (r.stable) steady_s_ = now_s;
    if (!r.stable || r.grams > kBelowG) not_below_s_ = now_s;
}

Finding ScaleWatch::finding(uint32_t now_s) const
{
    if (losses_ == kLosses && now_s - loss_[kLosses - 1] < kLossWindowS) return Finding::ScaleLoose;
    if (!started_ || !calibrated_) return Finding::None;
    if (now_s - not_below_s_ >= kBelowS) return Finding::ScaleOffZero;
    if (now_s - steady_s_ >= kRestlessS) return Finding::ScaleRestless;
    return Finding::None;
}

Finding find(bool reader_missing, bool scale_connected, bool scale_calibrated, Finding watch)
{
    if (reader_missing) return Finding::ReaderMissing;
    if (watch == Finding::ScaleLoose) return watch;
    if (!scale_connected) return Finding::ScaleMissing;
    if (!scale_calibrated) return Finding::ScaleUncalibrated;
    return watch;
}

const char *name(Finding f)
{
    switch (f) {
    case Finding::ReaderMissing: return "reader";
    case Finding::ScaleMissing: return "scale";
    case Finding::ScaleLoose: return "loose";
    case Finding::ScaleUncalibrated: return "uncalibrated";
    case Finding::ScaleOffZero: return "zero";
    case Finding::ScaleRestless: return "restless";
    case Finding::None: break;
    }
    return "";
}

}  // namespace core::health
