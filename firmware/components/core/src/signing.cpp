#include "core/signing.hpp"

#include <cstring>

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

}  // namespace core::signing
