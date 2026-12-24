// Does the printer accept commands without a signature? Its own report tells: with
// Developer Mode turned on (or with older firmware) no signature is needed.
// Plain C++, testable on the PC.
//
// Source: public protocol description from the community (greghesp/ha-bambulab, meaning of
// "fun" and "flag3" with example values with and without Developer Mode).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace core::signing {

enum class Need : uint8_t {
    Unknown,    // nothing reported yet: treat like "requires a signature"
    Signed,     // accepts only signed commands
    Open,       // accepts commands without a signature
};
const char *name(Need n);   // "unknown", "signed", "open"

// "fun": hex text of any length. Unknown for nullptr, empty or unreadable text.
Need from_fun(const char *fun);
// "flag3": number, for firmware without "fun".
Need from_flag3(int64_t flag3);

// The printer's errno for a rejected command without a signature.
inline constexpr int kUnsignedRejected = 84033543;

// State of one printer. The fields are not in every report: the last value stays valid.
// feed, rejected and reset only from the printer's MQTT task, need from anywhere.
class Tracker {
public:
    // For each report; nullptr = field missing. true = need() has changed.
    bool feed(const char *fun, const int64_t *flag3);
    // The printer rejected a command without a signature: applies until it reports a value again.
    bool rejected() { return set(Need::Signed); }
    // Reconnected: the printer's setting may have changed in the meantime.
    void reset();
    Need need() const { return need_; }

private:
    bool set(Need n);
    Need fun_ = Need::Unknown;   // once "fun" has been reported, only that counts
    std::atomic<Need> need_{Need::Unknown};
};

// The printer refused a signed command because it does not know the certificate. After it was switched on, its
// trust store is empty, and a certificate sent while it is still starting is lost (measured on the H2C,
// 2026-12-24: connected 17 s after power on, everything signed refused until the next connection).
inline constexpr int kCertUnknown = 84033545;
bool cert_refused(int err, const char *reason);

// The commands sent last, to send one again after the printer got the certificate once more. A refused command
// was not carried out, so nothing happens twice. Not thread-safe.
class Repeat {
public:
    static constexpr int kRounds = 2;
    static constexpr int64_t kWithinS = 15;      // later nobody expects the command any more

    // Commands of the same group replace each other (0 = none): an older one must not come after a newer one.
    enum Group : int { kNone = 0, kJob = 1, kDry = 2, kTray = 0x10000, kProfile = 0x20000 };   // the last two + slot
    struct Item {
        int seq = -1;                // sequence_id, -1 = free
        int group = kNone;
        int rounds = 0;              // how often it was sent again
        bool due = false;
        int64_t first = 0;           // sent for the first time
        std::string text;            // the "print" value
    };

    void sent(int seq, int group, std::string text, int64_t now);
    // Reply with cert_refused. true = will be sent again, the reply does not count.
    bool refused(int seq, int64_t now);
    // The next one to send again, in the order they were sent; afterwards call again() with its new number.
    bool take(Item &out);
    void again(int seq, Item item);
    void clear() { items_ = {}; }

private:
    void put(Item item);
    std::array<Item, 6> items_;      // the oldest first
};

}  // namespace core::signing
