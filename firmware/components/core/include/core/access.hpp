// API keys for other programs (scripts, home automation): what may a key do?
// Principle: everything not listed here is blocked for keys. Settings, credentials,
// backup, update, SD card and job control are only available in the browser.
// Source: our own API; header as in RFC 6750 ("Bearer").
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace core::access {

enum class Need : uint8_t { Never, Read, Write };

struct Route {
    const char *path;
    bool post;
    Need need;
};
// The complete list (for tests and the API description).
const Route *routes(size_t &count);

// uri may contain a query ("/api/x?y=1").
Need need_for(std::string_view uri, bool post);
bool allowed(std::string_view uri, bool post, bool key_may_write);

// Key: "swk_" and 32 hex digits (128 random bits).
inline constexpr size_t kTokenLen = 36;
bool valid_token(std::string_view token);
// From "Authorization: Bearer swk_…"; empty = not a valid format.
std::string_view bearer(std::string_view header);

// Name of a key: 1 to 24 bytes, UTF-8, no control characters.
inline constexpr size_t kNameMax = 24;
bool valid_name(std::string_view name);

// Pause after wrong passwords, counted per sender: with one counter for all, anyone on the network could
// keep the owner out with a wrong password a minute. A sender that changes its address is slowed down by
// a short pause for everyone. Times in milliseconds of any clock that only moves forward.
class LoginGuard {
public:
    static constexpr int kSenders = 8;
    static constexpr int kMaxWaitS = 60;                   // per sender: 2, 4, 8 … seconds
    static constexpr int64_t kForgetMs = 15 * 60 * 1000;   // that long without a failure: counted anew
    static constexpr int kAllAfter = 5;                    // failures in a row, whoever sent them, before …
    static constexpr int kAllWaitS = 4;                    // … everyone waits this long after each further one

    // who: a number for the sender's address (the same address, the same number).
    bool blocked(uint32_t who, int64_t now_ms) const;
    void failed(uint32_t who, int64_t now_ms);
    void passed(uint32_t who);

private:
    struct Sender {
        uint32_t who = 0;       // 0 = free
        uint8_t failed = 0;
        int64_t until = 0, last = 0;
    };
    Sender senders_[kSenders];
    int all_failed_ = 0;
    int64_t all_until_ = 0;
};

}  // namespace core::access
