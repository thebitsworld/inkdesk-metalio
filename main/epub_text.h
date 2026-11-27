#pragma once

// EPUB to plain text for the reflowing reader: reads the ZIP container, the
// OPF spine and each XHTML chapter, and keeps paragraphs, headings and line
// breaks. Images, SVG, styles and table layout are dropped.
//
// Output is UTF-8 with '\n' between paragraphs; each chapter starts on a new
// paragraph, separated by a blank line.

#include <string>

struct EpubText {
    std::string title;
    std::string text;
    int chapters = 0;
};

/** Convert an .epub file; false (with a log line) if it cannot be read. */
bool EpubToText(const std::string& path, EpubText& out);
