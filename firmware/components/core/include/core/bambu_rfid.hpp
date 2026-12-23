// Read the RFID tags of Bambu spools (MIFARE Classic 1K): derive the sector keys and
// interpret the blocks read. Plain C++, testable on the PC.
//
// Sources: Bambu-Research-Group, RFID-Tag-Guide (block layout in BambuLabRfid.md;
// the A keys of the 16 sectors are derived from the tag UID with HKDF-SHA256);
// RFC 5869 (HKDF). The base key needed for this is not part of Spulwart: the
// user enters it. Read-only.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/bambu.hpp"

namespace core::bambu_rfid {

inline constexpr size_t kBaseKeyLen = 16;
inline constexpr int kSectors = 16;

// The platform's HMAC-SHA256 (PSA on the device, a small implementation of our own in the test).
using Hmac = bool (*)(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t len, uint8_t out[32]);

// HKDF-SHA256 (RFC 5869), at most 255 * 32 bytes; info at most 80 bytes.
bool hkdf(Hmac hmac, const uint8_t *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len, const uint8_t *info,
          size_t info_len, uint8_t *out, size_t len);

// Base key from the user's input: 16 bytes in hex, with or without "0x",
// spaces, commas, colons.
bool parse_base_key(const char *text, uint8_t out[kBaseKeyLen]);

// A keys of all sectors for one tag.
bool derive_keys(Hmac hmac, const uint8_t base[kBaseKeyLen], const uint8_t *uid, size_t uid_len, uint8_t keys[kSectors][6]);

// Only the blocks with information about the spool are read.
inline constexpr uint8_t kBlocks[] = {1, 2, 4, 5, 6, 9, 16};
inline constexpr size_t kBlockCount = sizeof(kBlocks);
struct Blocks {
    uint8_t data[kBlockCount][16] = {};   // in the order of kBlocks
};
// false: no valid content (no spool identifier or no material).
bool parse(const Blocks &b, bambu::TrayTag &out);

}  // namespace core::bambu_rfid
