#pragma once

// Settings screen: one row per setting (label, current choice), eleven a
// page, then "Wi-Fi", "Đồng bộ KOReader", "Thư viện mạng" and "Ngày giờ". Touch a row to switch to its next choice; Vol+/Vol-
// or the footer page through; touch the header ("Quay lại") or press BOOT
// to go back.

#include "settings.h"
#include "text_page.h"

class SettingsView {
public:
    SettingsView();

    void Show();
    void Page(int delta);
    /** Row under a logical touch point, or Setting::kCount if none. */
    Setting Hit(int x, int y) const;
    bool HitBack(int x, int y) const;
    /** The "Ngày giờ" row (opens the clock setting). */
    bool HitClock(int x, int y) const;
    /** The "Wi-Fi" row (opens the Wi-Fi screen). */
    bool HitWifi(int x, int y) const;
    /** The "Đồng bộ KOReader" and "Thư viện mạng" rows. */
    bool HitSync(int x, int y) const;
    bool HitOpds(int x, int y) const;
    /** The footer's page link; NextPageWrapping goes on (back to the first after the last). */
    bool HitNextPage(int x, int y) const;
    void NextPageWrapping();
    /** VCOM read from the unit (mV) or 0: the black depth row is then fixed. */
    void SetCalibratedVcom(int mv) { calibrated_vcom_ = mv; }

private:
    int PageCount() const;
    int RowAt(int x, int y) const; // index over all rows, -1 outside

    TextPage ui_;
    int calibrated_vcom_ = 0;
    int page_ = 0;
};
