// Update over the network: fetches the signed manifest (core/update.hpp) over HTTPS, verifies it with
// the public key and installs the image on request. The source is the releases of the public
// repository with the built-in key (update_default.hpp), or the user's own source with its key.
// Once a day the device looks for a new version by itself (can be switched off) and only announces
// it; it never installs by itself.
#pragma once

#include <cstddef>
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
// Newer version found by the last search; empty = none. Cheap, for the header of the web app and the display.
void available(char *out, size_t cap);

void start();                // after net::start(): the daily search
bool automatic();
void set_automatic(bool on);
bool job_running();          // a print is running: no search by itself, no installation

std::string source();        // the user's own URL of the JSON file, empty = the built-in source
const char *default_source();
std::string key_id();        // short form of the key in use: first 16 hex digits of its SHA-256
// Checks and saves. key empty: keep the existing one. url empty: delete source and key (back to the built-in source).
// Error code or nullptr.
const char *set_source(const std::string &url, const std::string &key);

bool check();     // false = already running
bool install();   // only after a check with the result Available, and not during a print

}  // namespace updater
