// Home Assistant over MQTT: Spulwart reports printer, active slot, slots, inventory
// and scale to the user's broker; Home Assistant creates the entities by itself
// through MQTT Discovery (core/ha.hpp). Reports only, no commands.
#pragma once

#include <cstdint>

namespace ha {

enum class Link : uint8_t { Off, WaitingForNetwork, Connecting, Connected, Error };

struct Status {
    Link link = Link::Off;
    char error[24] = {};        // "auth", "refused", "connect_failed", "dns" ...
    uint32_t published = 0;     // messages sent since boot
    uint32_t connects = 0;
    int64_t connected_since_us = 0;
    char node[24] = {};         // identifier in Home Assistant
    char base[24] = {};         // root of the topics
};

void start();                // costs memory only if a broker is configured
void reload();               // settings changed: reconnect, start or end the task
void remove_and_disable();   // remove entities from Home Assistant, then turn off
Status status();
const char *link_name(Link l);

}  // namespace ha
