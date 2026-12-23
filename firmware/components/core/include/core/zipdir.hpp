// Read a ZIP directory without loading the whole file: fetch the end of the file,
// fetch the central directory, find the entry, then fetch only its data.
// Plain C++, testable on a PC. Zip64 is not supported (print files are
// far below 4 GB).
//
// Source: PKWARE APPNOTE.TXT 6.3 (sections 4.3.7 local file header, 4.3.12
// central directory entry, 4.3.16 end of central directory).
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::zip {

inline constexpr size_t kEocdSize = 22;
inline constexpr size_t kLocalHeaderSize = 30;
inline constexpr size_t kMaxTail = kEocdSize + 0xFFFF;   // with the longest possible comment

struct Eocd {
    uint32_t cd_offset = 0;
    uint32_t cd_size = 0;
    uint16_t entries = 0;
};
// Finds the end of central directory record in the last n bytes of the file.
bool find_eocd(const uint8_t *tail, size_t n, Eocd &out);

struct Entry {
    uint16_t method = 0;          // 0 = stored, 8 = deflate
    uint32_t crc = 0;
    uint32_t compressed = 0;
    uint32_t size = 0;
    uint32_t local_offset = 0;
};
// Finds `name` (exact match, case-sensitive) in the central directory.
bool find_entry(const uint8_t *cd, size_t n, const char *name, Entry &out);

// Whether the two sizes fit the method: a stored entry is as long as its data.
// Check before copying `size` bytes out of a buffer that holds `compressed` bytes.
bool sizes_fit(const Entry &e);

// Length of the local header including name and extra field; 0 = not a local header.
size_t local_header_size(const uint8_t *lh, size_t n);

// CRC-32 (ZIP, polynomial EDB88320).
uint32_t crc32(const uint8_t *data, size_t n, uint32_t crc = 0);

}  // namespace core::zip
