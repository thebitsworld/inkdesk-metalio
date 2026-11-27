#pragma once

// EPUB to plain text for the reflowing reader: reads the ZIP container, the
// OPF spine and each XHTML chapter, and keeps paragraphs, headings and line
// breaks. Images, SVG, styles and table layout are dropped.
//
// The text is written to a file chapter by chapter, so a book of any size
// needs only about one chapter of memory. It is UTF-8, NFC-composed, with
// '\n' between paragraphs; headings (h1-h4) start with kHeadingMark
// (text_page.h); chapters are separated by a blank line.
//
// The table of contents comes from the EPUB 3 nav document or the EPUB 2
// NCX. When those give fewer than two usable entries it falls back to the
// headings, then to short paragraphs that look like chapter titles
// ("Chương 12: ...", "Chapter 3"). Offsets are byte offsets into the text.

#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

struct TocEntry {
    size_t offset = 0; // byte offset in the text
    int depth = 0;     // 0 = top level
    std::string label;
};

struct EpubText {
    std::string title;
    size_t text_size = 0; // bytes written to the text file
    std::vector<TocEntry> toc;
    int chapters = 0;
    int images = 0;         // pictures written to the image file
    size_t image_bytes = 0; // bytes written to the image file
    bool hyphenate = false; // English text (dc:language "en" and nearly all ASCII)
    std::string cover;      // picture mark of the cover named in the package (kImageMark...), or empty
    // Note references: offset of the kNoteMark in the text -> offset of the note.
    std::vector<std::pair<size_t, size_t>> notes;
};

/**
 * Convert an .epub file, writing its text to `text_out`; false (with a log
 * line) on failure. With `image_out`, JPEG/PNG pictures (<img>, SVG <image>)
 * are decoded, scaled to kBookImageMaxW x kBookImageMaxH (text_page.h),
 * dithered and appended to it, each as a picture paragraph in the text.
 */
bool EpubToText(const std::string& path, FILE* text_out, EpubText& out, FILE* image_out = nullptr);

/** True for a short paragraph that reads like a chapter title ("Chương 12: ..."). */
bool LooksLikeChapterTitle(const std::string& paragraph);
