#include "core/update.hpp"

#include <ArduinoJson.h>

namespace core::update {
namespace {

// Numbers of the version; false = invalid.
bool split(const std::string &v, uint32_t out[3])
{
    size_t i = 0;
    for (int part = 0; part < 3; part++) {
        size_t digits = 0;
        uint32_t n = 0;
        while (i < v.size() && v[i] >= '0' && v[i] <= '9') {
            n = n * 10 + static_cast<uint32_t>(v[i++] - '0');
            if (++digits > 5) return false;
        }
        if (digits == 0) return false;
        out[part] = n;
        if (part < 2 && (i >= v.size() || v[i++] != '.')) return false;
    }
    return i == v.size();
}

bool printable(const std::string &s, bool lines)
{
    for (char c : s) {
        if (static_cast<unsigned char>(c) < 0x20 && !(lines && c == '\n')) return false;
    }
    return true;
}

}  // namespace

bool valid_version(const std::string &v)
{
    uint32_t n[3];
    return split(v, n);
}

int compare(const std::string &a, const std::string &b)
{
    uint32_t x[3], y[3];
    const bool ax = split(a, x), by = split(b, y);
    if (!ax || !by) return static_cast<int>(ax) - static_cast<int>(by);
    for (int i = 0; i < 3; i++) {
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    }
    return 0;
}

bool parse(const std::string &json, uint32_t max_size, Manifest &out)
{
    JsonDocument doc;
    if (deserializeJson(doc, json) || !doc.is<JsonObject>()) return false;
    Manifest m;
    m.version = doc["version"] | "";
    m.url = doc["url"] | "";
    m.sha256 = doc["sha256"] | "";
    m.notes = doc["notes"] | "";
    m.signature = doc["signature"] | "";
    if (!doc["size"].is<uint32_t>()) return false;
    m.size = doc["size"];
    if (!valid_version(m.version) || m.url.empty() || m.size == 0 || m.size > max_size) return false;
    if (m.sha256.size() != 64 || m.signature.empty() || m.signature.size() > 120) return false;
    for (char c : m.sha256) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    if (m.notes.size() > 1000 || !printable(m.notes, true)) return false;
    out = m;
    return true;
}

std::string signed_text(const Manifest &m)
{
    return "spulwart-update-1\n" + m.version + "\n" + std::to_string(m.size) + "\n" + m.sha256 + "\n" + m.notes;
}

bool valid_url(const std::string &url)
{
    static const std::string kScheme = "https://";
    if (url.size() > 200 || url.compare(0, kScheme.size(), kScheme) != 0) return false;
    const size_t host_end = url.find('/', kScheme.size());
    const std::string host = url.substr(kScheme.size(), host_end == std::string::npos ? std::string::npos : host_end - kScheme.size());
    if (host.empty()) return false;
    for (char c : host) {   // this also excludes "name:password@"
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':')) return false;
    }
    for (char c : url) {
        if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7F) return false;
    }
    return true;
}

std::string resolve(const std::string &base, const std::string &ref)
{
    if (!valid_url(base) || ref.empty()) return "";
    std::string url;
    if (ref.find("://") != std::string::npos) {
        url = ref;
    } else {
        if (ref[0] == '/' || ref.find("..") != std::string::npos) return "";   // only in the same directory or below
        std::string dir = base.substr(0, base.find_first_of("?#"));
        const size_t slash = dir.rfind('/');
        dir = slash < 8 ? dir + "/" : dir.substr(0, slash + 1);
        url = dir + ref;
    }
    return valid_url(url) ? url : "";
}

}  // namespace core::update
