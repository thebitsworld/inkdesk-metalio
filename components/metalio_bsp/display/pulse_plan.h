#pragma once
// inkdesk: per-pixel pulse planner for the fast game scan (pulse_scan.c,
// ROADMAP "screen stage 2"; the idea of InkBoy / PaperBoy).
//
// EPDiy drives a picture with a waveform: every changed pixel walks the whole
// way to its new level (12 scans for METALIO_REFRESH_GAME) before the next
// picture may start. The planner instead keeps, for every pixel of the game
// area, the charge it has now and the charge its newest picture wants, and
// gives each pixel away from its target ONE push toward it per scan. A new
// picture can arrive before the last one settled: pixels simply turn toward
// the new target, so motion shows up from the very next scan.
//
// Charges use the same ladder as METALIO_REFRESH_GAME (my_waveform.c
// game_build): 0 black .. CONFIG_METALIO_GAME_SWING_FRAMES white, a white push
// adds one, a black push takes one. A pixel's charge never leaves the ladder,
// so the net DC any pixel collects stays within one full swing, and returning
// to a level returns it to zero, as with the waveform.
//
// Plain C without ESP-IDF so the host test (components/metalio_bsp/tests)
// builds it with gcc.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

// Drive codes of the panel line (lut.h): 1 pushes black, 2 pushes white.
#define PULSE_PUSH_BLACK 1u
#define PULSE_PUSH_WHITE 2u

typedef struct {
    int cols;         // pixels a row, a multiple of 4
    int rows;
    uint8_t* pos;     // rows * cols: charge now
    uint8_t* target;  // rows * cols: charge the newest picture wants
    uint8_t* moving;  // rows: the row may hold pixels away from their target
} PulsePlan;

// Byte layout of a panel line on the ESP32-S31 (render_context.c
// epd_populate_line_mask): pixel x is byte x / 4, the first pixel in bits 7:6.
static inline uint8_t pulse_code_at(uint8_t code, int i) {
    return (uint8_t)(code << (6 - 2 * i));
}

/**
 * Plans one scan. Every pixel away from its target gets one push toward it
 * and its charge moves one step. `drive` gets rows * cols / 4 bytes (rows
 * that drive nothing are left as they were), `has[r]` says whether row r
 * drives anything. A row whose pixels all sit on target stops being planned
 * until new targets reach it. Returns how many rows drive.
 */
static inline int pulse_plan_scan(PulsePlan* p, uint8_t* drive, uint8_t* has) {
    const int row_bytes = p->cols / 4;
    int driving = 0;
    for (int r = 0; r < p->rows; ++r) {
        if (!p->moving[r]) {
            has[r] = 0;
            continue;
        }
        uint8_t* pos = p->pos + (size_t)r * p->cols;
        const uint8_t* tgt = p->target + (size_t)r * p->cols;
        uint8_t* out = drive + (size_t)r * row_bytes;
        bool any = false;
        for (int b = 0; b < row_bytes; ++b, pos += 4, tgt += 4) {
            uint32_t pw, tw;
            memcpy(&pw, pos, 4);
            memcpy(&tw, tgt, 4);
            if (pw == tw) { // the common case: four settled pixels
                out[b] = 0;
                continue;
            }
            uint8_t code = 0;
            for (int i = 0; i < 4; ++i) {
                if (pos[i] < tgt[i]) {
                    ++pos[i];
                    code |= pulse_code_at(PULSE_PUSH_WHITE, i);
                } else if (pos[i] > tgt[i]) {
                    --pos[i];
                    code |= pulse_code_at(PULSE_PUSH_BLACK, i);
                }
            }
            out[b] = code;
            any = true;
        }
        has[r] = any ? 1 : 0;
        if (any) {
            ++driving;
        } else {
            p->moving[r] = 0;
        }
    }
    return driving;
}

/**
 * New targets for a rectangle of the plan (plan coordinates, clipped) from a
 * native 4-bit framebuffer: pixel (fx, fy) is byte fy * fb_stride + fx / 2,
 * the odd pixel in the high nibble, gray 0 black .. 15 white. Plan pixel
 * (c, r) is framebuffer pixel (fb_x0 + c, fb_y0 + r). `charge_of_gray` maps
 * a gray to its ladder charge. With `settled` the pixels are taken as
 * already showing that picture (after a full refresh of the area): charge
 * now = target, nothing to drive.
 */
static inline void pulse_plan_take(PulsePlan* p, const uint8_t* fb, int fb_stride, int fb_x0, int fb_y0, int x,
                                   int y, int w, int h, const uint8_t charge_of_gray[16], bool settled) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > p->cols) w = p->cols - x;
    if (y + h > p->rows) h = p->rows - y;
    if (w <= 0 || h <= 0) return;
    for (int r = y; r < y + h; ++r) {
        const uint8_t* line = fb + (size_t)(fb_y0 + r) * fb_stride;
        uint8_t* tgt = p->target + (size_t)r * p->cols;
        uint8_t* pos = p->pos + (size_t)r * p->cols;
        bool changed = false;
        for (int c = x; c < x + w; ++c) {
            const int fx = fb_x0 + c;
            const uint8_t byte = line[fx / 2];
            const uint8_t gray = (fx & 1) ? (uint8_t)(byte >> 4) : (uint8_t)(byte & 0x0F);
            const uint8_t charge = charge_of_gray[gray];
            if (settled) {
                pos[c] = charge;
            } else if (pos[c] != charge) {
                changed = true;
            }
            tgt[c] = charge;
        }
        if (changed) p->moving[r] = 1;
    }
}

/** Some row may still hold a pixel away from its target. */
static inline bool pulse_plan_moving(const PulsePlan* p) {
    for (int r = 0; r < p->rows; ++r) {
        if (p->moving[r]) return true;
    }
    return false;
}

#ifdef __cplusplus
}
#endif
