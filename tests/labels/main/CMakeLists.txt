set(FW ../../../firmware/main)
idf_component_register(SRCS "test_main.cpp" "${FW}/labels.cpp" "${FW}/state.cpp"
                       INCLUDE_DIRS "." "${FW}"
                       REQUIRES core esp_event esp_http_client esp_timer heap mbedtls esp-tls)
