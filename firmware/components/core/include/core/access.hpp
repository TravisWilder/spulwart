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

}  // namespace core::access
