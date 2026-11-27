#pragma once
// inkdesk: minimal stand-in for <Arduino.h> so CrossInk libraries build on
// plain ESP-IDF (arduino-esp32 has no ESP32-S31 support). Add only what the
// ported code actually uses.
#include <cstdint>
#include <esp_timer.h>

inline uint32_t millis() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
inline uint32_t micros() { return static_cast<uint32_t>(esp_timer_get_time()); }
