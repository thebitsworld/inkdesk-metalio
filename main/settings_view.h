#pragma once

// Settings screen: one row per setting (label, current choice). Touch a row
// to switch to its next choice; touch the header ("Quay lại") or press BOOT
// to go back.

#include "settings.h"
#include "text_page.h"

class SettingsView {
public:
    SettingsView();

    void Show();
    /** Row under a logical touch point, or Setting::kCount if none. */
    Setting Hit(int x, int y) const;
    bool HitBack(int x, int y) const;
    /** The last row, "Ngày giờ" (opens the clock setting). */
    bool HitClock(int x, int y) const;
    /** VCOM read from the unit (mV) or 0: the black depth row is then fixed. */
    void SetCalibratedVcom(int mv) { calibrated_vcom_ = mv; }

private:
    TextPage ui_;
    int calibrated_vcom_ = 0;
};
