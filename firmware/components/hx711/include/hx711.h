// HX711 (24-bit load cell amplifier), channel A, gain 128.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int pin_sck;
    int pin_dout;
} hx711_t;

esp_err_t hx711_init(hx711_t *dev, int pin_sck, int pin_dout);

// true as soon as a new reading is available (DOUT is low then).
bool hx711_ready(const hx711_t *dev);

// Reads one raw value (signed, 24 bits). ESP_ERR_TIMEOUT if no reading is available.
esp_err_t hx711_read_raw(const hx711_t *dev, int32_t *raw);

#ifdef __cplusplus
}
#endif
