// inkdesk bring-up app.
//
// Reader (default): a Vietnamese sample text laid out with CrossInk's EpdFont.
//   Touch right half / Vol-: next page. Touch left half / Vol+: previous page.
//   Every 8th page turn does a clean refresh to clear ghosting.
// Hardware test (BOOT toggles): frame, 16-level gray ramp, orientation marker;
//   touch draws dots (fast DU), Vol+ redraws, Vol- vibrates.
// Both: short power press toggles the frontlight; long press (3 s) sends the
//   vendor power-off pulse. Battery, RTC and accelerometer are logged every 10 s.

#include "bq27220_gauge.h"
#include "fonts.h"
#include "frontlight.h"
#include "metalio_accel.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "metalio_touch.h"
#include "metalio_vibe.h"
#include "text_page.h"
#include "Utf8.h"

#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#define TAG "inkdesk"

extern const char sample_vi_txt_start[] asm("_binary_sample_vi_txt_start");
extern const char sample_vi_txt_end[] asm("_binary_sample_vi_txt_end");

namespace {

enum Key { kBoot = 0, kVolUp = 1, kVolDown = 2, kPower = 3 };
enum class Mode { Reader, HardwareTest };

constexpr TextBox kPageBox = {40, 48, METALIO_LOGICAL_W - 80, METALIO_LOGICAL_H - 48 - 90};
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;
constexpr int kCleanEvery = 8;

void InitNvs() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // A different firmware's NVS layout (dpReader, stock): start fresh.
        ESP_LOGW(TAG, "NVS unusable (%s), erasing", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void DrawTestScreen() {
    metalio_panel_clear();
    const int margin = 24;
    const int w = METALIO_LOGICAL_W, h = METALIO_LOGICAL_H;
    metalio_panel_fill_rect(margin, margin, w - 2 * margin, 6, 0);
    metalio_panel_fill_rect(margin, h - margin - 6, w - 2 * margin, 6, 0);
    metalio_panel_fill_rect(margin, margin, 6, h - 2 * margin, 0);
    metalio_panel_fill_rect(w - margin - 6, margin, 6, h - 2 * margin, 0);
    const int ramp_x = margin + 40, ramp_w = w - 2 * (margin + 40), ramp_y = 120, step_h = 40;
    for (int g = 0; g < 16; ++g) {
        metalio_panel_fill_rect(ramp_x, ramp_y + g * step_h, ramp_w, step_h, static_cast<uint8_t>(g));
    }
    metalio_panel_fill_rect(margin + 20, margin + 20, 60, 60, 0); // logical top-left marker
}

class Reader {
public:
    Reader()
        // EMBED_TXTFILES appends a NUL; leave it out of the text.
        : text_(utf8ComposeNfc(std::string(sample_vi_txt_start,
                                                static_cast<size_t>(sample_vi_txt_end - sample_vi_txt_start) - 1))), page_(ReaderFont()) {
        starts_.push_back(0);
    }

    void Show(metalio_refresh_t refresh) {
        const int64_t t0 = esp_timer_get_time();
        metalio_panel_clear();
        const size_t next = page_.DrawPage(text_, starts_[index_], kPageBox, style_);
        if (index_ + 1 == starts_.size() && next < text_.size()) starts_.push_back(next);
        at_end_ = next >= text_.size();

        char footer[48];
        snprintf(footer, sizeof(footer), "%u%s", static_cast<unsigned>(index_ + 1), at_end_ ? " · hết" : "");
        page_.DrawLine(footer, kPageBox.x, kFooterBaseline);
        metalio_panel_fill_rect(kPageBox.x, kFooterBaseline - page_.Ascender() - 14, kPageBox.w, 1, 8);
        const int64_t t1 = esp_timer_get_time();

        metalio_panel_refresh(refresh);
        ESP_LOGI(TAG, "page %u: layout+draw %lld ms, refresh %lld ms", static_cast<unsigned>(index_ + 1),
                 static_cast<long long>((t1 - t0) / 1000), static_cast<long long>((esp_timer_get_time() - t1) / 1000));
    }

    void Turn(int delta) {
        if (delta > 0 && at_end_) return;
        if (delta < 0 && index_ == 0) return;
        index_ += delta;
        const bool clean = ++turns_ % kCleanEvery == 0;
        Show(clean ? METALIO_REFRESH_CLEAN : METALIO_REFRESH_GRAY);
    }

private:
    std::string text_;
    TextPage page_;
    PageStyle style_;
    std::vector<size_t> starts_; // byte offset of each page seen so far
    size_t index_ = 0;
    bool at_end_ = false;
    int turns_ = 0;
};

void LogStatus() {
    int level = -1;
    bool charging = false, discharging = false;
    // The vendor sampled the gauge from a system-monitor task (not ported):
    // read it directly here.
    auto& gauge = Bq27220Gauge::GetInstance();
    gauge.GetBatteryLevel(level, charging, discharging);
    uint16_t mv = 0;
    gauge.GetVoltageMv(mv);
    int gx = 0, gy = 0, gz = 0;
    const bool accel = MetalioAccel_GetAppGravity(&gx, &gy, &gz);
    const time_t now = time(nullptr);
    struct tm utc = {};
    gmtime_r(&now, &utc);
    ESP_LOGI(TAG, "battery=%d%% %u mV charging=%d | utc=%04d-%02d-%02d %02d:%02d:%02d | accel=%s %d,%d,%d | touch=%d",
             level, static_cast<unsigned>(mv), charging, utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min,
             utc.tm_sec, accel ? "ok" : "n/a", gx, gy, gz, metalio_touch_ok());
}

} // namespace

extern "C" void app_main(void) {
    ESP_LOGI(TAG, "inkdesk bring-up starting");
    InitNvs();
    if (metalio_bsp_init() != ESP_OK) {
        ESP_LOGE(TAG, "BSP init failed; staying idle so the log can be read");
        return;
    }
    MetalioAccel_SetAppTracking(true);

    static Reader reader; // large: keep it off the main task stack
    Mode mode = Mode::Reader;
    reader.Show(METALIO_REFRESH_CLEAN);

    bool light_on = false;
    bool was_down[4] = {};
    int64_t last_status = 0;
    while (true) {
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            if (mode == Mode::Reader) {
                while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10)); // act on release
                reader.Turn(p.start_x >= METALIO_LOGICAL_W / 2 ? 1 : -1);
            } else {
                const int r = 10;
                metalio_panel_fill_rect(p.x - r, p.y - r, 2 * r, 2 * r, 0);
                metalio_panel_refresh_area(METALIO_REFRESH_FAST, p.x - r, p.y - r, 2 * r, 2 * r);
            }
        }

        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) { // the power key is handled through its click latch below
            const bool down = MetalioKeys_IsDown(k);
            if (down && !was_down[k]) {
                ESP_LOGI(TAG, "key %d down", k);
                if (k == kBoot) {
                    mode = mode == Mode::Reader ? Mode::HardwareTest : Mode::Reader;
                    if (mode == Mode::Reader) {
                        reader.Show(METALIO_REFRESH_CLEAN);
                    } else {
                        DrawTestScreen();
                        metalio_panel_refresh(METALIO_REFRESH_CLEAN);
                    }
                } else if (mode == Mode::Reader) {
                    reader.Turn(k == kVolDown ? 1 : -1);
                } else if (k == kVolUp) {
                    DrawTestScreen();
                    metalio_panel_refresh(METALIO_REFRESH_CLEAN);
                } else {
                    MetalioVibe_Pulse();
                }
            }
            was_down[k] = down;
        }
        if (MetalioKeys_TakePowerClick()) {
            light_on = !light_on;
            Frontlight::GetInstance().SetCct(light_on ? FrontlightCct::kWarm : FrontlightCct::kOff);
            Frontlight::GetInstance().SetBrightness(light_on ? 40 : 0);
        }
        if (MetalioKeys_TakeShutdownPulse()) {
            ESP_LOGW(TAG, "power long press: sending the power-off pulse");
            metalio_bsp_power_off_pulse();
        }

        const int64_t now = esp_timer_get_time();
        if (now - last_status > 10 * 1000 * 1000) {
            last_status = now;
            LogStatus();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
