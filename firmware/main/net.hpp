// Wi-Fi, setup access point, mDNS and time.
#pragma once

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

}  // namespace net
