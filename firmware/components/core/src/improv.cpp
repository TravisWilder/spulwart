#include "core/improv.hpp"

#include <algorithm>
#include <cstring>

namespace core::improv {
namespace {

constexpr char kMagic[] = "IMPROV";
constexpr size_t kMagicLen = 6;
constexpr uint8_t kVersion = 1;
constexpr size_t kMaxData = 255;

std::string packet(Type type, std::string_view data)
{
    std::string p(kMagic, kMagicLen);
    p += static_cast<char>(kVersion);
    p += static_cast<char>(type);
    p += static_cast<char>(data.size());
    p += data;
    uint8_t sum = 0;
    for (const char c : p) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(c));
    p += static_cast<char>(sum);
    return "\n" + p + "\n";
}

}  // namespace

std::string state_packet(State s)
{
    const char c = static_cast<char>(s);
    return packet(Type::State, {&c, 1});
}

std::string error_packet(Error e)
{
    const char c = static_cast<char>(e);
    return packet(Type::Error, {&c, 1});
}

std::string result_packet(uint8_t command, const std::vector<std::string_view> &texts)
{
    std::string list;
    for (std::string_view t : texts) {
        const size_t room = kMaxData - 2 - list.size();
        if (room < 1) break;
        size_t n = std::min(t.size(), room - 1);
        while (n > 0 && n < t.size() && (static_cast<uint8_t>(t[n]) & 0xC0) == 0x80) n--;   // not in the middle of a character
        list += static_cast<char>(n);
        list += t.substr(0, n);
    }
    std::string data;
    data += static_cast<char>(command);
    data += static_cast<char>(list.size());
    data += list;
    return packet(Type::Result, data);
}

void Reader::wipe()
{
    memset(buf_, 0, sizeof(buf_));
    n_ = 0;
}

bool Reader::feed(uint8_t byte, Request &out)
{
    // Outside of a packet: wait for the beginning. No part of it repeats inside it ("I" only at the start).
    if (n_ < kMagicLen) {
        if (byte != static_cast<uint8_t>(kMagic[n_])) n_ = 0;
        if (byte == static_cast<uint8_t>(kMagic[n_])) buf_[n_++] = byte;
        return false;
    }
    buf_[n_++] = byte;
    if (n_ == 7 && byte != kVersion) wipe();
    if (n_ < kHead || n_ < kHead + buf_[8] + 1u) return false;

    const uint8_t type = buf_[7], len = buf_[8];
    const uint8_t *d = buf_ + kHead;
    uint8_t sum = 0;
    for (size_t i = 0; i < kHead + len; i++) sum = static_cast<uint8_t>(sum + buf_[i]);
    out = {};
    const bool command = type == static_cast<uint8_t>(Type::Command);
    if (command && sum == d[len] && len >= 2 && d[1] == len - 2) {
        out.valid = true;
        out.command = d[0];
        if (d[0] == static_cast<uint8_t>(Command::SetWifi)) {
            const uint8_t *a = d + 2;
            const size_t room = d[1];
            const size_t n = room > 0 ? a[0] : 0;
            const size_t m = room > n + 1 ? a[n + 1] : 0;
            out.valid = n >= 1 && n <= 32 && m <= 64 && room == n + m + 2;
            if (out.valid) {
                out.ssid.assign(reinterpret_cast<const char *>(a + 1), n);
                out.password.assign(reinterpret_cast<const char *>(a + n + 2), m);
            }
        }
    }
    wipe();
    return command;
}

}  // namespace core::improv
