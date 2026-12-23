// Allocator that puts large amounts of data into PSRAM on the device and uses
// normal memory on the PC.
#pragma once

#include <cstddef>
#include <cstdlib>
#include <new>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

namespace core {

template <typename T>
struct PsramAlloc {
    using value_type = T;
    PsramAlloc() = default;
    template <typename U>
    PsramAlloc(const PsramAlloc<U> &) {}

    T *allocate(size_t n)
    {
#ifdef ESP_PLATFORM
        void *p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p == nullptr) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);
#else
        void *p = std::malloc(n * sizeof(T));
#endif
        if (p == nullptr) std::abort();   // built without exceptions: do not carry on silently
        return static_cast<T *>(p);
    }
    void deallocate(T *p, size_t) { std::free(p); }
};

template <typename T, typename U>
bool operator==(const PsramAlloc<T> &, const PsramAlloc<U> &) { return true; }
template <typename T, typename U>
bool operator!=(const PsramAlloc<T> &, const PsramAlloc<U> &) { return false; }

}  // namespace core
