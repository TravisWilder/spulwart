// Shared helpers of the web API (defined in web.cpp).
#pragma once

#include <string>

#include <ArduinoJson.h>

#include "esp_http_server.h"

namespace web::internal {

// This many timeouts (cfg.recv_wait_timeout, 15 s) without a single byte count as a lost connection.
// Without a limit the device would wait forever if Wi-Fi drops in the middle of an upload.
inline constexpr int kMaxSilent = 4;

esp_err_t send_json(httpd_req_t *req, const JsonDocument &doc);
esp_err_t send_error(httpd_req_t *req, const char *status, const char *code);
esp_err_t send_ok(httpd_req_t *req);
bool read_body(httpd_req_t *req, std::string &body, size_t max_len);
bool same_origin_post(httpd_req_t *req);
bool authorized(httpd_req_t *req);
// Job control: only when signed in. With web access without a password, only after it has been
// explicitly allowed using the password.
bool may_control(httpd_req_t *req);
esp_err_t deny(httpd_req_t *req);
bool signed_in(httpd_req_t *req);   // browser signed in with the password (also in open mode)
// Checks the password with an increasing delay; false: response has already been sent (result).
bool password_ok(httpd_req_t *req, const std::string &password, const char *wrong_status, esp_err_t &result);
// Printer meant by the request: ?printer=n (from 0), the first one if omitted. -1 = not a valid number.
int printer_arg(httpd_req_t *req);
// Summary of all printers that are set up, so that the web app can switch between them.
void put_printers(JsonArray list);
void register_light(httpd_handle_t server);
// Labels through Home Assistant (web_label.cpp).
void register_label(httpd_handle_t server);
// Smart plug of the printer (web_plug.cpp); put_plug writes nothing if none is set up.
void register_plug(httpd_handle_t server);
void put_plug(JsonObject out, int printer, int unit = -1);   // unit: AMS HT, otherwise the plug of the printer
// Automatic drying (web_drying.cpp); put_autodry adds to the printer in /api/status, after its "units".
void register_drying(httpd_handle_t server);
void put_autodry(JsonObject printer, int index);
bool secure();                      // does the web UI run over HTTPS?
void schedule_restart();
void add_route(httpd_handle_t server, const char *uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t *));

// Registers the inventory routes (web_inventory.cpp).
void register_inventory(httpd_handle_t server);
// Read-only access to the SD card (web_sd.cpp).
void register_sd(httpd_handle_t server);
// NFC reader (web_nfc.cpp).
void register_nfc(httpd_handle_t server);
// Slots and assigned spools (web_ams.cpp).
void register_ams(httpd_handle_t server);
// Diagnostics: printer report, files on the printer (web_printer.cpp).
void register_printer(httpd_handle_t server);
// List of printers: create, change, remove (web_printers.cpp).
void register_printers(httpd_handle_t server);
// Scale (web_scale.cpp).
void register_scale(httpd_handle_t server);
// Home Assistant (web_ha.cpp).
void register_ha(httpd_handle_t server);

// K profiles and filament profiles (web_cali.cpp).
void register_cali(httpd_handle_t server);
// Small storage of the web app on the device (web_store.cpp).
void register_store(httpd_handle_t server);
// Event list (web_events.cpp).
void register_events(httpd_handle_t server);

// API keys, HTTPS, description of the API (web_access.cpp).
void register_access(httpd_handle_t server);
// Update from the user's own source (web_update.cpp).
void register_update(httpd_handle_t server);
// Console log (web_log.cpp).
void register_log(httpd_handle_t server);

}  // namespace web::internal
