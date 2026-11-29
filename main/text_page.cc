#include "text_page.h"

#include "EpdFont.h"
#include "FontDecompressor.h"
#include "Utf8.h"
#include "hyphenator.h"
#include "metalio_bsp.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstring>
#include <vector>

#include <esp_heap_caps.h>

namespace {

// 2-bit coverage (0 white .. 3 black) to the panel's 16 levels (15 white .. 0 black).
constexpr uint8_t kCoverageToGray[4] = {15, 10, 5, 0};
constexpr size_t kMarkLen = sizeof(kHeadingMark) - 1;
static_assert(kMarkLen == 3, "U+E000 is three UTF-8 bytes");

uint32_t NextCp(const char*& p) {
    return utf8NextCodepoint(reinterpret_cast<const unsigned char**>(&p));
}

bool StartsWithMark(const char* p, const char* end) {
    return static_cast<size_t>(end - p) >= kMarkLen && memcmp(p, kHeadingMark, kMarkLen) == 0;
}

// Style in effect at `at` inside the paragraph starting at `para`.
int StyleAt(const char* para, const char* at) {
    int style = kStyleRegular;
    for (const char* p = para; p + 2 < at; ++p) {
        const int s = StyleMarkAt(p, at);
        if (s >= 0) {
            style = s;
            p += 2;
        }
    }
    return style;
}

} // namespace

std::string StripStyleMarks(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    const char* end = s.data() + s.size();
    for (const char* p = s.data(); p < end;) {
        if (StyleMarkAt(p, end) >= 0 || NoteMarkAt(p, end)) {
            p += 3;
        } else {
            out += *p++;
        }
    }
    return out;
}

std::string EllipsizeLine(const TextPage& font, std::string s, int max_w) {
    if (font.MeasureLine(s.c_str()) <= max_w) return s;
    // The longest start (cut before a character) that fits with "…": a binary
    // search, since measuring one character shorter each time is quadratic
    // on long strings (a highlight's quote).
    auto fits = [&](size_t n) { return font.MeasureLine((s.substr(0, n) + "…").c_str()) <= max_w; };
    auto lead = [&](size_t n) { return n >= s.size() || (static_cast<uint8_t>(s[n]) & 0xC0) != 0x80; };
    size_t lo = 0, hi = s.size(); // [0, lo) fits (or lo is 0), [0, hi) does not
    while (true) {
        size_t mid = lo + (hi - lo) / 2;
        while (mid > lo && !lead(mid)) --mid;
        if (mid == lo) { // no character start below the middle: try the next one up
            mid = lo + 1;
            while (mid < hi && !lead(mid)) ++mid;
            if (mid >= hi) break;
        }
        if (fits(mid)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    if (lo == 0 && !fits(0)) return {};
    return s.substr(0, lo) + "…";
}

bool ParseImageMark(const char* p, const char* end, int* w, int* h, uint32_t* offset, bool* own_page) {
    if (end - p < 8 || memcmp(p, kImageMark, 3) != 0) return false;
    p += 3;
    auto number = [&](uint32_t* v) {
        const char* start = p;
        *v = 0;
        while (p < end && *p >= '0' && *p <= '9' && p - start < 10) *v = *v * 10 + static_cast<uint32_t>(*p++ - '0');
        return p > start;
    };
    uint32_t pw, ph;
    if (!number(&pw) || p >= end || *p++ != 'x' || !number(&ph) || p >= end || *p++ != '@' || !number(offset)) {
        return false;
    }
    // The conversion scales every picture into this box: a larger mark is not
    // one of ours (U+E005 typed in a TXT or an EPUB's text) and its size
    // would be allocated as is (the sleep screen's thumbnail).
    if (pw == 0 || ph == 0 || pw > static_cast<uint32_t>(kBookImageMaxW) || ph > static_cast<uint32_t>(kBookImageMaxH)) {
        return false;
    }
    *w = static_cast<int>(pw);
    *h = static_cast<int>(ph);
    if (own_page) *own_page = p < end && *p == '!';
    return true;
}

struct TextPage::Word {
    const char* begin;
    const char* end;
    int width;   // including the hyphen
    int style;   // style at `begin`
    bool hyphen; // the word continues on the next line: draw '-' after it
};

TextPage::TextPage(const EpdFontData* font, const EpdFontData* heading)
    : font_(font), heading_(heading ? heading : font), styles_{font, font, font, font}, cur_(font),
      decompressor_(new FontDecompressor()) {
    decompressor_->init();
}

TextPage::~TextPage() {
    decompressor_->deinit();
    delete decompressor_;
}

void TextPage::SetFonts(const EpdFontData* font, const EpdFontData* heading) {
    font_ = font;
    heading_ = heading ? heading : font;
    for (const EpdFontData*& s : styles_) s = font;
    cur_ = font;
    decompressor_->clearCache(); // glyph pages of the old fonts
}

void TextPage::SetStyleFonts(const EpdFontData* italic, const EpdFontData* bold, const EpdFontData* bold_italic) {
    styles_[kStyleItalic] = italic ? italic : font_;
    styles_[kStyleBold] = bold ? bold : font_;
    styles_[kStyleBoldItalic] = bold_italic ? bold_italic : styles_[kStyleBold];
}

int TextPage::LineHeight() const {
    return font_->advanceY;
}

int TextPage::Ascender() const {
    return font_->ascender;
}

int TextPage::SpaceWidth() const {
    EpdFont font(cur_);
    const EpdGlyph* space = font.findGlyph(' ');
    if (space && space->advanceX > 0) return fp4::toPixel(space->advanceX);
    const EpdGlyph* em = font.findGlyph('M');
    return fp4::toPixel(syntheticGlyph::spaceAdvanceX(' ', em ? em->advanceX : 0, 0));
}

int TextPage::MeasureWord(const char* begin, const char* end, int* style) const {
    cur_ = FontFor(*style);
    EpdFont font(cur_);
    int32_t pen = 0;
    uint32_t prev = 0;
    const char* p = begin;
    while (p < end && *p) {
        const int s = StyleMarkAt(p, end);
        if (s >= 0) { // switch fonts; no kerning across the change
            p += 3;
            *style = s;
            cur_ = FontFor(s);
            font = EpdFont(cur_);
            prev = 0;
            continue;
        }
        if (NoteMarkAt(p, end)) {
            p += 3;
            continue;
        }
        uint32_t cp = NextCp(p);
        if (p < end) cp = font.applyLigatures(cp, p);
        if (utf8IsCombiningMark(cp)) continue; // placed over the previous glyph, no advance
        if (prev) pen += font.getKerning(prev, cp);
        if (const EpdGlyph* g = font.getGlyph(cp)) pen += g->advanceX + letter_spacing_fp_;
        prev = cp;
    }
    return fp4::toPixel(pen);
}

void TextPage::SetTone(int darkness, int contrast, bool smooth) {
    darkness = std::clamp(darkness, -5, 5);
    contrast = std::clamp(contrast, -5, 5);
    dark_[0] = 0;
    for (int v = 1; v <= 3; ++v) {
        float d = (15 - kCoverageToGray[v]) / 15.0f; // the fonts' own: 1/3, 2/3, 1
        if (v < 3) {
            // Contrast steepens (or flattens) the edges around half ink; darkness moves them.
            d = 0.5f + (d - 0.5f) * (1.0f + 0.2f * contrast);
            d += 0.07f * darkness;
        } else if (darkness < 0) {
            d += 0.06f * darkness; // lighter strokes at the light end
        }
        d = std::clamp(d, 0.0f, 1.0f);
        if (!smooth) d = d >= 0.5f ? 1.0f : 0.0f;
        dark_[v] = static_cast<uint8_t>(std::lround(d * 15));
    }
    // The edge grays alone change little at this resolution: from +3 the
    // strokes also get a pixel wider (each pixel takes the darker of itself
    // and its left neighbour), a faux bold that keeps the spacing.
    embolden_ = darkness >= 3 ? 1 : 0;
}

int TextPage::DrawGlyph(const EpdGlyph* g, int x, int baseline) {
    if (g == nullptr || g->width == 0 || g->height == 0) return 0;
    const uint8_t* bitmap = decompressor_->getBitmap(cur_, g, static_cast<uint32_t>(g - cur_->glyph));
    if (bitmap == nullptr) return 0;
    const int left = x + g->left;
    const int top = baseline - g->top;
    auto coverage = [&](int sx, int sy) {
        if (sx < 0 || sx >= g->width) return 0;
        const int pos = sy * g->width + sx;
        if (cur_->is2Bit) return (bitmap[pos >> 2] >> ((3 - (pos & 3)) * 2)) & 0x3;
        return ((bitmap[pos >> 3] >> (7 - (pos & 7))) & 1) ? 3 : 0;
    };
    const int width = g->width + embolden_;
    for (int sy = 0; sy < g->height; ++sy) {
        for (int sx = 0; sx < width; ++sx) {
            int v = coverage(sx, sy);
            for (int e = 1; e <= embolden_; ++e) v = std::max(v, coverage(sx - e, sy));
            if (v) {
                // Coverage between the paper and the ink (black on white by default).
                const int dark = dark_[v]; // 0..15 (SetTone)
                if (dark == 0) continue;
                metalio_panel_pixel(left + sx, top + sy, static_cast<uint8_t>(paper_ + (ink_ - paper_) * dark / 15));
            }
        }
    }
    return g->width;
}

void TextPage::DrawImage(int x, int y, int w, int h, int dw, int dh, uint32_t offset) {
    const size_t stride = static_cast<size_t>((w + 1) / 2);
    const size_t bytes = stride * static_cast<size_t>(h);
    uint8_t* data = nullptr;
    if (image_reader_) {
        data = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (data && !image_reader_(offset, bytes, data)) {
            heap_caps_free(data);
            data = nullptr;
        }
    }
    if (data == nullptr) { // unreadable: keep the place with a light frame
        metalio_panel_fill_rect(x, y, dw, 1, 10);
        metalio_panel_fill_rect(x, y + dh - 1, dw, 1, 10);
        metalio_panel_fill_rect(x, y, 1, dh, 10);
        metalio_panel_fill_rect(x + dw - 1, y, 1, dh, 10);
        return;
    }
    // dw x dh on the page from w x h stored (nearest pixel when smaller).
    for (int row = 0; row < dh; ++row) {
        const uint8_t* src = data + stride * (dh == h ? row : row * h / dh);
        for (int col = 0; col < dw; ++col) {
            const int sc = dw == w ? col : col * w / dw;
            const uint8_t level = (sc & 1) ? (src[sc / 2] & 0x0F) : (src[sc / 2] >> 4);
            if (level != 15) metalio_panel_pixel(x + col, y + row, level); // the page is already white
        }
    }
    heap_caps_free(data);
}

int TextPage::DrawWord(const char* begin, const char* end, int x, int baseline, int style) {
    cur_ = FontFor(style);
    EpdFont font(cur_);
    int32_t pen = 0;
    uint32_t prev = 0;
    const EpdGlyph* base = nullptr;
    int base_x = x;
    const char* p = begin;
    while (p < end && *p) {
        const int s = StyleMarkAt(p, end);
        if (s >= 0) {
            p += 3;
            cur_ = FontFor(s);
            font = EpdFont(cur_);
            prev = 0;
            base = nullptr;
            continue;
        }
        if (NoteMarkAt(p, end)) {
            p += 3;
            continue;
        }
        uint32_t cp = NextCp(p);
        if (p < end) cp = font.applyLigatures(cp, p);
        const EpdGlyph* g = font.getGlyph(cp);
        if (utf8IsCombiningMark(cp)) {
            // Text is NFC-composed first, so this only happens for marks with no precomposed form.
            if (g && base) {
                const auto anchor = combiningMark::anchorFor(cp);
                const int mx = combiningMark::anchorOver(anchor, base_x, base->left, base->width, g->left, g->width);
                const int raise = combiningMark::raiseAboveBase(anchor, g->top, g->height, base->top);
                DrawGlyph(g, mx, baseline - raise);
            }
            continue;
        }
        if (prev) pen += font.getKerning(prev, cp);
        base_x = x + fp4::toPixel(pen);
        DrawGlyph(g, base_x, baseline);
        base = g;
        if (g) pen += g->advanceX + letter_spacing_fp_;
        prev = cp;
    }
    return fp4::toPixel(pen);
}

bool TextPage::Hyphenate(const char* begin, const char* end, int style, int room, Word* out) const {
    // Only plain ASCII tokens: leading punctuation, a run of letters, trailing punctuation.
    const char* letters = begin;
    while (letters < end && !isalpha(static_cast<unsigned char>(*letters))) {
        if (static_cast<unsigned char>(*letters) >= 0x80) return false;
        ++letters;
    }
    const char* letters_end = letters;
    while (letters_end < end && isalpha(static_cast<unsigned char>(*letters_end))) ++letters_end;
    for (const char* p = letters_end; p < end; ++p) {
        if (static_cast<unsigned char>(*p) >= 0x80 || isalnum(static_cast<unsigned char>(*p))) return false;
    }
    const size_t n = static_cast<size_t>(letters_end - letters);
    bool points[Hyphenator::kMaxWord];
    if (!Hyphenator::English().Breaks(letters, n, points)) return false;
    int s = style;
    const int hyphen_w = MeasureWord("-", "-" + 1, &s);
    for (size_t i = n; i-- > 0;) { // longest start first
        if (!points[i]) continue;
        const char* cut = letters + i + 1;
        s = style;
        const int w = MeasureWord(begin, cut, &s) + hyphen_w;
        if (w <= room) {
            *out = {begin, cut, w, style, true};
            return true;
        }
    }
    return false;
}

int TextPage::MarkGray(size_t begin, size_t end) const {
    int gray = -1;
    for (const Mark& m : marks_) {
        if (begin < m.end && end > m.begin) gray = m.gray;
    }
    return gray;
}

void TextPage::DrawLineWords(const std::vector<Word>& line, const std::vector<int>& xs, int baseline,
                             const char* text_base) {
    const EpdFontData* f = heading_para_ ? heading_ : font_;
    const int top = baseline - f->ascender - 3;
    const int h = f->ascender - f->descender + 6;
    if (!marks_.empty()) {
        for (size_t i = 0; i < line.size(); ++i) {
            const Word& w = line[i];
            const size_t b = static_cast<size_t>(w.begin - text_base), e = static_cast<size_t>(w.end - text_base);
            const int gray = MarkGray(b, e);
            if (gray < 0) continue;
            int right = xs[i] + w.width;
            // Fill the gap to the next word when the same mark goes on.
            if (i + 1 < line.size()) {
                const size_t nb = static_cast<size_t>(line[i + 1].begin - text_base);
                if (MarkGray(e, nb + 1) == gray) right = xs[i + 1];
            }
            metalio_panel_fill_rect(xs[i] - 2, top, right - xs[i] + 4, h, static_cast<uint8_t>(gray));
        }
    }
    for (size_t i = 0; i < line.size(); ++i) DrawLaidOutWord(line[i], xs[i], baseline, text_base);
}

void TextPage::DrawLaidOutWord(const Word& w, int x, int baseline, const char* text_base) {
    const int advance = DrawWord(w.begin, w.end, x, baseline, w.style);
    if (w.hyphen) DrawWord("-", "-" + 1, x + advance, baseline, w.style);
    {
        const EpdFontData* f = heading_para_ ? heading_ : font_;
        word_hits_.push_back({x, baseline - f->ascender, w.width, f->ascender - f->descender,
                              static_cast<size_t>(w.begin - text_base), static_cast<size_t>(w.end - text_base)});
    }
    for (const char* p = w.begin; p + 2 < w.end; ++p) {
        if (!NoteMarkAt(p, w.end)) continue;
        // A note reference: underline it (from the mark on: "customer![*]"
        // underlines "[*]") and remember where it is.
        int s = w.style;
        const int lead = MeasureWord(w.begin, p, &s);
        const int ref_w = std::max(8, MeasureWord(p, w.end, &s));
        const int ascent = font_->ascender;
        metalio_panel_fill_rect(x + lead, baseline + 4, ref_w, 2, 6);
        note_hits_.push_back({x + lead, baseline - ascent, ref_w, ascent + 8, static_cast<size_t>(p - text_base)});
        break;
    }
}

int TextPage::DrawLine(const char* utf8, int x, int baseline) {
    heading_para_ = false;
    const char* end = utf8;
    while (*end) ++end;
    const int w = DrawWord(utf8, end, x, baseline, kStyleRegular);
    cur_ = font_;
    return w;
}

int TextPage::MeasureLine(const char* utf8) const {
    const char* end = utf8;
    while (*end) ++end;
    const EpdFontData* saved = cur_;
    int style = kStyleRegular;
    const int w = MeasureWord(utf8, end, &style);
    cur_ = saved;
    return w;
}

size_t TextPage::DrawPage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style) {
    note_hits_.clear();
    word_hits_.clear();
    return Layout(text, start, box, style, true);
}

size_t TextPage::MeasurePage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style) {
    return Layout(text, start, box, style, false);
}

size_t TextPage::Layout(const std::string& text, size_t start, const TextBox& box, const PageStyle& style,
                        bool draw) {
    const char* const base = text.data();
    const char* const text_end = base + text.size();
    const char* p = base + start;
    bool paragraph_start = start == 0 || text[start - 1] == '\n';
    // A page may start inside a paragraph: look back for its heading mark
    // and for the style in effect.
    bool continued_heading = false;
    int continued_style = kStyleRegular;
    if (!paragraph_start) {
        const char* q = p;
        while (q > base && q[-1] != '\n') --q;
        continued_heading = StartsWithMark(q, text_end);
        continued_style = StyleAt(q, p);
        int iw, ih;
        uint32_t ioff;
        if (ParseImageMark(q, text_end, &iw, &ih, &ioff)) { // inside a picture's line: start after it
            while (p < text_end && *p != '\n') ++p;
            if (p < text_end) ++p;
            paragraph_start = true;
        }
    }

    if (draw) {
        // Decompress the glyph groups this page needs once. prewarmCache scans
        // up to the string's end, so hand it one page worth of text, not the
        // rest of the book (that cost seconds per page on a 2.5 MB book).
        constexpr size_t kPageWindow = 6000;
        const std::string window(p, std::min(kPageWindow, static_cast<size_t>(text_end - p)));
        // Page slots are not reused (MAX_PAGE_SLOTS = 4): drop the previous
        // page's, or every page after the fourth decodes glyph by glyph.
        decompressor_->clearCache();
        decompressor_->prewarmCache(font_, window.c_str());
        if (heading_ != font_) decompressor_->prewarmCache(heading_, window.c_str());
        // Styled fonts only when the page uses them (slots are few).
        bool used[4] = {};
        used[continued_style] = true;
        const char* wend = window.data() + window.size();
        for (const char* w = window.data(); w < wend; ++w) {
            const int s = StyleMarkAt(w, wend);
            if (s >= 0) used[s] = true;
        }
        for (int s = kStyleItalic; s <= kStyleBoldItalic; ++s) {
            if (used[s] && styles_[s] != font_) decompressor_->prewarmCache(styles_[s], window.c_str());
        }
    }

    int top = box.y; // top of the next line
    bool first_on_page = true;
    std::vector<Word> line;
    std::vector<int> xs; // x of each word of the line being drawn

    while (p < text_end) {
        // One paragraph: [p, para_end)
        const char* para_end = p;
        while (para_end < text_end && *para_end != '\n') ++para_end;
        int iw, ih;
        uint32_t ioff;
        bool own_page = false;
        if (paragraph_start && ParseImageMark(p, para_end, &iw, &ih, &ioff, &own_page)) {
            // A picture is never split: start a new page unless it is the
            // first thing on this one. A cover-like picture always does.
            // Pictures were scaled at conversion to the widest box; a box
            // narrowed by the margin setting shrinks them again here.
            int shown_w = iw, shown_h = ih;
            if (shown_w > box.w) {
                shown_h = shown_h * box.w / shown_w;
                shown_w = box.w;
            }
            if (shown_h > box.h) {
                shown_w = shown_w * box.h / shown_h;
                shown_h = box.h;
            }
            if (!first_on_page && (own_page || top + shown_h > box.y + box.h)) {
                heading_para_ = false;
                cur_ = font_;
                return static_cast<size_t>(p - base);
            }
            const int y = own_page ? box.y + (box.h - shown_h) / 2 : top;
            if (draw) DrawImage(box.x + (box.w - shown_w) / 2, y, iw, ih, shown_w, shown_h, ioff);
            top += shown_h + style.paragraph_gap;
            first_on_page = false;
            p = para_end < text_end ? para_end + 1 : para_end;
            if (own_page) { // and nothing after it on this page
                while (p < text_end && *p == '\n') ++p; // no blank line atop the next page
                heading_para_ = false;
                cur_ = font_;
                return static_cast<size_t>(p - base);
            }
            paragraph_start = true;
            continued_heading = false;
            continue;
        }
        bool heading = continued_heading;
        int run_style = paragraph_start ? kStyleRegular : continued_style;
        continued_heading = false;
        if (paragraph_start && StartsWithMark(p, para_end)) {
            heading = true;
            p += kMarkLen;
        }
        heading_para_ = heading;
        cur_ = heading ? heading_ : font_;
        const int space_w = std::max(1, SpaceWidth() * style.word_spacing / 100);
        letter_spacing_fp_ = fp4::fromPixel(style.letter_spacing);
        const int ascent = cur_->ascender;
        const int descent = -cur_->descender;
        const int line_step = cur_->advanceY + style.line_gap;
        if (heading && !first_on_page && paragraph_start) top += cur_->advanceY / 2; // air above a heading

        const char* w = p;
        bool first_line = paragraph_start && !heading;
        while (true) {
            const int baseline = top + ascent;
            // The first line of a page is set even if it is taller than the
            // box (a damaged font's metrics, a tiny box): a page that takes
            // nothing would come back forever and the reader could not turn it.
            if (!first_on_page && baseline + descent > box.y + box.h) {
                // Page full. Never split off a heading's mark from its text.
                const char* resume = w;
                if (heading && w == p && paragraph_start) resume -= kMarkLen;
                heading_para_ = false;
                cur_ = font_;
                return static_cast<size_t>(resume - base);
            }

            // Fill one line with words.
            const int indent = first_line ? style.first_line_indent : 0;
            const int avail = box.w - indent;
            line.clear();
            int used = 0;
            const char* q = w;
            while (q < para_end) {
                while (q < para_end && *q == ' ') ++q;
                if (q >= para_end) break;
                const char* we = q;
                while (we < para_end && *we != ' ') ++we;
                const int word_style = run_style;
                // A "word" can be a whole paragraph (text without spaces): when
                // its first bytes already pass the line, it is cut below (or
                // moved down) and its full width is not needed; measuring all of
                // it for every line made such a page take seconds.
                constexpr size_t kLongWord = 1024;
                const char* mend = we;
                if (static_cast<size_t>(we - q) > kLongWord) {
                    mend = q + kLongWord;
                    while (mend > q && (static_cast<uint8_t>(*mend) & 0xC0) == 0x80) --mend;
                }
                int ww = MeasureWord(q, mend, &run_style);
                if (mend != we && ww <= avail) { // it may still fit: the whole word after all
                    run_style = word_style;
                    ww = MeasureWord(q, we, &run_style);
                }
                int need = line.empty() ? ww : used + space_w + ww;
                if (need > avail && !line.empty()) {
                    run_style = word_style; // the word moves to the next line...
                    // ...or its hyphenated start fills the gap on this one.
                    Word part;
                    const int room = avail - used - space_w;
                    if (hyphenate_ && !heading && style.justify && room >= 3 * space_w &&
                        Hyphenate(q, we, word_style, room, &part)) {
                        line.push_back(part);
                        used += space_w + part.width;
                        q = part.end;
                    }
                    break;
                }
                if (line.empty() && ww > avail) {
                    // A word wider than the line (a long file name, a URL):
                    // cut it at the last letter that fits, the rest below.
                    const char* cut = q;
                    int cut_w = 0;
                    for (const char* c = q + 1; c < we; ++c) {
                        if ((static_cast<unsigned char>(*c) & 0xC0) == 0x80) continue; // inside a letter
                        int st = word_style;
                        const int cw = MeasureWord(q, c, &st);
                        if (cw > avail) break;
                        cut = c;
                        cut_w = cw;
                    }
                    if (cut > q) {
                        run_style = word_style;
                        MeasureWord(q, cut, &run_style);
                        line.push_back({q, cut, cut_w, word_style, false});
                        used = cut_w;
                        q = cut;
                        break;
                    }
                }
                if (mend != we) { // a long word that cannot be cut (its first letter is wider than the line)
                    run_style = word_style;
                    ww = MeasureWord(q, we, &run_style);
                    need = ww;
                }
                line.push_back({q, we, ww, word_style, false});
                used = need;
                q = we;
            }
            const bool last_line = q >= para_end || [&] {
                const char* r = q;
                while (r < para_end && *r == ' ') ++r;
                return r >= para_end;
            }();

            if (draw) {
                int words_w = 0;
                for (const Word& wd : line) words_w += wd.width;
                const int gaps = static_cast<int>(line.size()) - 1;
                const int slack = avail - words_w;
                // Without hyphenation a long next word can leave huge gaps: past
                // kMaxStretch spaces per gap, fall back to a left-aligned line.
                constexpr int kMaxStretch = 3;
                const bool justify =
                    !heading && style.justify && !last_line && gaps > 0 && slack <= gaps * space_w * kMaxStretch;
                int x = box.x + indent;
                if (heading) x = box.x + (box.w - used) / 2; // centred
                xs.clear();
                for (int i = 0; i < static_cast<int>(line.size()); ++i) {
                    xs.push_back(x);
                    x += line[i].width +
                         (justify ? (i < gaps ? slack / gaps + (i < slack % gaps ? 1 : 0) : 0) : space_w);
                }
                DrawLineWords(line, xs, baseline, base);
            }

            top += line_step;
            first_line = false;
            first_on_page = false;
            w = q;
            if (last_line) break;
        }

        top += style.paragraph_gap + (heading ? (heading_ ? heading_->advanceY : font_->advanceY) / 3 : 0);
        p = para_end < text_end ? para_end + 1 : para_end; // skip '\n'
        paragraph_start = true;
    }
    heading_para_ = false;
    cur_ = font_;
    return text.size();
}
