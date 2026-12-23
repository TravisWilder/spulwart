// Parse the directory listing of an FTP server (LIST, Unix format). Plain C++, testable on the PC.
//   -rw-rw-rw-   1 root  root   1234567 Dec 22 11:20 Name with spaces.gcode.3mf
//   -rw-rw-rw-   1 root  root   1234567 Dec 21  2025 Name.3mf
// Source: usual output of "ls -l"; RFC 959 does not define the format.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace core::ftp {

struct File {
    std::string name;
    uint32_t size = 0;
    int64_t order = 0;   // larger = newer (only for sorting)
};

// Files ending in .3mf, newest first. month: current month 1..12 (0 = unknown), year: current
// year; so in January, "Dec 30 10:00" belongs to the previous year. Unreadable lines are skipped.
std::vector<File> parse_3mf(const char *text, size_t n, int year, int month);

}  // namespace core::ftp
