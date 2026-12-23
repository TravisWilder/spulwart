// OpenPrintTag: open tag format by Prusa Research (CBOR in an NDEF record).
// The spool details are read; nothing is written.
//
// Source: OpenPrintTag Specification (github.com/OpenPrintTag/openprinttag-specification,
// MIT license): nfc_data_format.md (structure), data/*.yaml (field numbers, material types);
// RFC 8949 (CBOR). The format is meant for ISO 15693 tags, which the PN532 cannot read;
// copies on NTAG21x can be read.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/ndef.hpp"

namespace core::openprinttag {

inline constexpr const char *kMimeType = "application/vnd.openprinttag";

// Content of the record -> spool details. false: broken or without material.
bool parse(const uint8_t *payload, size_t n, ndef::TagData &out);

}  // namespace core::openprinttag
