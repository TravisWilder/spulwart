// Wi-Fi, setup access point, mDNS and time.
#pragma once

#include <string>
#include <vector>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

namespace net {

// Starts Wi-Fi. With a stored network as a station; without one, or if the network has been
// unreachable for 60 s, additionally an access point for the setup.
esp_err_t start();

bool connected();
bool wait_connected(TickType_t timeout);

// Disconnects Wi-Fi right after the call and reconnects, again to the strongest access
// point. This happens by itself only if the signal is permanently weak (core/roam.hpp).
void reconnect();

// For the setup over USB (improv.cpp), only while no network is stored. Both block.
struct Network {
    char ssid[33] = {};
    int rssi = 0;
    bool locked = false;
};
// Networks in reach, every name once, the strongest first.
std::vector<Network> scan();
// Connects to a network and stores it if that works (within 25 s). The setup access point stays on until then.
bool try_network(const std::string &ssid, const std::string &password);

}  // namespace net
