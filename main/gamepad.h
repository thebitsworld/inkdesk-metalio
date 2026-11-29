#pragma once

// A Bluetooth gamepad (BLE HID, or Classic HID where the chip allows it) for
// the Game Boy emulator. One gamepad at a time; the last one paired is
// remembered (NVS) and reconnected by Start().
//
// Threading: Start/Stop/Buttons/Connected are called from the UI task only.
// The Bluetooth stack runs its own tasks; Buttons() reads a snapshot.

#include <cstdint>
#include <string>

class Gamepad {
public:
    // Game Boy buttons, as a bit mask.
    enum Button : uint8_t {
        kRight = 1 << 0,
        kLeft = 1 << 1,
        kUp = 1 << 2,
        kDown = 1 << 3,
        kA = 1 << 4,
        kB = 1 << 5,
        kSelect = 1 << 6,
        kStart = 1 << 7,
    };

    static Gamepad& Get();

    /** Power the radio and reconnect the remembered gamepad, if any. Cheap if already started. */
    bool Start();
    /** Disconnect and power the radio down (standby, leaving the game). */
    void Stop();
    bool Started() const;

    /** A gamepad is connected and sending reports. */
    bool Connected() const;
    /** Name of the connected (or remembered) gamepad; empty if none. */
    std::string Name() const;

    /** Buttons held now (Button bits). 0 when not connected. */
    uint8_t Buttons() const;
    /** Extra "menu" button (Home/Guide/Mode) pressed since the last call. */
    bool TakeMenuPress();
};
