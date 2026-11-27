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
    // Spine documents in order: book offset where each one's text starts and
    // its path in the archive (KOSync positions, epub_text.h EpubParagraphPath).
    std::vector<std::pair<size_t, std::string>> spine;
};

/**
 * Convert an .epub file, writing its text to `text_out`; false (with a log
 * line) on failure. With `image_out`, JPEG/PNG pictures (<img>, SVG <image>)
 * are decoded, scaled to kBookImageMaxW x kBookImageMaxH (text_page.h),
 * dithered and appended to it, each as a picture paragraph in the text.
 */
bool EpubToText(const std::string& path, FILE* text_out, EpubText& out, FILE* image_out = nullptr);

/**
 * The cover picture's file bytes (JPEG/PNG) of an .epub without converting
 * it: the image the package names (EPUB 3 "cover-image", EPUB 2 meta), else
 * a manifest image called "cover", else the first picture of the first spine
 * document. False if none (library thumbnails).
 */
bool EpubCoverData(const std::string& path, std::string* data);

/** True for a short paragraph that reads like a chapter title ("Chương 12: ..."). */
bool LooksLikeChapterTitle(const std::string& paragraph);

// KOReader positions (KOSync). KOReader names a place in an EPUB with an
// XPointer: "/body/DocFragment[N]/body/div[2]/p[7]/text().12", the N-th
// spine document and the element path in it. The functions below walk a
// spine document's XHTML with the same paragraph rules as the conversion,
// so paragraph n of the converted chapter maps to an element and back.

/** Element path from <body> ("/body/div[1]/p[3]") of paragraph `para` (0-based) of spine document `entry`; empty if none. */
std::string EpubParagraphPath(const std::string& epub_path, const std::string& entry, int para);
/** Paragraph (0-based) of spine document `entry` that a path ("/body/div/p[3]/text().5") points into; -1 if not found. */
int EpubParagraphAt(const std::string& epub_path, const std::string& entry, const std::string& path);
