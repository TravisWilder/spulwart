#include "core/plug.hpp"

#include <algorithm>
#include <cstring>

#include "core/jobctl.hpp"

namespace core::plug {

bool parse_device(JsonObjectConst s, Device &out)
{
    out = {};
    if (const int gen = s["gen"] | 0; gen >= 2) {
        out.api = Api::Rpc;
        out.auth = s["auth_en"] | false;
        return true;
    }
    // Gen1 does not state a generation, but always the model and "auth".
    if (!s["type"].is<const char *>() || !s["auth"].is<bool>()) return false;
    out.api = Api::Gen1;
    out.auth = s["auth"];
    return true;
}

const char *status_path(Api a) { return a == Api::Gen1 ? "/status" : "/rpc/Switch.GetStatus?id=0"; }

const char *switch_path(Api a, bool on)
{
    if (a == Api::Gen1) return on ? "/relay/0?turn=on" : "/relay/0?turn=off";
    return on ? "/rpc/Switch.Set?id=0&on=true" : "/rpc/Switch.Set?id=0&on=false";
}

void status_filter(Api a, JsonDocument &f)
{
    if (a == Api::Gen1) {
        f["relays"][0]["ison"] = f["relays"][0]["overpower"] = true;
        f["meters"][0]["power"] = true;
        f["overtemperature"] = true;
    } else {
        f["output"] = f["apower"] = f["errors"] = true;
    }
}

bool parse_status(Api a, JsonObjectConst st, Reading &out)
{
    out = {};
    if (a == Api::Gen1) {
        JsonObjectConst r = st["relays"][0];
        if (!r["ison"].is<bool>()) return false;
        out.on = r["ison"];
        out.watts = st["meters"][0]["power"] | -1.0f;
        out.fault = (r["overpower"] | false) || (st["overtemperature"] | false);
        return true;
    }
    if (!st["output"].is<bool>()) return false;
    out.on = st["output"];
    out.watts = st["apower"] | -1.0f;
    out.fault = st["errors"].as<JsonArrayConst>().size() > 0;
    return true;
}

std::string clean_host(const std::string &text)
{
    size_t a = text.find_first_not_of(" \t"), b = text.find_last_not_of(" \t/");
    if (a == std::string::npos || b == std::string::npos || b < a) return "";
    std::string h = text.substr(a, b - a + 1);
    if (h.rfind("http://", 0) == 0) h.erase(0, 7);
    return h;
}

bool working(const char *job) { return jobctl::progressing(job) || strcmp(job, "PAUSE") == 0; }

Block off_block(const View &v)
{
    if (!v.online) return Block::None;
    if (v.updating) return Block::Updating;
    if (working(v.job)) return Block::Printing;
    if (v.job[0] == '\0' || v.nozzle_c < 0) return Block::Unknown;
    if (v.nozzle_c >= kCoolC) return Block::Hot;
    return v.drying ? Block::Drying : Block::None;
}

const char *block_name(Block b)
{
    switch (b) {
    case Block::None: break;
    case Block::Printing: return "printing";
    case Block::Hot: return "hot";
    case Block::Drying: return "drying";
    case Block::Updating: return "updating";
    case Block::Unknown: return "unknown";
    }
    return "";
}

void AutoOff::arm(const View &v)
{
    disarm();
    state_ = v.online && v.job[0] != '\0' && !working(v.job) ? State::WaitCool : State::WaitEnd;
}

bool AutoOff::step(const View &v, bool socket_on, int64_t now_s)
{
    if (state_ == State::Off) return false;
    if (!socket_on) {   // done, or switched off by hand
        disarm();
        return false;
    }
    // Nothing is decided without a report: the printer might still be printing.
    if (!v.online || v.job[0] == '\0') {
        cool_since_ = -1;
        return false;
    }
    const bool busy = working(v.job);
    if (state_ == State::WaitEnd) {
        if (busy) return false;
        state_ = State::WaitCool;
    } else if (busy) {
        disarm();
        return false;
    }
    if (off_block(v) != Block::None || v.dry_more) {
        cool_since_ = -1;
        return false;
    }
    if (cool_since_ < 0) cool_since_ = now_s;
    return now_s - cool_since_ >= kCoolS;
}

const char *state_name(AutoOff::State s)
{
    switch (s) {
    case AutoOff::State::Off: break;
    case AutoOff::State::WaitEnd: return "wait_end";
    case AutoOff::State::WaitCool: return "wait_cool";
    }
    return "off";
}

int temp_from_packed(int64_t raw)
{
    if (raw < 0) return kUnknownC;
    const int c = static_cast<int>(raw & 0xFFFF);
    return c > 600 ? kUnknownC : c;
}

int target_from_packed(int64_t raw)
{
    return raw < 0 ? 0 : std::max(temp_from_packed((raw >> 16) & 0xFFFF), 0);
}

int temp_from_plain(float c)
{
    return c >= 0 && c < 1e9f ? temp_from_packed(static_cast<int64_t>(c)) : kUnknownC;
}

bool updating(const char *s)
{
    for (const char *k : {"DOWNLOAD", "FLASH", "UPGRADING"}) {
        if (strstr(s, k) != nullptr) return true;
    }
    return false;
}

}  // namespace core::plug
