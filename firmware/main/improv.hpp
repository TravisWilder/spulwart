// Setup over USB: the install page in the browser enters Wi-Fi right after the installation.
#pragma once

namespace improv {

// Listens on the USB console, only while no network is stored. Without a listener nothing happens.
void start();

}  // namespace improv
