idf_component_register(
    SRCS "hx711.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_gpio esp_rom
)
