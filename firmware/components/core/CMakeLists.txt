# Core logic without ESP-IDF dependencies (except for the PSRAM allocator on the device).
# Tested on the PC with tests/run.sh.
idf_component_register(
    SRCS "src/spool.cpp" "src/inventory.cpp" "src/pn532.cpp" "src/ndef.cpp" "src/zipdir.cpp" "src/slice_info.cpp" "src/job.cpp" "src/scale.cpp" "src/location.cpp" "src/hms.cpp" "src/bambu.cpp" "src/extruder.cpp" "src/ha.cpp" "src/gcode_layers.cpp" "src/pick.cpp" "src/filament.cpp" "src/ftp_list.cpp" "src/staging.cpp" "src/jobctl.cpp" "src/cali.cpp" "src/events.cpp" "src/bambu_rfid.cpp" "src/openprinttag.cpp" "src/access.cpp" "src/update.cpp" "src/light.cpp" "src/label.cpp" "src/roam.cpp" "src/plug.cpp" "src/empty_weight.cpp" "src/dry.cpp" "src/autodry.cpp" "src/night.cpp" "src/signing.cpp" "src/logring.cpp" "src/refill.cpp" "src/weigh.cpp" "src/health.cpp" "src/care.cpp" "src/improv.cpp" "src/enough.cpp" "src/crashloop.cpp" "src/changes.cpp" "src/history.cpp"
    INCLUDE_DIRS "include"
    REQUIRES bblanchon__arduinojson heap
)
