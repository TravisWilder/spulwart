#include "hx711.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "hx711";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

esp_err_t hx711_init(hx711_t *dev, int pin_sck, int pin_dout)
{
    dev->pin_sck = pin_sck;
    dev->pin_dout = pin_dout;

    const gpio_config_t out = {
        .pin_bit_mask = 1ULL << pin_sck,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "sck");
    const gpio_config_t in = {
        .pin_bit_mask = 1ULL << pin_dout,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&in), TAG, "dout");
    return gpio_set_level(pin_sck, 0);
}

bool hx711_ready(const hx711_t *dev)
{
    return gpio_get_level(dev->pin_dout) == 0;
}

esp_err_t hx711_read_raw(const hx711_t *dev, int32_t *raw)
{
    if (!hx711_ready(dev)) {
        return ESP_ERR_TIMEOUT;
    }

    // The clock must never stay high for longer than 60 µs, otherwise the HX711 powers down.
    // The 25 clock pulses take about 50 µs and therefore run without interruption.
    uint32_t value = 0;
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < 24; i++) {
        gpio_set_level(dev->pin_sck, 1);
        esp_rom_delay_us(1);
        value = (value << 1) | (uint32_t)gpio_get_level(dev->pin_dout);
        gpio_set_level(dev->pin_sck, 0);
        esp_rom_delay_us(1);
    }
    // 25th pulse: next measurement again on channel A with gain 128.
    gpio_set_level(dev->pin_sck, 1);
    esp_rom_delay_us(1);
    gpio_set_level(dev->pin_sck, 0);
    portEXIT_CRITICAL(&s_lock);

    if (value & 0x800000u) {
        value |= 0xFF000000u;
    }
    *raw = (int32_t)value;
    return ESP_OK;
}
