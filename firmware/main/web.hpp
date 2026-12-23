// Web UI and API (HTTP, port 80).
#pragma once

#include "esp_err.h"

namespace web {

esp_err_t start();

// true if the partition table is our own (update by upload allowed).
bool own_layout();

}  // namespace web
