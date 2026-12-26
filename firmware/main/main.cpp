// Spulwart: startup order of the services. Overview: README.md.
#include <cstdint>
#include <string>

#include "ams.hpp"
#include "scale.hpp"
#include "updater.hpp"
#include "usage.hpp"
#include "backup.hpp"
#include "care.hpp"
#include "crash.hpp"
#include "diag.hpp"
#include "events.hpp"
#include "ha.hpp"
#include "board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "i18n.hpp"
#include "improv.hpp"
#include "inventory.hpp"
#include "labels.hpp"
#include "light.hpp"
#include "net.hpp"
#include "nfc.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "safemode.hpp"
#include "psa/crypto.h"
#include "settings.hpp"
#include "slotset.hpp"
#include "staging.hpp"
#include "state.hpp"
#include "ui.hpp"
#include "web.hpp"
#include "weblog.hpp"

namespace {

const char *TAG = "main";

// Free internal RAM after every startup step (Wi-Fi and TLS need it), also in /api/diag.
void heap_mark(const char *step) { diag::mark(step); }

// After an update the new firmware starts "on trial". It is considered good
// as soon as Wi-Fi is connected or the setup access point is running.
// Otherwise restart after 120 s; the bootloader then returns to the old firmware.
void confirm_update_task(void *)
{
    for (int i = 0; i < 120; i++) {
        // Without copying the state: this task's stack is small.
        const bool ok = state::read([](const state::Common &s) {
            return s.net.sta_connected || (s.net.ap_active && !s.net.sta_configured);
        });
        if (ok) {
            esp_ota_mark_app_valid_cancel_rollback();
            events::add(events::Kind::UpdateOk, {.text = esp_app_get_description()->version});
            ESP_LOGI(TAG, "New firmware confirmed");
            vTaskDelete(nullptr);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGE(TAG, "New firmware not confirmed, returning to the old one");
    esp_restart();
}

// Reason of the last restart for the event list.
const char *reset_text()
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power_on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_USB: return "usb";
    default: return "other";
    }
}

}  // namespace

extern "C" void app_main()
{
    weblog::start();   // first, so that the log of the startup is kept
    diag::start();
    safemode::start();
    const bool safe = safemode::active();   // the services that are not needed then stay off
    heap_mark("app_main");
    ESP_ERROR_CHECK(psa_crypto_init() == PSA_SUCCESS ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(settings::init());
    heap_mark("settings");
    // TCP/IP before all services: opening a connection before that crashes lwIP
    // (0.31.0: smart plug query at boot, after which the device kept restarting endlessly).
    ESP_ERROR_CHECK(esp_netif_init());
    if (!safe) backup::start();   // before the settings are first read (restore)
    heap_mark("backup");
    inv::start();
    inv::block_numbers([](std::vector<uint32_t> &out) {
        usage::spools(out);
        ams::spools(out);
        out.push_back(staging::info().spool);
        state::read([&](const state::Common &s) { out.insert(out.end(), {s.scale.target, s.scale.booked}); });
    });
    heap_mark("inventory");
    ams::start();
    slotset::resume();
    if (!safe) usage::start();
    light::start();
    labels::start();
    heap_mark("usage");
    crash::start();
    events::add(events::Kind::Boot, {.text = reset_text()});

    const std::string lang = settings::get_str(settings::kLanguage, "de");
    i18n::set_lang(i18n::parse(lang.c_str()));
    state::update([&](state::Common &s) { strlcpy(s.lang, i18n::code(i18n::lang()), sizeof(s.lang)); });

    lv_display_t *display = nullptr;
    ESP_ERROR_CHECK(board_display_init(&display));
    if (lvgl_port_lock(0)) {
        safe ? ui::start_safe(display) : ui::start(display);
        lvgl_port_unlock();
    }
    heap_mark("display");

    // Scale, plugs and printer load their settings in safe mode too (else saving would overwrite them), but
    // start no task then. Stack of the scale in PSRAM: it never accesses the flash.
    scale::start();
    heap_mark("scale");
    if (!safe) nfc::start();
    heap_mark("nfc");
    ESP_ERROR_CHECK(net::start());
    heap_mark("net");
    plug::start();   // queries the smart plug right away
    ESP_ERROR_CHECK(web::start());
    if (!safe) improv::start();   // Wi-Fi over USB, only while no network is stored
    updater::start();   // looks for a new version once a day
    heap_mark("web");
    printer::start();
    if (!safe) {
        care::start();
        ha::start();
    }
    heap_mark("printer");

    esp_ota_img_states_t ota_state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &ota_state) == ESP_OK &&
        ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
        xTaskCreate(confirm_update_task, "ota_confirm", 3072, nullptr, 3, nullptr);
    }
    ESP_LOGI(TAG, "Spulwart %s running (%s)", esp_app_get_description()->version,
             web::own_layout() ? "own partitions" : "foreign partitions, updates blocked");
}
