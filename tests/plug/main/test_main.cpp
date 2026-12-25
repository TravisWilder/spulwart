// Tests plug.cpp against mock Shellys: both generations, with and without password,
// faults, the block and "switch off after the print". All data is made up.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "autodry.hpp"
#include "esp_event.h"
#include "events.hpp"
#include "freertos/idf_additions.h"
#include "net.hpp"
#include "plug.hpp"
#include "printer.hpp"
#include "settings.hpp"

namespace {
std::map<std::string, std::string> g_nvs;
std::mutex g_mu;
std::vector<std::string> g_log;      // events and notifications to the printer
int g_checks = 0, g_fail = 0;
std::atomic<bool> g_online{false};     // Wi-Fi
std::atomic<bool> g_dry_more{false};   // automatic drying is not done yet
void note(const std::string &s)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_log.push_back(s);
}
std::string joined()
{
    std::lock_guard<std::mutex> lock(g_mu);
    std::string s;
    for (auto &x : g_log) s += (s.empty() ? "" : ",") + x;
    g_log.clear();
    return s;
}
}  // namespace

namespace settings {
std::string printer_key(const char *k, int i) { return i == 0 ? std::string(k) : k + std::to_string(i + 1); }
std::string get_str(const char *k, const char *f) { return g_nvs.count(k) ? g_nvs[k] : f; }
esp_err_t set_str(const char *k, const std::string &v) { g_nvs[k] = v; return ESP_OK; }
esp_err_t erase(const char *k) { g_nvs.erase(k); return ESP_OK; }
}  // namespace settings
namespace events {
void add(Kind k, const With &w)
{
    note(std::string(core::events::kind_name(k)) + (w.value != 0 ? "@" + std::to_string(w.value) : "") + (w.text[0] ? ":" : "") + w.text);
}
}
namespace autodry {
Info info(int)
{
    Info i;
    i.more = g_dry_more;
    plug::info(0);   // like the real one, which calls plug with its own lock held
    return i;
}
}
namespace net { bool connected() { return g_online; } }
namespace printer { void power_changed(int, bool on) { note(on ? "strom" : "stromlos"); } }

#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

template <typename F>
bool until(F &&f, int ms = 4000)
{
    for (int i = 0; i < ms; i += 10) {
        if (f()) return true;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    printf("  state: known %d on %d busy %d error \"%s\" after %s\n", plug::info(0).known, plug::info(0).on, plug::info(0).busy,
           plug::info(0).error, core::plug::state_name(plug::info(0).after));
    return false;
}
bool error_is(const char *e) { return until([&] { return strcmp(plug::info(0).error, e) == 0; }); }
bool shows(bool on) { return until([&] { const auto i = plug::info(0); return i.known && !i.busy && i.on == on; }); }
void set_printer(const char *job, int nozzle, bool online = true)
{
    state::update_printer(0, [&](state::Printer &p) {
        p.link = online ? state::PrinterLink::Online : state::PrinterLink::Offline;
        strlcpy(p.job_state, job, sizeof(p.job_state));
        p.job_fresh = true;
        p.nozzle_c = static_cast<int16_t>(nozzle);
    });
}

extern "C" void app_main()
{
    esp_event_loop_create_default();   // the HTTP client reports its steps there
    const std::string pass = "dummy-pass-1", wrong = "falsch", none;
    state::set_configured(0, true);
    set_printer("IDLE", 25);
    plug::start();
    CHECK(!plug::info(0).configured && plug::turn(0, true) == plug::Result::NotConfigured);
    CHECK(!plug::cut_off(0) && !plug::asking(0));   // without a plug the printer is always tried

    // Right after the start there is no network yet: nobody was asked, so nothing is unreachable.
    g_nvs[settings::kPlugHost] = "127.0.0.1:8001";
    plug::start();
    vTaskDelay(pdMS_TO_TICKS(1000));
    CHECK(!plug::info(0).known && plug::info(0).error[0] == '\0' && plug::asking(0) && !plug::cut_off(0));
    // The first questions get lost: still "asking", not "not reachable".
    const auto drop = [](int n) { return system(("python3 -I /work/tests/plug/press.py 8001 drop " + std::to_string(n)).c_str()) == 0; };
    CHECK(drop(2));
    g_online = true;
    bool red = false;
    CHECK(until([&] { red = red || plug::info(0).error[0] != '\0'; return plug::info(0).known; }, 2000) && !red && !plug::asking(0));
    plug::configure(0, "127.0.0.1:8001", &none);
    CHECK(until([] { return plug::info(0).known; }, 400));   // at once, not after the next pause

    // Both generations without and with password: read, off, on.
    const struct { const char *host; bool auth; int gen; } kinds[] = {
        {"127.0.0.1:8001", false, 1}, {"127.0.0.1:8002", true, 1}, {"127.0.0.1:8003", false, 2}, {"127.0.0.1:8004", true, 2}};
    for (const auto &k : kinds) {
        printf("%s\n", k.host);
        plug::configure(0, k.host, &none);
        if (k.auth) {
            CHECK(error_is("plug_auth") && !plug::info(0).known);
            plug::configure(0, k.host, &wrong);
            CHECK(error_is("plug_auth"));
            plug::configure(0, k.host, &pass);
        }
        CHECK(shows(true) && plug::info(0).gen == k.gen && plug::info(0).watts > 21 && plug::info(0).watts < 23);
        joined();
        CHECK(plug::turn(0, false) == plug::Result::Sent && plug::info(0).busy);
        CHECK(shows(false) && plug::info(0).error[0] == '\0');
        CHECK(joined() == "plug_off,stromlos" && plug::cut_off(0) && !plug::asking(0));
        CHECK(plug::turn(0, true) == plug::Result::Sent && shows(true));
        CHECK(joined() == "plug_on,strom" && !plug::cut_off(0));
    }

    // Over Wi-Fi some answers get lost: three in a row change nothing, the last state stands.
    plug::configure(0, "127.0.0.1:8001", &none);
    CHECK(shows(true) && drop(3));
    bool gone = false;
    for (int i = 0; i < 250; i++) {   // 50 s of the plug's clock
        const auto p = plug::info(0);
        gone = gone || !p.known || !p.on || p.error[0] != '\0' || p.watts < 21;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    CHECK(!gone && joined().empty());
    // Silent for good: not reachable, and back by itself.
    CHECK(drop(1000) && error_is("plug_connect") && !plug::info(0).known);
    CHECK(drop(0) && shows(true) && plug::info(0).error[0] == '\0' && joined().empty());
    // Switching survives a lost answer.
    CHECK(drop(1) && plug::turn(0, false) == plug::Result::Sent && shows(false) && plug::info(0).error[0] == '\0');
    CHECK(joined() == "plug_off,stromlos");
    CHECK(plug::turn(0, true) == plug::Result::Sent && shows(true) && joined() == "plug_on,strom");

    // Block: the printer is working. And: it only starts while the command is already on its way.
    plug::configure(0, "127.0.0.1:8001", &none);
    CHECK(shows(true));
    plug::Block b;
    set_printer("RUNNING", 220);
    CHECK(plug::turn(0, false, &b) == plug::Result::Blocked && b == plug::Block::Printing);
    set_printer("FINISH", 80);
    CHECK(plug::turn(0, false, &b) == plug::Result::Blocked && b == plug::Block::Hot);
    set_printer("IDLE", 25);
    CHECK(system("python3 -I /work/tests/plug/press.py 8001 slow 400") == 0);   // otherwise the plug is sometimes faster
    CHECK(plug::turn(0, false) == plug::Result::Sent);
    set_printer("PREPARE", 25);
    CHECK(error_is("plug_blocked") && plug::info(0).on && !plug::info(0).busy);
    CHECK(system("python3 -I /work/tests/plug/press.py 8001 slow 0") == 0);
    CHECK(joined().empty());

    // After the print: wait, cool down, off. After that it is done, even if the printer runs again.
    CHECK(plug::after_print(0, true) && plug::info(0).after == plug::After::WaitEnd);
    set_printer("FINISH", 200);
    CHECK(until([] { return plug::info(0).after == plug::After::WaitCool; }));
    vTaskDelay(pdMS_TO_TICKS(4000));   // 80 s hot: stays on
    CHECK(plug::info(0).on && joined().empty());
    g_dry_more = true;
    set_printer("FINISH", 45);
    vTaskDelay(pdMS_TO_TICKS(4500));   // 90 s cold between two drying stages: stays on
    CHECK(plug::info(0).on && plug::info(0).after == plug::After::WaitCool && joined().empty());
    g_dry_more = false;
    vTaskDelay(pdMS_TO_TICKS(1500));   // 30 s cold: still too short
    CHECK(plug::info(0).on);
    CHECK(until([] { return plug::info(0).known && !plug::info(0).on; }));
    CHECK(until([] { return plug::info(0).after == plug::After::Off; }));
    CHECK(joined() == "plug_off:auto,stromlos");
    CHECK(!plug::after_print(0, true));   // plug is off
    CHECK(plug::turn(0, true) == plug::Result::Sent && shows(true));
    joined();

    // Restart of the device: the pending action stays (RTC memory).
    set_printer("RUNNING", 200);
    CHECK(plug::after_print(0, true));
    plug::start();
    CHECK(plug::info(0).after == plug::After::WaitEnd);
    CHECK(plug::after_print(0, false) && plug::info(0).after == plug::After::Off);
    set_printer("FINISH", 25);
    vTaskDelay(pdMS_TO_TICKS(4500));   // 90 s: nothing happens any more
    CHECK(plug::info(0).on && joined().empty());

    // Switched elsewhere (button on the plug).
    plug::configure(0, "127.0.0.1:8001", nullptr);
    CHECK(shows(true));
    CHECK(system("python3 -I /work/tests/plug/press.py 8001 off") == 0);
    CHECK(until([] { return !plug::info(0).on; }));
    CHECK(until([] { return joined() == "plug_off:extern,stromlos"; }, 200) && plug::cut_off(0));
    CHECK(system("python3 -I /work/tests/plug/press.py 8001 on") == 0);
    CHECK(shows(true));

    // Faults: not a Shelly, nobody there, never replies, does not switch.
    plug::configure(0, "127.0.0.1:8005", nullptr);
    CHECK(error_is("plug_answer"));
    plug::configure(0, "127.0.0.1:8099", nullptr);
    CHECK(error_is("plug_connect") && !plug::asking(0) && !plug::cut_off(0));   // nobody knows: the printer is tried
    plug::configure(0, "127.0.0.1:8006", nullptr);
    CHECK(plug::asking(0) && !plug::cut_off(0));   // no answer yet
    CHECK(error_is("plug_connect") && !plug::asking(0));
    set_printer("IDLE", 25);
    plug::configure(0, "127.0.0.1:8007", nullptr);
    CHECK(shows(true) && plug::turn(0, false) == plug::Result::Sent && error_is("plug_switch") && plug::info(0).on);

    // Removing also forgets the password.
    plug::configure(0, "127.0.0.1:8002", &pass);
    CHECK(shows(true) && plug::password_set(0) && g_nvs.count("plug_pass"));
    plug::configure(0, "", nullptr);
    CHECK(!plug::info(0).configured && !plug::password_set(0) && g_nvs.empty());

    // Plug of an AMS HT: independent of the printer's, only its own drying stands in the way, no "after the print".
    const auto ht_shows = [](bool on) { return until([&] { const auto i = plug::info(0, 128); return i.known && !i.busy && i.on == on; }); };
    joined();
    CHECK(plug::turn(0, true, nullptr, 128) == plug::Result::NotConfigured && plug::units(0).empty());
    plug::configure(0, "127.0.0.1:8001", nullptr);
    CHECK(plug::configure(0, "127.0.0.1:8002", &pass, 128) && plug::units(0) == std::vector<int>{128});
    CHECK(shows(true) && ht_shows(true) && plug::password_set(0, 128) && !plug::password_set(0));
    CHECK(g_nvs["ht_plug1"] == "0:128:127.0.0.1:8002");
    set_printer("RUNNING", 220);   // the AMS HT may go off during a print
    CHECK(plug::turn(0, false, nullptr, 128, "dry") == plug::Result::Sent && ht_shows(false));
    CHECK(joined() == "plug_off@128:dry" && plug::info(0).on);
    CHECK(plug::turn(0, true, nullptr, 128) == plug::Result::Sent && ht_shows(true) && joined() == "plug_on@128");
    state::update_printer(0, [](state::Printer &p) {
        p.unit_count = 2;
        p.units[0].id = 0;
        p.units[1].id = 128;
        p.units[0].dry_min = 60;
    });
    CHECK(plug::block(0, 128) == plug::Block::None);   // another AMS is drying
    state::update_printer(0, [](state::Printer &p) { p.units[1].dry_min = 60; });
    CHECK(plug::turn(0, false, &b, 128) == plug::Result::Blocked && b == plug::Block::Drying);
    state::update_printer(0, [](state::Printer &p) { p.unit_count = 0; });
    set_printer("IDLE", 25);
    // The printer's plug is switched off from here: the AMS HT follows, whoever switched it on.
    // Switching the printer on again leaves the AMS HT alone.
    joined();
    CHECK(plug::turn(0, false) == plug::Result::Sent && shows(false) && ht_shows(false));
    CHECK(joined() == "plug_off,stromlos,plug_off@128:printer");
    CHECK(plug::turn(0, true) == plug::Result::Sent && shows(true) && !plug::info(0, 128).on);
    CHECK(plug::turn(0, true, nullptr, 128) == plug::Result::Sent && ht_shows(true));
    joined();
    // Restart: read from the settings again. Every place taken: no further one, but an existing one can change.
    plug::start();
    CHECK(ht_shows(true) && plug::host(0, 128) == "127.0.0.1:8002");
    for (int i = 1; i < plug::kMaxUnitPlugs; i++) CHECK(plug::configure(1 + i % 2, "127.0.0.1:8003", nullptr, 128 + i));
    CHECK(!plug::configure(1, "127.0.0.1:8003", nullptr, 128) && plug::configure(0, "127.0.0.1:8003", nullptr, 128));
    CHECK(ht_shows(true) && plug::info(0, 128).gen == 2);
    CHECK((plug::units(1) == std::vector<int>{130, 132, 134}));
    // Removing a printer takes its AMS HT along, the others stay.
    plug::forget_printer(0);
    CHECK(!plug::info(0).configured && plug::units(0).empty() && !g_nvs.count("ht_plug1") && !g_nvs.count("ht_pass1") && plug::units(1).size() == 3);
    plug::forget_printer(1);
    plug::forget_printer(2);
    CHECK(g_nvs.empty());

    printf("%d checks, %d failed\n", g_checks, g_fail);
    fflush(stdout);
    _Exit(g_fail != 0);
}
