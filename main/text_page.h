#pragma once

// Lays out UTF-8 text with CrossInk EpdFonts (2-bit antialiased glyphs,
// kerning, ligatures) into the Metalio's 4-bit framebuffer, in logical
// portrait coordinates. Paragraphs are separated by '\n'; a paragraph that
// starts with kHeadingMark is a heading: heading font, centred, not justified.
// Inside a paragraph, style marks (U+E001..U+E004) switch between regular,
// italic, bold and bold italic; every paragraph starts regular.

#include <cstddef>
#include <cstdint>
#include <string>

#include "EpdFontData.h"

class FontDecompressor;

/** U+E000 (private use) at the start of a paragraph marks a heading. */
inline constexpr char kHeadingMark[] = "\xEE\x80\x80";

/** Text styles selected by the marks U+E001 + style. */
enum TextStyle : int { kStyleRegular = 0, kStyleItalic = 1, kStyleBold = 2, kStyleBoldItalic = 3 };

/** The style a mark at p selects, or -1 if there is no style mark at p. */
inline int StyleMarkAt(const char* p, const char* end) {
    return end - p >= 3 && static_cast<uint8_t>(p[0]) == 0xEE && static_cast<uint8_t>(p[1]) == 0x80 &&
                   static_cast<uint8_t>(p[2]) >= 0x81 && static_cast<uint8_t>(p[2]) <= 0x84
               ? static_cast<uint8_t>(p[2]) - 0x81
               : -1;
}

inline void AppendStyleMark(std::string& s, int style) {
    s += '\xEE';
    s += '\x80';
    s += static_cast<char>(0x81 + style);
}

/** The text without style marks (labels, titles). */
std::string StripStyleMarks(const std::string& s);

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
    /** `heading` is used for marked paragraphs; nullptr uses `font`. */
    explicit TextPage(const EpdFontData* font, const EpdFontData* heading = nullptr);
    ~TextPage();

    /** Fonts for the style marks; without this call styled text uses the body font. */
    void SetStyleFonts(const EpdFontData* italic, const EpdFontData* bold, const EpdFontData* bold_italic);

    /**
     * Lay out text starting at byte offset `start` into `box` and draw it.
     * Returns the byte offset of the first character that did not fit
     * (== text.size() at the end of the text).
     */
    size_t DrawPage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style);

    /** Same layout as DrawPage without drawing: returns where the next page starts. */
    size_t MeasurePage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style);

    /** Width in pixels of a UTF-8 string on one line (body font). */
    int MeasureLine(const char* utf8) const;

    /** Draw one line of text at a baseline (body font); returns its width in pixels. */
    int DrawLine(const char* utf8, int x, int baseline);

    int LineHeight() const;
    int Ascender() const;

private:
    struct Word;
    size_t Layout(const std::string& text, size_t start, const TextBox& box, const PageStyle& style, bool draw);
    // `*style` is the style at `begin`; it is updated by the marks inside the word.
    int MeasureWord(const char* begin, const char* end, int* style) const;
    int DrawWord(const char* begin, const char* end, int x, int baseline, int style);
    int DrawGlyph(const EpdGlyph* glyph, int x, int baseline);
    int SpaceWidth() const;
    const EpdFontData* FontFor(int style) const { return heading_para_ ? heading_ : styles_[style]; }

    const EpdFontData* font_;
    const EpdFontData* heading_;
    const EpdFontData* styles_[4];
    mutable const EpdFontData* cur_; // font of the text being laid out
    bool heading_para_ = false;      // laying out a heading: style marks are ignored
    FontDecompressor* decompressor_;
};
