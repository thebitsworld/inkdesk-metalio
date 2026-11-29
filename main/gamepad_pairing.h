#pragma once

// The pairing side of Gamepad (gamepad.h), for the "Tay cầm" screen
// (gamepad_view.h): scan for BLE HID gamepads, pair one, forget it, and look
// at what it sends. Implemented in gamepad.cc; everything needs
// Gamepad::Get().Start() first. Called from the UI task only.

#include <cstdint>
#include <string>
#include <vector>

namespace gamepad_pairing {

struct Found {
    std::string name;     // from the advertisement or the scan response; may be empty
    uint8_t addr[6] = {}; // NimBLE order (addr[5] is the most significant byte)
    uint8_t addr_type = 0;
    int rssi = -127;
    bool hid = false;     // advertises the HID service or a HID appearance (else: a named device that may be one)
};

enum class Phase {
    kOff,        // the stack is not started
    kIdle,       // nothing remembered (or reconnecting is paused)
    kScanning,   // looking for gamepads
    kConnecting, // connecting / reconnecting (the remembered pad or the one chosen)
    kConnected,  // a pad is connected
};

Phase GetPhase();

/** Look for gamepads for `seconds` (reconnecting the remembered pad pauses meanwhile). */
bool StartScan(int seconds);
void StopScan();
/**
 * Devices seen by the scan so far: those marked HID first, then every other
 * named one (many pads advertise only a name); the strongest first in each.
 */
std::vector<Found> Results();

/** Connect to `f`, pair (Just Works) and remember it; the remembered one before is forgotten. Async. */
void Pair(const Found& f);
/** Why the last Pair failed (Vietnamese), empty if it did not. */
std::string LastError();

/** A pad is remembered (NVS); its address as "AA:BB:CC:DD:EE:FF". */
bool Remembered();
std::string RememberedAddress();
/** Disconnect, delete the bond and the NVS record. */
void Forget();

/** Battery level from the pad (0..100), -1 if it did not say. */
int Battery();
/** The last input report as hex ("#id: 01 02 …"), for the button test. */
std::string LastReport();
/** Pad buttons held (bit n-1: HID button n), and the Home/Guide button. */
uint32_t RawButtons();
bool HomeHeld();

/** "AA:BB:CC:DD:EE:FF" from a NimBLE-order address. */
std::string AddrText(const uint8_t addr[6]);

} // namespace gamepad_pairing
