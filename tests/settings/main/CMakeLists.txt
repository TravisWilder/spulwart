set(FW ../../../firmware/main)
idf_component_register(SRCS "test_main.cpp" "${FW}/settings.cpp"
                       INCLUDE_DIRS "${FW}"
                       REQUIRES nvs_flash esp_partition mbedtls esp_hw_support)
# Otherwise the linker has already passed ESP-IDF's allocator when the crypto library asks for it.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,esp_mbedtls_mem_calloc")
