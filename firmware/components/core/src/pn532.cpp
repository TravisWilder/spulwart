#include "core/pn532.hpp"

#include <cstdio>
#include <cstring>

namespace core::pn532 {

size_t build_frame(const uint8_t *data, size_t n, uint8_t *out, size_t cap)
{
    if (n == 0 || n > 254 || cap < n + 8) {
        return 0;
    }
    const uint8_t len = static_cast<uint8_t>(n + 1);   // including TFI
    size_t i = 0;
    out[i++] = 0x00;
    out[i++] = 0x00;
    out[i++] = 0xFF;
    out[i++] = len;
    out[i++] = static_cast<uint8_t>(0x100 - len);
    out[i++] = kTfiHost;
    uint8_t sum = kTfiHost;
    for (size_t k = 0; k < n; k++) {
        out[i++] = data[k];
        sum = static_cast<uint8_t>(sum + data[k]);
    }
    out[i++] = static_cast<uint8_t>(0x100 - sum);
    out[i++] = 0x00;
    return i;
}

namespace {

// Position after "00 FF" (start code), leading null bytes skipped.
bool find_start(const uint8_t *buf, size_t n, size_t &pos)
{
    for (size_t i = 0; i + 1 < n; i++) {
        if (buf[i] == 0x00 && buf[i + 1] == 0xFF) {
            pos = i + 2;
            return true;
        }
        if (buf[i] != 0x00) {
            return false;
        }
    }
    return false;
}

}  // namespace

bool is_ack(const uint8_t *buf, size_t n)
{
    size_t p = 0;
    return find_start(buf, n, p) && p + 3 <= n && buf[p] == 0x00 && buf[p + 1] == 0xFF && buf[p + 2] == 0x00;
}

Parse parse_response(const uint8_t *buf, size_t n, uint8_t cmd, const uint8_t **payload, size_t *len)
{
    size_t p = 0;
    if (!find_start(buf, n, p)) {
        return Parse::Bad;
    }
    if (p + 2 > n) {
        return Parse::Incomplete;
    }
    const uint8_t l = buf[p];
    const uint8_t lcs = buf[p + 1];
    if (static_cast<uint8_t>(l + lcs) != 0) {
        return Parse::Bad;
    }
    if (l == 0x01 && p + 4 <= n && buf[p + 2] == 0x7F) {
        return static_cast<uint8_t>(buf[p + 2] + buf[p + 3]) == 0 ? Parse::ErrorFrame : Parse::Bad;
    }
    if (l < 2) {
        return Parse::Bad;
    }
    if (p + 2 + l + 1 > n) {
        return Parse::Incomplete;
    }
    const uint8_t *d = buf + p + 2;
    uint8_t sum = 0;
    for (size_t k = 0; k < l; k++) {
        sum = static_cast<uint8_t>(sum + d[k]);
    }
    if (static_cast<uint8_t>(sum + d[l]) != 0) {
        return Parse::Bad;
    }
    if (d[0] != kTfiPn || d[1] != static_cast<uint8_t>(cmd + 1)) {
        return Parse::Bad;
    }
    *payload = d + 2;
    *len = l - 2;
    return Parse::Ok;
}

bool parse_target_a(const uint8_t *p, size_t n, TargetA &t)
{
    // NbTg Tg SENS_RES(2) SEL_RES NFCIDLength NFCID1 [ATS]
    if (n < 6 || p[0] < 1) {
        return false;
    }
    const uint8_t uid_len = p[5];
    if ((uid_len != 4 && uid_len != 7 && uid_len != 10) || n < 6u + uid_len) {
        return false;
    }
    t.tg = p[1];
    t.atqa = static_cast<uint16_t>((p[2] << 8) | p[3]);
    t.sak = p[4];
    t.uid_len = uid_len;
    memcpy(t.uid, p + 6, uid_len);
    return true;
}

void uid_hex(const uint8_t *uid, size_t n, char *out, size_t cap)
{
    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    static const char kHex[] = "0123456789abcdef";
    size_t o = 0;
    for (size_t i = 0; i < n && o + 2 < cap; i++) {
        out[o++] = kHex[uid[i] >> 4];
        out[o++] = kHex[uid[i] & 0x0F];
    }
    out[o] = '\0';
}

TagKind kind_from(uint8_t sak, const uint8_t *version, size_t version_len)
{
    switch (sak & 0x7F) {
        case 0x08:
        case 0x09:
            return TagKind::MifareClassic1k;
        case 0x18:
            return TagKind::MifareClassic4k;
        case 0x20:
            return TagKind::Iso14443_4;
        case 0x00:
            break;
        default:
            return TagKind::Unknown;
    }
    // GET_VERSION: header 00, vendor 04 (NXP), type 04 (NTAG), ..., size in byte 6
    if (version != nullptr && version_len >= 8 && version[1] == 0x04 && version[2] == 0x04) {
        switch (version[6]) {
            case 0x0F: return TagKind::Ntag213;
            case 0x11: return TagKind::Ntag215;
            case 0x13: return TagKind::Ntag216;
            default: return TagKind::Ntag21x;
        }
    }
    return TagKind::Ultralight;
}

const char *kind_name(TagKind k)
{
    switch (k) {
        case TagKind::Ntag213: return "NTAG213";
        case TagKind::Ntag215: return "NTAG215";
        case TagKind::Ntag216: return "NTAG216";
        case TagKind::Ntag21x: return "NTAG21x";
        case TagKind::Ultralight: return "Ultralight";
        case TagKind::MifareClassic1k: return "MIFARE Classic 1K";
        case TagKind::MifareClassic4k: return "MIFARE Classic 4K";
        case TagKind::Iso14443_4: return "ISO 14443-4";
        case TagKind::Unknown: break;
    }
    return "unknown";
}

size_t user_bytes(TagKind k)
{
    switch (k) {
        case TagKind::Ntag213: return 144;
        case TagKind::Ntag215: return 504;
        case TagKind::Ntag216: return 888;
        default: return 0;
    }
}

size_t usable_bytes(TagKind k, size_t claimed)
{
    const size_t real = user_bytes(k);
    return real > 0 && claimed > real ? real : claimed;
}

}  // namespace core::pn532
