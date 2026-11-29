// Host test of main/gb_layout.h: touch buttons, gray levels, changed box.
// Run: bash components/gb_emu/tests/test_gb_emu.sh (builds this too).
#include <cstdio>
#include <cstring>

#include "gb_layout.h"

static int failures = 0;
#define CHECK(c, ...)                              \
    do {                                           \
        if (!(c)) {                                \
            printf("FAIL line %d: ", __LINE__);    \
            printf(__VA_ARGS__);                   \
            printf("\n");                          \
            ++failures;                            \
        }                                          \
    } while (0)

int main() {
    using namespace gb;
    // Buttons.
    CHECK(ButtonsAt(kPadCx, kPadCy) == 0, "pad centre");
    CHECK(ButtonsAt(kPadCx + 120, kPadCy) == GB_EMU_RIGHT, "right");
    CHECK(ButtonsAt(kPadCx - 120, kPadCy + 10) == GB_EMU_LEFT, "left");
    CHECK(ButtonsAt(kPadCx, kPadCy - 120) == GB_EMU_UP, "up");
    CHECK(ButtonsAt(kPadCx + 5, kPadCy + 150) == GB_EMU_DOWN, "down");
    CHECK(ButtonsAt(kPadCx + 100, kPadCy + 100) == (GB_EMU_RIGHT | GB_EMU_DOWN), "diagonal");
    CHECK(ButtonsAt(kACx, kACy) == GB_EMU_A, "A");
    CHECK(ButtonsAt(kBCx, kBCy) == GB_EMU_B, "B");
    CHECK(ButtonsAt(kSelectButton.x + 10, kSelectButton.y + 10) == GB_EMU_SELECT, "select");
    CHECK(ButtonsAt(kStartButton.x + 10, kStartButton.y + 10) == GB_EMU_START, "start");
    CHECK(ButtonsAt(kGameX + 300, kGameY + 300) == 0, "picture");
    CHECK(ButtonsAt(300, 1300) == 0, "touch key row");
    // Layout fits.
    CHECK(kGameX >= 0 && kGameX + kGameW <= kScreenW && kGameY % 2 == 0, "picture placement");
    CHECK(kPadCy - kPadArm * 3 / 2 > kControlsY && kStartButton.y + kStartButton.h < 1216 - 30, "controls fit");
    // Grays: Game Boy shades exact, no dither.
    const uint8_t shades[4][2] = {{255, 15}, {170, 10}, {85, 5}, {0, 0}};
    for (const auto& s : shades) {
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) CHECK(GrayOf(s[0], i, j) == s[1], "shade %d at %d,%d: %d", s[0], i, j, GrayOf(s[0], i, j));
        }
    }
    // In between: a mix of the two neighbours whose mean follows the brightness.
    for (int l = 0; l < 256; l += 5) {
        int sum = 0;
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                const int g = GrayOf(static_cast<uint8_t>(l), i, j);
                CHECK(g == 0 || g == 5 || g == 10 || g == 15, "level %d", g);
                sum += g;
            }
        }
        const double mean = sum / 16.0 * 255.0 / 15.0;
        CHECK(mean > l - 14 && mean < l + 14, "luma %d mean %.1f", l, mean);
    }
    // Changed box.
    static uint8_t a[GB_EMU_W * GB_EMU_H], b[GB_EMU_W * GB_EMU_H];
    memset(a, 255, sizeof(a));
    memset(b, 255, sizeof(b));
    int x0, y0, x1, y1;
    CHECK(!ChangedBox(a, b, &x0, &y0, &x1, &y1), "no change");
    a[10 * GB_EMU_W + 20] = 0;
    a[30 * GB_EMU_W + 5] = 0;
    CHECK(ChangedBox(a, b, &x0, &y0, &x1, &y1) && x0 == 5 && x1 == 21 && y0 == 10 && y1 == 31, "box %d %d %d %d", x0,
          y0, x1, y1);
    printf(failures ? "%d FAILED\n" : "layout: all passed\n", failures);
    return failures ? 1 : 0;
}
