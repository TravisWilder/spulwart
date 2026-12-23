// Update from the user's own source: fetches the signed manifest (core/update.hpp) over HTTPS, verifies
// it with the stored public key and installs the image on request. Nothing happens by itself:
// it searches and installs only at the press of a button.
#pragma once

#include <cstdint>
#include <string>

namespace updater {

enum class Phase : uint8_t { Idle, Checking, Current, Available, Installing, Done, Failed };
const char *phase_name(Phase p);

struct Status {
    Phase phase = Phase::Idle;
    int percent = 0;
    std::string error;     // error code for Failed
    std::string version, notes;
    uint32_t size = 0;
};
Status status();

std::string source();        // URL of the JSON file, empty = none
std::string key_id();        // short form of the key: first 16 hex digits of its SHA-256
// Checks and saves. key empty: keep the existing one. url empty: delete source and key.
// Error code or nullptr.
const char *set_source(const std::string &url, const std::string &key);

bool check();     // false = already running or no source
bool install();   // only after a check with the result Available

}  // namespace updater
