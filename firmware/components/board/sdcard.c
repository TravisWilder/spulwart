// microSD over SPI (SPI3; SPI2 stays free for the NFC reader).
// Source: ESP-IDF documentation, "SD SPI Host Driver" and "FAT Filesystem Support".
#include "board.h"

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "sd";
static sdmmc_card_t *s_card = NULL;

esp_err_t board_sd_mount(const char *base_path)
{
    if (s_card != NULL) {
        return ESP_OK;
    }
    spi_bus_config_t bus = {
        .mosi_io_num = BOARD_PIN_SD_MOSI,
        .miso_io_num = BOARD_PIN_SD_MISO,
        .sclk_io_num = BOARD_PIN_SD_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    esp_err_t err = spi_bus_initialize(SPI3_HOST, &bus, SDSPI_DEFAULT_DMA);
    if (err != ESP_OK) {
        return err;
    }

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = BOARD_PIN_SD_CS;
    slot.host_id = SPI3_HOST;

    // Never format: the card may hold the user's data.
    esp_vfs_fat_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 3,
        .allocation_unit_size = 16 * 1024,
    };
    err = esp_vfs_fat_sdspi_mount(base_path, &host, &slot, &mount, &s_card);
    if (err != ESP_OK) {
        s_card = NULL;
        spi_bus_free(SPI3_HOST);
        ESP_LOGI(TAG, "no usable SD card (%s)", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "SD card mounted, %llu MB",
             (unsigned long long)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024));
    return ESP_OK;
}
