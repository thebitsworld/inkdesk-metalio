#include "image_gray.h"

extern "C" {
#include "decoder_config.h"
#include "../third_party/pngle/pngle.h"
}

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include <esp_heap_caps.h>

namespace {

void* Alloc(size_t bytes) {
    void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
}

uint32_t Be32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

// Fit (w, h) inside (max_w, max_h), aspect kept, never enlarged.
void FitSize(int w, int h, int max_w, int max_h, int* tw, int* th) {
    if (w <= max_w && h <= max_h) {
        *tw = w;
        *th = h;
        return;
    }
    if (static_cast<int64_t>(w) * max_h > static_cast<int64_t>(h) * max_w) { // width-bound
        *tw = max_w;
        *th = std::max(1, static_cast<int>(static_cast<int64_t>(h) * max_w / w));
    } else {
        *th = max_h;
        *tw = std::max(1, static_cast<int>(static_cast<int64_t>(w) * max_h / h));
    }
}

// Area-averaging scaler: every source pixel lands in exactly one target pixel.
class Downsampler {
public:
    ~Downsampler() {
        heap_caps_free(sums_);
        heap_caps_free(col_);
        heap_caps_free(row_);
    }
    bool Init(int sw, int sh, int tw, int th) {
        sw_ = sw;
        sh_ = sh;
        tw_ = tw;
        th_ = th;
        sums_ = static_cast<uint32_t*>(Alloc(sizeof(uint32_t) * tw * th));
        col_ = static_cast<uint16_t*>(Alloc(sizeof(uint16_t) * (sw + tw)));
        row_ = static_cast<uint16_t*>(Alloc(sizeof(uint16_t) * (sh + th)));
        if (!sums_ || !col_ || !row_) return false;
        memset(sums_, 0, sizeof(uint32_t) * tw * th);
        // col_[0..sw): target column of each source column; col_[sw..sw+tw): source columns per target column.
        uint16_t* ccount = col_ + sw;
        uint16_t* rcount = row_ + sh;
        memset(ccount, 0, sizeof(uint16_t) * tw);
        memset(rcount, 0, sizeof(uint16_t) * th);
        for (int x = 0; x < sw; ++x) {
            col_[x] = static_cast<uint16_t>(static_cast<int64_t>(x) * tw / sw);
            ++ccount[col_[x]];
        }
        for (int y = 0; y < sh; ++y) {
            row_[y] = static_cast<uint16_t>(static_cast<int64_t>(y) * th / sh);
            ++rcount[row_[y]];
        }
        return true;
    }
    void Add(int x, int y, uint8_t g) {
        if (x < 0 || y < 0 || x >= sw_ || y >= sh_) return;
        sums_[row_[y] * tw_ + col_[x]] += g;
    }
    bool Finish(GrayImage* out) const {
        if (!out->Reset(tw_, th_)) return false;
        uint8_t* px = out->mutable_pixels();
        const uint16_t* ccount = col_ + sw_;
        const uint16_t* rcount = row_ + sh_;
        for (int y = 0; y < th_; ++y) {
            for (int x = 0; x < tw_; ++x) {
                const uint32_t n = static_cast<uint32_t>(ccount[x]) * rcount[y];
                px[y * tw_ + x] = n ? static_cast<uint8_t>(sums_[y * tw_ + x] / n) : 255;
            }
        }
        return true;
    }

private:
    int sw_ = 0, sh_ = 0, tw_ = 0, th_ = 0;
    uint32_t* sums_ = nullptr;
    uint16_t* col_ = nullptr;
    uint16_t* row_ = nullptr;
};

// ---- JPEG (TJpgDec, grayscale output) -------------------------------------------

struct JpegCtx {
    const uint8_t* data;
    size_t size, pos;
    Downsampler* down;
};

size_t JpegInput(JDEC* jd, uint8_t* buf, size_t n) {
    auto* c = static_cast<JpegCtx*>(jd->device);
    n = std::min(n, c->size - c->pos);
    if (buf) memcpy(buf, c->data + c->pos, n);
    c->pos += n;
    return n;
}

int JpegOutput(JDEC* jd, void* bitmap, JRECT* r) {
    auto* c = static_cast<JpegCtx*>(jd->device);
    const auto* g = static_cast<const uint8_t*>(bitmap);
    for (int y = r->top; y <= r->bottom; ++y) {
        for (int x = r->left; x <= r->right; ++x) c->down->Add(x, y, *g++);
    }
    return 1;
}

bool DecodeJpeg(const uint8_t* data, size_t size, int max_w, int max_h, GrayImage* out, const char** error) {
    constexpr size_t kWork = 8192; // TJpgDec needs ~3.5 KB with JD_FASTDECODE 1
    void* work = Alloc(kWork);
    if (!work) {
        *error = "out of memory";
        return false;
    }
    Downsampler down;
    JpegCtx ctx{data, size, 0, &down};
    JDEC jd;
    JRESULT r = jd_prepare(&jd, JpegInput, work, kWork, &ctx);
    bool ok = false;
    if (r == JDR_OK) {
        int tw, th;
        FitSize(jd.width, jd.height, max_w, max_h, &tw, &th);
        // TJpgDec can descale by 1/2, 1/4, 1/8 while decoding: take the
        // strongest that still leaves at least the target size. A descaled
        // image is width >> scale wide, rounded down: TJpgDec drops the right
        // and bottom pixels that do not fill a whole output pixel (a rounded-up
        // size left a column and row the scaler counted but never filled: a
        // dark edge).
        uint8_t scale = 0;
        while (scale < 3 && (static_cast<unsigned>(jd.width) >> (scale + 1)) >= static_cast<unsigned>(tw) &&
               (static_cast<unsigned>(jd.height) >> (scale + 1)) >= static_cast<unsigned>(th)) {
            ++scale;
        }
        const int sw = jd.width >> scale;
        const int sh = jd.height >> scale;
        if (!down.Init(sw, sh, tw, th)) {
            *error = "out of memory";
        } else if ((r = jd_decomp(&jd, JpegOutput, scale)) != JDR_OK) {
            *error = r == JDR_FMT3 ? "unsupported JPEG (progressive?)" : "broken JPEG";
        } else {
            ok = down.Finish(out);
            if (!ok) *error = "out of memory";
        }
    } else {
        *error = r == JDR_FMT3 ? "unsupported JPEG (progressive?)" : r == JDR_MEM1 ? "JPEG needs more memory" : "broken JPEG";
    }
    heap_caps_free(work);
    return ok;
}

// ---- PNG (pngle) ----------------------------------------------------------------

struct PngCtx {
    int max_w, max_h;
    Downsampler down;
    bool ready = false, failed = false;
};

void PngInit(pngle_t* png, uint32_t w, uint32_t h) {
    auto* c = static_cast<PngCtx*>(pngle_get_user_data(png));
    int tw, th;
    FitSize(static_cast<int>(w), static_cast<int>(h), c->max_w, c->max_h, &tw, &th);
    c->ready = c->down.Init(static_cast<int>(w), static_cast<int>(h), tw, th);
    c->failed = !c->ready;
}

void PngDraw(pngle_t* png, uint32_t x, uint32_t y, uint32_t, uint32_t, const uint8_t rgba[4]) {
    auto* c = static_cast<PngCtx*>(pngle_get_user_data(png));
    if (!c->ready) return;
    // Interlaced images draw each pass as blocks: only the block's own pixel
    // (its top-left corner) is new, so every source pixel is added once.
    const uint32_t lum = (rgba[0] * 77u + rgba[1] * 150u + rgba[2] * 29u) >> 8;
    const uint32_t a = rgba[3];
    c->down.Add(static_cast<int>(x), static_cast<int>(y), static_cast<uint8_t>((lum * a + 255u * (255u - a)) / 255u));
}

bool DecodePng(const uint8_t* data, size_t size, int max_w, int max_h, GrayImage* out, const char** error) {
    pngle_t* png = pngle_new();
    if (!png) {
        *error = "out of memory";
        return false;
    }
    PngCtx ctx;
    ctx.max_w = max_w;
    ctx.max_h = max_h;
    pngle_set_user_data(png, &ctx);
    pngle_set_init_callback(png, PngInit);
    pngle_set_draw_callback(png, PngDraw);
    size_t pos = 0;
    bool ok = true;
    while (pos < size) {
        const int n = pngle_feed(png, data + pos, size - pos);
        if (n < 0) {
            *error = "broken PNG";
            ok = false;
            break;
        }
        if (n == 0) break;
        pos += static_cast<size_t>(n);
    }
    if (ok && (!ctx.ready || ctx.failed)) {
        *error = ctx.failed ? "out of memory" : "truncated PNG";
        ok = false;
    }
    if (ok && !ctx.down.Finish(out)) {
        *error = "out of memory";
        ok = false;
    }
    pngle_destroy(png);
    return ok;
}

} // namespace

GrayImage::~GrayImage() {
    heap_caps_free(px_);
}

bool GrayImage::Reset(int w, int h) {
    heap_caps_free(px_);
    px_ = static_cast<uint8_t*>(Alloc(static_cast<size_t>(w) * h));
    w_ = px_ ? w : 0;
    h_ = px_ ? h : 0;
    return px_ != nullptr;
}

ImageKind ProbeImage(const uint8_t* data, size_t size, int* w, int* h) {
    *w = *h = 0;
    if (size >= 24 && memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0 && memcmp(data + 12, "IHDR", 4) == 0) {
        *w = static_cast<int>(Be32(data + 16));
        *h = static_cast<int>(Be32(data + 20));
        return ImageKind::Png;
    }
    if (size >= 4 && data[0] == 0xFF && data[1] == 0xD8) {
        // Walk the segments to the first start-of-frame marker.
        size_t p = 2;
        while (p + 9 < size) {
            if (data[p] != 0xFF) return ImageKind::Jpeg; // size unknown
            const uint8_t m = data[p + 1];
            if (m == 0xFF) { // fill byte
                ++p;
                continue;
            }
            const size_t len = static_cast<size_t>(data[p + 2]) << 8 | data[p + 3];
            if ((m >= 0xC0 && m <= 0xCF) && m != 0xC4 && m != 0xC8 && m != 0xCC) {
                *h = data[p + 5] << 8 | data[p + 6];
                *w = data[p + 7] << 8 | data[p + 8];
                return ImageKind::Jpeg;
            }
            p += 2 + len;
        }
        return ImageKind::Jpeg;
    }
    return ImageKind::Unknown;
}

bool DecodeGray(const uint8_t* data, size_t size, int max_w, int max_h, GrayImage* out, const char** error) {
    // inkdesk: a zero target gives the scaler an empty count table that every
    // source column would then be counted into (heap overrun).
    if (max_w <= 0 || max_h <= 0) {
        *error = "invalid target size";
        return false;
    }
    int w, h;
    switch (ProbeImage(data, size, &w, &h)) {
    case ImageKind::Jpeg:
        return DecodeJpeg(data, size, max_w, max_h, out, error);
    case ImageKind::Png:
        // The IHDR size (pngle takes the same, the first chunk) sizes pngle's
        // row buffer and the scaler's tables: keep it to JPEG's 16-bit range.
        if (w <= 0 || h <= 0 || w > 65535 || h > 65535) {
            *error = "PNG size out of range";
            return false;
        }
        return DecodePng(data, size, max_w, max_h, out, error);
    default:
        *error = "not a JPEG or PNG";
        return false;
    }
}

bool PackGray4(const GrayImage& img, uint8_t* out) {
    const int w = img.width(), h = img.height();
    // Two rows of error terms (16x fixed point), one pixel of margin each side.
    auto* err = static_cast<int32_t*>(Alloc(sizeof(int32_t) * 2 * (w + 2)));
    if (!err) return false;
    memset(err, 0, sizeof(int32_t) * 2 * (w + 2));
    int32_t* cur = err + 1;
    int32_t* next = err + (w + 2) + 1;
    const size_t stride = static_cast<size_t>((w + 1) / 2);
    memset(out, 0xFF, stride * h);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = img.pixels() + static_cast<size_t>(y) * w;
        uint8_t* dst = out + stride * y;
        for (int x = 0; x < w; ++x) {
            const int32_t v = row[x] * 16 + cur[x];
            int level = (v * 15 + 255 * 8) / (255 * 16); // nearest of 16 levels
            level = std::clamp(level, 0, 15);
            const int32_t e = v - level * 17 * 16; // level*17 = its 8-bit value
            cur[x + 1] += e * 7 / 16;
            next[x - 1] += e * 3 / 16;
            next[x] += e * 5 / 16;
            next[x + 1] += e / 16;
            if (x & 1) {
                dst[x / 2] = static_cast<uint8_t>((dst[x / 2] & 0xF0) | level);
            } else {
                dst[x / 2] = static_cast<uint8_t>((level << 4) | (dst[x / 2] & 0x0F));
            }
        }
        std::swap(cur, next);
        memset(next - 1, 0, sizeof(int32_t) * (w + 2));
    }
    heap_caps_free(err);
    return true;
}
