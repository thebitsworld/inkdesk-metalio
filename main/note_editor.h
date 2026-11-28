#pragma once

// Note editor: the highlight's quote, the note text and an on-screen
// keyboard (letters with Telex, a second layer of digits and punctuation).
// Each key redraws only the text box with a fast black/white update; the
// page behind gets a clean refresh when the editor closes.
//
// Header: "‹ Huỷ" (left) discards, "Lưu" (right) keeps the text.
// A bar above the keyboard offers three words for the word being typed
// (suggest.h); touching one replaces the word and adds a space.
// Touching the text puts the cursor at the nearest letter: typing and
// backspace act there (Telex composes the text before the cursor, the text
// after it is kept as it is).

#include <cstdint>
#include <string>

#include "telex.h"
#include "text_page.h"

class NoteEditor {
public:
    NoteEditor();

    /**
     * `quote` is shown in quotes under the header; with `hint` true it is a
     * plain line instead (the search box). `title` and `save` label the header.
     */
    void Open(const std::string& quote, const std::string& note, const char* title = "Ghi chú",
              const char* save = "Lưu ›", bool hint = false, bool plain = false);
    /** Draw everything with a full refresh. */
    void Show();

    enum class Result { None, Save, Cancel };
    /** A touch at a logical point: a key, Lưu or Huỷ; the screen is updated at once. */
    Result Touch(int x, int y);
    /**
     * Apply a touch without drawing: several keys typed while the panel was
     * busy go in with one screen update (Flush) after them.
     */
    Result ApplyTouch(int x, int y);
    /** Draw and refresh what the applied touches changed. */
    void Flush();

    std::string Text() const { return telex_.Text() + after_; }

    /** Centre of the key typing `code` on the current layer (host tests); false if absent. */
    bool KeyCenter(uint32_t code, int* x, int* y) const;
    /** Centre of the key to the next layer: letters -> "?123" -> "=\<" -> letters. */
    void NextLayerKeyCenter(int* x, int* y) const;
    /** A touch point on suggestion `slot` (0..2) and its word, "" if empty (host tests). */
    std::string SuggestionAt(int slot, int* x, int* y) const;

private:
    struct Key {
        int x, y, w, h;
        const char* label;
        uint32_t code; // character typed, or one of the kKey* actions
    };
    int Keys(Key* out) const; // the keys of the current layer
    // Redraw the text box; *changed_top/bottom: rows that may differ from before.
    void DrawText(int* changed_top = nullptr, int* changed_bottom = nullptr);
    void DrawKeyboard();
    // Suggestions for the word being typed; true if they changed.
    bool UpdateSuggestions();
    void DrawBar();
    void Refresh(int y, int h, bool fast);
    // A touch in the text box: the cursor to the nearest letter boundary.
    void PlaceCursor(int x, int y);

    TextPage ui_;
    TelexComposer telex_;     // the text before the cursor
    std::string after_;       // the text after the cursor
    std::string shown_;       // the text as last drawn, with the cursor mark
    std::string quote_;
    const char* title_ = "Ghi chú";
    const char* save_ = "Lưu ›";
    bool hint_ = false;
    bool shift_ = false; // next letter in capitals
    bool caps_ = false;  // every letter in capitals (shift touched twice)
    int layer_ = 0;      // 0 letters, 1 "?123" (digits, common symbols), 2 "=\<" (more symbols)
    int fast_updates_ = 0; // since the last gray update of the text box
    size_t shown_start_ = 0;          // first byte of the text shown in the box
    int cursor_top_ = 0, cursor_bottom_ = 0; // rows of the cursor's line as last drawn
    int pending_keys_ = 0;        // applied since the last Flush
    bool keyboard_dirty_ = false; // the keyboard's layer or capital key changed
    static constexpr int kSuggestions = 3;
    std::string suggestions_[kSuggestions]; // as shown in the bar above the keyboard
    int suggestion_count_ = 0;
};
