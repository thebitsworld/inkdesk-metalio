#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <chrono>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
#define MALLOC_CAP_DEFAULT 8
#define MALLOC_CAP_DMA 16
inline void* heap_caps_malloc(size_t n, uint32_t) { return malloc(n); }
inline void* heap_caps_aligned_alloc(size_t a, size_t n, uint32_t) { return aligned_alloc(a, (n + a - 1) / a * a); }
inline void heap_caps_free(void* p) { free(p); }
inline size_t heap_caps_get_free_size(uint32_t) { return 1 << 24; }
inline size_t heap_caps_get_largest_free_block(uint32_t) { return 1 << 24; }
inline size_t heap_caps_get_total_size(uint32_t) { return 1 << 24; }
inline bool esp_ptr_external_ram(const void*) { return false; }
inline bool esp_ptr_internal(const void*) { return true; }
inline int64_t esp_timer_get_time() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
#define ESP_LOGE(t, f, ...) fprintf(stderr, "E %s: " f "\n", t, ##__VA_ARGS__)
#define ESP_LOGI(t, f, ...) fprintf(stderr, "I %s: " f "\n", t, ##__VA_ARGS__)
#define ESP_LOGD(t, f, ...) do {} while (0)
#define ESP_LOGW(t, f, ...) fprintf(stderr, "W %s: " f "\n", t, ##__VA_ARGS__)
