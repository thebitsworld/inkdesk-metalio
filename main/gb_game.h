#pragma once

// One Game Boy game being played: the ROM in PSRAM, the core (gb_emu.h), the
// battery RAM and its .sav, quick saves, and two tasks.
//
// Threading:
// - The emulator task (pinned to kEmuCore) runs frames at the Game Boy's own
//   59.73 a second (paced with esp_timer; behind, it runs flat out and drops
//   the lost time rather than racing). Each frame it takes the buttons held
//   (touch, keys, gamepad: atomics) and, when the drawer asked for a picture,
//   lets the core draw that frame into a back buffer, then hands it over
//   (triple buffer under a mutex). Frames nobody asked for run without drawing:
//   the display skips frames, the emulation never does.
// - The drawer task (pinned to the other core) asks for a picture, waits for
//   it, writes only the changed part into the framebuffer (4 x 4 per Game Boy
//   pixel, gray levels from gb_layout.h) and refreshes that area with
//   METALIO_REFRESH_GAME inside a fast-refresh session; a METALIO_REFRESH_CLEAN
//   of the game area (black/white flash, then GC16) removes the ghosts when
//   the picture stands still after play, or on a period (Settings "Làm sạch
//   hình game"), or when asked. With "Hiện số hình/giây" it also redraws a
//   speed line under the controls every few seconds. With Settings "Màn hình game: Nhanh (thử nghiệm)" it hands each
//   picture to the pulse scan instead (metalio_panel_pulse_frame, up to
//   every emulated frame): the BSP's scanner pushes the pixels toward it scan
//   by scan; the CLEANs stay. If the scan cannot start or gives up, the
//   waveform takes over.
// - The UI task (GbApp) polls input, opens the menu, saves. Anything that
//   touches the core's state or the panel outside the drawer first calls
//   Pause(), which waits for both tasks to stand still.
//
// Touch: the app's touch-contacts callback forwards every sample to
// GbTouchContacts(), which turns the fingers on the buttons into a mask at
// once (in the touch task), so a press is never lost behind a refresh.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "gb_emu.h"

/** The app's touch-contacts callback calls this with every sample (main/app_main.cc). */
void GbTouchContacts(int n, const int* ids, const int* lx, const int* ly, const bool* lifted);

class GbGame {
public:
    static constexpr int kEmuCore = 1;
    // When the game area is cleaned: Settings "Làm sạch hình game" (gb_game.cc CleanDue).
    static constexpr int64_t kFpsEveryUs = 3LL * 1000 * 1000;    // the pictures-a-second line, this often
    static constexpr int kFpsH = 44;                             // its strip at the bottom of the screen
    // Picture styles (Settings "Kiểu hình game"): four grays on the game ladder
    // (METALIO_REFRESH_GAME), or black and white dots on the panel's own DU
    // (METALIO_REFRESH_FAST). Partial updates leave the in-between grays a
    // little off each time and that adds up (the old picture showed through
    // within a few updates on the owner's unit); black and white saturate.
    static constexpr int kStyleGrays = 0;
    static constexpr int kStyleDots = 1;
    static constexpr int64_t kMinDisplayUs = 150 * 1000;         // at most ~6.5 pictures a second
    static constexpr int64_t kMinPulseUs = 16 * 1000;            // pulse scan: every emulated frame (~60 a second)
    static constexpr size_t kMaxRomBytes = 8u * 1024 * 1024;     // the largest the cores know (header code 8)

    ~GbGame() { Close(); }

    /** Loads the ROM and its .sav (and a .resume left by standby). Empty on success, else a message to show. */
    std::string Open(const std::string& rom_path);
    /** Stops the tasks, writes the .sav, frees everything. Safe to call twice. */
    void Close();
    bool IsOpen() const { return emu_ != nullptr; }

    /** Start or continue: the tasks run, the fast-refresh session is on. */
    void Resume();
    /** Both tasks stand still (waits); the session ends. */
    void Pause();

    /** The whole game screen (chrome, controls, picture) with a full refresh; the UI task, paused. */
    void DrawScreen();
    /** A CLEAN of the game area at the drawer's next picture. */
    void RequestClean() { clean_due_.store(true); }

    void SetKeyButtons(uint8_t b) { key_buttons_.store(b); }
    void SetPadButtons(uint8_t b) { pad_buttons_.store(b); }

    /** The battery RAM to its .sav (atomic), when changed since the last write. */
    bool SaveBattery();
    /** Quick save / load (".state"); also the standby ".resume". */
    bool SaveState(const std::string& path);
    bool LoadState(const std::string& path);
    std::string QuickPath() const { return base_ + ".state"; }
    std::string ResumePath() const { return base_ + ".resume"; }
    /** Battery RAM changed and not yet written. */
    bool Dirty() const { return dirty_.load(); }
    /** The MBC3 clock from the system clock (after a load or a long pause). */
    void SyncRtc();

    /** Speed of the last stretch of play (Resume to Pause), for the menu. */
    struct Stats {
        float seconds = 0;   // how long it ran
        float emulated = 0;  // Game Boy frames a second (59.7 at full speed)
        float pictures = 0;  // pictures a second sent to the panel
        bool pulse = false;  // the pulse scan drew them
        float scans = 0;     // pulse: panel scans a second while something moved
    };
    Stats LastStats() const { return stats_; }

    /** The core stopped on an error (message set). */
    bool Failed(std::string* why) const;
    const std::string& Title() const { return title_; }
    bool Color() const;

private:
    static void EmuEntry(void* self);
    static void DrawEntry(void* self);
    static void OnLine(void* user, const uint8_t* luma, unsigned line);
    static void OnError(void* user, int error, uint16_t addr);
    static void OnRamWritten(void* user);
    void EmuLoop();
    void DrawLoop();
    void Blit(const uint8_t* frame, int gx0, int gy0, int gx1, int gy1);
    void StopTasks();
    void ShowFps(int64_t span_us, bool pulse);
    bool WaitIdle();

    std::string rom_path_, base_, title_;
    uint8_t* rom_ = nullptr;
    size_t rom_size_ = 0;
    GbEmu* emu_ = nullptr;
    uint8_t* ram_ = nullptr;
    uint8_t* ram_copy_ = nullptr; // snapshot written to the .sav
    size_t ram_size_ = 0;

    // Frames: the core draws into buf_[write_], hands over to ready_, the drawer shows draw_.
    uint8_t* buf_[3] = {};
    uint8_t* shown_ = nullptr; // what the panel has now (for the changed box)
    int write_ = 0, ready_ = 1, draw_ = 2;
    bool fresh_ = false;
    std::mutex frame_mu_;

    TaskHandle_t emu_task_ = nullptr, draw_task_ = nullptr;
    std::atomic<bool> quit_{false};
    std::atomic<bool> run_{false};        // tasks may work (else they idle)
    std::atomic<bool> emu_idle_{true}, draw_idle_{true};
    std::atomic<bool> emu_done_{false}, draw_done_{false};
    std::atomic<bool> want_frame_{false};
    std::atomic<bool> clean_due_{false};
    std::atomic<bool> dirty_{false};
    std::atomic<bool> failed_{false};
    std::atomic<uint8_t> key_buttons_{0}, pad_buttons_{0};
    int error_code_ = 0;
    uint16_t error_addr_ = 0;
    std::atomic<uint32_t> frames_{0}, pictures_{0};
    std::atomic<bool> pulse_used_{false}; // the drawer started the pulse scan this stretch
    int64_t resumed_at_ = 0;
    Stats stats_;
    std::atomic<int> style_{kStyleDots}; // set by DrawScreen (tasks paused), read by Blit and the drawer
    // The drawer's pictures-a-second line: counters at its last update.
    uint32_t fps_frames_ = 0, fps_pictures_ = 0;
    int fps_scans_ = 0;
    int64_t fps_busy_us_ = 0;
};
