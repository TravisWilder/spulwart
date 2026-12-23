// Hardware layer for the WT32-SC01 Plus. The only place with pin numbers.
#pragma once

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Display: ST7796, 320x480, 8-bit parallel bus (Intel 8080)
#define BOARD_LCD_H_RES        320
#define BOARD_LCD_V_RES        480
#define BOARD_LCD_PIXEL_HZ     (20 * 1000 * 1000)
#define BOARD_PIN_LCD_D0       9
#define BOARD_PIN_LCD_D1       46
#define BOARD_PIN_LCD_D2       3
#define BOARD_PIN_LCD_D3       8
#define BOARD_PIN_LCD_D4       18
#define BOARD_PIN_LCD_D5       17
#define BOARD_PIN_LCD_D6       16
#define BOARD_PIN_LCD_D7       15
#define BOARD_PIN_LCD_WR       47
#define BOARD_PIN_LCD_DC       0
#define BOARD_PIN_LCD_RST      4
#define BOARD_PIN_LCD_TE       48
#define BOARD_PIN_LCD_BL       45

// --- Touch: FT6336U (FT5x06 compatible), I2C
#define BOARD_PIN_TOUCH_SDA    6
#define BOARD_PIN_TOUCH_SCL    5
#define BOARD_PIN_TOUCH_INT    7
#define BOARD_TOUCH_I2C_HZ     400000

// --- microSD: SPI (optional, only for backup and import/export)
#define BOARD_PIN_SD_CS        41
#define BOARD_PIN_SD_MOSI      40
#define BOARD_PIN_SD_CLK       39
#define BOARD_PIN_SD_MISO      38

// --- Extension connector (8 pins): PN532 over SPI. Same pinout as the Duo build,
//     so that the existing wiring fits. Check before the first hardware test.
#define BOARD_PIN_NFC_CS       10
#define BOARD_PIN_NFC_MOSI     11
#define BOARD_PIN_NFC_MISO     12
#define BOARD_PIN_NFC_SCK      13
#define BOARD_PIN_NFC_IRQ      14
#define BOARD_PIN_EXT_SPARE    21

// --- Debug connector (7 pins): HX711 on the UART0 pins (the console runs over USB)
#define BOARD_PIN_SCALE_SCK    43
#define BOARD_PIN_SCALE_DOUT   44

// Start display, backlight, touch and LVGL. Landscape 480x320.
esp_err_t board_display_init(lv_display_t **out_display);

// Backlight brightness in percent (0..100).
#define BOARD_BACKLIGHT_PERCENT 80   // default until the setting has been read
esp_err_t board_backlight_set(int percent);

// Mount the microSD card (FAT) at base_path. Never formats. Returns an error if there is
// no card or it cannot be read.
esp_err_t board_sd_mount(const char *base_path);

#ifdef __cplusplus
}
#endif
