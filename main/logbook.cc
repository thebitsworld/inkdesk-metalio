#include "logbook.h"

#include "metalio_bsp.h"
#include "safe_file.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>

namespace logbook {

namespace {

constexpr size_t kSize = 128 * 1024;
char* g_ring = nullptr;
size_t g_head = 0;   // next byte written
bool g_wrapped = false;
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
vprintf_like_t g_serial = nullptr; // the log's own output (the serial port)

int Hook(const char* fmt, va_list args) {
    va_list copy;
    va_copy(copy, args);
    char line[256];
    const int n = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > 0 && g_ring != nullptr) {
        const size_t len = std::min<size_t>(static_cast<size_t>(n), sizeof(line) - 1);
        portENTER_CRITICAL_SAFE(&g_lock);
        for (size_t i = 0; i < len; ++i) {
            g_ring[g_head++] = line[i];
            if (g_head == kSize) {
                g_head = 0;
                g_wrapped = true;
            }
        }
        portEXIT_CRITICAL_SAFE(&g_lock);
    }
    return g_serial ? g_serial(fmt, args) : vprintf(fmt, args);
}

const char* ResetReason() {
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "bật nguồn";
    case ESP_RST_SW: return "khởi động lại bằng phần mềm";
    case ESP_RST_PANIC: return "LỖI (panic)";
    case ESP_RST_INT_WDT: return "LỖI (treo ngắt)";
    case ESP_RST_TASK_WDT: return "LỖI (treo tác vụ)";
    case ESP_RST_WDT: return "LỖI (watchdog)";
    case ESP_RST_BROWNOUT: return "sụt nguồn";
    case ESP_RST_DEEPSLEEP: return "thức từ ngủ sâu";
    default: return "khác";
    }
}

} // namespace

void Start() {
    if (g_ring != nullptr) return;
    g_ring = static_cast<char*>(heap_caps_malloc(kSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (g_ring == nullptr) return;
    g_serial = esp_log_set_vprintf(&Hook);
}

std::string SaveToCard() {
    if (g_ring == nullptr || !metalio_sd_mounted()) return {};
    char name[64];
    const time_t now = time(nullptr);
    struct tm t = {};
    localtime_r(&now, &t);
    strftime(name, sizeof(name), "inkdesk-nhat-ky-%Y%m%d-%H%M.txt", &t);
    const std::string path = std::string(METALIO_SD_MOUNT) + "/" + name;
    // A copy first: the log keeps growing while the card is written.
    char* copy = static_cast<char*>(heap_caps_malloc(kSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (copy == nullptr) return {};
    size_t len = 0;
    portENTER_CRITICAL_SAFE(&g_lock);
    if (g_wrapped) {
        memcpy(copy, g_ring + g_head, kSize - g_head);
        memcpy(copy + (kSize - g_head), g_ring, g_head);
        len = kSize;
    } else {
        memcpy(copy, g_ring, g_head);
        len = g_head;
    }
    portEXIT_CRITICAL_SAFE(&g_lock);
    FILE* f = fopen(TmpPathOf(path).c_str(), "wb");
    bool ok = f != nullptr;
    if (ok) {
        const metalio_battery_t b = metalio_battery();
        ok = fprintf(f,
                     "inkdesk %s (%s %s)\nLần khởi động này: %s\nPin: %d%% %d mV%s\nBộ nhớ trống: trong %u, PSRAM %u\n"
                     "Thời gian: %s\n----\n",
                     esp_app_get_description()->version, esp_app_get_description()->date,
                     esp_app_get_description()->time, ResetReason(), b.level, b.mv, b.charging ? " đang sạc" : "",
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), asctime(&t)) > 0;
        // From the first whole line when the ring wrapped.
        size_t start = 0;
        if (g_wrapped) {
            while (start < len && copy[start] != '\n') ++start;
            if (start < len) ++start;
        }
        ok = ok && fwrite(copy + start, 1, len - start, f) == len - start;
        ok = CommitFile(f, path, ok);
    }
    heap_caps_free(copy);
    if (!ok) return {};
    ESP_LOGI("logbook", "log saved to %s", path.c_str());
    return name;
}

} // namespace logbook
