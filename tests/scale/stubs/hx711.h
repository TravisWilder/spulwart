#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef struct { int unused; } hx711_t;
esp_err_t hx711_init(hx711_t *dev, int sck, int dout);
esp_err_t hx711_read_raw(hx711_t *dev, int32_t *raw);
