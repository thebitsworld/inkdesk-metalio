#pragma once

// First reading-page spike: lays out UTF-8 text with a CrossInk EpdFont
// (2-bit antialiased glyphs, kerning, ligatures) into the Metalio's 4-bit
// framebuffer, in logical portrait coordinates.

#include <cstddef>
#include <cstdint>
#include <string>

#include "EpdFontData.h"

class FontDecompressor;

struct TextBox {
    int x, y, w, h;
};

struct PageStyle {
    int line_gap = 8;          // extra pixels between lines
    int paragraph_gap = 10;    // extra pixels after a paragraph
    int first_line_indent = 32;
    bool justify = true;
};

class TextPage {
public:
    explicit TextPage(const EpdFontData* font);
    ~TextPage();

    /**
     * Lay out text starting at byte offset `start` into `box` and draw it.
     * Returns the byte offset of the first character that did not fit
     * (== text.size() at the end of the text).
     */
    size_t DrawPage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style);

    /** Same layout as DrawPage without drawing: returns where the next page starts. */
    size_t MeasurePage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style);

    /** Width in pixels of a UTF-8 string on one line. */
    int MeasureLine(const char* utf8) const;

    /** Draw one line of text at a baseline; returns its width in pixels. */
    int DrawLine(const char* utf8, int x, int baseline);

    int LineHeight() const;
    int Ascender() const;

private:
    struct Word;
    size_t Layout(const std::string& text, size_t start, const TextBox& box, const PageStyle& style, bool draw);
    int MeasureWord(const char* begin, const char* end) const;
    int DrawWord(const char* begin, const char* end, int x, int baseline);
    int DrawGlyph(const EpdGlyph* glyph, int x, int baseline);
    int SpaceWidth() const;

    const EpdFontData* font_;
    FontDecompressor* decompressor_;
};
