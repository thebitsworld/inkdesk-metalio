#pragma once

// Table of contents of the open book: one row per entry, indented by depth,
// the current chapter marked. Touch an entry to jump there; Vol+/Vol- page
// the list; BOOT (or the left of the header) goes back to the page; the
// right of the header ("Tô sáng") lists the highlights.

#include <cstddef>
#include <vector>

#include "epub_text.h"
#include "text_page.h"

class TocView {
public:
    TocView();

    /**
     * Show `toc`, starting on the page that holds the entry at or before
     * `position`. `title` heads the list (touch: back), `link` is the right
     * of the header, `empty` the text when there are no rows. The same view
     * lists the bookmarks.
     */
    void Open(const std::vector<TocEntry>* toc, size_t position, const char* title = "‹ Mục lục",
              const char* link = "Tô sáng ›", const char* empty = "Sách này không có mục lục.");
    void Show();
    void Page(int delta);

    /** Entry under a logical touch point, or nullptr. */
    const TocEntry* Hit(int x, int y) const;
    /** The left of the header row (back to the book). */
    bool HitBack(int x, int y) const;
    /** The right of the header row (the link: highlights, or the contents from the bookmarks). */
    bool HitLink(int x, int y) const;

private:
    int PageCount() const;

    TextPage ui_;
    const std::vector<TocEntry>* toc_ = nullptr;
    int current_ = -1;
    int page_ = 0;
    const char* title_ = "";
    const char* link_ = "";
    const char* empty_ = "";
};
