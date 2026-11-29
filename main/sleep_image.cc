#include "sleep_image.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "image_gray.h"
#include "settings.h"

#ifdef ESP_PLATFORM
#include <esp_log.h>
#include <esp_random.h>
#define SLEEP_LOGW(...) ESP_LOGW("SleepImage", __VA_ARGS__)
#else
#include <cstdlib>
#define SLEEP_LOGW(...) ((void)0)
#endif

namespace sleep_image {
namespace {

constexpr size_t kMaxFileBytes = 8 * 1024 * 1024; // a photo straight from a phone still fits (PSRAM)

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool EndsWith(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() > n && s.compare(s.size() - n, n, tail) == 0;
}

bool IsPicture(const std::string& name) {
    if (name.empty() || name[0] == '.') return false; // macOS "._x.jpg" and hidden files
    const std::string l = Lower(name);
    return EndsWith(l, ".jpg") || EndsWith(l, ".jpeg") || EndsWith(l, ".png") || EndsWith(l, ".bmp");
}

uint32_t Random() {
#ifdef ESP_PLATFORM
    return esp_random();
#else
    return static_cast<uint32_t>(std::rand());
#endif
}

bool ReadFile(const std::string& path, std::vector<uint8_t>* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0 || static_cast<size_t>(size) > kMaxFileBytes) {
        std::fclose(f);
        return false;
    }
    out->resize(static_cast<size_t>(size));
    const size_t got = std::fread(out->data(), 1, out->size(), f);
    std::fclose(f);
    return got == out->size();
}

uint32_t U32(const uint8_t* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint8_t Luma(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
}

// Uncompressed BMP (1, 4, 8 bits with a palette; 24 and 32 bits) to gray,
// scaled down to fit max_w x max_h by averaging the source pixels each
// output pixel covers (the sleep pictures made for the X4 are BMPs).
bool DecodeBmp(const std::vector<uint8_t>& d, int max_w, int max_h, GrayImage* out) {
    if (d.size() < 54 || d[0] != 'B' || d[1] != 'M') return false;
    const uint32_t data_at = U32(&d[10]);
    const uint32_t dib = U32(&d[14]);
    if (dib < 40) return false;
    const int32_t sw = static_cast<int32_t>(U32(&d[18]));
    int32_t sh = static_cast<int32_t>(U32(&d[22]));
    const bool top_down = sh < 0;
    if (top_down) sh = -sh;
    const int bpp = U16(&d[28]);
    const uint32_t compression = U32(&d[30]);
    if (sw <= 0 || sh <= 0 || sw > 8000 || sh > 8000) return false;
    if (!(compression == 0 || (compression == 3 && bpp == 32))) return false;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) return false;
    uint8_t palette[256];
    if (bpp <= 8) {
        uint32_t colors = U32(&d[46]);
        if (colors == 0 || colors > (1u << bpp)) colors = 1u << bpp;
        const size_t pal_at = 14 + dib;
        if (pal_at + colors * 4 > d.size()) return false;
        for (uint32_t i = 0; i < 256; ++i) palette[i] = i < colors ? Luma(d[pal_at + i * 4 + 2], d[pal_at + i * 4 + 1], d[pal_at + i * 4]) : 0;
    }
    const size_t stride = ((static_cast<size_t>(sw) * bpp + 31) / 32) * 4;
    if (data_at + stride * static_cast<size_t>(sh) > d.size()) return false;

    // Output size: fit, never enlarged.
    int ow = sw, oh = sh;
    if (ow > max_w || oh > max_h) {
        if (static_cast<int64_t>(sw) * max_h > static_cast<int64_t>(sh) * max_w) {
            ow = max_w;
            oh = std::max(1, static_cast<int>(static_cast<int64_t>(sh) * max_w / sw));
        } else {
            oh = max_h;
            ow = std::max(1, static_cast<int>(static_cast<int64_t>(sw) * max_h / sh));
        }
    }
    if (!out->Reset(ow, oh)) return false;
    auto at = [&](int x, int y) -> uint8_t {
        const int row = top_down ? y : sh - 1 - y;
        const uint8_t* p = &d[data_at + stride * static_cast<size_t>(row)];
        switch (bpp) {
        case 1: return palette[(p[x >> 3] >> (7 - (x & 7))) & 1];
        case 4: return palette[(p[x >> 1] >> ((x & 1) ? 0 : 4)) & 0x0F];
        case 8: return palette[p[x]];
        case 24: return Luma(p[x * 3 + 2], p[x * 3 + 1], p[x * 3]);
        default: { // 32: BGRA, alpha over white
            const uint8_t* q = &p[x * 4];
            const uint8_t g = Luma(q[2], q[1], q[0]);
            if (compression == 0) return g; // BI_RGB: the 4th byte is unused
            const uint8_t a = q[3];
            return static_cast<uint8_t>((g * a + 255 * (255 - a)) / 255);
        }
        }
    };
    uint8_t* px = out->mutable_pixels();
    for (int oy = 0; oy < oh; ++oy) {
        const int y0 = static_cast<int>(static_cast<int64_t>(oy) * sh / oh);
        const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<int64_t>(oy + 1) * sh / oh));
        for (int ox = 0; ox < ow; ++ox) {
            const int x0 = static_cast<int>(static_cast<int64_t>(ox) * sw / ow);
            const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<int64_t>(ox + 1) * sw / ow));
            uint32_t sum = 0;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) sum += at(x, y);
            }
            px[static_cast<size_t>(oy) * ow + ox] = static_cast<uint8_t>(sum / ((y1 - y0) * (x1 - x0)));
        }
    }
    return true;
}

} // namespace

bool IsPictureName(const std::string& name) { return IsPicture(name); }

std::string FullPath(const std::string& dir) {
    std::string out = METALIO_SD_MOUNT;
    if (!dir.empty() && dir != "/") out += dir[0] == '/' ? dir : "/" + dir;
    return out;
}

namespace {

// Entries of `dir` (a full path): pictures (`folders` false) or sub-folders.
std::vector<std::string> Entries(const std::string& dir, bool folders) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue; // ".", "..", hidden, macOS "._x"
        if (!folders && !IsPicture(name)) continue;
        struct stat st = {};
        const bool is_dir = stat((dir + "/" + name).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        if (is_dir == folders) out.push_back(name);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return Lower(a) < Lower(b); });
    return out;
}

std::string ChosenDir() { return FullPath(Settings::Get().SleepDir()); }

} // namespace

std::vector<std::string> ListIn(const std::string& dir) { return Entries(FullPath(dir), false); }

std::vector<std::string> List() { return Entries(ChosenDir(), false); }

std::vector<std::string> Folders(const std::string& dir) { return Entries(FullPath(dir), true); }

std::string Pick(bool random, const std::string& chosen) {
    if (!random && !chosen.empty()) {
        struct stat st = {};
        if (stat((ChosenDir() + "/" + chosen).c_str(), &st) == 0) return chosen;
    }
    const std::vector<std::string> all = List();
    if (all.empty()) return {};
    return all[Random() % all.size()];
}

bool Draw(const std::string& name, int x, int y, int w, int h) {
    if (name.empty() || w <= 0 || h <= 0) return false;
    std::vector<uint8_t> data;
    const std::string path = ChosenDir() + "/" + name;
    if (!ReadFile(path, &data)) {
        SLEEP_LOGW("%s: not read (missing or over 8 MB)", path.c_str());
        return false;
    }
    GrayImage gray;
    const char* error = nullptr;
    bool ok = false;
    if (EndsWith(Lower(name), ".bmp")) {
        ok = DecodeBmp(data, w, h, &gray);
        if (!ok) error = "BMP not supported (compressed or 16-bit?)";
    } else {
        ok = DecodeGray(data.data(), data.size(), w, h, &gray, &error);
    }
    std::vector<uint8_t>().swap(data); // the file's memory back before packing
    if (!ok) {
        SLEEP_LOGW("%s: %s", path.c_str(), error ? error : "not decoded");
        return false;
    }
    const int gw = gray.width(), gh = gray.height();
    std::vector<uint8_t> packed(PackedGray4Size(gw, gh));
    if (!PackGray4(gray, packed.data())) return false;
    metalio_panel_fill_rect(x, y, w, h, 15);
    const int ox = x + (w - gw) / 2, oy = y + (h - gh) / 2;
    const int stride = (gw + 1) / 2;
    for (int row = 0; row < gh; ++row) {
        const uint8_t* line = &packed[static_cast<size_t>(row) * stride];
        for (int col = 0; col < gw; ++col) {
            const uint8_t v = (col & 1) ? (line[col >> 1] & 0x0F) : (line[col >> 1] >> 4);
            if (v != 15) metalio_panel_pixel(ox + col, oy + row, v);
        }
    }
    return true;
}

} // namespace sleep_image
