// Host test of components/image_decode (DecodeGray): a plain white picture
// stays white to its last row and column whatever the scaling, JPEG (with
// TJpgDec's 1/2..1/8 descaling) and PNG. Usage: test_image <dir> with the
// pictures test_image.sh writes there.
#include "image_gray.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

std::vector<uint8_t> ReadFile(const std::string& path) {
    std::vector<uint8_t> data;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        uint8_t buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.insert(data.end(), buf, buf + n);
        fclose(f);
    }
    return data;
}

void CheckWhite(const std::string& dir, const char* name, int max_w, int max_h, int want_w, int want_h) {
    const std::vector<uint8_t> data = ReadFile(dir + "/" + name);
    if (data.empty()) {
        printf("FAIL %s: missing\n", name);
        ++failures;
        return;
    }
    GrayImage img;
    const char* error = "";
    if (!DecodeGray(data.data(), data.size(), max_w, max_h, &img, &error)) {
        printf("FAIL %s: %s\n", name, error);
        ++failures;
        return;
    }
    if (img.width() != want_w || img.height() != want_h) {
        printf("FAIL %s into %dx%d: %dx%d, want %dx%d\n", name, max_w, max_h, img.width(), img.height(), want_w, want_h);
        ++failures;
        return;
    }
    int darkest = 255, dx = 0, dy = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const int v = img.pixels()[y * img.width() + x];
            if (v < darkest) {
                darkest = v;
                dx = x;
                dy = y;
            }
        }
    }
    if (darkest < 240) {
        printf("FAIL %s into %dx%d: pixel %d,%d is %d (white picture)\n", name, max_w, max_h, dx, dy, darkest);
        ++failures;
        return;
    }
    printf("ok   %s into %dx%d -> %dx%d\n", name, max_w, max_h, img.width(), img.height());
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string dir = argv[1];
    // 1501x2001: a 1/2 descale leaves 750x1000 (not 751x1001).
    CheckWhite(dir, "white_1501x2001.jpg", 604, 1078, 604, 805);
    // Thumbnail sizes: 1/8 descale of 1203x1803 is 150x225.
    CheckWhite(dir, "white_1203x1803.jpg", 100, 150, 100, 149);
    CheckWhite(dir, "white_1203x1803.jpg", 150, 225, 150, 224);
    // No descale (already small), and exactly the target.
    CheckWhite(dir, "white_301x199.jpg", 604, 1078, 301, 199);
    CheckWhite(dir, "white_1501x2001.png", 604, 1078, 604, 805);
    printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
