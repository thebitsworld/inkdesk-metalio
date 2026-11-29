#pragma once

// The Game Boy screen's layout and pixel rules, kept free of the device so
// the host test (components/gb_emu/tests/test_gb_layout.cc) can check them:
// where the picture and the touch buttons are, which buttons a finger
// presses, Game Boy brightness to panel grays, and the changed part of a frame.
//
// Portrait 684 x 1216: status line, a title strip with the Menu button, the
// picture 160 x 144 at 4x (640 x 576) centred, then the D-pad at the left,
// B and A at the right and Select / Start between them at the bottom.

#include <cstdint>
#include <cstdlib>

#include "gb_emu.h"

namespace gb {

constexpr int kScreenW = 684;
constexpr int kScale = 4;
constexpr int kGameW = GB_EMU_W * kScale; // 640
constexpr int kGameH = GB_EMU_H * kScale; // 576
constexpr int kGameX = (kScreenW - kGameW) / 2; // 22
constexpr int kGameY = 146; // even: two panel pixels a framebuffer byte (gb_screen.cc)
constexpr int kControlsY = kGameY + kGameH; // 722

struct Box {
    int x, y, w, h;
    bool Hit(int px, int py, int slop = 0) const {
        return px >= x - slop && px < x + w + slop && py >= y - slop && py < y + h + slop;
    }
};

constexpr Box kMenuButton{kScreenW - 32 - 170, 62, 170, 66};
// The D-pad: a cross of three 104 px squares a side, centred here.
constexpr int kPadCx = 180, kPadCy = 912, kPadArm = 104;
constexpr int kPadReach = 190;  // a touch this far from the centre (square) still steers
constexpr int kPadDeadZone = 22; // the middle presses nothing
constexpr int kACx = 590, kACy = 860, kBCx = 456, kBCy = 950, kRoundR = 62, kRoundReach = 84;
constexpr Box kSelectButton{196, 1112, 134, 54};
constexpr Box kStartButton{354, 1112, 134, 54};

/** Game Boy buttons (GB_EMU_* bits) under one finger at logical x, y. */
inline uint8_t ButtonsAt(int x, int y) {
    const int dx = x - kPadCx, dy = y - kPadCy;
    if (std::abs(dx) <= kPadReach && std::abs(dy) <= kPadReach) {
        uint8_t b = 0;
        // Within ~68 degrees of an axis: that direction; between two axes both (diagonals).
        if (std::abs(dx) > kPadDeadZone && std::abs(dx) * 5 > std::abs(dy) * 2) b |= dx > 0 ? GB_EMU_RIGHT : GB_EMU_LEFT;
        if (std::abs(dy) > kPadDeadZone && std::abs(dy) * 5 > std::abs(dx) * 2) b |= dy > 0 ? GB_EMU_DOWN : GB_EMU_UP;
        return b;
    }
    const int ax = x - kACx, ay = y - kACy, bx = x - kBCx, by = y - kBCy;
    const int da = ax * ax + ay * ay, db = bx * bx + by * by;
    constexpr int kReach2 = kRoundReach * kRoundReach;
    if (da <= kReach2 || db <= kReach2) return da <= db ? GB_EMU_A : GB_EMU_B;
    if (kSelectButton.Hit(x, y, 18)) return GB_EMU_SELECT;
    if (kStartButton.Hit(x, y, 18)) return GB_EMU_START;
    return 0;
}

// Gray levels the fast game refresh draws (gray 0 black .. 15 white). The
// Game Boy's four shades land exactly on them; Game Boy Color brightness in
// between is dithered (4 x 4 ordered, inside each 4 x 4 block a Game Boy
// pixel covers). Four levels suit a fast waveform with few grays; with more
// levels the dither gets finer on its own.
constexpr int kGrayLevels = 4;

constexpr uint8_t kBayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

/**
 * Panel gray (0..15) of brightness `luma` (0 black .. 255 white) at sub-pixel
 * i, j (0..3) of its block, on `levels` evenly spaced grays. With 2 levels
 * (black and white only, Settings "Kiểu hình game: Đen trắng chấm") the
 * Game Boy's grays become dot patterns: 170 -> 10 of 16 dots white, 85 -> 5.
 */
inline uint8_t GrayOf(uint8_t luma, int i, int j, int levels = kGrayLevels) {
    const int v = luma * (levels - 1) * 16 / 255; // level in 1/16 steps
    int level = v >> 4;
    if ((v & 15) > kBayer4[j & 3][i & 3]) ++level;
    if (level > levels - 1) level = levels - 1;
    return static_cast<uint8_t>(level * 15 / (levels - 1));
}

/**
 * The part of `now` that differs from `before` (Game Boy pixels, x1 / y1
 * past the end). False when nothing changed.
 */
inline bool ChangedBox(const uint8_t* now, const uint8_t* before, int* x0, int* y0, int* x1, int* y1) {
    int top = -1, bottom = -1, left = GB_EMU_W, right = 0;
    for (int y = 0; y < GB_EMU_H; ++y) {
        const uint8_t* a = now + y * GB_EMU_W;
        const uint8_t* b = before + y * GB_EMU_W;
        int l = 0;
        while (l < GB_EMU_W && a[l] == b[l]) ++l;
        if (l == GB_EMU_W) continue;
        int r = GB_EMU_W - 1;
        while (r > l && a[r] == b[r]) --r;
        if (top < 0) top = y;
        bottom = y;
        if (l < left) left = l;
        if (r + 1 > right) right = r + 1;
    }
    if (top < 0) return false;
    *x0 = left;
    *x1 = right;
    *y0 = top;
    *y1 = bottom + 1;
    return true;
}

} // namespace gb
