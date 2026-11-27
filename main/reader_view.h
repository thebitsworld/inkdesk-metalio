#pragma once

// Paged reading view for a TxtBook: Bitter body text, footer with page,
// percentage and title, position saved on every turn.

#include <cstddef>
#include <vector>

#include "metalio_bsp.h"
#include "text_page.h"
#include "txt_book.h"

class ReaderView {
public:
    ReaderView();

    /** Start showing `book` at its saved position (the book must outlive the view). */
    void Open(const TxtBook* book);
    void Show(metalio_refresh_t refresh);
    void Turn(int delta);

    /** Start a new page at a byte offset (table of contents). */
    void JumpTo(size_t offset);
    /** Byte offset of the page on screen. */
    size_t Position() const;
    /** Last TOC entry at or before the page on screen, or nullptr. */
    const TocEntry* CurrentChapter() const;

private:
    bool AddPagesBefore(); // lay out backwards from the first known page start

    const TxtBook* book_ = nullptr;
    TextPage body_;
    TextPage ui_;
    PageStyle style_;
    std::vector<size_t> starts_; // byte offset of each page seen so far
    size_t index_ = 0;
    bool at_end_ = false;
    int turns_ = 0;
};
