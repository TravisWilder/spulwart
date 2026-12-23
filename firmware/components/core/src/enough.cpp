#include "core/enough.hpp"

#include <algorithm>
#include <cmath>

namespace core::enough {
namespace {

const Stock *stock_in(const Stock *stock, int n, uint16_t slot)
{
    for (int i = 0; i < n; i++) {
        if (stock[i].content.slot == slot) return &stock[i];
    }
    return nullptr;
}

// Demand on the spool of line i in the whole print; < 0 = unknown or no longer in use.
float demand(const Demand *lines, int n, int i)
{
    float g = lines[i].grams;
    if (g < 0) return -1;
    for (int k = 0; k < n; k++) {
        if (k == i || lines[k].filament != lines[i].filament) continue;
        if (k > i) return -1;          // another spool has taken over
        g -= lines[k].used;            // what the spools before have given
    }
    return std::max(g, 0.0f);
}

}  // namespace

int check(const Demand *lines, int line_count, const Stock *stock, int stock_count, Short (&out)[kMax])
{
    int count = 0;
    for (int i = 0; i < line_count; i++) {
        const uint32_t spool = lines[i].spool;
        if (spool == 0 || demand(lines, line_count, i) < 0) continue;
        bool seen = false;             // one spool can supply several filaments of the job
        float need = 0;
        for (int k = 0; k < line_count; k++) {
            if (lines[k].spool != spool) continue;
            const float g = demand(lines, line_count, k);
            if (g < 0) continue;
            seen |= k < i;
            need += g;
        }
        const Stock *own = stock_in(stock, stock_count, lines[i].slot);
        if (seen || own == nullptr || own->left_g < 0) continue;
        const int32_t missing = static_cast<int32_t>(std::ceil(need)) - own->left_g;
        if (missing <= 0) continue;
        Short s{spool, lines[i].slot, missing, 0};
        for (int k = 0; k < stock_count; k++) {
            const Stock &o = stock[k];
            if (o.left_g <= 0 || o.spool == spool || !refill::same_filament(o.content, own->content)) continue;
            const bool used = std::any_of(lines, lines + line_count, [&](const Demand &d) { return d.slot == o.content.slot; });
            if (!used) s.reserve_g += o.left_g;
        }
        if (count < kMax) out[count++] = s;
    }
    std::stable_sort(out, out + count, [](const Short &a, const Short &b) { return a.refill_helps() < b.refill_helps(); });
    return count;
}

}  // namespace core::enough
