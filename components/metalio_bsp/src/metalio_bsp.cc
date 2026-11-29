// inkdesk: board bring-up and panel refresh on top of the vendor drivers.
// Sequence and refresh guards follow CloudZao v2.0.83
// (metalio_e_ink4_plus_board.cc, display/epd_refresh.cc); the LVGL, cloud,
// audio and standby parts are left out.

#include "metalio_bsp.h"

#include "bq27220_gauge.h"
#include "config.h"
#include "epd_board_metalio_eink4_plus.h"
#include "epd_flash_guard.h"
#include "frontlight.h"
extern "C" {
#include "lcd_driver.h" // vendor C header without extern "C" guards
}
#include "metalio_accel.h"
#include "metalio_epd.h"
#include "metalio_keys.h"
#include "metalio_power.h"
#include "metalio_rtc.h"
#include "s31_sleep.h"
#include "metalio_touch.h"
#include "metalio_vibe.h"
#include "my_waveform.h"
#if CONFIG_METALIO_TOUCH_UPGRADE_ON_BOOT
#include "metalio_touch_upgrade.h"
#endif

#include <algorithm>
#include <mutex>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#if CONFIG_PM_ENABLE
#include <esp_pm.h>
#endif

#define TAG "MetalioBsp"

namespace {

constexpr int kTemperatureC = 25; // vendor passes a fixed 25 °C to every waveform

metalio_bsp_status_t s_status = {};
int s_vcom_mv = EPD_VCOM_MV;
bool s_first_frame = true;
std::mutex s_panel_mutex; // one waveform at a time
#if CONFIG_PM_ENABLE
esp_pm_lock_handle_t s_pm_cpu = nullptr;
esp_pm_lock_handle_t s_pm_sleep = nullptr;
#endif

// Keep the CPU at full speed and out of light sleep while the LCD peripheral
// streams a waveform (the vendor's PowerHwCpuFreqHold).
class PanelPowerHold {
public:
    PanelPowerHold() {
#if CONFIG_PM_ENABLE
        if (s_pm_cpu) esp_pm_lock_acquire(s_pm_cpu);
        if (s_pm_sleep) esp_pm_lock_acquire(s_pm_sleep);
#endif
    }
    ~PanelPowerHold() {
#if CONFIG_PM_ENABLE
        if (s_pm_sleep) esp_pm_lock_release(s_pm_sleep);
        if (s_pm_cpu) esp_pm_lock_release(s_pm_cpu);
#endif
    }
};

// inkdesk: the canvas can be turned a quarter either way (Desk's landscape
// face): 0 portrait, 1 landscape turned clockwise, 2 portrait upside
// down, 3 landscape counter-clockwise.
int s_rotation = 0;

bool Landscape() { return s_rotation == 1 || s_rotation == 3; }
int CanvasW() { return Landscape() ? METALIO_LOGICAL_H : METALIO_LOGICAL_W; }
int CanvasH() { return Landscape() ? METALIO_LOGICAL_W : METALIO_LOGICAL_H; }

// A rectangle of the turned canvas in portrait coordinates.
void CanvasToPortrait(int& x, int& y, int& w, int& h) {
    if (s_rotation == 0) return;
    const int cx = x, cy = y, cw = w, ch = h;
    if (s_rotation == 2) {
        x = METALIO_LOGICAL_W - cx - cw;
        y = METALIO_LOGICAL_H - cy - ch;
        return;
    }
    if (s_rotation == 1) {
        x = METALIO_LOGICAL_W - cy - ch;
        y = cx;
    } else {
        x = cy;
        y = METALIO_LOGICAL_H - cx - cw;
    }
    w = ch;
    h = cw;
}

EpdRect LogicalToPhysical(int x, int y, int w, int h) {
    // Same mapping as the vendor's epd_logical_to_physical: xP = yL, yP = W-1-xL.
    EpdRect r;
    r.x = y;
    r.y = METALIO_LOGICAL_W - x - w;
    r.width = h;
    r.height = w;
    return r;
}

// Clips to the (turned) canvas, then gives portrait coordinates.
bool ClipLogical(int& x, int& y, int& w, int& h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    w = std::min(w, CanvasW() - x);
    h = std::min(h, CanvasH() - y);
    if (w <= 0 || h <= 0) return false;
    CanvasToPortrait(x, y, w, h);
    return true;
}

EpdDrawMode ModeFor(metalio_refresh_t kind) {
    switch (kind) {
    case METALIO_REFRESH_GRAY: return MODE_GL16;
    case METALIO_REFRESH_FAST: return MODE_DU;
    default: return MODE_GC16;
    }
}

esp_err_t Refresh(metalio_refresh_t kind, const EpdRect* area) {
    if (!s_status.epd) return ESP_ERR_INVALID_STATE;
    std::lock_guard<std::mutex> panel_lock(s_panel_mutex);
    // inkdesk: standby parks the panel under this lock; a refresh from another
    // task (battery notice) would power the TPS and re-init the bus mid-park.
    if (metalio_standby_active()) return ESP_ERR_INVALID_STATE;
    EpdiyHighlevelState* hl = MetalioEpd_Hl();
    const EpdDrawMode mode = ModeFor(kind);

    // Flash writes stall the cache and starve the LCD bounce buffers: hold
    // off NVS (wrapped in epd_nvs_guard.cc) for the whole waveform.
    EpdFlashGuard flash_guard;
    PanelPowerHold power_hold;
    const int64_t start = esp_timer_get_time();

    metalio_touch_set_feed_paused(true); // TPS power-up shares the I2C bus with touch
    epd_poweron();
    if (s_first_frame) epd_lcd_prime_white_border(true);
    metalio_touch_set_feed_paused(false);

    EpdDrawError result = EPD_DRAW_SUCCESS;
    if (!epd_board_metalio_eink4_plus_tps_ok()) {
        result = EPD_DRAW_EMPTY_LINE_QUEUE;
    } else if (kind == METALIO_REFRESH_CLEAN || s_first_frame) {
        // The panel state is unknown at boot: clear it before trusting the back buffer.
        result = epd_clear_checked();
        if (result == EPD_DRAW_SUCCESS) result = epd_hl_update_screen_from_white(hl, MODE_GC16, kTemperatureC);
    } else if (area != nullptr) {
        result = epd_hl_update_area(hl, mode, kTemperatureC, *area);
    } else if (kind == METALIO_REFRESH_FULL || kind == METALIO_REFRESH_GRAY) {
        // GRAY drives every pixel through the GL16 waveform, as the vendor's
        // default "Clear" profile does for reading pages; a differential GL16
        // left ghosting after a few page turns on the owner's unit.
        result = epd_hl_update_screen_full(hl, mode, kTemperatureC);
    } else {
        result = epd_hl_update_screen(hl, mode, kTemperatureC);
    }

    if ((result & EPD_DRAW_EMPTY_LINE_QUEUE) && epd_board_metalio_eink4_plus_tps_ok()) {
        // An interrupted waveform leaves the optical state unknown: recover once.
        ESP_LOGW(TAG, "scan underrun; recover with clear and full GC16");
        result = epd_clear_checked();
        if (result != EPD_DRAW_SUCCESS) {
            epd_poweroff();
            vTaskDelay(pdMS_TO_TICKS(20));
            epd_poweron();
            result = epd_clear_checked();
        }
        if (result == EPD_DRAW_SUCCESS) result = epd_hl_update_screen_from_white(hl, MODE_GC16, kTemperatureC);
    }
    if (s_first_frame) {
        epd_lcd_prime_white_border(false);
        if (result == EPD_DRAW_SUCCESS) s_first_frame = false;
    }
    epd_poweroff();

    ESP_LOGI(TAG, "refresh kind=%d mode=0x%x %s in %lld ms -> 0x%x", static_cast<int>(kind),
             static_cast<unsigned>(mode), area ? "area" : "screen",
             static_cast<long long>((esp_timer_get_time() - start) / 1000), static_cast<unsigned>(result));
    return result == EPD_DRAW_SUCCESS ? ESP_OK : ESP_FAIL;
}

} // namespace

// inkdesk: metalio_standby.cc parks and restores the panel under the same lock.
std::mutex& MetalioPanelMutex() {
    return s_panel_mutex;
}

extern "C" esp_err_t metalio_bsp_init(void) {
    // Vendor startup order: record the previous sleep trace, then set the
    // S31 calibration bias that light-sleep wake relies on (s31_sleep.cc).
    s31_sleep::CaptureReset();
    s31_sleep::Init();
#if CONFIG_PM_ENABLE
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "panel_cpu", &s_pm_cpu);
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "panel_awake", &s_pm_sleep);
#endif
    s_status.epd = MetalioEpd_Init();
    if (!s_status.epd) {
        ESP_LOGE(TAG, "panel init failed");
        return ESP_FAIL;
    }
    metalio_panel_set_vcom(s_vcom_mv);
#if CONFIG_METALIO_TOUCH_UPGRADE_ON_BOOT
    if (!MetalioTouch_UpgradeOnBoot()) ESP_LOGE(TAG, "touch upgrade failed; continuing with touch probe");
#endif
    MetalioPower_Init();
    metalio_battery_start();

    // The vendor defers frontlight output until the Bluetooth chip's shared
    // power reset ends; inkdesk does not reset that rail at boot yet.
    auto& fl = Frontlight::GetInstance();
    fl.Init(FL_COOL_PIN, FL_WARM_PIN);
    fl.SetOutputDeferred(false);

    MetalioRtc_Init();
    MetalioAccel_Init();
    s_status.touch = metalio_touch_init();
    MetalioVibe_Init();
    MetalioKeys_Init();

    metalio_panel_load_vcom_async();

    s_status.keys = MetalioKeys_IsReady();
    s_status.gauge = Bq27220Gauge::GetInstance().IsReady();
    s_status.rtc = MetalioRtc_Ok();
    s_status.accel = MetalioAccel_Ok();
    ESP_LOGI(TAG, "ready epd=%d touch=%d keys=%d gauge=%d rtc=%d accel=%d vcom=%d mV", s_status.epd,
             s_status.touch, s_status.keys, s_status.gauge, s_status.rtc, s_status.accel, s_vcom_mv);
    return ESP_OK;
}

extern "C" metalio_bsp_status_t metalio_bsp_status(void) {
    return s_status;
}

extern "C" uint8_t* metalio_panel_framebuffer(void) {
    return s_status.epd ? epd_hl_get_framebuffer(MetalioEpd_Hl()) : nullptr;
}

extern "C" void metalio_panel_clear(void) {
    if (s_status.epd) epd_hl_set_all_white(MetalioEpd_Hl());
}

extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray) {
    if (!s_status.epd || x < 0 || y < 0 || x >= CanvasW() || y >= CanvasH()) return;
    if (s_rotation == 1) { // inkdesk: turned canvas
        const int cx = x;
        x = METALIO_LOGICAL_W - 1 - y;
        y = cx;
    } else if (s_rotation == 3) {
        const int cx = x;
        x = y;
        y = METALIO_LOGICAL_H - 1 - cx;
    } else if (s_rotation == 2) {
        x = METALIO_LOGICAL_W - 1 - x;
        y = METALIO_LOGICAL_H - 1 - y;
    }
    epd_draw_pixel(y, METALIO_LOGICAL_W - 1 - x, static_cast<uint8_t>((gray & 0x0F) << 4),
                   metalio_panel_framebuffer());
}

extern "C" uint8_t metalio_panel_get_pixel(int x, int y) {
    if (!s_status.epd || x < 0 || y < 0 || x >= CanvasW() || y >= CanvasH()) return 15;
    if (s_rotation == 1) {
        const int cx = x;
        x = METALIO_LOGICAL_W - 1 - y;
        y = cx;
    } else if (s_rotation == 3) {
        const int cx = x;
        x = y;
        y = METALIO_LOGICAL_H - 1 - cx;
    } else if (s_rotation == 2) {
        x = METALIO_LOGICAL_W - 1 - x;
        y = METALIO_LOGICAL_H - 1 - y;
    }
    // Same place as epd_draw_pixel(y, W-1-x): native landscape, two pixels a byte, the odd one high.
    const int nx = y, ny = METALIO_LOGICAL_W - 1 - x;
    const uint8_t b = metalio_panel_framebuffer()[ny * (METALIO_LOGICAL_H / 2) + nx / 2];
    return nx % 2 ? (b >> 4) : (b & 0x0F);
}

extern "C" void metalio_panel_set_rotation(int quarter_turns) {
    s_rotation = quarter_turns >= 1 && quarter_turns <= 3 ? quarter_turns : 0;
}

extern "C" int metalio_panel_rotation(void) {
    return s_rotation;
}

extern "C" int metalio_panel_width(void) {
    return CanvasW();
}

extern "C" int metalio_panel_height(void) {
    return CanvasH();
}

extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray) {
    if (!s_status.epd || !ClipLogical(x, y, w, h)) return;
    epd_fill_rect(LogicalToPhysical(x, y, w, h), static_cast<uint8_t>((gray & 0x0F) << 4),
                  metalio_panel_framebuffer());
}

extern "C" esp_err_t metalio_panel_refresh(metalio_refresh_t kind) {
    return Refresh(kind, nullptr);
}

extern "C" esp_err_t metalio_panel_refresh_area(metalio_refresh_t kind, int x, int y, int w, int h) {
    if (!ClipLogical(x, y, w, h)) return ESP_ERR_INVALID_ARG;
    const EpdRect area = LogicalToPhysical(x, y, w, h);
    return Refresh(kind, &area);
}

extern "C" void metalio_panel_set_vcom(int mv) {
    std::lock_guard<std::mutex> lock(s_panel_mutex); // never during a waveform (called from the VCOM task)
    s_vcom_mv = std::clamp(mv, EPD_VCOM_MIN_MV, EPD_VCOM_MAX_MV);
    if (s_status.epd) epd_set_vcom(static_cast<uint16_t>(s_vcom_mv));
}

extern "C" int metalio_panel_vcom(void) {
    return s_vcom_mv;
}

extern "C" void metalio_bsp_power_off_pulse(void) {
    epd_board_metalio_eink4_plus_pwr_key_pulse_train();
}
