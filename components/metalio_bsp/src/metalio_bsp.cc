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
#include "pulse_scan.h"
#if CONFIG_METALIO_TOUCH_UPGRADE_ON_BOOT
#include "metalio_touch_upgrade.h"
#endif

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include <esp_log.h>
#include <esp_rom_sys.h>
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

// inkdesk: fast session (metalio_panel_fast_begin/_end). Inside a session the
// TPS65185 rails stay up between refreshes, saving its ~150 ms power-up
// (wake, PWRUP and PG waits on I2C) per game update. Everything below is
// guarded by s_panel_mutex.
constexpr int64_t kFastIdleUs = 500 * 1000;           // rails off after this long without a refresh
constexpr int64_t kFastRailsMaxUs = 60LL * 1000 * 1000; // and power-cycled at least this often
bool s_fast_session = false;
bool s_rails_on = false; // left powered after a refresh (only inside a session)
int64_t s_rails_on_since = 0;
int64_t s_last_refresh_us = 0;
esp_timer_handle_t s_fast_idle_timer = nullptr;
int s_game_count = 0; // timing summary of game refreshes
int64_t s_game_total_us = 0;
int64_t s_game_max_us = 0;

void RailsHold(bool on) {
#if CONFIG_PM_ENABLE
    // No light sleep or clock change while the rails are up between refreshes.
    if (on) {
        if (s_pm_cpu) esp_pm_lock_acquire(s_pm_cpu);
        if (s_pm_sleep) esp_pm_lock_acquire(s_pm_sleep);
    } else {
        if (s_pm_sleep) esp_pm_lock_release(s_pm_sleep);
        if (s_pm_cpu) esp_pm_lock_release(s_pm_cpu);
    }
#else
    (void)on;
#endif
}

// Rails kept up by a session go down (panel mutex held).
void RailsOffLocked() {
    if (!s_rails_on) return;
    epd_poweroff();
    s_rails_on = false;
    RailsHold(false);
}

void ArmFastIdleTimer() {
    if (!s_fast_idle_timer) return;
    esp_timer_stop(s_fast_idle_timer); // not running is fine
    esp_timer_start_once(s_fast_idle_timer, kFastIdleUs);
}

// esp_timer task: a session whose app stopped refreshing (paused game, menu)
// must not leave the rails up.
void FastIdleTimerCb(void*) {
    std::unique_lock<std::mutex> lock(s_panel_mutex, std::try_to_lock);
    if (!lock.owns_lock()) return; // a refresh is running; it re-arms the timer when done
    if (!s_rails_on) return;
    const int64_t idle = esp_timer_get_time() - s_last_refresh_us;
    if (idle + 2000 < kFastIdleUs) {
        esp_timer_start_once(s_fast_idle_timer, kFastIdleUs - idle);
        return;
    }
    RailsOffLocked();
}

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

// ---- inkdesk: pulse scan (metalio_panel_pulse_*, display/pulse_scan.c) ----------
//
// A scanner task drives the game area scan by scan while any pixel is away
// from its newest picture. It holds the panel mutex for a burst of at most
// kPulseBurstScans scans, and ends a burst early when another caller waits
// for the panel (s_panel_waiters), so a status bar, a battery notice or a
// CLEAN gets in within one scan.

#ifndef CONFIG_METALIO_PULSE_SCAN_HZ
#define CONFIG_METALIO_PULSE_SCAN_HZ 85
#endif
constexpr int64_t kPulsePeriodUs = 1000000 / CONFIG_METALIO_PULSE_SCAN_HZ;
constexpr int kPulseBurstScans = 32;  // ~0.4 s, then the mutex is let go once
constexpr int kPulseMaxStalls = 3;    // stalled scans before the scanner gives up
constexpr int64_t kPulseStatsUs = 10LL * 1000 * 1000;

std::atomic<int> s_panel_waiters{0};
std::atomic<bool> s_pulse_on{false};
TaskHandle_t s_pulse_task = nullptr;
int64_t s_pulse_last_scan = 0;
int s_pulse_stalls = 0;
// Statistics, logged every kPulseStatsUs of scanning.
int64_t s_pulse_stats_since = 0;
int s_pulse_scans = 0;
int64_t s_pulse_plan_us = 0;
int64_t s_pulse_rows = 0;
// Totals since the last metalio_panel_pulse_begin (metalio_panel_pulse_stats).
std::atomic<int> s_pulse_total_scans{0};
std::atomic<int64_t> s_pulse_total_busy_us{0};
std::atomic<int> s_pulse_total_frames{0};

// EPDiy's back buffer (what the panel shows) must follow the pictures the
// scanner drives, else a later differential or GL16 refresh starts from the
// wrong levels. The drawer marks; the copy runs under the panel mutex.
std::mutex s_back_mu;
bool s_back_pending = false;
EpdRect s_back_rect = {};

// The panel mutex for callers other than the scanner (it lets them in).
std::unique_lock<std::mutex> LockPanel() {
    s_panel_waiters.fetch_add(1);
    std::unique_lock<std::mutex> lock(s_panel_mutex);
    s_panel_waiters.fetch_sub(1);
    return lock;
}

bool Overlap(const EpdRect& a, const EpdRect& b, EpdRect* out) {
    const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.x + a.width, b.x + b.width), y1 = std::min(a.y + a.height, b.y + b.height);
    if (x1 <= x0 || y1 <= y0) return false;
    if (out) *out = EpdRect{.x = x0, .y = y0, .width = x1 - x0, .height = y1 - y0};
    return true;
}

int FbStride() {
    return epd_width() / 2;
}

// Native rectangle of the front framebuffer to the back one, nibble exact.
void CopyFrontToBack(const EpdRect& r) {
    EpdiyHighlevelState* hl = MetalioEpd_Hl();
    const int stride = FbStride();
    for (int y = r.y; y < r.y + r.height; ++y) {
        const uint8_t* f = hl->front_fb + y * stride;
        uint8_t* b = hl->back_fb + y * stride;
        int x = r.x, x1 = r.x + r.width;
        if (x & 1) { // odd pixel: high nibble
            b[x / 2] = static_cast<uint8_t>((b[x / 2] & 0x0F) | (f[x / 2] & 0xF0));
            ++x;
        }
        if (x1 > x && (x1 & 1)) { // last pixel even: low nibble
            --x1;
            b[x1 / 2] = static_cast<uint8_t>((b[x1 / 2] & 0xF0) | (f[x1 / 2] & 0x0F));
        }
        if (x1 > x) memcpy(b + x / 2, f + x / 2, (x1 - x) / 2);
    }
}

// The back buffer says white over a native rectangle (after the clear flashes).
void FillBackWhite(const EpdRect& r) {
    EpdiyHighlevelState* hl = MetalioEpd_Hl();
    const int stride = FbStride();
    for (int y = r.y; y < r.y + r.height; ++y) {
        uint8_t* b = hl->back_fb + y * stride;
        for (int x = r.x; x < r.x + r.width; ++x) b[x / 2] |= x % 2 ? 0xF0 : 0x0F;
    }
}

void MarkBack(const EpdRect& r) {
    std::lock_guard<std::mutex> lock(s_back_mu);
    if (!s_back_pending) {
        s_back_rect = r;
        s_back_pending = true;
        return;
    }
    const int x0 = std::min(s_back_rect.x, r.x), y0 = std::min(s_back_rect.y, r.y);
    const int x1 = std::max(s_back_rect.x + s_back_rect.width, r.x + r.width);
    const int y1 = std::max(s_back_rect.y + s_back_rect.height, r.y + r.height);
    s_back_rect = EpdRect{.x = x0, .y = y0, .width = x1 - x0, .height = y1 - y0};
}

void FlushBackLocked() {
    EpdRect r;
    {
        std::lock_guard<std::mutex> lock(s_back_mu);
        if (!s_back_pending) return;
        r = s_back_rect;
        s_back_pending = false;
    }
    CopyFrontToBack(r);
}

void PulseStatsLocked(bool force) {
    const int64_t now = esp_timer_get_time();
    if (!s_pulse_stats_since) s_pulse_stats_since = now;
    if (!s_pulse_scans || (!force && now - s_pulse_stats_since < kPulseStatsUs)) return;
    const int64_t span = std::max<int64_t>(1, now - s_pulse_stats_since);
    ESP_LOGI(TAG, "pulse scan: %d scans in %lld ms (%lld/s while busy), plan avg %lld us, rows avg %lld, stalls %d",
             s_pulse_scans, static_cast<long long>(span / 1000),
             static_cast<long long>(s_pulse_scans * 1000000LL / span),
             static_cast<long long>(s_pulse_plan_us / s_pulse_scans),
             static_cast<long long>(s_pulse_rows / s_pulse_scans), s_pulse_stalls);
    s_pulse_stats_since = now;
    s_pulse_scans = 0;
    s_pulse_plan_us = 0;
    s_pulse_rows = 0;
}

// Ends the pulse scan (panel mutex held): back buffer flushed, state freed.
void PulseStopLocked() {
    if (!s_pulse_on.exchange(false) && !pulse_scan_is_open()) return;
    FlushBackLocked();
    PulseStatsLocked(true);
    pulse_scan_close();
}

// Waits until `due` (holding the panel mutex is fine: a scan is ~12 ms).
void PaceUntil(int64_t due) {
    int64_t now = esp_timer_get_time();
    if (due - now > 2000) {
        const TickType_t ticks = pdMS_TO_TICKS((due - now) / 1000 - 1);
        if (ticks > 0) vTaskDelay(ticks);
        now = esp_timer_get_time();
    }
    if (due > now) esp_rom_delay_us(static_cast<uint32_t>(due - now));
}

int64_t PlanTimed(int buf, int* rows) {
    const int64_t t0 = esp_timer_get_time();
    *rows = pulse_scan_plan(buf);
    return esp_timer_get_time() - t0;
}

// One burst of scans (panel mutex held). True when it stopped early with
// pixels still moving (someone waits for the panel, or the burst is full).
bool PulseBurstLocked() {
    if (!s_pulse_on.load() || !s_fast_session || metalio_standby_active()) return false;
    FlushBackLocked();
    if (!pulse_scan_moving()) return false;

    EpdFlashGuard flash_guard;
    PanelPowerHold power_hold;
    const int64_t start = esp_timer_get_time();
    if (s_rails_on && (start - s_rails_on_since >= kFastRailsMaxUs || !epd_board_metalio_eink4_plus_tps_ok())) {
        RailsOffLocked(); // the session's once-a-minute power cycle
    }
    if (!s_rails_on) {
        metalio_touch_set_feed_paused(true); // TPS power-up shares the I2C bus with touch
        epd_poweron();
        metalio_touch_set_feed_paused(false);
        if (!epd_board_metalio_eink4_plus_tps_ok()) {
            epd_poweroff();
            ESP_LOGW(TAG, "pulse scan: panel supply not up");
            return false;
        }
        RailsHold(true);
        s_rails_on = true;
        s_rails_on_since = start;
    }

    int buf = 0;
    int rows = 0;
    s_pulse_plan_us += PlanTimed(buf, &rows);
    bool more = false;
    int64_t first_scan = 0; // busy time counts from the first scan (not the rails' power-up)
    if (rows > 0) {
        epd_set_mode(1);
        int scans = 0;
        while (rows > 0) {
            PaceUntil(s_pulse_last_scan + kPulsePeriodUs);
            s_pulse_last_scan = esp_timer_get_time();
            if (!first_scan) first_scan = s_pulse_last_scan;
            pulse_scan_start(buf);
            ++scans;
            // Plan the next scan while this one runs (the other drive frame).
            const bool go_on = scans < kPulseBurstScans && s_panel_waiters.load() == 0 && s_pulse_on.load();
            int next = 0;
            if (go_on) s_pulse_plan_us += PlanTimed(buf ^ 1, &next);
            if (!pulse_scan_wait()) {
                // The pixels of that scan got part of their push: grays drift
                // until the next CLEAN resynchronises. Give up if it repeats.
                if (++s_pulse_stalls >= kPulseMaxStalls) {
                    ESP_LOGE(TAG, "pulse scan stalled %d times; back to the game waveform", s_pulse_stalls);
                    s_pulse_on = false;
                }
                break;
            }
            ++s_pulse_scans;
            s_pulse_total_scans.fetch_add(1);
            s_pulse_rows += rows;
            if (!go_on) {
                more = s_pulse_on.load() && pulse_scan_moving();
                break;
            }
            buf ^= 1;
            rows = next;
        }
        epd_set_mode(0);
    }
    s_last_refresh_us = esp_timer_get_time();
    if (first_scan) s_pulse_total_busy_us.fetch_add(s_last_refresh_us - first_scan);
    ArmFastIdleTimer(); // rails down 0.5 s after the last push
    PulseStatsLocked(false);
    return more;
}

void PulseTask(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (s_pulse_on.load()) {
            bool more;
            {
                std::lock_guard<std::mutex> lock(s_panel_mutex);
                more = PulseBurstLocked();
            }
            if (!more) break;
            // Let a waiting refresh take the mutex before the next burst.
            for (int i = 0; i < 50 && s_panel_waiters.load() > 0; ++i) vTaskDelay(1);
        }
    }
}

EpdDrawMode ModeFor(metalio_refresh_t kind) {
    switch (kind) {
    case METALIO_REFRESH_GRAY: return MODE_GL16;
    case METALIO_REFRESH_FAST: return MODE_DU;
    case METALIO_REFRESH_GAME: return MODE_DU4; // four-level DU ladder (my_waveform.c game_build)
    default: return MODE_GC16;
    }
}

esp_err_t Refresh(metalio_refresh_t kind, const EpdRect* area) {
    if (!s_status.epd) return ESP_ERR_INVALID_STATE;
    const std::unique_lock<std::mutex> panel_lock = LockPanel();
    // inkdesk: standby parks the panel under this lock; a refresh from another
    // task (battery notice) would power the TPS and re-init the bus mid-park.
    if (metalio_standby_active()) return ESP_ERR_INVALID_STATE;
    EpdiyHighlevelState* hl = MetalioEpd_Hl();
    const EpdDrawMode mode = ModeFor(kind);
    FlushBackLocked(); // the pulse scan's pictures count as shown
    const bool first_frame = s_first_frame;

    // Flash writes stall the cache and starve the LCD bounce buffers: hold
    // off NVS (wrapped in epd_nvs_guard.cc) for the whole waveform.
    EpdFlashGuard flash_guard;
    PanelPowerHold power_hold;
    const int64_t start = esp_timer_get_time();

    // Session rails: power-cycle after kFastRailsMaxUs continuous, or if the TPS dropped out.
    if (s_rails_on && (start - s_rails_on_since >= kFastRailsMaxUs || !epd_board_metalio_eink4_plus_tps_ok())) {
        RailsOffLocked();
    }
    const bool rails_were_on = s_rails_on;
    if (!rails_were_on) {
        metalio_touch_set_feed_paused(true); // TPS power-up shares the I2C bus with touch
        epd_poweron();
        metalio_touch_set_feed_paused(false);
    }
    if (s_first_frame) epd_lcd_prime_white_border(true);

    EpdDrawError result = EPD_DRAW_SUCCESS;
    if (!epd_board_metalio_eink4_plus_tps_ok()) {
        result = EPD_DRAW_EMPTY_LINE_QUEUE;
    } else if (kind == METALIO_REFRESH_CLEAN && area != nullptr && !s_first_frame) {
        // Area clean (game area). A GC16 alone starts from the levels the back
        // buffer claims, which ghosted pixels no longer hold: the game area
        // went darker clean after clean on the owner's unit. So first one
        // black/white flash cycle saturates every pixel of the area, then
        // GC16 draws it from white (as the whole-screen clean does).
        result = epd_clear_area_checked(*area, 1);
        if (result == EPD_DRAW_SUCCESS) {
            FillBackWhite(*area);
            result = epd_hl_update_area_full(hl, MODE_GC16, kTemperatureC, *area);
        }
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
    // Pulse scan: a refresh that drew every pixel of (part of) its area from
    // the framebuffer leaves those pixels settled on it.
    if (result == EPD_DRAW_SUCCESS && pulse_scan_is_open() &&
        (first_frame || kind == METALIO_REFRESH_CLEAN || kind == METALIO_REFRESH_FULL ||
         kind == METALIO_REFRESH_GRAY)) {
        const EpdRect pulse_area = pulse_scan_area();
        EpdRect drawn = pulse_area;
        if (first_frame || area == nullptr || Overlap(*area, pulse_area, &drawn)) {
            pulse_scan_take(hl->front_fb, FbStride(), drawn, true);
        }
    }
    const int64_t end = esp_timer_get_time();
    s_last_refresh_us = end;
    if (s_fast_session && result == EPD_DRAW_SUCCESS && epd_board_metalio_eink4_plus_tps_ok()) {
        if (!s_rails_on) { // powered by this refresh: keep the rails up for the next one
            RailsHold(true);
            s_rails_on = true;
            s_rails_on_since = start;
        }
        ArmFastIdleTimer();
    } else {
        epd_poweroff();
        if (s_rails_on) {
            s_rails_on = false;
            RailsHold(false);
        }
    }

    const int64_t took = end - start;
    if (kind == METALIO_REFRESH_GAME) {
        // At several updates a second a line per refresh would cost UART time: summarise.
        ++s_game_count;
        s_game_total_us += took;
        s_game_max_us = std::max(s_game_max_us, took);
        if (s_game_count >= 50 || result != EPD_DRAW_SUCCESS) {
            ESP_LOGI(TAG, "game refresh x%d avg %lld ms max %lld ms (session=%d rails=%d) -> 0x%x", s_game_count,
                     static_cast<long long>(s_game_total_us / s_game_count / 1000),
                     static_cast<long long>(s_game_max_us / 1000), s_fast_session, s_rails_on,
                     static_cast<unsigned>(result));
            s_game_count = 0;
            s_game_total_us = s_game_max_us = 0;
        }
    } else {
        ESP_LOGI(TAG, "refresh kind=%d mode=0x%x %s in %lld ms%s -> 0x%x", static_cast<int>(kind),
                 static_cast<unsigned>(mode), area ? "area" : "screen", static_cast<long long>(took / 1000),
                 rails_were_on ? " (rails up)" : "", static_cast<unsigned>(result));
    }
    return result == EPD_DRAW_SUCCESS ? ESP_OK : ESP_FAIL;
}

} // namespace

// inkdesk: metalio_standby.cc parks and restores the panel under the same lock.
std::mutex& MetalioPanelMutex() {
    return s_panel_mutex;
}

// inkdesk: standby ends a fast session before it parks the TPS (panel mutex held).
void MetalioPanelFastEndLocked() {
    PulseStopLocked();
    s_fast_session = false;
    if (s_fast_idle_timer) esp_timer_stop(s_fast_idle_timer);
    RailsOffLocked();
}

extern "C" esp_err_t metalio_panel_fast_begin(void) {
    if (!s_status.epd) return ESP_ERR_INVALID_STATE;
    const std::unique_lock<std::mutex> lock = LockPanel();
    if (metalio_standby_active()) return ESP_ERR_INVALID_STATE;
    if (!s_fast_idle_timer) return ESP_ERR_NO_MEM; // no idle guard, no session
    s_fast_session = true; // rails come up with the next refresh
    return ESP_OK;
}

extern "C" void metalio_panel_fast_end(void) {
    const std::unique_lock<std::mutex> lock = LockPanel();
    MetalioPanelFastEndLocked();
}

extern "C" bool metalio_panel_fast_active(void) {
    const std::unique_lock<std::mutex> lock = LockPanel();
    return s_fast_session;
}

extern "C" esp_err_t metalio_panel_pulse_begin(int x, int y, int w, int h) {
    if (!s_status.epd || s_rotation != 0) return ESP_ERR_INVALID_STATE;
    if (!ClipLogical(x, y, w, h)) return ESP_ERR_INVALID_ARG;
    const EpdRect area = LogicalToPhysical(x, y, w, h);
    const std::unique_lock<std::mutex> lock = LockPanel();
    if (!s_fast_session || metalio_standby_active()) return ESP_ERR_INVALID_STATE;
    if (!s_pulse_task &&
        xTaskCreatePinnedToCore(&PulseTask, "panel_pulse", 4096, nullptr, 5, &s_pulse_task, 0) != pdPASS) {
        s_pulse_task = nullptr;
        return ESP_ERR_NO_MEM;
    }
    PulseStopLocked();
    uint8_t charge[16];
    my_waveform_game_charges(charge);
    if (!pulse_scan_open(area, charge)) return ESP_ERR_NO_MEM;
    // The panel shows the framebuffer here (the caller's promise).
    const EpdRect engine = pulse_scan_area();
    pulse_scan_take(MetalioEpd_Hl()->front_fb, FbStride(), engine, true);
    CopyFrontToBack(engine);
    s_pulse_stalls = 0;
    s_pulse_stats_since = 0;
    s_pulse_total_scans = 0;
    s_pulse_total_busy_us = 0;
    s_pulse_total_frames = 0;
    s_pulse_on = true;
    return ESP_OK;
}

extern "C" esp_err_t metalio_panel_pulse_frame(int x, int y, int w, int h) {
    if (!s_pulse_on.load() || s_rotation != 0) return ESP_ERR_INVALID_STATE;
    if (!ClipLogical(x, y, w, h)) return ESP_ERR_INVALID_ARG;
    EpdRect r = LogicalToPhysical(x, y, w, h);
    if (!Overlap(r, pulse_scan_area(), &r)) return ESP_ERR_INVALID_ARG;
    pulse_scan_take(MetalioEpd_Hl()->front_fb, FbStride(), r, false);
    MarkBack(r);
    s_pulse_total_frames.fetch_add(1);
    xTaskNotifyGive(s_pulse_task);
    return ESP_OK;
}

extern "C" void metalio_panel_pulse_end(void) {
    // Let the last picture settle (a full swing is 12 scans, ~0.15 s).
    for (int i = 0; i < 60 && s_pulse_on.load() && pulse_scan_moving(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
    const std::unique_lock<std::mutex> lock = LockPanel();
    PulseStopLocked();
}

extern "C" bool metalio_panel_pulse_active(void) {
    return s_pulse_on.load();
}

extern "C" metalio_pulse_stats_t metalio_panel_pulse_stats(void) {
    metalio_pulse_stats_t st;
    st.scans = s_pulse_total_scans.load();
    st.busy_us = s_pulse_total_busy_us.load();
    st.frames = s_pulse_total_frames.load();
    st.stalls = s_pulse_stalls;
    return st;
}

extern "C" esp_err_t metalio_panel_set_game_grays(int dark, int light) {
    if (!s_status.epd) return ESP_ERR_INVALID_STATE;
    const std::unique_lock<std::mutex> lock = LockPanel(); // the table is not in use meanwhile
    if (!my_waveform_set_game_grays(dark, light)) return ESP_ERR_INVALID_ARG;
    ESP_LOGI(TAG, "game grays %d/%d of %d", dark, light, my_waveform_game_swing());
    return ESP_OK;
}

extern "C" int metalio_panel_game_swing(void) {
    return my_waveform_game_swing();
}

extern "C" esp_err_t metalio_panel_set_game_ladder(int swing, int dark, int light) {
    if (!s_status.epd) return ESP_ERR_INVALID_STATE;
    const std::unique_lock<std::mutex> lock = LockPanel(); // the table is not in use meanwhile
    if (!my_waveform_set_game_ladder(swing, dark, light)) return ESP_ERR_INVALID_ARG;
    ESP_LOGI(TAG, "game ladder: swing %d, grays %d/%d", swing, dark, light);
    return ESP_OK;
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
    const esp_timer_create_args_t idle_args = {
        .callback = &FastIdleTimerCb,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "panel_fast_idle",
        .skip_unhandled_events = true,
    };
    if (esp_timer_create(&idle_args, &s_fast_idle_timer) != ESP_OK) s_fast_idle_timer = nullptr;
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
    // Straight into the framebuffer, where epd_draw_pixel(y, W-1-x) writes (the panel
    // is clipped above): epd_draw_pixel's rotation switch and second bounds check cost
    // more than the write itself, and text and the shapes of the apps go through here.
    const int nx = y, ny = METALIO_LOGICAL_W - 1 - x;
    uint8_t* b = epd_hl_get_framebuffer(MetalioEpd_Hl()) + ny * (METALIO_LOGICAL_H / 2) + nx / 2;
    const uint8_t g = gray & 0x0F;
    *b = nx % 2 ? static_cast<uint8_t>((*b & 0x0F) | (g << 4)) : static_cast<uint8_t>((*b & 0xF0) | g);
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
    // Row by row in the native landscape framebuffer, two pixels a byte (the odd one
    // high): the whole bytes with memset. epd_fill_rect went pixel by pixel through
    // epd_draw_pixel, and an app's every frame clears the whole screen.
    const EpdRect r = LogicalToPhysical(x, y, w, h);
    const uint8_t g = gray & 0x0F;
    const uint8_t both = static_cast<uint8_t>(g | (g << 4));
    constexpr int kStride = METALIO_LOGICAL_H / 2;
    uint8_t* fb = epd_hl_get_framebuffer(MetalioEpd_Hl());
    const int x0 = r.x, x1 = r.x + r.width; // x1 exclusive
    const int head = x0 % 2;                // an odd first pixel: the high half of its byte
    const int whole_from = (x0 + 1) / 2, whole_to = x1 / 2;
    const int tail = x1 % 2;                // an even last pixel: the low half of its byte
    for (int py = r.y; py < r.y + r.height; ++py) {
        uint8_t* row = fb + py * kStride;
        if (head) row[x0 / 2] = static_cast<uint8_t>((row[x0 / 2] & 0x0F) | (g << 4));
        if (whole_to > whole_from) std::memset(row + whole_from, both, whole_to - whole_from);
        if (tail) row[x1 / 2] = static_cast<uint8_t>((row[x1 / 2] & 0xF0) | g);
    }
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
    const std::unique_lock<std::mutex> lock = LockPanel(); // never during a waveform (called from the VCOM task)
    s_vcom_mv = std::clamp(mv, EPD_VCOM_MIN_MV, EPD_VCOM_MAX_MV);
    if (s_status.epd) epd_set_vcom(static_cast<uint16_t>(s_vcom_mv));
}

extern "C" int metalio_panel_vcom(void) {
    return s_vcom_mv;
}

extern "C" void metalio_bsp_power_off_pulse(void) {
    if (s_status.epd) { // rails down through the TPS sequence, not by losing power
        const std::unique_lock<std::mutex> lock = LockPanel();
        MetalioPanelFastEndLocked();
    }
    epd_board_metalio_eink4_plus_pwr_key_pulse_train();
}
