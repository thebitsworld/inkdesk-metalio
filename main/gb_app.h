#pragma once

// Thêm › Game Boy: the game library (gb_library.h), then the game (gb_game.h)
// with its in-game menu. Run() owns the touch and keys until the user leaves,
// like RecorderView, and asks the app (Host) for what only the app does:
// standby, the power key's click, power off, Wi-Fi off.
//
// In a game: the touch buttons, the volume keys (A / B) and a Bluetooth
// gamepad (gamepad.h) play; BOOT, the Menu button, the left touch key under
// the screen or the gamepad's menu button open the menu (resume, quick save,
// quick load, clean the screen, gamepad, quit); holding the left touch key
// leaves to Hôm nay. The .sav is written when it changed (every minute, on
// the menu, on leaving, before standby and power off); standby also writes a
// ".resume" state, so a game left asleep until the device powered off comes
// back where it was.

#include <cstdint>
#include <string>
#include <vector>

#include "gb_game.h"
#include "gb_library.h"

class GbApp {
public:
    struct Host {
        virtual ~Host() = default;
        /** The app's standby (rest screen, light sleep); returns once woken. */
        virtual void Standby() = 0;
        /** The power key's short press (the frontlight). */
        virtual void PowerClick() = 0;
        /** Before the power-off pulse (the app's own saves). */
        virtual void BeforePowerOff() = 0;
        /** Wi-Fi off while playing (the radio's power and the PSRAM bandwidth). */
        virtual void WifiOff() = 0;
    };

    enum class Exit { kBack, kHome };

    explicit GbApp(Host& host) : host_(host) {}

    Exit Run(bool sd_ok);
    /** Write what is unsaved (the app's standby / power-off hooks; harmless outside a game). */
    void SaveNow();

    static constexpr int64_t kAutoSaveUs = 60LL * 1000 * 1000;

private:
    enum class MenuChoice { kResume, kQuit, kHome };

    Exit RunLibrary();
    /** Plays until the user leaves the game; kHome when it was left for Hôm nay. */
    bool Play(const std::string& rom_path);
    MenuChoice Menu();
    void Standby();
    void PowerOff();
    void GamepadScreen();
    std::string GamepadNote() const;
    /** Wait for the finger to leave the glass. */
    static void WaitRelease();

    Host& host_;
    bool sd_ok_ = false;
    GbGame game_;
    GbLibraryStore store_{METALIO_SD_MOUNT "/.inkdesk/games.txt"};
    GbLibraryView library_;
    std::string message_;
    int64_t last_input_ = 0;
};
