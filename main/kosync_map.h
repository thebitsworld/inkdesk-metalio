#pragma once

// Reading positions as KOReader knows them, for KOSync:
// - the document id: KOReader's "partial MD5" of the book file (1 KB at
//   offsets 0, 1 K, 4 K, 16 K, ... 1 G), so the same file on a phone,
//   a Kobo or this reader has the same id;
// - the place: an XPointer ("/body/DocFragment[N]/body/div[2]/p[7]") to the
//   paragraph's element in the N-th spine document. EPUB only; TXT books
//   and caches without a spine table sync by percentage alone.

#include <cstddef>
#include <string>

class TxtBook;

/** KOReader's partial MD5 of a file; empty if it cannot be read. */
std::string KoDocumentId(const std::string& path);

/** XPointer of the paragraph holding text offset `pos`; empty when the book has no spine table. */
std::string KoXPointer(const TxtBook& book, size_t pos);

/**
 * Text offset for a KOReader position: the paragraph its XPointer names,
 * else the start of its spine document, else `percentage` (0..1) of the
 * book. `exact` (optional) tells whether the XPointer was resolved.
 */
size_t KoOffsetOf(const TxtBook& book, const std::string& xpointer, double percentage, bool* exact = nullptr);
