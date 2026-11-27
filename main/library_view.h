#pragma once

// Book list: .txt/.epub files in /sd/books and the card root, plus the
// built-in sample, as a grid of covers (3 x 3; thumbnails made when a book
// is first opened, the title in a frame until then) or a list. Touch a
// book to open it; Vol+/Vol- page; the footer button switches the view.

#include <string>
#include <unordered_set>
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
    /** The footer button switching covers / list (the caller cycles kLibraryView). */
    bool HitViewButton(int x, int y) const;
    /** After a change of view: keep the first book shown on screen. */
    void ViewChanged();

private:
    struct Entry {
        std::string path;   // empty: built-in sample
        std::string title;
        size_t bytes;
    };
    int PageCount() const;
    int PerPage() const;
    bool Grid() const;
    void DrawGrid();
    void DrawList();

    TextPage ui_;
    std::vector<Entry> entries_;
    std::unordered_set<std::string> no_cover_; // EPUBs whose cover could not be read (not tried again)
    bool sd_mounted_ = false;
    int page_ = 0;
    int usb_x_ = 440; // left edges of the header buttons, set by Show
    int settings_x_ = 300;
    int stats_x_ = 160;
    int view_x_ = 250, view_w_ = 160; // the footer button, set by Show
};
