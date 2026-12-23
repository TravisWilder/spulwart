#include "spooltypes.hpp"

#include <cstdio>
#include <string>

#include "inventory.hpp"
#include "json_alloc.hpp"

namespace spooltypes {

std::vector<core::weigh::Empty> list(size_t max)
{
    std::vector<core::weigh::Empty> out;
    if (FILE *f = fopen("/data/web_spooltypes.json", "rb")) {
        std::string text;
        char buf[256];
        size_t n;
        while (text.size() < 24 * 1024 && (n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
        fclose(f);
        JsonDocument doc(json_alloc());
        if (!deserializeJson(doc, text)) out = core::weigh::from_types(doc["types"], max);
    }
    inv::read([&](const core::Inventory &inv) {
        for (const core::weigh::Empty &e : core::weigh::empties(inv, max)) {
            if (out.size() < max) out.push_back(e);
        }
    });
    return out;
}

}  // namespace spooltypes
