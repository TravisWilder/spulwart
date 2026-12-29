// History of a spool: what happened to it and when, in a small file of its own. Plain C++, testable on the PC.
//
// A file (Book) holds at most 4 KB, one block of the flash: about a hundred entries, the oldest ones make
// room for new ones. It names the time when its spool was created: numbers can be given out again, and the
// new spool must not inherit the history of the old one.
//
// How damp it was in an AMS comes from the course the automatic drying records anyway (autodry::History):
// one value every half hour for seven days. While an AMS heats and two hours afterwards the humidity reads
// far too low, such values are left out.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include <ArduinoJson.h>

#include "core/autodry.hpp"
#include "core/slot.hpp"
#include "core/spool.hpp"

namespace core::history {

// Stored: never change a number.
enum class Kind : uint8_t {
    None = 0,
    Created = 1,       // left, count; to, place
    TakenOff = 2,      // this one was split off the stock ref; left; to, place
    Split = 3,         // one was split off this stock, it is spool ref now; count: what is still here
    Weighed = 4,       // gross, left; delta: against what was calculated
    WeighUndone = 5,   // left
    Adjusted = 6,      // another empty weight or label weight, or "weighed" without a weight: delta, left
    Printed = 7,       // slot, name; delta, left; layer, layers; marks
    Moved = 8,         // from, from_place -> to, place
    Stored = 9,        // back at its place: to, place
    Loaded = 10,       // slot; from, from_place
    Unloaded = 11,     // slot; minutes inside; rh_min, rh_avg, rh_max
    Stay = 12,         // still in it, once a week: the same. Without minutes: was in it when the recording began
    Dried = 13,        // slot, minutes, temp, rh_before, rh_after; marks
    Emptied = 14,      // used up; left: what it still had by calculation
    Reused = 15,       // left
    Counted = 16,      // count_before -> count
};
const char *kind_name(Kind k);   // for the API, nullptr = unknown

// Printed
inline constexpr uint8_t kFailed = 1, kAmountUnknown = 2, kEstimated = 4, kRanOut = 8, kRefill = 16, kEndUnknown = 64;
// Dried: does not count, too short or too cold; entered by hand (dried: minutes since 1970)
inline constexpr uint8_t kShort = 1, kCold = 2, kByHand = 4;
// Dried, Unloaded, Stay: the beginning or the end was not seen
inline constexpr uint8_t kAtLeast = 32;

inline constexpr int32_t kNoValue = INT32_MIN;

struct Entry {
    Kind kind = Kind::None;
    uint8_t mark = 0;
    int64_t time = 0;              // Unix time, 0 = the clock was not set
    int32_t slot = kNoValue;       // core/slot.hpp
    int32_t delta_dg = kNoValue;   // change of the filament, 0.1 g
    int32_t left_g = kNoValue;
    int32_t gross_g = kNoValue;
    int32_t minutes = kNoValue;
    int32_t temp = kNoValue;
    int32_t rh_before = kNoValue, rh_after = kNoValue;
    int32_t rh_min = kNoValue, rh_avg = kNoValue, rh_max = kNoValue;
    int32_t layer = kNoValue, layers = kNoValue;
    int32_t count = kNoValue, count_before = kNoValue;
    int32_t place = kNoValue, from_place = kNoValue;
    int32_t ref = kNoValue;        // number of another spool
    int32_t dried = kNoValue;
    char name[41] = {};            // of the print, cut
    char from[32] = {}, to[32] = {};

    void set_name(const char *text);   // cut between two characters
    bool in(uint16_t s) const { return slot == s; }
};
void to_json(const Entry &e, JsonObject out);   // only what is set

// What an update changed that is worth an entry; without a print, its caller knows more about it.
// undone: the last weighing was taken back. The time is left to the caller.
void compare(const Spool &before, const Spool &after, bool undone, const std::function<void(const Entry &)> &add);
Entry created(const Spool &s, uint32_t split_off = 0);   // split_off: number of its stock

class Book {
public:
    static constexpr size_t kMax = 4096;
    enum class Change : uint8_t { None, Append, Rewrite };   // Append: only data()[from()…] is new

    // Room for the content of the file; afterwards load() with its size. false = no history yet, or one of
    // another spool: starts anew.
    uint8_t *buffer() { return data_; }
    bool load(size_t size, int64_t created);

    const uint8_t *data() const { return data_; }
    size_t size() const { return size_; }
    size_t from() const { return saved_; }
    Change change() const { return change_; }

    void add(const Entry &e);
    // From the oldest to the newest one. fn returns true if it changed the entry.
    void each(const std::function<bool(Entry &)> &fn);
    // The stay in this slot that is going on: since when, and up to when there are entries. 0 = none.
    struct Inside {
        int64_t since = 0, told = 0;
        bool at_least = false;     // … was in it even before
    };
    Inside inside(uint16_t slot);

private:
    void trim(size_t need);
    size_t size_ = 0, saved_ = 0;
    Change change_ = Change::None;
    uint8_t data_[kMax];
};

inline constexpr int64_t kWeek = 7 * 24 * 3600;
inline constexpr int64_t kStayS = kWeek - 6 * 3600;   // an entry about the stay: before its first values are overwritten

struct Air {
    int min = -1, avg = -1, max = -1;
};
Air air(const autodry::History &h, int64_t from, int64_t to);
int before_drying(const autodry::History &h, int64_t start);   // the last value while it was cold, -1 = unknown
int after_drying(const autodry::History &h, int64_t end);      // the first one once it was cold again

// Completes an entry with the humidity: the stay of a spool that was taken out, a drying. true = changed.
using Course = std::function<const autodry::History *(uint16_t slot)>;   // nullptr = not recorded
bool add_air(Entry &e, Book &book, const Course &course);
// Time for an entry about the stay in this slot? It is complete except for the humidity.
bool stay_due(Book &book, uint16_t slot, int64_t now, Entry &out);

}  // namespace core::history
