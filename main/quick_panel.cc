#include "quick_panel.h"

#include "metalio_bsp.h"
#include "metalio_rtc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

using namespace ui;

namespace {

constexpr int kHeight = 700;
constexpr int kToneH = 196; // the book text section, over a book
constexpr int kStep = 10; // % a −/+ press moves

} // namespace

void QuickPanel::Slider(int y, const std::string& label, const std::string& value, int percent, const char* minus,
                        const char* plus, Rect* bar, Rect* less, Rect* more, bool enabled) {
    Text(UiSize::kBody, label, kPad, y + 30);
    TextRight(UiSize::kBody, value, kW - kPad, y + 30, kInk2);
    constexpr int kBtn = 64;
    const int bw = std::strlen(minus) > 3 ? 100 : kBtn; // words need wider buttons than − and +
    *less = {kPad, y + 48, bw, kBtn};
    *more = {kW - kPad - bw, y + 48, bw, kBtn};
    *bar = {less->Right() + 16, y + 48 + 16, more->x - less->Right() - 32, 32};
    for (Rect* b : {less, more}) {
        Fill(*b, kWhite);
        Frame(*b, 3, enabled ? kBlack : kInk3);
    }
    const std::string m = minus, p = plus;
    TextMiddle(m.size() > 3 ? UiSize::kCaption : UiSize::kLargeBold, m, *less, true, enabled ? kBlack : kInk3);
    TextMiddle(p.size() > 3 ? UiSize::kCaption : UiSize::kLargeBold, p, *more, true, enabled ? kBlack : kInk3);
    Fill(*bar, kWhite);
    Frame(*bar, 3, enabled ? kBlack : kInk3);
    const Rect in = bar->Inset(5);
    if (enabled) Fill({in.x, in.y, in.w * std::clamp(percent, 0, 100) / 100, in.h}, kBlack);
}

void QuickPanel::Draw(const State& s) {
    state_ = s;
    const int extra = s.reading ? kToneH : 0;
    bottom_ = kHeight + extra;
    Fill({0, 0, kW, bottom_}, kWhite);
    // Time and the day.
    char time_text[16] = "--:--", day[64] = "";
    if (MetalioRtc_TimeValid()) {
        static const char* const kDays[] = {"Chủ nhật", "Thứ Hai", "Thứ Ba", "Thứ Tư", "Thứ Năm", "Thứ Sáu", "Thứ Bảy"};
        const time_t now = time(nullptr);
        struct tm t = {};
        localtime_r(&now, &t);
        snprintf(time_text, sizeof(time_text), "%02d:%02d", t.tm_hour, t.tm_min);
        snprintf(day, sizeof(day), "%s %d/%d", kDays[t.tm_wday], t.tm_mday, t.tm_mon + 1);
    }
    Text(UiSize::kDigits, time_text, kPad, 104);
    const metalio_battery_t b = metalio_battery();
    char battery[48] = "";
    if (b.level >= 0) snprintf(battery, sizeof(battery), b.charging ? "Đang sạc %d%%" : "Pin %d%%", b.level);
    TextRight(UiSize::kSmall, day, kW - kPad, 62, kInk2);
    TextRight(UiSize::kSmall, battery, kW - kPad, 100, kInk2);
    // Light.
    char level[16], warm[24];
    snprintf(level, sizeof(level), s.light_on ? "%d%%" : "Tắt", s.level);
    snprintf(warm, sizeof(warm), "%d%% vàng", s.warmth);
    Slider(140, "Độ sáng", level, s.light_on ? s.level : 0, "−", "+", &level_bar_, &level_less_, &level_more_, true);
    Slider(290, "Màu đèn: trắng – vàng", warm, s.warmth, "Trắng", "Vàng", &warm_bar_, &warm_less_, &warm_more_,
           s.light_on);
    // Tiles.
    struct T {
        Icon icon;
        const char* label;
        bool on;
    };
    const T tiles[4] = {{Icon::kLight, "Đèn", s.light_on},
                        {Icon::kWifi, s.wifi_on ? "Wi-Fi bật" : "Wi-Fi", s.wifi_on},
                        {Icon::kUsb, "USB", false},
                        {Icon::kSleep, "Nghỉ", false}};
    dark_step_ = contrast_step_ = smooth_row_ = {};
    if (s.reading) {
        const int y = 440;
        Text(UiSize::kCaption, "CHỮ TRONG SÁCH", kPad, y + 18, kInk2);
        const int half = (kW - 2 * kPad - 24) / 2;
        auto signed_text = [](int v) {
            char b[8];
            snprintf(b, sizeof(b), v > 0 ? "+%d" : (v < 0 ? "−%d" : "%d"), v < 0 ? -v : v);
            return std::string(b);
        };
        Text(UiSize::kSmall, "Độ đậm", kPad, y + 58);
        dark_step_ = {kPad, y + 70, half, 60};
        Stepper(dark_step_, signed_text(s.darkness));
        Text(UiSize::kSmall, "Tương phản", kPad + half + 24, y + 58);
        contrast_step_ = {kPad + half + 24, y + 70, half, 60};
        Stepper(contrast_step_, signed_text(s.contrast));
        smooth_row_ = {kPad, y + 140, kW - 2 * kPad, 52};
        Text(UiSize::kSmall, "Làm mịn chữ", kPad, smooth_row_.CenterY() + 9);
        Toggle(smooth_row_.Right() - 76, smooth_row_.CenterY() - 20, s.smooth);
    }
    const int gap = 14, tw = (kW - 2 * kPad - 3 * gap) / 4, ty = 452 + extra, th = 132;
    for (int i = 0; i < 4; ++i) {
        const Rect r{kPad + i * (tw + gap), ty, tw, th};
        tiles_[i] = r;
        const uint8_t ink = tiles[i].on ? kWhite : kBlack, paper = tiles[i].on ? kBlack : kWhite;
        if (tiles[i].on) Fill(r, kBlack);
        else {
            Fill(r, kWhite);
            Frame(r, 3, kBlack);
        }
        DrawIcon(tiles[i].icon, r.CenterX() - 22, r.y + 22, 44, ink, paper);
        TextCenter(UiSize::kSmall, tiles[i].label, r.CenterX(), r.y + 108, ink, paper, r.w - 8);
    }
    if (s.wifi_on && !s.wifi_note.empty()) Text(UiSize::kCaption, s.wifi_note, kPad, ty + th + 34, kInk2, kWhite, kW - 2 * kPad);
    RoundFill({kW / 2 - 45, bottom_ - 34, 90, 8}, 4, kInk3);
    HLine(0, bottom_ - 3, kW, 3, kBlack);
}

void QuickPanel::ShowOverPage(const State& s) {
    Draw(s);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

void QuickPanel::Show(const State& s) {
    Draw(s);
    metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, 0, kW, bottom_);
}

void QuickPanel::Update(const State& s) {
    Draw(s);
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, 120, kW, bottom_ - 120);
}

QuickPanel::Event QuickPanel::Touch(int x, int y, Gesture g) {
    if (g == Gesture::kSwipeUp || (y >= bottom_ && g == Gesture::kTap)) return Event::kClose;
    if (g != Gesture::kTap && g != Gesture::kLongPress) return Event::kNone;
    auto from_bar = [&](const Rect& bar) {
        return std::clamp((x - bar.x) * 100 / std::max(1, bar.w), 0, 100);
    };
    if (level_bar_.Hit(x, y, 20)) {
        value_ = std::max(5, from_bar(level_bar_));
        return Event::kLevel;
    }
    if (level_less_.Hit(x, y, 8) || level_more_.Hit(x, y, 8)) {
        const int d = level_more_.Hit(x, y, 8) ? kStep : -kStep;
        value_ = std::clamp((state_.light_on ? state_.level : 0) + d, 0, 100);
        return Event::kLevel; // 0: the light goes off
    }
    if (!state_.light_on) {
        // The colour needs the light on: the bar and its buttons do nothing.
    } else if (warm_bar_.Hit(x, y, 20)) {
        value_ = from_bar(warm_bar_);
        return Event::kWarmth;
    } else if (warm_less_.Hit(x, y, 8) || warm_more_.Hit(x, y, 8)) {
        value_ = std::clamp(state_.warmth + (warm_more_.Hit(x, y, 8) ? kStep : -kStep), 0, 100);
        return Event::kWarmth;
    }
    if (const int d = HitStepper(dark_step_, x, y); d != 0) {
        value_ = std::clamp(state_.darkness + d, -5, 5);
        return value_ == state_.darkness ? Event::kNone : Event::kDarkness;
    }
    if (const int d = HitStepper(contrast_step_, x, y); d != 0) {
        value_ = std::clamp(state_.contrast + d, -5, 5);
        return value_ == state_.contrast ? Event::kNone : Event::kContrast;
    }
    if (smooth_row_.Hit(x, y, 6)) return Event::kSmooth;
    static const Event kTiles[4] = {Event::kLight, Event::kWifi, Event::kUsb, Event::kSleep};
    for (int i = 0; i < 4; ++i) {
        if (tiles_[i].Hit(x, y, 6)) return kTiles[i];
    }
    return Event::kNone;
}
