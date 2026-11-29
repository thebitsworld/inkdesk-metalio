#pragma once

// The Game Boy and Game Boy Color emulator cores behind one opaque handle.
// Game Boy games run on Peanut-GB (cores/peanut_gb, MIT), Game Boy Color
// games (header byte 0x143 bit 7) on Walnut-CGB (cores/walnut_cgb, MIT). The
// two cores share struct and symbol names, so each is compiled alone in its
// own C file (gb_peanut.c, gb_walnut.c) and nothing else includes them.
//
// Threading: a handle is used by one task at a time (the emulator task); the
// front end pauses that task before it saves or loads a state.

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GB_EMU_W 160
#define GB_EMU_H 144
// One emulated frame: 70224 cycles at 4194304 Hz (59.7275 frames a second).
#define GB_EMU_FRAME_US 16743

// Joypad bits (a set bit is a button held), as Gamepad::Button in main/gamepad.h.
enum {
    GB_EMU_RIGHT = 1 << 0,
    GB_EMU_LEFT = 1 << 1,
    GB_EMU_UP = 1 << 2,
    GB_EMU_DOWN = 1 << 3,
    GB_EMU_A = 1 << 4,
    GB_EMU_B = 1 << 5,
    GB_EMU_SELECT = 1 << 6,
    GB_EMU_START = 1 << 7,
};

// Errors from gb_emu_create (besides the cores' own gb_init_error_e: 1
// unsupported cartridge, 2 bad header checksum).
enum {
    GB_EMU_OK = 0,
    GB_EMU_ERR_CARTRIDGE = 1,
    GB_EMU_ERR_CHECKSUM = 2,
    GB_EMU_ERR_NO_MEMORY = -1,
    GB_EMU_ERR_HEADER = -2, // ROM too small, or a ROM / RAM size code the cores do not know
};

typedef struct GbEmu GbEmu;

// One finished line of 160 pixels as brightness, 0 black .. 255 white. Game
// Boy shades come as 255, 170, 85, 0; Game Boy Color colours as their luma.
typedef void (*GbEmuLineFn)(void* user, const uint8_t* luma, unsigned line);
// The core hit an error it cannot run past (gb_error_e code, address).
typedef void (*GbEmuErrorFn)(void* user, int error, uint16_t addr);

// The ROM size its header declares (0x148), 0 for a code the cores do not know.
size_t gb_emu_rom_size_from_header(const uint8_t* header, size_t len);
// True when the header (at least 0x150 bytes) asks for Game Boy Color.
int gb_emu_header_is_color(const uint8_t* header, size_t len);

// Starts a core on `rom` (kept by the caller for the handle's lifetime).
// Returns NULL with *error set (GB_EMU_ERR_*).
GbEmu* gb_emu_create(const uint8_t* rom, size_t rom_size, GbEmuLineFn line, GbEmuErrorFn error, void* user,
                     int* error_out);
void gb_emu_destroy(GbEmu* emu);

// The cartridge RAM the game needs (0 for none); negative if unknown.
int gb_emu_save_size(GbEmu* emu, size_t* size);
// The cartridge RAM buffer (kept by the caller, `size` bytes).
void gb_emu_set_cart_ram(GbEmu* emu, uint8_t* ram, size_t size);
// Called (in the emulator task) when the game changes a byte of cartridge RAM.
void gb_emu_set_ram_written(GbEmu* emu, void (*written)(void* user));

void gb_emu_run_frame(GbEmu* emu);
// Whether the next frame's lines are drawn (sent to the line callback); a
// frame that is not drawn still runs in full.
void gb_emu_set_draw(GbEmu* emu, int draw);
// Buttons held (GB_EMU_* bits).
void gb_emu_set_buttons(GbEmu* emu, uint8_t held);
// The MBC3 clock (games with a real-time clock).
void gb_emu_set_rtc(GbEmu* emu, const struct tm* time);
// The ROM's title, up to 16 characters and a terminator.
void gb_emu_rom_name(GbEmu* emu, char out[17]);
// True when the game runs on the Game Boy Color core.
int gb_emu_is_color(const GbEmu* emu);

// A saved state is the core's whole context; its pointers are put back on load.
size_t gb_emu_state_size(const GbEmu* emu);
void gb_emu_save_state(const GbEmu* emu, void* out);
void gb_emu_load_state(GbEmu* emu, const void* in);

#ifdef __cplusplus
}
#endif
