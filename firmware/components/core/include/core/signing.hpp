// Does the printer accept commands without a signature? Its own report tells: with
// Developer Mode turned on (or with older firmware) no signature is needed.
// Plain C++, testable on the PC.
//
// Source: public protocol description from the community (greghesp/ha-bambulab, meaning of
// "fun" and "flag3" with example values with and without Developer Mode).
#pragma once

#include <atomic>
#include <cstdint>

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

}  // namespace core::signing
