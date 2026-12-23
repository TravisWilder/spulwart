// Filament usage from slice_info.config. For the source see slice_info.hpp.
#include "core/slice_info.hpp"

#include <cstdlib>
#include <cstring>
#include <string_view>
#include <utility>

namespace core::slice {
namespace {

using sv = std::string_view;

// Value of attribute `name` within a tag (text between '<' and '>').
bool attr(sv tag, sv name, sv &value)
{
    size_t pos = 0;
    while ((pos = tag.find(name, pos)) != sv::npos) {
        const bool start_ok = pos > 0 && (tag[pos - 1] == ' ' || tag[pos - 1] == '\t' || tag[pos - 1] == '\n' ||
                                          tag[pos - 1] == '\r');
        size_t p = pos + name.size();
        while (p < tag.size() && tag[p] == ' ') p++;
        if (start_ok && p < tag.size() && tag[p] == '=') {
            p++;
            while (p < tag.size() && tag[p] == ' ') p++;
            if (p < tag.size() && (tag[p] == '"' || tag[p] == '\'')) {
                const char q = tag[p];
                const size_t end = tag.find(q, p + 1);
                if (end == sv::npos) return false;
                value = tag.substr(p + 1, end - p - 1);
                return true;
            }
        }
        pos += name.size();
    }
    return false;
}

float to_float(sv v)
{
    char buf[32];
    const size_t n = v.size() < sizeof(buf) - 1 ? v.size() : sizeof(buf) - 1;
    memcpy(buf, v.data(), n);
    buf[n] = '\0';
    const float f = strtof(buf, nullptr);
    return f > 0 && f < 1e6f ? f : 0;
}

int to_int(sv v)
{
    int r = 0;
    for (char c : v) {
        if (c < '0' || c > '9' || r > 100000) return 0;
        r = r * 10 + (c - '0');
    }
    return r;
}

bool parse_color(sv v, uint32_t &rgb)
{
    if (!v.empty() && v[0] == '#') v.remove_prefix(1);
    if (v.size() != 6 && v.size() != 8) return false;
    uint32_t r = 0;
    for (size_t i = 0; i < 6; i++) {
        const char c = v[i];
        int h = -1;
        if (c >= '0' && c <= '9') h = c - '0';
        else if (c >= 'a' && c <= 'f') h = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') h = c - 'A' + 10;
        if (h < 0) return false;
        r = (r << 4) | static_cast<uint32_t>(h);
    }
    rgb = r;
    return true;
}

// Next tag from pos on: name and text between '<' and '>'.
bool next_tag(sv xml, size_t &pos, sv &name, sv &tag)
{
    for (;;) {
        const size_t lt = xml.find('<', pos);
        if (lt == sv::npos) return false;
        const size_t gt = xml.find('>', lt + 1);
        if (gt == sv::npos) return false;
        pos = gt + 1;
        tag = xml.substr(lt + 1, gt - lt - 1);
        if (tag.empty() || tag[0] == '?' || tag[0] == '!') continue;
        size_t end = tag[0] == '/' ? 1 : 0;   // closing tag: name with '/'
        while (end < tag.size() && tag[end] != ' ' && tag[end] != '/' && tag[end] != '\t' && tag[end] != '\n' &&
               tag[end] != '\r') {
            end++;
        }
        name = tag.substr(0, end);
        return true;
    }
}

void read_plate(sv xml, size_t &pos, Plate &p)
{
    p = Plate{};
    sv name, tag;
    while (next_tag(xml, pos, name, tag)) {
        if (name == "/plate") return;
        sv v;
        if (name == "metadata" && attr(tag, "key", v)) {
            sv value;
            if (!attr(tag, "value", value)) continue;
            if (v == "index") p.index = to_int(value);
            else if (v == "weight") p.weight_g = to_float(value);
        } else if (name == "filament" && p.count < kMaxFilaments) {
            Filament &f = p.filaments[p.count];
            f = Filament{};
            if (attr(tag, "id", v)) f.id = to_int(v);
            if (attr(tag, "type", v)) {
                const size_t n = v.size() < sizeof(f.type) - 1 ? v.size() : sizeof(f.type) - 1;
                memcpy(f.type, v.data(), n);
                f.type[n] = '\0';
            }
            if (attr(tag, "color", v)) f.has_color = parse_color(v, f.rgb);
            if (attr(tag, "used_g", v)) f.used_g = to_float(v);
            if (attr(tag, "used_m", v)) f.used_m = to_float(v);
            if (f.id > 0) p.count++;
        }
    }
}

}  // namespace

float Plate::total_g() const
{
    float sum = 0;
    for (int i = 0; i < count; i++) sum += filaments[i].used_g;
    return sum;
}

bool parse(const char *xml, size_t n, int plate, Plate &out)
{
    const sv doc(xml, n);
    size_t pos = 0;
    sv name, tag;
    while (next_tag(doc, pos, name, tag)) {
        if (name != "plate") continue;
        Plate p;
        read_plate(doc, pos, p);
        if (plate == 0 || p.index == plate) {
            out = p;
            return true;
        }
    }
    return false;
}

bool model_title(const char *xml, size_t n, std::string &out)
{
    out.clear();
    const sv v(xml, n);
    size_t pos = 0;
    sv name, tag;
    while (next_tag(v, pos, name, tag)) {
        sv key;
        if (name == "resources" || name == "build") return false;   // nothing relevant comes after this
        if (name != "metadata" || !attr(tag, "name", key) || key != "Title" || tag.back() == '/') continue;
        const size_t end = v.find('<', pos);
        if (end == sv::npos) return false;
        sv text = v.substr(pos, end - pos);
        while (!text.empty()) {
            if (text[0] == '&') {
                bool hit = false;
                for (const auto &[ref, c] : {std::pair<sv, char>{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'},
                                             {"&quot;", '"'}, {"&apos;", '\''}, {"&#39;", '\''}, {"&#34;", '"'}}) {
                    if (text.substr(0, ref.size()) != ref) continue;
                    out += c;
                    text.remove_prefix(ref.size());
                    hit = true;
                    break;
                }
                if (hit) continue;
            }
            out += text[0];
            text.remove_prefix(1);
        }
        return !out.empty();
    }
    return false;
}

bool same_filaments(const Plate &p, const uint16_t *mapping, int count, uint16_t no_slot)
{
    uint32_t used = 0, mapped = 0;
    for (int i = 0; i < p.count; i++) {
        const int id = p.filaments[i].id;
        if (p.filaments[i].used_g <= 0) continue;
        if (id < 1 || id > 32) return false;
        used |= 1u << (id - 1);
    }
    for (int i = 0; i < count && i < 32; i++) {
        if (mapping[i] != no_slot) mapped |= 1u << i;
    }
    return used != 0 && used == mapped;
}

int plate_from_gcode_path(const char *path)
{
    const char *p = strstr(path, "plate_");
    if (p == nullptr) return 0;
    p += 6;
    int n = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 4) {
        n = n * 10 + (*p++ - '0');
        digits++;
    }
    return digits > 0 && strncmp(p, ".gcode", 6) == 0 ? n : 0;
}

}  // namespace core::slice
