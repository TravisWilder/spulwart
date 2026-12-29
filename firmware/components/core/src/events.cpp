#include "core/events.hpp"

#include <cstring>

namespace core::events {

const char *kind_name(Kind k)
{
    static const char *const kNames[] = {"boot", "wifi_up", "wifi_down", "printer_up", "printer_down", "job_start", "job_end",
                                         "used", "weigh_needed", "assigned", "unassigned", "command", "weighed", "tag_written",
                                         "tag_erased", "empty", "hms", "login_failed", "settings", "update_ok", "update_failed", "crash",
                                         "wifi_roam", "plug_on", "plug_off", "dry_start", "dry_end",
                                         "dry_due", "dry_done", "dry_stuck", "dry_stopped", "dry_failed", "refill", "weigh_undone", "spools_dried"};
    static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<size_t>(Kind::kCount));
    return k < Kind::kCount ? kNames[static_cast<size_t>(k)] : "?";
}

void Log::add(const Event &e)
{
    if (count_ > 0) {
        Event &last = ring_[(head_ + kMax - 1) % kMax];
        if (last.kind == e.kind && last.spool == e.spool && last.value == e.value && last.slot == e.slot &&
            last.printer == e.printer && last.rh == e.rh && last.temp == e.temp && strcmp(last.text, e.text) == 0 && last.repeat < UINT16_MAX) {
            last.repeat++;
            last.time = e.time;
            last.uptime_s = e.uptime_s;
            return;
        }
    }
    ring_[head_] = e;
    head_ = (head_ + 1) % kMax;
    if (count_ < kMax) count_++;
}

}  // namespace core::events
