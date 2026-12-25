#include "ota.hpp"
#include "breathe.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_image_format.h"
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

std::mutex g_mutex;   // only for the following, never held during flash access
Progress g_progress;
int64_t g_failed_at = 0;
enum class Whole : uint8_t { Unknown, Yes, No };
std::atomic<Whole> g_whole{Whole::Unknown};   // is the image in the other place complete?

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

const char *slot_state_name(SlotState s)
{
    switch (s) {
    case SlotState::Active: return "active";
    case SlotState::Ready: return "ready";
    case SlotState::Failed: return "failed";
    case SlotState::Broken: return "broken";
    case SlotState::Empty: return "empty";
    }
    return "";
}

int slots(Slot (&out)[2])
{
    const esp_partition_t *run = esp_ota_get_running_partition(), *other = esp_ota_get_next_update_partition(nullptr);
    if (run == nullptr) return 0;
    Slot mine, spare;
    strlcpy(mine.label, run->label, sizeof(mine.label));
    strlcpy(mine.version, esp_app_get_description()->version, sizeof(mine.version));
    mine.state = SlotState::Active;
    out[0] = mine;
    if (other == nullptr || other == run) return 1;

    strlcpy(spare.label, other->label, sizeof(spare.label));
    esp_app_desc_t desc;
    if (busy()) {
        spare.state = SlotState::Broken;   // is being overwritten
    } else if (esp_ota_get_partition_description(other, &desc) == ESP_OK) {
        strlcpy(spare.version, desc.version, sizeof(spare.version));
        if (g_whole == Whole::Unknown) {
            const esp_partition_pos_t at = {.offset = other->address, .size = other->size};
            esp_image_metadata_t meta = {};
            g_whole = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &at, &meta) == ESP_OK ? Whole::Yes : Whole::No;
        }
        esp_ota_img_states_t was = ESP_OTA_IMG_UNDEFINED;
        esp_ota_get_state_partition(other, &was);
        spare.state = g_whole != Whole::Yes                                               ? SlotState::Broken
                      : was == ESP_OTA_IMG_INVALID || was == ESP_OTA_IMG_ABORTED ? SlotState::Failed
                                                                                          : SlotState::Ready;
    }
    const bool first = run->address < other->address;
    out[0] = first ? mine : spare;
    out[1] = first ? spare : mine;
    return 2;
}

bool start_other()
{
    Slot list[2];
    const int n = slots(list);
    for (int i = 0; i < n; i++) {
        if (list[i].state == SlotState::Ready) return esp_ota_set_boot_partition(esp_ota_get_next_update_partition(nullptr)) == ESP_OK;
    }
    return false;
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

// Erases in large blocks, each right before it is written: erasing every 4 KB sector by itself limited
// the update to ~55 KB/s, and erasing everything in advance left the progress at 0 % for almost 10 s
// (0.39.0). esp_ota_write does not care when the space was erased.
esp_err_t Writer::erase_to(size_t end)
{
    esp_err_t err = ESP_OK;
    const int64_t t0 = esp_timer_get_time();
    while (err == ESP_OK && erased_ < end) {
        const size_t sector = target_->erase_size;
        const size_t rest = (total_ - erased_ + sector - 1) / sector * sector;
        const size_t n = std::min(kEraseBlock, rest);
        err = esp_partition_erase_range(target_, erased_, n);
        erased_ += n;
        breathe(rested_);
    }
    erase_us_ += esp_timer_get_time() - t0;
    return err;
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
        // Checks the target and erases only one sector; the rest follows bit by bit (erase_to).
        if (esp_ota_begin(target_, target_->erase_size, &ota_) != ESP_OK) {
            ui::update_end();
            return "begin";
        }
        started_ = true;
        ESP_LOGI(TAG, "Update %s to %s, %u bytes", desc.version, target_->label, static_cast<unsigned>(total_));
    }
    if (erase_to(written_ + len) != ESP_OK) return "begin";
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
    if (started_) g_whole = Whole::Unknown;
    stats_.bytes = static_cast<uint32_t>(written_);
    stats_.erase_ms = static_cast<uint32_t>(erase_us_ / 1000);
    stats_.recv_ms = recv_ms;
    stats_.write_ms = static_cast<uint32_t>(write_us_ / 1000);
    stats_.total_ms = static_cast<uint32_t>((esp_timer_get_time() - t_start_) / 1000);
    strlcpy(stats_.result, failure != nullptr ? failure : "ok", sizeof(stats_.result));
    stats_.stack_free = static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr));
    diag::set_ota(stats_);
    ESP_LOGI(TAG, "Update: %lu bytes, erase %lu ms, receive %lu ms, write %lu ms, verify %lu ms, total %lu ms, stack reserve %lu bytes",
             static_cast<unsigned long>(stats_.bytes), static_cast<unsigned long>(stats_.erase_ms),
             static_cast<unsigned long>(stats_.recv_ms), static_cast<unsigned long>(stats_.write_ms),
             static_cast<unsigned long>(stats_.verify_ms), static_cast<unsigned long>(stats_.total_ms),
             static_cast<unsigned long>(stats_.stack_free));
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
