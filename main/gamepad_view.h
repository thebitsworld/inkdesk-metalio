#pragma once

// "Tay cầm" (Bluetooth gamepad for the Game Boy): find BLE gamepads nearby
// (names and addresses), pair one (Just Works), see the paired one with a
// live button test (D-pad, A, B, Select, Start, Home and the raw report),
// forget it. Gamepad::Start() on entry; leaving stops the radio again unless
// it was already on (Gamepad::Stop()).
//
// Run() owns the touch and keys until the user leaves (back button, BOOT,
// the left touch key, or the power key, left for the app), or the standby
// delay passes with no input (touch, keys or gamepad buttons); like
// RecorderView.

#include <cstdint>
#include <string>
#include <vector>

#include "gamepad_pairing.h"
#include "ui.h"

class GamepadView {
public:
    void Run();

private:
    void DrawAll();
    void DrawPaired();
    void DrawTest();
    void DrawScan();
    void Refresh(const ui::Rect& r, bool fast = false);

    std::vector<gamepad_pairing::Found> found_;
    std::string note_;            // under the scan button (what is going on)
    std::string pairing_name_;    // the pad being paired, for the note
    bool forget_armed_ = false;   // "Quên" tapped once: a second tap forgets
    int64_t forget_armed_at_ = 0;
    ui::Rect paired_, test_, scan_;      // regions
    ui::Rect forget_btn_, scan_btn_;     // buttons
    std::vector<ui::Rect> rows_;         // scan results on screen
};
