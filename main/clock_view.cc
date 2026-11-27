#include "clock_view.h"

#include "fonts.h"
#include "metalio_bsp.h"
#include "metalio_rtc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {

constexpr int kW = METALIO_LOGICAL_W;
constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kHeaderBottom = 114;
constexpr int kRowsTop = 180;
constexpr int kRowH = 120;
constexpr int kBoxW = 100, kValueW = 150;
constexpr int kPlusX = kW - kMarginX - kBoxW;
constexpr int kMinusX = kPlusX - kValueW - kBoxW;
constexpr const char* kLabels[] = {"Ngày", "Tháng", "Năm", "Giờ", "Phút"};

void Box(int x, int y, int w, int h, uint8_t gray) {
    metalio_panel_fill_rect(x, y, w, 2, gray);
    metalio_panel_fill_rect(x, y + h - 2, w, 2, gray);
    metalio_panel_fill_rect(x, y, 2, h, gray);
    metalio_panel_fill_rect(x + w - 2, y, 2, h, gray);
}

int DaysIn(int month, int year) {
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : kDays[month - 1];
}

} // namespace

ClockView::ClockView() : ui_(UiFont()) {}

void ClockView::Open() {
    if (MetalioRtc_TimeValid()) {
        const time_t now = time(nullptr);
        struct tm local = {};
        localtime_r(&now, &local);
        fields_[0] = local.tm_mday;
        fields_[1] = local.tm_mon + 1;
        fields_[2] = local.tm_year + 1900;
        fields_[3] = local.tm_hour;
        fields_[4] = local.tm_min;
    } else { // the build date ("Nov 28 2026") is closer than anything else known
        static const char* const kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
        char mon[4] = {};
        int day = 1, year = 2027;
        if (sscanf(__DATE__, "%3s %d %d", mon, &day, &year) == 3) {
            const char* at = strstr(kMonths, mon);
            fields_[1] = at ? static_cast<int>(at - kMonths) / 3 + 1 : 1;
            fields_[0] = day;
            fields_[2] = year;
        }
        fields_[3] = 8;
        fields_[4] = 0;
    }
    Show();
}

void ClockView::Clamp() {
    fields_[2] = std::clamp(fields_[2], 2025, 2099);
    fields_[0] = std::min(fields_[0], DaysIn(fields_[1], fields_[2]));
}

void ClockView::Redraw(int row) {
    const int top = kRowsTop + row * kRowH;
    metalio_panel_fill_rect(0, top, kW, kRowH, 15);
    const int base = top + kRowH / 2 + ui_.Ascender() / 2;
    ui_.DrawLine(kLabels[row], kMarginX, base);
    Box(kMinusX, top + 16, kBoxW, kRowH - 32, 0);
    Box(kPlusX, top + 16, kBoxW, kRowH - 32, 0);
    const int cy = top + kRowH / 2;
    metalio_panel_fill_rect(kMinusX + kBoxW / 2 - 16, cy - 2, 32, 4, 0);
    metalio_panel_fill_rect(kPlusX + kBoxW / 2 - 16, cy - 2, 32, 4, 0);
    metalio_panel_fill_rect(kPlusX + kBoxW / 2 - 2, cy - 16, 4, 32, 0);
    char v[8];
    snprintf(v, sizeof(v), row == 2 ? "%d" : "%02d", fields_[row]);
    ui_.DrawLine(v, kMinusX + kBoxW + (kValueW - ui_.MeasureLine(v)) / 2, base);
    metalio_panel_fill_rect(kMarginX, top + kRowH - 1, kW - 2 * kMarginX, 1, 10);
}

void ClockView::Show() {
    metalio_panel_clear();
    ui_.DrawLine("‹ Huỷ", kMarginX, kHeaderBaseline);
    constexpr const char* kSave = "Lưu ›";
    ui_.DrawLine(kSave, kW - kMarginX - ui_.MeasureLine(kSave), kHeaderBaseline);
    constexpr const char* kTitle = "Ngày giờ";
    ui_.DrawLine(kTitle, (kW - ui_.MeasureLine(kTitle)) / 2, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    for (int r = 0; r < 5; ++r) Redraw(r);
    const int y = kRowsTop + 5 * kRowH + 70;
    ui_.DrawLine("Giờ Việt Nam (GMT+7).", kMarginX, y);
    ui_.DrawLine("Khi có Wi-Fi, giờ sẽ tự lấy từ mạng.", kMarginX, y + 50);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

ClockView::Result ClockView::Touch(int x, int y) {
    if (y < kHeaderBottom + 8) return x < kW / 2 ? Result::Cancel : Result::Save;
    if (y < kRowsTop || y >= kRowsTop + 5 * kRowH) return Result::None;
    const int row = (y - kRowsTop) / kRowH;
    int delta = 0;
    if (x >= kPlusX - 20) delta = 1;
    else if (x >= kMinusX - 30 && x < kMinusX + kBoxW + 10) delta = -1;
    if (delta == 0) return Result::None;
    int& v = fields_[row];
    switch (row) { // wrap around, except the year
    case 0: v = (v - 1 + delta + DaysIn(fields_[1], fields_[2])) % DaysIn(fields_[1], fields_[2]) + 1; break;
    case 1: v = (v - 1 + delta + 12) % 12 + 1; break;
    case 2: v += delta; break;
    case 3: v = (v + delta + 24) % 24; break;
    default: v = (v + delta + 60) % 60; break;
    }
    Clamp();
    for (int r = 0; r < 3; ++r) Redraw(r); // a month or year may change the day
    if (row > 2) Redraw(row);
    const int top = row > 2 ? kRowsTop + row * kRowH : kRowsTop;
    const int h = row > 2 ? kRowH : 3 * kRowH;
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, top, kW, h);
    return Result::None;
}

int64_t ClockView::Epoch() const {
    struct tm local = {};
    local.tm_mday = fields_[0];
    local.tm_mon = fields_[1] - 1;
    local.tm_year = fields_[2] - 1900;
    local.tm_hour = fields_[3];
    local.tm_min = fields_[4];
    local.tm_isdst = 0;
    return static_cast<int64_t>(mktime(&local)); // local (TZ) to UTC
}
