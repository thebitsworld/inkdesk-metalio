#pragma once

// Paged reading view for a TxtBook: Bitter body text, footer with page,
// percentage and title, position saved on every turn.

#include <cstddef>
#include <vector>

#include "highlights.h"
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
    /** A clean (flashing) refresh every `n` page turns; 0: never. */
    void SetCleanEvery(int n) { clean_every_ = n; }

    /** Note offset for a touch on a note reference of the page on screen, or SIZE_MAX. */
    size_t NoteAt(int x, int y) const;
    /** Show a note in a box over the lower part of the page. */
    void ShowNote(size_t offset);
    bool NoteOpen() const { return note_open_; }
    /** Close the note box (redraws the page). */
    void CloseNote();

    /** Highlights drawn on the pages (may be nullptr). */
    void SetHighlights(const Highlights* highlights) { highlights_ = highlights; }

    /**
     * Words of the page on screen from the one under (x0, y0) to the one
     * under (x1, y1) (either order): book offsets [*begin, *end). False if
     * no word is near (x0, y0).
     */
    bool WordRangeAt(int x0, int y0, int x1, int y1, size_t* begin, size_t* end) const;

    /** Show [begin, end) selected, with the action bar in place of the footer. */
    void ShowSelection(size_t begin, size_t end, bool can_remove);
    bool Selecting() const { return selecting_; }
    size_t SelectionBegin() const { return sel_begin_; }
    size_t SelectionEnd() const { return sel_end_; }
    enum class SelectionAction { None, Highlight, Note, Remove, Cancel };
    /** Button of the action bar under a touch; None for the page itself. */
    SelectionAction SelectionHit(int x, int y) const;
    /** Leave selection mode; redraws the page unless another screen follows. */
    void EndSelection(bool redraw = true);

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
    int clean_every_ = 8;
    size_t page_base_ = 0; // window base of the page on screen (note hits are relative to it)
    bool note_open_ = false;
    const Highlights* highlights_ = nullptr;
    bool selecting_ = false;
    bool can_remove_ = false;
    size_t sel_begin_ = 0, sel_end_ = 0;
};
