#include "core/jobctl.hpp"

#include <cstring>
#include <initializer_list>

namespace core::jobctl {

const char *name(Action a)
{
    switch (a) {
    case Action::Pause: return "pause";
    case Action::Resume: return "resume";
    case Action::Stop: return "stop";
    }
    return "";
}

bool parse(const char *text, Action &out)
{
    if (text == nullptr) return false;
    for (Action a : {Action::Pause, Action::Resume, Action::Stop}) {
        if (strcmp(text, name(a)) == 0) {
            out = a;
            return true;
        }
    }
    return false;
}

bool progressing(const char *state)
{
    return strcmp(state, "RUNNING") == 0 || strcmp(state, "PREPARE") == 0 || strcmp(state, "SLICING") == 0;
}

bool allowed(Action a, const char *state)
{
    switch (a) {
    case Action::Pause: return strcmp(state, "RUNNING") == 0;
    case Action::Resume: return strcmp(state, "PAUSE") == 0;
    case Action::Stop: return progressing(state) || strcmp(state, "PAUSE") == 0;
    }
    return false;
}

int64_t finish_at(int64_t now, int remaining_min, int64_t previous)
{
    if (now <= 0 || remaining_min < 0) return 0;
    const int64_t t = now + static_cast<int64_t>(remaining_min) * 60;
    const int64_t d = t > previous ? t - previous : previous - t;
    return previous != 0 && d < kKeepS ? previous : t;
}

}  // namespace core::jobctl
