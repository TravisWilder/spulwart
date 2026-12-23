#include "core/bambu_rfid.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace core::bambu_rfid {
namespace {

constexpr size_t kHash = 32;
constexpr size_t kMaxInfo = 80;

int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    const char l = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
}

const uint8_t *block(const Blocks &b, uint8_t n)
{
    for (size_t i = 0; i < kBlockCount; i++) {
        if (kBlocks[i] == n) return b.data[i];
    }
    return b.data[0];
}

// Text from n bytes, ends at the first null byte; printable ASCII only.
void text(char *out, size_t cap, const uint8_t *p, size_t n)
{
    size_t k = 0;
    for (size_t i = 0; i < n && p[i] != 0 && k + 1 < cap; i++) {
        if (p[i] < 0x20 || p[i] > 0x7E) {
            k = 0;
            break;
        }
        out[k++] = static_cast<char>(p[i]);
    }
    while (k > 0 && out[k - 1] == ' ') k--;
    out[k] = '\0';
}

uint16_t le16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

int16_t celsius(uint16_t v) { return v > 0 && v <= 500 ? static_cast<int16_t>(v) : 0; }

}  // namespace

bool hkdf(Hmac hmac, const uint8_t *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len, const uint8_t *info,
          size_t info_len, uint8_t *out, size_t len)
{
    if (info_len > kMaxInfo || len > 255 * kHash) return false;
    uint8_t prk[kHash], t[kHash], msg[kHash + kMaxInfo + 1];
    if (!hmac(salt, salt_len, ikm, ikm_len, prk)) return false;
    size_t t_len = 0;
    uint8_t counter = 1;
    for (size_t off = 0; off < len; off += kHash, counter++) {
        memcpy(msg, t, t_len);
        memcpy(msg + t_len, info, info_len);
        msg[t_len + info_len] = counter;
        if (!hmac(prk, kHash, msg, t_len + info_len + 1, t)) return false;
        t_len = kHash;
        memcpy(out + off, t, len - off < kHash ? len - off : kHash);
    }
    return true;
}

bool parse_base_key(const char *s, uint8_t out[kBaseKeyLen])
{
    size_t digits = 0;
    uint8_t key[kBaseKeyLen] = {};
    while (*s != '\0') {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            s += 2;
            continue;
        }
        const int h = hex(*s);
        if (h >= 0) {
            if (digits == kBaseKeyLen * 2) return false;
            key[digits / 2] = static_cast<uint8_t>(key[digits / 2] << 4 | h);
            digits++;
        } else if (strchr(" \t\r\n,:;-", *s) == nullptr) {
            return false;
        }
        s++;
    }
    if (digits != kBaseKeyLen * 2) return false;
    memcpy(out, key, kBaseKeyLen);
    return true;
}

bool derive_keys(Hmac hmac, const uint8_t base[kBaseKeyLen], const uint8_t *uid, size_t uid_len, uint8_t keys[kSectors][6])
{
    static const uint8_t kInfo[] = {'R', 'F', 'I', 'D', '-', 'A', 0};   // including the null byte
    return hkdf(hmac, base, kBaseKeyLen, uid, uid_len, kInfo, sizeof(kInfo), &keys[0][0], kSectors * 6);
}

bool parse(const Blocks &b, bambu::TrayTag &t)
{
    t = {};
    const uint8_t *id = block(b, 9);
    bool any = false;
    for (int i = 0; i < 16; i++) {
        any |= id[i] != 0;
        snprintf(t.uuid + 2 * i, 3, "%02X", id[i]);
    }
    text(t.material, sizeof(t.material), block(b, 2), 16);
    if (!any || t.material[0] == '\0') {
        t = {};
        return false;
    }
    char series[17];   // block 4 can be filled completely, without a null byte
    text(series, sizeof(series), block(b, 4), 16);
    memcpy(t.sub_brand, series, sizeof(series));
    text(t.id_name, sizeof(t.id_name), block(b, 1), 8);
    text(t.info_idx, sizeof(t.info_idx), block(b, 1) + 8, 8);

    const uint8_t *c = block(b, 5);
    const auto rgb = [](uint8_t r, uint8_t g, uint8_t bl) { return static_cast<uint32_t>(r << 16 | g << 8 | bl); };
    t.colors[0] = rgb(c[0], c[1], c[2]);
    t.color_count = 1;
    const uint16_t weight = le16(c + 4);
    t.weight_g = weight > 0 && weight <= kMaxWeightG ? weight : kUnknown;
    const uint8_t *extra = block(b, 16);
    if (le16(extra) == 2 && le16(extra + 2) >= 2) {   // second color, bytes reversed (ABGR)
        t.colors[1] = rgb(extra[7], extra[6], extra[5]);
        t.color_count = 2;
    }
    const uint8_t *temp = block(b, 6);
    t.temp_max = celsius(le16(temp + 8));
    t.temp_min = celsius(le16(temp + 10));
    return true;
}

}  // namespace core::bambu_rfid
