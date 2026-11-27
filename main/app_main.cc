// inkdesk app.
//
// Boot: mount the SD card, reopen the last book at its saved position, or
// show the library.
// Library: touch a book to open it; Vol+/Vol- page the list; BOOT opens the
//   hardware test.
// Reader: touch right half / Vol- next page, left half / Vol+ previous page,
//   middle of the page: table of contents; BOOT returns to the library.
//   Every 8th turn is a clean refresh.
// Contents: touch a chapter to jump there, the header or BOOT to go back;
//   Vol+/Vol- page the list.
// Hardware test: frame, 16-level gray ramp, orientation marker; touch draws
//   dots (fast DU); Vol+ redraws, Vol- vibrates; BOOT returns to the library.
// Everywhere: short power press toggles the frontlight; long press (3 s)
//   sends the vendor power-off pulse. Status is logged every 10 s.

#include "bq27220_gauge.h"
#include "frontlight.h"
#include "library_view.h"
#include "metalio_accel.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "metalio_touch.h"
#include "metalio_vibe.h"
#include "reader_view.h"
#include "toc_view.h"
#include "txt_book.h"
#include "usb_view.h"

#include <ctime>
#include <sys/stat.h>
#include <string>

#include <esp_heap_caps.h>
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
enum class Mode { Library, Reader, Toc, HardwareTest, Usb };

bool MountSd() {
    if (metalio_sd_mount() != ESP_OK) return false;
    mkdir(METALIO_SD_MOUNT "/books", 0775); // so the folder is there when the card shows up on a PC
    return true;
}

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
    ESP_LOGI(TAG, "battery=%d%% %u mV charging=%d | utc=%04d-%02d-%02d %02d:%02d:%02d | accel=%s %d,%d,%d | heap int=%u psram=%u",
             level, static_cast<unsigned>(mv), charging, utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour,
             utc.tm_min, utc.tm_sec, accel ? "ok" : "n/a", gx, gy, gz,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

class App {
public:
    void Start() {
        sd_ok_ = MountSd();
        library_.Scan(sd_ok_);
        const std::string last = LoadLastBookPath();
        if (sd_ok_ && !last.empty() && OpenBook(last)) return;
        ShowLibrary();
    }

    void OnTouchRelease(const metalio_touch_point_t& p) {
        switch (mode_) {
        case Mode::Library:
            if (library_.HitUsbButton(p.start_x, p.start_y)) {
                StartUsb();
            } else if (const std::string* path = library_.Hit(p.start_x, p.start_y)) {
                if (!OpenBook(*path)) library_.Show();
            }
            break;
        case Mode::Usb:
            if (usb_.HitDone(p.start_x, p.start_y)) StopUsb();
            break;
        case Mode::Reader:
            if (p.start_x > METALIO_LOGICAL_W / 3 && p.start_x < METALIO_LOGICAL_W * 2 / 3 &&
                p.start_y > METALIO_LOGICAL_H / 4 && p.start_y < METALIO_LOGICAL_H * 3 / 4) {
                mode_ = Mode::Toc;
                toc_.Open(&book_.Toc(), reader_.Position());
            } else {
                reader_.Turn(p.start_x >= METALIO_LOGICAL_W / 2 ? 1 : -1);
            }
            break;
        case Mode::Toc:
            if (const TocEntry* e = toc_.Hit(p.start_x, p.start_y)) {
                mode_ = Mode::Reader;
                reader_.JumpTo(e->offset);
            } else if (toc_.HitBack(p.start_x, p.start_y)) {
                mode_ = Mode::Reader;
                reader_.Show(METALIO_REFRESH_FULL);
            }
            break;
        case Mode::HardwareTest:
            break;
        }
    }

    void OnTouchDown(const metalio_touch_point_t& p) {
        if (mode_ != Mode::HardwareTest) return;
        const int r = 10;
        metalio_panel_fill_rect(p.x - r, p.y - r, 2 * r, 2 * r, 0);
        metalio_panel_refresh_area(METALIO_REFRESH_FAST, p.x - r, p.y - r, 2 * r, 2 * r);
    }

    void OnKey(int k) {
        switch (mode_) {
        case Mode::Library:
            if (k == kBoot) {
                mode_ = Mode::HardwareTest;
                DrawTestScreen();
                metalio_panel_refresh(METALIO_REFRESH_CLEAN);
            } else {
                library_.Page(k == kVolDown ? 1 : -1);
            }
            break;
        case Mode::Reader:
            if (k == kBoot) {
                ShowLibrary();
            } else {
                reader_.Turn(k == kVolDown ? 1 : -1);
            }
            break;
        case Mode::Usb:
            if (k == kBoot) StopUsb();
            break;
        case Mode::Toc:
            if (k == kBoot) {
                mode_ = Mode::Reader;
                reader_.Show(METALIO_REFRESH_FULL);
            } else {
                toc_.Page(k == kVolDown ? 1 : -1);
            }
            break;
        case Mode::HardwareTest:
            if (k == kBoot) {
                ShowLibrary();
            } else if (k == kVolUp) {
                DrawTestScreen();
                metalio_panel_refresh(METALIO_REFRESH_CLEAN);
            } else {
                MetalioVibe_Pulse();
            }
            break;
        }
    }

    bool InHardwareTest() const { return mode_ == Mode::HardwareTest; }

    void Poll() {
        if (mode_ == Mode::Usb) usb_.Poll();
    }

private:
    void StartUsb() {
        mode_ = Mode::Usb;
        if (!usb_.Start()) ESP_LOGW(TAG, "USB drive not started");
    }

    void StopUsb() {
        usb_.Stop();
        sd_ok_ = metalio_sd_mounted();
        library_.Scan(sd_ok_); // the PC may have added or removed books
        mode_ = Mode::Library;
        library_.Show();
    }

    bool OpenBook(const std::string& path) {
        if (path == LibraryView::kSample) {
            book_.OpenText(std::string(sample_vi_txt_start,
                                       static_cast<size_t>(sample_vi_txt_end - sample_vi_txt_start) - 1),
                           "Trang thử chữ");
        } else if (!book_.Open(path)) {
            return false;
        }
        if (!path.empty()) SaveLastBookPath(path);
        mode_ = Mode::Reader;
        reader_.Open(&book_);
        reader_.Show(METALIO_REFRESH_CLEAN);
        return true;
    }

    void ShowLibrary() {
        mode_ = Mode::Library;
        if (!sd_ok_) {
            sd_ok_ = MountSd(); // the card may have been inserted since boot
            library_.Scan(sd_ok_);
        }
        library_.Show();
    }

    Mode mode_ = Mode::Library;
    bool sd_ok_ = false;
    TxtBook book_;
    LibraryView library_;
    ReaderView reader_;
    TocView toc_;
    UsbView usb_;
};

} // namespace

extern "C" void app_main(void) {
    ESP_LOGI(TAG, "inkdesk starting");
    InitNvs();
    if (metalio_bsp_init() != ESP_OK) {
        ESP_LOGE(TAG, "BSP init failed; staying idle so the log can be read");
        return;
    }
    MetalioAccel_SetAppTracking(true);

    static App app; // large: keep it off the main task stack
    app.Start();

    bool light_on = false;
    bool was_down[4] = {};
    int64_t last_status = 0;
    while (true) {
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            if (app.InHardwareTest()) {
                app.OnTouchDown(p);
            } else {
                while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10)); // act on release
                app.OnTouchRelease(p);
            }
        }

        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) { // the power key is handled through its click latch below
            const bool down = MetalioKeys_IsDown(k);
            if (down && !was_down[k]) app.OnKey(k);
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

        app.Poll();
        const int64_t now = esp_timer_get_time();
        if (now - last_status > 10 * 1000 * 1000) {
            last_status = now;
            LogStatus();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
