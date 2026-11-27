#pragma once

// The open book's highlights, in book order: two lines per row (the start
// of the quote, then percentage and the note, or the chapter). Touch a row to go to it;
// Vol+/Vol- page the list; BOOT or the header goes back to the contents.

#include <cstddef>

#include "highlights.h"
#include "text_page.h"
#include "txt_book.h"

class HighlightsView {
public:
    HighlightsView();

    void Open(const Highlights* highlights, const TxtBook* book, size_t position);
    void Show();
    void Page(int delta);

    /** Highlight under a logical touch point, or nullptr. */
    const Highlight* Hit(int x, int y) const;
    bool HitBack(int x, int y) const;

private:
    int PageCount() const;

    TextPage ui_;
    const Highlights* highlights_ = nullptr;
    const TxtBook* book_ = nullptr;
    int page_ = 0;
};
