#include "core/autodry.hpp"

#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace core::autodry {

// ------------------------------------------------------------ Target humidity

int goal_for(const dry::Loaded *l, size_t n)
{
    int goal = 0;
    for (size_t i = 0; i < n; i++) {
        int g = 20;   // PETG, PC, TPU, PVA, PA …, and unknown material: be careful
        for (const char *p : {"PLA", "ABS", "ASA"}) {
            if (strncasecmp(l[i].material, p, strlen(p)) == 0) g = 30;
        }
        if (goal == 0 || g < goal) goal = g;
    }
    return goal;
}

bool valid_goal(int goal)
{
    return goal == kByMaterial || goal == kNever || (goal >= kMinGoal && goal <= kMaxGoal && goal % kGoalStep == 0);
}

int Goals::get(int unit) const
{
    for (const Entry &e : list_) {
        if (e.unit == unit && unit >= 0) return e.goal;
    }
    return kByMaterial;
}

bool Goals::set(int unit, int goal)
{
    if (unit < 0 || unit > 255 || !valid_goal(goal)) return false;
    Entry *place = nullptr;
    for (Entry &e : list_) {
        if (e.unit == unit) {
            place = &e;
            break;
        }
        if (e.unit < 0 && place == nullptr) place = &e;
    }
    if (place == nullptr) return goal == kByMaterial;
    if (goal == kByMaterial) *place = {};   // the default needs no entry
    else *place = {unit, goal};
    return true;
}

std::string Goals::text() const
{
    std::string out;
    for (const Entry &e : list_) {
        if (e.unit < 0) continue;
        if (!out.empty()) out += ',';
        out += std::to_string(e.unit) + '=' + (e.goal == kNever ? "off" : std::to_string(e.goal));
    }
    return out;
}

void Goals::parse(const std::string &text)
{
    *this = {};
    const char *p = text.c_str();
    while (*p != '\0') {
        char *end;
        const long unit = strtol(p, &end, 10);
        if (end != p && *end == '=') {
            const char *v = end + 1;
            if (strncmp(v, "off", 3) == 0) set(static_cast<int>(unit), kNever);
            else if (const long goal = strtol(v, &end, 10); end != v && goal > 0 && goal <= kMaxGoal) set(static_cast<int>(unit), static_cast<int>(goal));
        }
        p = strchr(p, ',');
        if (p == nullptr) break;
        p++;
    }
}

// ------------------------------------------------------------ Procedure

const char *phase_name(Phase p)
{
    static const char *const kNames[] = {"idle", "due", "queued", "starting", "drying", "cooling", "stuck"};
    return p <= Phase::Stuck ? kNames[static_cast<size_t>(p)] : "idle";
}

const char *note_name(Note n)
{
    static const char *const kNames[] = {"", "stopped", "start_failed", "expired"};
    return n <= Note::Expired ? kNames[static_cast<size_t>(n)] : "";
}

const Track *Auto::find(int unit) const
{
    for (const Track &t : tracks_) {
        if (t.id == unit && unit >= 0) return &t;
    }
    return nullptr;
}

Track *Auto::slot(int unit)
{
    Track *place = nullptr;
    for (Track &t : tracks_) {
        if (t.id == unit) return &t;
        if (t.id < 0 && place == nullptr) place = &t;
    }
    if (place != nullptr) {
        *place = {};
        place->id = unit;
    }
    return place;
}

// Approved AMS that are not heating yet go back to waiting for an approval.
void Auto::withdraw()
{
    for (Track &t : tracks_) {
        t.approved_until = 0;
        t.retry_at = 0;
        t.tries = 0;
        t.night = 0;
        if (t.phase == Phase::Queued || t.phase == Phase::Starting) t.phase = Phase::Due;
    }
}

int Auto::approve(int64_t now)
{
    int n = 0;
    for (Track &t : tracks_) {
        if (t.id < 0 || t.phase != Phase::Due) continue;
        t.phase = Phase::Queued;
        t.note = Note::None;
        t.pass = t.tries = t.night = 0;
        t.since = now;
        t.retry_at = 0;
        t.approved_until = now + kApprovalS;
        n++;
    }
    return n;
}

int Auto::halt(int (&units)[kMaxUnits])
{
    int n = 0;
    for (const Track &t : tracks_) {
        if (t.phase == Phase::Starting || (t.phase == Phase::Drying && t.own)) units[n++] = t.id;
    }
    withdraw();
    night_off_ = true;
    return n;
}

// Within the time that applies to this AMS?
bool Auto::in_time(const View &v, const Track &t, int64_t now) const
{
    return !bound(v, t) || (v.window_end > now && v.window_end - now >= kNightMinS);
}

bool Auto::wants(const View &v, int unit, int64_t now) const
{
    const Track *t = find(unit);
    if (t == nullptr || t->phase != Phase::Queued || t->approved_until <= now || !in_time(v, *t, now)) return false;
    for (int i = 0; i < v.count; i++) {
        if (v.units[i].id == unit && v.held(v.units[i])) return false;
    }
    return true;
}

bool Auto::more(const View &v, int64_t now) const
{
    bool heat = false;
    for (int i = 0; i < v.count; i++) heat = heat || v.units[i].left_min > 0;
    for (int i = 0; i < v.count; i++) {
        const Unit &u = v.units[i];
        const Track *t = find(u.id);
        if (t == nullptr) continue;
        if (t->phase == Phase::Starting || (t->phase == Phase::Drying && t->own)) return true;
        if (t->phase == Phase::Cooling && t->own && t->approved_until > now) return true;
        if (v.ready && wants(v, u.id, now) && (!u.blocked || (u.power && heat))) return true;
    }
    return false;
}

bool Auto::retry(int unit)
{
    Track *t = const_cast<Track *>(find(unit));
    if (t == nullptr || t->phase != Phase::Stuck) return false;
    t->phase = Phase::Due;
    t->pass = 0;
    return true;
}

bool Auto::judged(int unit, int64_t now) const
{
    const Track *t = find(unit);
    return t == nullptr || t->phase != Phase::Cooling || t->own || now - t->since >= kCoolMaxS;
}

void Auto::drop_approvals()
{
    withdraw();
    // Whether the AMS is still heating is up to its next report; it no longer counts as ours.
    for (Track &t : tracks_) t.own = false;
}

void Auto::restore(const Track (&from)[kMaxUnits])
{
    for (int i = 0; i < kMaxUnits; i++) {
        tracks_[i] = from[i];
        if (tracks_[i].phase > Phase::Stuck || tracks_[i].note > Note::Expired) tracks_[i] = {};
    }
}

Step Auto::step(const View &v, int64_t now)
{
    Step out;
    if (v.window_end == 0) night_off_ = false;
    if (!v.fresh) {
        fresh_since_ = 0;
        if (pause_since_ == 0) pause_since_ = now;
        return out;
    }
    if (fresh_since_ == 0) {
        fresh_since_ = now;
        rested_ = pause_since_ > 0 && now - pause_since_ >= kDampS;
        pause_since_ = 0;
    }
    const bool night = v.night_margin > 0 && !night_off_ && v.window_end - now >= kNightMinS && now - fresh_since_ >= kReportS;
    const auto report = [&](What what, const Unit &u) {
        if (out.events < static_cast<int>(sizeof(out.event) / sizeof(out.event[0]))) out.event[out.events++] = {what, u.id, u.rh};
    };
    const auto enter = [&](Track &t, Phase p) {
        t.phase = p;
        t.since = now;
        t.above_since = 0;
        out.changed = true;
    };
    // An AMS that is no longer reported was disconnected: forget it.
    for (Track &t : tracks_) {
        bool there = t.id < 0;
        for (int i = 0; i < v.count; i++) there = there || v.units[i].id == t.id;
        if (!there) {
            t = {};
            out.changed = true;
        }
    }

    const bool print_over = !v.busy && busy_since_ > 0;
    if (!v.busy) busy_since_ = 0;
    else if (busy_since_ == 0) busy_since_ = now;
    const bool busy_settled = v.busy && now - busy_since_ >= kSettleS;

    bool unsure = false;   // an AMS is just starting or ending: no further start
    uint32_t load = 0;
    for (int i = 0; i < v.count && i < kMaxUnits; i++) {
        const Unit &u = v.units[i];
        Track *tp = u.id >= 0 ? slot(u.id) : nullptr;
        if (tp == nullptr) continue;
        Track &t = *tp;
        const uint32_t bit = 1u << (tp - tracks_);
        const bool watched = u.can_dry && u.goal > 0 && u.rh >= 0;
        // No value at the moment (an AMS reports 0 % right after switching on, or without its power supply).
        // That is not "dry": what was decided on the last value stays until there is a new one.
        const bool blind = u.can_dry && u.goal > 0 && u.rh < 0;
        const int start_at = u.goal + kMargin;

        if (u.left_min > 0) {
            load |= bit;
            if (t.phase != Phase::Drying) {
                // Also ours if the AMS reports it only after kStartS.
                const bool own = t.phase == Phase::Starting || (t.phase == Phase::Queued && (t.tries > 0 || (refused_ & bit) != 0));
                // Withdrawn right after the start, before the AMS reported it: no longer ours, but the temperature
                // before it is known.
                const bool withdrawn = t.phase == Phase::Due && t.own && now - t.since < kStartS;
                t.own = own;
                if (!own && !withdrawn) t.base_temp = Unit::kNoTemp;   // already warm by now
                enter(t, Phase::Drying);
            }
            t.tries = 0;
            refused_ &= ~bit;
            t.off_since = 0;
            t.heat_end = now + u.left_min * 60;
            if (t.own && u.in_use && busy_settled && now >= stop_at_ && v.ready) {
                out.stop = u.id;
                stop_at_ = now + kSettleS;   // again if it is still heating by then
            }
            continue;
        }

        switch (t.phase) {
        case Phase::Drying: {
            if (t.off_since == 0) t.off_since = now;
            if (now - t.off_since < kOffHoldS) {
                load |= bit;
                unsure = true;   // the report flickers when drying ends
                break;
            }
            const bool early = t.off_since < t.heat_end - kEarlyS;
            t.heat_end = t.off_since;
            if (t.own && early && v.busy && (u.in_use || t.off_since - busy_since_ <= kYieldS)) {
                // Made way for a print. Not a complete stage, and nobody withdrew the approval.
            } else if (t.own && early) {
                // Someone stopped it, here, at the printer or for a reason of its own: nothing else starts either.
                withdraw();
                // Before the window began: that evening's drying is over, the night is not affected.
                if (v.window_start > 0 && t.off_since >= v.window_start) night_off_ = true;
                t.note = Note::Stopped;
                report(What::Stopped, u);
            } else if (t.own) {
                t.pass++;
            }
            if (t.off_since - t.since < kBriefS) {
                // Stopped before it got warm: nothing has to cool down. The temperature says so, or, if the one
                // before is unknown, its beginning was seen here and it was far from its end: an AMS that was
                // already drying on connecting may be hot.
                const bool cold = t.base_temp != Unit::kNoTemp
                                      ? u.temp != Unit::kNoTemp && u.temp <= t.base_temp + kCoolDelta
                                      : t.since - fresh_since_ >= kReportS && early;
                if (cold) {
                    enter(t, t.approved_until > now ? Phase::Queued : watched && u.rh >= start_at - kSlack ? Phase::Due : Phase::Idle);
                    break;
                }
            }
            enter(t, Phase::Cooling);
            t.since = t.off_since;
            break;
        }
        case Phase::Cooling: {
            const int64_t cooled = now - t.since;
            const bool near = t.base_temp != Unit::kNoTemp && u.temp != Unit::kNoTemp && u.temp <= t.base_temp + kCoolDelta;
            if (cooled < kCoolMinS || ((!near || blind) && cooled < kCoolMaxS)) break;
            if (!watched || u.rh <= u.goal) {
                if (watched && t.own && t.pass > 0) report(What::Done, u);
                t.pass = 0;
                t.note = Note::None;
                t.approved_until = 0;
                enter(t, Phase::Idle);
            } else if (t.own && t.pass >= kMaxPasses) {
                t.approved_until = 0;
                report(What::Stuck, u);
                enter(t, Phase::Stuck);
            } else {
                if (t.approved_until <= now) t.night = 0;
                enter(t, t.approved_until > now ? Phase::Queued : u.rh >= start_at ? Phase::Due : Phase::Idle);
            }
            break;
        }
        case Phase::Idle:
            if (blind) break;
            if (!watched || u.rh < start_at - kSlack || (t.above_since == 0 && u.rh < start_at)) {
                t.above_since = 0;
            } else if (t.above_since == 0 && !judge_now_) {
                // Damp from the first reports on after a long pause: nobody has just opened a lid.
                t.above_since = rested_ && now - fresh_since_ < kReportS ? now - kDampS + kReportS : now;
                out.changed = true;   // the waiting time survives a restart
            } else if (judge_now_ || now - t.above_since >= kDampS) {
                report(What::Due, u);
                enter(t, Phase::Due);
            }
            break;
        case Phase::Due:
            // A little below the threshold, so that it does not come and go.
            if (blind) break;
            if (!watched || u.rh < start_at - kSlack) {
                t.note = Note::None;
                enter(t, Phase::Idle);
            }
            break;
        case Phase::Queued:
            if (!blind && (!watched || u.rh <= u.goal)) {
                t.approved_until = 0;
                enter(t, Phase::Idle);
            } else if (now >= t.approved_until) {
                t.approved_until = 0;
                if (t.night == 0) t.note = Note::Expired;   // otherwise only the window is over
                t.night = 0;
                enter(t, Phase::Due);
            }
            break;
        case Phase::Starting:
            if (now - t.since < kStartS) {
                unsure = true;
                break;
            }
            if (load_ != 0 || v.busy) {
                refused_ |= bit;   // no failure: tried again under better conditions
                enter(t, Phase::Queued);
            } else if (++t.tries < kMaxTries) {
                t.retry_at = now + kRetryS;
                enter(t, Phase::Queued);
            } else {
                t.approved_until = 0;
                t.tries = 0;
                t.note = Note::StartFailed;
                report(What::StartFailed, u);
                enter(t, Phase::Due);
            }
            break;
        case Phase::Stuck:
            if (!blind && (!watched || u.rh <= u.goal)) {
                t.pass = 0;
                enter(t, Phase::Idle);
            }
            break;
        }

        // By itself within the time window. Not again in the same window if it ended with a problem. What counts for
        // a stopped drying is when it was stopped: the phase begins only after cooling down, hours later.
        const int64_t problem = t.note == Note::Stopped ? t.heat_end : t.since;
        if (night && watched && (t.phase == Phase::Idle || t.phase == Phase::Due) && u.rh >= u.goal + v.night_margin &&
            (t.note == Note::None || problem < v.window_start)) {
            if (now - t.since > kForgetS) t.pass = 0;
            if (t.pass >= kMaxPasses) {
                report(What::Stuck, u);
                enter(t, Phase::Stuck);
            } else {
                t.note = Note::None;
                t.tries = 0;
                t.retry_at = 0;
                t.night = 1;
                t.approved_until = v.window_end;
                enter(t, Phase::Queued);
            }
        }
    }

    judge_now_ = false;

    if ((load_ & ~load) != 0 || print_over || (load == 0 && !v.busy)) refused_ = 0;
    if (load != load_) {
        load_ = load;
        load_since_ = now;
    }

    // One start at a time, and only on the basis of reports that already reflect the last one.
    if (unsure || !v.ready || (load != 0 && now - load_since_ < kSettleS) || (v.busy && !busy_settled)) return out;
    Track *next = nullptr;
    const Unit *unit = nullptr;
    for (int i = 0; i < v.count && i < kMaxUnits; i++) {
        const Unit &u = v.units[i];
        Track *t = const_cast<Track *>(find(u.id));
        if (t == nullptr || t->phase != Phase::Queued || u.blocked || u.dark || v.held(u) || now < t->retry_at) continue;
        if ((refused_ & (1u << (t - tracks_))) != 0 || !in_time(v, *t, now)) continue;
        if (next == nullptr || t->pass < next->pass) next = t, unit = &u;
    }
    if (next != nullptr) {
        next->base_temp = static_cast<int16_t>(unit->temp);
        next->own = true;
        enter(*next, Phase::Starting);
        out.start = next->id;
        out.until = bound(v, *next) ? v.window_end : 0;
    }
    return out;
}

// ------------------------------------------------------------ Course

void History::push(uint8_t v)
{
    data_[head_] = v;
    head_ = (head_ + 1) % kSize;
    if (count_ < kSize) count_++;
}

bool History::add(int64_t now, int rh, bool heating)
{
    const int64_t step = now / kStepS;
    if (step <= last_) {
        if (step + kSize >= last_) return false;
        *this = {};   // the clock was far ahead: start over
    }
    if (count_ > 0) {
        if (step - last_ > kSize) *this = {};
        else for (int64_t s = last_ + 1; s < step; s++) push(kNone);
    }
    push(static_cast<uint8_t>((rh >= 0 && rh <= 100 ? rh : kNone) | (heating ? kHeating : 0)));
    last_ = step;
    return true;
}

int History::rh(int i) const
{
    if (i < 0 || i >= count_) return -1;
    const int v = at(i) & 0x7F;
    return v <= 100 ? v : -1;
}

}  // namespace core::autodry
