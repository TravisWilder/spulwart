// Shelf light: lights up the place of a spool on the shelf (WLED on the network, core/light.hpp).
//
// A separate task talks to WLED; callers never wait. After a few seconds it restores
// the previous state. Without a configured address nothing happens.
#pragma once

#include <cstdint>
#include <string>

#include "core/light.hpp"

namespace light {

struct Config {
    std::string host;        // empty = off
    int brightness = 60;     // percent, 1..100
    int seconds = 20;        // how long it stays lit, 3..300
};
bool valid(const Config &c);

void start();                          // reads NVS
Config config();
void configure(const Config &c);       // saves and queries WLED once (NVS: only tasks with an internal stack)
bool enabled();

enum class Why : uint8_t {
    Find,    // it is here: white
    Store    // it belongs here: green
};
// Show the place of the spool; false = off, or spool without a location with LEDs.
bool show_spool(uint32_t spool, Why why);
bool show_location(const char *name, uint16_t place, Why why);
bool show(const core::light::Range &r, Why why);
void off();

struct Status {
    bool lit = false;
    int leds = 0;                  // according to WLED, 0 = not reached yet
    const char *error = "";        // light_connect, light_answer, light_range; "" = OK
};
Status status();

}  // namespace light
