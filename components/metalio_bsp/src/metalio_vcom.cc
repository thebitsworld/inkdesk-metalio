// inkdesk: read the panel's per-unit VCOM from the Bluetooth chip at boot.
// Port of the read path of CloudZao v2.0.83 periph/panel_vcom.cc and the
// mode setup of periph/metalio_audio.cc (UART1 115200 on GPIO39/38):
//   AT+RX=2, wait 700 ms, AT+MODE=1 -> "SET MODE 1", then
//   AT+RDATA=470 -> "AT+RDATA=470,V1|<-mV>|<panel id>".
// Slot 470 is written by the vendor's calibration tool; a unit without a
// valid record keeps EPD_VCOM_MV (the vendor then uses its "black depth"
// setting: 1200/1600/2000 mV, default 1200). The owner's unit answers
// "AT ERROR" (no record) as of 27 November 2026. Writing is not ported.

#include "metalio_bsp.h"

#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <driver/uart.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "PanelVcom"

namespace {

constexpr uart_port_t kUart = UART_NUM_1;
constexpr int kSlot = 470;
constexpr int64_t kBootSettleUs = 700000; // vendor: settle time after the chip powers up

char s_panel_id[80] = {};
int s_loaded_mv = 0;

// Collect lines until one starts with `prefix` (or ERROR/FAIL), or time out.
bool WaitLine(const char* prefix, char* out, size_t size, int timeout_ms) {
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
                snprintf(out, size, "%s", p);
                return strstr(p, prefix) != nullptr;
            }
            len = 0;
        } else if (c >= 32 && c < 127 && len + 1 < sizeof(line)) {
            line[len++] = static_cast<char>(c);
        }
    }
    return false;
}

bool Send(const char* command) {
    uart_flush_input(kUart);
    const int n = static_cast<int>(strlen(command));
    return uart_write_bytes(kUart, command, n) == n;
}

bool ValidPanelId(const char* s) {
    if (*s == 0 || strlen(s) >= sizeof(s_panel_id)) return false;
    for (; *s; ++s) {
        const char c = *s;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return false;
    }
    return true;
}

const char* ReadVcom(int* mv) {
    char reply[256];
    if (esp_timer_get_time() < kBootSettleUs) vTaskDelay(pdMS_TO_TICKS((kBootSettleUs - esp_timer_get_time()) / 1000 + 1));
    bool mode = false;
    for (int attempt = 0; attempt < 4 && !mode; ++attempt) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(1000));
        if (!Send("AT+RX=2\r\n")) return "uart write";
        vTaskDelay(pdMS_TO_TICKS(700));
        if (!Send("AT+MODE=1\r\n")) return "uart write";
        mode = WaitLine("SET MODE 1", reply, sizeof(reply), 1000);
    }
    if (!mode) return "no mode-1 reply";
    char command[32], prefix[32];
    snprintf(command, sizeof(command), "AT+RDATA=%d\r\n", kSlot);
    snprintf(prefix, sizeof(prefix), "AT+RDATA=%d,", kSlot);
    if (!Send(command)) return "uart write";
    if (!WaitLine("AT+RDATA=", reply, sizeof(reply), 1800)) return "no RDATA reply";
    if (strncmp(reply, prefix, strlen(prefix)) != 0) return "RDATA reply invalid";
    const char* payload = reply + strlen(prefix);
    if (strncmp(payload, "V1|", 3) != 0) return "no VCOM record";
    char* end = nullptr;
    const long value = strtol(payload + 3, &end, 10);
    if (end == payload + 3 || *end != '|' || !ValidPanelId(end + 1)) return "VCOM record invalid";
    // Vendor rule: negative millivolts within the board range, 10 mV steps.
    if (value > -EPD_VCOM_MIN_MV || value < -EPD_VCOM_MAX_MV || value % 10 != 0) return "VCOM out of range";
    snprintf(s_panel_id, sizeof(s_panel_id), "%s", end + 1);
    *mv = static_cast<int>(-value);
    return nullptr;
}

void VcomTask(void*) {
    int mv = 0;
    const char* error = ReadVcom(&mv);
    if (error) {
        ESP_LOGW(TAG, "per-unit VCOM unavailable (%s): keeping %d mV", error, metalio_panel_vcom());
    } else {
        metalio_panel_set_vcom(mv);
        s_loaded_mv = mv;
        ESP_LOGI(TAG, "VCOM %d mV from the Bluetooth chip (panel %s)", mv, s_panel_id);
    }
    uart_driver_delete(kUart);
    vTaskDelete(nullptr);
}

} // namespace

namespace {
// UART setup and the exchange run off the boot path (about 2 s in all).
void SetupTask(void*) {
    uart_config_t cfg = {};
    cfg.baud_rate = 115200;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(kUart, 1024, 0, 0, nullptr, 0) != ESP_OK) {
        ESP_LOGW(TAG, "UART install failed");
        vTaskDelete(nullptr);
        return;
    }
    if (uart_param_config(kUart, &cfg) != ESP_OK ||
        uart_set_pin(kUart, BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        ESP_LOGW(TAG, "UART setup failed");
        uart_driver_delete(kUart);
        vTaskDelete(nullptr);
        return;
    }
    VcomTask(nullptr);
}
} // namespace

extern "C" void metalio_panel_load_vcom_async(void) {
    xTaskCreate(SetupTask, "panel_vcom", 4096, nullptr, 4, nullptr);
}

extern "C" int metalio_panel_loaded_vcom(void) {
    return s_loaded_mv;
}
