#pragma once
// inkdesk: fast game scan ("screen stage 2"). One panel scan per call that
// pushes every pixel of one area at most one step toward its newest target
// (pulse_plan.h), fed straight to the LCD peripheral instead of EPDiy's
// waveform loop. metalio_bsp.cc runs it (metalio_panel_pulse_*): it owns the
// panel mutex, the TPS65185 rails and the scan pacing; this file owns the
// per-pixel state and the line source.
//
// Threads: pulse_scan_take/_sync/_plan/_moving/_close lock the engine's own
// mutex (the drawer posts pictures while the scanner plans). _start/_wait
// run under the panel mutex with epd_set_mode(1) on.

#include <stdbool.h>
#include <stdint.h>

#include "epdiy.h" // EpdRect

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Sets the engine up for a native area (its x is widened to whole bytes of
 * the panel line). `charge_of_gray` maps a framebuffer gray to its ladder
 * charge. Allocates the per-pixel state (PSRAM) and two drive frames
 * (internal RAM if there is room). False without memory.
 */
bool pulse_scan_open(EpdRect area, const uint8_t charge_of_gray[16]);
void pulse_scan_close(void);
bool pulse_scan_is_open(void);
/** The native area the engine covers (widened), zero size when closed. */
EpdRect pulse_scan_area(void);

/**
 * New picture for a native rectangle (clipped to the area) from the native
 * 4-bit framebuffer (stride `fb_stride` bytes). With `settled` the panel
 * already shows it (a full refresh just drew it).
 */
void pulse_scan_take(const uint8_t* fb, int fb_stride, EpdRect rect, bool settled);

/** Plans the next scan into drive frame `buf` (0 or 1); returns the rows that drive (0: nothing to do). */
int pulse_scan_plan(int buf);
/** Some pixel is still away from its target. */
bool pulse_scan_moving(void);

/** Starts one scan of drive frame `buf` (planned before). */
void pulse_scan_start(int buf);
/** Waits for the scan; false if it stalled (aborted). */
bool pulse_scan_wait(void);

/** True if the drive frames sit in PSRAM (no room inside). */
bool pulse_scan_drive_in_psram(void);

#ifdef __cplusplus
}
#endif
