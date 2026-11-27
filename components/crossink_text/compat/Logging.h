#pragma once
// inkdesk: CrossInk's LOG_* macros mapped onto ESP-IDF logging.
#include <esp_log.h>

#define LOG_ERR(origin, format, ...) ESP_LOGE(origin, format, ##__VA_ARGS__)
#define LOG_INF(origin, format, ...) ESP_LOGI(origin, format, ##__VA_ARGS__)
#define LOG_DBG(origin, format, ...) ESP_LOGD(origin, format, ##__VA_ARGS__)
