// Inserting and removing spools without tapping: remembers the spool the user is currently
// holding (just scanned or just taken out of the AMS) and uses the printer's slot occupancy
// reports to detect which slot it goes into. Plain C++, testable on a PC;
// times in microseconds.
//
// Rules:
// - The first report after connecting is the baseline, not an insertion.
// - A spool is assigned only once the AMS has finished reading it and it has been in place for
//   kSettleUs. If someone else has assigned the slot by then (Bambu tag, user), that stands.
// - An empty slot to which the user has already assigned a spool keeps it.
// - Only the tag scanned last counts: an unknown one takes the spool before it out of the hand.
// - Scanned beats removed: a removed spool never displaces a scanned one, and only a
//   scanned one replaces the assignment that is still left from the previous spool.
// - Two slots filled at the same time: ask instead of guessing.
// - Slots that are currently being printed from trigger nothing (spool ran empty).
#pragma once

#include <cstdint>

namespace core::staging {

inline constexpr int kMaxSlots = 40;
inline constexpr uint16_t kNoSlot = 0xFFFF;
inline constexpr int64_t kWindowUs = 120LL * 1000000;    // how long a spool waits for its slot
inline constexpr int64_t kSettleUs = 5LL * 1000000;
inline constexpr int64_t kRemovedUs = 3LL * 1000000;     // empty for this long = removed
inline constexpr int64_t kMinEmptyUs = 2LL * 1000000;    // empty for less = glitch, not an insertion
inline constexpr int64_t kTogetherUs = 3LL * 1000000;    // second slot within this time = simultaneous

enum class Source : uint8_t { None, Scanned, Removed };

// State of a slot according to report and assignment.
struct Slot {
    uint16_t slot = kNoSlot;
    bool filled = false;
    bool reading = false;       // AMS is currently reading the tag
    bool in_use = false;        // job is running and the filament is loaded in an extruder
    bool reserved = false;      // user assigned a spool to the empty slot, spool still missing
    bool bambu_offer = false;   // Bambu spool that is not in the inventory
    uint32_t assigned = 0;      // assigned spool, 0 = none
};

struct Event {
    enum class Kind : uint8_t {
        Assign,    // spool is in this slot: assign it
        Removed,   // spool was taken out of this slot
        Ask        // several slots are possible
    };
    Kind kind = Kind::Assign;
    uint32_t spool = 0;
    uint16_t slot = kNoSlot;
};
inline constexpr int kMaxEvents = 8;

struct Info {
    uint32_t spool = 0;   // 0 = none
    Source source = Source::None;
    uint16_t slot = kNoSlot;   // already in this slot, about to be assigned
};

// What the user is holding. With several printers there is one tracker per printer
// (each reports its own slots), but only one hand.
struct Hand {
    uint32_t spool = 0;
    Source source = Source::None;
    int64_t until = 0;
};

class Tracker {
public:
    // Share the hand with other trackers (nullptr = own hand). Call before first use.
    void share(Hand *hand) { shared_ = hand; }
    void scanned(uint32_t spool, int64_t now);
    // A tag was scanned that belongs to no spool in use: whatever was scanned before is no longer in the
    // hand. A spool that is already in a slot is still assigned.
    void put_down() { clear(); }
    // Stored or discarded: no longer assign it.
    void forget(uint32_t spool);
    // Someone has assigned the slot (spool 0 = cleared): done.
    void assigned(uint16_t slot, uint32_t spool);
    // The spool is still in use (weighed): restart the timeout.
    void touch(uint32_t spool, int64_t now);
    // Connection lost: the next report is the baseline again.
    void reset();
    // One report with all slots (except the external ones). Returns the number of events.
    int observe(const Slot *slots, int n, int64_t now, Event out[kMaxEvents]);

    Info info(int64_t now) const;
    bool pending(uint16_t slot) const;   // waiting for the read to finish
    bool warm() const { return warm_; }  // baseline known

private:
    struct Entry {
        uint16_t slot = kNoSlot;
        bool filled = false;
        bool seen = false;
        bool reserved = false;
        bool in_use = false;
        bool removal_open = false;    // emptied, not yet reported
        int64_t empty_since = 0;
        // Spool that was just inserted here
        uint32_t spool = 0;
        Source source = Source::None;
        uint32_t assigned_before = 0;
        int64_t bound_at = 0;
        int64_t settled_since = 0;    // in place and not being read since, 0 = not yet
    };
    Entry *find(uint16_t slot);
    const Entry *find(uint16_t slot) const;
    Hand &hand() { return shared_ != nullptr ? *shared_ : own_; }
    const Hand &hand() const { return shared_ != nullptr ? *shared_ : own_; }
    bool staged(int64_t now) const { return hand().spool != 0 && now < hand().until; }
    void clear() { hand() = {}; }

    Entry e_[kMaxSlots];
    int n_ = 0;
    bool warm_ = false;
    Hand own_;
    Hand *shared_ = nullptr;
};

}  // namespace core::staging
