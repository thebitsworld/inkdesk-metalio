// The one translation unit that compiles Peanut-GB (cores/peanut_gb, MIT) for
// Game Boy games, behind gb_port.h. Sound is not compiled in (the cores leave
// the APU to an outside library, which this firmware does not have yet).

// The CPU of the emulated machine: compiled for speed, not the firmware's -Os.
#pragma GCC optimize("O3")

#include <stdlib.h>
#include <string.h>

#include "gb_port.h"

#define PEANUT_GB_IS_LITTLE_ENDIAN 1
#define ENABLE_SOUND 0
#define ENABLE_LCD 1
#include "cores/peanut_gb/peanut_gb.h"

typedef struct {
    struct gb_s gb;
    const uint8_t* rom;
    size_t rom_size;
    uint8_t* ram;
    size_t ram_size;
    GbEmuLineFn line;
    GbEmuErrorFn error;
    void (*ram_written)(void* user);
    void* user;
    uint8_t luma[LCD_WIDTH];
} Peanut;

static Peanut* owner(struct gb_s* gb) { return (Peanut*)gb->direct.priv; }

static uint8_t rom_read(struct gb_s* gb, const uint_fast32_t addr) {
    const Peanut* p = owner(gb);
    return addr < p->rom_size ? p->rom[addr] : 0xFF;
}

static uint8_t cart_ram_read(struct gb_s* gb, const uint_fast32_t addr) {
    const Peanut* p = owner(gb);
    return p->ram && addr < p->ram_size ? p->ram[addr] : 0xFF;
}

static void cart_ram_write(struct gb_s* gb, const uint_fast32_t addr, const uint8_t value) {
    Peanut* p = owner(gb);
    if (!p->ram || addr >= p->ram_size || p->ram[addr] == value) return;
    p->ram[addr] = value;
    if (p->ram_written) p->ram_written(p->user);
}

static void core_error(struct gb_s* gb, const enum gb_error_e error, const uint16_t addr) {
    Peanut* p = owner(gb);
    if (p->error) p->error(p->user, (int)error, addr);
}

// Peanut-GB's shade in bits 1-0: 0 white .. 3 black.
static const uint8_t kShadeLuma[4] = {255, 170, 85, 0};

static void draw_line(struct gb_s* gb, const uint8_t* pixels, const uint_fast8_t line) {
    Peanut* p = owner(gb);
    for (unsigned x = 0; x < LCD_WIDTH; ++x) p->luma[x] = kShadeLuma[pixels[x] & 0x03];
    if (p->line) p->line(p->user, p->luma, line);
}

static void* create(const uint8_t* rom, size_t rom_size, GbEmuLineFn line, GbEmuErrorFn error, void* user,
                    int* error_out) {
    Peanut* p = (Peanut*)gb_emu_alloc_hot(sizeof(Peanut));
    if (!p) {
        *error_out = GB_EMU_ERR_NO_MEMORY;
        return NULL;
    }
    p->rom = rom;
    p->rom_size = rom_size;
    p->line = line;
    p->error = error;
    p->user = user;
    const enum gb_init_error_e result = gb_init(&p->gb, rom_read, cart_ram_read, cart_ram_write, core_error, p);
    if (result != GB_INIT_NO_ERROR) {
        gb_emu_free(p);
        *error_out = (int)result;
        return NULL;
    }
    gb_init_lcd(&p->gb, draw_line);
    *error_out = GB_EMU_OK;
    return p;
}

static void destroy(void* core) { gb_emu_free(core); }

static int save_size(void* core, size_t* size) { return gb_get_save_size_s(&((Peanut*)core)->gb, size); }

static void set_cart_ram(void* core, uint8_t* ram, size_t size) {
    Peanut* p = (Peanut*)core;
    p->ram = ram;
    p->ram_size = size;
}

static void set_ram_written(void* core, void (*written)(void* user)) { ((Peanut*)core)->ram_written = written; }

static void run_frame(void* core) { gb_run_frame(&((Peanut*)core)->gb); }

// The core's frame skip steered from outside: lines are drawn while
// frame_skip_count is set (the core flips it at each VBlank; this sets it
// again before every frame).
static void set_draw(void* core, int draw) {
    Peanut* p = (Peanut*)core;
    p->gb.direct.frame_skip = 1;
    p->gb.display.frame_skip_count = draw ? 1 : 0;
}

static void set_joypad(void* core, uint8_t active_low) { ((Peanut*)core)->gb.direct.joypad = active_low; }

static void set_rtc(void* core, const struct tm* time) { gb_set_rtc(&((Peanut*)core)->gb, time); }

static void rom_name(void* core, char out[17]) { gb_get_rom_name(&((Peanut*)core)->gb, out); }

static size_t state_size(void) { return sizeof(struct gb_s); }

static void save_state(const void* core, void* out) { memcpy(out, &((const Peanut*)core)->gb, sizeof(struct gb_s)); }

static void load_state(void* core, const void* in) {
    Peanut* p = (Peanut*)core;
    // The context's only pointers: the callbacks and the front end's context
    // (kept one by one: the context is too big for the stack).
    uint8_t (*rom8)(struct gb_s*, const uint_fast32_t) = p->gb.gb_rom_read;
    uint8_t (*ram_read)(struct gb_s*, const uint_fast32_t) = p->gb.gb_cart_ram_read;
    void (*ram_write)(struct gb_s*, const uint_fast32_t, const uint8_t) = p->gb.gb_cart_ram_write;
    void (*error_fn)(struct gb_s*, const enum gb_error_e, const uint16_t) = p->gb.gb_error;
    void (*serial_tx)(struct gb_s*, const uint8_t) = p->gb.gb_serial_tx;
    enum gb_serial_rx_ret_e (*serial_rx)(struct gb_s*, uint8_t*) = p->gb.gb_serial_rx;
    uint8_t (*bootrom)(struct gb_s*, const uint_fast16_t) = p->gb.gb_bootrom_read;
    void (*line_fn)(struct gb_s*, const uint8_t*, const uint_fast8_t) = p->gb.display.lcd_draw_line;
    void* priv = p->gb.direct.priv;
    memcpy(&p->gb, in, sizeof(struct gb_s));
    p->gb.gb_rom_read = rom8;
    p->gb.gb_cart_ram_read = ram_read;
    p->gb.gb_cart_ram_write = ram_write;
    p->gb.gb_error = error_fn;
    p->gb.gb_serial_tx = serial_tx;
    p->gb.gb_serial_rx = serial_rx;
    p->gb.gb_bootrom_read = bootrom;
    p->gb.display.lcd_draw_line = line_fn;
    p->gb.direct.priv = priv;
}

const GbCoreOps gb_peanut_ops = {
    create, destroy, save_size, set_cart_ram, set_ram_written, run_frame, set_draw,
    set_joypad, set_rtc, rom_name, state_size, save_state, load_state,
};
