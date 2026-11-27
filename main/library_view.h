#pragma once

// Book list: .txt files in /sd/books and the card root, plus the built-in
// sample. Touch a row to open it; Vol+/Vol- page through the list.

#include <string>
#include <vector>

#include "text_page.h"

class LibraryView {
public:
    static constexpr const char* kSample = "";  // path value of the built-in sample entry

    LibraryView();

    /** Rescan the card (call after mounting). */
    void Scan(bool sd_mounted);
    void Show();
    void Page(int delta);

    /** Path of the book under a logical touch point; nullptr outside the list. */
    const std::string* Hit(int x, int y) const;

    /** The "USB" button in the header (copy books from a PC). */
    bool HitUsbButton(int x, int y) const;
    /** The "Cài đặt" (settings) button in the header. */
    bool HitSettingsButton(int x, int y) const;
    /** The "Thống kê" (reading stats) button in the header. */
    bool HitStatsButton(int x, int y) const;

private:
    struct Entry {
        std::string path;   // empty: built-in sample
        std::string title;
        size_t bytes;
    };
    int PageCount() const;

    TextPage ui_;
    std::vector<Entry> entries_;
    bool sd_mounted_ = false;
    int page_ = 0;
    int usb_x_ = 440; // left edges of the header buttons, set by Show
    int settings_x_ = 300;
    int stats_x_ = 160;
};
