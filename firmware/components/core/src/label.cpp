#include "core/label.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/light.hpp"
#include "core/ndef.hpp"

namespace core::label {
namespace {

constexpr const char *kNames[kFields] = {"qr", "number", "material", "brand", "color", "temps", "weight", "location", "note"};

// Sizes in dots. Text below 14 is hard to read at 203 dpi.
constexpr int kSmallest = 14, kLargest = 34;
constexpr double kLine = 1.2;       // distance of the lines, in sizes
constexpr double kBox = 1.7;        // height of a text_fit box: with less, imagespec makes the text smaller

// Widths of the characters in 1/100 of the size, measured on the font that niimbot.print uses without
// "font" (Poppins Bold): 32..126 and 160..255.
constexpr uint8_t kAscii[] = {
    22, 40, 42, 91, 66, 88, 80, 23, 48, 48, 54, 63, 29, 58, 29, 46, 66, 38, 58, 61, 68, 66, 64, 54,
    65, 62, 29, 35, 56, 70, 55, 54, 108, 74, 66, 77, 73, 55, 55, 77, 74, 30, 58, 70, 48, 92, 76, 79,
    63, 79, 66, 62, 60, 71, 74, 106, 72, 68, 60, 52, 81, 52, 71, 78, 30, 68, 68, 61, 68, 62, 36, 68,
    68, 30, 30, 62, 30, 106, 68, 64, 68, 68, 43, 56, 41, 68, 63, 87, 59, 64, 50, 50, 30, 50, 64,
};
constexpr uint8_t kLatin[] = {
    22, 40, 64, 67, 58, 68, 39, 59, 37, 78, 47, 56, 72, 0, 52, 42, 47, 63, 39, 38, 27, 71, 71, 30,
    32, 25, 46, 56, 79, 83, 90, 54, 74, 74, 74, 74, 74, 74, 96, 77, 55, 55, 55, 55, 30, 30, 30, 30,
    74, 76, 79, 79, 79, 79, 79, 64, 79, 71, 71, 71, 71, 68, 63, 76, 68, 68, 68, 68, 68, 68, 107, 61,
    62, 62, 62, 62, 33, 33, 33, 33, 64, 68, 64, 64, 64, 64, 64, 62, 63, 68, 68, 68, 68, 64, 68, 64,
};
static_assert(sizeof(kAscii) == 95 && sizeof(kLatin) == 96);

// Width of a UTF-8 text in 1/100 of the size.
int width_of(const std::string &t)
{
    int sum = 0;
    for (size_t i = 0; i < t.size();) {
        const auto c = static_cast<unsigned char>(t[i]);
        const int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        uint32_t cp = len == 1 ? c : c & (0xFF >> (len + 1));
        for (int k = 1; k < len && i + k < t.size(); k++) cp = (cp << 6) | (static_cast<unsigned char>(t[i + k]) & 0x3F);
        i += len;
        if (cp >= 32 && cp <= 126) sum += kAscii[cp - 32];
        else if (cp >= 160 && cp <= 255) sum += kLatin[cp - 160];
        else if (cp == 0x2013) sum += 70;
        else sum += 100;   // unknown: rather too wide than cut off
    }
    return sum;
}

std::string text_of(int field, const Spool &s)
{
    char b[64];
    switch (field) {
        case Number: return "#" + std::to_string(s.id);
        case Material: return std::string(s.material) + (s.material[0] != '\0' && s.subtype[0] != '\0' ? " " : "") + s.subtype;
        case Brand: return s.brand;
        case Color: return s.color_name;
        case Temps: {
            const int lo = s.nozzle_min_c > 0 ? s.nozzle_min_c : s.nozzle_max_c, hi = s.nozzle_max_c > 0 ? s.nozzle_max_c : lo;
            if (lo <= 0) return "";
            if (lo == hi) snprintf(b, sizeof(b), "%d °C", lo);
            else snprintf(b, sizeof(b), "%d–%d °C", lo, hi);
            return b;
        }
        case Weight:
            if (s.label_g <= 0) return "";
            snprintf(b, sizeof(b), "%d g", static_cast<int>(s.label_g));
            return b;
        case Location:
            if (s.location[0] == '\0') return "";
            snprintf(b, sizeof(b), s.place > 0 ? "%s · %u" : "%s", s.location, static_cast<unsigned>(s.place));
            return b;
        case Note: return s.note;
        default: return "";
    }
}

double weight_of(int field) { return field == Number ? 1.8 : field == Material ? 1.2 : 1.0; }

struct Line {
    std::string text;
    double k = 1;
    int width = 0;   // 1/100 of the size
    int size = 0;
};

int step(int size) { return static_cast<int>(std::lround(size * kLine)); }

// Sizes of all lines for the basic size b; returns the height of all of them.
int fit(Line *l, int n, int b, int width)
{
    int high = 0;
    for (int i = 0; i < n; i++) {
        const int widest = l[i].width > 0 ? width * 100 / l[i].width : kLargest;
        l[i].size = std::max(kSmallest, std::min(static_cast<int>(std::lround(b * l[i].k)), widest));
        high += step(l[i].size);
    }
    return high;
}

void place(Line *lines, int n, const std::string &url, const Format &f, int copies, JsonObject data)
{
    const int w = std::min(kHeadDots, (f.w * kDotsPerMm + 5) / 10), h = (f.h * kDotsPerMm + 5) / 10;
    const int pad = std::max(8, static_cast<int>(std::lround(std::min(w, h) * 0.06)));
    const bool tall = w * 10 < h * 12;   // the code above the text instead of next to it
    data["width"] = w;
    data["height"] = h;
    data["density"] = f.density;
    data["copies"] = copies;
    JsonArray out = data["payload"].to<JsonArray>();

    int x = pad, y = pad, tw = w - 2 * pad, th = h - 2 * pad;
    if (const int m = url.empty() ? 0 : qr_modules(url.size()); m > 0) {
        int box = std::min(tw, n > 0 && tall ? th * 62 / 100 : th) / m;
        if (n > 0 && !tall) {   // leave the text about half of the width, but keep the code readable
            while (box > 2 && (w - 3 * pad - m * box) * 100 < w * (box > 3 ? 50 : 44)) box--;
        }
        if (box >= 1) {
            const int q = m * box, side = n > 0 && !tall ? pad : (w - q) / 2;
            JsonObject e = out.add<JsonObject>();
            e["type"] = "qrcode";
            e["data"] = url;
            e["x"] = side;
            e["y"] = n > 0 && tall ? pad : (h - q) / 2;
            e["boxsize"] = box;   // with width and height imagespec would shrink the code
            e["border"] = 0;
            e["eclevel"] = "m";
            if (tall) {
                y += q + pad;
                th -= q + pad;
            } else {
                x = pad + q + static_cast<int>(std::lround(pad * 1.2));
                tw = w - x - pad;
            }
        }
    }
    // What does not fit is left out from the end; a line that is too long gets smaller.
    while (n > 1 && fit(lines, n, kSmallest, tw) > th) n--;
    int b = kLargest;
    while (b > kSmallest && fit(lines, n, b, tw) > th) b--;
    y += (th - fit(lines, n, b, tw)) / 2;
    for (int i = 0; i < n; i++) {
        const int box = static_cast<int>(std::ceil(lines[i].size * kBox));
        JsonObject e = out.add<JsonObject>();
        e["type"] = "text_fit";
        e["value"] = lines[i].text;
        e["x"] = x;
        e["y"] = y + (step(lines[i].size) - box) / 2;
        e["width"] = tw;
        e["height"] = box;
        e["size"] = lines[i].size;
        e["min_size"] = kSmallest - 2;
        e["max_lines"] = 1;
        e["fit"] = "shrink_ellipsis";
        e["padding"] = 0;
        if (tall) e["align"] = "center";
        y += step(lines[i].size);
    }
}

}  // namespace

const char *field_name(int field) { return field >= 0 && field < kFields ? kNames[field] : ""; }

bool valid(const Format &f)
{
    return f.w >= 200 && f.w <= 500 && f.h >= 150 && f.h <= 2000 && f.density >= 1 && f.density <= 5 && f.fields != 0 &&
           f.fields < bit(kFields);
}

bool from_json(JsonObjectConst in, Format &f)
{
    Format n = f;
    const auto length = [&](const char *key, uint16_t &to) {
        if (in[key].isNull()) return true;
        const double v = in[key].is<double>() ? in[key].as<double>() : 0;
        if (!(v > 0 && v < 1000)) return false;
        to = static_cast<uint16_t>(std::lround(v * 10));
        return true;
    };
    if (!length("w", n.w) || !length("h", n.h)) return false;
    if (!in["density"].isNull()) n.density = in["density"] | uint8_t{0};
    if (!in["fields"].isNull()) {
        n.fields = 0;
        for (JsonVariantConst v : in["fields"].as<JsonArrayConst>()) {
            const char *name = v | "";
            const auto *at = std::find_if(kNames, kNames + kFields, [&](const char *k) { return strcmp(k, name) == 0; });
            if (at == kNames + kFields) return false;
            n.fields |= bit(static_cast<int>(at - kNames));
        }
    }
    if (!valid(n)) return false;
    f = n;
    return true;
}

void to_json(const Format &f, JsonObject out)
{
    out["w"] = f.w / 10.0;
    out["h"] = f.h / 10.0;
    out["density"] = f.density;
    JsonArray a = out["fields"].to<JsonArray>();
    for (int i = 0; i < kFields; i++) {
        if (f.fields & bit(i)) a.add(kNames[i]);
    }
}

std::string to_text(const Format &f)
{
    char b[40];
    snprintf(b, sizeof(b), "%u,%u,%u,%u", f.w, f.h, f.fields, f.density);
    return b;
}

Format from_text(const char *text)
{
    unsigned w = 0, h = 0, fields = 0, density = 0;
    if (sscanf(text, "%5u,%5u,%5u,%3u", &w, &h, &fields, &density) != 4 || w > 9999 || h > 9999 || fields > 0xFFFF || density > 5) return {};
    const Format f = {static_cast<uint16_t>(w), static_cast<uint16_t>(h), static_cast<uint16_t>(fields), static_cast<uint8_t>(density)};
    return valid(f) ? f : Format{};
}

int qr_modules(size_t bytes)
{
    constexpr size_t kBytes[] = {14, 26, 42, 62, 84, 106};   // versions 1 to 6
    for (int v = 0; v < 6; v++) {
        if (bytes <= kBytes[v]) return 21 + 4 * v;
    }
    return 0;
}

void build(const Spool &s, const Format &f, const char *host, int copies, JsonObject data)
{
    Line lines[kFields];
    int n = 0;
    const auto add = [&](int field) {
        std::string t = text_of(field, s);
        while (!t.empty() && t.back() == ' ') t.pop_back();
        if (t.empty()) return;
        const int width = width_of(t);
        lines[n++] = {std::move(t), weight_of(field), width, 0};
    };
    for (int i = Number; i < kFields; i++) {
        if (f.fields & bit(i)) add(i);
    }
    const std::string url = f.fields & bit(Qr) ? ndef::spool_url(host, s.id) : "";
    if (n == 0 && (url.empty() || qr_modules(url.size()) == 0)) add(Number);   // never an empty label
    place(lines, n, url, f, copies, data);
}

void build_test(const Format &f, JsonObject data)
{
    Line lines[2] = {{"Spulwart", 1.8, width_of("Spulwart"), 0}, {"Test", 1.2, width_of("Test"), 0}};
    place(lines, 2, "", f, 1, data);
}

bool valid_url(const char *url)
{
    constexpr const char *kPath = "/api/webhook/";
    if (strlen(url) > 255) return false;
    const char *host = url;
    for (const char *start : {"http://", "https://"}) {
        if (strncmp(url, start, strlen(start)) == 0) host = url + strlen(start);
    }
    const char *path = strchr(host, '/');
    if (path == nullptr || strncmp(path, kPath, strlen(kPath)) != 0) return false;
    const char *id = path + strlen(kPath);
    if (*id == '\0') return false;
    for (const char *p = id; *p != '\0'; p++) {
        if (!isalnum(static_cast<unsigned char>(*p)) && strchr("-_.~%", *p) == nullptr) return false;
    }
    return path > host && light::valid_host(std::string(host, path).c_str());
}

}  // namespace core::label
