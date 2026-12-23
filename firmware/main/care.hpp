// Drying per spool (core/care.hpp) on the device: enters when the spools in an AMS were dried, whoever started
// it, and how long each one has been in dry air since.
//
// A task of its own (stack in PSRAM, never touches the flash: the inventory saves in its own task).
#pragma once

namespace care {

void start();

}  // namespace care
