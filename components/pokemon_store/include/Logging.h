#pragma once
// LOG_ERR / LOG_INF / LOG_DBG as the game calls them: LOG_xxx("Tag", fmt, ...).
#ifdef ESP_PLATFORM
#include "esp_log.h"
#define LOG_ERR(origin, format, ...) ESP_LOGE(origin, format, ##__VA_ARGS__)
#define LOG_INF(origin, format, ...) ESP_LOGI(origin, format, ##__VA_ARGS__)
#define LOG_DBG(origin, format, ...) ESP_LOGD(origin, format, ##__VA_ARGS__)
#else
#include <cstdio>
#define LOG_ERR(origin, format, ...) std::fprintf(stderr, "[ERR %s] " format "\n", origin, ##__VA_ARGS__)
#define LOG_INF(origin, format, ...) std::fprintf(stderr, "[INF %s] " format "\n", origin, ##__VA_ARGS__)
#define LOG_DBG(origin, format, ...) ((void)0)
#endif
