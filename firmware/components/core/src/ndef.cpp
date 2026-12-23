// NDEF on Type 2 tags. For sources see ndef.hpp.
#include "core/ndef.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#include <ArduinoJson.h>

#include "core/openprinttag.hpp"

namespace core::ndef {
namespace {

// URI Record Type Definition, table 3 (identifiers 0x00 to 0x23).
const char *const kUriPrefix[] = {
    "", "http://www.", "https://www.", "http://", "https://", "tel:", "mailto:",
    "ftp://anonymous:anonymous@", "ftp://ftp.", "ftps://", "sftp://", "smb://", "nfs://",
    "ftp://", "dav://", "news:", "telnet://", "imap:", "rtsp://", "urn:", "pop:", "sip:",
    "sips:", "tftp:", "btspp://", "btl2cap://", "btgoep://", "tcpobex://", "irdaobex://",
    "file://", "urn:epc:id:", "urn:epc:tag:", "urn:epc:pat:", "urn:epc:raw:", "urn:epc:",
    "urn:nfc:",
};
constexpr size_t kPrefixCount = sizeof(kUriPrefix) / sizeof(kUriPrefix[0]);

constexpr char kJsonType[] = "application/json";
constexpr size_t kJsonTypeLen = sizeof(kJsonType) - 1;

constexpr uint8_t kMb = 0x80, kMe = 0x40, kCf = 0x20, kSr = 0x10, kIl = 0x08;
ArduinoJson::Allocator *or_default(ArduinoJson::Allocator *a)
{
    return a != nullptr ? a : ArduinoJson::detail::DefaultAllocator::instance();
}

constexpr uint8_t kTlvNull = 0x00, kTlvNdef = 0x03, kTlvTerminator = 0xFE;

// Copies at most cap-1 bytes without cutting a UTF-8 character in half.
void copy_text(char *dst, size_t cap, const char *src, size_t n)
{
    if (cap == 0) return;
    if (n > cap - 1) {
        n = cap - 1;
        while (n > 0 && (static_cast<uint8_t>(src[n]) & 0xC0) == 0x80) n--;
    }
    for (size_t i = 0; i < n; i++) {
        const auto c = static_cast<uint8_t>(src[i]);
        dst[i] = c < 0x20 ? '?' : static_cast<char>(c);
    }
    dst[n] = '\0';
}

void copy_text(char *dst, size_t cap, const char *src)
{
    copy_text(dst, cap, src, src ? strlen(src) : 0);
}

int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// "RRGGBB", "#RRGGBB" or "RRGGBBAA" -> 0xRRGGBB.
bool parse_hex_color(const char *s, uint32_t &rgb)
{
    if (s == nullptr) return false;
    if (*s == '#') s++;
    const size_t n = strlen(s);
    if (n != 6 && n != 8) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        const int h = hex_value(s[i]);
        if (h < 0) return false;
        if (i < 6) v = (v << 4) | static_cast<uint32_t>(h);
    }
    rgb = v;
    return true;
}

// Number as JSON number or as text (OpenSpool writes temperatures as text).
long json_number(JsonVariantConst v)
{
    if (v.is<long>()) return v.as<long>();
    if (v.is<const char *>()) return strtol(v.as<const char *>(), nullptr, 10);
    return 0;
}

int16_t temperature(JsonVariantConst v)
{
    const long t = json_number(v);
    return t > 0 && t <= 500 ? static_cast<int16_t>(t) : 0;
}

void read_json(const Record &r, TagData &out, bool &openspool, ArduinoJson::Allocator *alloc)
{
    JsonDocument doc(or_default(alloc));
    if (deserializeJson(doc, reinterpret_cast<const char *>(r.payload), r.payload_len) != DeserializationError::Ok) {
        return;
    }
    if (!doc.is<JsonObjectConst>()) return;
    const char *protocol = doc["protocol"] | "";
    if (strcasecmp(protocol, "openspool") != 0) return;
    openspool = true;
    copy_text(out.material, sizeof(out.material), doc["type"] | "");
    copy_text(out.subtype, sizeof(out.subtype), doc["subtype"] | "");
    copy_text(out.brand, sizeof(out.brand), doc["brand"] | "");
    out.color_count = parse_hex_color(doc["color_hex"] | static_cast<const char *>(nullptr), out.colors[0]) ? 1 : 0;
    out.nozzle_min_c = temperature(doc["min_temp"]);
    out.nozzle_max_c = temperature(doc["max_temp"]);
    const long id = json_number(doc["spulwart_id"]);
    if (id > 0 && id < 1000000000L) out.spool_id = static_cast<uint32_t>(id);
}

// Append an NDEF record. Returns false if it does not fit into the buffer.
bool append_record(std::string &msg, uint8_t flags, uint8_t tnf, const char *type, size_t type_len,
                   const std::string &payload)
{
    const bool sr = payload.size() <= 255;
    msg.push_back(static_cast<char>(flags | (sr ? kSr : 0) | tnf));
    msg.push_back(static_cast<char>(type_len));
    if (sr) {
        msg.push_back(static_cast<char>(payload.size()));
    } else {
        const uint32_t n = static_cast<uint32_t>(payload.size());
        for (int shift = 24; shift >= 0; shift -= 8) msg.push_back(static_cast<char>((n >> shift) & 0xFF));
    }
    msg.append(type, type_len);
    msg.append(payload);
    return true;
}

// NDEF TLV with terminator, padded to whole pages.
size_t wrap_tlv(const std::string &msg, size_t capacity, uint8_t *out, size_t cap)
{
    const size_t header = msg.size() < 0xFF ? 2 : 4;
    const size_t used = header + msg.size() + 1;
    size_t total = (used + 3) & ~static_cast<size_t>(3);
    if (total > capacity) total = used;   // padding is optional
    if (used > capacity || total > cap || msg.size() > 0xFFFE) return 0;
    size_t i = 0;
    out[i++] = kTlvNdef;
    if (header == 2) {
        out[i++] = static_cast<uint8_t>(msg.size());
    } else {
        out[i++] = 0xFF;
        out[i++] = static_cast<uint8_t>(msg.size() >> 8);
        out[i++] = static_cast<uint8_t>(msg.size() & 0xFF);
    }
    memcpy(out + i, msg.data(), msg.size());
    i += msg.size();
    out[i++] = kTlvTerminator;
    while (i < total) out[i++] = 0x00;
    return total;
}

}  // namespace

Cc parse_cc(const uint8_t page3[4])
{
    Cc cc;
    cc.ndef = page3[0] == 0xE1;
    cc.data_bytes = static_cast<size_t>(page3[2]) * 8;
    cc.writable = cc.ndef && (page3[3] & 0x0F) == 0x00;   // lower nibble: write access
    return cc;
}

Tlv find_message(const uint8_t *area, size_t n, size_t *off, size_t *len, size_t *need)
{
    size_t i = 0;
    for (;;) {
        if (i >= n) {
            *need = i + 2;
            return Tlv::Incomplete;
        }
        const uint8_t t = area[i];
        if (t == kTlvNull) {
            i++;
            continue;
        }
        if (t == kTlvTerminator) return Tlv::Empty;
        if (i + 1 >= n) {
            *need = i + 4;
            return Tlv::Incomplete;
        }
        size_t l = area[i + 1];
        size_t header = 2;
        if (l == 0xFF) {
            if (i + 3 >= n) {
                *need = i + 4;
                return Tlv::Incomplete;
            }
            l = (static_cast<size_t>(area[i + 2]) << 8) | area[i + 3];
            header = 4;
            if (l < 0xFF) return Tlv::Bad;   // long form only from 255 on
        }
        if (t == kTlvNdef) {
            if (l == 0) return Tlv::Empty;
            if (i + header + l > n) {
                *need = i + header + l;
                return Tlv::Incomplete;
            }
            *off = i + header;
            *len = l;
            return Tlv::Found;
        }
        i += header + l;   // lock control, memory control or proprietary TLV
    }
}

int parse_message(const uint8_t *msg, size_t n, Record *out, size_t cap)
{
    size_t pos = 0;
    int count = 0;
    while (pos < n) {
        const uint8_t flags = msg[pos++];
        if ((flags & kCf) != 0) return -1;                 // chunks: not supported
        if (count == 0 && (flags & kMb) == 0) return -1;
        if (pos >= n) return -1;
        const size_t type_len = msg[pos++];
        size_t payload_len = 0;
        if ((flags & kSr) != 0) {
            if (pos >= n) return -1;
            payload_len = msg[pos++];
        } else {
            if (pos + 4 > n) return -1;
            payload_len = (static_cast<size_t>(msg[pos]) << 24) | (static_cast<size_t>(msg[pos + 1]) << 16) |
                          (static_cast<size_t>(msg[pos + 2]) << 8) | msg[pos + 3];
            pos += 4;
        }
        size_t id_len = 0;
        if ((flags & kIl) != 0) {
            if (pos >= n) return -1;
            id_len = msg[pos++];
        }
        if (type_len > n - pos || id_len > n - pos - type_len || payload_len > n - pos - type_len - id_len) {
            return -1;
        }
        if (static_cast<size_t>(count) < cap) {
            Record &r = out[count];
            r.tnf = flags & 0x07;
            r.type = msg + pos;
            r.type_len = type_len;
            r.payload = msg + pos + type_len + id_len;
            r.payload_len = payload_len;
        }
        count++;
        pos += type_len + id_len + payload_len;
        if ((flags & kMe) != 0) return count;
    }
    return -1;   // no record with ME
}

bool decode_uri(const uint8_t *payload, size_t n, std::string &out)
{
    if (n < 1 || payload[0] >= kPrefixCount) return false;
    out = kUriPrefix[payload[0]];
    out.append(reinterpret_cast<const char *>(payload + 1), n - 1);
    return true;
}

uint8_t differences(const TagData &d, const Spool &s)
{
    uint8_t out = 0;
    const auto text = [&](const char *tag, const char *spool, Diff bit) {
        if (tag[0] != '\0' && strcasecmp(tag, spool) != 0) out |= bit;
    };
    text(d.material, s.material, kDiffMaterial);
    text(d.subtype, s.subtype, kDiffType);
    text(d.brand, s.brand, kDiffBrand);
    if (d.color_count > 0 && (s.color_count == 0 || ((d.colors[0] ^ s.colors[0]) & 0xFFFFFF) != 0)) out |= kDiffColor;
    if ((d.nozzle_min_c > 0 && d.nozzle_min_c != s.nozzle_min_c) || (d.nozzle_max_c > 0 && d.nozzle_max_c != s.nozzle_max_c)) out |= kDiffTemp;
    if (d.weight_g != kUnknown && d.weight_g != s.label_g) out |= kDiffWeight;
    return out;
}

const char *format_name(Format f)
{
    switch (f) {
        case Format::Blank: return "blank";
        case Format::Spulwart: return "spulwart";
        case Format::OpenSpool: return "openspool";
        case Format::Url: return "url";
        case Format::Other: return "other";
        case Format::OpenPrintTag: return "openprinttag";
        case Format::Bambu: return "bambu";
        case Format::NoKey: return "no_key";
        case Format::Locked: return "locked";
        case Format::Unread: break;
    }
    return "unread";
}

void interpret(const uint8_t *msg, size_t n, TagData &out, ArduinoJson::Allocator *alloc)
{
    out = TagData{};
    Record records[8];
    const int count = parse_message(msg, n, records, 8);
    if (count < 0) {
        out.format = Format::Other;
        return;
    }
    bool openspool = false;
    bool have_url = false;
    for (int i = 0; i < count && i < 8; i++) {
        const Record &r = records[i];
        if (r.tnf == kTnfMime && r.type_len == strlen(openprinttag::kMimeType) &&
            memcmp(r.type, openprinttag::kMimeType, r.type_len) == 0 && openprinttag::parse(r.payload, r.payload_len, out)) {
            return;
        }
    }
    for (int i = 0; i < count && i < 8; i++) {
        const Record &r = records[i];
        if (r.tnf == kTnfWellKnown && r.type_len == 1 && r.type[0] == 'U' && !have_url) {
            std::string url;
            if (decode_uri(r.payload, r.payload_len, url)) {
                have_url = true;
                const uint32_t id = spool_id_from_url(url.c_str());
                if (id != 0 && out.spool_id == 0) out.spool_id = id;
                const size_t hash = url.find('#');
                copy_text(out.url, sizeof(out.url), url.c_str(), hash == std::string::npos ? url.size() : hash);
            }
        } else if (r.tnf == kTnfMime && r.type_len == kJsonTypeLen &&
                   strncasecmp(reinterpret_cast<const char *>(r.type), kJsonType, kJsonTypeLen) == 0 && !openspool) {
            const uint32_t url_id = out.spool_id;
            read_json(r, out, openspool, alloc);
            if (out.spool_id == 0) out.spool_id = url_id;
        }
    }
    if (out.spool_id != 0) {
        out.format = Format::Spulwart;
    } else if (openspool) {
        out.format = Format::OpenSpool;
    } else if (have_url) {
        out.format = Format::Url;
    } else {
        out.format = count == 0 ? Format::Blank : Format::Other;
    }
}

Spool spool_from(const TagData &d)
{
    Spool s;
    copy_text(s.material, sizeof(s.material), d.material);
    copy_text(s.subtype, sizeof(s.subtype), d.subtype);
    copy_text(s.brand, sizeof(s.brand), d.brand);
    copy_text(s.profile_id, sizeof(s.profile_id), d.profile_id);
    memcpy(s.colors, d.colors, sizeof(s.colors));
    s.color_count = d.color_count;
    s.nozzle_min_c = d.nozzle_min_c;
    s.nozzle_max_c = d.nozzle_max_c;
    s.td_e2 = d.td_e2;
    s.label_g = d.weight_g;
    s.empty_g = d.empty_g;
    s.used_dg = d.used_dg;
    return s;
}

void fill(TagData &d, const Spool &s)
{
    copy_text(d.material, sizeof(d.material), s.material);
    copy_text(d.subtype, sizeof(d.subtype), s.subtype);
    copy_text(d.brand, sizeof(d.brand), s.brand);
    copy_text(d.profile_id, sizeof(d.profile_id), s.profile_id);
    copy_text(d.uuid, sizeof(d.uuid), s.bambu);
    memcpy(d.colors, s.colors, sizeof(d.colors));
    d.color_count = s.color_count;
    d.nozzle_min_c = s.nozzle_min_c;
    d.nozzle_max_c = s.nozzle_max_c;
    d.weight_g = s.label_g;
}

std::string spool_url(const char *host, uint32_t id)
{
    std::string url = "http://";
    url += host;
    if (strchr(host, '.') == nullptr) url += ".local";
    url += "/#spool=";
    url += std::to_string(id);
    return url;
}

uint32_t spool_id_from_url(const char *url)
{
    const char *p = strstr(url, "#spool=");
    if (p == nullptr) return 0;
    p += 7;
    uint32_t id = 0;
    int digits = 0;
    while (isdigit(static_cast<unsigned char>(*p)) && digits < 9) {
        id = id * 10 + static_cast<uint32_t>(*p++ - '0');
        digits++;
    }
    return *p == '\0' || *p == '&' ? id : 0;
}

std::string openspool_json(const Spool &s, ArduinoJson::Allocator *alloc)
{
    JsonDocument doc(or_default(alloc));
    doc["protocol"] = "openspool";
    doc["version"] = "1.0";
    doc["type"] = s.material;
    if (s.color_count > 0) {
        char hex[8];
        snprintf(hex, sizeof(hex), "%06X", static_cast<unsigned>(s.colors[0] & 0xFFFFFF));
        doc["color_hex"] = hex;
    }
    doc["brand"] = s.brand[0] ? s.brand : "Generic";
    if (s.nozzle_min_c > 0) doc["min_temp"] = std::to_string(s.nozzle_min_c);
    if (s.nozzle_max_c > 0) doc["max_temp"] = std::to_string(s.nozzle_max_c);
    if (s.subtype[0]) doc["subtype"] = s.subtype;
    doc["spulwart_id"] = s.id;
    std::string out;
    serializeJson(doc, out);
    return out;
}

size_t build_spool_area(const Spool &s, const char *host, size_t capacity, uint8_t *out, size_t cap,
                        bool *with_data, ArduinoJson::Allocator *alloc)
{
    const std::string url = spool_url(host, s.id);
    std::string uri_payload(1, '\x03');   // "http://"
    uri_payload.append(url, 7, std::string::npos);

    std::string both;
    append_record(both, kMb, kTnfWellKnown, "U", 1, uri_payload);
    append_record(both, kMe, kTnfMime, kJsonType, kJsonTypeLen, openspool_json(s, alloc));
    size_t n = wrap_tlv(both, capacity, out, cap);
    if (n != 0) {
        *with_data = true;
        return n;
    }
    std::string only;
    append_record(only, kMb | kMe, kTnfWellKnown, "U", 1, uri_payload);
    *with_data = false;
    return wrap_tlv(only, capacity, out, cap);
}

std::string location_url(const char *host, const char *name)
{
    std::string url = std::string("http://") + host + ".local/#location=";
    static const char kHex[] = "0123456789ABCDEF";
    for (const char *p = name; *p; p++) {
        const auto c = static_cast<unsigned char>(*p);
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            url += static_cast<char>(c);
        } else {
            url += '%';
            url += kHex[c >> 4];
            url += kHex[c & 0x0F];
        }
    }
    return url;
}

size_t build_location_area(const char *name, const char *host, size_t capacity, uint8_t *out, size_t cap)
{
    std::string payload(1, '\x03');   // "http://"
    payload.append(location_url(host, name), 7, std::string::npos);
    std::string msg;
    append_record(msg, kMb | kMe, kTnfWellKnown, "U", 1, payload);
    return wrap_tlv(msg, capacity, out, cap);
}

}  // namespace core::ndef
