idf_component_register(
    SRCS "main.cpp" "settings.cpp" "state.cpp" "i18n.cpp" "net.cpp" "printer.cpp" "web.cpp" "ui.cpp" "backup.cpp" "inventory.cpp" "web_inventory.cpp" "web_sd.cpp" "nfc.cpp" "web_nfc.cpp" "ams.cpp" "slotset.cpp" "cali.cpp" "web_cali.cpp" "web_store.cpp" "staging.cpp" "bambu.cpp" "web_ams.cpp" "ftps.cpp" "printjob.cpp" "web_printer.cpp" "web_printers.cpp" "light.cpp" "web_light.cpp" "labels.cpp" "web_label.cpp" "plug.cpp" "web_plug.cpp" "autodry.cpp" "web_drying.cpp" "usage.cpp" "scale.cpp" "web_scale.cpp" "ha.cpp" "web_ha.cpp" "diag.cpp" "crash.cpp" "safemode.cpp" "events.cpp" "web_events.cpp" "apikeys.cpp" "https.cpp" "ota.cpp" "updater.cpp" "web_access.cpp" "web_update.cpp" "weblog.cpp" "spooltypes.cpp" "care.cpp" "history.cpp" "web_log.cpp" "improv.cpp"
         "fonts/sw_font_14.c" "fonts/sw_font_20.c" "fonts/sw_font_28.c" "fonts/sw_digits_48.c"
    INCLUDE_DIRS "."
    EMBED_FILES "web/index.html.gz"   # from webapp/, built by docker/run.sh
                "web/licenses.txt.gz" # from THIRD-PARTY.txt, compressed by docker/run.sh
                "web/icon.png"        # from tools/gen_icon.py
                "web/inter.woff2"     # from tools/gen_webfont.sh
                "web/openapi.json"    # from tools/gen_openapi.py
    PRIV_REQUIRES board hx711 core joltwallet__littlefs esp_app_format bootloader_support app_update esp_partition esp_wifi esp_netif esp_event
                  esp_timer esp_http_server esp_https_server esp_http_client nvs_flash mbedtls efuse esp_hw_support
                  esp_driver_spi esp_driver_gpio esp_driver_usb_serial_jtag esp_rom lwip spi_flash esp_system
)
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")   # crash.cpp

# The web server answers every request on one stack of 10 KB: a function that needs a large part of it
# is a warning (and with it a failed test, tests/all.sh). Large objects go into the PSRAM (psram.hpp).
file(GLOB web_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/web*.cpp")
set_source_files_properties(${web_sources} PROPERTIES COMPILE_OPTIONS "-Wframe-larger-than=1536")
