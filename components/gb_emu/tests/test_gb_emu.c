// Host test of gb_emu (both cores) with a tiny Game Boy program this test
// assembles itself (no ROM from anywhere else): it blanks the screen, draws a
// black band over the top 8 lines, writes 0x42 to cartridge RAM and then keeps
// copying the joypad's direction bits to cartridge RAM byte 1.
// Run: bash components/gb_emu/tests/test_gb_emu.sh

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gb_emu.h"

static int failures = 0;
#define CHECK(cond, ...)                                                                                        \
    do {                                                                                                         \
        if (!(cond)) {                                                                                           \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                          \
            printf(__VA_ARGS__);                                                                                 \
            printf("\n");                                                                                        \
            ++failures;                                                                                          \
        }                                                                                                        \
    } while (0)

static uint8_t frame[GB_EMU_H][GB_EMU_W];
static int lines_drawn = 0;
static int ram_writes = 0;

static void on_line(void* user, const uint8_t* luma, unsigned line) {
    (void)user;
    if (line < GB_EMU_H) memcpy(frame[line], luma, GB_EMU_W);
    ++lines_drawn;
}

static void on_error(void* user, int error, uint16_t addr) {
    (void)user;
    printf("core error %d at %04X\n", error, addr);
    ++failures;
}

static void on_ram(void* user) {
    (void)user;
    ++ram_writes;
}

// 32 KiB ROM, MBC1 + RAM + battery, 8 KiB RAM; `color` sets the CGB flag.
static uint8_t* make_rom(int color) {
    static const uint8_t program[] = {
        0xF3,                         // DI
        0xF0, 0x44, 0xFE, 0x90, 0x20, 0xFA, // wait: LDH A,(LY); CP 144; JR NZ,wait
        0xAF, 0xE0, 0x40,             // XOR A; LDH (LCDC),A   (LCD off)
        0x21, 0x00, 0x80, 0x01, 0x00, 0x20, // LD HL,8000; LD BC,2000
        0xAF, 0x22, 0x0B, 0x78, 0xB1, 0x20, 0xF9, // clr: XOR A; LD (HL+),A; DEC BC; LD A,B; OR C; JR NZ,clr
        0x21, 0x10, 0x80, 0x06, 0x10, 0x3E, 0xFF, 0x22, 0x05, 0x20, 0xFC, // tile 1 all colour 3
        0x21, 0x00, 0x98, 0x06, 0x14, 0x3E, 0x01, 0x22, 0x05, 0x20, 0xFC, // map row 0: tile 1 x 20
        0x3E, 0xE4, 0xE0, 0x47,       // BGP = E4
        0x3E, 0x80, 0xE0, 0x68,       // BCPS = 0x80 (auto increment)
        0x3E, 0xFF, 0xE0, 0x69, 0x3E, 0x7F, 0xE0, 0x69, // colour 0 white
        0x06, 0x06, 0xAF, 0xE0, 0x69, 0x05, 0x20, 0xFB, // colours 1-3 black
        0x3E, 0x0A, 0xEA, 0x00, 0x00, // RAM enable
        0x3E, 0x42, 0xEA, 0x00, 0xA0, // (A000) = 42
        0x3E, 0x91, 0xE0, 0x40,       // LCD on
        0x3E, 0x20, 0xE0, 0x00, 0xF0, 0x00, 0xEA, 0x01, 0xA0, 0x18, 0xF5, // main: P1 dirs -> (A001)
    };
    uint8_t* rom = calloc(1, 32 * 1024);
    rom[0x100] = 0x00;
    rom[0x101] = 0xC3;
    rom[0x102] = 0x50;
    rom[0x103] = 0x01;
    memcpy(rom + 0x134, "GBEMUTEST", 9);
    rom[0x143] = color ? 0x80 : 0x00;
    rom[0x147] = 0x03;
    rom[0x148] = 0x00;
    rom[0x149] = 0x02;
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x14C; ++i) x = (uint8_t)(x - rom[i] - 1);
    rom[0x14D] = x;
    memcpy(rom + 0x150, program, sizeof(program));
    return rom;
}

static void run(GbEmu* emu, int frames, int draw) {
    for (int i = 0; i < frames; ++i) {
        gb_emu_set_draw(emu, draw);
        gb_emu_run_frame(emu);
    }
}

static void write_pgm(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P5\n%d %d\n255\n", GB_EMU_W, GB_EMU_H);
    fwrite(frame, 1, sizeof(frame), f);
    fclose(f);
}

static void test_core(int color) {
    printf("-- %s core\n", color ? "Game Boy Color (Walnut-CGB)" : "Game Boy (Peanut-GB)");
    uint8_t* rom = make_rom(color);
    int err = 99;
    GbEmu* emu = gb_emu_create(rom, 32 * 1024, on_line, on_error, NULL, &err);
    CHECK(emu && err == GB_EMU_OK, "create failed: %d", err);
    if (!emu) return;
    CHECK(gb_emu_is_color(emu) == color, "wrong core");
    char name[17];
    gb_emu_rom_name(emu, name);
    CHECK(strncmp(name, "GBEMUTEST", 9) == 0, "rom name '%s'", name);
    size_t save = 0;
    CHECK(gb_emu_save_size(emu, &save) == 0 && save == 8192, "save size %zu", save);
    uint8_t* ram = calloc(1, save);
    gb_emu_set_cart_ram(emu, ram, save);
    gb_emu_set_ram_written(emu, on_ram);

    memset(frame, 0x77, sizeof(frame));
    lines_drawn = 0;
    run(emu, 10, 0);
    CHECK(lines_drawn == 0, "lines drawn while skipping: %d", lines_drawn);
    run(emu, 1, 1);
    CHECK(lines_drawn == GB_EMU_H, "lines drawn: %d", lines_drawn);
    CHECK(frame[0][0] == 0 && frame[7][159] == 0, "band not black: %d %d", frame[0][0], frame[7][159]);
    CHECK(frame[8][0] == 255 && frame[143][80] == 255, "rest not white: %d %d", frame[8][0], frame[143][80]);
    write_pgm(color ? "/tmp/gb_emu_cgb.pgm" : "/tmp/gb_emu_dmg.pgm");

    CHECK(ram[0] == 0x42, "cart RAM[0] = %02X", ram[0]);
    CHECK(ram_writes > 0, "no RAM write callback");
    CHECK((ram[1] & 0x0F) == 0x0F, "joypad idle: %02X", ram[1]);
    gb_emu_set_buttons(emu, GB_EMU_RIGHT | GB_EMU_UP);
    run(emu, 2, 0);
    CHECK((ram[1] & 0x0F) == 0x0A, "joypad right+up: %02X", ram[1]);

    // Quick save, change things, quick load: back as saved.
    const size_t n = gb_emu_state_size(emu);
    void* state = malloc(n);
    gb_emu_save_state(emu, state);
    gb_emu_set_buttons(emu, GB_EMU_LEFT);
    run(emu, 2, 0);
    CHECK((ram[1] & 0x0F) == 0x0D, "joypad left: %02X", ram[1]);
    gb_emu_load_state(emu, state);
    gb_emu_set_buttons(emu, 0);
    run(emu, 1, 1);
    CHECK(frame[0][0] == 0 && frame[8][0] == 255, "picture after load");
    printf("state %zu bytes\n", n);

    // Speed: frames a second on this PC with every frame drawn.
    const clock_t t0 = clock();
    run(emu, 3000, 1);
    const double s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("%.0f frames/s on the host\n", s > 0 ? 3000 / s : 0.0);

    free(state);
    gb_emu_destroy(emu);
    free(ram);
    free(rom);
}

static void test_headers(void) {
    uint8_t h[0x150] = {0};
    h[0x148] = 5;
    CHECK(gb_emu_rom_size_from_header(h, sizeof(h)) == 1024 * 1024, "1 MiB code");
    h[0x148] = 9;
    CHECK(gb_emu_rom_size_from_header(h, sizeof(h)) == 0, "unknown code");
    CHECK(gb_emu_rom_size_from_header(h, 0x100) == 0, "short header");
    h[0x148] = 0;
    h[0x149] = 7;
    int err = 0;
    CHECK(gb_emu_create(h, sizeof(h), NULL, NULL, NULL, &err) == NULL && err == GB_EMU_ERR_HEADER, "bad RAM code");
    h[0x149] = 0;
    h[0x14D] = 0x12; // wrong checksum
    CHECK(gb_emu_create(h, sizeof(h), NULL, NULL, NULL, &err) == NULL && err == GB_EMU_ERR_CHECKSUM,
          "bad checksum: %d", err);
}

int main(void) {
    test_headers();
    test_core(0);
    test_core(1);
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
