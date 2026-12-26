// Tests the real ha.cpp against a made-up broker: the task (6 KB of internal RAM on the device) may exist only while
// a broker is configured, and no change of the settings may get lost while it starts or ends. All data is made up.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "ams.hpp"
#include "core/slot.hpp"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ha.hpp"
#include "i18n.hpp"
#include "inventory.hpp"
#include "mqtt_client.h"
#include "net.hpp"
#include "safemode.hpp"
#include "settings.hpp"
#include "state.hpp"

using namespace std::chrono;

// ---- Tasks as threads
struct FakeTask {
    std::mutex mu;
    std::condition_variable cv;
    uint32_t bits = 0;
    bool pending = false;
};
namespace {
thread_local FakeTask *t_self = nullptr;
std::atomic<int> g_tasks{0}, g_started{0};   // running now, created in total
std::atomic<bool> g_no_task{false}, g_no_memory{false};
}  // namespace
void vTaskDelay(TickType_t ticks) { std::this_thread::sleep_for(milliseconds(ticks)); }
void vTaskDelete(TaskHandle_t) { g_tasks--; }   // the last thing a task does here
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *, uint32_t, void *arg, int, TaskHandle_t *handle, int)
{
    if (g_no_task) return pdFALSE;
    auto *t = new FakeTask;
    *handle = t;
    g_tasks++;
    g_started++;
    std::thread([=] {
        t_self = t;
        fn(arg);
        delete t;   // whoever still notifies it now is found by the address sanitizer
    }).detach();
    return pdPASS;
}
BaseType_t xTaskNotify(TaskHandle_t t, uint32_t bits, eNotifyAction)
{
    std::lock_guard<std::mutex> lock(t->mu);
    t->bits |= bits;
    t->pending = true;
    t->cv.notify_all();
    return pdPASS;
}
BaseType_t xTaskNotifyWait(uint32_t before, uint32_t after, uint32_t *value, TickType_t ticks)
{
    FakeTask *t = t_self;
    std::unique_lock<std::mutex> lock(t->mu);
    if (!t->pending) t->bits &= ~before;
    const auto there = [t] { return t->pending; };
    if (ticks == portMAX_DELAY) t->cv.wait(lock, there); else t->cv.wait_for(lock, milliseconds(ticks), there);
    const bool got = t->pending;
    if (value != nullptr) *value = t->bits;
    if (got) t->bits &= ~after;
    t->pending = false;
    return got ? pdTRUE : pdFALSE;
}

// ---- Broker
struct FakeClient {
    std::string host;
    esp_event_handler_t handler = nullptr;
};
namespace {
std::mutex g_mu;
std::map<std::string, std::string> g_nvs, g_retained;
std::string g_host;                    // broker of the running client, empty = none
std::atomic<int> g_clients{0};
std::atomic<bool> g_answers{true};     // does the broker answer?
std::atomic<bool> g_wifi{true};
std::string nvs(const char *k) { std::lock_guard<std::mutex> lock(g_mu); return g_nvs.count(k) ? g_nvs[k] : ""; }
std::string client_host() { std::lock_guard<std::mutex> lock(g_mu); return g_host; }
std::string retained(const std::string &topic) { std::lock_guard<std::mutex> lock(g_mu); return g_retained[topic]; }
int filled(const char *part)           // retained messages with content whose topic contains part
{
    std::lock_guard<std::mutex> lock(g_mu);
    int n = 0;
    for (const auto &[t, p] : g_retained) n += t.find(part) != std::string::npos && !p.empty();
    return n;
}
}  // namespace
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *c)
{
    g_clients++;
    return new FakeClient{.host = c->broker.address.hostname};
}
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, esp_mqtt_event_id_t, esp_event_handler_t fn, void *) { c->handler = fn; return ESP_OK; }
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c)
{
    { std::lock_guard<std::mutex> lock(g_mu); g_host = c->host; }
    esp_mqtt_event_t ev = {};
    if (g_answers) c->handler(nullptr, "", MQTT_EVENT_CONNECTED, &ev);
    return ESP_OK;
}
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t) { std::lock_guard<std::mutex> lock(g_mu); g_host.clear(); return ESP_OK; }
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c) { delete c; g_clients--; return ESP_OK; }
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t, const char *, int) { return 1; }
int esp_mqtt_client_publish(esp_mqtt_client_handle_t, const char *topic, const char *data, int len, int, int retain)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (retain) g_retained[topic].assign(data, len);
    return 1;
}

// ---- The rest of the device
void *heap_caps_malloc(size_t n, int) { return g_no_memory && n > 4096 ? nullptr : malloc(n); }
int64_t esp_timer_get_time(void) { return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count(); }
const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t d = {.version = "1.2.3"};
    return &d;
}
namespace settings {
std::string get_str(const char *k, const char *f) { std::lock_guard<std::mutex> lock(g_mu); return g_nvs.count(k) ? g_nvs[k] : f; }
esp_err_t set_str(const char *k, const std::string &v) { std::lock_guard<std::mutex> lock(g_mu); g_nvs[k] = v; return ESP_OK; }
esp_err_t erase(const char *k) { std::lock_guard<std::mutex> lock(g_mu); g_nvs.erase(k); return ESP_OK; }
}  // namespace settings
namespace net { bool wait_connected(TickType_t) { if (!g_wifi) vTaskDelay(20); return g_wifi; } }
namespace i18n { Lang lang() { return Lang::En; } }
namespace inv {
void read(const std::function<void(const core::Inventory &)> &fn) { static const core::Inventory i; fn(i); }
size_t weigh_count() { return 0; }
}  // namespace inv
namespace ams {
std::vector<Entry> all() { return {}; }
void slot_name(uint16_t slot, char *out, size_t cap) { core::slot::name(slot, out, cap); }
void short_name(uint16_t slot, char *out, size_t cap) { core::slot::name(slot, out, cap); }
}  // namespace ams

// ---- Checks
namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

template <typename F>
bool until(F &&f, int ms = 4000)
{
    for (int i = 0; i < ms; i++) {
        if (f()) return true;
        vTaskDelay(1);
    }
    printf("  link %s, %d tasks, client \"%s\"\n", ha::link_name(ha::status().link), g_tasks.load(), client_host().c_str());
    return false;
}
void save(const char *host)            // like POST /api/ha
{
    settings::set_str(settings::kHaHost, host);
    ha::reload();
}
bool connected(const char *host)
{
    return until([&] { return ha::status().link == ha::Link::Connected && client_host() == host; }) && g_tasks == 1 && g_clients == 1;
}
bool gone() { return until([] { return g_tasks == 0; }) && ha::status().link == ha::Link::Off && g_clients == 0; }
}  // namespace

int main()
{
    // One printer with one AMS, so that slots are reported, too.
    state::set_configured(0, true);
    state::update_printer(0, [](state::Printer &p) {
        p.link = state::PrinterLink::Online;
        p.unit_count = 1;
        p.units[0].id = 0;
        p.units[0].tray_count = 1;
        p.units[0].trays[0].id = 0;
    });

    // Without a broker there is no task, and removing or saving other settings does not start one.
    ha::start();
    ha::reload();
    ha::remove_and_disable();
    CHECK(g_started == 0 && ha::status().link == ha::Link::Off && nvs(settings::kHaId).empty());

    // A broker is entered: task, connection, everything reported.
    save("broker-a");
    CHECK(connected("broker-a") && g_started == 1);
    CHECK(until([] { return retained("spulwart/c0ffee/status") == "online" && !retained("spulwart/c0ffee/state").empty() && filled("/slot/") > 0; }));
    CHECK(filled("homeassistant/") > 5 && strcmp(ha::status().base, "spulwart/c0ffee") == 0);

    // Another broker: the same task connects again.
    save("broker-b");
    CHECK(connected("broker-b") && g_started == 1);

    // Address cleared: signed off properly, the task ends, the entities stay in Home Assistant.
    save("");
    CHECK(gone() && retained("spulwart/c0ffee/status") == "offline" && filled("homeassistant/") > 5);
    ha::reload();
    CHECK(g_started == 1);

    // And back again, with the same identifier.
    save("broker-a");
    CHECK(connected("broker-a") && g_started == 2);
    CHECK(until([] { return retained("spulwart/c0ffee/status") == "online"; }));

    // "Remove from Home Assistant": nothing stays behind, neither messages nor address nor task.
    ha::remove_and_disable();
    CHECK(gone() && nvs(settings::kHaHost).empty());
    CHECK(filled("") == 0);

    // Without Wi-Fi: the task waits for it, but ends as soon as the address is cleared.
    g_wifi = false;
    save("broker-a");
    CHECK(until([] { return ha::status().link == ha::Link::WaitingForNetwork; }) && g_clients == 0);
    save("");
    CHECK(gone());
    g_wifi = true;

    // Not enough memory: an error in the settings, the next attempt works.
    for (std::atomic<bool> *fault : {&g_no_memory, &g_no_task}) {
        *fault = true;
        save("broker-a");
        CHECK(g_tasks == 0 && ha::status().link == ha::Link::Error && strcmp(ha::status().error, "init") == 0);
        *fault = false;
        ha::reload();
        CHECK(connected("broker-a") && ha::status().error[0] == '\0');
        save("");
        CHECK(gone());
    }

    // Safe mode: configured, but never started; the address can still be changed.
    safemode::g_active = true;
    const int before = g_started;
    save("broker-a");
    CHECK(g_started == before && nvs(settings::kHaHost) == "broker-a");
    save("");
    safemode::g_active = false;

    // Switched on and off quickly, right into the end of the task: the last setting always counts.
    g_answers = false;                 // without a connection there is no farewell of half a second
    std::minstd_rand rnd(7);
    bool right = true;
    int ended = 0;
    for (int i = 0; i < 1500 && right; i++) {
        const int n = 1 + static_cast<int>(rnd() % 4);
        std::string last;
        for (int k = 0; k < n; k++) {
            last = rnd() % 2 ? "broker-" + std::to_string(i) : "";
            save(last.c_str());
            if (rnd() % 2) std::this_thread::sleep_for(microseconds(rnd() % 300));
        }
        right = last.empty() ? gone() : until([&] { return client_host() == last; }) && g_tasks == 1;
        ended += last.empty();
    }
    CHECK(right && ended > 100);
    save("");
    CHECK(gone());

    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail != 0;
}
