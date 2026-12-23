// Improv Wi-Fi over a serial line: a page in the browser enters the network name and the password
// over USB, right after the installation. Only the packets; what happens with them is up to
// main/improv.cpp. Plain C++, testable on the PC.
//
// Source: the open description at https://www.improv-wifi.com/serial/. The checksum is the sum of all
// bytes before it (mod 256), packets start at the beginning of a line.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace core::improv {

enum class Type : uint8_t { State = 1, Error = 2, Command = 3, Result = 4 };
enum class State : uint8_t { Ready = 2, Connecting = 3, Connected = 4 };
enum class Error : uint8_t { None = 0, BadPacket = 1, UnknownCommand = 2, CannotConnect = 3, Unknown = 0xFF };
enum class Command : uint8_t { SetWifi = 1, GetState = 2, GetInfo = 3, Scan = 4 };

// A complete packet, ready to be written in one go. It begins and ends with a line break, so that
// log lines before and after it do no harm.
std::string state_packet(State s);
std::string error_packet(Error e);
// Texts longer than a packet can hold are cut off; without texts an empty result (end of a list).
std::string result_packet(uint8_t command, const std::vector<std::string_view> &texts);

struct Request {
    bool valid = false;          // checksum and lengths are right
    uint8_t command = 0;
    std::string ssid, password;  // only for SetWifi
};

// Takes the bytes from the line one by one. Everything that is not a packet is skipped.
class Reader {
public:
    // true = a command packet has ended; out says whether it is valid.
    bool feed(uint8_t byte, Request &out);

private:
    static constexpr size_t kHead = 9;   // "IMPROV", version, type, length
    uint8_t buf_[kHead + 255 + 1] = {};
    size_t n_ = 0;
    void wipe();                         // the packet may contain a password
};

}  // namespace core::improv
