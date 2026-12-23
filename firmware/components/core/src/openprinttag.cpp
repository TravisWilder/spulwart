#include "core/openprinttag.hpp"

#include <cmath>
#include <cstring>
#include <strings.h>

namespace core::openprinttag {
namespace {

// data/material_type_enum.yaml, index = key
constexpr const char *kMaterials[] = {
    "PLA", "PETG", "TPU", "ABS", "ASA", "PC", "PCTG", "PP", "PA6", "PA11", "PA12", "PA66", "CPE", "TPE", "HIPS",
    "PHA", "PET", "PEI", "PBT", "PVB", "PVA", "PEKK", "PEEK", "BVOH", "TPC", "PPS", "PPSU", "PVC", "PEBA", "PVDF",
    "PPA", "PCL", "PES", "PMMA", "POM", "PPE", "PS", "PSU", "TPI", "SBS", "OBC", "EVA", "PA612"};
constexpr int kMaterialCount = sizeof(kMaterials) / sizeof(kMaterials[0]);

// Small CBOR reader: forward only, checks every length, skips unknown items.
class Reader {
public:
    Reader(const uint8_t *p, size_t n) : p_(p), end_(p + n) {}
    bool ok() const { return ok_; }
    const uint8_t *pos() const { return p_; }

    // Open the map; then call next() per entry until it returns false.
    bool map()
    {
        Head h;
        if (!head(h) || h.major != 5) return fail();
        endless_ = h.endless;
        left_ = h.value;
        return true;
    }
    // Key of the next entry; -1 if it is not a non-negative number.
    bool next(int64_t &key)
    {
        if (!ok_) return false;
        if (endless_) {
            if (p_ < end_ && *p_ == 0xFF) {
                p_++;
                return false;
            }
        } else if (left_-- == 0) {
            return false;
        }
        key = -1;
        if (p_ < end_ && *p_ >> 5 == 0) {
            Head h;
            if (!head(h)) return fail();
            key = h.value <= 0xFFFF ? static_cast<int64_t>(h.value) : -1;
            return true;
        }
        return skip(0);
    }
    bool skip() { return skip(0); }
    // Number of any kind; other values are skipped (NAN).
    double number()
    {
        if (p_ >= end_) return nan_fail();
        const int major = *p_ >> 5, info = *p_ & 31;
        if (major > 1 && !(major == 7 && info >= 25 && info <= 27)) {
            skip(0);
            return NAN;
        }
        Head h;
        if (!head(h)) return nan_fail();
        if (major == 0) return static_cast<double>(h.value);
        if (major == 1) return -1.0 - static_cast<double>(h.value);
        if (info == 26) {
            const uint32_t bits = static_cast<uint32_t>(h.value);
            float f;
            memcpy(&f, &bits, sizeof(f));
            return f;
        }
        if (info == 27) {
            double d;
            memcpy(&d, &h.value, sizeof(d));
            return d;
        }
        const int exp = h.value >> 10 & 31, mant = h.value & 1023;   // half precision
        const double v = exp == 0 ? std::ldexp(mant, -24) : exp == 31 ? NAN : std::ldexp(mant + 1024, exp - 25);
        return h.value & 0x8000 ? -v : v;
    }
    // Text (major 3) or bytes (major 2) of definite length; otherwise skipped, nullptr.
    const uint8_t *string(int major, size_t &n)
    {
        n = 0;
        if (p_ >= end_ || *p_ >> 5 != major || (*p_ & 31) == 31) {
            skip(0);
            return nullptr;
        }
        Head h;
        if (!head(h) || h.value > static_cast<uint64_t>(end_ - p_)) {
            fail();
            return nullptr;
        }
        const uint8_t *s = p_;
        n = static_cast<size_t>(h.value);
        p_ += n;
        return s;
    }

private:
    struct Head {
        int major = 0;
        uint64_t value = 0;
        bool endless = false;
    };
    bool fail()
    {
        ok_ = false;
        return false;
    }
    double nan_fail()
    {
        ok_ = false;
        return NAN;
    }
    bool head(Head &h)
    {
        if (!ok_ || p_ >= end_) return fail();
        const uint8_t b = *p_++;
        h.major = b >> 5;
        const int info = b & 31;
        h.endless = info == 31;
        if (h.endless) return true;
        if (info < 24) {
            h.value = static_cast<uint64_t>(info);
            return true;
        }
        if (info > 27) return fail();
        const int bytes = 1 << (info - 24);
        if (end_ - p_ < bytes) return fail();
        h.value = 0;
        for (int i = 0; i < bytes; i++) h.value = h.value << 8 | *p_++;
        return true;
    }
    bool skip(int depth)
    {
        Head h;
        if (depth > 6 || !head(h)) return fail();
        switch (h.major) {
            case 2:
            case 3:
                if (h.endless) return items(depth, UINT64_MAX);
                if (h.value > static_cast<uint64_t>(end_ - p_)) return fail();
                p_ += h.value;
                return true;
            case 4: return items(depth, h.endless ? UINT64_MAX : h.value);
            case 5:
                if (!h.endless && h.value > UINT32_MAX) return fail();
                return items(depth, h.endless ? UINT64_MAX : h.value * 2);
            case 6: return skip(depth + 1);
            default: return h.endless ? fail() : true;   // stray "break"
        }
    }
    bool items(int depth, uint64_t n)
    {
        for (; n > 0; n--) {
            if (n > (1ULL << 40) && p_ < end_ && *p_ == 0xFF) {   // indefinite length
                p_++;
                return true;
            }
            if (!skip(depth + 1)) return false;
        }
        return true;
    }

    const uint8_t *p_;
    const uint8_t *end_;
    uint64_t left_ = 0;
    bool endless_ = false;
    bool ok_ = true;
};

// Truncates at a UTF-8 boundary.
void copy_utf8(char *out, size_t cap, const uint8_t *s, size_t n)
{
    if (n > cap - 1) {
        n = cap - 1;
        while (n > 0 && (s[n] & 0xC0) == 0x80) n--;
    }
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] >= 0x20) out[k++] = static_cast<char>(s[i]);
    }
    while (k > 0 && out[k - 1] == ' ') k--;
    out[k] = '\0';
}

void add_color(ndef::TagData &t, Reader &r, bool primary)
{
    size_t n;
    const uint8_t *c = r.string(2, n);
    if (c == nullptr || n < 3 || n > 4) return;
    const uint32_t rgb = static_cast<uint32_t>(c[0] << 16 | c[1] << 8 | c[2]);
    if (primary && t.color_count > 0) {   // order in the map is arbitrary: move the primary color to the front
        if (t.color_count < kMaxColors) t.color_count++;
        for (int i = t.color_count - 1; i > 0; i--) t.colors[i] = t.colors[i - 1];
        t.colors[0] = rgb;
    } else if (t.color_count < kMaxColors) {
        t.colors[t.color_count++] = rgb;
    }
}

int32_t grams(double v) { return v > 0 && v <= kMaxWeightG ? static_cast<int32_t>(std::lround(v)) : kUnknown; }
int16_t celsius(double v) { return v > 0 && v <= 500 ? static_cast<int16_t>(std::lround(v)) : 0; }

bool read_main(const uint8_t *p, size_t n, ndef::TagData &t)
{
    Reader r(p, n);
    if (!r.map()) return false;
    char name[64] = {}, abbreviation[16] = {};
    double nominal = NAN, actual = NAN;
    int64_t key;
    while (r.next(key)) {
        size_t len;
        const uint8_t *s;
        switch (key) {
            case 9: {
                const double v = r.number();
                if (v >= 0 && v < kMaterialCount) {
                    strncpy(t.material, kMaterials[static_cast<int>(v)], sizeof(t.material) - 1);
                }
                break;
            }
            case 10:
                if ((s = r.string(3, len)) != nullptr) copy_utf8(name, sizeof(name), s, len);
                break;
            case 11:
                if ((s = r.string(3, len)) != nullptr) copy_utf8(t.brand, sizeof(t.brand), s, len);
                break;
            case 16: nominal = r.number(); break;
            case 17: actual = r.number(); break;
            case 18: t.empty_g = grams(r.number()); break;
            case 19: add_color(t, r, true); break;
            case 20:
            case 21:
            case 22:
            case 23:
            case 24: add_color(t, r, false); break;
            case 27: {
                const double v = r.number();
                t.td_e2 = v > 0 && v <= 100 ? static_cast<uint16_t>(std::lround(v * 100)) : 0;
                break;
            }
            case 34: t.nozzle_min_c = celsius(r.number()); break;
            case 35: t.nozzle_max_c = celsius(r.number()); break;
            case 52:
                if ((s = r.string(3, len)) != nullptr) copy_utf8(abbreviation, sizeof(abbreviation), s, len);
                break;
            default: r.skip(); break;
        }
    }
    if (!r.ok()) return false;
    if (t.material[0] == '\0') memcpy(t.material, abbreviation, sizeof(t.material));
    t.weight_g = grams(actual > 0 ? actual : nominal);
    // Product name without the leading material ("PLA Galaxy Black" -> "Galaxy Black")
    const char *sub = name;
    const size_t m = strlen(t.material);
    if (m > 0 && strncasecmp(name, t.material, m) == 0 && (name[m] == ' ' || name[m] == '\0')) sub += name[m] ? m + 1 : m;
    copy_utf8(t.subtype, sizeof(t.subtype), reinterpret_cast<const uint8_t *>(sub), strlen(sub));
    return t.material[0] != '\0';
}

}  // namespace

bool parse(const uint8_t *payload, size_t n, ndef::TagData &out)
{
    // Header: where main and auxiliary section are (0 start, 2 start of the auxiliary section)
    Reader meta(payload, n);
    if (!meta.map()) return false;
    double main_at = NAN, aux_at = NAN;
    int64_t key;
    while (meta.next(key)) {
        if (key == 0) main_at = meta.number();
        else if (key == 2) aux_at = meta.number();
        else meta.skip();
    }
    if (!meta.ok()) return false;
    const size_t begin = main_at >= 0 ? static_cast<size_t>(main_at) : static_cast<size_t>(meta.pos() - payload);
    if (begin >= n) return false;
    ndef::TagData t;
    if (!read_main(payload + begin, n - begin, t)) return false;
    if (aux_at > 0 && aux_at < static_cast<double>(n)) {
        const size_t at = static_cast<size_t>(aux_at);
        Reader aux(payload + at, n - at);
        double used = NAN;
        if (aux.map()) {
            while (aux.next(key)) {
                if (key == 0) used = aux.number();
                else aux.skip();
            }
        }
        if (aux.ok() && used > 0 && t.weight_g > 0 && used <= t.weight_g) t.used_dg = static_cast<int32_t>(std::lround(used * 10));
    }
    t.format = ndef::Format::OpenPrintTag;
    out = t;
    return true;
}

}  // namespace core::openprinttag
