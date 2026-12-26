// Prints labels through Home Assistant: hands the finished label (core/label.hpp) to a webhook of the
// user's Home Assistant, whose automation passes it on to the label printer (niimbot.print).
//
// A separate task sends; callers never wait. "Sent" is not "printed": Home Assistant only confirms that it
// got the label. The ID in the address of the webhook is a secret: whoever knows it can print. It is never
// returned and never logged.
#pragma once

#include <cstdint>
#include <string>

#include "core/label.hpp"

namespace labels {

void start();                              // reads NVS
bool enabled();                            // an address is stored (never in safe mode)
bool url_set();
std::string host();                        // the address without the ID: "192.0.2.10:8123", with http(s):// if entered
// Empty = off. NVS: only tasks with an internal stack, here and in set_format.
std::string with_id(const std::string &url);   // only an address was entered: with the stored ID, else unchanged
bool set_url(const std::string &url);

// Size and fields, chosen in the browser; the display prints with them, too.
core::label::Format format();
void set_format(const core::label::Format &f);

enum class Order : uint8_t {
    Ok,       // the task sends it
    Off,      // no address stored
    Busy,     // the order before is still on its way
    Failed    // out of memory
};
// At most core::label::kMaxSpools spools; one that no longer exists is left out.
Order print(const uint32_t *spools, int count, int copies);
Order print_test();

struct Status {
    bool busy = false;
    uint32_t seq = 0;          // goes up with every order that has ended
    int sent = 0, total = 0;   // labels of the last order
    const char *error = "";    // label_connect: not reachable, label_answer: refused; "" = OK
};
Status status();

}  // namespace labels
