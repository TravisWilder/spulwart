// Automatic drying: watches the humidity in every AMS that can dry, proposes the ones that
// are too damp and, once the user has approved, dries them until the target humidity is
// reached, several at the same time if the printer has enough power. Plain C++, testable on the PC.
//
// Rules:
//  - Nothing heats without an approval. It covers the AMS that are due at that moment, lasts
//    kApprovalS and ends early if a drying stops before its time (someone intervened).
//  - Humidity is only judged when the AMS has cooled down: warm air shows a much lower relative
//    humidity although nothing got drier (43 % at 25 degrees read about 11 % at 50 degrees).
//  - Drying goes in stages of half the usual duration (stage_hours) with a measurement after each one,
//    so that an AMS that needs only 6 hours does not get 12. The target cannot be measured while heating:
//    30 % at 25 degrees would read about 4 % at 65 degrees.
//  - Which AMS may heat at the same time is up to the printer: it reports for each one whether there is
//    enough power (the AMS HT and an AMS 2 Pro with an adapter have their own). One start at a time, and
//    the next one only when the report reflects the last one. If an AMS does not start next to others or
//    during a print, it waits until one of them is done or the print is over.
//  - During a print only AMS dry from which that print takes no filament. If a print needs an AMS that is
//    being dried, its drying is stopped; the approval stays, it goes on after the print.
//  - Schedule (night.hpp): by itself, an AMS above a threshold of its own is approved within the time window;
//    or approved AMS wait for the window. Either way a drying ends by the end of the window: the printer is
//    given a shorter duration, so it stops even if this device fails. An approval by hand outside of the window
//    applies at once, but only to the first stage: whoever dries at night does not want the next ones by day. If someone stops a drying within the window,
//    nothing more is approved by itself in it. Stages count across several nights, so kMaxPasses applies there, too.
//  - After kMaxPasses stages without reaching the target, the AMS is set aside: then the desiccant is
//    used up or the lid leaks, and more heating does not help.
//
// Sources for the target values: Prusa's published maximum humidity per material (help.prusa3d.com,
// USS Drybox) and Bambu Lab's general limit of 20 % for storing filament (wiki.bambulab.com, Sealed Box).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/dry.hpp"

namespace core::autodry {

inline constexpr int kMaxUnits = 8;

// --- Target humidity ---

inline constexpr int kByMaterial = 0, kNever = -1;           // instead of a percentage
inline constexpr int kMinGoal = 10, kMaxGoal = 60, kGoalStep = 5;
inline constexpr int kMargin = 10;                           // due from target + margin
inline constexpr int kSlack = 3;                             // this much below it still counts as too damp
// Lowest target of the inserted materials; 0 = no spool inserted, nothing to dry.
int goal_for(const dry::Loaded *l, size_t n);
bool valid_goal(int goal);                                   // percentage, kByMaterial or kNever

// The user's choice per AMS, everything else by material. Text for the settings: "0=25,128=off".
class Goals {
public:
    int get(int unit) const;
    bool set(int unit, int goal);                            // false = invalid or full
    std::string text() const;
    void parse(const std::string &text);                     // ignores what it does not understand

private:
    struct Entry {
        int unit = -1;
        int goal = kByMaterial;
    } list_[kMaxUnits];
};

// --- Procedure ---

// Duration of one stage; full: usual duration for the material (dry::plan).
constexpr int stage_hours(int full) { return full > 1 ? (full + 1) / 2 : full; }

struct Unit {                    // an AMS as the printer last reported it
    int id = -1;
    bool can_dry = false;
    int goal = 0;                // target in percent, 0 = do not watch
    int rh = -1;                 // percent, -1 = not reported
    int temp = kNoTemp;          // degrees
    int left_min = 0;            // drying: remaining minutes
    bool blocked = false;        // the printer reports an obstacle (dry::why)
    bool power = false;          // the obstacle is only the power: goes away when others are done
    bool in_use = false;         // the running print takes filament from it
    bool dark = false;           // its own power adapter is off and about to be switched on: no start before that
    static constexpr int kNoTemp = -1000;
};
struct View {
    bool fresh = false;          // connected and reported since; otherwise nothing changes
    bool ready = false;          // the printer accepts commands
    bool busy = false;           // a print is running or paused
    bool use_known = false;      // in_use is known; otherwise nothing starts during a print
    int64_t window_start = 0, window_end = 0;   // time window of the schedule while it is open, otherwise 0
    int night_margin = 0;        // approve by itself within the window from this far above the target, 0 = do not
    bool only_window = false;    // approved AMS start only within the window
    bool later_in_window = false;   // … at least from the second stage on (there is a schedule)
    int count = 0;
    Unit units[kMaxUnits];
    // Has to wait for the end of the print.
    bool held(const Unit &u) const { return busy && (!use_known || u.in_use); }
};

enum class Phase : uint8_t {
    Idle,       // dry enough, or not watched
    Due,        // too damp, waits for the approval
    Queued,     // approved, waits for its turn
    Starting,   // command sent, the AMS does not report drying yet
    Drying,
    Cooling,    // drying is over, humidity cannot be judged yet
    Stuck       // target not reached in kMaxPasses stages
};
const char *phase_name(Phase p);

enum class Note : uint8_t { None, Stopped, StartFailed, Expired };   // why an approval ended early
const char *note_name(Note n);

struct Track {
    int32_t id = -1;
    Phase phase = Phase::Idle;
    Note note = Note::None;
    uint8_t pass = 0;            // completed stages since the approval
    uint8_t tries = 0;           // failed starts
    bool own = false;            // the current or last drying was started here
    uint8_t night = 0;           // 1 = approved by the schedule, ends with its window
    int16_t base_temp = Unit::kNoTemp;   // before heating
    int64_t since = 0;           // start of the phase
    int64_t above_since = 0;     // too damp since, 0 = is not
    int64_t approved_until = 0;
    int64_t retry_at = 0;
    int64_t heat_end = 0;        // expected end of the drying; when it is over, its real end
    int64_t off_since = 0;       // reported as off since, 0 = is on
};

enum class What : uint8_t { Due, Done, Stuck, Stopped, StartFailed };
struct Event {
    What what = What::Due;
    int unit = -1;
    int rh = -1;
};

struct Step {
    int start = -1;              // AMS that has to be started now, -1 = none
    int64_t until = 0;           // … and be done by then, 0 = no limit
    int stop = -1;               // AMS whose drying has to be stopped because the print needs it, -1 = none
    int events = 0;
    Event event[kMaxUnits * 2];
    bool changed = false;        // worth saving
};

class Auto {
public:
    static constexpr int64_t kDampS = 3600;            // an opened lid does not count; only kReportS if the printer was off that long
    static constexpr int64_t kApprovalS = 72 * 3600;
    static constexpr int kMaxPasses = 4;               // stages, together twice the usual duration
    static constexpr int kMaxTries = 3;
    static constexpr int64_t kStartS = 90;             // the AMS must report drying within this time
    static constexpr int64_t kRetryS = 600;
    static constexpr int64_t kNightMinS = 2 * 3600;    // less time left in the window: no further start
    static constexpr int64_t kForgetS = 7 * 86400;     // older stages no longer count
    static constexpr int64_t kReportS = 180;           // after connecting, before the schedule trusts the humidity
    static constexpr int64_t kSettleS = 120;           // until the reports reflect a start or a new print
    static constexpr int64_t kYieldS = 600;            // ended this soon after a print began: made way for it
    static constexpr int64_t kOffHoldS = 60;           // the report flickers when drying ends
    static constexpr int64_t kEarlyS = 600;            // ended this much before its time: stopped by someone
    static constexpr int64_t kCoolMinS = 2 * 3600, kCoolMaxS = 6 * 3600;
    static constexpr int kCoolDelta = 3;               // cooled down: this close to the temperature before
    static constexpr int64_t kBriefS = 90;             // stopped this soon after its first report: did not get warm

    // now: Unix time. Call every few seconds up to a minute.
    Step step(const View &v, int64_t now);
    // Just switched on: the next step judges right away instead of after kDampS.
    void judge_now() { judge_now_ = true; }
    int approve(int64_t now);          // number of AMS now queued
    // Withdraws every approval. units: the AMS whose drying was started here and must be stopped; returns their number.
    int halt(int (&units)[kMaxUnits]);
    // Does the next stage of this AMS have to keep to the time window?
    static bool bound(const View &v, const Track &t) { return t.night != 0 || v.only_window || (v.later_in_window && t.pass > 0); }
    // Is a start allowed now as far as the time window is concerned?
    bool in_time(const View &v, const Track &t, int64_t now) const;
    // Approved, and nothing but the printer stands in the way of the start.
    bool wants(const View &v, int unit, int64_t now) const;
    // Still at work: an AMS dried here heats or cools down for its measurement, or an approved one can start.
    // Not: one the printer refuses anyway, or one that waits for the time window. Cutting the power now would
    // leave the drying unfinished.
    bool more(const View &v, int64_t now) const;
    bool retry(int unit);              // desiccant replaced: due again
    // Does its last cold value still hold? Not while it cools down after a drying that was not ours: it may be
    // dry by now, and only a new report can tell.
    bool judged(int unit, int64_t now) const;
    // After a power failure: whatever was approved needs a new approval.
    void drop_approvals();

    const Track *find(int unit) const;
    // For saving and restoring.
    const Track (&tracks() const)[kMaxUnits] { return tracks_; }
    void restore(const Track (&t)[kMaxUnits]);

private:
    Track tracks_[kMaxUnits];
    bool judge_now_ = false;
    // Only in memory, one bit per track: after a restart it is simply tried again.
    uint32_t load_ = 0;                // is heating
    uint32_t refused_ = 0;             // did not start next to others or during a print
    int64_t load_since_ = 0, busy_since_ = 0, stop_at_ = 0, fresh_since_ = 0;
    int64_t pause_since_ = 0;          // no reports since, 0 = there are
    bool rested_ = false;              // that pause lasted kDampS or longer
    bool night_off_ = false;           // someone stopped a drying: nothing by itself until the window is over
    Track *slot(int unit);
    void withdraw();
};

// --- Course of the humidity ---

class History {
public:
    static constexpr int kStepS = 1800, kSize = 336;   // seven days
    static constexpr uint8_t kNone = 0x7F, kHeating = 0x80;

    // One value per step; missing steps are filled with "none". true = a new value was added.
    bool add(int64_t now, int rh, bool heating);
    int size() const { return count_; }
    int64_t end() const { return last_ * kStepS; }     // time of the newest value
    // 0 = oldest; rh -1 = none
    int rh(int i) const;
    bool heating(int i) const { return (at(i) & kHeating) != 0; }
    bool plausible() const { return count_ >= 0 && count_ <= kSize && head_ >= 0 && head_ < kSize && last_ >= 0; }

private:
    uint8_t at(int i) const { return data_[(head_ + kSize - count_ + i) % kSize]; }
    void push(uint8_t v);
    int64_t last_ = 0;
    int32_t head_ = 0, count_ = 0;
    uint8_t data_[kSize] = {};
};

}  // namespace core::autodry
