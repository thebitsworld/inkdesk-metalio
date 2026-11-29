#pragma once

// Library tab (design A+): .txt/.epub files in /sd/books and the card root,
// plus the built-in sample. From the top: status line, "Thư viện" with a
// search button, the "Đọc tiếp" card (the last book), filter chips (all,
// reading, unread, finished), then covers (3 a row, with the progress
// under each) or a list, the page footer ("Lưới | Danh sách" at its left
// switches the view) and the tab bar. Swipe left/right or Vol+/Vol- page
// through. Holding a book opens a sheet: read, mark as read, sync, convert
// again, delete.

#include <string>
#include <unordered_set>
#include <vector>

#include "ui.h"

class LibraryView {
public:
    static constexpr const char* kSample = ""; // path value of the built-in sample entry

    enum class Filter { kAll, kReading, kUnread, kFinished };
    enum class HoldAction { kNone, kRead, kToggleRead, kSync, kConvertAgain, kDelete, kClose };

    /** Rescan the card (call after mounting). */
    void Scan(bool sd_mounted);
    /** Progress changed (a book was read): read it again for the covers and filters. */
    void RefreshProgress();
    void Show();
    void Page(int delta);

    /** The line under the "Đọc tiếp" card ("Hôm nay 25/30 phút · chuỗi 6 ngày"). */
    void SetTodayLine(const std::string& line) { today_line_ = line; }
    /** The last book (the card), "" for none. */
    void SetLastBook(const std::string& path, const std::string& chapter);

    /** Path of the book under a touch (covers or list); nullptr outside. */
    const std::string* Hit(int x, int y) const;
    /** The "Đọc tiếp" card. */
    bool HitContinue(int x, int y) const { return has_card_ && card_.Hit(x, y); }
    const std::string& LastBook() const { return last_path_; }
    bool HitSearch(int x, int y) const { return search_.Hit(x, y, 12); }
    /** A chip or the view switch: applied and shown; false if the touch was elsewhere. */
    bool TouchControls(int x, int y);

    /** Titles containing `query` only ("" for all), marks and case ignored ("dac nhan tam" finds "Đắc nhân tâm"); shown with a chip to clear it. */
    void SetQuery(const std::string& query);

    /** The sheet for a held book (`sync`: the KOSync row). */
    void ShowHold(const std::string& path, bool sync);
    HoldAction HitHold(int x, int y);
    const std::string& HeldBook() const { return held_; }
    /** The book was deleted from the card. */
    void Remove(const std::string& path);
    /** Title of a book in the list ("" if unknown). */
    std::string TitleOf(const std::string& path) const;
    /** Every book on the card as (path, title), in the library's order. */
    std::vector<std::pair<std::string, std::string>> Books() const {
        std::vector<std::pair<std::string, std::string>> out;
        for (const Entry& e : entries_) {
            if (!e.path.empty()) out.push_back({e.path, e.title});
        }
        return out;
    }
    /** Progress of a book (per mille, -1 never opened). */
    int ProgressOf(const std::string& path) const;
    /** Draw a book's cover (or its title in a frame) in w x h at x, y. */
    void DrawCoverOf(const std::string& path, int x, int y, int w, int h);

private:
    struct Entry {
        std::string path; // empty: built-in sample
        std::string title;
        size_t bytes;
        int progress; // per mille, -1 never opened
        std::string folded; // the title without case and marks, for the search
    };
    bool Grid() const;
    bool Passes(const Entry& e, Filter f) const;
    std::vector<const Entry*> Visible() const;
    int Rows() const; // rows of covers or list lines on a page
    int PerPage() const;
    int PageCount() const;
    void DrawCard();
    void DrawChips();
    void DrawGrid(const std::vector<const Entry*>& page);
    void DrawList(const std::vector<const Entry*>& page);
    void DrawCover(const Entry& e, int x, int y, int w, int h);
    const Entry* Find(const std::string& path) const;
    int CountOf(Filter f) const;

    std::vector<Entry> entries_;
    std::unordered_set<std::string> no_cover_; // EPUBs whose cover could not be read (not tried again)
    bool sd_mounted_ = false;
    int page_ = 0;
    Filter filter_ = Filter::kAll;
    std::string query_, folded_query_;
    std::string last_path_, last_chapter_, today_line_;
    std::string held_;
    bool delete_armed_ = false;
    std::vector<HoldAction> hold_actions_;
    ui::Sheet sheet_;
    // Places drawn by Show (for the hits).
    bool has_card_ = false;
    ui::Rect card_, search_, view_switch_, clear_query_;
    std::vector<std::pair<ui::Rect, Filter>> chips_;
    int list_top_ = 0;
    std::vector<std::pair<ui::Rect, const Entry*>> cells_;
};
