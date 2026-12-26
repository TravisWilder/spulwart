// Which spools were changed lately: an open browser page then fetches only these instead of the whole
// inventory. Every change has a number, one higher than the one before (the generation of the inventory).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace core {

class Changes {
public:
    static constexpr size_t kKeep = 64;   // changes; whoever is further behind fetches everything

    // Change number `generation` concerned this spool; 0 = none (a storage location, for example).
    void note(uint32_t generation, uint32_t spool);
    // Any spool may have changed (import, a location was renamed).
    void note_all(uint32_t generation);
    // Spools changed or removed after `since`, each once. false = not known any more, or never a number of this run.
    bool since(uint32_t since, std::vector<uint32_t> &spools) const;

private:
    uint32_t last_ = 0;     // number of the latest change
    size_t count_ = 0;      // changes before it, itself included, that are still known
    uint32_t spool_[kKeep] = {};
    size_t next_ = 0;
};

}  // namespace core
