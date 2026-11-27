// inkdesk: battery monitor. Reads the BQ27220 gauge every few seconds in a
// low-priority task, like the vendor's system monitor (periph/
// metalio_sys_mon.cc), so the charger's battery protection (cx25601n.cc,
// GetCachedBatteryLevel) always sees a fresh level and the app can read the
// state without touching I2C.

#include "metalio_bsp.h"

#include "bq27220_gauge.h"

#include <atomic>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "Battery"

namespace {

constexpr int kPeriodMs = 3000;

std::atomic<int> s_level{-1};
std::atomic<int> s_mv{0};
std::atomic<bool> s_charging{false};
TaskHandle_t s_task = nullptr;

void Sample() {
    auto& gauge = Bq27220Gauge::GetInstance();
    int level = -1;
    bool charging = false, discharging = false;
    if (gauge.GetBatteryLevel(level, charging, discharging)) {
        s_level = level;
        s_charging = charging;
    }
    uint16_t mv = 0;
    if (gauge.GetVoltageMv(mv)) s_mv = mv;
}

void MonitorTask(void*) {
    while (true) {
        Sample();
        vTaskDelay(pdMS_TO_TICKS(kPeriodMs));
    }
}

} // namespace

extern "C" void metalio_battery_start(void) {
    if (s_task != nullptr) return;
    Sample(); // a value before the first screen is drawn
    if (xTaskCreate(MonitorTask, "battery", 3072, nullptr, 1, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "monitor task not created");
    }
}

extern "C" metalio_battery_t metalio_battery(void) {
    metalio_battery_t b;
    b.level = s_level.load();
    b.mv = s_mv.load();
    b.charging = s_charging.load();
    return b;
}
