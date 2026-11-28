#pragma once

// A book from the SD card, normalised for the page layout: UTF-8 (UTF-16
// with BOM is converted), NFC-composed, LF line ends. EPUB files are
// converted to text (epub_text.h).
//
// The normalised text is written once to a cache file in /sd/.inkdesk and
// read from there through a window of a few hundred KB around the page on
// screen, so books of any size fit in memory. Offsets (reading position,
// table of contents) are byte offsets into that text. Reading position is
// kept in NVS per file path.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "epub_text.h"

class TxtBook {
public:
    /** Bytes of text kept in memory at a time. */
    static constexpr size_t kWindowBytes = 512 * 1024;

    /**
     * Load a file; false (with a log line) if it is missing, empty or
     * unreadable. `on_convert` runs (with the file's title) before a book
     * that is not cached yet is converted, which can take tens of seconds.
     */
    bool Open(const std::string& path, const std::function<void(const std::string&)>& on_convert = {});

    /** Use embedded text instead of a file (no position saving). */
    void OpenText(std::string text, std::string title);

    /** Total bytes of text. */
    size_t Size() const { return size_; }
    /**
     * Text covering [from, to) (clamped to the book), reading from the card
     * if needed. `*base` receives the book offset of the returned string's
     * first byte. The window starts and ends on paragraph boundaries (or at
     * the ends of the book). If the card cannot be read the window is
     * empty and does not cover the range: callers check.
     */
    const std::string& Window(size_t from, size_t to, size_t* base) const;

    const std::string& Title() const { return title_; }
    const std::string& Path() const { return path_; }
    /** Table of contents (EPUB only; empty for TXT). */
    const std::vector<TocEntry>& Toc() const { return toc_; }

    size_t LoadPosition() const;
    void SavePosition(size_t offset) const;

    /** Packed picture data from the book's image file (see text_page.h kImageMark). */
    bool ReadImage(uint32_t offset, size_t bytes, uint8_t* out) const;

    /** English text: hyphenate at line ends. */
    bool Hyphenate() const { return hyphenate_; }
    /** Picture mark (kImageMark...) of the cover named in the EPUB package, or empty. */
    const std::string& CoverMark() const { return cover_; }
    /** Offset of the note a reference mark at `ref` points to, or SIZE_MAX. */
    size_t NoteTarget(size_t ref) const;

    /** EPUB spine documents: text offset where each starts, archive path (empty for TXT or old caches). */
    const std::vector<std::pair<size_t, std::string>>& Spine() const { return spine_; }
    /** Paragraph breaks ('\n') in [from, to), read from the cache file. */
    size_t CountBreaks(size_t from, size_t to) const;
    /** Offset after the `n`-th paragraph break from `from` (the end of the book if fewer). */
    size_t AfterBreaks(size_t from, size_t n) const;

private:
    void Release();
    bool LoadWindow(size_t from, size_t to) const;

    std::string path_;
    std::string title_;
    std::string text_path_; // cache file; empty for embedded text
    std::string image_path_; // pictures of an EPUB; empty when it has none
    bool hyphenate_ = false;
    std::string cover_;
    std::vector<std::pair<size_t, size_t>> notes_; // reference mark offset -> note offset, sorted
    std::vector<std::pair<size_t, std::string>> spine_;
    size_t size_ = 0;
    std::vector<TocEntry> toc_;
    mutable std::string window_;
    mutable size_t window_base_ = 0;
};

/** 8 hex digits naming a book's files in the cache folder (FNV-1a of its path). */
std::string BookKey(const std::string& path);
/** Folder of the books' caches and other per-book files. */
const char* BookCacheDir();

/** True for "*.epub" (any case); TxtBook::Open converts those to text. */
bool IsEpubPath(const std::string& path);

/**
 * How far a book has been read, in per mille, saved with its position: -1
 * never opened, 1 opened, 1000 finished (or marked as read). Read without
 * opening the book (the library).
 */
int BookProgress(const std::string& path);
/** Mark as read (1000), or forget the progress and the position (-1). */
void SetBookProgress(const std::string& path, int permille);
/** Delete the book's converted text, index and pictures (made again when it opens); returns the files removed. */
int ClearBookCache(const std::string& path);
/** The chapter where the last book was left (the "Đọc tiếp" card). */
void SaveLastChapter(const std::string& chapter);
std::string LoadLastChapter();

/** Remember / recall the last opened book (empty when none). */
void SaveLastBookPath(const std::string& path);
std::string LoadLastBookPath();
