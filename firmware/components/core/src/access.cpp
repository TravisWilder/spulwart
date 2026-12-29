#include "core/access.hpp"

namespace core::access {
namespace {

constexpr Route kRoutes[] = {
    {"/api/status", false, Need::Read},
    {"/api/spools", false, Need::Read},
    {"/api/spools/export", false, Need::Read},
    {"/api/spool/suggest", false, Need::Read},
    {"/api/spool/history", false, Need::Read},
    {"/api/locations", false, Need::Read},
    {"/api/ams", false, Need::Read},
    {"/api/usage", false, Need::Read},
    {"/api/scale", false, Need::Read},
    {"/api/nfc", false, Need::Read},
    {"/api/events", false, Need::Read},
    {"/api/spool/save", true, Need::Write},
    {"/api/spool/delete", true, Need::Write},
    {"/api/spool/duplicate", true, Need::Write},
    {"/api/spool/split", true, Need::Write},
    {"/api/spool/fill_empty", true, Need::Write},
    {"/api/spool/store", true, Need::Write},
    {"/api/location/save", true, Need::Write},
    {"/api/location/delete", true, Need::Write},
    {"/api/location/order", true, Need::Write},
    {"/api/ams/assign", true, Need::Write},
    {"/api/scale/tare", true, Need::Write},
};

}  // namespace

const Route *routes(size_t &count)
{
    count = sizeof(kRoutes) / sizeof(kRoutes[0]);
    return kRoutes;
}

Need need_for(std::string_view uri, bool post)
{
    const std::string_view path = uri.substr(0, uri.find('?'));
    for (const Route &r : kRoutes) {
        if (r.post == post && path == r.path) return r.need;
    }
    return Need::Never;
}

bool allowed(std::string_view uri, bool post, bool key_may_write)
{
    switch (need_for(uri, post)) {
    case Need::Read: return true;
    case Need::Write: return key_may_write;
    case Need::Never: break;
    }
    return false;
}

bool valid_token(std::string_view t)
{
    if (t.size() != kTokenLen || t.substr(0, 4) != "swk_") return false;
    for (char c : t.substr(4)) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

std::string_view bearer(std::string_view h)
{
    static constexpr std::string_view kScheme = "bearer ";
    if (h.size() < kScheme.size()) return {};
    for (size_t i = 0; i < kScheme.size(); i++) {
        const char c = h[i] >= 'A' && h[i] <= 'Z' ? static_cast<char>(h[i] + 32) : h[i];
        if (c != kScheme[i]) return {};
    }
    h.remove_prefix(kScheme.size());
    while (!h.empty() && h.front() == ' ') h.remove_prefix(1);
    while (!h.empty() && h.back() == ' ') h.remove_suffix(1);
    return valid_token(h) ? h : std::string_view{};
}

bool valid_name(std::string_view n)
{
    if (n.empty() || n.size() > kNameMax || n.front() == ' ' || n.back() == ' ') return false;
    for (char c : n) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) return false;
    }
    return true;
}

bool LoginGuard::blocked(uint32_t who, int64_t now_ms) const
{
    if (now_ms < all_until_) return true;
    if (who == 0) who = 1;
    for (const Sender &e : senders_) {
        if (e.who == who) return now_ms < e.until;
    }
    return false;
}

void LoginGuard::failed(uint32_t who, int64_t now_ms)
{
    if (who == 0) who = 1;
    Sender *e = nullptr;
    for (Sender &x : senders_) {
        if (x.who == who) e = &x;
    }
    if (e == nullptr) {   // a free place, otherwise the one whose last failure is the longest ago
        e = &senders_[0];
        for (Sender &x : senders_) {
            if (x.who == 0) {
                e = &x;
                break;
            }
            if (x.last < e->last) e = &x;
        }
        *e = {};
        e->who = who;
    }
    if (now_ms - e->last > kForgetMs) e->failed = 0;
    if (e->failed < 7) e->failed++;
    const int wait_s = (1 << e->failed) < kMaxWaitS ? (1 << e->failed) : kMaxWaitS;
    e->until = now_ms + wait_s * 1000LL;
    e->last = now_ms;
    if (++all_failed_ >= kAllAfter) {
        all_failed_ = kAllAfter;
        all_until_ = now_ms + kAllWaitS * 1000LL;
    }
}

void LoginGuard::passed(uint32_t who)
{
    if (who == 0) who = 1;
    for (Sender &e : senders_) {
        if (e.who == who) e = {};
    }
    all_failed_ = 0;
}

}  // namespace core::access
