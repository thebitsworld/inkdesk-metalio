// inkdesk: standby with light sleep, ported from CloudZao v2.0.83
// boards/common/power_policy/power_hw.cc (power_hw_light_sleep_once,
// standby rail park/restore, SD park/restore) without the network, audio,
// cellular and sd_access parts, which inkdesk does not have. See
// docs/vendor/power-policy.en.md for the full vendor sequence.
//
// Hardware order on entry: frontlight off, SD unmounted and pins held low,
// TPS65185 asleep, EPD bus low, accelerometer INT released. Every slice then
// masks the TCA9555 keys, arms P17 (power key -> TCA INT -> GPIO2, EXT1 low)
// plus a timer, cuts the P5 rail, latches the EPD bus and sleeps. Timer
// wakes leave everything parked; metalio_standby_exit restores it.

#include "metalio_bsp.h"

#include "bq27220_gauge.h"
#include "config.h"
#include "epd_board_metalio_eink4_plus.h"
#include "frontlight.h"
#include "metalio_accel.h"
#include "metalio_keys.h"
#include "metalio_sd_internal.h"
#include "metalio_touch.h"
#include "s31_sleep.h"

#include <cstdio>
#include <mutex>

#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
#include <hal/usb_serial_jtag_ll.h>
extern "C" bool usb_serial_jtag_is_connected(void);
#endif

#define TAG "Standby"

namespace {

enum : unsigned { kSd = 1u << 0, kTps = 1u << 1, kBus = 1u << 2, kRails = 1u << 3 };

bool s_parked = false;
bool s_sd_was_mounted = false;
unsigned s_applied = 0;
bool s_touch_paused = false; // inkdesk: vendor PauseStandbyBackgroundWork (touch sampling off while parked)
// inkdesk: what the exit has to resynchronise (battery filter, see ExitLocked).
int64_t s_parked_since_us = 0;
bool s_slept = false;
metalio_wake_t s_last_wake = METALIO_WAKE_OTHER;
// A park this long is a real standby, not a Desk minute tick (about 60 s):
// the battery filter (60 samples, one per 3 s monitor read) would lag as long.
constexpr int64_t kBatteryResyncAfterUs = 3LL * 60 * 1000 * 1000;

esp_err_t ExitLocked();

// The shared INT line (power key via TCA9555, accelerometer) must be idle high before arming EXT1.
bool WaitIntLineHigh() {
    gpio_set_direction(IO_EXPANDER_INT_GPIO, GPIO_MODE_INPUT);
    gpio_pullup_en(IO_EXPANDER_INT_GPIO);
    gpio_pulldown_dis(IO_EXPANDER_INT_GPIO);
    for (int i = 0; i < 30; ++i) {
        if (gpio_get_level(IO_EXPANDER_INT_GPIO) != 0) return true;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGW(TAG, "GPIO2 still low");
    return false;
}

// inkdesk: IDF 6.1 ext1_wakeup_prepare (sleep_modes.c) routes each EXT1 pad
// to the LP IO mux (LP_SYS pad_mux_sel), selects the LP GPIO function and,
// with RTC_PERIPH not forced on, enables the pad hold; nothing routes it
// back after the wake. GPIO2 is LP IO 2 on the S31, so after the first slice
// the digital GPIO (gpio_get_level, the TCA INT negedge interrupt that the
// keys and the accelerometer wait on) no longer saw the pad. Give it back to
// the digital GPIO matrix after every sleep, as before the first one.
void RestoreIntPinAfterSleep() {
    rtc_gpio_hold_dis(IO_EXPANDER_INT_GPIO);
    rtc_gpio_deinit(IO_EXPANDER_INT_GPIO);
    gpio_set_direction(IO_EXPANDER_INT_GPIO, GPIO_MODE_INPUT);
    gpio_pullup_en(IO_EXPANDER_INT_GPIO);
    gpio_pulldown_dis(IO_EXPANDER_INT_GPIO);
    gpio_set_intr_type(IO_EXPANDER_INT_GPIO, GPIO_INTR_NEGEDGE);
    gpio_intr_enable(IO_EXPANDER_INT_GPIO);
}

// Read P17 right after waking, before the key directions are restored.
bool PowerPinLow() {
    uint8_t port = 0xFF;
    if (!epd_board_metalio_eink4_plus_ioexp_read_port(EPD_IO_POWER >> 3, &port)) return false;
    return (port & (1u << (EPD_IO_POWER & 7))) == 0;
}

// Remounting the SD card disturbs the USB Serial/JTAG PHY (vendor
// ReviveUsjAfterSdRestore): turn it back on so the serial log returns.
void ReviveUsbSerial() {
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
    usb_serial_jtag_ll_enable_bus_clock(true);
    usb_serial_jtag_ll_phy_set_defaults();
    usb_serial_jtag_ll_phy_enable_pad(true);
    for (int waited = 0; waited < 800 && !usb_serial_jtag_is_connected(); waited += 20) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
#endif
}

} // namespace

std::mutex& MetalioPanelMutex(); // metalio_bsp.cc: held for every waveform
void MetalioPanelFastEndLocked(); // metalio_bsp.cc: ends a fast session, rails off

extern "C" bool metalio_standby_active(void) {
    return s_parked;
}

extern "C" esp_err_t metalio_standby_enter(void) {
    // inkdesk: the audio path off first: amplifier, I2S DMA (which would hold
    // light sleep off) and queues. P14 stays on, as before audio existed.
    metalio_audio_close();
    // inkdesk: never park the TPS and tear down the LCD bus under a running waveform.
    std::lock_guard<std::mutex> panel_lock(MetalioPanelMutex());
    if (s_parked) return ESP_OK;
    if (metalio_usb_disk_active()) return ESP_ERR_INVALID_STATE;
    // inkdesk: a game's fast session never outlives standby; the rails go down
    // through the normal sequence before the TPS is put to sleep.
    MetalioPanelFastEndLocked();
    // inkdesk: no touch polling on the shared I2C bus while parked, and no taps
    // queued between slices to be replayed after wake (vendor pauses it too).
    metalio_touch_set_feed_paused(true);
    s_touch_paused = true;
    Frontlight::GetInstance().ForceAllLow();
    s_sd_was_mounted = metalio_sd_mounted();
    metalio_sd_park();
    s_applied = kSd;
    esp_err_t err = epd_board_metalio_eink4_plus_tps_enter_sleep();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TPS sleep failed: %s", esp_err_to_name(err));
        ExitLocked();
        return err;
    }
    s_applied |= kTps;
    epd_board_metalio_eink4_plus_bus_hold_low();
    s_applied |= kBus;
    MetalioAccel_ReleaseIntLine();
    s_parked_since_us = esp_timer_get_time();
    s_slept = false;
    s_last_wake = METALIO_WAKE_OTHER;
    s_parked = true;
    ESP_LOGI(TAG, "entered (sd was %s)", s_sd_was_mounted ? "mounted" : "not mounted");
    return ESP_OK;
}

extern "C" esp_err_t metalio_standby_sleep(uint32_t max_ms, metalio_wake_t* why) {
    *why = METALIO_WAKE_OTHER;
    if (!s_parked) return ESP_ERR_INVALID_STATE;
    // inkdesk: read before the key ports are masked (needs the key driver running).
    const bool held_before = MetalioKeys_IsDown(3);
    esp_err_t err = MetalioKeys_MaskForSleep();
    if (err != ESP_OK) {
        MetalioKeys_ResumeAfterSleep();
        return err;
    }
    if (MetalioKeys_HasPowerClick()) { // pressed while we were parking
        // inkdesk: only report the key once the key ports are restored; a failed
        // restore left the keys dead after wake. The next slice retries it.
        err = MetalioKeys_ResumeAfterSleep();
        if (err != ESP_OK) return err;
        *why = METALIO_WAKE_POWER_KEY;
        s_last_wake = METALIO_WAKE_POWER_KEY;
        return ESP_OK;
    }
    if (!epd_board_metalio_eink4_plus_ioexp_enable_power_wake_pin()) {
        // inkdesk: P17 low, or the expander did not answer. A press that started
        // in this slice wakes us; a key that was already down before it is stuck
        // (a case, a bag) and used to fail every slice, so the device never slept
        // again: sleep on the timer (the TCA INT was cleared by the read, the
        // key's release still wakes us), the caller sees it as stuck.
        const bool pressed = PowerPinLow();
        if (pressed && !held_before) {
            err = MetalioKeys_ResumeAfterSleep();
            if (err != ESP_OK) return err;
            *why = METALIO_WAKE_POWER_KEY;
            s_last_wake = METALIO_WAKE_POWER_KEY;
            return ESP_OK;
        }
        if (!pressed) {
            MetalioKeys_ResumeAfterSleep();
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (!WaitIntLineHigh()) {
        MetalioKeys_ResumeAfterSleep();
        return ESP_ERR_INVALID_STATE;
    }
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    err = esp_sleep_enable_ext1_wakeup_io(1ULL << static_cast<unsigned>(IO_EXPANDER_INT_GPIO), ESP_EXT1_WAKEUP_ANY_LOW);
    if (err == ESP_OK && max_ms > 0) err = esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(max_ms) * 1000);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wake source setup failed: %s", esp_err_to_name(err));
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        MetalioKeys_ResumeAfterSleep();
        return err;
    }
    // Responsibility for restoring P5 is taken before the first write attempt.
    s_applied |= kRails;
    Frontlight::GetInstance().ForceAllLow();
    err = epd_board_metalio_eink4_plus_sleep_cut_rails();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "P5 cut failed: %s", esp_err_to_name(err));
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        MetalioKeys_ResumeAfterSleep();
        return err;
    }
    epd_board_metalio_eink4_plus_bus_latch_for_sleep();

    fflush(stdout);
    s31_sleep::BeginCycle();
    s31_sleep::Checkpoint(s31_sleep::Phase::BeforeSleep, s_applied);
    err = s31_sleep::LightSleep(s_applied);
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    const bool power_low = PowerPinLow();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    RestoreIntPinAfterSleep();
    s_slept = true;
    s_last_wake = METALIO_WAKE_OTHER;
    const esp_err_t keys_err = MetalioKeys_ResumeAfterSleep();
    s31_sleep::Checkpoint(s31_sleep::Phase::KeysRestored, s_applied);
    esp_rom_printf("Standby: wake err=%d cause=%d power_low=%d\n", static_cast<int>(err), static_cast<int>(cause),
                   power_low ? 1 : 0);
    if (err != ESP_OK) return err;
    if (keys_err != ESP_OK) return keys_err;
    // EXT1 is shared with the accelerometer: only a pressed power key counts.
    if (power_low || MetalioKeys_HasPowerClick() || MetalioKeys_IsDown(3)) {
        *why = METALIO_WAKE_POWER_KEY;
    } else if (cause == ESP_SLEEP_WAKEUP_TIMER) {
        *why = METALIO_WAKE_TIMER;
    }
    // A key down before the slice and still down is stuck (the caller treats
    // it as a timer wake too): not a resume for the battery filter.
    s_last_wake = (held_before && MetalioKeys_IsDown(3)) ? METALIO_WAKE_TIMER : *why;
    return ESP_OK;
}

extern "C" esp_err_t metalio_standby_exit(void) {
    std::lock_guard<std::mutex> panel_lock(MetalioPanelMutex());
    return ExitLocked();
}

namespace {

esp_err_t ExitLocked() {
    esp_err_t result = ESP_OK;
    bool rails_restored = false;
    if (s_applied & kRails) {
        // The panel needs P5; retry a few times before giving up.
        esp_err_t err = ESP_FAIL;
        for (int i = 0; i < 5 && err != ESP_OK; ++i) {
            err = epd_board_metalio_eink4_plus_sleep_restore_rails();
            if (err != ESP_OK) vTaskDelay(pdMS_TO_TICKS(200));
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "P5 restore failed: %s", esp_err_to_name(err));
            result = err;
        }
        rails_restored = (err == ESP_OK);
        Frontlight::GetInstance().ForceAllLow();
    }
    if (s_applied & kBus) epd_board_metalio_eink4_plus_bus_restore(); // the panel driver powers the TPS on demand
    if (s_applied & kSd) {
        if (s_sd_was_mounted) {
            const esp_err_t err = metalio_sd_mount(); // also releases the pin holds
            if (err != ESP_OK) ESP_LOGW(TAG, "SD remount failed: %s", esp_err_to_name(err));
        } else {
            const gpio_num_t pins[] = {SDMMC_CLK_PIN, SDMMC_CMD_PIN, SDMMC_D0_PIN,
                                       SDMMC_D1_PIN,  SDMMC_D2_PIN,  SDMMC_D3_PIN};
            for (gpio_num_t pin : pins) gpio_hold_dis(pin);
        }
        ReviveUsbSerial();
    }
    MetalioAccel_Init(); // ReleaseIntLine deinitialised it
    // inkdesk: a slice whose key restore failed left the side keys masked and
    // unsampled; leaving standby (power off attempt, failed re-entry) must not
    // keep them dead.
    if (!MetalioKeys_IsReady()) {
        const esp_err_t err = MetalioKeys_ResumeAfterSleep();
        if (err != ESP_OK) ESP_LOGW(TAG, "key restore failed: %s", esp_err_to_name(err));
    }
    // Kept in RTC memory across a reset: the next boot log shows phase=9 if
    // the last standby ended through this path.
    s31_sleep::Checkpoint(s31_sleep::Phase::Restored, s_applied);
    // inkdesk: the touch controller may have been off with P5; its INT_MODE
    // is back to the default then (the SD remount above gave it boot time).
    if (rails_restored) metalio_touch_reapply_config();
    // inkdesk: the vendor resets the battery filter on every standby resume
    // (power_lifecycle.cc), otherwise the shown level trails the voltage for
    // the filter's 3 min after a long standby. The Desk face leaves standby
    // for each minute tick (timer wake, ~60 s parked): not those, so its
    // level keeps its smoothing and does not blank every minute.
    if (s_slept && (s_last_wake != METALIO_WAKE_TIMER ||
                    esp_timer_get_time() - s_parked_since_us >= kBatteryResyncAfterUs)) {
        Bq27220Gauge::GetInstance().ResetFilter();
    }
    s_slept = false;
    s_applied = 0;
    s_parked = false;
    if (s_touch_paused) {
        s_touch_paused = false;
        metalio_touch_set_feed_paused(false);
    }
    ESP_LOGI(TAG, "exited");
    return result;
}

} // namespace
