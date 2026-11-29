#include "ttf_font.h"

#include "EpdFontData.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

// stb_truetype in this file only, its buffers in PSRAM.
#define STBTT_malloc(x, u) ((void)(u), heap_caps_malloc((x), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))
#define STBTT_free(x, u) ((void)(u), heap_caps_free(x))
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

#define TAG "TtfFont"

namespace {

constexpr int kDpi = 150; // CrossInk: face.set_char_size(size << 6, size << 6, 150, 150)
constexpr int kThresholds[3] = {3, 6, 10}; // 4-bit coverage -> 2-bit, CrossInk's --darken-aa
constexpr size_t kMaxFontFile = 8 * 1024 * 1024;

// Latin, Vietnamese, punctuation and a few symbols (what the books and the
// reader's own texts use).
constexpr uint32_t kRanges[][2] = {
    {0x0020, 0x007E}, {0x00A0, 0x024F}, {0x0300, 0x036F}, {0x1E00, 0x1EFF}, {0x2010, 0x2027},
    {0x2030, 0x205E}, {0x20AB, 0x20AC}, {0x2122, 0x2122}, {0x2190, 0x2193}, {0x2212, 0x2212},
};

struct FontFile {
    std::unique_ptr<uint8_t, decltype(&heap_caps_free)> data{nullptr, &heap_caps_free};
    stbtt_fontinfo info = {};
};

bool LoadFont(const std::string& path, FontFile* out, std::string* error) {
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) {
        *error = "không mở được " + path;
        return false;
    }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || static_cast<size_t>(n) > kMaxFontFile) {
        fclose(f);
        *error = "tệp phông quá lớn (tối đa 8 MB)";
        return false;
    }
    out->data.reset(static_cast<uint8_t*>(heap_caps_malloc(static_cast<size_t>(n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    const bool read = out->data && fread(out->data.get(), 1, static_cast<size_t>(n), f) == static_cast<size_t>(n);
    fclose(f);
    if (!read) {
        *error = "không đọc được " + path;
        return false;
    }
    // stb_truetype trusts the offsets in the file (it has no buffer size):
    // a cut-off copy would make it read past the buffer. Check that the
    // header and every table the directory lists are in the file.
    uint8_t* d = out->data.get();
    const size_t size = static_cast<size_t>(n);
    const int offset = size >= 16 ? stbtt_GetFontOffsetForIndex(d, 0) : -1;
    bool tables_ok = offset >= 0 && static_cast<size_t>(offset) <= size && size - offset >= 12;
    uint32_t loca_len = 0, glyf_len = 0;
    if (tables_ok) {
        const size_t count = ttUSHORT(d + offset + 4);
        tables_ok = (size - offset - 12) / 16 >= count;
        for (size_t i = 0; tables_ok && i < count; ++i) {
            uint8_t* rec = d + offset + 12 + 16 * i;
            tables_ok = static_cast<uint64_t>(ttULONG(rec + 8)) + ttULONG(rec + 12) <= size;
            if (memcmp(rec, "loca", 4) == 0) loca_len = ttULONG(rec + 12);
            if (memcmp(rec, "glyf", 4) == 0) glyf_len = ttULONG(rec + 12);
        }
    }
    if (!tables_ok || !stbtt_InitFont(&out->info, d, offset)) {
        *error = "không phải phông TrueType/OpenType: " + path;
        return false;
    }
    // Glyph outlines are found through 'loca', which stb_truetype reads for
    // any glyph index below numGlyphs and follows into 'glyf' unchecked: a
    // short 'loca' or an entry past 'glyf' would read outside the file.
    if (out->info.loca != 0 && out->info.glyf != 0) {
        const size_t entry = out->info.indexToLocFormat ? 4 : 2;
        const size_t glyphs = static_cast<size_t>(std::max(0, out->info.numGlyphs));
        bool loca_ok = loca_len / entry >= glyphs + 1;
        for (size_t g = 0; loca_ok && g <= glyphs; ++g) {
            uint8_t* e = d + out->info.loca + g * entry;
            const uint64_t at = entry == 4 ? ttULONG(e) : 2ull * ttUSHORT(e);
            loca_ok = at <= glyf_len;
        }
        if (!loca_ok) {
            *error = "phông bị hỏng (bảng loca): " + path;
            return false;
        }
    }
    return true;
}

template <typename T>
void Put(std::vector<uint8_t>& out, T v) {
    const size_t at = out.size();
    out.resize(at + sizeof(T));
    memcpy(out.data() + at, &v, sizeof(T));
}

struct Style {
    std::vector<uint8_t> data; // intervals, glyphs, bitmaps
    uint32_t intervals = 0, glyphs = 0;
    uint8_t advance_y = 0;
    int16_t ascender = 0, descender = 0;
};

// One style: every code point of kRanges the font has, 2-bit packed rows
// (CrossInk's packing: pixels run on across rows, 4 a byte, high bits first).
bool RenderStyle(const stbtt_fontinfo& font, int size, Style* out) {
    const float ppem = static_cast<float>(size) * kDpi / 72.0f;
    const float scale = stbtt_ScaleForMappingEmToPixels(&font, ppem);
    int ascent = 0, descent = 0, gap = 0;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &gap);
    // FreeType's size metrics: 26.6 values rounded outwards (fontconvert norm_ceil / norm_floor).
    out->ascender = static_cast<int16_t>(std::ceil(ascent * scale));
    out->descender = static_cast<int16_t>(std::floor(descent * scale));
    out->advance_y = static_cast<uint8_t>(std::min(255, static_cast<int>(std::ceil((ascent - descent + gap) * scale))));

    std::vector<EpdUnicodeInterval> intervals;
    std::vector<EpdGlyph> glyphs;
    std::vector<uint8_t> bitmaps;
    std::vector<uint8_t> coverage;
    for (const auto& range : kRanges) {
        for (uint32_t cp = range[0]; cp <= range[1]; ++cp) {
            const int index = stbtt_FindGlyphIndex(&font, static_cast<int>(cp));
            if (index == 0 && cp != 0x20 && cp != 0xA0) continue; // not in the font
            if (intervals.empty() || intervals.back().last + 1 != cp) {
                intervals.push_back({cp, cp, static_cast<uint32_t>(glyphs.size())});
            } else {
                intervals.back().last = cp;
            }
            int advance = 0, lsb = 0;
            stbtt_GetGlyphHMetrics(&font, index, &advance, &lsb);
            EpdGlyph g = {};
            g.advanceX = static_cast<uint16_t>(std::lround(advance * scale * 16.0f)); // 12.4 fixed point
            g.dataOffset = static_cast<uint32_t>(bitmaps.size());
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetGlyphBitmapBox(&font, index, scale, scale, &x0, &y0, &x1, &y1);
            const int w = x1 - x0, h = y1 - y0;
            if (w > 0 && h > 0 && w <= 255 && h <= 255) {
                coverage.assign(static_cast<size_t>(w) * h, 0);
                stbtt_MakeGlyphBitmap(&font, coverage.data(), w, h, w, scale, scale, index);
                g.width = static_cast<uint8_t>(w);
                g.height = static_cast<uint8_t>(h);
                g.left = static_cast<int16_t>(x0);
                g.top = static_cast<int16_t>(-y0);
                uint8_t byte = 0;
                const size_t n = static_cast<size_t>(w) * h;
                for (size_t i = 0; i < n; ++i) {
                    const int v = coverage[i] >> 4; // 4-bit, as fontconvert takes it from FreeType
                    const int px = v >= kThresholds[2] ? 3 : v >= kThresholds[1] ? 2 : v >= kThresholds[0] ? 1 : 0;
                    byte = static_cast<uint8_t>((byte << 2) | px);
                    if (i % 4 == 3) {
                        bitmaps.push_back(byte);
                        byte = 0;
                    }
                }
                if (n % 4 != 0) bitmaps.push_back(static_cast<uint8_t>(byte << ((4 - n % 4) * 2)));
                g.dataLength = static_cast<uint16_t>(bitmaps.size() - g.dataOffset);
            }
            glyphs.push_back(g);
        }
    }
    if (glyphs.empty()) return false;
    out->intervals = static_cast<uint32_t>(intervals.size());
    out->glyphs = static_cast<uint32_t>(glyphs.size());
    out->data.clear();
    out->data.reserve(intervals.size() * sizeof(EpdUnicodeInterval) + glyphs.size() * sizeof(EpdGlyph) + bitmaps.size());
    for (const EpdUnicodeInterval& i : intervals) {
        Put(out->data, i.first);
        Put(out->data, i.last);
        Put(out->data, i.offset);
    }
    for (const EpdGlyph& g : glyphs) { // the loader reads these in place: the struct's own layout (16 bytes)
        static_assert(sizeof(EpdGlyph) == 16, "EpdGlyph layout");
        const size_t at = out->data.size();
        out->data.resize(at + sizeof(EpdGlyph));
        memcpy(out->data.data() + at, &g, sizeof(EpdGlyph));
    }
    out->data.insert(out->data.end(), bitmaps.begin(), bitmaps.end());
    return true;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

bool ParseTtfName(const std::string& file_name, std::string* family, int* style) {
    const std::string lower = Lower(file_name);
    if (lower.size() < 5) return false;
    const std::string ext = lower.substr(lower.size() - 4);
    if (ext != ".ttf" && ext != ".otf") return false;
    std::string stem = file_name.substr(0, file_name.size() - 4);
    // "Family-BoldItalic", "Family_Bold Italic", "Family Italic", "Family" (regular).
    static const struct {
        const char* suffix;
        int style;
    } kSuffixes[] = {{"bolditalic", 3}, {"bold italic", 3}, {"bold-italic", 3}, {"boldoblique", 3},
                     {"semibolditalic", 3}, {"italic", 2}, {"oblique", 2}, {"semibold", 1}, {"bold", 1},
                     {"regular", 0}, {"book", 0}, {"roman", 0}};
    *style = 0;
    const std::string ls = Lower(stem);
    for (const auto& s : kSuffixes) {
        const size_t n = strlen(s.suffix);
        if (ls.size() > n + 1 && ls.compare(ls.size() - n, n, s.suffix) == 0 && strchr("-_ ", ls[ls.size() - n - 1])) {
            *style = s.style;
            stem.resize(stem.size() - n - 1);
            break;
        }
    }
    while (!stem.empty() && strchr("-_ ", stem.back())) stem.pop_back();
    if (stem.empty()) return false;
    *family = stem;
    return true;
}

bool TtfToCpfont(const TtfFamily& family, int size, const std::string& out_path, std::string* error) {
    const int64_t t0 = esp_timer_get_time();
    Style styles[4];
    bool have[4] = {};
    int count = 0;
    for (int id = 0; id < 4; ++id) {
        if (family.path[id].empty()) continue;
        FontFile font;
        if (!LoadFont(family.path[id], &font, error)) return false;
        if (!RenderStyle(font.info, size, &styles[id])) {
            *error = "phông không có chữ Latin: " + family.path[id];
            return false;
        }
        have[id] = true;
        ++count;
    }
    if (count == 0) {
        *error = "không có tệp phông";
        return false;
    }
    // Header, table of contents, then each style's data.
    std::vector<uint8_t> head;
    const char magic[8] = {'C', 'P', 'F', 'O', 'N', 'T', 0, 0};
    head.insert(head.end(), magic, magic + 8);
    Put<uint16_t>(head, 4); // version
    Put<uint16_t>(head, 0); // flags
    Put<uint8_t>(head, static_cast<uint8_t>(count));
    head.resize(32, 0);
    uint32_t offset = 32 + 32 * count;
    for (int id = 0; id < 4; ++id) {
        if (!have[id]) continue;
        const Style& s = styles[id];
        const size_t at = head.size();
        Put<uint8_t>(head, static_cast<uint8_t>(id));
        head.resize(at + 4, 0);
        Put<uint32_t>(head, s.intervals);
        Put<uint32_t>(head, s.glyphs);
        Put<uint8_t>(head, s.advance_y);
        Put<int16_t>(head, s.ascender);
        Put<int16_t>(head, s.descender);
        Put<uint16_t>(head, 0); // kerning: none
        Put<uint16_t>(head, 0);
        Put<uint8_t>(head, 0);
        Put<uint8_t>(head, 0);
        Put<uint8_t>(head, 0); // ligatures: none
        Put<uint32_t>(head, offset);
        head.resize(at + 32, 0);
        offset += static_cast<uint32_t>(s.data.size());
    }
    const std::string part = out_path + ".part";
    FILE* f = fopen(part.c_str(), "wb");
    bool ok = f != nullptr && fwrite(head.data(), 1, head.size(), f) == head.size();
    for (int id = 0; ok && id < 4; ++id) {
        if (have[id]) ok = fwrite(styles[id].data.data(), 1, styles[id].data.size(), f) == styles[id].data.size();
    }
    if (f && fclose(f) != 0) ok = false;
    if (ok) {
        remove(out_path.c_str());
        ok = rename(part.c_str(), out_path.c_str()) == 0;
    }
    if (!ok) {
        remove(part.c_str());
        *error = "không ghi được phông lên thẻ nhớ";
        return false;
    }
    ESP_LOGI(TAG, "%s: %d style(s) at %d pt, %u bytes in %lld ms", out_path.c_str(), count, size, static_cast<unsigned>(offset),
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return true;
}
