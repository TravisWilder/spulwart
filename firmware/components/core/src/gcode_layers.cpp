#include "core/gcode_layers.hpp"

#include <cstdlib>
#include <cstring>
#include <string_view>

namespace core::gcode {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_space(char c) { return c == ' ' || c == '\t'; }

// Value of parameter `letter` (e.g. 'E') in a command line without comment.
bool param(const char *s, char letter, float &out)
{
    for (const char *p = s; *p != '\0'; p++) {
        if ((*p == letter || *p == letter + ('a' - 'A')) && (p == s || is_space(p[-1]))) {
            char *end = nullptr;
            const float v = strtof(p + 1, &end);
            if (end == p + 1) return false;
            out = v;
            return true;
        }
    }
    return false;
}

bool has_param(const char *s, char letter)
{
    float v;
    return param(s, letter, v);
}

// "G1 ..." -> 1; "G10" -> 10; -1 if it is not a command with this letter.
int command(const char *s, char letter)
{
    if (s[0] != letter || !is_digit(s[1])) return -1;
    int n = 0;
    int i = 1;
    for (; is_digit(s[i]) && n < 100000; i++) n = n * 10 + (s[i] - '0');
    if (s[i] == '.') return -1;   // G29.1 or similar: a different command
    if (s[i] != '\0' && !is_space(s[i])) return -1;
    return n;
}

bool starts_with(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

}  // namespace

void Layers::Table::clear(int cols)
{
    cells.clear();
    cells.resize(cols > 0 ? cols : 1, 0.0f);
    layer = 0;
    ordered = true;
    overflow = false;
}

void Layers::Table::set_layer(int l, int cols)
{
    if (l == layer || overflow) return;
    if (l < layer) {
        ordered = false;   // e.g. printing object by object: layers start over
        return;
    }
    const size_t need = (static_cast<size_t>(l) + 1) * static_cast<size_t>(cols > 0 ? cols : 1);
    if (need > kMaxCells) {
        overflow = true;
        return;
    }
    if (need > cells.capacity()) {
        // Grow in steps instead of doubling: PSRAM is scarce.
        size_t want = need + 256 * static_cast<size_t>(cols > 0 ? cols : 1);
        if (want > kMaxCells) want = kMaxCells;
        cells.reserve(want);
    }
    cells.resize(need, 0.0f);
    layer = l;
}

void Layers::Table::add(int col, float mm, int cols)
{
    if (col < 0 || col >= cols || overflow) return;
    cells[static_cast<size_t>(layer) * cols + col] += mm;
}

void Layers::Table::accumulate(int cols)
{
    if (cols <= 0) return;
    for (size_t i = cols; i < cells.size(); i++) cells[i] += cells[i - cols];
}

void Layers::reset(const int *ids, int count)
{
    cols_ = 0;
    for (int i = 0; i < count && cols_ < kMaxColumns; i++) {
        if (ids[i] > 0 && column_of(ids[i]) < 0) ids_[cols_++] = ids[i];
    }
    col_ = cols_ > 0 ? 0 : -1;   // before the first T: first filament of the plate
    absolute_ = false;
    e_pos_ = 0;
    m73_seen_ = false;
    finished_ = false;
    m73_.clear(cols_);
    marks_.clear(cols_);
    stats_ = Stats{};
    len_ = 0;
    skip_ = false;
}

int Layers::column_of(int filament_id) const
{
    for (int i = 0; i < cols_; i++) {
        if (ids_[i] == filament_id) return i;
    }
    return -1;
}

void Layers::feed(const char *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        const char c = data[i];
        if (c == '\n' || c == '\r') {
            if (len_ > 0) {
                buf_[len_] = '\0';
                line(buf_, len_);
            }
            len_ = 0;
            skip_ = false;
            continue;
        }
        if (skip_) continue;
        if (len_ + 1 >= sizeof(buf_)) {
            skip_ = true;   // the start of the line is enough for everything that matters here
            continue;
        }
        buf_[len_++] = c;
    }
}

void Layers::finish()
{
    if (finished_) return;
    if (len_ > 0) {
        buf_[len_] = '\0';
        line(buf_, len_);
        len_ = 0;
    }
    m73_.accumulate(cols_);
    marks_.accumulate(cols_);
    finished_ = true;
}

void Layers::comment(const char *s)
{
    while (*s == ';' || is_space(*s)) s++;
    if (starts_with(s, "CHANGE_LAYER") || starts_with(s, "LAYER_CHANGE")) {
        marks_.set_layer(marks_.layer + 1, cols_);
    } else if (starts_with(s, "total layer number:")) {
        stats_.header_layers = atoi(s + strlen("total layer number:"));
    }
}

void Layers::extrude(float mm)
{
    if (col_ < 0) {
        stats_.other_mm += mm;
        return;
    }
    m73_.add(col_, mm, cols_);
    marks_.add(col_, mm, cols_);
}

void Layers::line(char *s, size_t)
{
    stats_.lines++;
    while (is_space(*s)) s++;
    if (*s == ';') {
        comment(s);
        return;
    }
    if (char *c = strchr(s, ';')) *c = '\0';   // comment at the end of the line
    if (*s == '\0') return;

    const int g = command(s, 'G');
    if (g >= 0 && g <= 3) {
        float e;
        if (!param(s, 'E', e)) return;
        if (absolute_) {
            const float d = e - e_pos_;
            e_pos_ = e;
            extrude(d);
        } else {
            extrude(e);
        }
        return;
    }
    if (g == 92) {
        float e;
        if (param(s, 'E', e)) {
            e_pos_ = e;
        } else if (!has_param(s, 'X') && !has_param(s, 'Y') && !has_param(s, 'Z')) {
            e_pos_ = 0;   // G92 without axes resets all of them
        }
        return;
    }
    const int m = command(s, 'M');
    if (m == 82) {
        absolute_ = true;
        stats_.absolute_e = true;
        return;
    }
    if (m == 83) {
        absolute_ = false;
        return;
    }
    if (m == 73) {
        float l;
        if (param(s, 'L', l) && l >= 0) {
            m73_seen_ = true;
            m73_.set_layer(static_cast<int>(l), cols_);
        }
        return;
    }
    const int t = command(s, 'T');
    if (t >= 0) {
        if (t >= 255) {
            stats_.special_tools++;
            return;
        }
        stats_.tool_changes++;
        col_ = column_of(t + 1);
    }
}

int Layers::layer_count() const { return table().layer; }

bool Layers::usable() const
{
    const Table &t = table();
    return finished_ && cols_ > 0 && t.layer > 0 && t.ordered && !t.overflow;
}

float Layers::total_mm(int col) const
{
    if (!finished_ || col < 0 || col >= cols_) return 0;
    const Table &t = table();
    return t.cells[static_cast<size_t>(t.layer) * cols_ + col];
}

float Layers::done_mm(int col, int layer) const
{
    if (!finished_ || col < 0 || col >= cols_ || layer < 0) return 0;
    const Table &t = table();
    if (layer > t.layer) layer = t.layer;
    return t.cells[static_cast<size_t>(layer) * cols_ + col];
}

float Layers::fraction(int col, int layer) const
{
    if (!usable() || col < 0 || col >= cols_ || layer <= 0) return -1;
    const float total = total_mm(col);
    if (total <= 0) return -1;
    const float before = done_mm(col, layer - 1);
    const float after = done_mm(col, layer);
    float f = (before + after) / 2 / total;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    return f;
}

int header_layers(const char *data, size_t n)
{
    constexpr std::string_view kKey = "; total layer number:";
    const std::string_view v(data, n);
    size_t p = v.find(kKey);
    if (p == std::string_view::npos) return 0;
    p += kKey.size();
    while (p < n && v[p] == ' ') p++;
    int r = 0;
    for (; p < n && v[p] >= '0' && v[p] <= '9'; p++) {
        r = r * 10 + (v[p] - '0');
        if (r > 1000000) return 0;
    }
    return p < n ? r : 0;   // cut off at the end: number may be incomplete
}

float share(const Layers *table, int col, const Span &s, bool *exact)
{
    *exact = true;
    if (!s.finished && !s.handed_over && s.counts_layers && s.to_layer == 0) return 0;
    if (table != nullptr && (s.finished || s.handed_over || s.to_layer > 0)) {
        const float from = s.from_layer > 0 ? table->fraction(col, s.from_layer) : 0;
        const float to = s.handed_over || !s.finished ? table->fraction(col, s.to_layer) : 1;
        return to > from ? to - from : 0;
    }
    *exact = false;
    return s.to_percent > s.from_percent ? static_cast<float>(s.to_percent - s.from_percent) / 100.0f : 0;
}

}  // namespace core::gcode
