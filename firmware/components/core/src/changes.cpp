#include "core/changes.hpp"

#include <algorithm>

namespace core {

void Changes::note(uint32_t generation, uint32_t spool)
{
    if (generation != last_ + 1) count_ = 0;   // a gap: what lies before it is not known
    last_ = generation;
    spool_[next_] = spool;
    next_ = (next_ + 1) % kKeep;
    count_ = std::min(count_ + 1, kKeep);
}

void Changes::note_all(uint32_t generation)
{
    last_ = generation;
    count_ = 0;
}

bool Changes::since(uint32_t since, std::vector<uint32_t> &spools) const
{
    spools.clear();
    if (since > last_ || last_ - since > count_) return false;
    for (size_t back = last_ - since; back > 0; back--) {
        const uint32_t id = spool_[(next_ + kKeep - back) % kKeep];
        if (id != 0 && std::find(spools.begin(), spools.end(), id) == spools.end()) spools.push_back(id);
    }
    return true;
}

}  // namespace core
