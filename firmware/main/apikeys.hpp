// Access keys for other programs (permissions: core/access.hpp). Only the SHA-256 of a key is
// stored, in the same area as the sign-ins: not in backup and export, gone after a factory
// reset. Call only from the web server (one task, no lock).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "esp_http_server.h"

namespace apikeys {

inline constexpr size_t kMax = 8;

struct Info {
    uint32_t id;
    std::string name;
    bool write;
    int64_t created;     // Unix time, 0 = unknown
    int64_t last_used;   // since the last boot, 0 = not yet
};

void load();
std::vector<Info> list();
// Creates a key and returns it once in plain text; empty = no space or error.
std::string create(const std::string &name, bool write);
bool remove(uint32_t id);

// Does the request carry an "Authorization" header? Then the key alone decides.
bool present(httpd_req_t *req);
enum class Check { Invalid, NotAllowed, Ok };
Check check(httpd_req_t *req);

}  // namespace apikeys
