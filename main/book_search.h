#pragma once

// Search in the open book (DuoReader): case and Vietnamese marks are
// ignored on both sides ("nguoi" finds "người", "Viet" finds "việt").
// The text is read window by window (TxtBook), folded and searched.

#include <cstddef>
#include <string>
#include <vector>

#include "epub_text.h"
#include "txt_book.h"

/** Lower case, no marks (đ -> d), style and picture marks dropped; spaces for newlines. */
std::string FoldForSearch(const std::string& text, std::vector<uint32_t>* raw_pos = nullptr);

/**
 * Places of `query` in `book`, in book order, at most `max`. Each row is
 * the offset of the match and "12% · …words around it…" (for TocView).
 */
std::vector<TocEntry> SearchBook(const TxtBook& book, const std::string& query, int max = 200);
