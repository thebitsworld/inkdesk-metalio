# metalio_bsp

Board support for the **Metalio E-INK4 Plus** (4.7", ESP32-S31), extracted from
CloudZao's firmware **v2.0.83** (upstream commit `7cfae83`, tag `vendor/v2.0.83`
in this repo). Only the hardware layer was taken; the vendor application (LVGL
UI, reader, AI, cloud, 4G, WorkBuddy, App Store) is not part of inkdesk.

The full vendor tree is kept for reference in git, not in the working tree:

```bash
git worktree add ../metalio-vendor vendor/v2.0.83   # read-only reference copy
git diff vendor/v2.0.83 upstream/main -- main/boards/metalio-e-ink4-plus   # driver changes in newer releases
```

## What is here

| Directory | Vendor source (`main/...` at v2.0.83) | Notes |
| --- | --- | --- |
| `board/config.h` | `boards/metalio-e-ink4-plus/config.h` | Pins, I2C addresses, VCOM limits (hardware V1.4) |
| `bus/` | `boards/metalio-e-ink4-plus/bus/` | I2C1 bus lock, TCA9555 expander, TPS65185 PMIC |
| `display/` | `boards/metalio-e-ink4-plus/display/` | EPDiy S31 port, waveforms, board glue, FT6336U touch, touch firmware updater |
| `display/epd_flash_guard.h`, `display/epd_nvs_guard.cc` | `display/` | NVS/flash held off during waveforms |
| `input/` | `boards/metalio-e-ink4-plus/input/` | BOOT/volume/power keys, vibration motor |
| `periph/` | `boards/metalio-e-ink4-plus/periph/` | Frontlight, charger setup, RTC, accelerometer |
| `power/` | `boards/common/power/` | BQ27220 gauge, CX25601N charger |
| `sensor/` | `boards/common/sensor/` | PCF8563 RTC, SC7A20H accelerometer |
| `sleep/` | `boards/common/power_policy/s31_sleep/` | ESP32-S31 light-sleep SDK fixes (linker wraps, PMU backport) |
| `util/settings.*` | `settings.*` | Small NVS wrapper used by the drivers |
| `src/`, `include/`, `util/metalio_bsp_hooks.c` | new | inkdesk API: init order, panel refresh, hooks |
| `display/pulse_plan.h`, `display/pulse_scan.*`, `tests/test_pulse_plan.*` | new | Experimental pulse scan for the game area (`metalio_panel_pulse_*`): its own LCD line source, one push per pixel and scan |
| `src/metalio_sd.cc` | adapted from `boards/common/storage/SdCardManager.cc` | microSD mount at `/sd` (S31 internal transfer buffer, 400 to 100 kHz probe retry) |
| `src/metalio_usb_disk.cc` | adapted from `boards/common/storage/usb_virtual_disk.cc` | The SD card as a USB drive (TinyUSB MSC on the HS UTMI port), cable switch on ANA_SW (GPIO36) |
| `src/metalio_bt_uart.*` | from `periph/metalio_audio.cc`, `bluetooth_audio.cc` | The one owner of UART1 (AT port of the Bluetooth audio chip): a lock, the driver installed per exchange, mode 1 setup |
| `src/metalio_audio.cc` | adapted from `common/audio/bluetooth/bt_audio_codec.cc` | Mic and speaker in mode 1: I2S slave duplex 16 kHz, PSRAM queues, software volume, PA_EN only while playing |

Not ported (left out of the copy): `metalio_display_setup.cc` (LVGL),
`epd_img1.h` (7.6 MB boot image), `periph/metalio_audio.cc`, `periph/panel_vcom.cc`,
`periph/metalio_sd.cc`, `periph/metalio_sys_mon.cc`, `power_policy/*` except
`s31_sleep`, Bluetooth page turners, camera, 4G.

## Changes to vendor files

Kept minimal so newer vendor releases can be compared file by file. Each edit
is marked with `inkdesk:` in the source.

- `display/epd_board_metalio_eink4_plus.c`: releases the SD pin holds inline
  instead of calling `MetalioSd_ReleaseHold()`.
- `display/metalio_touch.c`: defines `EPD_LOGICAL_W/H` instead of including
  `epd_font24.h`. Reads both FT6336 contacts (11 bytes from TD_STATUS
  instead of 6) and reports them with their touch IDs through the new
  `metalio_touch_set_contacts_cb`: a finger landing before the previous one
  lifts (fast typing on the on-screen keyboard) is a new touch there. Lift-up
  events are reported too (also with TD_STATUS 0, from P1), because a quick
  tap can begin and end between two samples. The single-point path
  (`metalio_touch_read`) is unchanged. The feed task runs
  at `configMAX_PRIORITIES - 1` (was 5) so taps made during a waveform are
  still sampled; watch for "scan underrun" if the panel misbehaves.
- `power/cx25601n.cc`: battery-protection shutdown calls
  `metalio_bsp_show_low_battery_notice()` / `metalio_bsp_request_power_off()`
  (weak hooks) instead of the LVGL adapter and `PowerPolicy`.
- `sensor/pcf8563.cc`: the RTC always holds UTC and the system clock is real
  UTC (use `TZ` for local time); the vendor kept a local-time offset in NVS.
- `periph/metalio_rtc.h/.cc`: `MetalioRtc_SetSystemTime` (the clock set by
  hand writes the chip too) and `MetalioRtc_TimeValid`.
- Touch firmware update on boot is off by default (`CONFIG_METALIO_BSP_TOUCH_UPGRADE`).
- `display/epd_board_metalio_eink4_plus.c`, `epd_board_metalio_eink4_plus_ana_sw_set`:
  releases `gpio_hold` on GPIO36 before driving it. On the owner's unit the
  previous firmware (dpReader) had left the pin latched high, so the USB
  cable never left the serial port: the PC saw nothing and the HS controller
  only ever reported bus idle (GINTSTS 0x04008c20). The pin is also
  configured input+output so its level can be read back.
- From v2.0.85 (30 November 2026, see "Newer vendor releases" below):
  `display/epd_board_metalio_eink4_plus.c` gains
  `epd_board_metalio_eink4_plus_ioexp_enable_key_wake_pins` (any side key as
  a standby wake input); `input/metalio_keys.cc` cancels key presses while
  the expander cannot be read (no stale "down", so no shutdown pulse or
  volume-key hold from a bus fault); `periph/metalio_accel.cc` samples every
  200 ms unless reading tracking asks for 50 ms.

## Newer vendor releases

Compared file by file with `git diff vendor/v2.0.83 upstream/main` (the files
moved, so pair them by name; most diffs are renames and clang-format).

- **v2.0.85** (upstream `f9c1561`, checked 30 November 2026). The board code
  moved to `main/boards/common/...` to serve the E-INK4 (non-Plus) too
  (`epd_board_metalio_eink4_plus.c` -> `display/epdiy/panel/epd_board_adapter.c`,
  `metalio_i2c1` -> `bus/i2c/shared_i2c_bus`, `metalio_keys` ->
  `input/buttons/io_expander/expander_button_input`, ...). Pins in `config.h`,
  EPDiy, the waveforms, the TPS65185 power sequence, touch, gauge, charger,
  RTC, accelerometer and `s31_sleep` are unchanged apart from names (the
  panel temperature is still a fixed 25 °C). Taken: wake from standby by the
  volume keys and BOOT (`metalio_standby_set_wake_keys`), key presses
  cancelled on expander read failures, 200 ms accelerometer sampling, the
  Wi-Fi transmit power cap of 48 (12 dBm; the app sets it after every
  `esp_wifi_start`, changeable in Cài đặt › Nâng cao). Already the same here:
  the full-battery hysteresis (4300/4280 mV), wake sources disarmed when a
  slice aborts, the flash guard waiting for the I2C lock without a timeout.
  Not taken: the USB drive's extra rollback paths (S3 USB roles, camera host).

## USB drive notes

- The vendor's start sequence left the USB Serial/JTAG pull-up on the bus;
  Windows then kept the COM port "present but not functioning" and never
  enumerated the drive. `metalio_usb_disk_start` disables the USJ pad and
  waits 600 ms before switching the cable, so the PC registers an unplug.
- The HS controller reported a valid B-session (VBUS) on this board; the
  VBUS override in `metalio_usb_disk_start` is a fallback that did not fire.
- `metalio_usb_disk_status` prints the controller state (connected, mounted,
  ANA_SW level, GOTGCTL, GINTSTS, DSTS); the USB screen shows it.

## Still to port (next milestones)

1. ~~VCOM from the Bluetooth chip~~ read at boot (`src/metalio_vcom.cc`). Each panel has its own VCOM stored in
   the Bluetooth audio chip (`panel_vcom.cc` over the chip's UART, which
   needs `metalio_audio.cc`'s mode-1 setup). Until then the panel runs at
   `EPD_VCOM_MV` (1200 mV); call `metalio_panel_set_vcom()` with the unit's
   value. A wrong VCOM only costs contrast, it does not damage the panel.
2. ~~SD card~~ mounted since 27 November 2026, USB drive since the same day.
   Standby parks it (`metalio_sd_park`: unmount, CNNT pads to GPIO, pins
   held low); the app has no background SD users, so no `sd_access` drain.
3. ~~Standby / light sleep~~ since 27 November 2026: `src/metalio_standby.cc`
   ports `power_hw_light_sleep_once` (rail order, TCA9555 masking, EXT1 wake
   on the power key, 60 s timer slices; the volume keys and BOOT as wake
   keys from v2.0.85, when chosen). Not ported: RTC wake, Wi-Fi/4G/audio
   parking (inkdesk has none of them yet).
4. ~~Audio~~ since 29 November 2026 (`metalio_audio_*` in `metalio_bsp.h`): mode 1 only; modes 2/3 (Bluetooth headset, phone audio), 4 (low power) not done. Standby closes it; the shared P14 rail stays on as before.
5. BLE page turners.

## Licences

Vendor code: MIT (see the repo `LICENSE`). The EPDiy port under `display/`
(`epdiy.c`, `render.c`, `highlevel.c`, `output_*`, `waveforms/epdiy_*`) derives
from [EPDiy](https://github.com/vroland/epdiy), LGPL-3.0. `waveforms/LICENSE.gray8`
covers the gray-8 waveform tables.
