// Tests labels.cpp against a mock Home Assistant: what arrives there, errors, orders one after the other,
// and that the address never gets into the log. All data is made up.
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <ArduinoJson.h>

#include "core/inventory.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "inventory.hpp"
#include "labels.hpp"
#include "safemode.hpp"
#include "settings.hpp"
#include "state.hpp"

namespace {
std::map<std::string, std::string> g_nvs;
core::Inventory g_inventory;
std::mutex g_mu;
std::string g_console;
int g_checks = 0, g_fail = 0;

int record(const char *fmt, va_list args)
{
    char line[400];
    va_list copy;
    va_copy(copy, args);
    vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_console += line;
    }
    return vprintf(fmt, args);
}

// All messages that arrived so far.
std::vector<JsonDocument> arrived()
{
    std::vector<JsonDocument> v;
    std::ifstream f("/cache/tests/labels/messages.jsonl");
    for (std::string line; std::getline(f, line);) {
        JsonDocument d;
        if (!deserializeJson(d, line)) v.push_back(std::move(d));
    }
    return v;
}

// Waits for the end of the order; false = took longer than ms.
bool ended(uint32_t before, int ms = 3000)
{
    for (int i = 0; i < ms / 10; i++) {
        if (!labels::status().busy && labels::status().seq == before + 1) return true;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}
}  // namespace

namespace settings {
std::string get_str(const char *k, const char *f) { return g_nvs.count(k) ? g_nvs[k] : f; }
esp_err_t set_str(const char *k, const std::string &v) { g_nvs[k] = v; return ESP_OK; }
esp_err_t erase(const char *k) { return g_nvs.erase(k) > 0 ? ESP_OK : ESP_FAIL; }
}  // namespace settings
namespace inv {
void read(const std::function<void(const core::Inventory &)> &fn) { fn(g_inventory); }
}

#define CHECK(x) \
    do { \
        g_checks++; \
        if (!(x)) { g_fail++; printf("FAILED line %d: %s (error \"%s\")\n", __LINE__, #x, labels::status().error); } \
    } while (0)

extern "C" void app_main()
{
    using labels::Order;
    signal(SIGPIPE, SIG_IGN);   // as on the device: writing to a closed connection is only an error
    esp_event_loop_create_default();
    esp_log_set_vprintf(record);
    esp_log_level_set("labels", ESP_LOG_INFO);
    state::update([](state::Common &s) { strlcpy(s.net.hostname, "spulwart", sizeof(s.net.hostname)); });
    std::vector<uint32_t> ids;
    for (int i = 0; i < 20; i++) {
        core::Spool s;
        strcpy(s.material, "PLA");
        strcpy(s.color_name, "Weiß \"matt\" {{ 1 + 1 }}");
        CHECK(g_inventory.add(s, 1) == core::Result::Ok);
        ids.push_back(s.id);
    }

    // Without an address nothing is sent; a wrong one is refused, the one before stays.
    labels::start();
    CHECK(!labels::enabled() && labels::print(ids.data(), 1, 1) == Order::Off && labels::print_test() == Order::Off);
    CHECK(!labels::set_url("https://127.0.0.1/geheim-1") && !labels::enabled());
    const std::string base = "http://127.0.0.1:8001/api/webhook/";
    CHECK(labels::set_url(base + "geheim-1") && labels::enabled() && !labels::set_url("x") && labels::enabled());
    CHECK(labels::host() == "http://127.0.0.1:8001");   // never the ID
    // Only the address changes: the ID stays, else it would not match the automation any more.
    CHECK(labels::with_id("192.0.2.7:8123") == "192.0.2.7:8123/api/webhook/geheim-1");
    CHECK(labels::with_id("https://ha.local") == "https://ha.local/api/webhook/geheim-1");
    CHECK(labels::with_id("https://ha.local/api/webhook/b") == "https://ha.local/api/webhook/b");
    CHECK(labels::with_id("ha.local/x") == "ha.local/x" && labels::with_id("").empty());

    // One label
    uint32_t seq = labels::status().seq;
    CHECK(labels::print(&ids[2], 1, 3) == Order::Ok && ended(seq));
    CHECK(labels::status().sent == 1 && labels::status().total == 1 && labels::status().error[0] == '\0');
    auto got = arrived();
    CHECK(got.size() == 1 && got[0]["path"] == "/api/webhook/geheim-1" && got[0]["type"] == "application/json");
    JsonObject data = got.empty() ? JsonObject() : got[0]["body"]["data"].as<JsonObject>();
    CHECK(data["width"] == 384 && data["copies"] == 3 && data["payload"][0]["type"] == "qrcode");
    CHECK(data["payload"][0]["data"] == "http://spulwart.local/#spool=" + std::to_string(ids[2]));
    CHECK(data["payload"][3]["value"] == "Weiß \"matt\" {{ 1 + 1 }}");

    // As many as possible, in this order, with the format that was chosen; it survives a restart.
    labels::set_format({.w = 300, .h = 200, .fields = core::label::bit(core::label::Number), .density = 5});
    seq = labels::status().seq;
    CHECK(labels::print(ids.data(), 20, 1) == Order::Ok && labels::print(ids.data(), 1, 1) == Order::Busy && ended(seq));
    got = arrived();
    CHECK(got.size() == 21 && labels::status().sent == 20);
    CHECK(got.size() == 21 && got[1]["from"] == got[20]["from"]);   // one connection for all
    for (size_t i = 0; i < 20 && i + 1 < got.size(); i++) {
        JsonObject x = got[i + 1]["body"]["data"].as<JsonObject>();
        CHECK(x["width"] == 240 && x["density"] == 5 && x["payload"].size() == 1 && x["payload"][0]["value"] == "#" + std::to_string(ids[i]));
    }
    labels::start();
    CHECK(labels::enabled() && labels::format().w == 300 && labels::format().density == 5);

    // A spool deleted meanwhile is left out, the others follow.
    CHECK(g_inventory.remove(ids[1]) == core::Result::Ok);
    seq = labels::status().seq;
    CHECK(labels::print(ids.data(), 3, 1) == Order::Ok && ended(seq) && labels::status().sent == 2 && labels::status().total == 3);
    CHECK(labels::status().error[0] == '\0' && arrived().size() == 23);

    seq = labels::status().seq;
    CHECK(labels::print_test() == Order::Ok && ended(seq) && labels::status().sent == 1);
    CHECK(arrived().back()["body"]["data"]["payload"][0]["value"] == "Spulwart");

    // Refused, moved elsewhere (never followed), nobody there, no answer: one error, no further labels.
    const size_t before = arrived().size();
    const struct { std::string url; const char *error; size_t more; int ms; } wrong[] = {
        {base + "refuse", "label_answer", 1, 3000}, {base + "moved", "label_answer", 2, 3000},
        {"http://127.0.0.1:8009/api/webhook/geheim-2", "label_connect", 2, 3000},
        {"http://127.0.0.1:8002/api/webhook/geheim-3", "label_connect", 2, 6000}};
    for (const auto &w : wrong) {
        CHECK(labels::set_url(w.url));
        seq = labels::status().seq;
        CHECK(labels::print(&ids[2], 3, 1) == Order::Ok && ended(seq, w.ms));
        CHECK(strcmp(labels::status().error, w.error) == 0 && labels::status().sent == 0 && arrived().size() == before + w.more);
    }

    // https with a certificate for another name; without a scheme it is found out, and the ID never goes to an
    // https server unencrypted.
    const struct { const char *url; int port; const char *error; } found[] = {
        {"https://127.0.0.1:8003", 8003, ""}, {"127.0.0.1:8003", 8003, ""}, {"127.0.0.1:8001", 8001, ""},
        {"https://127.0.0.1:8001", 0, "label_connect"}, {"127.0.0.1:8009", 0, "label_connect"}, {"127.0.0.1:8003", 8003, ""}};
    for (const auto &f : found) {
        const size_t had = arrived().size();
        CHECK(labels::set_url(std::string(f.url) + "/api/webhook/geheim-4"));
        for (int round = 0; round < 2; round++) {   // the second time it is known
            seq = labels::status().seq;
            CHECK(labels::print(&ids[2], 5, 1) == Order::Ok && ended(seq, 6000) && strcmp(labels::status().error, f.error) == 0);
        }
        got = arrived();
        CHECK(got.size() == had + (f.port != 0 ? 10 : 0));
        if (f.port != 0 && got.size() >= had + 10) {
            CHECK(got[had]["port"] == f.port && got[had + 9]["port"] == f.port && got[had]["from"] == got[had + 4]["from"]);
        }
    }
    // Home Assistant ends the connection after each label or never finishes its answer: a new one each time, nothing lost, nothing twice.
    for (const char *name : {"closing", "short"}) {
        const size_t had = arrived().size();
        CHECK(labels::set_url(base + name));
        seq = labels::status().seq;
        CHECK(labels::print(&ids[2], 5, 1) == Order::Ok && ended(seq, 6000) && labels::status().sent == 5);
        got = arrived();
        CHECK(got.size() == had + 5);
        for (size_t i = 0; i < 5 && had + i < got.size(); i++) CHECK(got[had + i]["body"]["data"]["payload"][0]["value"] == "#" + std::to_string(ids[2 + i]));
    }

    // Works again at once; off: nothing more.
    CHECK(labels::set_url(base + "slow") && labels::status().error[0] == '\0');
    seq = labels::status().seq;
    CHECK(labels::print(&ids[2], 1, 1) == Order::Ok && labels::status().busy && labels::print(&ids[2], 1, 1) == Order::Busy && ended(seq));
    CHECK(labels::status().sent == 1);
    safemode::g_active = true;
    CHECK(!labels::enabled() && labels::url_set() && labels::print(&ids[2], 1, 1) == Order::Off);
    safemode::g_active = false;
    CHECK(labels::set_url("") && labels::host().empty() && !labels::enabled() && !labels::url_set() && g_nvs.count(settings::kLabelUrl) == 0 && labels::set_url(""));
    CHECK(labels::with_id("192.0.2.7:8123") == "192.0.2.7:8123");   // nothing stored: refused as before

    {
        std::lock_guard<std::mutex> lock(g_mu);
        CHECK(g_console.find("labels sent") != std::string::npos);
        CHECK(g_console.find("geheim") == std::string::npos && g_console.find("webhook") == std::string::npos);
    }
    printf("%d checks, %d failed\n", g_checks, g_fail);
    fflush(stdout);
    _Exit(g_fail == 0 ? 0 : 1);
}
