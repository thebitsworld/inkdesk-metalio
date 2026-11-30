#pragma once

// Public entry points of the Metalio E-INK4 Plus BSP.
//
// The panel is an ED047TC2-class 4.7" EPD, native 1216x684 landscape, driven by
// the vendor's EPDiy port. inkdesk uses it in logical portrait (684x1216,
// USB at the bottom), the same orientation the touch driver reports.
// Lower-level vendor APIs (metalio_touch.h, metalio_keys.h, frontlight.h,
// bq27220_gauge.h, ...) stay available for code that needs them.
//
// This header deliberately does not include epdiy.h: EPDiy's EpdGlyph/EpdFont
// types clash with CrossInk's EpdFont library, which the reader uses.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <esp_err.h>

#ifdef __cplusplus
extern "C" {
#endif

#define METALIO_LOGICAL_W 684
#define METALIO_LOGICAL_H 1216

typedef struct {
    bool epd;     // TPS65185 powered up and the panel driver is ready
    bool touch;   // FT6336U answered
    bool keys;    // TCA9555 key scan running
    bool gauge;   // BQ27220 fuel gauge answered
    bool rtc;     // PCF8563 answered
    bool accel;   // SC7A20H answered
} metalio_bsp_status_t;

/**
 * Bring up the board in the vendor's order: panel, (touch firmware check),
 * charger and gauge, frontlight, RTC, accelerometer, touch, vibration, keys.
 * Needs NVS initialised first (frontlight and charger settings live there).
 * Then the VCOM read from the Bluetooth chip in the background. Audio stays
 * off until metalio_audio_open().
 */
esp_err_t metalio_bsp_init(void);

metalio_bsp_status_t metalio_bsp_status(void);

// ---- Panel -----------------------------------------------------------------

typedef enum {
    // Whole screen: flash the panel clear, then draw with GC16; removes ghosting (~1.5 s).
    // With metalio_panel_refresh_area: that area only, one black/white flash
    // cycle then GC16 from white (~0.9 s), the cleaning step for
    // METALIO_REFRESH_GAME and the pulse scan.
    METALIO_REFRESH_CLEAN,
    METALIO_REFRESH_FULL,  // full GC16 update of every pixel
    METALIO_REFRESH_GRAY,  // GL16 over every pixel (text pages; vendor "Clear" reading profile)
    METALIO_REFRESH_FAST,  // DU black/white update of changed pixels (touch feedback)
    // Game picture (Game Boy area): changed pixels only, four levels. Grays are
    // binned 0-2 black, 3-7 dark gray (use 0x5), 8-12 light gray (use 0xA),
    // 13-15 white. Waveform: one swing of scans (metalio_panel_set_game_ladder; 18 by
    // default, ~212 ms at 85 Hz), DC balanced per pixel; for B/W-only output
    // draw 0x0/0xF (e.g. dithered grays). Unchanged pictures cost nothing.
    // Grays drift and ghosts build up: clean the area with METALIO_REFRESH_CLEAN
    // now and then. Call inside metalio_panel_fast_begin/_end for full speed.
    METALIO_REFRESH_GAME,
} metalio_refresh_t;

/** Front framebuffer: native landscape, 4 bits per pixel (0x0 black .. 0xF white). */
uint8_t* metalio_panel_framebuffer(void);

/** Fill the front framebuffer with white (does not refresh). */
void metalio_panel_clear(void);

/** Set one pixel in logical portrait coordinates; gray 0 (black) .. 15 (white). */
void metalio_panel_pixel(int x, int y, uint8_t gray);

/** Gray (0..15) of one pixel in logical portrait coordinates (turned like metalio_panel_pixel); 15 outside. */
uint8_t metalio_panel_get_pixel(int x, int y);

/** Fill a rectangle in logical portrait coordinates. */
void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray);

/**
 * Push the framebuffer to the panel. Blocks for the waveform, holds off NVS and
 * flash writes meanwhile, and recovers once with a clean GC16 after a scan
 * underrun (vendor behaviour).
 */
esp_err_t metalio_panel_refresh(metalio_refresh_t kind);

/** Like metalio_panel_refresh, limited to a logical portrait rectangle. */
esp_err_t metalio_panel_refresh_area(metalio_refresh_t kind, int x, int y, int w, int h);

/**
 * Fast session for games. Between _begin and _end the panel supply (TPS65185)
 * is left up after each refresh instead of being switched off, which saves its
 * ~150 ms power-up on every update (any refresh kind benefits). Safety nets:
 * the rails still go down 0.5 s after the last refresh (paused game, menu) and
 * come back with the next one; they are power-cycled once a minute of
 * continuous use (one slower update); standby (metalio_standby_enter) and
 * metalio_bsp_power_off_pulse end the session. Call _begin again after
 * standby. _begin only marks the session; nothing is powered until a refresh.
 * Returns ESP_ERR_INVALID_STATE in standby or without a panel.
 * Typical use: _begin, one METALIO_REFRESH_CLEAN of the game area, then
 * METALIO_REFRESH_GAME per displayed frame with a CLEAN of the area every
 * ~30-60 s of play (or on a scene change), _end when the game closes.
 */
esp_err_t metalio_panel_fast_begin(void);
void metalio_panel_fast_end(void);
bool metalio_panel_fast_active(void);

/**
 * Pulse scan (experimental, ROADMAP "screen stage 2", the InkBoy/PaperBoy
 * idea). Instead of one waveform per picture (12 scans before the next may
 * start), a scanner task runs panel scans back to back (up to
 * CONFIG_METALIO_PULSE_SCAN_HZ, 85 a second) while anything moves, and each
 * scan gives every pixel of the area that is away from its newest picture
 * ONE push toward it (the METALIO_REFRESH_GAME ladder, so the same four
 * levels and the same per-pixel DC bound). A new picture may arrive at any
 * time: pixels turn toward it from the next scan. Motion shows at once;
 * a full black/white swing still takes one swing of scans to settle (18 by default, ~212 ms), grays
 * in a moving picture are only approximate, and ghosts build up as with
 * METALIO_REFRESH_GAME: keep cleaning the area (METALIO_REFRESH_CLEAN, which
 * also resynchronises the scanner) every ~30-60 s.
 *
 * _begin(x, y, w, h): logical portrait rectangle; needs a fast session
 * (metalio_panel_fast_begin) and a panel that shows the framebuffer there
 * (right after a full or CLEAN refresh of it). Allocates ~0.75 MB PSRAM and
 * ~185 KB for two drive frames. ESP_ERR_INVALID_STATE without a session or
 * with the canvas turned, ESP_ERR_NO_MEM.
 * _frame(x, y, w, h): the framebuffer pixels in this rectangle are the new
 * picture; returns at once (the scanner drives them). Draw the next picture
 * only after this returns. Also keeps EPDiy's back buffer in step, so other
 * refreshes leave the area alone.
 * _end(): waits up to ~0.6 s for the area to settle, then frees everything.
 * The fast session's end (standby, power off) ends it too.
 */
esp_err_t metalio_panel_pulse_begin(int x, int y, int w, int h);
esp_err_t metalio_panel_pulse_frame(int x, int y, int w, int h);
void metalio_panel_pulse_end(void);
bool metalio_panel_pulse_active(void);

typedef struct {
    int scans;        // panel scans driven since the last _begin
    int64_t busy_us;  // time spent in bursts of scans (while something moved)
    int frames;       // pictures handed over with _frame
    int stalls;       // scans that stalled
} metalio_pulse_stats_t;

/** Counters of the current pulse scan, or of the last one after _end (until the next _begin). */
metalio_pulse_stats_t metalio_panel_pulse_stats(void);

/**
 * Brightness of the two grays METALIO_REFRESH_GAME and the pulse scan draw,
 * as pushes from black on the game ladder: 0 < dark < light <
 * metalio_panel_game_swing(); dark = -1 restores the default (2 and 4 of 12
 * at the default swing, close to black on some panels). Call while nothing
 * game-like is on the panel, then draw the game area with a full or CLEAN
 * refresh (the levels shown before belong to the old ladder).
 * ESP_ERR_INVALID_ARG out of range, ESP_ERR_INVALID_STATE without a panel.
 */
esp_err_t metalio_panel_set_game_grays(int dark, int light);
int metalio_panel_game_swing(void);

/**
 * Swing (pushes for a full black/white move: 6 .. 20; the panel's own DU
 * needs 18, fewer is faster but lets the old picture show through) and the
 * two grays at once, same rules as metalio_panel_set_game_grays (gray
 * charges out of the new swing). The pulse scan takes it at its next _begin.
 */
esp_err_t metalio_panel_set_game_ladder(int swing, int dark, int light);

/**
 * Turn the drawing canvas (pixels, rectangles and refresh areas) a quarter:
 * 0 portrait (684 x 1216, the default), 1 landscape turned clockwise, 2
 * portrait upside down, 3 landscape counter-clockwise (1216 x 684). For Desk's landscape face; set 0 again
 * before drawing anything else.
 */
void metalio_panel_set_rotation(int quarter_turns);
int metalio_panel_rotation(void);
/** Size of the canvas as turned. */
int metalio_panel_width(void);
int metalio_panel_height(void);

/**
 * Panel VCOM in millivolts (absolute value). Defaults to EPD_VCOM_MV; each unit
 * has its own value stored in the Bluetooth chip (Settings > Screen > Black
 * depth on the stock firmware). Clamped to EPD_VCOM_MIN_MV..EPD_VCOM_MAX_MV.
 */
void metalio_panel_set_vcom(int mv);
int metalio_panel_vcom(void);

/**
 * Read this unit's VCOM from the Bluetooth chip (data slot 470, written at
 * the factory) in a background task and apply it; takes about 2 s after
 * boot. Without a valid record the panel keeps EPD_VCOM_MV. Called by
 * metalio_bsp_init.
 */
void metalio_panel_load_vcom_async(void);

/** VCOM loaded from the Bluetooth chip in mV, or 0 if none (yet). */
int metalio_panel_loaded_vcom(void);

// ---- microSD -------------------------------------------------------------------

#define METALIO_SD_MOUNT "/sd"

/**
 * Mount the microSD card (SDMMC 4-bit, FAT, UTF-8 long names) at
 * METALIO_SD_MOUNT. Never formats. Returns ESP_ERR_TIMEOUT or similar when no
 * card is inserted, ESP_FAIL when the card has no FAT filesystem.
 */
esp_err_t metalio_sd_mount(void);
void metalio_sd_unmount(void);
bool metalio_sd_mounted(void);

// ---- USB drive -----------------------------------------------------------------

/**
 * Hand the SD card to the PC as a USB drive (unmounts METALIO_SD_MOUNT).
 * While active the USB Serial/JTAG port (logs, flashing) is not available.
 * Blocks about 0.5 s. Returns ESP_ERR_NOT_FOUND without a usable card.
 */
esp_err_t metalio_usb_disk_start(void);

/**
 * Take the card back: disconnects from the PC, remounts METALIO_SD_MOUNT and
 * restores the serial port. Ask the user to eject the drive on the PC first.
 */
esp_err_t metalio_usb_disk_stop(void);

bool metalio_usb_disk_active(void);

/** The PC has enumerated the drive (cable connected to a host). */
bool metalio_usb_disk_host_connected(void);

/** One-line USB state for diagnostics (connected, mounted, suspended, speed). */
void metalio_usb_disk_status(char* out, size_t size);

// ---- Power -------------------------------------------------------------------

/** Ask the power IC to cut power (vendor pulse train on TCA9555 P1.3). */
void metalio_bsp_power_off_pulse(void);

typedef struct {
    int level;     // 0..100 %, -1 while the gauge has not answered
    int mv;        // battery voltage, 0 if unknown
    bool charging; // the charger is filling the battery
} metalio_battery_t;

/** Start the battery monitor (every 3 s); called by metalio_bsp_init. */
void metalio_battery_start(void);

/** Latest battery state from the monitor (no I2C access). */
metalio_battery_t metalio_battery(void);

// ---- Microphone and speaker ---------------------------------------------------
//
// Through the Bluetooth audio chip in mode 1 (local amplifier + microphone):
// mono 16-bit PCM at METALIO_AUDIO_RATE both ways. The chip clocks I2S (the
// ESP is the slave); UART1 sets the mode (shared with the VCOM read).
// Nothing runs and the amplifier is off until metalio_audio_open();
// metalio_audio_close() (and standby) frees the I2S channels, DMA and queues.

#define METALIO_AUDIO_RATE 16000

/**
 * Bring the audio path up: mode 1 if not yet confirmed since boot, I2S
 * duplex, 2 s capture and playback queues in PSRAM, the I/O task. Blocks up
 * to about 3 s (longer at boot while the VCOM read holds UART1). Returns
 * ESP_ERR_TIMEOUT when the chip does not clock I2S. Idempotent.
 */
esp_err_t metalio_audio_open(void);
/** Stop everything, amplifier off, I2S, DMA and queues freed. */
void metalio_audio_close(void);
bool metalio_audio_is_open(void);

/** Start filling the capture queue (emptied first); the status bar shows a mic. */
esp_err_t metalio_audio_capture_start(void);
void metalio_audio_capture_stop(void);
/** Capture is running (for the status bar's mic mark). */
bool metalio_audio_capturing(void);
/**
 * Up to `samples` captured samples, waiting up to `timeout_ms` for at
 * least one. Returns the count (0 on timeout or when not capturing).
 */
size_t metalio_audio_read(int16_t* dst, size_t samples, uint32_t timeout_ms);
/** Samples lost because the capture queue was full (since capture_start). */
size_t metalio_audio_capture_dropped(void);

/**
 * Queue samples for the speaker (amplifier switched on first), waiting up to
 * `timeout_ms` for room. Returns how many were queued.
 */
size_t metalio_audio_write(const int16_t* src, size_t samples, uint32_t timeout_ms);
/** Samples still queued for the speaker. */
size_t metalio_audio_play_pending(void);
/** Drop what is queued for the speaker. */
void metalio_audio_play_flush(void);
/**
 * Wait up to `timeout_ms` for the queue to play out, then switch the
 * amplifier off (also when the time runs out). Returns true if it drained.
 */
bool metalio_audio_play_finish(uint32_t timeout_ms);

/** Peak level since the last call, 0..100 (-60..0 dBFS), of what is played, else of what is captured. */
int metalio_audio_level(void);

/** Software volume 0..100 (applied as (v/100)^2, as the vendor). Default 70. */
void metalio_audio_set_volume(int percent);
int metalio_audio_volume(void);

// ---- Standby (light sleep) -------------------------------------------------------

typedef enum {
    METALIO_WAKE_POWER_KEY, // the power key was pressed: leave standby
    METALIO_WAKE_TIMER,     // the slice timer ran out
    METALIO_WAKE_OTHER,     // shared interrupt without a key press: sleep again
    METALIO_WAKE_SIDE_KEY,  // another key of metalio_standby_set_wake_keys: leave standby
} metalio_wake_t;

/** Keys that also wake from standby; the power key always does (from CloudZao v2.0.85). */
enum {
    METALIO_WAKE_KEY_VOL_UP = 1u << 0,
    METALIO_WAKE_KEY_VOL_DOWN = 1u << 1,
    METALIO_WAKE_KEY_BOOT = 1u << 2,
};

/**
 * Which keys besides the power key end a standby slice (METALIO_WAKE_KEY_*;
 * 0, the default, is the power key only). A key already down when a slice
 * starts (stuck in a case or a bag) does not wake that slice.
 */
void metalio_standby_set_wake_keys(unsigned mask);

/** After METALIO_WAKE_SIDE_KEY: the key's MetalioKeys index (0 BOOT, 1 volume up, 2 volume down). */
int metalio_standby_wake_key(void);

/**
 * Park the hardware for standby once the last frame is on the panel:
 * frontlight off, SD card unmounted with its pins held low, panel PMIC
 * asleep, panel bus held low, accelerometer interrupt released. The panel
 * keeps its image. No panel refresh, SD access or touch reads until
 * metalio_standby_exit(). Refused while the USB drive is active.
 */
esp_err_t metalio_standby_enter(void);

/**
 * One light-sleep slice of at most `max_ms` (0: until the power key). Cuts
 * the P5 rail and wakes on the power key or the timer; `*why` says which.
 * Everything stays parked afterwards, so slices can follow each other.
 * The power key's press is left for the key driver (a click follows).
 */
esp_err_t metalio_standby_sleep(uint32_t max_ms, metalio_wake_t* why);

/** Restore the P5 rail, panel bus, SD card (if it was mounted) and accelerometer. */
esp_err_t metalio_standby_exit(void);

/** Between metalio_standby_enter and _exit: the panel cannot be refreshed. */
bool metalio_standby_active(void);

#ifdef __cplusplus
}
#endif
