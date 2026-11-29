// inkdesk: read the panel's per-unit VCOM from the Bluetooth chip at boot.
// Port of the read path of CloudZao v2.0.83 periph/panel_vcom.cc and the
// mode setup of periph/metalio_audio.cc (UART1 115200 on GPIO39/38):
//   AT+RX=2, wait 700 ms, AT+MODE=1 -> "SET MODE 1", then
//   AT+RDATA=470 -> "AT+RDATA=470,V1|<-mV>|<panel id>".
// Slot 470 is written by the vendor's calibration tool; a unit without a
// valid record keeps EPD_VCOM_MV (the vendor then uses its "black depth"
// setting: 1200/1600/2000 mV, default 1200). The owner's unit answers
// "AT ERROR" (no record) as of 27 November 2026. Writing is not ported.
// UART1 is shared with the audio mode: both go through bt_uart::Session.

#include "metalio_bsp.h"

#include "config.h"
#include "metalio_bt_uart.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "PanelVcom"

namespace {

constexpr int kSlot = 470;

char s_panel_id[80] = {};
int s_loaded_mv = 0;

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
    bt_uart::Session uart(10000);
    if (!uart.ok()) return "uart unavailable";
    if (!uart.EnterMode1(4)) return "no mode-1 reply";
    char reply[256];
    char command[32], prefix[32];
    snprintf(command, sizeof(command), "AT+RDATA=%d\r\n", kSlot);
    snprintf(prefix, sizeof(prefix), "AT+RDATA=%d,", kSlot);
    if (!uart.Send(command)) return "uart write";
    if (!uart.WaitLine("AT+RDATA=", reply, sizeof(reply), 1800)) return "no RDATA reply";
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

// The exchange runs off the boot path (about 2 s in all).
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
    vTaskDelete(nullptr);
}

} // namespace

extern "C" void metalio_panel_load_vcom_async(void) {
    xTaskCreate(VcomTask, "panel_vcom", 4096, nullptr, 4, nullptr);
}

extern "C" int metalio_panel_loaded_vcom(void) {
    return s_loaded_mv;
}
