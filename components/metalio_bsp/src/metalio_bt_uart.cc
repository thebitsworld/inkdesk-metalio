// inkdesk: UART1 owner (see metalio_bt_uart.h). The mode sequence and the
// line reader come from CloudZao v2.0.83 periph/metalio_audio.cc and
// common/audio/bluetooth/bluetooth_audio.cc (MIT).

#include "metalio_bt_uart.h"

#include "config.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include <driver/uart.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#define TAG "BtUart"

namespace bt_uart {
namespace {

constexpr uart_port_t kUart = UART_NUM_1;
constexpr int64_t kBootSettleUs = 700000; // vendor: settle time after the chip powers up
constexpr int kAckTimeoutMs = 1000;       // vendor: wait for "SET MODE 1"

StaticSemaphore_t s_lock_storage;
SemaphoreHandle_t s_lock = nullptr;
portMUX_TYPE s_lock_init = portMUX_INITIALIZER_UNLOCKED;
std::atomic<bool> s_mode1{false};

SemaphoreHandle_t Lock() {
    portENTER_CRITICAL(&s_lock_init);
    if (s_lock == nullptr) s_lock = xSemaphoreCreateMutexStatic(&s_lock_storage);
    portEXIT_CRITICAL(&s_lock_init);
    return s_lock;
}

bool Install() {
    uart_config_t cfg = {};
    cfg.baud_rate = 115200;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(kUart, 1024, 0, 0, nullptr, 0) != ESP_OK) {
        ESP_LOGW(TAG, "UART install failed");
        return false;
    }
    if (uart_param_config(kUart, &cfg) != ESP_OK ||
        uart_set_pin(kUart, BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        ESP_LOGW(TAG, "UART setup failed");
        uart_driver_delete(kUart);
        return false;
    }
    return true;
}

} // namespace

Session::Session(int timeout_ms) {
    locked_ = xSemaphoreTake(Lock(), pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
    if (!locked_) {
        ESP_LOGW(TAG, "port busy");
        return;
    }
    ok_ = Install();
}

Session::~Session() {
    if (ok_) {
        uart_wait_tx_done(kUart, pdMS_TO_TICKS(50));
        uart_driver_delete(kUart);
    }
    if (locked_) xSemaphoreGive(s_lock);
}

bool Session::Send(const char* line) {
    if (!ok_) return false;
    uart_flush_input(kUart);
    const int n = static_cast<int>(strlen(line));
    return uart_write_bytes(kUart, line, n) == n;
}

bool Session::WaitLine(const char* prefix, char* out, size_t size, int timeout_ms) {
    if (!ok_) return false;
    char line[256];
    size_t len = 0;
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (esp_timer_get_time() < deadline) {
        uint8_t c;
        if (uart_read_bytes(kUart, &c, 1, pdMS_TO_TICKS(20)) != 1) continue;
        if (c == '\r' || c == '\n') {
            line[len] = 0;
            const char* p = line;
            while (*p == ' ') ++p;
            if (len > 0) ESP_LOGD(TAG, "bt: %s", p);
            if (len > 0 && (strstr(p, prefix) != nullptr || strstr(p, "ERROR") || strstr(p, "FAIL"))) {
                if (out && size) snprintf(out, size, "%s", p);
                return strstr(p, prefix) != nullptr;
            }
            len = 0;
        } else if (c >= 32 && c < 127 && len + 1 < sizeof(line)) {
            line[len++] = static_cast<char>(c);
        }
    }
    return false;
}

bool Session::EnterMode1(int attempts) {
    if (!ok_) return false;
    const int64_t now = esp_timer_get_time();
    if (now < kBootSettleUs) vTaskDelay(pdMS_TO_TICKS((kBootSettleUs - now) / 1000 + 1));
    char reply[128];
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(1000));
        if (!Send("AT+RX=2\r\n")) break;
        vTaskDelay(pdMS_TO_TICKS(700));
        if (!Send("AT+MODE=1\r\n")) break;
        if (WaitLine("SET MODE 1", reply, sizeof(reply), kAckTimeoutMs)) {
            s_mode1.store(true);
            ESP_LOGI(TAG, "mode 1 (local audio) set");
            return true;
        }
        ESP_LOGW(TAG, "mode 1 not confirmed (attempt %d/%d)", attempt + 1, attempts);
    }
    s_mode1.store(false);
    return false;
}

bool Mode1Confirmed() {
    return s_mode1.load();
}

void ForgetMode() {
    s_mode1.store(false);
}

} // namespace bt_uart
