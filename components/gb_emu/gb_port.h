#pragma once

// Inside gb_emu: what each core's C file (gb_peanut.c, gb_walnut.c) offers
// gb_emu.c. Both have the same shape; `void*` is the core's own context.

#include "gb_emu.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void* (*create)(const uint8_t* rom, size_t rom_size, GbEmuLineFn line, GbEmuErrorFn error, void* user,
                    int* error_out);
    void (*destroy)(void* core);
    int (*save_size)(void* core, size_t* size);
    void (*set_cart_ram)(void* core, uint8_t* ram, size_t size);
    void (*set_ram_written)(void* core, void (*written)(void* user));
    void (*run_frame)(void* core);
    void (*set_draw)(void* core, int draw);
    void (*set_joypad)(void* core, uint8_t active_low);
    void (*set_rtc)(void* core, const struct tm* time);
    void (*rom_name)(void* core, char out[17]);
    size_t (*state_size)(void);
    void (*save_state)(const void* core, void* out);
    void (*load_state)(void* core, const void* in);
} GbCoreOps;

extern const GbCoreOps gb_peanut_ops;
extern const GbCoreOps gb_walnut_ops;

// Allocation for the cores' contexts: internal RAM when there is room to
// spare (touched on every instruction), PSRAM otherwise (gb_emu.c).
void* gb_emu_alloc_hot(size_t size);
void gb_emu_free(void* p);

#ifdef __cplusplus
}
#endif
