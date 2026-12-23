idf_component_register(
    SRCS "board.c" "sdcard.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_lcd
                  esp_lcd_st7796 esp_lcd_touch_ft5x06 esp_lvgl_port
                  esp_driver_spi esp_driver_sdspi sdmmc fatfs
)
