#include "net.hpp"
#include "diag.hpp"
#include "core/roam.hpp"
#include "events.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "mdns.h"
#include "ota.hpp"
#include "settings.hpp"
#include "state.hpp"

namespace net {
namespace {

const char *TAG = "net";
constexpr EventBits_t kConnectedBit = BIT0;
constexpr int kFallbackAfterS = 60;
constexpr int kMaxRetryDelayS = 30;

EventGroupHandle_t g_events = nullptr;
esp_netif_t *g_sta = nullptr;
esp_timer_handle_t g_retry_timer = nullptr;
esp_timer_handle_t g_fallback_timer = nullptr;
esp_timer_handle_t g_rssi_timer = nullptr;
esp_timer_handle_t g_reconnect_timer = nullptr;
std::atomic<bool> g_have_credentials{false};
std::atomic<bool> g_trying{false};   // network from the USB setup, not stored yet
bool g_ap_active = false;
int g_retry_delay_s = 1;
char g_ssid[33] = {};            // network of the station
core::Roam g_roam;               // only from on_rssi
std::atomic<bool> g_searching{false};
char g_ap_ssid[33] = {};
char g_ap_pass[16] = {};

void make_ap_credentials()
{
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(g_ap_ssid, sizeof(g_ap_ssid), "Spulwart-%02X%02X", mac[4], mac[5]);
    // Without characters that are easily confused (0/O, 1/l/I).
    static const char kAlphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    for (int i = 0; i < 10; i++) {
        g_ap_pass[i] = kAlphabet[esp_random() % (sizeof(kAlphabet) - 1)];
    }
    g_ap_pass[10] = '\0';
}

void publish_ap(bool active)
{
    g_ap_active = active;
    state::update([&](state::Common &s) {
        s.net.ap_active = active;
        strlcpy(s.net.ap_ssid, g_ap_ssid, sizeof(s.net.ap_ssid));
        strlcpy(s.net.ap_pass, g_ap_pass, sizeof(s.net.ap_pass));
    });
}

void start_ap()
{
    if (g_ap_active) {
        return;
    }
    ESP_LOGI(TAG, "Setup access point on");
    wifi_config_t ap = {};
    strlcpy(reinterpret_cast<char *>(ap.ap.ssid), g_ap_ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen(g_ap_ssid);
    strlcpy(reinterpret_cast<char *>(ap.ap.password), g_ap_pass, sizeof(ap.ap.password));
    ap.ap.channel = 1;
    ap.ap.max_connection = 2;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(g_have_credentials ? WIFI_MODE_APSTA : WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    publish_ap(true);
}

void stop_ap()
{
    if (!g_ap_active) {
        return;
    }
    ESP_LOGI(TAG, "Setup access point off");
    esp_wifi_set_mode(WIFI_MODE_STA);
    publish_ap(false);
}

void on_retry(void *) { esp_wifi_connect(); }

void on_fallback(void *)
{
    if (!connected()) {
        start_ap();
    }
}

// The rest (wait, scan again, setup after 60 s) works as with any disconnect.
void on_reconnect(void *) { esp_wifi_disconnect(); }

int current_channel()
{
    uint8_t first = 0;
    wifi_second_chan_t second;
    return esp_wifi_get_channel(&first, &second) == ESP_OK ? first : 0;
}

void on_rssi(void *)
{
    int rssi = 0;
    if (connected() && esp_wifi_sta_get_rssi(&rssi) == ESP_OK) {
        const int channel = current_channel();   // an access point may change it during operation
        state::update([&](state::Common &s) {
            s.net.rssi = rssi;
            s.net.channel = channel;
        });
        // Permanently weak: look for a stronger access point in the background.
        if (g_roam.sample(rssi, static_cast<uint32_t>(esp_timer_get_time() / 1000000)) && !ota::busy() && !g_ap_active) {
            wifi_scan_config_t scan = {};
            scan.ssid = reinterpret_cast<uint8_t *>(g_ssid);
            g_searching = esp_wifi_scan_start(&scan, false) == ESP_OK;
        }
    }
}

// Scan finished: switch only if another one is clearly stronger.
void on_scan_done()
{
    static wifi_ap_record_t rec, own;   // not on the small stack of the event task
    int best = 0, rssi = 0;
    const bool have_own = esp_wifi_sta_get_ap_info(&own) == ESP_OK && esp_wifi_sta_get_rssi(&rssi) == ESP_OK;
    while (esp_wifi_scan_get_ap_record(&rec) == ESP_OK) {
        const bool other = have_own && strcmp(reinterpret_cast<const char *>(rec.ssid), g_ssid) == 0 &&
                           memcmp(rec.bssid, own.bssid, sizeof(rec.bssid)) != 0;
        if (other && (best == 0 || rec.rssi > best)) best = rec.rssi;
    }
    esp_wifi_clear_ap_list();
    const bool change = have_own && core::Roam::worth(rssi, best) && !ota::busy();
    ESP_LOGI(TAG, "Wi-Fi weak (%d dBm), best other access point %d dBm: %s", rssi, best, change ? "switching" : "staying");
    if (!change) return;
    char to[8];
    snprintf(to, sizeof(to), "%d", best);
    events::add(events::Kind::WifiRoam, {.value = rssi, .text = to});
    esp_wifi_disconnect();   // the new connection picks the strongest
}

void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (g_have_credentials) esp_wifi_connect();   // without a network only for the search (scan)
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        if (g_searching.exchange(false)) on_scan_done();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const auto *ev = static_cast<wifi_event_sta_disconnected_t *>(data);
        xEventGroupClearBits(g_events, kConnectedBit);
        if (!g_trying && g_have_credentials) events::add(events::Kind::WifiDown, {.value = ev->reason});
        state::update([](state::Common &s) {
            s.net.sta_connected = false;
            s.net.ip[0] = '\0';
            s.net.rssi = 0;
            s.net.channel = 0;
        });
        if (!g_have_credentials) return;   // the network from the USB setup did not work
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason %d), next attempt in %d s", ev->reason, g_retry_delay_s);
        esp_timer_stop(g_retry_timer);
        esp_timer_start_once(g_retry_timer, static_cast<uint64_t>(g_retry_delay_s) * 1000000);
        g_retry_delay_s = std::min(g_retry_delay_s * 2, kMaxRetryDelayS);
        if (!esp_timer_is_active(g_fallback_timer) && !g_ap_active) {
            esp_timer_start_once(g_fallback_timer, static_cast<uint64_t>(kFallbackAfterS) * 1000000);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *ev = static_cast<ip_event_got_ip_t *>(data);
        char ip[16];
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "Wi-Fi connected");
        const int channel = current_channel();
        events::add(events::Kind::WifiUp, {.value = channel});
        diag::mark("wifi_ip");
        g_retry_delay_s = 1;
        esp_timer_stop(g_fallback_timer);
        stop_ap();
        int rssi = 0;
        esp_wifi_sta_get_rssi(&rssi);
        state::update([&](state::Common &s) {
            s.net.sta_connected = true;
            s.net.rssi = rssi;
            s.net.channel = channel;
            strlcpy(s.net.ip, ip, sizeof(s.net.ip));
        });
        xEventGroupSetBits(g_events, kConnectedBit);
    }
}

void on_time_sync(struct timeval *)
{
    diag::mark("time_sync");
    state::update([](state::Common &s) { s.net.time_synced = true; });
}

esp_err_t make_timer(esp_timer_cb_t cb, const char *name, esp_timer_handle_t *out)
{
    esp_timer_create_args_t args = {};
    args.callback = cb;
    args.name = name;
    return esp_timer_create(&args, out);
}

void configure_station(const std::string &ssid, const std::string &pass)
{
    strlcpy(g_ssid, ssid.c_str(), sizeof(g_ssid));
    wifi_config_t sta = {};
    // Both fields may be filled completely, then without a terminating zero.
    memcpy(sta.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof(sta.sta.ssid)));
    memcpy(sta.sta.password, pass.data(), std::min(pass.size(), sizeof(sta.sta.password)));
    sta.sta.threshold.authmode = pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    sta.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    // Several access points with the same name: scan all channels and take the strongest,
    // not the first. This makes connecting take about 2 s longer.
    sta.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    sta.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
}

void start_services(const std::string &hostname)
{
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(hostname.c_str());
        mdns_instance_name_set("Spulwart");
        mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
    } else {
        ESP_LOGW(TAG, "mDNS not started");
    }

    const std::string tz = settings::get_str(settings::kTimezone, settings::kDefaultTimezone);
    setenv("TZ", tz.c_str(), 1);
    tzset();
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    sntp.sync_cb = on_time_sync;
    esp_netif_sntp_init(&sntp);   // synchronizes hourly afterwards
}

}  // namespace

esp_err_t start()
{
    g_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    g_sta = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    const std::string ssid = settings::get_str(settings::kWifiSsid);
    const std::string pass = settings::get_str(settings::kWifiPass);
    const std::string hostname = settings::get_str(settings::kHostname, settings::kDefaultHostname);
    g_have_credentials = !ssid.empty();
    esp_netif_set_hostname(g_sta, hostname.c_str());
    make_ap_credentials();

    state::update([&](state::Common &s) {
        s.net.sta_configured = g_have_credentials;
        strlcpy(s.net.ssid, ssid.c_str(), sizeof(s.net.ssid));
        strlcpy(s.net.hostname, hostname.c_str(), sizeof(s.net.hostname));
    });

    ESP_ERROR_CHECK(make_timer(on_retry, "wifi_retry", &g_retry_timer));
    ESP_ERROR_CHECK(make_timer(on_fallback, "wifi_fallback", &g_fallback_timer));
    ESP_ERROR_CHECK(make_timer(on_rssi, "wifi_rssi", &g_rssi_timer));
    ESP_ERROR_CHECK(make_timer(on_reconnect, "wifi_again", &g_reconnect_timer));

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr));

    if (g_have_credentials) {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        configure_station(ssid, pass);
        ESP_ERROR_CHECK(esp_wifi_start());
        esp_timer_start_once(g_fallback_timer, static_cast<uint64_t>(kFallbackAfterS) * 1000000);
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_start());
        start_ap();
    }
    // No power saving: otherwise packets to the console arrive bundled and late.
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_timer_start_periodic(g_rssi_timer, 5 * 1000000);

    start_services(hostname);
    return ESP_OK;
}

bool connected()
{
    return g_events != nullptr && (xEventGroupGetBits(g_events) & kConnectedBit) != 0;
}

bool wait_connected(TickType_t timeout)
{
    return (xEventGroupWaitBits(g_events, kConnectedBit, pdFALSE, pdTRUE, timeout) & kConnectedBit) != 0;
}

void reconnect()
{
    if (connected()) esp_timer_start_once(g_reconnect_timer, 800 * 1000);   // the answer should still reach the browser
}

std::vector<Network> scan()
{
    std::vector<Network> list;
    if (!g_have_credentials && esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) return list;
    const wifi_scan_config_t all = {};
    if (esp_wifi_scan_start(&all, true) != ESP_OK) return list;
    static wifi_ap_record_t rec;   // large; only the task of the USB setup gets here
    while (esp_wifi_scan_get_ap_record(&rec) == ESP_OK) {
        const char *name = reinterpret_cast<const char *>(rec.ssid);
        if (name[0] == '\0') continue;   // hidden
        const auto same = std::find_if(list.begin(), list.end(), [&](const Network &n) { return strcmp(n.ssid, name) == 0; });
        Network &n = same != list.end() ? *same : list.emplace_back();
        if (same != list.end() && n.rssi >= rec.rssi) continue;
        strlcpy(n.ssid, name, sizeof(n.ssid));
        n.rssi = rec.rssi;
        n.locked = rec.authmode != WIFI_AUTH_OPEN;
    }
    esp_wifi_clear_ap_list();
    std::sort(list.begin(), list.end(), [](const Network &a, const Network &b) { return a.rssi > b.rssi; });
    return list;
}

bool try_network(const std::string &ssid, const std::string &password)
{
    if (g_have_credentials || esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) return false;
    ESP_LOGI(TAG, "Trying the network from the USB setup");
    configure_station(ssid, password);
    g_retry_delay_s = 1;
    g_trying = true;
    g_have_credentials = true;
    esp_wifi_connect();
    const bool ok = wait_connected(pdMS_TO_TICKS(25000)) &&
                    settings::set_str(settings::kWifiPass, password) == ESP_OK && settings::set_str(settings::kWifiSsid, ssid) == ESP_OK;
    g_trying = false;
    if (ok) {
        state::update([&](state::Common &s) {
            s.net.sta_configured = true;
            strlcpy(s.net.ssid, ssid.c_str(), sizeof(s.net.ssid));
        });
        return true;
    }
    g_have_credentials = false;
    esp_timer_stop(g_retry_timer);
    esp_wifi_disconnect();
    start_ap();   // if it was already off (network reached, but not stored)
    return false;
}

}  // namespace net
