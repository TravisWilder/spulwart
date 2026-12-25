#include "core/night.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <utility>

namespace core::night {

bool Plan::valid() const
{
    constexpr int kDay = 24 * 60;
    return from >= 0 && from < kDay && to >= 0 && to < kDay && from != to && length() >= kMinLength && margin >= kMinMargin &&
           margin <= kMaxMargin && days <= 0x7F && (ask || days != 0 || !on);
}

std::string Plan::text() const
{
    char buf[48];
    snprintf(buf, sizeof(buf), "%d %s %d %d %d %d", on ? 1 : 0, ask ? "ask" : "auto", days, from, to, margin);
    return buf;
}

void Plan::parse(const std::string &text)
{
    Plan p;
    char mode[8] = "";
    int o = 0, d = 0;
    if (sscanf(text.c_str(), "%d %7s %d %d %d %d", &o, mode, &d, &p.from, &p.to, &p.margin) == 6 && d >= 0 && d <= 0x7F) {
        p.on = o == 1;
        p.ask = strcmp(mode, "ask") == 0;
        p.days = static_cast<uint8_t>(d);
        if (p.valid()) {
            *this = p;
            return;
        }
    }
    *this = {};
}

Window window(const Plan &p, int64_t now)
{
    if (!p.on || !p.valid()) return {};
    const time_t t = static_cast<time_t>(now);
    struct tm today;
    localtime_r(&t, &today);
    // Yesterday's window may still be open; after that, the next chosen evening is at most a week away.
    for (int d = -1; d <= 7; d++) {
        const auto at = [&](int day, int minutes) {
            struct tm x = {};
            x.tm_year = today.tm_year;
            x.tm_mon = today.tm_mon;
            x.tm_mday = today.tm_mday + day;
            x.tm_hour = minutes / 60;
            x.tm_min = minutes % 60;
            x.tm_isdst = -1;   // the C library knows whether daylight saving time applies
            const time_t r = mktime(&x);
            return std::pair<int64_t, int>{static_cast<int64_t>(r), (x.tm_wday + 6) % 7};
        };
        const auto [start, weekday] = at(d, p.from);
        const int64_t end = at(p.to > p.from ? d : d + 1, p.to).first;
        if (now >= end) continue;
        if (p.ask || (p.days & (1u << weekday)) != 0) return {start, end};
    }
    return {};
}

// ------------------------------------------------------------ Power

Power::Extra *Power::extra(int id)
{
    Extra *place = nullptr;
    for (Extra &e : extra_) {
        if (e.id == id) return &e;
        if (e.id < 0 && place == nullptr) place = &e;
    }
    if (place != nullptr) {
        *place = {};
        place->id = id;
    }
    return place;
}

Power::Memo Power::memo() const
{
    Memo m;
    m.used = used_;
    m.window = window_;
    m.declined = declined_ ? 1 : 0;
    int n = 0;
    for (const Extra &e : extra_) {
        if (e.id >= 0 && e.declined) m.declined_units[n++] = e.id;
    }
    return m;
}

void Power::restore(const Own &o) { restore(o, Memo{}); }

void Power::restore(const Own &o, const Memo &m)
{
    *this = {};
    own_ = o;
    // Switched on before the restart: if a plug is off now, someone else did that.
    seen_on_ = own_.printer != 0;
    for (const int32_t id : own_.units) {
        if (Extra *e = id >= 0 ? extra(id) : nullptr; e != nullptr) e->seen_on = true;
    }
    used_ = m.used;
    window_ = m.window;
    declined_ = m.declined != 0;
    for (const int32_t id : m.declined_units) {
        if (Extra *e = id >= 0 ? extra(id) : nullptr; e != nullptr) e->declined = true;
    }
}

bool Power::owns(int unit) const
{
    for (const int32_t id : own_.units) {
        if (id == unit) return unit >= 0;
    }
    return false;
}

bool Power::declined(int unit) const
{
    for (const Extra &e : extra_) {
        if (e.id == unit && unit >= 0) return e.declined;
    }
    return false;
}

void Power::set_own(int id, bool on)
{
    for (int32_t &x : own_.units) {
        if (x == id) x = -1;
    }
    for (int32_t &x : own_.units) {
        if (!on || x >= 0) continue;
        x = id;
        return;
    }
}

Step Power::step(const View &v, int64_t now)
{
    Step out;
    const bool open = v.window.open(now);
    const bool worth = open && v.window.end - now >= kStartS;
    // Outside the window, or another window began without a step in between (a restart, a long window).
    const bool begins = open && v.window.end != window_;
    if (open) window_ = v.window.end;
    if (!open || begins) {
        out.changed = declined_ || begins;
        declined_ = false;
        for (Extra &e : extra_) {
            const bool still = e.declined && e.idle_since == 0;
            out.changed = out.changed || still != e.declined;
            e.declined = still;
        }
    }

    // Told to switch off, but still on and not told again since: it was refused (hot nozzle, plug not
    // reachable) and there is work again. Whoever switches it off later did that by hand.
    if (leaving_ && v.printer.known && v.printer.on && now - leave_at_ >= kLeaveS) leaving_ = false;

    // What became of the printer's plug since the last time?
    if (own_.printer != 0) {
        if (v.busy) {
            own_.printer = 0;            // someone is using the printer: it stays on
            out.changed = true;
        } else if (v.printer.known && !v.printer.busy && !v.printer.on && (seen_on_ || leaving_)) {
            declined_ = !leaving_ && open;   // not switched off here
            own_.printer = 0;
            out.changed = true;
        } else if (!v.printer.set) {
            own_.printer = 0;
            out.changed = true;
        }
        seen_on_ = seen_on_ || (v.printer.known && v.printer.on);
    }

    bool work = false, cool = true, damp = false, approved = false, extra_on = false;
    for (int i = 0; i < v.count; i++) {
        const Unit &u = v.units[i];
        work = work || u.wants || u.active || (worth && u.cooling);
        cool = cool && (!u.reported || u.temp <= kCoolC);
        damp = damp || u.damp;
        approved = approved || u.wants;
    }

    // Plugs of the AMS, one change per step.
    for (int i = 0; i < v.count; i++) {
        const Unit &u = v.units[i];
        if (!u.socket.set) {
            if (owns(u.id)) set_own(u.id, false), out.changed = true;
            continue;
        }
        // All AMS on this plug together, when the first of them comes up.
        const int id = u.plug_id();
        bool first = true, start = false, need = false, cold = true;
        for (int k = 0; k < v.count; k++) {
            const Unit &w = v.units[k];
            if (!w.socket.set || w.plug_id() != id) continue;
            first = first && k >= i;
            // After a drying started here the humidity is measured once the AMS has cooled down: it needs its
            // power for that, like the printer. An AMS that is not reported at all may need it to be seen.
            start = start || w.wants || (worth && w.cooling) || (!w.reported && w.damp && v.online && v.automatic && worth);
            need = need || start || w.active;
            cold = cold && (!w.reported || w.temp <= kCoolC);
        }
        Extra *e = first ? extra(id) : nullptr;
        if (e == nullptr) continue;
        const Socket &s = u.socket;
        if (e->leaving && s.known && s.on && now - e->leave_at >= kLeaveS) e->leaving = false;   // refused, see above
        if (owns(id)) {
            if (s.known && !s.busy && !s.on && (e->seen_on || e->leaving)) {
                e->declined = !e->leaving;
                set_own(id, false);
                out.changed = true;
            }
            e->seen_on = e->seen_on || (s.known && s.on);
        }
        if (need) e->idle_since = 0;
        else if (e->idle_since == 0) e->idle_since = now;
        const bool ours = owns(id);
        extra_on = extra_on || (ours && s.known && s.on);
        if (!s.known || s.busy || out.unit >= 0) continue;
        if (start && !s.on && v.online && !e->declined) {
            out.unit = id;
            out.unit_on = out.changed = true;
            e->seen_on = e->leaving = false;
            set_own(id, true);
        } else if (ours && s.on && !need && now - e->idle_since >= kIdleS && cold) {
            out.unit = id;               // again with every step until it is off
            e->leaving = true;
            e->leave_at = now;
        }
    }

    if (work) idle_since_ = 0;
    else if (idle_since_ == 0) idle_since_ = now;
    if (!v.printer.set || !v.printer.known || v.printer.busy) return out;
    const bool by_itself = v.automatic && damp && used_ != v.window.end;
    if (!v.printer.on && worth && !declined_ && (approved || by_itself)) {
        out.printer = 1;
        out.changed = true;
        own_.printer = 1;
        seen_on_ = leaving_ = false;
        used_ = v.window.end;
        on_at_ = now;
        idle_since_ = 0;
    } else if (v.printer.on && own_.printer != 0 && !work && cool && !extra_on && out.unit < 0 && (v.online || !v.load) && now - idle_since_ >= kIdleS &&
               now - on_at_ >= kBootS) {
        out.printer = 0;                 // again with every step until it is off
        leaving_ = true;
        leave_at_ = now;
    }
    return out;
}

}  // namespace core::night
