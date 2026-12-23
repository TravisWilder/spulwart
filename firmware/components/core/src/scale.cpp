#include "core/scale.hpp"

#include <algorithm>
#include <cmath>

namespace core::scale {

bool Calibration::valid() const { return raw_per_g != 0 && std::isfinite(raw_per_g); }

bool calibrate(double raw_zero, double raw_ref, float ref_g, Calibration &out)
{
    if (!(ref_g >= 10.0f && ref_g <= 20000.0f)) return false;
    const double per_g = (raw_ref - raw_zero) / ref_g;
    if (!std::isfinite(per_g) || std::fabs(per_g) < 20.0) return false;
    if (raw_zero < INT32_MIN || raw_zero > INT32_MAX) return false;
    out.zero_raw = static_cast<int32_t>(std::lround(raw_zero));
    out.raw_per_g = static_cast<float>(per_g);
    return true;
}

void Filter::set_calibration(const Calibration &c)
{
    cal_ = c;
    tare_raw_ = c.zero_raw;
    hist_n_ = hist_pos_ = 0;
    zero_ticks_ = 0;
}

void Filter::reset()
{
    med_n_ = med_pos_ = 0;
    avg_n_ = avg_pos_ = 0;
    hist_n_ = hist_pos_ = 0;
    have_raw_ = false;
    zero_ticks_ = 0;
}

bool Filter::tare()
{
    if (!have_raw_) return false;
    tare_raw_ = last_raw_;
    hist_n_ = hist_pos_ = 0;   // re-evaluate stability
    zero_ticks_ = 0;
    return true;
}

Reading Filter::add(int32_t raw)
{
    Reading r;
    med_[med_pos_] = raw;
    med_pos_ = (med_pos_ + 1) % kMedian;
    if (med_n_ < kMedian) med_n_++;
    // Median by insertion sort (at most 5 values)
    int32_t sorted[kMedian] = {};
    for (int i = 0; i < med_n_; i++) {
        int j = i;
        while (j > 0 && sorted[j - 1] > med_[i]) {
            sorted[j] = sorted[j - 1];
            j--;
        }
        sorted[j] = med_[i];
    }
    const double median = sorted[med_n_ / 2];

    avg_[avg_pos_] = median;
    avg_pos_ = (avg_pos_ + 1) % kWindow;
    if (avg_n_ < kWindow) avg_n_++;
    if (med_n_ < kMedian || avg_n_ < kWindow) return r;   // filter not filled yet

    double sum = 0;
    for (int i = 0; i < avg_n_; i++) sum += avg_[i];
    last_raw_ = sum / avg_n_;
    have_raw_ = true;
    r.valid = true;
    r.raw = last_raw_;
    if (!cal_.valid()) return r;

    r.calibrated = true;
    r.grams = static_cast<float>((last_raw_ - tare_raw_) / cal_.raw_per_g);
    hist_[hist_pos_] = r.grams;
    hist_pos_ = (hist_pos_ + 1) % kWindow;
    if (hist_n_ < kWindow) hist_n_++;
    if (hist_n_ == kWindow) {
        const auto [lo, hi] = std::minmax_element(hist_, hist_ + kWindow);
        r.stable = *hi - *lo < kStableG;
    }

    // Track the zero point slowly (temperature drift), only while the scale is stable and almost empty.
    if (r.stable && std::fabs(r.grams) < kZeroBandG) {
        if (++zero_ticks_ >= kZeroDelay) tare_raw_ += (last_raw_ - tare_raw_) * 0.05;
    } else {
        zero_ticks_ = 0;
    }
    return r;
}

bool AutoCapture::feed(const Reading &r, int32_t &grams)
{
    if (!r.valid || !r.calibrated) return false;
    if (r.grams < kMinG) {
        armed_ = true;
        return false;
    }
    if (!r.stable) return false;
    if (!armed_ && std::fabs(r.grams - last_) <= kChangeG) return false;
    armed_ = false;
    last_ = r.grams;
    grams = static_cast<int32_t>(std::lround(r.grams));
    return true;
}

bool LoadWake::feed(const Reading &r)
{
    if (!r.valid) return false;
    const double v = r.calibrated ? r.grams : r.raw;
    if (!have_ || calibrated_ != r.calibrated) {   // first value or calibration changed
        have_ = true;
        calibrated_ = r.calibrated;
        settling_ = false;
        base_ = v;
        return false;
    }
    const double d = v - base_;
    const double limit = r.calibrated ? kWakeG : kWakeRaw;
    if (settling_) {   // reference follows until the value is stable
        quiet_n_ = std::fabs(d) < limit / 10 ? quiet_n_ + 1 : 0;
        if (quiet_n_ >= kQuiet) settling_ = false;
        base_ = v;
        return false;
    }
    const bool hit = r.calibrated ? d >= limit : std::fabs(d) >= limit;
    if (hit) {
        base_ = v;
        settling_ = true;
        quiet_n_ = 0;
        return true;
    }
    if (r.calibrated && d < 0) {
        base_ = v;   // removed or drifting down: follow at once
    } else if (std::fabs(d) < limit / 3) {
        base_ += d * 0.02;   // absorb small drift slowly; putting something on is faster
    }
    return false;
}

}  // namespace core::scale
