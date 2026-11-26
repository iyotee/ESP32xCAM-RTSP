// Frame/heap allocation that prefers PSRAM and falls back to internal RAM.
// Boards without PSRAM (or with it disabled) still stream, at reduced quality.
#pragma once

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <stddef.h>

namespace memcaps {

inline int caps() {
  return psramFound() ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                      : (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

inline bool hasPsram() { return psramFound(); }

inline void *malloc(size_t size) { return heap_caps_malloc(size, caps()); }

inline void *realloc(void *ptr, size_t size) { return heap_caps_realloc(ptr, size, caps()); }

inline void free(void *ptr) { heap_caps_free(ptr); }

}  // namespace memcaps
