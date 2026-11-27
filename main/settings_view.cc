#include "settings_view.h"

#include "battery_icon.h"
#include "fonts.h"
#include "metalio_bsp.h"
#include "metalio_rtc.h"

#include <cstdio>
#include <ctime>

namespace {

constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kListTop = 130;
constexpr int kRowH = 88; // label left, value framed on the right, one line
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;

} // namespace

SettingsView::SettingsView() : ui_(UiFont()) {}

void SettingsView::Show() {
    metalio_panel_clear();
    ui_.DrawLine("Cài đặt", kMarginX, kHeaderBaseline);
    // "Back" button on the right of the header, like the library's USB button.
    const char* back = "Quay lại";
    const int bw = ui_.MeasureLine(back);
    const int bx = METALIO_LOGICAL_W - kMarginX - bw - 32;
    metalio_panel_fill_rect(bx, 36, bw + 32, 66, 0);
    metalio_panel_fill_rect(bx + 3, 39, bw + 26, 60, 15);
    ui_.DrawLine(back, bx + 16, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kListTop - 16, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);
    const Settings& s = Settings::Get();
    // One row per device setting, then "Ngày giờ" (a screen of its own).
    for (int i = 0; i <= static_cast<int>(Setting::kDeviceCount); ++i) {
        const bool clock_row = i == static_cast<int>(Setting::kDeviceCount);
        const auto setting = static_cast<Setting>(clock_row ? 0 : i);
        const int top = kListTop + i * kRowH;
        const int base = top + kRowH / 2 + ui_.Ascender() / 2;
        ui_.DrawLine(clock_row ? "Ngày giờ" : s.Label(setting), kMarginX, base);
        char value[48];
        if (clock_row) {
            if (MetalioRtc_TimeValid()) {
                const time_t now = time(nullptr);
                struct tm local = {};
                localtime_r(&now, &local);
                strftime(value, sizeof(value), "%d/%m/%Y %H:%M", &local);
            } else {
                snprintf(value, sizeof(value), "Chưa đặt");
            }
        } else if (setting == Setting::kBlackDepth && calibrated_vcom_ > 0) {
            snprintf(value, sizeof(value), "Theo máy (%d mV)", calibrated_vcom_);
        } else {
            snprintf(value, sizeof(value), "%s", s.ValueText(setting));
        }
        // Value right-aligned and framed: it looks tappable.
        const int vw = ui_.MeasureLine(value);
        const int vx = METALIO_LOGICAL_W - kMarginX - vw - 20;
        metalio_panel_fill_rect(vx - 2, top + 22, vw + 24, kRowH - 44 + 4, 6);
        metalio_panel_fill_rect(vx, top + 24, vw + 20, kRowH - 44, 15);
        ui_.DrawLine(value, vx + 10, base);
        metalio_panel_fill_rect(kMarginX, top + kRowH - 1, METALIO_LOGICAL_W - 2 * kMarginX, 1, 10);
    }
    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, METALIO_LOGICAL_W - 2 * kMarginX, 1, 8);
    ui_.DrawLine("Chạm một dòng để đổi", kMarginX, kFooterBaseline);
    DrawBattery(ui_, METALIO_LOGICAL_W - kMarginX - 180, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

Setting SettingsView::Hit(int x, int y) const {
    if (x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return Setting::kCount;
    const int row = (y - kListTop) / kRowH;
    if (row >= static_cast<int>(Setting::kDeviceCount)) return Setting::kCount;
    const auto s = static_cast<Setting>(row);
    if (s == Setting::kBlackDepth && calibrated_vcom_ > 0) return Setting::kCount;
    return s;
}

bool SettingsView::HitClock(int x, int y) const {
    if (x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return false;
    return (y - kListTop) / kRowH == static_cast<int>(Setting::kDeviceCount);
}

bool SettingsView::HitBack(int x, int y) const {
    (void)x;
    return y < kListTop - 16; // the whole header band
}
