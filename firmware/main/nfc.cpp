// PN532 over SPI.
//
// Sources: NXP PN532 User Manual UM0701-02 (frames 6.2, SPI 6.2.5: first byte
// 01 = write data, 02 = read status, 03 = read data; bit order LSB first,
// mode 0; IRQ goes low as soon as a response is ready; start after power-up
// 3.1.3.3, 3.1.3.8 and 6.3.4.1), NXP PN532
// data sheet (SPI up to 5 MHz), ESP-IDF "SPI Master Driver"; NXP MIFARE Classic EV1
// data sheet (authenticating to a sector, reading a block).
//
// Sequence: send InListPassiveTarget with unlimited retries and sleep until
// the reader signals over IRQ that a tag is present. For NTAG/Ultralight, then
// read the NDEF content (core/ndef). While the tag stays on the reader, briefly
// switch the field off and on every 400 ms and search again: this tells us when
// it is gone without depending on its state (HALT or similar). A write job wakes
// the task at once; writing starts with an empty NDEF TLV, then the data from page 5,
// and page 4 with the real length last (NFC Forum Type 2 Tag, write procedure).
// Afterwards everything is read back and compared.
#include "nfc.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <mutex>

#include "board.h"
#include "core/bambu_rfid.hpp"
#include "core/ndef.hpp"
#include "core/pn532.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "inventory.hpp"
#include "json_alloc.hpp"
#include "psa/crypto.h"
#include "settings.hpp"
#include "staging.hpp"
#include "state.hpp"
#include "events.hpp"
#include "psram.hpp"

namespace nfc {
namespace {

namespace pn = core::pn532;
namespace nd = core::ndef;

const char *TAG = "nfc";

constexpr spi_host_device_t kHost = SPI2_HOST;   // SPI3 belongs to the SD card
constexpr int kClockHz = 1000 * 1000;
constexpr size_t kBuf = 96;
constexpr int kWakeMs = 3;   // chip select low before the first command (T_osc_start: a few 100 us, up to 2 ms)

spi_device_handle_t s_dev = nullptr;
SemaphoreHandle_t s_irq = nullptr;
bool s_irq_works = false;   // the IRQ line has signaled "ready" at least once

// DMA capable: static in internal RAM.
DMA_ATTR uint8_t s_tx[kBuf];
DMA_ATTR uint8_t s_rx[kBuf];

// Data area of a tag (read and write), in PSRAM; used by the task only.
uint8_t *s_area = nullptr;
TaskHandle_t s_task = nullptr;

// Write job: at most one at a time.
enum class JobKind : uint8_t { Spool, Location, Erase };
struct Job {
    JobKind kind = JobKind::Spool;
    uint32_t spool_id = 0;
    char location[32] = {};
    char uid[24] = {};
};
std::mutex s_job_mutex;
Job s_job;
bool s_job_pending = false;
bool s_job_running = false;

// Base key for Bambu tags: loaded from NVS at startup, because this task has its
// stack in PSRAM and must not access the flash.
std::mutex s_key_mutex;
uint8_t s_bambu_key[core::bambu_rfid::kBaseKeyLen];
std::atomic<bool> s_have_key{false};

void IRAM_ATTR on_irq(void *)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_irq, &woken);
    if (woken) portYIELD_FROM_ISR();
}

// One SPI transfer with manual chip select (the PN532 needs a moment after the
// falling edge; asleep it needs wake_ms, in the same low phase as the command).
bool xfer(size_t len, int wake_ms = 0)
{
    spi_transaction_t t = {};
    t.length = len * 8;
    t.tx_buffer = s_tx;
    t.rx_buffer = s_rx;
    gpio_set_level(static_cast<gpio_num_t>(BOARD_PIN_NFC_CS), 0);
    if (wake_ms > 0) vTaskDelay(pdMS_TO_TICKS(wake_ms) + 1);
    else esp_rom_delay_us(100);
    const esp_err_t err = spi_device_polling_transmit(s_dev, &t);
    gpio_set_level(static_cast<gpio_num_t>(BOARD_PIN_NFC_CS), 1);
    return err == ESP_OK;
}

bool status_ready()
{
    s_tx[0] = 0x02;
    s_tx[1] = 0x00;
    return xfer(2) && (s_rx[1] & 0x01) != 0;
}

// Waits until the reader has a response ready. With a working IRQ line the task
// sleeps; without it, the status is read every 20 ms.
bool wait_ready(int timeout_ms)
{
    const int64_t end = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    for (;;) {
        if (status_ready()) {
            if (!s_irq_works && gpio_get_level(static_cast<gpio_num_t>(BOARD_PIN_NFC_IRQ)) == 0) {
                s_irq_works = true;
                ESP_LOGI(TAG, "IRQ line works");
            }
            return true;
        }
        const int64_t left_ms = (end - esp_timer_get_time()) / 1000;
        if (left_ms <= 0) {
            return false;
        }
        const int step = s_irq_works ? static_cast<int>(left_ms) : (left_ms < 20 ? static_cast<int>(left_ms) : 20);
        xSemaphoreTake(s_irq, pdMS_TO_TICKS(step > 0 ? step : 1));
    }
}

// Reads n bytes of data; s_rx[1..n] holds them afterwards.
bool read_data(size_t n)
{
    if (n + 1 > kBuf) return false;
    memset(s_tx, 0, n + 1);
    s_tx[0] = 0x03;
    return xfer(n + 1);
}

bool write_frame(const uint8_t *cmd, size_t n, int wake_ms = 0)
{
    s_tx[0] = 0x01;
    const size_t len = pn::build_frame(cmd, n, s_tx + 1, kBuf - 1);
    if (len == 0) return false;
    xSemaphoreTake(s_irq, 0);   // discard an old signal
    return xfer(len + 1, wake_ms);
}

// Abort the running command (ACK from the host, UM0701 6.2.1.3).
void abort_command()
{
    s_tx[0] = 0x01;
    memcpy(s_tx + 1, pn::kAck, sizeof(pn::kAck));
    xfer(1 + sizeof(pn::kAck));
    vTaskDelay(pdMS_TO_TICKS(2));
}

// Send a command and wait for the ACK.
bool send(const uint8_t *cmd, size_t n, int wake_ms = 0)
{
    if (!write_frame(cmd, n, wake_ms)) return false;
    if (!wait_ready(50)) return false;
    return read_data(sizeof(pn::kAck)) && pn::is_ack(s_rx + 1, sizeof(pn::kAck));
}

// Read the response to cmd (after wait_ready succeeded).
bool receive(uint8_t cmd, const uint8_t **payload, size_t *len)
{
    if (!read_data(kBuf - 1)) return false;
    return pn::parse_response(s_rx + 1, kBuf - 1, cmd, payload, len) == pn::Parse::Ok;
}

// Command with response. payload points into s_rx and is valid until the next command.
bool command(const uint8_t *cmd, size_t n, const uint8_t **payload, size_t *len, int timeout_ms, int wake_ms = 0)
{
    if (!send(cmd, n, wake_ms)) return false;
    if (!wait_ready(timeout_ms)) {
        abort_command();
        return false;
    }
    return receive(cmd[0], payload, len);
}

bool simple(std::initializer_list<uint8_t> bytes, int timeout_ms = 100)
{
    uint8_t cmd[16];
    size_t n = 0;
    for (uint8_t b : bytes) cmd[n++] = b;
    const uint8_t *p;
    size_t len;
    return command(cmd, n, &p, &len, timeout_ms);
}

bool set_passive_retries(uint8_t retries)
{
    // CfgItem 05: MxRtyATR, MxRtyPSL, MxRtyPassiveActivation (FF = unlimited)
    return simple({pn::kRfConfiguration, 0x05, 0xFF, 0x01, retries});
}

bool rf_field(bool on)
{
    return simple({pn::kRfConfiguration, 0x01, static_cast<uint8_t>(on ? 0x01 : 0x00)});
}

bool init_bus()
{
    spi_bus_config_t bus = {};
    bus.mosi_io_num = BOARD_PIN_NFC_MOSI;
    bus.miso_io_num = BOARD_PIN_NFC_MISO;
    bus.sclk_io_num = BOARD_PIN_NFC_SCK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = kBuf;
    if (spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

    spi_device_interface_config_t dev = {};
    dev.mode = 0;
    dev.clock_speed_hz = kClockHz;
    dev.spics_io_num = -1;
    dev.queue_size = 1;
    dev.flags = SPI_DEVICE_BIT_LSBFIRST;
    if (spi_bus_add_device(kHost, &dev, &s_dev) != ESP_OK) return false;

    gpio_config_t cs = {};
    cs.pin_bit_mask = 1ULL << BOARD_PIN_NFC_CS;
    cs.mode = GPIO_MODE_OUTPUT;
    gpio_config(&cs);
    gpio_set_level(static_cast<gpio_num_t>(BOARD_PIN_NFC_CS), 1);

    gpio_config_t irq = {};
    irq.pin_bit_mask = 1ULL << BOARD_PIN_NFC_IRQ;
    irq.mode = GPIO_MODE_INPUT;
    irq.pull_up_en = GPIO_PULLUP_ENABLE;
    irq.intr_type = GPIO_INTR_NEGEDGE;
    gpio_config(&irq);
    const esp_err_t isr = gpio_install_isr_service(0);
    if (isr != ESP_OK && isr != ESP_ERR_INVALID_STATE) return false;
    return gpio_isr_handler_add(static_cast<gpio_num_t>(BOARD_PIN_NFC_IRQ), on_irq, nullptr) == ESP_OK;
}

// Wake up and configure the reader. Returns the firmware version as text.
// After power-up the PN532 sleeps in its LowVbat mode. The only way out is SAMConfiguration
// (normal mode) as the first command, with chip select held low right before it. Up to 0.41.8
// the version was asked first: after a power cut the reader stayed silent until a restart.
bool begin(char *fw, size_t cap)
{
    const uint8_t sam[] = {pn::kSamConfiguration, 0x01, 0x14, 0x01};   // normal mode, use the IRQ line
    const uint8_t get_fw[] = {pn::kGetFirmwareVersion};
    const uint8_t *p = nullptr;
    size_t len = 0;
    bool ok = false;
    for (int i = 0; i < 3 && !ok; i++) {
        ok = command(sam, sizeof(sam), &p, &len, 100, kWakeMs) &&
             command(get_fw, sizeof(get_fw), &p, &len, 100) && len >= 4 && p[0] == 0x32;
        if (!ok) vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (!ok) return false;
    snprintf(fw, cap, "%u.%u", p[1], p[2]);
    return set_passive_retries(0xFF);
}

// Parse the response to InListPassiveTarget.
bool read_target(pn::TargetA &t)
{
    const uint8_t *p = nullptr;
    size_t len = 0;
    return receive(pn::kInListPassiveTarget, &p, &len) && pn::parse_target_a(p, len, t);
}

bool list_target(pn::TargetA &t, int timeout_ms)
{
    const uint8_t cmd[] = {pn::kInListPassiveTarget, 0x01, 0x00};
    if (!send(cmd, sizeof(cmd))) return false;
    if (!wait_ready(timeout_ms)) {
        abort_command();
        return false;
    }
    return read_target(t);
}

pn::TagKind identify(const pn::TargetA &t)
{
    uint8_t version[8];
    size_t vlen = 0;
    if ((t.sak & 0x7F) == 0x00) {
        const uint8_t cmd[] = {pn::kInCommunicateThru, pn::kNtagGetVersion};   // no target number here
        const uint8_t *p = nullptr;
        size_t len = 0;
        if (command(cmd, sizeof(cmd), &p, &len, 100) && len >= 9 && p[0] == 0x00) {
            memcpy(version, p + 1, 8);
            vlen = 8;
        }
    }
    return pn::kind_from(t.sak, vlen ? version : nullptr, vlen);
}

bool type2(pn::TagKind k)
{
    switch (k) {
        case pn::TagKind::Ntag213:
        case pn::TagKind::Ntag215:
        case pn::TagKind::Ntag216:
        case pn::TagKind::Ntag21x:
        case pn::TagKind::Ultralight: return true;
        default: return false;
    }
}

// NTAG command through InDataExchange. Afterwards data points to the response
// without the status byte (in s_rx, valid until the next command).
bool exchange(uint8_t tg, const uint8_t *cmd, size_t n, const uint8_t **data, size_t *len)
{
    uint8_t buf[16];
    if (n + 2 > sizeof(buf)) return false;
    buf[0] = pn::kInDataExchange;
    buf[1] = tg;
    memcpy(buf + 2, cmd, n);
    const uint8_t *p = nullptr;
    size_t l = 0;
    if (!command(buf, n + 2, &p, &l, 100) || l < 1 || (p[0] & 0x3F) != 0) return false;
    *data = p + 1;
    *len = l - 1;
    return true;
}

// 16 bytes starting at page `page` (READ returns four pages).
bool read_pages(uint8_t tg, uint8_t page, uint8_t out[16])
{
    const uint8_t cmd[] = {pn::kNtagRead, page};
    const uint8_t *p = nullptr;
    size_t len = 0;
    if (!exchange(tg, cmd, sizeof(cmd), &p, &len) || len < 16) return false;
    memcpy(out, p, 16);
    return true;
}

bool write_page(uint8_t tg, uint8_t page, const uint8_t data[4])
{
    const uint8_t cmd[] = {pn::kNtagWrite, page, data[0], data[1], data[2], data[3]};
    const uint8_t *p = nullptr;
    size_t len = 0;
    return exchange(tg, cmd, sizeof(cmd), &p, &len);
}

struct TagRead {
    nd::TagData data;
    bool writable = false;
    uint16_t capacity = 0;
};

// Read the header (lock bytes on page 2, CC on page 3).
bool read_header(uint8_t tg, nd::Cc &cc, bool &locked, uint8_t blk[16])
{
    if (!read_pages(tg, 2, blk)) return false;
    locked = blk[2] != 0 || blk[3] != 0;   // static lock bytes
    cc = nd::parse_cc(blk + 4);
    return true;
}

void read_ndef(uint8_t tg, pn::TagKind kind, TagRead &r)
{
    r = TagRead{};
    if (!type2(kind) || s_area == nullptr) return;
    uint8_t blk[16];
    nd::Cc cc;
    bool locked = false;
    if (!read_header(tg, cc, locked, blk)) return;
    if (!cc.ndef) {
        r.data.format = nd::Format::Blank;   // no CC: not set up for NDEF
        return;
    }
    const size_t claimed = pn::usable_bytes(kind, cc.data_bytes);
    const size_t capacity = claimed < nd::kMaxArea ? claimed : nd::kMaxArea;
    r.capacity = static_cast<uint16_t>(capacity);
    r.writable = cc.writable && !locked;
    memcpy(s_area, blk + 8, 8);   // pages 4 and 5
    size_t have = 8;
    for (;;) {
        size_t off = 0, len = 0, need = 0;
        const nd::Tlv res = nd::find_message(s_area, have, &off, &len, &need);
        if (res == nd::Tlv::Found) {
            nd::interpret(s_area + off, len, r.data, json_alloc());
            return;
        }
        if (res == nd::Tlv::Empty) {
            r.data.format = nd::Format::Blank;
            return;
        }
        if (res == nd::Tlv::Bad || need > capacity || have >= capacity) {
            r.data.format = nd::Format::Other;
            return;
        }
        if (!read_pages(tg, static_cast<uint8_t>(nd::kFirstPage + have / 4), blk)) {
            r.data.format = nd::Format::Unread;
            return;
        }
        const size_t take = capacity - have < 16 ? capacity - have : 16;
        memcpy(s_area + have, blk, take);
        have += take;
    }
}

// ---- MIFARE Classic of the Bambu spools (read only)

bool hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t len, uint8_t out[32])
{
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attr, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    psa_key_id_t id = 0;
    if (psa_import_key(&attr, key, key_len, &id) != PSA_SUCCESS) return false;
    size_t n = 0;
    const psa_status_t st = psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_256), msg, len, out, 32, &n);
    psa_destroy_key(id);
    return st == PSA_SUCCESS && n == 32;
}

// Authenticate to the block's sector with key A.
bool authenticate(const pn::TargetA &t, uint8_t block, const uint8_t key[6])
{
    uint8_t cmd[12] = {pn::kMifareAuthA, block};
    memcpy(cmd + 2, key, 6);
    memcpy(cmd + 8, t.uid + t.uid_len - 4, 4);
    const uint8_t *p = nullptr;
    size_t len = 0;
    return exchange(t.tg, cmd, sizeof(cmd), &p, &len);
}

// Field briefly off and on: afterwards the tag responds again, even after a
// rejected authentication.
bool relist(pn::TargetA &t)
{
    pn::TargetA again;
    if (!rf_field(false)) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
    if (!rf_field(true) || !set_passive_retries(0x02) || !list_target(again, 300)) return false;
    if (again.uid_len != t.uid_len || memcmp(again.uid, t.uid, t.uid_len) != 0) return false;
    t = again;
    return true;
}

nd::Format read_bambu(pn::TargetA t, nd::TagData &out)
{
    namespace rf = core::bambu_rfid;
    if (!s_have_key.load()) return nd::Format::NoKey;
    if (t.uid_len < 4) return nd::Format::Unread;
    uint8_t keys[rf::kSectors][6];
    {
        uint8_t base[rf::kBaseKeyLen];
        {
            std::lock_guard<std::mutex> lock(s_key_mutex);
            memcpy(base, s_bambu_key, sizeof(base));
        }
        const bool ok = rf::derive_keys(hmac_sha256, base, t.uid, t.uid_len, keys);
        memset(base, 0, sizeof(base));
        if (!ok) return nd::Format::Unread;
    }
    for (int attempt = 0; attempt < 3; attempt++) {   // weak contact: start over
        if (attempt > 0 && !relist(t)) continue;
        rf::Blocks b;
        int sector = -1;
        size_t done = 0;
        for (; done < rf::kBlockCount; done++) {
            const uint8_t block = rf::kBlocks[done];
            if (block / 4 != sector) {
                sector = block / 4;
                if (!authenticate(t, block, keys[sector])) break;
            }
            if (!read_pages(t.tg, block, b.data[done])) break;
        }
        if (done < rf::kBlockCount) continue;
        core::bambu::TrayTag tray;
        if (!rf::parse(b, tray)) return nd::Format::Other;
        nd::fill(out, core::bambu::spool_from(tray));
        return nd::Format::Bambu;
    }
    return nd::Format::Locked;
}

void publish_tag(const TagRead &r)
{
    state::update([&](state::Common &s) {
        s.nfc.tag = r.data;
        s.nfc.writable = r.writable;
        s.nfc.capacity = r.capacity;
    });
}

void report(const pn::TargetA &t, pn::TagKind kind, const TagRead &r)
{
    char uid[24];
    pn::uid_hex(t.uid, t.uid_len, uid, sizeof(uid));
    ESP_LOGI(TAG, "Tag detected: %s (%s, %s)", uid, pn::kind_name(kind), nd::format_name(r.data.format));
    staging::scanned(uid, r.data);   // before the display gets it: the display may assign or store the spool right away
    state::update([&](state::Common &s) {
        s.nfc.scans++;
        s.nfc.present = true;
        strlcpy(s.nfc.uid, uid, sizeof(s.nfc.uid));
        strlcpy(s.nfc.kind, pn::kind_name(kind), sizeof(s.nfc.kind));
        s.nfc.seen_us = esp_timer_get_time();
        s.nfc.tag = r.data;
        s.nfc.writable = r.writable;
        s.nfc.capacity = r.capacity;
    });
}

// ---- Writing

bool take_job(Job &j)
{
    std::lock_guard<std::mutex> lock(s_job_mutex);
    if (!s_job_pending) return false;
    j = s_job;
    s_job_pending = false;
    s_job_running = true;
    return true;
}

void finish_job(WriteResult r, bool with_data)
{
    {
        std::lock_guard<std::mutex> lock(s_job_mutex);
        s_job_running = false;
    }
    ESP_LOGI(TAG, "Write: %s%s", write_result_name(r), r == WriteResult::Ok && !with_data ? " (address only)" : "");
    state::update([&](state::Common &s) {
        s.nfc.write_seq++;
        s.nfc.write_result = static_cast<uint8_t>(r);
        s.nfc.write_with_data = with_data;
    });
}

// Discard the pending job (tag gone).
void drop_job(WriteResult r)
{
    bool had = false;
    {
        std::lock_guard<std::mutex> lock(s_job_mutex);
        had = s_job_pending;
        s_job_pending = false;
        if (had) s_job_running = true;
    }
    if (had) finish_job(r, false);
}

// Build the data area for a spool in s_area.
WriteResult spool_area(uint32_t id, const char *host, size_t capacity, size_t &n, bool *with_data)
{
    static core::Spool &sp = keep<core::Spool>();   // this task only
    bool found = false;
    inv::read([&](const core::Inventory &inv) {
        const core::Spool *p = inv.find(id);
        if (p != nullptr) {
            sp = *p;
            found = true;
        }
    });
    if (!found) return WriteResult::NoSpool;
    n = nd::build_spool_area(sp, host, capacity, s_area, nd::kMaxArea, with_data, json_alloc());
    return WriteResult::Ok;
}

WriteResult do_write(const pn::TargetA &t, pn::TagKind kind, const Job &j, bool *with_data)
{
    *with_data = false;
    char uid[24];
    pn::uid_hex(t.uid, t.uid_len, uid, sizeof(uid));
    if (strcmp(uid, j.uid) != 0) return WriteResult::WrongTag;
    if (!type2(kind) || s_area == nullptr) return WriteResult::NotWritable;
    uint8_t blk[16];
    nd::Cc cc;
    bool locked = false;
    if (!read_header(t.tg, cc, locked, blk)) return WriteResult::Failed;
    if (!cc.writable || locked) return WriteResult::NotWritable;
    // A wrong size in the CC must not lead the write into the lock and configuration pages.
    const size_t claimed = pn::usable_bytes(kind, cc.data_bytes);
    const size_t capacity = claimed < nd::kMaxArea ? claimed : nd::kMaxArea;

    char host[33];
    state::read([&](const state::Common &s) { strlcpy(host, s.net.hostname, sizeof(host)); });
    if (host[0] == '\0') strlcpy(host, "spulwart", sizeof(host));

    size_t n = 0;
    if (j.kind == JobKind::Erase) {
        static const uint8_t kEmpty[4] = {0x03, 0x00, 0xFE, 0x00};   // empty NDEF TLV, terminator
        memcpy(s_area, kEmpty, sizeof(kEmpty));
        n = sizeof(kEmpty);
    } else if (j.kind == JobKind::Location) {
        n = nd::build_location_area(j.location, host, capacity, s_area, nd::kMaxArea);
    } else {
        const WriteResult r = spool_area(j.spool_id, host, capacity, n, with_data);
        if (r != WriteResult::Ok) return r;
    }
    if (n == 0) return WriteResult::TooSmall;

    const uint8_t empty[4] = {0x03, 0x00, 0xFE, 0x00};
    if (!write_page(t.tg, nd::kFirstPage, empty)) return WriteResult::Failed;
    for (size_t off = 4; off < n; off += 4) {
        uint8_t page[4] = {};
        memcpy(page, s_area + off, n - off < 4 ? n - off : 4);
        if (!write_page(t.tg, static_cast<uint8_t>(nd::kFirstPage + off / 4), page)) return WriteResult::Failed;
    }
    if (!write_page(t.tg, nd::kFirstPage, s_area)) return WriteResult::Failed;
    for (size_t off = 0; off < n; off += 16) {
        if (!read_pages(t.tg, static_cast<uint8_t>(nd::kFirstPage + off / 4), blk)) return WriteResult::Failed;
        if (memcmp(blk, s_area + off, n - off < 16 ? n - off : 16) != 0) return WriteResult::Failed;
    }
    return WriteResult::Ok;
}

// Is the same tag still there? Field briefly off, then search again (few retries).
bool still_there(const pn::TargetA &t, pn::TargetA &again)
{
    if (!rf_field(false)) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
    if (!rf_field(true) || !set_passive_retries(0x02)) return false;
    const bool found = list_target(again, 300);
    return found && again.uid_len == t.uid_len && memcmp(again.uid, t.uid, t.uid_len) == 0;
}

constexpr int kReadAgain = 3;   // further attempts before the tag is reported, about 50 ms each

// Contents missing although this kind of tag can be read.
bool unread(pn::TagKind kind, const TagRead &r) { return type2(kind) && r.data.format == nd::Format::Unread; }

void task(void *)
{
    char fw[12] = {};
    bool told = false;
    while (!begin(fw, sizeof(fw))) {
        state::update([](state::Common &s) { s.nfc.reader = state::NfcReader::NotFound; });
        if (!told) ESP_LOGW(TAG, "PN532 does not answer, still trying");
        told = true;
        abort_command();   // in case it is still stuck in a command from before the restart
        vTaskDelay(pdMS_TO_TICKS(3000));   // short: plugging in a cable should take effect right away
    }
    ESP_LOGI(TAG, "PN532 ready, firmware %s", fw);
    state::update([&](state::Common &s) {
        s.nfc.reader = state::NfcReader::Ready;
        strlcpy(s.nfc.firmware, fw, sizeof(s.nfc.firmware));
    });

    for (;;) {
        // Wait for a tag. Start over after 60 s without a tag: this way we notice
        // if the reader has restarted in the meantime.
        const uint8_t cmd[] = {pn::kInListPassiveTarget, 0x01, 0x00};
        pn::TargetA t;
        bool found = false;
        if (send(cmd, sizeof(cmd))) {
            if (wait_ready(60000)) {
                found = read_target(t);
            } else {
                abort_command();
            }
        } else {
            ESP_LOGW(TAG, "Reader does not answer, setting it up again");
            if (!begin(fw, sizeof(fw))) {
                state::update([](state::Common &s) { s.nfc.reader = state::NfcReader::NotFound; });
                vTaskDelay(pdMS_TO_TICKS(5000));
                continue;
            }
            state::update([](state::Common &s) { s.nfc.reader = state::NfcReader::Ready; });
        }
        if (!found) continue;

        const pn::TagKind kind = identify(t);
        TagRead r;
        read_ndef(t.tg, kind, r);
        // A tag that has refused a command, or that is just coming closer, has to be selected again.
        for (int i = 0; i < kReadAgain && unread(kind, r); i++) {
            pn::TargetA now;
            if (!still_there(t, now)) continue;
            read_ndef(now.tg, kind, r);
            if (!unread(kind, r)) ESP_LOGI(TAG, "Read at attempt %d", i + 2);
        }
        if (kind == pn::TagKind::MifareClassic1k) {
            r.data.format = read_bambu(t, r.data);
            if (r.data.uuid[0] != '\0') {
                char uid[24];
                pn::uid_hex(t.uid, t.uid_len, uid, sizeof(uid));
                inv::learn_bambu(uid, r.data.uuid);
            }
        }
        report(t, kind, r);
        int misses = 0;
        while (misses < 2) {   // not found twice = gone (tolerates one miss)
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(400));   // a write job wakes it earlier
            pn::TargetA now;
            if (!still_there(t, now)) {
                misses++;
                continue;
            }
            misses = 0;
            Job job;
            if (take_job(job)) {
                bool with_data = false;
                const WriteResult res = do_write(now, kind, job, &with_data);
                if (res == WriteResult::Ok) {
                    if (job.kind == JobKind::Erase) {
                        inv::unlink_tag(job.uid);
                        events::add(events::Kind::TagErased);
                    } else {
                        events::add(events::Kind::TagWritten, {.spool = job.spool_id});
                    }
                }
                read_ndef(now.tg, kind, r);
                publish_tag(r);
                finish_job(res, with_data);
            } else if (unread(kind, r)) {   // it is still here, so keep trying
                read_ndef(now.tg, kind, r);
                if (!unread(kind, r)) {
                    ESP_LOGI(TAG, "Read later: %s", nd::format_name(r.data.format));
                    publish_tag(r);
                }
            }
        }
        drop_job(WriteResult::NoTag);
        ESP_LOGI(TAG, "Tag removed");
        state::update([](state::Common &s) { s.nfc.present = false; });
        set_passive_retries(0xFF);
    }
}

}  // namespace

esp_err_t start()
{
    s_irq = xSemaphoreCreateBinary();
    s_area = static_cast<uint8_t *>(heap_caps_malloc(nd::kMaxArea, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (const std::string key = settings::get_str(settings::kBambuKey); !key.empty()) {
        s_have_key = core::bambu_rfid::parse_base_key(key.c_str(), s_bambu_key);
    }
    if (s_irq == nullptr || !init_bus()) {
        ESP_LOGE(TAG, "SPI for the NFC reader not set up");
        state::update([](state::Common &s) { s.nfc.reader = state::NfcReader::NotFound; });
        return ESP_FAIL;
    }
    // Stack in PSRAM: the task never accesses the flash (only SPI, state, inventory in RAM).
    xTaskCreatePinnedToCoreWithCaps(task, "nfc", 6144, nullptr, 4, &s_task, 1, MALLOC_CAP_SPIRAM);
    return ESP_OK;
}

bool bambu_key_set() { return s_have_key.load(); }

bool store_bambu_key(const char *text)
{
    if (text[0] == '\0') {
        s_have_key = false;
        {
            std::lock_guard<std::mutex> lock(s_key_mutex);
            memset(s_bambu_key, 0, sizeof(s_bambu_key));
        }
        settings::erase(settings::kBambuKey);
        return true;
    }
    uint8_t key[core::bambu_rfid::kBaseKeyLen];
    if (!core::bambu_rfid::parse_base_key(text, key)) return false;
    char hex[2 * sizeof(key) + 1];
    for (size_t i = 0; i < sizeof(key); i++) snprintf(hex + 2 * i, 3, "%02x", key[i]);
    const bool ok = settings::set_str(settings::kBambuKey, hex) == ESP_OK;
    {
        std::lock_guard<std::mutex> lock(s_key_mutex);
        memcpy(s_bambu_key, key, sizeof(key));
    }
    s_have_key = true;
    memset(key, 0, sizeof(key));
    memset(hex, 0, sizeof(hex));
    return ok;
}

const char *write_result_name(WriteResult r)
{
    switch (r) {
        case WriteResult::Ok: return "ok";
        case WriteResult::NoTag: return "no_tag";
        case WriteResult::WrongTag: return "wrong_tag";
        case WriteResult::NotWritable: return "not_writable";
        case WriteResult::TooSmall: return "too_small";
        case WriteResult::NoSpool: return "no_spool";
        case WriteResult::Failed: return "write_failed";
        case WriteResult::Busy: return "busy";
        case WriteResult::Timeout: return "reader_timeout";
        case WriteResult::None: break;
    }
    return "none";
}

namespace {

WriteResult request(const Job &job)
{
    const state::Nfc n = state::read([](const state::Common &s) { return s.nfc; });
    if (s_task == nullptr || n.reader != state::NfcReader::Ready || !n.present) return WriteResult::NoTag;
    if (strcmp(n.uid, job.uid) != 0) return WriteResult::WrongTag;
    if (!n.writable) return WriteResult::NotWritable;
    {
        std::lock_guard<std::mutex> lock(s_job_mutex);
        if (s_job_pending || s_job_running) return WriteResult::Busy;
        s_job = job;
        s_job_pending = true;
    }
    xTaskNotifyGive(s_task);
    return WriteResult::None;
}

WriteResult run_and_wait(const Job &job, int timeout_ms, bool *with_data)
{
    if (with_data != nullptr) *with_data = false;
    const uint32_t seq = state::read([](const state::Common &s) { return s.nfc.write_seq; });
    const WriteResult r = request(job);
    if (r != WriteResult::None) return r;
    for (int waited = 0; waited < timeout_ms; waited += 50) {
        vTaskDelay(pdMS_TO_TICKS(50));
        const state::Nfc n = state::read([](const state::Common &s) { return s.nfc; });
        if (n.write_seq != seq) {
            if (with_data != nullptr) *with_data = n.write_with_data;
            return static_cast<WriteResult>(n.write_result);
        }
    }
    std::lock_guard<std::mutex> lock(s_job_mutex);
    s_job_pending = false;   // not started yet: discard
    return WriteResult::Timeout;
}

Job make_job(JobKind kind, const char *uid, uint32_t spool, const char *location)
{
    Job j;
    j.kind = kind;
    j.spool_id = spool;
    strlcpy(j.location, location, sizeof(j.location));
    strlcpy(j.uid, uid != nullptr ? uid : "", sizeof(j.uid));
    return j;
}

}  // namespace

WriteResult request_write(uint32_t spool_id, const char *uid) { return request(make_job(JobKind::Spool, uid, spool_id, "")); }
WriteResult request_write_location(const char *name, const char *uid) { return request(make_job(JobKind::Location, uid, 0, name)); }
WriteResult request_erase(const char *uid) { return request(make_job(JobKind::Erase, uid, 0, "")); }

WriteResult write_and_wait(uint32_t spool_id, const char *uid, int timeout_ms, bool *with_data)
{
    return run_and_wait(make_job(JobKind::Spool, uid, spool_id, ""), timeout_ms, with_data);
}
WriteResult write_location_and_wait(const char *name, const char *uid, int timeout_ms)
{
    return run_and_wait(make_job(JobKind::Location, uid, 0, name), timeout_ms, nullptr);
}
WriteResult erase_and_wait(const char *uid, int timeout_ms)
{
    return run_and_wait(make_job(JobKind::Erase, uid, 0, ""), timeout_ms, nullptr);
}

}  // namespace nfc
