#pragma once

// inkdesk: the one owner of UART1, the Bluetooth audio chip's AT port
// (115200 8N1 on GPIO39 TX / GPIO38 RX). The boot-time VCOM read
// (metalio_vcom.cc) and the audio mode (metalio_audio.cc) both go through a
// Session: it takes the port's lock and installs the UART driver for the
// length of the exchange, then removes it, so nothing stays on UART1 between
// exchanges (as before audio existed). Protocol: docs/vendor/ble_chip-audio-protocol.md.

#include <cstddef>

namespace bt_uart {

class Session {
public:
    /** Waits up to `timeout_ms` for the port (another exchange may hold it). */
    explicit Session(int timeout_ms);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /** The lock is held and the driver is ready. */
    bool ok() const { return ok_; }

    /** Sends a command line (with its CR LF); unread input is dropped first. */
    bool Send(const char* line);
    /**
     * Collects lines until one contains `prefix` (true) or ERROR / FAIL
     * (false, the line in `out` too), or `timeout_ms` passes.
     */
    bool WaitLine(const char* prefix, char* out, size_t size, int timeout_ms);
    /**
     * Mode 1, local audio (amplifier + microphone to the ESP): AT+RX=2,
     * 700 ms, AT+MODE=1, "SET MODE 1" within 1 s; up to `attempts` tries,
     * 1 s apart. Waits first for the chip's 700 ms after power-up.
     */
    bool EnterMode1(int attempts);

private:
    bool locked_ = false;
    bool ok_ = false;
};

/** Mode 1 was confirmed since boot (the shared P14 rail never cycles in inkdesk). */
bool Mode1Confirmed();
/** Forget the confirmation (the chip stopped clocking I2S: it may have reset). */
void ForgetMode();

} // namespace bt_uart
