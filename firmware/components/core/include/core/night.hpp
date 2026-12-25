// Schedule for automatic drying: a daily time window, and the power for it. Within the window the
// printer and the AMS with a plug of their own are switched on if there is something to dry, and switched
// off afterwards.
// Plain C++, testable on the PC. What is dried and when a drying starts is decided in autodry.hpp.
//
// Rules for the power:
//  - Only what was switched on here is switched off here. If someone prints in the meantime, the
//    printer stays on; if someone switches a plug off, it stays off until the window is over
//    (AMS: or until it is no longer needed).
//  - Several AMS can share a plug: it goes on as soon as one of them needs it, and off when none does any more
//    and all of them have cooled down. An AMS that already dries without its adapter does not switch it on.
//  - Without an approval, the printer is switched on once per window at most.
//  - While an AMS cools down after a drying that was started here, its power stays on: the humidity
//    measured afterwards decides whether another stage follows.
//  - It is switched off when nothing is left to do and every AMS has cooled down. Without a connection only
//    if the plug shows no load: someone may have started a print at the printer.
#pragma once

#include <cstdint>
#include <string>

#include "core/autodry.hpp"

namespace core::night {

struct Plan {
    bool on = false;
    bool ask = false;            // true: dries only what was approved; false: by itself
    uint8_t days = 0x7F;         // bit 0 = Monday: evenings on which the window begins (not with ask)
    int from = 23 * 60, to = 6 * 60;   // minutes since midnight, local time; to <= from: the next day
    int margin = 15;             // by itself: from this many percentage points above the target

    static constexpr int kMinMargin = 5, kMaxMargin = 40;
    static constexpr int kMinLength = 3 * 60;   // shorter ones are not enough for anything
    int length() const { return (to - from + 24 * 60 - 1) % (24 * 60) + 1; }   // minutes
    bool valid() const;
    std::string text() const;    // for the settings: "1 auto 127 1380 360 15"
    void parse(const std::string &text);   // invalid text: the defaults, switched off
};

struct Window {
    int64_t start = 0, end = 0;  // Unix time, 0 = none
    bool open(int64_t now) const { return start > 0 && now >= start && now < end; }
};
// The open window, otherwise the next one. Uses the time zone of the C library.
Window window(const Plan &p, int64_t now);

// --- Power ---

struct Socket {
    bool set = false;            // a smart plug is configured
    bool known = false;          // it answers; otherwise "on" does not apply
    bool on = false;
    bool busy = false;           // is just being switched
};
struct Unit {                    // an AMS, from the last report if the printer is off
    int id = -1;
    bool reported = false;       // in the current report
    bool damp = false;           // above the threshold of the schedule according to the last cold value
    bool wants = false;          // approved and allowed to start (autodry::Auto::wants)
    bool active = false;         // is starting or drying
    bool cooling = false;        // dried here, result still open
    int temp = autodry::Unit::kNoTemp;
    Socket socket = {};          // of its own power adapter, if there is one
    int plug = -1;               // the AMS under which that plug is kept, -1 = this one
    int plug_id() const { return plug >= 0 ? plug : id; }
};
struct View {
    Window window;
    bool automatic = false;      // dries by itself on this window
    bool online = false;         // connected to the printer
    bool busy = false;           // a print is running
    bool load = false;           // the plug of the printer shows more than an idle printer needs
    Socket printer;
    int count = 0;
    Unit units[autodry::kMaxUnits];
};
struct Step {
    int printer = -1;            // switch the printer: 1 = on, 0 = off, -1 = leave it
    int unit = -1;               // switch the plug of this AMS, -1 = none
    bool unit_on = false;
    bool changed = false;        // worth saving
};

class Power {
public:
    static constexpr int64_t kIdleS = 600;       // nothing to do for this long before switching off
    static constexpr int64_t kBootS = 900;       // that long the printer has to come up and report
    static constexpr int64_t kStartS = 2 * 3600 + kBootS;   // less time left: not worth switching on
    static constexpr int kCoolC = 45;            // AMS cooled down
    static constexpr int64_t kLeaveS = 120;      // asked to switch off, still on and not asked again: it was refused

    Step step(const View &v, int64_t now);

    // What was switched on here; for saving and restoring.
    struct Own {
        uint8_t printer = 0;
        int32_t units[autodry::kMaxUnits] = {-1, -1, -1, -1, -1, -1, -1, -1};
    };
    const Own &own() const { return own_; }
    // What else has to survive a restart within a window: otherwise the printer could be switched on
    // a second time by itself, or again after someone switched it off.
    struct Memo {
        int64_t used = 0;        // end of the window in which the printer was switched on by itself
        int64_t window = 0;      // end of the window the two "declined" belong to
        int32_t declined_units[autodry::kMaxUnits] = {-1, -1, -1, -1, -1, -1, -1, -1};   // AMS switched off by someone
        uint8_t declined = 0;    // the printer was switched off by someone during the window
    };
    Memo memo() const;
    void restore(const Own &o);
    void restore(const Own &o, const Memo &m);
    bool owns(int unit) const;
    bool declined(int unit) const;   // someone switched its plug off: goes on without it

private:
    Own own_;
    bool seen_on_ = false, leaving_ = false;     // printer: was on since then; was told to switch off
    bool declined_ = false;                      // someone switched it off during the window
    int64_t used_ = 0;                           // end of the window in which it was switched on by itself
    int64_t window_ = 0;                         // end of the window that was open last
    int64_t on_at_ = 0, idle_since_ = 0, leave_at_ = 0;   // leave_at_: when it was last told to switch off
    struct Extra {
        int id = -1;
        bool seen_on = false, leaving = false, declined = false;
        int64_t idle_since = 0, leave_at = 0;
    } extra_[autodry::kMaxUnits];
    Extra *extra(int id);
    void set_own(int id, bool on);
};

}  // namespace core::night
