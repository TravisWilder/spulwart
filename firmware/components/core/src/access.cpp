#include "core/access.hpp"

namespace core::access {
namespace {

constexpr Route kRoutes[] = {
    {"/api/status", false, Need::Read},
    {"/api/spools", false, Need::Read},
    {"/api/spools/export", false, Need::Read},
    {"/api/spool/suggest", false, Need::Read},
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
    {"/api/spool/store", true, Need::Write},
    {"/api/location/save", true, Need::Write},
    {"/api/location/delete", true, Need::Write},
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

}  // namespace core::access
