#pragma once

// Lays out UTF-8 text with CrossInk EpdFonts (2-bit antialiased glyphs,
// kerning, ligatures) into the Metalio's 4-bit framebuffer, in logical
// portrait coordinates. Paragraphs are separated by '\n'; a paragraph that
// starts with kHeadingMark is a heading: heading font, centred, not justified.
// Inside a paragraph, style marks (U+E001..U+E004) switch between regular,
// italic, bold and bold italic; every paragraph starts regular.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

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

/**
 * U+E006 right before a note reference (a footnote link such as "[1]"): the
 * reference is underlined and its place recorded (TextPage::NoteHits) so a
 * touch can open the note. Zero width, like the style marks.
 */
inline constexpr char kNoteMark[] = "\xEE\x80\x86";

inline bool NoteMarkAt(const char* p, const char* end) {
    return end - p >= 3 && static_cast<uint8_t>(p[0]) == 0xEE && static_cast<uint8_t>(p[1]) == 0x80 &&
           static_cast<uint8_t>(p[2]) == 0x86;
}

/** The text without style and note marks (labels, titles). */
std::string StripStyleMarks(const std::string& s);

class TextPage;
/** `s` cut to fit `max_w` pixels on one line of `font`, with "…" when cut. */
std::string EllipsizeLine(const TextPage& font, std::string s, int max_w);

/**
 * A paragraph "U+E005 <w>x<h>@<offset>" is a picture: w x h pixels, packed
 * 4-bit gray (image_gray.h PackGray4) at `offset` in the book's image file.
 * Pictures are scaled at conversion time to fit the reader's text box. A
 * trailing '!' gives the picture a page of its own, centred (covers).
 */
inline constexpr char kImageMark[] = "\xEE\x80\x85";
inline constexpr int kBookImageMaxW = 604;  // reader_view.cc kPageBox.w
inline constexpr int kBookImageMaxH = 1078; // reader_view.cc kPageBox.h

/** Parse a picture paragraph starting at p; false if it is not one. */
bool ParseImageMark(const char* p, const char* end, int* w, int* h, uint32_t* offset, bool* own_page = nullptr);

struct TextBox {
    int x, y, w, h;
};

struct PageStyle {
    int line_gap = 8;          // extra pixels between lines
    int paragraph_gap = 10;    // extra pixels after a paragraph
    int first_line_indent = 32;
    bool justify = true;
    int word_spacing = 100; // space width in percent of the font's
    int letter_spacing = 0; // extra pixels after each letter
};

class TextPage {
public:
    /** `heading` is used for marked paragraphs; nullptr uses `font`. */
    explicit TextPage(const EpdFontData* font, const EpdFontData* heading = nullptr);
    ~TextPage();

    /** A w x h picture of the book's image file (kImageMark offset) drawn dw x dh at x, y. */
    void DrawImage(int x, int y, int w, int h, int dw, int dh, uint32_t offset);

    /** Change the body and heading fonts (call SetStyleFonts after it). */
    void SetFonts(const EpdFontData* font, const EpdFontData* heading);
    /** Fonts for the style marks; without this call styled text uses the body font. */
    void SetStyleFonts(const EpdFontData* italic, const EpdFontData* bold, const EpdFontData* bold_italic);

    /** Reads `bytes` of packed picture data at `offset` of the book's image file. */
    using ImageReader = std::function<bool(uint32_t offset, size_t bytes, uint8_t* out)>;
    /** Without a reader pictures keep their space but are drawn as a frame. */
    void SetImageReader(ImageReader reader) { image_reader_ = std::move(reader); }

    /** Hyphenate English words at line ends (justified body text only). */
    void SetHyphenate(bool on) { hyphenate_ = on; }

    /** A note reference drawn by the last DrawPage: its box and text offset (of the mark). */
    struct NoteHit {
        int x, y, w, h;
        size_t offset;
    };
    const std::vector<NoteHit>& NoteHits() const { return note_hits_; }

    /** A word drawn by the last DrawPage: its box and text range [begin, end). */
    struct WordHit {
        int x, y, w, h;
        size_t begin, end;
    };
    const std::vector<WordHit>& WordHits() const { return word_hits_; }

    /**
     * Text ranges [begin, end) (offsets into the text of the next DrawPage)
     * drawn on a gray background: highlights and the selection. A later
     * range wins where they overlap. Kept until changed.
     */
    struct Mark {
        size_t begin, end;
        uint8_t gray; // 0 black .. 15 white
    };
    void SetMarks(std::vector<Mark> marks) { marks_ = std::move(marks); }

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

    /**
     * How dark the glyphs' edges and strokes are drawn (Tenor Reader's "Độ đậm",
     * "Tương phản chữ", "Làm mịn chữ"): darkness and contrast -5..+5, 0 as
     * the fonts were made; without smoothing a pixel is black or nothing.
     */
    void SetTone(int darkness, int contrast, bool smooth);

    /** Colours of the text (gray 0 black .. 15 white): white on black for buttons, gray for notes. */
    void SetInk(uint8_t ink, uint8_t paper = 15) {
        ink_ = ink;
        paper_ = paper;
    }

private:
    struct Word;
    size_t Layout(const std::string& text, size_t start, const TextBox& box, const PageStyle& style, bool draw);
    // `*style` is the style at `begin`; it is updated by the marks inside the word.
    int MeasureWord(const char* begin, const char* end, int* style) const;
    int DrawWord(const char* begin, const char* end, int x, int baseline, int style);
    int DrawGlyph(const EpdGlyph* glyph, int x, int baseline);
    // The longest hyphenated start of [begin, end) that fits `room`; false if none.
    bool Hyphenate(const char* begin, const char* end, int style, int room, Word* out) const;
    // Draw a laid-out word (and its hyphen); records note references and the word's box.
    void DrawLaidOutWord(const Word& w, int x, int baseline, const char* text_base);
    int32_t letter_spacing_fp_ = 0; // PageStyle::letter_spacing of the page being laid out (fp4)
    // Gray of the last mark covering [begin, end), or -1.
    int MarkGray(size_t begin, size_t end) const;
    // Draw a line's words at `xs`, with mark backgrounds first.
    void DrawLineWords(const std::vector<Word>& line, const std::vector<int>& xs, int baseline, const char* text_base);
    int SpaceWidth() const;
    const EpdFontData* FontFor(int style) const { return heading_para_ ? heading_ : styles_[style]; }

    const EpdFontData* font_;
    const EpdFontData* heading_;
    const EpdFontData* styles_[4];
    mutable const EpdFontData* cur_; // font of the text being laid out
    bool heading_para_ = false;      // laying out a heading: style marks are ignored
    FontDecompressor* decompressor_;
    ImageReader image_reader_;
    bool hyphenate_ = false;
    std::vector<NoteHit> note_hits_;
    std::vector<WordHit> word_hits_;
    std::vector<Mark> marks_;
    int ink_ = 0, paper_ = 15;
    uint8_t dark_[4] = {0, 5, 10, 15}; // how dark each 2-bit coverage is drawn, 0..15 (SetTone)
    int embolden_ = 0;                 // px added to each stroke to the right (SetTone: darkness +3..+5)
};
