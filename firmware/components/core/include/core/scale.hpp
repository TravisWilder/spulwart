// Scale: filter the HX711 raw values, convert them to grams, detect a stable
// reading, track the zero point and capture a spool once when it is put on.
// Plain C++, testable on the PC.
//
// Steps per reading (10 per second):
//   raw value -> median of 5 (outliers) -> mean of 10 (1 s)
//   -> grams = (mean - tare) / raw-per-gram -> stable: range of the last 10 gram values < 1 g
#pragma once

#include <cstdint>

namespace core::scale {

struct Calibration {
    int32_t zero_raw = 0;   // raw value of the empty scale
    float raw_per_g = 0;    // slope; 0 = not calibrated. Negative if the load cell measures the other way round
    bool valid() const;
};

// Two-point calibration. false for implausible values: reference outside
// 10 g .. 20 kg, or a difference of less than 20 raw counts per gram.
bool calibrate(double raw_zero, double raw_ref, float ref_g, Calibration &out);

struct Reading {
    bool valid = false;     // enough readings for a filtered value
    double raw = 0;         // filtered raw value
    bool calibrated = false;
    float grams = 0;        // after tare; only if calibrated
    bool stable = false;    // only if calibrated
};

class Filter {
public:
    static constexpr int kMedian = 5;
    static constexpr int kWindow = 10;
    static constexpr float kStableG = 1.0f;     // range over 1 s
    static constexpr float kZeroBandG = 3.0f;   // track the zero point only this close to 0
    static constexpr int kZeroDelay = 30;       // ... and only after 3 s of stable readings

    void set_calibration(const Calibration &c);   // sets the tare to the zero point
    const Calibration &calibration() const { return cal_; }
    Reading add(int32_t raw);
    // Take the current weight as 0 g. false if there is no filtered value yet.
    bool tare();
    void reset();   // after the connection was lost

private:
    int32_t med_[kMedian] = {};
    int med_n_ = 0, med_pos_ = 0;
    double avg_[kWindow] = {};
    int avg_n_ = 0, avg_pos_ = 0;
    float hist_[kWindow] = {};
    int hist_n_ = 0, hist_pos_ = 0;
    Calibration cal_;
    double tare_raw_ = 0;
    double last_raw_ = 0;
    bool have_raw_ = false;
    int zero_ticks_ = 0;
};

// Capture when something is put on: once per placement, as soon as the weight is stable
// above kMinG. Empty (below kMinG) re-arms it; so does a stable change of more
// than kChangeG (spool swapped without emptying the scale).
class AutoCapture {
public:
    static constexpr float kMinG = 50.0f;
    static constexpr float kChangeG = 10.0f;
    // true = capture now; grams = rounded value.
    bool feed(const Reading &r, int32_t &grams);
    // New target spool: capture the weight on the scale again.
    void rearm() { armed_ = true; }

private:
    bool armed_ = true;
    float last_ = 0;
};

// Something put on the scale? Wakes the display when it is off. The reference follows
// slow drift and every removal, so that only putting something on triggers.
// Calibrated: increase by kWakeG. Without calibration the direction is unknown
// (the load cell may measure the other way round): change of the raw value by kWakeRaw
// in either direction, so in that case removing something triggers as well.
class LoadWake {
public:
    static constexpr float kWakeG = 30.0f;
    static constexpr double kWakeRaw = 20000;   // ~7..40 g with common 1..5 kg cells
    static constexpr int kQuiet = 5;   // this many quiet values after triggering, then armed again
    // true = just put on (once per placement; after that the new value is the reference).
    bool feed(const Reading &r);
    void reset() { have_ = false; }

private:
    bool have_ = false;
    bool calibrated_ = false;
    bool settling_ = false;   // after triggering: value is still rising (averaged over 1 s)
    int quiet_n_ = 0;
    double base_ = 0;
};

}  // namespace core::scale
