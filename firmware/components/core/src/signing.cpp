#include "core/signing.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace core::signing {
namespace {
constexpr uint32_t kFunSignatureRequired = 0x20000000;   // bit 29 of "fun"
constexpr int64_t kFlag3AuthorizationOn = 0x10;          // bit 4 of "flag3"

int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
}  // namespace

const char *name(Need n)
{
    switch (n) {
    case Need::Signed: return "signed";
    case Need::Open: return "open";
    case Need::Unknown: break;
    }
    return "unknown";
}

Need from_fun(const char *fun)
{
    if (fun == nullptr) return Need::Unknown;
    if (fun[0] == '0' && (fun[1] == 'x' || fun[1] == 'X')) fun += 2;
    if (fun[0] == '\0') return Need::Unknown;
    uint32_t low = 0;   // the lower 32 bits are enough
    for (const char *c = fun; *c != '\0'; c++) {
        const int d = hex_digit(*c);
        if (d < 0) return Need::Unknown;
        low = (low << 4) | static_cast<uint32_t>(d);
    }
    return (low & kFunSignatureRequired) != 0 ? Need::Signed : Need::Open;
}

Need from_flag3(int64_t flag3)
{
    if (flag3 < 0) return Need::Unknown;
    return (flag3 & kFlag3AuthorizationOn) != 0 ? Need::Signed : Need::Open;
}

bool Tracker::set(Need n)
{
    return need_.exchange(n) != n;
}

bool Tracker::feed(const char *fun, const int64_t *flag3)
{
    if (fun != nullptr) {
        fun_ = from_fun(fun);
        if (fun_ != Need::Unknown) return set(fun_);
    }
    if (flag3 != nullptr && fun_ == Need::Unknown) {
        if (const Need n = from_flag3(*flag3); n != Need::Unknown) return set(n);
    }
    return false;
}

void Tracker::reset()
{
    fun_ = Need::Unknown;
    need_ = Need::Unknown;
}

bool cert_refused(int err, const char *reason)
{
    return err == kCertUnknown || (reason != nullptr && strstr(reason, "verify failed") != nullptr);
}

void Repeat::put(Item item)
{
    for (Item &i : items_) {
        if (i.seq >= 0 && item.group != kNone && i.group == item.group) i = {};
    }
    // Close the gaps; if all places are taken, the oldest one goes.
    std::stable_partition(items_.begin(), items_.end(), [](const Item &i) { return i.seq >= 0; });
    auto place = std::find_if(items_.begin(), items_.end(), [](const Item &i) { return i.seq < 0; });
    if (place == items_.end()) {
        std::move(items_.begin() + 1, items_.end(), items_.begin());
        place = items_.end() - 1;
    }
    *place = std::move(item);
}

void Repeat::sent(int seq, int group, std::string text, int64_t now)
{
    put({.seq = seq, .group = group, .first = now, .text = std::move(text)});
}

bool Repeat::refused(int seq, int64_t now)
{
    if (seq < 0) return false;
    for (Item &i : items_) {
        if (i.seq != seq) continue;
        if (i.rounds >= kRounds || now - i.first > kWithinS || now < i.first) {
            i = {};
            return false;
        }
        i.due = true;
        return true;
    }
    return false;
}

bool Repeat::take(Item &out)
{
    for (Item &i : items_) {
        if (i.seq < 0 || !i.due) continue;
        out = std::move(i);
        i = {};
        return true;
    }
    return false;
}

void Repeat::again(int seq, Item item)
{
    // Meanwhile a newer one of the same group was sent: that one counts.
    for (const Item &i : items_) {
        if (i.seq >= 0 && item.group != kNone && i.group == item.group) return;
    }
    item.seq = seq;
    item.rounds++;
    item.due = false;
    put(std::move(item));
}

}  // namespace core::signing
