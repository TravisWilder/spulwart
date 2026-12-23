#include "core/staging.hpp"

namespace core::staging {

Tracker::Entry *Tracker::find(uint16_t slot)
{
    for (int i = 0; i < n_; i++) {
        if (e_[i].slot == slot) return &e_[i];
    }
    return nullptr;
}

const Tracker::Entry *Tracker::find(uint16_t slot) const { return const_cast<Tracker *>(this)->find(slot); }

void Tracker::scanned(uint32_t spool, int64_t now)
{
    if (spool == 0) return;
    hand().spool = spool;
    hand().source = Source::Scanned;
    hand().until = now + kWindowUs;
}

void Tracker::forget(uint32_t spool)
{
    if (spool == 0) return;
    if (hand().spool == spool) clear();
    for (int i = 0; i < n_; i++) {
        if (e_[i].spool == spool) e_[i].spool = 0;
    }
}

void Tracker::assigned(uint16_t slot, uint32_t spool)
{
    forget(spool);
    if (Entry *e = find(slot)) e->spool = 0;
}

void Tracker::touch(uint32_t spool, int64_t now)
{
    if (staged(now) && hand().spool == spool) hand().until = now + kWindowUs;
}

void Tracker::reset()
{
    n_ = 0;
    warm_ = false;
}

Info Tracker::info(int64_t now) const
{
    if (staged(now)) return {hand().spool, hand().source, kNoSlot};
    const Entry *last = nullptr;
    for (int i = 0; i < n_; i++) {
        if (e_[i].spool != 0 && (last == nullptr || e_[i].bound_at > last->bound_at)) last = &e_[i];
    }
    if (last != nullptr) return {last->spool, last->source, last->slot};
    return {};
}

bool Tracker::pending(uint16_t slot) const
{
    const Entry *e = find(slot);
    return e != nullptr && e->spool != 0;
}

int Tracker::observe(const Slot *slots, int n, int64_t now, Event out[kMaxEvents])
{
    int events = 0;
    const auto emit = [&](Event::Kind kind, uint32_t spool, uint16_t slot) {
        if (events < kMaxEvents) out[events++] = {kind, spool, slot};
    };
    if (hand().spool != 0 && !staged(now)) clear();

    for (int i = 0; i < n_; i++) e_[i].seen = false;
    Entry *inserted[kMaxSlots];
    const Slot *inserted_obs[kMaxSlots];
    int n_ins = 0;

    for (int i = 0; i < n; i++) {
        const Slot &o = slots[i];
        Entry *e = find(o.slot);
        if (e == nullptr) {   // newly reported: baseline
            if (n_ == kMaxSlots) continue;
            e = &e_[n_++];
            *e = {};
            e->slot = o.slot;
            e->filled = o.filled;
            e->empty_since = now;
        } else if (o.filled && !e->filled) {
            e->filled = true;
            e->removal_open = false;
            if (now - e->empty_since >= kMinEmptyUs && !o.in_use) {
                inserted[n_ins] = e;
                inserted_obs[n_ins++] = &o;
            }
        } else if (!o.filled && e->filled) {
            e->filled = false;
            e->empty_since = now;
            // The extruder may already have switched to another slot in the same report.
            e->removal_open = !o.in_use && !e->in_use;
            if (e->spool != 0) {   // pulled out again: spool goes back to the hand
                if (!staged(now) || hand().source == Source::Removed) {
                    hand().spool = e->spool;
                    hand().source = e->source;
                    hand().until = now + kWindowUs;
                }
                e->spool = 0;
                e->removal_open = false;
            }
        }
        e->seen = true;
        if (e->removal_open && now - e->empty_since >= kRemovedUs) {
            e->removal_open = false;
            const bool scanned_waits = staged(now) && hand().source == Source::Scanned;
            if (o.assigned != 0 && !o.reserved && !scanned_waits) {
                hand().spool = o.assigned;
                hand().source = Source::Removed;
                hand().until = now + kWindowUs;
                emit(Event::Kind::Removed, o.assigned, o.slot);
            }
        }
    }

    // Which of the slots just filled are possible for the spool?
    int fit = 0;
    for (int i = 0; i < n_ins; i++) {
        const Slot &o = *inserted_obs[i];
        const bool reserved = o.assigned != 0 && (o.reserved || inserted[i]->reserved);
        if (staged(now) && o.assigned == hand().spool) {
            clear();   // back in its slot, the assignment still exists
            fit = 0;
            break;
        }
        const bool scanned = staged(now) && hand().source == Source::Scanned;
        if (reserved || (o.assigned != 0 && !scanned)) continue;
        inserted[fit] = inserted[i];
        inserted_obs[fit++] = &o;
    }
    if (fit > 0 && staged(now)) {
        const uint32_t spool = hand().spool;
        const Source source = hand().source;
        clear();
        if (fit == 1) {
            Entry &e = *inserted[0];
            e.spool = spool;
            e.source = source;
            e.assigned_before = inserted_obs[0]->assigned;
            e.bound_at = now;
            e.settled_since = 0;
        } else {
            emit(Event::Kind::Ask, spool, kNoSlot);
        }
    } else if (fit > 0) {
        // Filled shortly after another slot: which one was meant?
        for (int i = 0; i < n_; i++) {
            if (e_[i].spool != 0 && now - e_[i].bound_at <= kTogetherUs) {
                emit(Event::Kind::Ask, e_[i].spool, kNoSlot);
                e_[i].spool = 0;
            }
        }
    }

    // Finished reading and settled?
    for (int i = 0; i < n; i++) {
        const Slot &o = slots[i];
        Entry *e = find(o.slot);
        if (e == nullptr) continue;
        e->reserved = !o.filled && o.reserved;
        e->in_use = o.in_use;
        if (e->spool == 0) continue;
        if (o.reading) {
            e->settled_since = 0;
        } else if (e->settled_since == 0) {
            e->settled_since = now;
        } else if (now - e->settled_since >= kSettleUs) {
            const uint32_t spool = e->spool;
            e->spool = 0;
            // Assigned differently in the meantime: that stands. And an unknown Bambu spool is not
            // the one just removed (its tag would be known).
            if (o.assigned != e->assigned_before && o.assigned != spool) continue;
            if (o.bambu_offer && e->source == Source::Removed) continue;
            emit(Event::Kind::Assign, spool, o.slot);
        }
    }

    // Forget units that the printer no longer reports.
    int k = 0;
    for (int i = 0; i < n_; i++) {
        if (e_[i].seen) e_[k++] = e_[i];
    }
    n_ = k;
    warm_ = true;
    return events;
}

}  // namespace core::staging
