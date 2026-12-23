#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct { uint32_t address, size, erase_size; char label[17]; } esp_partition_t;
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t offset, size_t size);
