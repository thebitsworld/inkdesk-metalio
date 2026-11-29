// Host test of the pulse-scan planner (display/pulse_plan.h).
// bash components/metalio_bsp/tests/test_pulse_plan.sh

#include "pulse_plan.h"

#include <stdio.h>
#include <stdlib.h>

static int failures = 0;
#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            ++failures;                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);     \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

enum { kSwing = 12 };
// The game ladder at 12 swing frames (my_waveform.c game_charges): charges 0, 2, 4, 12.
static uint8_t charge_of_gray[16];

static void build_charges(void) {
    const int charge[4] = {0, (kSwing + 3) / 6, (kSwing + 1) / 3, kSwing};
    for (int g = 0; g < 16; ++g) charge_of_gray[g] = (uint8_t)charge[(g * 3 + 7) / 15];
}

typedef struct {
    PulsePlan p;
    uint8_t* drive;
    uint8_t* has;
    uint8_t* fb; // native 4-bit framebuffer, fb_w x fb_h
    int fb_w, fb_h;
} Rig;

static Rig rig_new(int cols, int rows, int fb_w, int fb_h) {
    Rig r;
    r.p.cols = cols;
    r.p.rows = rows;
    r.p.pos = calloc((size_t)cols * rows, 1);
    r.p.target = calloc((size_t)cols * rows, 1);
    r.p.moving = calloc(rows, 1);
    r.drive = calloc((size_t)cols * rows / 4, 1);
    r.has = calloc(rows, 1);
    r.fb_w = fb_w;
    r.fb_h = fb_h;
    r.fb = calloc((size_t)fb_w * fb_h / 2, 1);
    return r;
}

static void rig_free(Rig* r) {
    free(r->p.pos);
    free(r->p.target);
    free(r->p.moving);
    free(r->drive);
    free(r->has);
    free(r->fb);
}

static void fb_set(Rig* r, int x, int y, int gray) {
    uint8_t* b = &r->fb[(size_t)y * (r->fb_w / 2) + x / 2];
    *b = (x & 1) ? (uint8_t)((*b & 0x0F) | (gray << 4)) : (uint8_t)((*b & 0xF0) | gray);
}

static int code_of(const Rig* r, int c, int row) {
    if (!r->has[row]) return 0;
    return (r->drive[(size_t)row * (r->p.cols / 4) + c / 4] >> (6 - 2 * (c & 3))) & 3;
}

static void take_all(Rig* r, int x0, int y0, bool settled) {
    pulse_plan_take(&r->p, r->fb, r->fb_w / 2, x0, y0, 0, 0, r->p.cols, r->p.rows, charge_of_gray, settled);
}

// A settled picture plans nothing.
static void test_settled(void) {
    Rig r = rig_new(8, 2, 16, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 16; ++x) fb_set(&r, x, y, (x * 5 + y) & 15);
    take_all(&r, 4, 1, true);
    CHECK(pulse_plan_scan(&r.p, r.drive, r.has) == 0, "settled picture drives");
    CHECK(!pulse_plan_moving(&r.p), "settled picture still moving");
    rig_free(&r);
}

// Black to white: one white push a scan, in the right bits, for exactly the swing.
static void test_swing_and_layout(void) {
    for (int px = 0; px < 8; ++px) {
        Rig r = rig_new(8, 3, 8, 3);
        take_all(&r, 0, 0, true); // all black
        fb_set(&r, px, 1, 15);
        take_all(&r, 0, 0, false);
        int scans = 0;
        while (pulse_plan_scan(&r.p, r.drive, r.has) > 0) {
            ++scans;
            CHECK(!r.has[0] && !r.has[2], "other rows drive");
            for (int c = 0; c < 8; ++c) {
                const int want = c == px ? (int)PULSE_PUSH_WHITE : 0;
                CHECK(code_of(&r, c, 1) == want, "px %d scan %d col %d code %d", px, scans, c, code_of(&r, c, 1));
            }
            // Pixel x sits in byte x / 4, the first one in bits 7:6.
            CHECK(r.drive[(size_t)1 * 2 + px / 4] == (uint8_t)(2u << (6 - 2 * (px & 3))), "byte layout px %d", px);
            if (scans > 100) break;
        }
        CHECK(scans == kSwing, "swing took %d scans", scans);
        CHECK(r.p.pos[1 * 8 + px] == kSwing, "charge %d", r.p.pos[1 * 8 + px]);
        CHECK(!pulse_plan_moving(&r.p), "still moving after settling");
        rig_free(&r);
    }
}

// A new picture mid-way turns the pixel round from the next scan; back at
// its level the net DC is zero.
static void test_retarget(void) {
    Rig r = rig_new(4, 1, 4, 1);
    take_all(&r, 0, 0, true); // black
    fb_set(&r, 2, 0, 15);
    take_all(&r, 0, 0, false);
    int net = 0;
    for (int i = 0; i < 5; ++i) {
        CHECK(pulse_plan_scan(&r.p, r.drive, r.has) == 1, "scan %d idle", i);
        CHECK(code_of(&r, 2, 0) == PULSE_PUSH_WHITE, "white push expected");
        ++net;
    }
    fb_set(&r, 2, 0, 0);
    take_all(&r, 0, 0, false);
    int scans = 0;
    while (pulse_plan_scan(&r.p, r.drive, r.has) > 0) {
        CHECK(code_of(&r, 2, 0) == PULSE_PUSH_BLACK, "black push expected");
        --net;
        if (++scans > 100) break;
    }
    CHECK(scans == 5, "turned round in %d scans", scans);
    CHECK(net == 0 && r.p.pos[2] == 0, "net DC %d charge %d", net, r.p.pos[2]);
    // Gray targets: dark gray (5) is 2 pushes from black, light gray (10) 2 more.
    fb_set(&r, 2, 0, 5);
    take_all(&r, 0, 0, false);
    scans = 0;
    while (pulse_plan_scan(&r.p, r.drive, r.has) > 0) ++scans;
    CHECK(scans == charge_of_gray[5], "dark gray in %d scans", scans);
    fb_set(&r, 2, 0, 10);
    take_all(&r, 0, 0, false);
    scans = 0;
    while (pulse_plan_scan(&r.p, r.drive, r.has) > 0) ++scans;
    CHECK(scans == charge_of_gray[10] - charge_of_gray[5], "light gray in %d scans", scans);
    rig_free(&r);
}

// Random pictures at random times: every pixel's net DC equals its charge
// change, so it never leaves one swing; once the pictures stop, everything
// settles within a swing.
static void test_random_dc(void) {
    srand(7);
    enum { W = 32, H = 16 };
    Rig r = rig_new(W, H, W + 4, H);
    take_all(&r, 2, 0, true); // fb all black, plan from column 2
    static int net[W * H];
    static int start[W * H];
    for (int i = 0; i < W * H; ++i) start[i] = r.p.pos[i];
    for (int step = 0; step < 4000; ++step) {
        if (rand() % 3 == 0) {
            const int x = rand() % W, y = rand() % H, w = 1 + rand() % 8, h = 1 + rand() % 6;
            for (int yy = y; yy < y + h && yy < H; ++yy)
                for (int xx = x; xx < x + w && xx < W; ++xx) fb_set(&r, xx + 2, yy, rand() % 16);
            pulse_plan_take(&r.p, r.fb, r.fb_w / 2, 2, 0, x, y, w, h, charge_of_gray, false);
        }
        pulse_plan_scan(&r.p, r.drive, r.has);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = code_of(&r, x, y);
                CHECK(c != 3, "both pushes at once");
                if (c == PULSE_PUSH_WHITE) ++net[y * W + x];
                if (c == PULSE_PUSH_BLACK) --net[y * W + x];
            }
    }
    int scans = 0;
    while (pulse_plan_scan(&r.p, r.drive, r.has) > 0) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = code_of(&r, x, y);
                if (c == PULSE_PUSH_WHITE) ++net[y * W + x];
                if (c == PULSE_PUSH_BLACK) --net[y * W + x];
            }
        if (++scans > 100) break;
    }
    CHECK(scans <= kSwing, "settling took %d scans", scans);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int i = y * W + x;
            const uint8_t byte = r.fb[(size_t)y * (r.fb_w / 2) + (x + 2) / 2];
            const int gray = ((x + 2) & 1) ? byte >> 4 : byte & 15;
            CHECK(r.p.pos[i] == charge_of_gray[gray], "pixel %d,%d off target", x, y);
            CHECK(net[i] == r.p.pos[i] - start[i], "pixel %d,%d net %d", x, y, net[i]);
            CHECK(net[i] >= -kSwing && net[i] <= kSwing, "pixel %d,%d DC %d", x, y, net[i]);
        }
    rig_free(&r);
}

// Clipping: rectangles partly outside the plan touch only what is inside.
static void test_clip(void) {
    Rig r = rig_new(8, 4, 16, 8);
    take_all(&r, 0, 0, true);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) fb_set(&r, x, y, 15);
    pulse_plan_take(&r.p, r.fb, r.fb_w / 2, 0, 0, -3, -2, 5, 4, charge_of_gray, false);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 8; ++x) {
            const bool inside = x < 2 && y < 2;
            CHECK(r.p.target[y * 8 + x] == (inside ? kSwing : 0), "clip %d,%d", x, y);
        }
    CHECK(r.p.moving[0] && r.p.moving[1] && !r.p.moving[2] && !r.p.moving[3], "moving rows");
    pulse_plan_take(&r.p, r.fb, r.fb_w / 2, 0, 0, 6, 3, 10, 10, charge_of_gray, false);
    CHECK(r.p.target[3 * 8 + 7] == kSwing && r.p.target[3 * 8 + 5] == 0, "clip far corner");
    rig_free(&r);
}

int main(void) {
    build_charges();
    test_settled();
    test_swing_and_layout();
    test_retarget();
    test_random_dc();
    test_clip();
    if (failures) {
        printf("pulse_plan: %d failures\n", failures);
        return 1;
    }
    printf("pulse_plan: all tests passed\n");
    return 0;
}
