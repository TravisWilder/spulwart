// Console log kept in memory: a ring of the latest lines, numbered from 0 so that a reader
// can ask for "everything since line n". Takes the output in any pieces, stores complete
// lines and removes colour codes. Plain C++, testable on the PC; the caller locks.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace core::logring {

inline constexpr size_t kMaxLine = 240;   // longer lines are cut

class Ring {
public:
    // The memory stays with the caller (PSRAM on the device); size at least 2 * kMaxLine.
    Ring(char *mem, size_t size) : mem_(mem), size_(size) {}

    void write(const char *text, size_t len);

    uint32_t first() const { return first_; }   // number of the oldest line still kept
    uint32_t next() const { return next_; }     // number the next line will get

    // Appends the lines from `since` on to `out`, each ending with '\n', as long as `out` stays
    // below `max` bytes (always at least one line). Returns the number of the line after the last
    // one copied; lines older than first() are skipped.
    uint32_t read(uint32_t since, std::string &out, size_t max) const;

private:
    void store();          // the pending line is complete
    void drop_oldest();

    char *mem_;
    size_t size_;
    size_t head_ = 0, used_ = 0;   // head_: where the oldest line starts
    uint32_t first_ = 0, next_ = 0;
    char line_[kMaxLine];
    size_t line_len_ = 0;
    uint8_t escape_ = 0;           // 1: after ESC, 2: inside a control sequence
};

}  // namespace core::logring
