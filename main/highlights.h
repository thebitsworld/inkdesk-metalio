#pragma once

// Highlights of one book: text ranges the reader marked, kept on the card
// in <cache dir>/<book key>.hl and exported as Markdown to
// <notes dir>/<title>.md after every change.
//
// Ranges are byte offsets into the book's normalised text (TxtBook). Each
// highlight also keeps its text: when a newer cache version moves the
// text, Load finds the quote again near its old place.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "txt_book.h"

#ifndef INKDESK_NOTES_DIR
#define INKDESK_NOTES_DIR "/sd/notes"
#endif

struct Highlight {
    size_t begin = 0, end = 0; // [begin, end) in the book's text
    int64_t created = 0;       // seconds since 1970 (0 or small when the clock was not set)
    std::string quote;         // the text, without style marks
    std::string note;          // the reader's note (may be empty)
    bool found = true;         // false: the quote is no longer at begin (not drawn)
};

class Highlights {
public:
    /** Load the highlights of `book` (opened from `path`); empty for the built-in sample. */
    void Load(const std::string& path, const TxtBook* book);
    void Clear();

    const std::vector<Highlight>& Items() const { return items_; }
    bool Enabled() const { return !file_.empty(); }

    /** Add [begin, end) (merged with highlights it overlaps); saves and exports. */
    bool Add(size_t begin, size_t end);
    /** Remove the highlights overlapping [begin, end); saves and exports. Returns how many. */
    int RemoveOverlapping(size_t begin, size_t end);
    /** True if a highlight overlaps [begin, end). */
    bool Overlaps(size_t begin, size_t end) const;
    /** The first highlight overlapping [begin, end), or nullptr. */
    const Highlight* Find(size_t begin, size_t end) const;
    /** Set the note of the highlight starting at `begin`; saves and exports. */
    bool SetNote(size_t begin, const std::string& note);

    /** Path of the Markdown export (written after every change). */
    const std::string& ExportPath() const { return export_path_; }

private:
    bool Save() const;
    bool Export() const;
    std::string QuoteOf(size_t begin, size_t end) const;

    const TxtBook* book_ = nullptr;
    std::string file_;
    std::string export_path_;
    std::vector<Highlight> items_; // sorted by begin, not overlapping
};

/** A file name from a book title: no path separators or characters FAT refuses. */
std::string SafeFileName(const std::string& title);

/** Book text without style, note and picture marks (newlines kept). With
 *  `raw_pos`, also the offset (from `p`) of every byte kept. */
std::string BookPlainText(const char* p, const char* end, std::vector<uint32_t>* raw_pos = nullptr);
