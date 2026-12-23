// Large helper objects that stay for good, in PSRAM instead of the scarce internal RAM (Wi-Fi and TLS
// need that). For tasks with a small stack that would otherwise use a plain "static core::Spool sp;":
//
//   static core::Spool &sp = keep<core::Spool>();   // created at the first use
//
// Not for tasks that write to the flash directly from it, and not inside critical sections.
#pragma once

#include <cstdlib>
#include <new>

#include "esp_heap_caps.h"

template <typename T>
T &keep()
{
    void *p = heap_caps_malloc(sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == nullptr) abort();   // as with any other object that does not fit
    return *new (p) T;
}
