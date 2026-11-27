#include "settings_view.h"

#include "kosync.h"

#include "battery_icon.h"
#include "fonts.h"
#include "metalio_bsp.h"
#include "metalio_rtc.h"
#include "wifi.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace {

constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kListTop = 130;
constexpr int kRowH = 88; // label left, value framed on the right, one line
constexpr int kRowsPerPage = 11;
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;
// Rows: every device setting, then "Wi-Fi", "Đồng bộ KOReader", "Thư viện
// mạng" and "Ngày giờ" (screens of their own).
constexpr int kRowCount = static_cast<int>(Setting::kDeviceCount) + 4;
constexpr int kWifiRow = kRowCount - 4;
constexpr int kSyncRow = kRowCount - 3;
constexpr int kOpdsRow = kRowCount - 2;
constexpr int kClockRow = kRowCount - 1;

} // namespace

SettingsView::SettingsView() : ui_(UiFont()) {}

int SettingsView::PageCount() const {
    return (kRowCount + kRowsPerPage - 1) / kRowsPerPage;
}

void SettingsView::Page(int delta) {
    const int next = std::clamp(page_ + delta, 0, PageCount() - 1);
    if (next == page_) return;
    page_ = next;
    Show();
}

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
    const int first = page_ * kRowsPerPage;
    const int last = std::min(kRowCount, first + kRowsPerPage);
    for (int i = first; i < last; ++i) {
        const bool clock_row = i == kClockRow, wifi_row = i == kWifiRow, sync_row = i == kSyncRow,
                   opds_row = i == kOpdsRow;
        const bool screen_row = clock_row || wifi_row || sync_row || opds_row;
        const auto setting = static_cast<Setting>(screen_row ? 0 : i);
        const int top = kListTop + (i - first) * kRowH;
        const int base = top + kRowH / 2 + ui_.Ascender() / 2;
        ui_.DrawLine(clock_row  ? "Ngày giờ"
                     : wifi_row ? "Wi-Fi"
                     : sync_row ? "Đồng bộ KOReader"
                     : opds_row ? "Thư viện mạng"
                                : s.Label(setting),
                     kMarginX, base);
        char value[48];
        if (sync_row) {
            const std::string& user = KoSync::Get().User();
            snprintf(value, sizeof(value), "%s",
                     KoSync::Get().Configured() ? EllipsizeLine(ui_, user, 260).c_str() : "Chưa có tài khoản");
        } else if (opds_row) {
            snprintf(value, sizeof(value), "Mở ›");
        } else if (wifi_row) {
            const std::string ssid = Wifi::Get().SavedSsid();
            snprintf(value, sizeof(value), "%s", ssid.empty() ? "Chưa nối" : EllipsizeLine(ui_, ssid, 300).c_str());
        } else if (clock_row) {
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
    char footer[64];
    if (PageCount() > 1) {
        snprintf(footer, sizeof(footer), "Trang %d/%d · %s", page_ + 1, PageCount(),
                 page_ + 1 < PageCount() ? "Tiếp ›" : "Về đầu ›");
    } else {
        snprintf(footer, sizeof(footer), "Chạm một dòng để đổi");
    }
    ui_.DrawLine(footer, kMarginX, kFooterBaseline);
    DrawBattery(ui_, METALIO_LOGICAL_W - kMarginX - 150, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

int SettingsView::RowAt(int x, int y) const {
    if (x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return -1;
    const int row = (y - kListTop) / kRowH;
    if (row >= kRowsPerPage) return -1;
    const int i = page_ * kRowsPerPage + row;
    return i < kRowCount ? i : -1;
}

Setting SettingsView::Hit(int x, int y) const {
    const int i = RowAt(x, y);
    if (i < 0 || i >= static_cast<int>(Setting::kDeviceCount)) return Setting::kCount;
    const auto s = static_cast<Setting>(i);
    if (s == Setting::kBlackDepth && calibrated_vcom_ > 0) return Setting::kCount;
    return s;
}

bool SettingsView::HitClock(int x, int y) const {
    return RowAt(x, y) == kClockRow;
}

bool SettingsView::HitWifi(int x, int y) const {
    return RowAt(x, y) == kWifiRow;
}

bool SettingsView::HitSync(int x, int y) const {
    return RowAt(x, y) == kSyncRow;
}

bool SettingsView::HitOpds(int x, int y) const {
    return RowAt(x, y) == kOpdsRow;
}

bool SettingsView::HitBack(int x, int y) const {
    (void)x;
    return y < kListTop - 16; // the whole header band
}

bool SettingsView::HitNextPage(int x, int y) const {
    return PageCount() > 1 && x < METALIO_LOGICAL_W - kMarginX - 160 && y >= kFooterBaseline - 60;
}

void SettingsView::NextPageWrapping() {
    page_ = (page_ + 1) % PageCount();
    Show();
}
