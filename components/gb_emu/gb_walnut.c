// The one translation unit that compiles Walnut-CGB (cores/walnut_cgb, MIT)
// for Game Boy Color games, behind gb_port.h. Its public names are renamed so
// they do not clash with Peanut-GB's in gb_peanut.c. Adapted from
// xteink-pokemon-game's src/walnut_cgb_impl.c (MIT).

// The CPU of the emulated machine: compiled for speed. At -Os it ran Pokemon
// Gold at ~61% speed on the X4 Pro; -O3 beat -O2 there.
#pragma GCC optimize("O3")

#include <stdlib.h>
#include <string.h>

#include "gb_port.h"

#define __gb_read walnut_core___gb_read
#define __gb_read16 walnut_core___gb_read16
#define __gb_read32 walnut_core___gb_read32
#define __gb_write walnut_core___gb_write
#define __gb_write16 walnut_core___gb_write16
#define __gb_write32 walnut_core___gb_write32
#define __gb_execute_cb walnut_core___gb_execute_cb
#define __gb_draw_line walnut_core___gb_draw_line
#define __gb_step_cpu walnut_core___gb_step_cpu
#define __gb_step_cpu_x walnut_core___gb_step_cpu_x
#define gb_run_frame walnut_core_gb_run_frame
#define gb_run_frame_dualfetch walnut_core_gb_run_frame_dualfetch
#define gb_get_save_size_s walnut_core_gb_get_save_size_s
#define gb_get_save_size walnut_core_gb_get_save_size
#define gb_init_serial walnut_core_gb_init_serial
#define gb_colour_hash walnut_core_gb_colour_hash
#define gb_reset walnut_core_gb_reset
#define gb_init walnut_core_gb_init
#define gb_get_rom_name walnut_core_gb_get_rom_name
#define gb_init_lcd walnut_core_gb_init_lcd
#define gb_set_bootrom walnut_core_gb_set_bootrom
#define gb_tick_rtc walnut_core_gb_tick_rtc
#define gb_set_rtc walnut_core_gb_set_rtc

#define WALNUT_GB_IS_LITTLE_ENDIAN 1
#define ENABLE_SOUND 0
#define ENABLE_LCD 1
#define WALNUT_GB_12_COLOUR 1
#define WALNUT_FULL_GBC_SUPPORT 1
#include "cores/walnut_cgb/walnut_cgb.h"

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
    // Colour index (0..63) -> brightness, for the palettes in palette_seen;
    // rebuilt when the game changes its palettes.
    uint16_t palette_seen[0x40];
    uint8_t luma_of[0x40];
    uint8_t luma_valid;
} Walnut;

static Walnut* owner(struct gb_s* gb) { return (Walnut*)gb->direct.priv; }

static uint8_t rom_read(struct gb_s* gb, const uint_fast32_t addr) {
    const Walnut* c = owner(gb);
    return addr < c->rom_size ? c->rom[addr] : 0xFF;
}

// Operand fetches read 2 or 4 ROM bytes for nearly every instruction: check
// the bound once and read them straight; only a read past the end of the
// image goes byte by byte (0xFF beyond it).
static uint16_t rom_read16(struct gb_s* gb, const uint_fast32_t addr) {
    const Walnut* c = owner(gb);
    if (addr + 2u <= c->rom_size) {
        const uint8_t* p = c->rom + addr;
        return (uint16_t)(p[0] | (p[1] << 8));
    }
    return (uint16_t)(rom_read(gb, addr) | (rom_read(gb, addr + 1) << 8));
}

static uint32_t rom_read32(struct gb_s* gb, const uint_fast32_t addr) {
    const Walnut* c = owner(gb);
    if (addr + 4u <= c->rom_size) {
        const uint8_t* p = c->rom + addr;
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }
    return (uint32_t)rom_read16(gb, addr) | ((uint32_t)rom_read16(gb, addr + 2) << 16);
}

static uint8_t cart_ram_read(struct gb_s* gb, const uint_fast32_t addr) {
    const Walnut* c = owner(gb);
    return c->ram && addr < c->ram_size ? c->ram[addr] : 0xFF;
}

static void cart_ram_write(struct gb_s* gb, const uint_fast32_t addr, const uint8_t value) {
    Walnut* c = owner(gb);
    if (!c->ram || addr >= c->ram_size || c->ram[addr] == value) return;
    c->ram[addr] = value;
    if (c->ram_written) c->ram_written(c->user);
}

static void core_error(struct gb_s* gb, const enum gb_error_e error, const uint16_t addr) {
    Walnut* c = owner(gb);
    if (c->error) c->error(c->user, (int)error, addr);
}

// Luma (0.299 R + 0.587 G + 0.114 B) of an RGB565 colour, on 0..255.
static unsigned luma565(const uint16_t rgb) {
    const unsigned r = (rgb >> 11) & 0x1F;
    const unsigned g = (rgb >> 5) & 0x3F;
    const unsigned b = rgb & 0x1F;
    return (r * 299u * 255u / 31u + g * 587u * 255u / 63u + b * 114u * 255u / 31u) / 1000u;
}

static unsigned median8(unsigned* v) {
    for (unsigned i = 1; i < 8; ++i) {
        for (unsigned k = i; k > 0 && v[k] < v[k - 1]; --k) {
            const unsigned t = v[k];
            v[k] = v[k - 1];
            v[k - 1] = t;
        }
    }
    return (v[3] + v[4]) / 2;
}

// The picture is stretched only when the background palettes span between
// these two (on 0..255): above, it already looks as the game means it (day);
// below, the game keeps the scene dark on purpose (a cave).
#define GB_MIN_SPAN 32u
#define GB_FULL_SPAN 200u
// A stretched (night) scene stays below this brightness, so it still looks dark.
#define GB_NIGHT_WHITE 190u

// The brightness of all 64 palette colours (8 background, 8 sprite palettes
// of 4). When the game dims every palette for a night scene, its colours fall
// so close together that on gray they merge: from the black point (median of
// the background palettes' darkest colours) to the white point (median of
// their lightest) they are stretched apart again, onto 0..GB_NIGHT_WHITE.
// One colour always gets one brightness, whichever palette holds it.
static void build_luma(Walnut* c, const uint16_t* palette) {
    unsigned luma[0x40];
    for (unsigned i = 0; i < 0x40; ++i) luma[i] = luma565(palette[i]);
    unsigned darkest[8], lightest[8];
    for (unsigned p = 0; p < 8; ++p) {
        darkest[p] = 255;
        lightest[p] = 0;
        for (unsigned k = 0; k < 4; ++k) {
            const unsigned l = luma[p * 4 + k];
            if (l < darkest[p]) darkest[p] = l;
            if (l > lightest[p]) lightest[p] = l;
        }
    }
    const unsigned black = median8(darkest);
    const unsigned white = median8(lightest);
    const int night = white >= black + GB_MIN_SPAN && white < black + GB_FULL_SPAN;
    for (unsigned i = 0; i < 0x40; ++i) {
        unsigned l = luma[i];
        if (night) {
            l = l <= black ? 0 : l >= white ? 255 : (l - black) * 255u / (white - black);
            l = l * GB_NIGHT_WHITE / 255u;
        }
        c->luma_of[i] = (uint8_t)l;
    }
    memcpy(c->palette_seen, palette, sizeof(c->palette_seen));
    c->luma_valid = 1;
}

// Game Boy Color pixels index the colour palettes (RGB565 in fixPalette); Game
// Boy games on this core take the Game Boy's four shades, as on Peanut-GB.
static const uint8_t kShadeLuma[4] = {255, 170, 85, 0};

static void draw_line(struct gb_s* gb, const uint8_t* pixels, const uint_fast8_t line) {
    Walnut* c = owner(gb);
    if (gb->cgb.cgbMode) {
        if (!c->luma_valid || memcmp(c->palette_seen, gb->cgb.fixPalette, sizeof(c->palette_seen)) != 0) {
            build_luma(c, gb->cgb.fixPalette);
        }
        for (unsigned x = 0; x < LCD_WIDTH; ++x) c->luma[x] = c->luma_of[pixels[x] & 0x3F];
    } else {
        for (unsigned x = 0; x < LCD_WIDTH; ++x) c->luma[x] = kShadeLuma[pixels[x] & 0x03];
    }
    if (c->line) c->line(c->user, c->luma, line);
}

static void* create(const uint8_t* rom, size_t rom_size, GbEmuLineFn line, GbEmuErrorFn error, void* user,
                    int* error_out) {
    Walnut* c = (Walnut*)gb_emu_alloc_hot(sizeof(Walnut));
    if (!c) {
        *error_out = GB_EMU_ERR_NO_MEMORY;
        return NULL;
    }
    c->rom = rom;
    c->rom_size = rom_size;
    c->line = line;
    c->error = error;
    c->user = user;
    const enum gb_init_error_e result =
        gb_init(&c->gb, rom_read, rom_read16, rom_read32, cart_ram_read, cart_ram_write, core_error, c);
    if (result != GB_INIT_NO_ERROR) {
        gb_emu_free(c);
        *error_out = (int)result;
        return NULL;
    }
    // gb_reset() leaves the colour cache unset: white until the game loads its palettes.
    for (unsigned i = 0; i < 0x40; ++i) c->gb.cgb.fixPalette[i] = 0xFFFF;
    gb_init_lcd(&c->gb, draw_line);
    *error_out = GB_EMU_OK;
    return c;
}

static void destroy(void* core) { gb_emu_free(core); }

static int save_size(void* core, size_t* size) { return gb_get_save_size_s(&((Walnut*)core)->gb, size); }

static void set_cart_ram(void* core, uint8_t* ram, size_t size) {
    Walnut* c = (Walnut*)core;
    c->ram = ram;
    c->ram_size = size;
}

static void set_ram_written(void* core, void (*written)(void* user)) { ((Walnut*)core)->ram_written = written; }

static void run_frame(void* core) { gb_run_frame_dualfetch(&((Walnut*)core)->gb); }

static void set_draw(void* core, int draw) {
    Walnut* c = (Walnut*)core;
    c->gb.direct.frame_skip = 1;
    c->gb.display.frame_skip_count = draw ? 1 : 0;
}

static void set_joypad(void* core, uint8_t active_low) { ((Walnut*)core)->gb.direct.joypad = active_low; }

static void set_rtc(void* core, const struct tm* time) { gb_set_rtc(&((Walnut*)core)->gb, time); }

static void rom_name(void* core, char out[17]) { gb_get_rom_name(&((Walnut*)core)->gb, out); }

static size_t state_size(void) { return sizeof(struct gb_s); }

static void save_state(const void* core, void* out) { memcpy(out, &((const Walnut*)core)->gb, sizeof(struct gb_s)); }

static void load_state(void* core, const void* in) {
    Walnut* c = (Walnut*)core;
    // The context's only pointers: the callbacks and the front end's context
    // (kept one by one: the context, ~50 KB, is too big for the stack).
    uint8_t (*rom8)(struct gb_s*, const uint_fast32_t) = c->gb.gb_rom_read;
    uint16_t (*rom16)(struct gb_s*, const uint_fast32_t) = c->gb.gb_rom_read_16bit;
    uint32_t (*rom32)(struct gb_s*, const uint_fast32_t) = c->gb.gb_rom_read_32bit;
    uint8_t (*ram_read)(struct gb_s*, const uint_fast32_t) = c->gb.gb_cart_ram_read;
    void (*ram_write)(struct gb_s*, const uint_fast32_t, const uint8_t) = c->gb.gb_cart_ram_write;
    void (*error_fn)(struct gb_s*, const enum gb_error_e, const uint16_t) = c->gb.gb_error;
    void (*serial_tx)(struct gb_s*, const uint8_t) = c->gb.gb_serial_tx;
    enum gb_serial_rx_ret_e (*serial_rx)(struct gb_s*, uint8_t*) = c->gb.gb_serial_rx;
    uint8_t (*bootrom)(struct gb_s*, const uint_fast16_t) = c->gb.gb_bootrom_read;
    void (*line_fn)(struct gb_s*, const uint8_t*, const uint_fast8_t) = c->gb.display.lcd_draw_line;
    void* priv = c->gb.direct.priv;
    memcpy(&c->gb, in, sizeof(struct gb_s));
    c->gb.gb_rom_read = rom8;
    c->gb.gb_rom_read_16bit = rom16;
    c->gb.gb_rom_read_32bit = rom32;
    c->gb.gb_cart_ram_read = ram_read;
    c->gb.gb_cart_ram_write = ram_write;
    c->gb.gb_error = error_fn;
    c->gb.gb_serial_tx = serial_tx;
    c->gb.gb_serial_rx = serial_rx;
    c->gb.gb_bootrom_read = bootrom;
    c->gb.display.lcd_draw_line = line_fn;
    c->gb.direct.priv = priv;
    c->luma_valid = 0;
}

const GbCoreOps gb_walnut_ops = {
    create, destroy, save_size, set_cart_ram, set_ram_written, run_frame, set_draw,
    set_joypad, set_rtc, rom_name, state_size, save_state, load_state,
};
