#include "thumbnail.h"

#include "epub_text.h"
#include "image_gray.h"

#include "metalio_bsp.h"
#include "txt_book.h"

#include <algorithm>
#include <cstdio>

namespace {

constexpr int kMaxSide = 400;

uint8_t PixelAt(const uint8_t* src, int stride, int x, int y) {
    const uint8_t b = src[y * stride + x / 2];
    return (x & 1) ? (b & 0x0F) : (b >> 4);
}

} // namespace

std::string Thumbnail::PathFor(const std::string& book_path) {
    return std::string(BookCacheDir()) + "/" + BookKey(book_path) + ".thm";
}

bool Thumbnail::Load(const std::string& book_path) {
    w = h = 0;
    pixels.clear();
    FILE* f = fopen(PathFor(book_path).c_str(), "rb");
    if (f == nullptr) return false;
    int fw = 0, fh = 0;
    const bool ok = fscanf(f, "INKTHUMB1 %d %d", &fw, &fh) == 2 && fgetc(f) == '\n' && fw > 0 && fh > 0 &&
                    fw <= kMaxSide && fh <= kMaxSide;
    if (ok) {
        pixels.resize(static_cast<size_t>((fw + 1) / 2) * fh);
        if (fread(pixels.data(), 1, pixels.size(), f) == pixels.size()) {
            w = fw;
            h = fh;
        } else {
            pixels.clear();
        }
    }
    fclose(f);
    return w > 0;
}

bool Thumbnail::Save(const std::string& book_path) const {
    if (w <= 0 || h <= 0) return false;
    FILE* f = fopen(PathFor(book_path).c_str(), "wb");
    if (f == nullptr) return false;
    bool ok = fprintf(f, "INKTHUMB1 %d %d\n", w, h) > 0 && fwrite(pixels.data(), 1, pixels.size(), f) == pixels.size();
    ok = fclose(f) == 0 && ok;
    if (!ok) remove(PathFor(book_path).c_str());
    return ok;
}

Thumbnail Thumbnail::FromPicture(const uint8_t* src, int sw, int sh, int max_w, int max_h) {
    Thumbnail t;
    if (src == nullptr || sw <= 0 || sh <= 0) return t;
    t.w = max_w;
    t.h = sh * max_w / sw;
    if (t.h > max_h) {
        t.h = max_h;
        t.w = sw * max_h / sh;
    }
    t.w = std::max(1, std::min(t.w, sw));
    t.h = std::max(1, std::min(t.h, sh));
    const int stride = (sw + 1) / 2, out_stride = (t.w + 1) / 2;
    t.pixels.assign(static_cast<size_t>(out_stride) * t.h, 0xFF);
    for (int y = 0; y < t.h; ++y) {
        const int y0 = y * sh / t.h, y1 = std::max(y0 + 1, (y + 1) * sh / t.h);
        for (int x = 0; x < t.w; ++x) {
            const int x0 = x * sw / t.w, x1 = std::max(x0 + 1, (x + 1) * sw / t.w);
            int sum = 0, n = 0;
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    sum += PixelAt(src, stride, sx, sy);
                    ++n;
                }
            }
            const uint8_t v = static_cast<uint8_t>((sum + n / 2) / n);
            uint8_t& b = t.pixels[static_cast<size_t>(y) * out_stride + x / 2];
            b = (x & 1) ? static_cast<uint8_t>((b & 0xF0) | v) : static_cast<uint8_t>((b & 0x0F) | v << 4);
        }
    }
    return t;
}

void Thumbnail::Draw(int x, int y) const {
    const int stride = (w + 1) / 2;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint8_t v = PixelAt(pixels.data(), stride, col, row);
            if (v != 15) metalio_panel_pixel(x + col, y + row, v);
        }
    }
}

Thumbnail Thumbnail::FromEpub(const std::string& path, int max_w, int max_h) {
    Thumbnail t;
    std::string data;
    if (!EpubCoverData(path, &data)) return t;
    GrayImage gray;
    const char* error = nullptr;
    if (!DecodeGray(reinterpret_cast<const uint8_t*>(data.data()), data.size(), max_w, max_h, &gray, &error)) return t;
    std::vector<uint8_t> packed(PackedGray4Size(gray.width(), gray.height()));
    if (!PackGray4(gray, packed.data())) return t;
    t.w = gray.width();
    t.h = gray.height();
    t.pixels = std::move(packed);
    return t;
}
