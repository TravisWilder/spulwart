#include "ota.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "events.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui.hpp"
#include "web.hpp"

namespace ota {
namespace {
const char *TAG = "ota";
std::atomic<bool> g_busy{false};
constexpr size_t kDescOffset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
constexpr int64_t kShowFailureUs = 60LL * 1000000;
constexpr size_t kEraseBlock = 64 * 1024;
constexpr int64_t kWorkUs = 200000;
constexpr int kBreakMs = 20;

std::mutex g_mutex;   // only for the following, never held during flash access
Progress g_progress;
int64_t g_failed_at = 0;

// A break for the idle task every 200 ms, otherwise the watchdog restarts the device after 5 s
// (happened with 0.34.2): while erasing, ESP-IDF pauses only 1 ms per block, and while writing
// this task never waits if the network is faster than the flash.
void breathe(int64_t &rested)
{
    if (esp_timer_get_time() - rested < kWorkUs) return;
    vTaskDelay(pdMS_TO_TICKS(kBreakMs));
    rested = esp_timer_get_time();
}

// Erase the space for the image in advance, in large blocks: erasing each 4 KB sector while writing
// limited the update to ~55 KB/s. Not in one go, as esp_ota_begin would do it (breathe).
esp_err_t begin_erased(const esp_partition_t *p, size_t total, esp_ota_handle_t &ota, int64_t &rested)
{
    esp_err_t err = esp_ota_begin(p, p->erase_size, &ota);   // checks the target and erases only one sector
    for (size_t at = 0; err == ESP_OK && at < total; at += kEraseBlock) {
        const size_t rest = (total - at + p->erase_size - 1) / p->erase_size * p->erase_size;
        err = esp_partition_erase_range(p, at, std::min(kEraseBlock, rest));
        breathe(rested);
    }
    return err;
}

template <typename Change>
void change(Change fn)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    fn(g_progress);
}
}  // namespace

bool busy() { return g_busy.load(); }

Progress progress()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_progress.phase == Phase::Failed && esp_timer_get_time() - g_failed_at > kShowFailureUs) g_progress = {};
    return g_progress;
}

const char *phase_name(Phase p)
{
    switch (p) {
    case Phase::Idle: return "idle";
    case Phase::Preparing: return "preparing";
    case Phase::Writing: return "writing";
    case Phase::Verifying: return "verifying";
    case Phase::Restarting: return "restarting";
    case Phase::Failed: return "failed";
    }
    return "";
}

const char *Writer::open(size_t total)
{
    if (!web::own_layout()) return "foreign_layout";
    target_ = esp_ota_get_next_update_partition(nullptr);
    if (target_ == nullptr) return "no_partition";
    if (total == 0 || total > target_->size) return "size";
    if (g_busy.exchange(true)) return "busy";
    locked_ = true;
    total_ = total;
    t_start_ = esp_timer_get_time();
    change([](Progress &p) { p = {}; p.phase = Phase::Preparing; });
    return nullptr;
}

const char *Writer::write(const void *data, size_t len)
{
    if (!locked_ || written_ + len > total_) return "size";
    if (!started_) {
        // Accept only Spulwart images: check the identifier in the app description.
        if (len < kDescOffset + sizeof(esp_app_desc_t)) return "image";
        esp_app_desc_t desc;
        memcpy(&desc, static_cast<const uint8_t *>(data) + kDescOffset, sizeof(desc));
        if (desc.magic_word != ESP_APP_DESC_MAGIC_WORD ||
            strncmp(desc.project_name, esp_app_get_description()->project_name, sizeof(desc.project_name)) != 0) {
            return "not_spulwart";
        }
        strlcpy(stats_.version, desc.version, sizeof(stats_.version));
        change([&](Progress &p) { strlcpy(p.version, desc.version, sizeof(p.version)); });
        // Stop the display first: erasing disables the flash cache again and again,
        // and the LVGL task would otherwise wait for the display interrupt.
        ui::update_begin();
        const int64_t t0 = esp_timer_get_time();
        if (begin_erased(target_, total_, ota_, rested_) != ESP_OK) {
            ui::update_end();
            return "begin";
        }
        started_ = true;
        stats_.erase_ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
        ESP_LOGI(TAG, "Update %s to %s, %u bytes erased in %lu ms", desc.version, target_->label,
                 static_cast<unsigned>(total_), static_cast<unsigned long>(stats_.erase_ms));
    }
    const int64_t t0 = esp_timer_get_time();
    if (esp_ota_write(ota_, data, len) != ESP_OK) return "write";
    write_us_ += esp_timer_get_time() - t0;
    breathe(rested_);
    written_ += len;
    change([&](Progress &p) {
        p.phase = Phase::Writing;
        p.percent = static_cast<int>(static_cast<uint64_t>(written_) * 100 / total_);
    });
    return nullptr;
}

const char *Writer::finish()
{
    if (!started_ || written_ != total_) return "receive";
    change([](Progress &p) { p.phase = Phase::Verifying; });
    const int64_t t0 = esp_timer_get_time();
    const esp_err_t err = esp_ota_end(ota_);   // releases the handle even on errors
    ota_ = 0;
    stats_.verify_ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
    if (err != ESP_OK) return "verify";
    return esp_ota_set_boot_partition(target_) == ESP_OK ? nullptr : "set_boot";
}

void Writer::close(const char *failure)
{
    if (!locked_) return;
    if (ota_ != 0) esp_ota_abort(ota_);
    ota_ = 0;
    stats_.bytes = static_cast<uint32_t>(written_);
    stats_.recv_ms = recv_ms;
    stats_.write_ms = static_cast<uint32_t>(write_us_ / 1000);
    stats_.total_ms = static_cast<uint32_t>((esp_timer_get_time() - t_start_) / 1000);
    strlcpy(stats_.result, failure != nullptr ? failure : "ok", sizeof(stats_.result));
    diag::set_ota(stats_);
    ESP_LOGI(TAG, "Update: %lu bytes, erase %lu ms, receive %lu ms, write %lu ms, verify %lu ms, total %lu ms",
             static_cast<unsigned long>(stats_.bytes), static_cast<unsigned long>(stats_.erase_ms),
             static_cast<unsigned long>(stats_.recv_ms), static_cast<unsigned long>(stats_.write_ms),
             static_cast<unsigned long>(stats_.verify_ms), static_cast<unsigned long>(stats_.total_ms));
    if (failure != nullptr) {
        if (started_) ui::update_end();
        ESP_LOGW(TAG, "Update aborted: %s", failure);
        events::add(events::Kind::UpdateFailed, {.text = failure});
        g_busy = false;
    } else {
        ESP_LOGI(TAG, "Update written, restarting");   // until then the device accepts no other update
    }
    change([&](Progress &p) {
        p.phase = failure != nullptr ? Phase::Failed : Phase::Restarting;
        p.error = failure;
        g_failed_at = esp_timer_get_time();
    });
    locked_ = false;
}

Writer::~Writer() { close("aborted"); }

}  // namespace ota
