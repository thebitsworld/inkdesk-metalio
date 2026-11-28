#pragma once

// Quick panel (design A+): pulled down from the top edge on any screen,
// over the top half of it. The time, date and battery; brightness and the
// white/yellow mix of the light (−/+ or a tap on the bar); tiles for the
// light, Wi-Fi, the USB drive and resting now. A swipe up, a tap below the
// panel or BOOT closes it (the screen under it is drawn again).

#include <string>

#include "gesture.h"
#include "ui.h"

class QuickPanel {
public:
    struct State {
        bool light_on = false;
        int level = 40;  // brightness %, when on
        int warmth = 50; // 0 white .. 100 yellow
        bool wifi_on = false;
        std::string wifi_note; // network name or "Tắt"
        // Over a book: its text's tone, set and seen at once.
        bool reading = false;
        int darkness = 0, contrast = 0; // -5..+5
        bool smooth = true;
    };
    enum class Event { kNone, kClose, kLight, kLevel, kWarmth, kWifi, kUsb, kSleep, kDarkness, kContrast, kSmooth };

    void Show(const State& s);
    /** Redraw the sliders and tiles after a change (a quick partial refresh). */
    void Update(const State& s);
    /** Draw over what is in the framebuffer (the page drawn again) and refresh the whole screen. */
    void ShowOverPage(const State& s);
    /** kLevel / kWarmth come with the new value in Value(). */
    Event Touch(int x, int y, Gesture g);
    int Value() const { return value_; }
    int Bottom() const { return bottom_; }

private:
    void Draw(const State& s);
    void Slider(int y, const std::string& label, const std::string& value, int percent, const char* minus,
                const char* plus, ui::Rect* bar, ui::Rect* less, ui::Rect* more, bool enabled);

    State state_;
    int value_ = 0;
    int bottom_ = 0;
    ui::Rect level_bar_, level_less_, level_more_, warm_bar_, warm_less_, warm_more_;
    ui::Rect tiles_[4];
    ui::Rect dark_step_, contrast_step_, smooth_row_;
};
