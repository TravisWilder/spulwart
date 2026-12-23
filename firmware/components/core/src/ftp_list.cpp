#include "core/ftp_list.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace core::ftp {
namespace {

using sv = std::string_view;

int month_of(sv m)
{
    constexpr const char *kNames = "janfebmaraprmayjunjulaugsepoctnovdec";
    if (m.size() != 3) return 0;
    char low[4] = {};
    for (int i = 0; i < 3; i++) low[i] = static_cast<char>(tolower(static_cast<unsigned char>(m[i])));
    for (int i = 0; i < 12; i++) {
        if (memcmp(kNames + i * 3, low, 3) == 0) return i + 1;
    }
    return 0;
}

bool number(sv s, uint64_t max, uint64_t &out)
{
    if (s.empty()) return false;
    uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<uint64_t>(c - '0');
        if (v > max) return false;
    }
    out = v;
    return true;
}

bool ends_3mf(sv s)
{
    if (s.size() < 5) return false;
    const sv e = s.substr(s.size() - 4);
    return e[0] == '.' && e[1] == '3' && tolower(static_cast<unsigned char>(e[2])) == 'm' &&
           tolower(static_cast<unsigned char>(e[3])) == 'f';
}

bool parse_line(sv l, int year, int month, File &f)
{
    if (l.empty() || l[0] != '-') return false;   // regular files only
    sv field[8];
    size_t pos = 0;
    for (sv &x : field) {
        while (pos < l.size() && l[pos] == ' ') pos++;
        const size_t start = pos;
        while (pos < l.size() && l[pos] != ' ') pos++;
        x = l.substr(start, pos - start);
        if (x.empty()) return false;
    }
    if (pos + 1 >= l.size()) return false;
    const sv name = l.substr(pos + 1);   // exactly one space, the name itself may contain spaces
    uint64_t size, day;
    const int mon = month_of(field[5]);
    if (!number(field[4], UINT32_MAX, size) || mon == 0 || !number(field[6], 31, day) || !ends_3mf(name)) return false;
    uint64_t y = static_cast<uint64_t>(year), minutes = 0;
    const size_t colon = field[7].find(':');
    if (colon == sv::npos) {
        if (!number(field[7], 9999, y)) return false;
    } else {
        uint64_t h, m;
        if (!number(field[7].substr(0, colon), 23, h) || !number(field[7].substr(colon + 1), 59, m)) return false;
        minutes = h * 60 + m;
        if (month > 0 && mon > month) y--;
    }
    f.name = std::string(name);
    f.size = static_cast<uint32_t>(size);
    f.order = static_cast<int64_t>(((y * 12 + static_cast<uint64_t>(mon)) * 32 + day) * 1440 + minutes);
    return true;
}

}  // namespace

std::vector<File> parse_3mf(const char *text, size_t n, int year, int month)
{
    std::vector<File> out;
    sv rest(text, n);
    while (!rest.empty()) {
        const size_t nl = rest.find('\n');
        sv l = rest.substr(0, nl);
        rest = nl == sv::npos ? sv() : rest.substr(nl + 1);
        while (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        File f;
        if (parse_line(l, year, month, f)) out.push_back(std::move(f));
    }
    std::stable_sort(out.begin(), out.end(), [](const File &a, const File &b) { return a.order > b.order; });
    return out;
}

}  // namespace core::ftp
