#include "core/cali.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace core::cali {
namespace {

template <size_t N>
void copy(char (&dst)[N], const char *src)
{
    snprintf(dst, N, "%s", src != nullptr ? src : "");
}

int32_t to_e6(JsonVariantConst v)
{
    const double d = v.is<const char *>() ? strtod(v.as<const char *>(), nullptr) : v.as<double>();
    return d > 0 && d < 10 ? static_cast<int32_t>(std::lround(d * 1e6)) : 0;
}

// The remembered name may be truncated.
bool same_name(const Row &r, const KChoice &c)
{
    const size_t n = strlen(c.name);
    return strncmp(r.name, c.name, n) == 0 && (r.name[n] == '\0' || n + 4 >= sizeof(c.name));
}

}  // namespace

char flow_of(const char *id) { return id != nullptr && strlen(id) >= 2 && id[1] >= 'A' && id[1] <= 'Z' ? id[1] : 'S'; }

void diameter_text(float d, char (&out)[5])
{
    out[0] = '\0';
    if (d > 0.05f && d < 9.95f) snprintf(out, sizeof(out), "%.1f", static_cast<double>(d));
}

bool Table::apply(JsonObjectConst p)
{
    const char *dia = p["nozzle_diameter"] | "";
    JsonArrayConst list = p["filaments"];
    if (*dia == '\0') return false;
    // "fail" with "Not find" (also "Cann't find.") means: no entries.
    const char *result = p["result"] | "success";
    if (strcasecmp(result, "success") != 0 && list.size() == 0 && strstr(p["reason"] | "", "find") == nullptr) return false;
    int n = 0;
    for (int i = 0; i < count_; i++) {
        if (strcmp(rows_[i].diameter, dia) != 0) rows_[n++] = rows_[i];
    }
    for (JsonObjectConst f : list) {
        if (n == kMax) break;
        Row r;
        r.idx = static_cast<int16_t>(f["cali_idx"] | static_cast<int>(kNone));
        if (r.idx < 0) continue;
        r.extruder = f["extruder_id"] | static_cast<uint8_t>(0);
        r.flow = flow_of(f["nozzle_id"] | "");
        copy(r.diameter, f["nozzle_diameter"] | dia);
        copy(r.filament, f["filament_id"] | "");
        copy(r.name, f["name"] | "");
        r.k_e6 = to_e6(f["k_value"]);
        rows_[n++] = r;
    }
    count_ = n;
    return true;
}

const Row *Table::find(const char *filament, const KChoice &c) const
{
    const Row *value = nullptr;
    for (int i = 0; i < count_; i++) {
        const Row &r = rows_[i];
        if (r.extruder != c.extruder || r.flow != c.flow || strcmp(r.diameter, c.diameter) != 0 ||
            strcmp(r.filament, filament) != 0) {
            continue;
        }
        const bool k = std::abs(r.k_e6 - c.k_e6) <= 500;   // 0.0005: the display rounds to 3 decimals
        if (k && same_name(r, c)) return &r;
        if (k && value == nullptr) value = &r;
    }
    return value;
}

const Row *Table::by_idx(int idx, const char *filament, int extruder) const
{
    const Row *any = nullptr;
    if (idx < 0) return nullptr;
    for (int i = 0; i < count_; i++) {
        const Row &r = rows_[i];
        if (r.idx != idx || strcmp(r.filament, filament) != 0) continue;
        if (extruder >= 0 && r.extruder == extruder) return &r;
        if (any == nullptr) any = &r;
    }
    return any;
}

int pick(const KChoice *k, int n, int printer, const Nozzle *mounted, int extruders, int slot_extruder, int current)
{
    int first = -1;
    for (int i = 0; i < n; i++) {
        const KChoice &c = k[i];
        if (c.printer != printer) continue;
        if (slot_extruder >= 0 && c.extruder != slot_extruder) continue;
        if (c.extruder < extruders && mounted[c.extruder].known()) {
            const Nozzle &m = mounted[c.extruder];
            if (strcmp(m.diameter, c.diameter) != 0 || (m.flow != 0 && m.flow != c.flow)) continue;
        }
        if (c.extruder == current) return i;
        if (first < 0) first = i;
    }
    return first;
}

int tray_id(int ams_id, int slot) { return ams_id < 128 ? ams_id * 4 + slot : ams_id; }

}  // namespace core::cali
