set(FW ../../../firmware/main)
idf_component_register(SRCS "test_main.cpp" "${FW}/plug.cpp" "${FW}/state.cpp"
                       INCLUDE_DIRS "." "${FW}"
                       REQUIRES core esp_event esp_http_client esp_timer heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -include ${CMAKE_CURRENT_LIST_DIR}/fast_clock.h)
