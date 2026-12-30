#pragma once
#include <stddef.h>
#include <stdlib.h>
#ifdef ESP32
#include <esp_heap_caps.h>
#endif

// Allocate from PSRAM (8-bit accessible) when available on ESP32-S3, falling back to DRAM.
inline void* allocPsramOrDram(size_t bytes) {
    if (bytes == 0) return nullptr;
#ifdef ESP32
    void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) return p;
#endif
    return malloc(bytes);
}

template <typename T>
inline T* allocPsramOrDramTyped(size_t count) {
    return static_cast<T*>(allocPsramOrDram(count * sizeof(T)));
}
