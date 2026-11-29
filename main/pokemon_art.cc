#include "pokemon_art.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "metalio_bsp.h"

namespace pokemon_art {
namespace {

uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

} // namespace

std::string HeroPath(uint16_t species) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "/pokemon/heroes/%03u.bmp", static_cast<unsigned>(species));
    return std::string(METALIO_SD_MOUNT) + buf;
}

std::string SpritePath(uint16_t species) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "/pokemon/sprites/%03u.bmp", static_cast<unsigned>(species));
    return std::string(METALIO_SD_MOUNT) + buf;
}

std::string BackPath(uint16_t species) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "/pokemon/heroes/back/%03u.bmp", static_cast<unsigned>(species));
    return std::string(METALIO_SD_MOUNT) + buf;
}

static std::string Numbered(const char* dir, int n) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%02d.bmp", dir, n);
    return std::string(METALIO_SD_MOUNT) + buf;
}
std::string BadgePath(int gym) { return Numbered("/pokemon/badges/", gym); }
std::string TrainerPath(int gym) { return Numbered("/pokemon/trainers/", gym); }
std::string ClassPath(int c) { return Numbered("/pokemon/trainers/classes/", c); }

bool LoadBmp(const std::string& path, Bitmap* out, const char** error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return fail("no file");
    uint8_t head[62];
    bool ok = std::fread(head, 1, sizeof(head), f) == sizeof(head);
    if (!ok || head[0] != 'B' || head[1] != 'M') {
        std::fclose(f);
        return fail("not a BMP");
    }
    const uint32_t data_off = U32(head + 10), dib = U32(head + 14);
    const int32_t w = static_cast<int32_t>(U32(head + 18)), hraw = static_cast<int32_t>(U32(head + 22));
    const uint16_t planes = U16(head + 26), bpp = U16(head + 28);
    const uint32_t compression = U32(head + 30);
    const bool bottom_up = hraw > 0;
    const int32_t h = bottom_up ? hraw : hraw == INT32_MIN ? 0 : -hraw; // INT32_MIN has no positive: rejected below
    if (dib != 40 || planes != 1 || bpp != 1 || compression != 0 || w <= 0 || h <= 0 || w > 1024 || h > 1024 ||
        data_off < 14 + dib + 8) {
        std::fclose(f);
        return fail("not a 1-bit BMP");
    }
    // Palette: the entry that is dark is "black", whichever index it has.
    uint8_t pal[8];
    if (std::fseek(f, static_cast<long>(14 + dib), SEEK_SET) != 0 || std::fread(pal, 1, 8, f) != 8) {
        std::fclose(f);
        return fail("short palette");
    }
    auto lum = [&](int i) { return pal[i * 4] + pal[i * 4 + 1] * 2 + pal[i * 4 + 2]; }; // B + 2G + R
    const int black_index = lum(0) <= lum(1) ? 0 : 1;

    const size_t stride = static_cast<size_t>((w + 31) / 32) * 4;
    std::vector<uint8_t> row(stride);
    out->w = w;
    out->h = h;
    out->black.assign(static_cast<size_t>(w) * h, 0);
    if (std::fseek(f, static_cast<long>(data_off), SEEK_SET) != 0) {
        std::fclose(f);
        return fail("bad data offset");
    }
    for (int r = 0; r < h; ++r) {
        if (std::fread(row.data(), 1, stride, f) != stride) {
            std::fclose(f);
            return fail("short picture");
        }
        uint8_t* dst = &out->black[static_cast<size_t>(bottom_up ? h - 1 - r : r) * w];
        for (int x = 0; x < w; ++x) {
            const int bit = (row[x >> 3] >> (7 - (x & 7))) & 1;
            dst[x] = bit == black_index ? 1 : 0;
        }
    }
    std::fclose(f);
    return true;
}

void Draw(const Bitmap& bm, int x, int y, int scale, uint8_t ink) {
    metalio_panel_fill_rect(x, y, bm.w * scale, bm.h * scale, 15);
    for (int r = 0; r < bm.h; ++r) {
        const uint8_t* row = &bm.black[static_cast<size_t>(r) * bm.w];
        int c = 0;
        while (c < bm.w) {
            if (!row[c]) {
                ++c;
                continue;
            }
            int e = c;
            while (e < bm.w && row[e]) ++e; // a run of black pixels: one rectangle
            metalio_panel_fill_rect(x + c * scale, y + r * scale, (e - c) * scale, scale, ink);
            c = e;
        }
    }
}

bool BlackBounds(const Bitmap& bm, int* x, int* y, int* w, int* h) {
    int x0 = bm.w, y0 = bm.h, x1 = -1, y1 = -1;
    for (int r = 0; r < bm.h; ++r) {
        const uint8_t* row = &bm.black[static_cast<size_t>(r) * bm.w];
        for (int c = 0; c < bm.w; ++c) {
            if (!row[c]) continue;
            x0 = std::min(x0, c);
            x1 = std::max(x1, c);
            y0 = std::min(y0, r);
            y1 = std::max(y1, r);
        }
    }
    if (x1 < 0) return false;
    *x = x0;
    *y = y0;
    *w = x1 - x0 + 1;
    *h = y1 - y0 + 1;
    return true;
}

bool DrawHero(uint16_t species, int x, int y, int w, int h, int max_scale) {
    return DrawFile(HeroPath(species), x, y, w, h, max_scale);
}

bool DrawFile(const std::string& path, int x, int y, int w, int h, int max_scale, bool transparent) {
    Bitmap bm;
    if (!LoadBmp(path, &bm)) return false;
    int bx = 0, by = 0, bw = bm.w, bh = bm.h;
    BlackBounds(bm, &bx, &by, &bw, &bh);
    int scale = std::min(w / bw, h / bh);
    scale = std::max(1, std::min(scale, max_scale));
    // Only the picture's own black pixels and the white inside its bounds: the margins stay the card's.
    const int ox = x + (w - bw * scale) / 2, oy = y + (h - bh * scale) / 2;
    if (!transparent) metalio_panel_fill_rect(ox, oy, bw * scale, bh * scale, 15);
    for (int r = 0; r < bh; ++r) {
        const uint8_t* row = &bm.black[static_cast<size_t>(by + r) * bm.w + bx];
        int c = 0;
        while (c < bw) {
            if (!row[c]) {
                ++c;
                continue;
            }
            int e = c;
            while (e < bw && row[e]) ++e;
            metalio_panel_fill_rect(ox + c * scale, oy + r * scale, (e - c) * scale, scale, 0);
            c = e;
        }
    }
    return true;
}

} // namespace pokemon_art

namespace pokemon_art {
bool FileExists(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}
} // namespace pokemon_art
