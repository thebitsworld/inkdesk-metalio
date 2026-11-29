#pragma once

// Bookmarks of one book: page starts the reader marked, kept on the card in
// <cache dir>/<book key>.bm, one per line: offset, time, the page's first
// words (to list them). A page "has" a bookmark when one lies in it.
// The first words also anchor it: when the text changes (a newer cache
// version, a TXT edited in place), Load finds them again near the old offset.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "epub_text.h"
#include "txt_book.h"

struct Bookmark {
    size_t offset = 0;
    int64_t created = 0;
    std::string snippet;
};

class Bookmarks {
public:
    /** Load the bookmarks of `book` (opened from `path`); none for the built-in sample. */
    void Load(const std::string& path, const TxtBook* book);
    bool Enabled() const { return !file_.empty(); }
    const std::vector<Bookmark>& Items() const { return items_; }

    /** True if a bookmark lies in [begin, end). */
    bool Has(size_t begin, size_t end) const;
    /** Remove the bookmarks in [begin, end), or add one at `begin` when there is none; saves. */
    void Toggle(size_t begin, size_t end);

    /** The bookmarks as rows for TocView: "12% · first words". */
    const std::vector<TocEntry>& Rows();

private:
    bool Save() const;

    const TxtBook* book_ = nullptr;
    std::string file_;
    std::vector<Bookmark> items_; // sorted by offset
    std::vector<TocEntry> rows_;
};
