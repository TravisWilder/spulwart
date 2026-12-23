// Deleting the setup must not leave credentials behind in the flash: ESP-IDF only marks deleted and
// overwritten values as deleted. Fills the settings with made-up values, deletes them and
// searches the whole partition for remnants.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"
#include "settings.hpp"

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(x) check(x, #x, __LINE__)
void check(bool ok, const char *what, int line)
{
    g_checks++;
    if (ok) return;
    g_failed++;
    printf("FAILED line %d: %s\n", line, what);
}

std::string flash()
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, nullptr);
    std::string all(p->size, '\0');
    return esp_partition_read(p, 0, all.data(), all.size()) == ESP_OK ? all : "";
}
bool in_flash(std::string_view text) { return flash().find(text) != std::string::npos; }

void put(const char *ns, const char *key, const char *value)
{
    nvs_handle_t h;
    CHECK(nvs_open(ns, NVS_READWRITE, &h) == ESP_OK);
    CHECK(nvs_set_str(h, key, value) == ESP_OK && nvs_commit(h) == ESP_OK);
    nvs_close(h);
}
}  // namespace

extern "C" void app_main()
{
    CHECK(psa_crypto_init() == PSA_SUCCESS);
    CHECK(settings::init() == ESP_OK);
    const std::string key = "made-up-key-" + std::string(1500, 'k');   // spans several entries
    CHECK(settings::set_str("wifi_pass", "first-made-up-password") == ESP_OK);
    CHECK(settings::set_str("wifi_pass", "second-made-up-password") == ESP_OK);
    CHECK(settings::set_str(settings::kPrinterCode, "made-up-code") == ESP_OK);
    CHECK(settings::set_str(settings::kSlicerKey, key) == ESP_OK);
    CHECK(settings::set_private_str("tls_key", "made-up-private") == ESP_OK);
    CHECK(settings::set_password("made-up-login") == ESP_OK && settings::check_password("made-up-login"));
    for (const char *ns : {"ams", "usage", "scale"}) put(ns, "x", "made-up-value");
    CHECK(settings::get_str("wifi_pass") == "second-made-up-password");
    // The longest text the store takes. The web server measures certificate and key against it
    // (kMaxPem in web_printer.cpp); a text that is too long is refused and the old one stays.
    CHECK(settings::set_str(settings::kSlicerCert, std::string(3999, 'c')) == ESP_OK);
    CHECK(settings::set_str(settings::kSlicerCert, std::string(4000, 'd')) != ESP_OK);
    CHECK(settings::get_str(settings::kSlicerCert) == std::string(3999, 'c'));
    CHECK(in_flash("second-made-up-password") && in_flash("made-up-key-") && !in_flash("made-up-login"));

    CHECK(settings::erase_all() == ESP_OK);
    for (const char *rest : {"first-made-up", "second-made-up", "made-up-code", "made-up-key-", "kkkkkkkk", "made-up-private", "made-up-value"}) {
        const bool left = in_flash(rest);
        if (left) printf("still in the flash: %s\n", rest);
        CHECK(!left);
    }
    // The device restarts afterwards and has to begin as if it were new.
    nvs_flash_deinit();
    CHECK(settings::init() == ESP_OK);
    CHECK(settings::empty() && !settings::password_set());
    CHECK(settings::set_str("wifi_pass", "new") == ESP_OK && settings::get_str("wifi_pass") == "new");

    printf("%d checks, %d failed\n", g_checks, g_failed);
    fflush(stdout);
    _Exit(g_failed ? 1 : 0);
}
