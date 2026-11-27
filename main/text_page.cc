#include "text_page.h"

#include "EpdFont.h"
#include "FontDecompressor.h"
#include "Utf8.h"
#include "metalio_bsp.h"

#include <algorithm>
#include <cstring>
#include <vector>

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

} // namespace

struct TextPage::Word {
    const char* begin;
    const char* end;
    int width;
};

TextPage::TextPage(const EpdFontData* font, const EpdFontData* heading)
    : font_(font), heading_(heading ? heading : font), cur_(font), decompressor_(new FontDecompressor()) {
    decompressor_->init();
}

TextPage::~TextPage() {
    decompressor_->deinit();
    delete decompressor_;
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

int TextPage::MeasureWord(const char* begin, const char* end) const {
    EpdFont font(cur_);
    int32_t pen = 0;
    uint32_t prev = 0;
    const char* p = begin;
    while (p < end && *p) {
        uint32_t cp = NextCp(p);
        if (p < end) cp = font.applyLigatures(cp, p);
        if (utf8IsCombiningMark(cp)) continue; // placed over the previous glyph, no advance
        if (prev) pen += font.getKerning(prev, cp);
        if (const EpdGlyph* g = font.getGlyph(cp)) pen += g->advanceX;
        prev = cp;
    }
    return fp4::toPixel(pen);
}

int TextPage::DrawGlyph(const EpdGlyph* g, int x, int baseline) {
    if (g == nullptr || g->width == 0 || g->height == 0) return 0;
    const uint8_t* bitmap = decompressor_->getBitmap(cur_, g, static_cast<uint32_t>(g - cur_->glyph));
    if (bitmap == nullptr) return 0;
    const int left = x + g->left;
    const int top = baseline - g->top;
    for (int sy = 0; sy < g->height; ++sy) {
        for (int sx = 0; sx < g->width; ++sx) {
            const int pos = sy * g->width + sx;
            int v;
            if (cur_->is2Bit) {
                v = (bitmap[pos >> 2] >> ((3 - (pos & 3)) * 2)) & 0x3;
            } else {
                v = ((bitmap[pos >> 3] >> (7 - (pos & 7))) & 1) ? 3 : 0;
            }
            if (v) metalio_panel_pixel(left + sx, top + sy, kCoverageToGray[v]);
        }
    }
    return g->width;
}

int TextPage::DrawWord(const char* begin, const char* end, int x, int baseline) {
    EpdFont font(cur_);
    int32_t pen = 0;
    uint32_t prev = 0;
    const EpdGlyph* base = nullptr;
    int base_x = x;
    const char* p = begin;
    while (p < end && *p) {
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
        if (g) pen += g->advanceX;
        prev = cp;
    }
    return fp4::toPixel(pen);
}

int TextPage::DrawLine(const char* utf8, int x, int baseline) {
    cur_ = font_;
    const char* end = utf8;
    while (*end) ++end;
    return DrawWord(utf8, end, x, baseline);
}

int TextPage::MeasureLine(const char* utf8) const {
    const char* end = utf8;
    while (*end) ++end;
    const EpdFontData* saved = cur_;
    cur_ = font_;
    const int w = MeasureWord(utf8, end);
    cur_ = saved;
    return w;
}

size_t TextPage::DrawPage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style) {
    return Layout(text, start, box, style, true);
}

size_t TextPage::MeasurePage(const std::string& text, size_t start, const TextBox& box, const PageStyle& style) {
    return Layout(text, start, box, style, false);
}

size_t TextPage::Layout(const std::string& text, size_t start, const TextBox& box, const PageStyle& style,
                        bool draw) {
    const char* const base = text.data();
    const char* const text_end = base + text.size();
    if (draw) {
        // Decompress the glyph groups this page needs once. prewarmCache scans
        // up to the string's end, so hand it one page worth of text, not the
        // rest of the book (that cost seconds per page on a 2.5 MB book).
        constexpr size_t kPageWindow = 6000;
        const std::string window(base + start, std::min(kPageWindow, text.size() - start));
        // Page slots are not reused (MAX_PAGE_SLOTS = 4): drop the previous
        // page's, or every page after the fourth decodes glyph by glyph.
        decompressor_->clearCache();
        decompressor_->prewarmCache(font_, window.c_str());
        if (heading_ != font_) decompressor_->prewarmCache(heading_, window.c_str());
    }

    const char* p = base + start;
    bool paragraph_start = start == 0 || text[start - 1] == '\n';
    // A page may start inside a heading paragraph: look back for its mark.
    bool continued_heading = false;
    if (!paragraph_start) {
        const char* q = p;
        while (q > base && q[-1] != '\n') --q;
        continued_heading = StartsWithMark(q, text_end);
    }
    int top = box.y; // top of the next line
    bool first_on_page = true;
    std::vector<Word> line;

    while (p < text_end) {
        // One paragraph: [p, para_end)
        const char* para_end = p;
        while (para_end < text_end && *para_end != '\n') ++para_end;
        bool heading = continued_heading;
        continued_heading = false;
        if (paragraph_start && StartsWithMark(p, para_end)) {
            heading = true;
            p += kMarkLen;
        }
        cur_ = heading ? heading_ : font_;
        const int space_w = SpaceWidth();
        const int ascent = cur_->ascender;
        const int descent = -cur_->descender;
        const int line_step = cur_->advanceY + style.line_gap;
        if (heading && !first_on_page && paragraph_start) top += cur_->advanceY / 2; // air above a heading

        const char* w = p;
        bool first_line = paragraph_start && !heading;
        while (true) {
            const int baseline = top + ascent;
            if (baseline + descent > box.y + box.h) {
                // Page full. Never split off a heading's mark from its text.
                const char* resume = w;
                if (heading && w == p && paragraph_start) resume -= kMarkLen;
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
                const int ww = MeasureWord(q, we);
                const int need = line.empty() ? ww : used + space_w + ww;
                if (need > avail && !line.empty()) break;
                line.push_back({q, we, ww});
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
                if (justify) {
                    for (int i = 0; i < static_cast<int>(line.size()); ++i) {
                        DrawWord(line[i].begin, line[i].end, x, baseline);
                        x += line[i].width + (i < gaps ? slack / gaps + (i < slack % gaps ? 1 : 0) : 0);
                    }
                } else {
                    for (const Word& wd : line) {
                        DrawWord(wd.begin, wd.end, x, baseline);
                        x += wd.width + space_w;
                    }
                }
            }

            top += line_step;
            first_line = false;
            first_on_page = false;
            w = q;
            if (last_line) break;
        }

        top += style.paragraph_gap + (heading ? cur_->advanceY / 3 : 0);
        p = para_end < text_end ? para_end + 1 : para_end; // skip '\n'
        paragraph_start = true;
    }
    cur_ = font_;
    return text.size();
}
