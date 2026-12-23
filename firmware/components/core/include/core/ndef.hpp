// NDEF on NFC Forum Type 2 tags (NTAG21x, Ultralight): parse the memory,
// interpret the content and build a message for a spool. Plain C++, testable
// on the PC.
//
// Sources: NFC Forum "NFC Data Exchange Format (NDEF)" 1.0 (record header),
// "URI Record Type Definition" 1.0 (prefix table), "Type 2 Tag Operation"
// 1.1 (capability container on page 3, TLV blocks from page 4), NXP
// NTAG213/215/216 data sheet (memory layout, lock bytes), OpenSpool format
// (openspool.io/rfid.html: one "application/json" record with protocol,
// version, type, color_hex, brand, min_temp, max_temp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/spool.hpp"

namespace core::ndef {

inline constexpr uint8_t kTnfWellKnown = 0x01;
inline constexpr uint8_t kTnfMime = 0x02;

inline constexpr size_t kFirstPage = 4;     // first data page of a Type 2 tag
inline constexpr size_t kMaxArea = 888;     // NTAG216, largest supported tag

// Capability container (page 3).
struct Cc {
    bool ndef = false;          // magic E1
    size_t data_bytes = 0;      // size of the data area (byte 2 × 8)
    bool writable = false;      // write access according to the CC (byte 3, lower nibble 0)
};
Cc parse_cc(const uint8_t page3[4]);

enum class Tlv : uint8_t {
    Found,        // NDEF TLV completely in the buffer
    Empty,        // NDEF TLV with length 0, or terminator before any NDEF TLV
    Incomplete,   // read more bytes (need says how far)
    Bad,          // broken structure
};
// Finds the first NDEF TLV in the data area (from page 4). need: number of bytes from
// the start of the area that are needed for a decision (for Incomplete).
Tlv find_message(const uint8_t *area, size_t n, size_t *off, size_t *len, size_t *need);

struct Record {
    uint8_t tnf = 0;
    const uint8_t *type = nullptr;
    size_t type_len = 0;
    const uint8_t *payload = nullptr;
    size_t payload_len = 0;
};
// Splits a message into records (without chunks). Returns the number of records, -1 = broken.
int parse_message(const uint8_t *msg, size_t n, Record *out, size_t cap);

// Payload of a URI record -> full address.
bool decode_uri(const uint8_t *payload, size_t n, std::string &out);

// What is on a tag, in fixed-size fields (for the device state).
enum class Format : uint8_t {
    Unread,     // not read (not a Type 2 tag, or read error)
    Blank,      // no NDEF data
    Spulwart,   // written by Spulwart (spool number known)
    OpenSpool,  // OpenSpool data
    Url,        // only an address
    Other,      // NDEF, but none of these
    OpenPrintTag,   // OpenPrintTag data (core/openprinttag.hpp)
    Bambu,      // tag of a Bambu spool (core/bambu_rfid.hpp)
    NoKey,      // MIFARE Classic, no base key stored
    Locked,     // MIFARE Classic, not readable with the base key
};
const char *format_name(Format f);

struct TagData {
    Format format = Format::Unread;
    uint32_t spool_id = 0;      // Spulwart: number in the inventory
    char material[16] = {};
    char subtype[24] = {};
    char brand[32] = {};
    uint32_t colors[kMaxColors] = {};
    uint8_t color_count = 0;
    int16_t nozzle_min_c = 0;
    int16_t nozzle_max_c = 0;
    uint16_t td_e2 = 0;
    int32_t weight_g = kUnknown;   // filament on the full spool
    int32_t empty_g = kUnknown;
    int32_t used_dg = 0;           // already used according to the tag
    char uuid[33] = {};         // Bambu: identifier of the spool (tray_uuid)
    char profile_id[12] = {};   // Bambu: filament profile
    char url[96] = {};          // first address, without the part after '#'
};

// New spool with the details from the tag; without tag UID and without Bambu identifier.
Spool spool_from(const TagData &d);
// A spool's details as tag content (for tags without NDEF, e.g. Bambu).
void fill(TagData &d, const Spool &s);
// Where the content of a tag differs from the spool, as a bit set. What the tag does not say is no difference.
enum Diff : uint8_t { kDiffMaterial = 1, kDiffType = 2, kDiffBrand = 4, kDiffColor = 8, kDiffTemp = 16, kDiffWeight = 32 };
uint8_t differences(const TagData &d, const Spool &s);

// Interprets an NDEF message. JSON is read with `alloc` (nullptr = default).
void interpret(const uint8_t *msg, size_t n, TagData &out, ArduinoJson::Allocator *alloc = nullptr);

// Address that opens a spool in the browser: http://<host>.local/#spool=<id>
std::string spool_url(const char *host, uint32_t id);
// Spool number from such an address (fragment "spool=<n>"), 0 = none.
uint32_t spool_id_from_url(const char *url);

// OpenSpool JSON for a spool, with "spulwart_id".
std::string openspool_json(const Spool &s, ArduinoJson::Allocator *alloc = nullptr);

// Content of the data area for a spool: NDEF TLV with a URI record and, if there
// is room, an OpenSpool record; then a terminator, padded to whole
// pages. capacity = size of the data area according to the CC. Returns the length,
// 0 = not even the address fits. with_data says whether the data is included.
size_t build_spool_area(const Spool &s, const char *host, size_t capacity, uint8_t *out, size_t cap,
                        bool *with_data, ArduinoJson::Allocator *alloc = nullptr);

// Address that opens a storage location in the browser: http://<host>.local/#location=<name>
// (name in UTF-8, everything except letters and digits as %XX).
std::string location_url(const char *host, const char *name);
// Data area of a location tag: only this address. Return value as for build_spool_area.
size_t build_location_area(const char *name, const char *host, size_t capacity, uint8_t *out, size_t cap);

}  // namespace core::ndef
