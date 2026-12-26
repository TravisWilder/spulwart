// Settings in the NVS (key-value store of ESP-IDF).
// Secrets (Wi-Fi password, access code, web password) are stored here,
// but no API returns them, and they are never logged.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"

namespace settings {

// Keys (NVS allows at most 15 characters)
inline constexpr const char *kWifiSsid = "wifi_ssid";
inline constexpr const char *kWifiPass = "wifi_pass";
inline constexpr const char *kHostname = "hostname";
inline constexpr const char *kTimezone = "tz";          // POSIX rule
inline constexpr const char *kTimezoneName = "tz_name";  // selected city (IANA), only for display in the web app
inline constexpr const char *kLanguage = "lang";
inline constexpr const char *kPrinterName = "p_name";
inline constexpr const char *kPrinterHost = "p_host";
inline constexpr const char *kPrinterSerial = "p_serial";
inline constexpr const char *kPrinterCode = "p_code";
inline constexpr const char *kPrinterPin = "p_pin";   // SHA-256 of the printer certificate
// Smart plug (Shelly) of the printer, plug.cpp; the password is never returned.
inline constexpr const char *kPlugHost = "plug_host";
inline constexpr const char *kPlugPass = "plug_pass";
// Plugs of AMS HT units, numbered 1 to plug::kMaxUnitPlugs: "printer:unit:host" and password.
inline constexpr const char *kUnitPlug = "ht_plug";
inline constexpr const char *kUnitPlugPass = "ht_pass";
// Automatic drying of the printer's AMS (autodry.cpp): "1" = on; targets as in core::autodry::Goals.
inline constexpr const char *kHideExternal = "hide_ext";   // "1": external spools are not shown
inline constexpr const char *kDryAuto = "dry_auto";
inline constexpr const char *kDryGoals = "dry_goal";
inline constexpr const char *kDryPlan = "dry_plan";   // schedule: core::night::Plan
// Name of one of these values for printer number i (from 0): "p_host", then "p_host2" …
std::string printer_key(const char *key, int i);
inline constexpr const char *kWebOpen = "web_open";   // "1" = web access without a password
inline constexpr const char *kWebControl = "web_ctl";  // "1" = allow print control even with web access without a password
inline constexpr const char *kLightHost = "wled_host";       // shelf light: WLED in the network
inline constexpr const char *kLightBrightness = "wled_bri";  // percent
inline constexpr const char *kLightSeconds = "wled_s";
// Labels through Home Assistant (labels.cpp): address of the webhook (never returned, never logged), size and fields.
inline constexpr const char *kLabelUrl = "label_url";
inline constexpr const char *kLabelFormat = "label_fmt";
inline constexpr const char *kBrightness = "bright";   // display brightness in percent
inline constexpr const char *kRotated = "rotated";     // "1" = display rotated by 180 degrees
inline constexpr const char *kScreenOff = "scr_off";  // seconds without a touch until the display turns off; "0" = never
// The user's slicer certificate and key (PEM) for signed write commands to the
// printer. Never returned and never logged. Empty = no write commands.
inline constexpr const char *kSlicerCert = "sl_crt";
inline constexpr const char *kSlicerKey = "sl_key";
// Base key for the RFID tags of the Bambu spools (32 hex digits), stored by the user.
inline constexpr const char *kBambuKey = "bambu_key";
inline constexpr const char *kSlicerCrl = "sl_crl";   // CRL for security.app_cert_install
// Home Assistant (the user's MQTT broker). Empty host = off. The password is never
// returned and never logged. ha_id: random device identifier (6 hex digits) for Home Assistant.
inline constexpr const char *kHaHost = "ha_host";
inline constexpr const char *kHaPort = "ha_port";
inline constexpr const char *kHaUser = "ha_user";
inline constexpr const char *kHaPass = "ha_pass";
inline constexpr const char *kHaPrefix = "ha_prefix";
inline constexpr const char *kHaId = "ha_id";

inline constexpr const char *kHttps = "https";   // "1" = web interface over HTTPS (https.cpp)
// Own update source (updater.cpp): address and public key (PEM).
inline constexpr const char *kUpdateUrl = "upd_url";
inline constexpr const char *kUpdateKey = "upd_key";
inline constexpr const char *kUpdateAuto = "upd_auto";   // "0" = do not look for a new version by itself

// Questions the display asks by itself (ui.cpp); "0" = do not ask.
inline constexpr const char *kAskSecond = "ask_second";   // the tag on the other side of a spool
inline constexpr const char *kAskPlace = "ask_place";     // where the spool goes after weighing

inline constexpr const char *kReuseNumbers = "reuse_num";   // "1" = numbers of deleted spools are given out again (inventory.cpp)

inline constexpr const char *kDefaultHostname = "spulwart";
inline constexpr const char *kDefaultTimezone = "CET-1CEST,M3.5.0,M10.5.0/3";

esp_err_t init();

std::string get_str(const char *key, const char *fallback = "");
esp_err_t set_str(const char *key, const std::string &value);
bool get_blob(const char *key, void *out, size_t len);
esp_err_t set_blob(const char *key, const void *data, size_t len);
esp_err_t erase(const char *key);

// Signed-in browser sessions (only hashes of the identifiers). Separate namespace,
// not part of backup and export; does not count as a change.
bool load_sessions(void *out, size_t len);
esp_err_t store_sessions(const void *data, size_t len);

// Further values in the same namespace (API keys, certificate of the web interface):
// also not in backup and export.
bool load_private(const char *key, void *out, size_t len);
esp_err_t store_private(const char *key, const void *data, size_t len);
std::string private_str(const char *key);
esp_err_t set_private_str(const char *key, const std::string &value);   // empty = delete

// Erases all settings and sessions (factory reset), leaving nothing readable in the flash.
// Restart right afterwards: until then no settings can be read or stored.
esp_err_t erase_all();

// Counter that increases with every change (for the automatic backup).
uint32_t generation();

// All entries of the namespace, for backup and export.
struct Entry {
    std::string key;
    bool blob = false;
    std::string value;   // text or raw bytes
};
std::vector<Entry> dump();
bool empty();
// Replaces all settings with the given ones (import, restore).
esp_err_t replace_all(const std::vector<Entry> &entries);

bool password_set();
esp_err_t set_password(const std::string &password);
bool check_password(const std::string &password);

}  // namespace settings
