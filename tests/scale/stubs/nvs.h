#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
#define ESP_ERR_NVS_NOT_FOUND 0x1102
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h);
esp_err_t nvs_get_blob(nvs_handle_t, const char *key, void *out, size_t *len);
esp_err_t nvs_set_blob(nvs_handle_t, const char *key, const void *data, size_t len);
esp_err_t nvs_get_u8(nvs_handle_t, const char *key, uint8_t *v);
esp_err_t nvs_set_u8(nvs_handle_t, const char *key, uint8_t v);
esp_err_t nvs_get_i32(nvs_handle_t, const char *key, int32_t *v);
esp_err_t nvs_set_i32(nvs_handle_t, const char *key, int32_t v);
esp_err_t nvs_erase_key(nvs_handle_t, const char *key);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
