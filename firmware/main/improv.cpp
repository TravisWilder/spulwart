// Setup over USB with the open Improv protocol (packets: core/improv.hpp). The console of the ESP32-S3
// (USB Serial/JTAG) carries log lines and packets side by side. Runs only until a network is stored.
//
// Source: https://www.improv-wifi.com/serial/ and the ESP-IDF documentation of the USB Serial/JTAG console.
#include "improv.hpp"

#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/improv.hpp"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.hpp"
#include "state.hpp"

namespace improv {
namespace {

const char *TAG = "improv";
using namespace core::improv;

constexpr int64_t kStayUs = 10 * 60 * 1000000LL;   // still answers this long after connecting

// In one go and without changing line endings: log lines of other tasks stay outside of the packet.
void send(const std::string &packet)
{
    fflush(stdout);
    usb_serial_jtag_vfs_set_tx_line_endings(ESP_LINE_ENDINGS_LF);
    [[maybe_unused]] const ssize_t n = write(fileno(stdout), packet.data(), packet.size());
    usb_serial_jtag_vfs_set_tx_line_endings(ESP_LINE_ENDINGS_CRLF);
}

// Address for the button "Visit device". The code signs in to the first setup (web.cpp).
void send_address(uint8_t command)
{
    char url[64];
    state::read([&](const state::Common &s) {
        snprintf(url, sizeof(url), s.net.setup_code[0] ? "http://%s/#setup=%s" : "http://%s/", s.net.ip, s.net.setup_code);
        return 0;
    });
    send(result_packet(command, {url}));
}

void send_info(uint8_t command)
{
    // Not the name in the page's manifest: with the same name it would offer an update instead of a
    // first installation, which erases everything (installer/page.js, tools/install_page.py).
    char name[33];
    state::read([&](const state::Common &s) { strlcpy(name, s.net.ap_ssid, sizeof(name)); return 0; });
    send(result_packet(command, {"Spulwart (setup)", esp_app_get_description()->version, "ESP32-S3", name}));
}

void send_networks(uint8_t command)
{
    for (const net::Network &n : net::scan()) {
        char rssi[8];
        snprintf(rssi, sizeof(rssi), "%d", n.rssi);
        send(result_packet(command, {n.ssid, rssi, n.locked ? "YES" : "NO"}));
    }
    send(result_packet(command, {}));   // end of the list
}

void handle(Request &r)
{
    if (!r.valid) return send(error_packet(Error::BadPacket));
    switch (static_cast<Command>(r.command)) {
    case Command::GetState:
        send(state_packet(net::connected() ? State::Connected : State::Ready));
        if (net::connected()) send_address(r.command);
        break;
    case Command::GetInfo: send_info(r.command); break;
    case Command::Scan: send_networks(r.command); break;
    case Command::SetWifi: {
        send(error_packet(Error::None));
        send(state_packet(State::Connecting));
        const bool ok = net::connected() || net::try_network(r.ssid, r.password);
        r.password.assign(r.password.size(), '\0');
        ESP_LOGI(TAG, "Wi-Fi over USB: %s", ok ? "connected" : "not connected");   // neither name nor password
        if (ok) {
            send(state_packet(State::Connected));
            send_address(r.command);
        } else {
            send(error_packet(Error::CannotConnect));
            send(state_packet(State::Ready));
        }
        break;
    }
    default: send(error_packet(Error::UnknownCommand));
    }
}

void task(void *)
{
    static Reader reader;
    int64_t since = 0;   // connected since
    while (since == 0 || esp_timer_get_time() - since < kStayUs) {
        uint8_t buf[64];
        ssize_t n;
        while ((n = read(fileno(stdin), buf, sizeof(buf))) > 0) {
            Request r;
            for (ssize_t i = 0; i < n; i++) {
                if (reader.feed(buf[i], r)) handle(r);
            }
        }
        if (since == 0 && net::connected()) since = esp_timer_get_time();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    vTaskDelete(nullptr);
}

}  // namespace

void start()
{
    if (state::read([](const state::Common &s) { return s.net.sta_configured; })) return;
    usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_LF);   // no conversion, packets are binary
    // Internal stack: it stores the network in NVS.
    if (xTaskCreate(task, "improv", 5120, nullptr, 3, nullptr) != pdPASS) ESP_LOGW(TAG, "Task not started");
}

}  // namespace improv
