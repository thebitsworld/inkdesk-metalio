// gb_emu.h: picks the core for a ROM and forwards to it (gb_port.h).

#include <stdlib.h>
#include <string.h>

#include "gb_port.h"

#ifdef GB_EMU_HOST
#define gb_alloc_internal(size) calloc(1, (size))
#define gb_alloc_spiram(size) NULL
#define gb_free_any(p) free(p)
#else
#include <esp_heap_caps.h>
// Internal RAM left for the rest of the firmware with a context there.
#define GB_INTERNAL_RESERVE (64 * 1024)
static void* gb_alloc_internal(size_t size) {
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (largest < size || free_internal < size + GB_INTERNAL_RESERVE) return NULL;
    return heap_caps_calloc(1, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
#define gb_alloc_spiram(size) heap_caps_calloc(1, (size), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define gb_free_any(p) heap_caps_free(p)
#endif

void* gb_emu_alloc_hot(size_t size) {
    void* p = gb_alloc_internal(size);
    if (!p) p = gb_alloc_spiram(size);
    return p;
}

void gb_emu_free(void* p) {
    if (p) gb_free_any(p);
}

struct GbEmu {
    const GbCoreOps* ops;
    void* core;
};

size_t gb_emu_rom_size_from_header(const uint8_t* header, size_t len) {
    if (!header || len < 0x150) return 0;
    const uint8_t code = header[0x148];
    if (code > 8) return 0; // both cores' bank tables stop at 8 (8 MiB)
    return (size_t)(32 * 1024) << code;
}

int gb_emu_header_is_color(const uint8_t* header, size_t len) {
    return header && len >= 0x150 && (header[0x143] & 0x80) != 0;
}

GbEmu* gb_emu_create(const uint8_t* rom, size_t rom_size, GbEmuLineFn line, GbEmuErrorFn error, void* user,
                     int* error_out) {
    int err = GB_EMU_OK;
    // The cores index their tables with these header bytes unchecked.
    if (gb_emu_rom_size_from_header(rom, rom_size) == 0 || rom[0x149] > 5) {
        if (error_out) *error_out = GB_EMU_ERR_HEADER;
        return NULL;
    }
    GbEmu* emu = (GbEmu*)calloc(1, sizeof(GbEmu));
    if (!emu) {
        if (error_out) *error_out = GB_EMU_ERR_NO_MEMORY;
        return NULL;
    }
    emu->ops = gb_emu_header_is_color(rom, rom_size) ? &gb_walnut_ops : &gb_peanut_ops;
    emu->core = emu->ops->create(rom, rom_size, line, error, user, &err);
    if (!emu->core) {
        free(emu);
        if (error_out) *error_out = err ? err : GB_EMU_ERR_NO_MEMORY;
        return NULL;
    }
    if (error_out) *error_out = GB_EMU_OK;
    return emu;
}

void gb_emu_destroy(GbEmu* emu) {
    if (!emu) return;
    emu->ops->destroy(emu->core);
    free(emu);
}

int gb_emu_save_size(GbEmu* emu, size_t* size) { return emu->ops->save_size(emu->core, size); }

void gb_emu_set_cart_ram(GbEmu* emu, uint8_t* ram, size_t size) { emu->ops->set_cart_ram(emu->core, ram, size); }

void gb_emu_set_ram_written(GbEmu* emu, void (*written)(void* user)) {
    emu->ops->set_ram_written(emu->core, written);
}

void gb_emu_run_frame(GbEmu* emu) { emu->ops->run_frame(emu->core); }

void gb_emu_set_draw(GbEmu* emu, int draw) { emu->ops->set_draw(emu->core, draw); }

void gb_emu_set_buttons(GbEmu* emu, uint8_t held) {
    // The Game Boy's joypad byte, active low: A B Select Start Right Left Up Down from bit 0.
    uint8_t pressed = 0;
    if (held & GB_EMU_A) pressed |= 0x01;
    if (held & GB_EMU_B) pressed |= 0x02;
    if (held & GB_EMU_SELECT) pressed |= 0x04;
    if (held & GB_EMU_START) pressed |= 0x08;
    if (held & GB_EMU_RIGHT) pressed |= 0x10;
    if (held & GB_EMU_LEFT) pressed |= 0x20;
    if (held & GB_EMU_UP) pressed |= 0x40;
    if (held & GB_EMU_DOWN) pressed |= 0x80;
    // Opposite directions at once confuse some games (a thumb across the D-pad): neither.
    if ((pressed & 0x30) == 0x30) pressed &= (uint8_t)~0x30;
    if ((pressed & 0xC0) == 0xC0) pressed &= (uint8_t)~0xC0;
    emu->ops->set_joypad(emu->core, (uint8_t)~pressed);
}

void gb_emu_set_rtc(GbEmu* emu, const struct tm* time) { emu->ops->set_rtc(emu->core, time); }

void gb_emu_rom_name(GbEmu* emu, char out[17]) {
    memset(out, 0, 17);
    emu->ops->rom_name(emu->core, out);
    out[16] = '\0';
}

int gb_emu_is_color(const GbEmu* emu) { return emu->ops == &gb_walnut_ops; }

size_t gb_emu_state_size(const GbEmu* emu) { return emu->ops->state_size(); }

void gb_emu_save_state(const GbEmu* emu, void* out) { emu->ops->save_state(emu->core, out); }

void gb_emu_load_state(GbEmu* emu, const void* in) { emu->ops->load_state(emu->core, in); }
