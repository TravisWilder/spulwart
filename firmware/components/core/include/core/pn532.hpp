// PN532: build frames and check replies. Plain C++, testable on the PC.
//
// Source: NXP PN532 User Manual (UM0701-02), sections 6.2 (frames) and 7
// (commands); NXP NTAG213/215/216 data sheet (GET_VERSION, READ, WRITE);
// ISO/IEC 14443-3 (SAK values).
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::pn532 {

inline constexpr uint8_t kTfiHost = 0xD4;   // host -> PN532
inline constexpr uint8_t kTfiPn = 0xD5;     // PN532 -> host

// Command codes (UM0701 ch. 7)
inline constexpr uint8_t kGetFirmwareVersion = 0x02;
inline constexpr uint8_t kSamConfiguration = 0x14;
inline constexpr uint8_t kRfConfiguration = 0x32;
inline constexpr uint8_t kInDataExchange = 0x40;
inline constexpr uint8_t kInCommunicateThru = 0x42;
inline constexpr uint8_t kInListPassiveTarget = 0x4A;
inline constexpr uint8_t kInRelease = 0x52;

// Commands to NTAG21x, via InDataExchange. Not GET_VERSION: there the PN532 takes 0x60 for the MIFARE
// authentication (UM0701-02, 7.3.8) and the tag never gets it. It goes via InCommunicateThru.
inline constexpr uint8_t kNtagGetVersion = 0x60;
inline constexpr uint8_t kNtagRead = 0x30;    // 4 pages = 16 bytes from page n
inline constexpr uint8_t kNtagWrite = 0xA2;   // 1 page = 4 bytes

// MIFARE Classic: authentication with key A (block, 6-byte key, 4-byte UID).
// Reading uses the same code as for the NTAG, 16 bytes per block.
inline constexpr uint8_t kMifareAuthA = 0x60;

// Acknowledge frame (ACK). Sent by the host, it aborts the running command.
inline constexpr uint8_t kAck[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};

// Normal frame: 00 00 FF LEN LCS D4 <data> DCS 00. data = command code and
// parameters, at most 254 bytes. Returns the length, 0 if the buffer is too small.
size_t build_frame(const uint8_t *data, size_t n, uint8_t *out, size_t cap);

// Finds the ACK frame at the start (leading zero bytes allowed).
bool is_ack(const uint8_t *buf, size_t n);

enum class Parse : uint8_t {
    Ok,
    Incomplete,   // frame longer than the buffer
    Bad,          // wrong checksum, identifier or command code
    ErrorFrame,   // application error frame (00 00 FF 01 FF 7F 81 00)
};

// Checks a reply to the command `cmd` (expects D5, cmd+1). payload then points
// to the data after the response code.
Parse parse_response(const uint8_t *buf, size_t n, uint8_t cmd, const uint8_t **payload, size_t *len);

// Target from InListPassiveTarget, 106 kbit/s type A.
struct TargetA {
    uint8_t tg = 0;
    uint16_t atqa = 0;    // SENS_RES
    uint8_t sak = 0;      // SEL_RES
    uint8_t uid[10] = {};
    uint8_t uid_len = 0;
};

// Reply data of InListPassiveTarget (without D5 4B). false: no target or broken.
bool parse_target_a(const uint8_t *p, size_t n, TargetA &t);

// UID as lowercase hex without separators (as in the inventory).
void uid_hex(const uint8_t *uid, size_t n, char *out, size_t cap);

enum class TagKind : uint8_t {
    Unknown,
    Ntag213,
    Ntag215,
    Ntag216,
    Ntag21x,         // other NTAG21x
    Ultralight,      // SAK 00 without an NTAG version
    MifareClassic1k,
    MifareClassic4k,
    Iso14443_4,
};

// Kind from SAK and (if present) the 8-byte GET_VERSION reply.
TagKind kind_from(uint8_t sak, const uint8_t *version, size_t version_len);
const char *kind_name(TagKind k);
// Usable bytes for NDEF (user memory), 0 = unknown or not writable.
size_t user_bytes(TagKind k);
// Bytes that may be read and written: what the tag claims, but never more than the chip has.
// An unknown chip (user_bytes 0) keeps its claim.
size_t usable_bytes(TagKind k, size_t claimed);

}  // namespace core::pn532
