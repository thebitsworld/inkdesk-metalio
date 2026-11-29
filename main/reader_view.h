#pragma once

// Paged reading view for a TxtBook: Bitter body text (size, spacing and
// margins from the reading settings), footer with percentage, battery and
// chapter, position saved on every turn.

#include <cstddef>
#include <vector>

#include "bookmarks.h"
#include "highlights.h"
#include "metalio_bsp.h"
#include "settings.h"
#include "text_page.h"
#include "thumbnail.h"
#include "txt_book.h"

class ReaderView {
public:
    ReaderView();

    /**
     * Fonts, spacing and margins. With a book open the page is laid out
     * again from the same first byte (the caller redraws).
     */
    void SetLayout(const ReaderLayout& layout);

    // Reader menu: a sheet over the lower part of the page with the
    // chapter, a progress bar to jump, chapter steps, the table of contents
    // and the layout settings; the page above shows each change at once.
    void OpenMenu();
    bool MenuOpen() const { return menu_open_; }
    enum class MenuResult { Stay, Closed, OpenToc, OpenBookmarks, Search, Sync, Ai };
    /** Show the KOReader sync button in the menu (an EPUB and a KOSync account). */
    void SetSyncEnabled(bool on) { sync_enabled_ = on; }
    /** A touch while the menu is open: acts and redraws. */
    MenuResult MenuTouch(int x, int y);
    /** Close the menu and redraw the page. */
    void CloseMenu();

    /**
     * Standby screen (DuoReader, dpReader): the book's cover large and framed
     * (or its title in a frame when it has none), the title, % read and
     * battery, and how to wake. Full refresh; `extra` is one more line
     * under them (reading time today), may be empty.
     */
    void ShowSleepScreen(const std::string& extra, const char* hint = nullptr, bool refresh = true);
    /** A book was opened in the view (ShowSleepScreen needs one). */
    bool HasBook() const { return book_ != nullptr; }
    /** The cover shrunk for the library grid (w == 0 if the book has none). */
    Thumbnail MakeThumbnail(int max_w, int max_h) const;

    /** Start showing `book` at its saved position (the book must outlive the view). */
    void Open(const TxtBook* book);
    /** Draw the page; `push` false leaves it in the framebuffer (something goes over it first). */
    void Show(metalio_refresh_t refresh, bool push = true);
    void Turn(int delta);

    /** The start of the next (dir > 0) or this/previous chapter (dir < 0); false if none. */
    bool StepChapter(int dir);
    /** Start a new page at a byte offset (table of contents). */
    void JumpTo(size_t offset);
    /** Start a new page at the paragraph holding `offset` (a search result). */
    void JumpToParagraphOf(size_t offset) { JumpTo(ParagraphStart(offset)); }
    /** First byte after the page on screen. */
    size_t PageEnd() const { return page_end_; }
    /** Byte offset of the page on screen. */
    size_t Position() const;
    /** Last TOC entry at or before the page on screen, or nullptr. */
    const TocEntry* CurrentChapter() const;
    /** Page turns since the view was made (reading stats count them). */
    int TurnCount() const { return turns_; }
    /** How far into the book the page on screen ends, 0..100 (the footer's percentage). */
    unsigned ProgressPercent() const { return progress_pct_; }
    /** A clean (flashing) refresh every `n` page turns; 0: never. */
    void SetCleanEvery(int n) { clean_every_ = n; }

    /** Note offset for a touch on a note reference of the page on screen, or SIZE_MAX. */
    size_t NoteAt(int x, int y) const;
    /** Show a note in a box over the lower part of the page. */
    void ShowNote(size_t offset);
    bool NoteOpen() const { return note_open_; }
    /** Close the note box (redraws the page). */
    void CloseNote();

    /**
     * A dictionary entry in the note box (closed the same way): `title` on
     * top (the word and the dictionary), `text` under it, and a "Lưu từ"
     * button when `can_save` (else "Đã lưu" if `saved`).
     */
    void ShowDefinition(const std::string& title, const std::string& text, bool can_save, bool saved);
    bool DefinitionOpen() const { return note_open_ && definition_open_; }
    /** The "Lưu từ" button of the open dictionary entry. */
    bool HitSaveWord(int x, int y) const;
    /** Plain text of [begin, end) of the book (no marks), one line. */
    std::string PlainText(size_t begin, size_t end) const;

    /** Bookmarks: a ribbon on marked pages, toggled by ToggleBookmark (may be nullptr). */
    void SetBookmarks(Bookmarks* bookmarks) { bookmarks_ = bookmarks; }
    /** Mark or unmark the page on screen; redraws the corner (or the menu). */
    void ToggleBookmark();
    /** The top right corner of the page, where the ribbon is (touch: toggle). */
    static bool HitBookmarkCorner(int x, int y);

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
    enum class SelectionAction { None, Lookup, Highlight, Note, Ai, Remove, Cancel };
    /** Button of the action bar under a touch; None for the page itself. */
    SelectionAction SelectionHit(int x, int y) const;
    /** Leave selection mode; redraws the page unless another screen follows. */
    void EndSelection(bool redraw = true);

private:
    bool AddPagesBefore(); // lay out backwards from the first known page start
    void DrawFooter(unsigned pct);
    void DrawMenu(unsigned pct);
    /** Start a new page at the paragraph holding `offset` (a jump), keeping the menu. */
    void Restart(size_t offset);
    size_t ParagraphStart(size_t offset) const;
    bool FindCover(int* w, int* h, uint32_t* offset) const;

    const TxtBook* book_ = nullptr;
    TextPage body_;
public:
    /** Book text's tone (Settings: darkness, contrast, smoothing); drawn with the next page. */
    void SetTone(int darkness, int contrast, bool smooth) { body_.SetTone(darkness, contrast, smooth); }
private:
    TextPage ui_;
    PageStyle style_;
    TextBox box_;
    bool menu_open_ = false;
    Bookmarks* bookmarks_ = nullptr;
    bool sync_enabled_ = false;
    size_t page_end_ = 0; // first byte after the page on screen
    std::vector<size_t> starts_; // byte offset of each page seen so far
    size_t index_ = 0;
    bool at_end_ = false;
    int turns_ = 0;
    unsigned progress_pct_ = 0;
    int clean_every_ = 8;
    size_t page_base_ = 0; // window base of the page on screen (note hits are relative to it)
    bool note_open_ = false;
    bool definition_open_ = false;
    bool save_button_ = false;
    const Highlights* highlights_ = nullptr;
    bool selecting_ = false;
    bool can_remove_ = false;
    size_t sel_begin_ = 0, sel_end_ = 0;
};
