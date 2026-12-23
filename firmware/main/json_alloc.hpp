// ArduinoJson documents in PSRAM instead of the scarce internal RAM. Without a custom
// allocator their small blocks (below CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL) end up in
// internal RAM, and many simultaneous web requests can exhaust it.
#pragma once

#include <ArduinoJson.h>

#include "esp_heap_caps.h"

class PsramJsonAllocator : public ArduinoJson::Allocator {
public:
    void *allocate(size_t size) override { return heap_caps_malloc(size, kCaps); }
    void deallocate(void *p) override { heap_caps_free(p); }
    void *reallocate(void *p, size_t size) override { return heap_caps_realloc(p, size, kCaps); }

private:
    static constexpr uint32_t kCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
};

inline ArduinoJson::Allocator *json_alloc()
{
    static PsramJsonAllocator a;
    return &a;
}
