// ZIP directory. For the source see zipdir.hpp.
#include "core/zipdir.hpp"

#include <cstring>

namespace core::zip {
namespace {

constexpr uint32_t kSigEocd = 0x06054b50;
constexpr uint32_t kSigCentral = 0x02014b50;
constexpr uint32_t kSigLocal = 0x04034b50;
constexpr size_t kCentralSize = 46;

uint16_t le16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

bool find_eocd(const uint8_t *tail, size_t n, Eocd &out)
{
    if (n < kEocdSize) return false;
    // Search backwards; the comment must reach exactly to the end of the file.
    for (size_t i = n - kEocdSize + 1; i-- > 0;) {
        const uint8_t *p = tail + i;
        if (le32(p) != kSigEocd) continue;
        const size_t comment = le16(p + 20);
        if (i + kEocdSize + comment != n) continue;
        if (le16(p + 4) != 0 || le16(p + 6) != 0) return false;   // multi-part archives
        out.entries = le16(p + 10);
        out.cd_size = le32(p + 12);
        out.cd_offset = le32(p + 16);
        if (out.entries == 0xFFFF || out.cd_size == 0xFFFFFFFF || out.cd_offset == 0xFFFFFFFF) return false;   // Zip64
        return true;
    }
    return false;
}

bool find_entry(const uint8_t *cd, size_t n, const char *name, Entry &out)
{
    const size_t want = strlen(name);
    size_t pos = 0;
    while (pos + kCentralSize <= n) {
        const uint8_t *p = cd + pos;
        if (le32(p) != kSigCentral) return false;
        const size_t name_len = le16(p + 28);
        const size_t extra_len = le16(p + 30);
        const size_t comment_len = le16(p + 32);
        const size_t total = kCentralSize + name_len + extra_len + comment_len;
        if (total > n - pos) return false;
        if (name_len == want && memcmp(p + kCentralSize, name, want) == 0) {
            out.method = le16(p + 10);
            out.crc = le32(p + 16);
            out.compressed = le32(p + 20);
            out.size = le32(p + 24);
            out.local_offset = le32(p + 42);
            if (out.compressed == 0xFFFFFFFF || out.size == 0xFFFFFFFF || out.local_offset == 0xFFFFFFFF) {
                return false;   // Zip64
            }
            return true;
        }
        pos += total;
    }
    return false;
}

bool sizes_fit(const Entry &e)
{
    if (e.method == 0) return e.size == e.compressed;
    return e.method == 8;
}

size_t local_header_size(const uint8_t *lh, size_t n)
{
    if (n < kLocalHeaderSize || le32(lh) != kSigLocal) return 0;
    return kLocalHeaderSize + le16(lh + 26) + le16(lh + 28);
}

namespace {

// Table built at compile time (lives in flash): one step per byte instead of per bit,
// which matters for G-code (several MB per print).
struct CrcTable {
    uint32_t v[256];
};

constexpr CrcTable make_crc_table()
{
    CrcTable t{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        t.v[i] = c;
    }
    return t;
}

constexpr CrcTable kCrc = make_crc_table();

}  // namespace

uint32_t crc32(const uint8_t *data, size_t n, uint32_t crc)
{
    crc = ~crc;
    for (size_t i = 0; i < n; i++) crc = (crc >> 8) ^ kCrc.v[(crc ^ data[i]) & 0xFFu];
    return ~crc;
}

}  // namespace core::zip
