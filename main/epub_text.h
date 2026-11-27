#pragma once

// EPUB to plain text for the reflowing reader: reads the ZIP container, the
// OPF spine and each XHTML chapter, and keeps paragraphs, headings and line
// breaks. Images, SVG, styles and table layout are dropped.
//
// Output is UTF-8, NFC-composed, with '\n' between paragraphs; headings
// (h1-h4) start with kHeadingMark (text_page.h); chapters are separated by a
// blank line. The table of contents comes from the EPUB 3 nav document or
// the EPUB 2 NCX, falling back to the headings; its offsets are byte
// offsets into `text`.

#include <cstddef>
#include <string>
#include <vector>

struct TocEntry {
    size_t offset = 0; // byte offset in the text
    int depth = 0;     // 0 = top level
    std::string label;
};

struct EpubText {
    std::string title;
    std::string text;
    std::vector<TocEntry> toc;
    int chapters = 0;
};

/** Convert an .epub file; false (with a log line) if it cannot be read. */
bool EpubToText(const std::string& path, EpubText& out);
