// What is wrong with the reader or the scale, in one finding at a time (the most basic one first),
// so that the display can say it in plain words together with the remedy. Plain C++, tested on the PC.
#pragma once

#include <cstdint>

#include "core/scale.hpp"

namespace core::health {

enum class Finding : uint8_t {
    None,
    ReaderMissing,       // the NFC reader does not answer
    ScaleMissing,        // no reading since the start
    ScaleLoose,          // readings stop again and again: loose contact
    ScaleUncalibrated,
    ScaleOffZero,        // clearly below zero: tared with something on it
    ScaleRestless,       // does not settle
};

// Watches the readings of the scale over time.
class ScaleWatch {
public:
    static constexpr int kLosses = 3;              // this often within kLossWindowS = loose contact
    static constexpr uint32_t kLossWindowS = 600;
    static constexpr uint32_t kRestlessS = 120;    // not steady for this long
    static constexpr float kBelowG = -10.0f;       // steady below this for kBelowS
    static constexpr uint32_t kBelowS = 5;

    void lost(uint32_t now_s);                     // the connection has just been lost
    void feed(const scale::Reading &r, uint32_t now_s);
    Finding finding(uint32_t now_s) const;         // only findings of this class, otherwise None

private:
    uint32_t loss_[kLosses] = {};
    int losses_ = 0;
    uint32_t steady_s_ = 0;      // last steady reading
    uint32_t not_below_s_ = 0;   // last reading that was not steadily below zero
    bool started_ = false, calibrated_ = false;
};

// Overall finding. watch: result of ScaleWatch.
Finding find(bool reader_missing, bool scale_connected, bool scale_calibrated, Finding watch);
const char *name(Finding f);   // for the web app: reader, scale, loose, uncalibrated, zero, restless; "" for None

}  // namespace core::health
