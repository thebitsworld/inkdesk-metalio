# inkdesk-metalio

A personal fork of [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus)
(MIT) for the **Metalio E-INK4 Plus** (4.7", ESP32-S31, Wi-Fi model). The goal
is to bring features from
[xteink-pokemon-game](https://github.com/thebitsworld/xteink-pokemon-game)
to this device, starting with Desk mode, on top of the vendor's ESP-IDF + LVGL
firmware.

Forked from upstream commit `7cfae83` (v2.0.83, 21 November 2026). Everything
below this file's directory that is not listed under [Fork changes](#fork-changes)
is the vendor's code, unchanged.

> Tóm tắt (tiếng Việt): bản fork cá nhân từ firmware mã nguồn mở của CloudZao
> cho Metalio E-INK4 Plus, để đưa dần các tính năng của xteink-pokemon-game
> (trước tiên là Desk mode) sang máy này. Build bằng ESP-IDF 6.1 trong WSL,
> nạp từ Windows. **Sao lưu toàn bộ flash trước khi nạp lần đầu.**

## Why this base

Decided on 26 November 2026, after comparing it with FreeInk SDK
([freeink-sdk#166](https://github.com/Free-Ink/freeink-sdk/pull/166)) and
CrossPoint ([crosspoint-reader#4277](https://github.com/crosspoint-reader/crosspoint-reader/pull/4277)).
The full comparison is in xteink-pokemon-game,
`docs/development/metalio-e-ink4-plus.md`.

- Everything on the board already works here: the panel (EPDiy + TPS65185,
  30-phase waveforms), the per-unit VCOM read from the Bluetooth chip, light
  sleep with the vendor's S31 fixes, touch and bezel keys, frontlight, the
  speaker and microphone through the Bluetooth audio chip, push-to-talk voice,
  Wi-Fi, SD and USB drive.
- The cost: the UI is LVGL 9.5 in C/C++, not the CrossInk Activity/GfxRenderer
  stack, so Desk, Pokémon, Lua and the Game Boy screen have to be rewritten for
  LVGL; only their logic (lunar calendar, weather parsing, PC-stats protocol,
  Lua VM, Game Boy CPU) carries over.

## Not included upstream

- **Cloud services.** Upstream blanks every string in
  `main/cloudzao_endpoints.c` before publishing (see
  `tools/firmware/blank_cloudzao_endpoints.py`). A build from this repo has no
  CloudZao OTA, Baiwen AI, checklist, push or weather. Do not commit real
  endpoints or keys here; if a private backend is added, keep its values out
  of git.
- **Official binaries.** The GitHub repo has no releases; vendor images are
  published elsewhere. Back up your own flash before replacing it.

## Before the first flash

On Windows, with the device connected over USB-C (replace `COM5`):

```powershell
python -m esptool --chip esp32s31 --port COM5 read_flash 0x0 0x1000000 metalio-plus-stock-backup.bin
```

```powershell
python -m espefuse --chip esp32s31 --port COM5 summary
```

Also note **Settings > Screen > Black depth** (the unit's VCOM). It lives in
the Bluetooth chip, not in the ESP flash, so flashing does not erase it.

Restore with `write_flash 0x0 metalio-plus-stock-backup.bin`.

## Build (WSL Ubuntu-26.04)

ESP-IDF **v6.1** with target `esp32s31` (upstream README, section 13):

```bash
sudo apt-get install -y flex bison gperf ninja-build ccache dfu-util
git clone -b v6.1 --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git ~/esp/v6.1
git -C ~/esp/v6.1 apply ~/inkdesk-metalio/patches/esp-idf/sdmmc-preserve-write-error.patch
~/esp/v6.1/install.sh esp32s31
. ~/esp/v6.1/export.sh
python -m pip install Pillow numpy qoi-conv packaging   # esp_mmap_assets imports these
cd ~/inkdesk-metalio
idf.py build
bash ./tools/firmware/merge_firmware.sh   # not executable in git; run through bash
```

Checked on 26 November 2026 (WSL Ubuntu-26.04, Python 3.14, ESP-IDF v6.1 +
the vendor's SDMMC patch): the unchanged upstream tree builds. Notes:

- Without `qoi-conv` the build stops with `No module named 'qoi-conv'`, even
  though QOI is not used (the vendor's `build-failures.md` says the same).
- The app is `0x4f3c40` bytes in a `0x500000` slot: **about 49 KB (1%) free**.
  New features need room: trim upstream apps (WorkBuddy, Baiwen AI, 4G) or
  resize the partitions (which then needs a full flash, not an OTA).
- The merge script writes `firmware/metalio-e-ink4-<version>.bin` (16 MB,
  flash at `0x0`), `metalio-e-ink4.bin` and `daily-builds/` in the repo root;
  these are ignored by git. Its log prints them under `tools/firmware/`, which
  is wrong.
- Individual parts and offsets are in `build/flash_args` (bootloader at
  `0x2000` on the S31, flash mode DIO, 80 MHz).

Do not edit `sdkconfig` casually; upstream tunes it for the panel, PSRAM and
partitions. Flash from Windows with esptool over the COM port, after the
backup above. A full 16 MB image overwrites NVS (settings, Wi-Fi); flashing
only the app at `0x80000` keeps it.

## Following upstream

The vendor remote is `upstream`; this repo's own GitHub remote is `origin`.

```bash
git fetch upstream
git merge upstream/main
```

Upstream releases about weekly. Keep fork changes in their own files and
directories where possible (see below) so merges stay small.

## Fork changes

| Path | What |
| --- | --- |
| `FORK.md` | This file |
| `README.md` | A short fork notice at the top |
| `.gitignore` | Ignore the merge script's outputs (`firmware/`, `daily-builds/`, `metalio-e-ink4.bin`) |

## Roadmap

1. Build upstream unchanged and flash it; confirm the toolchain and the
   backup/restore path.
2. **Desk screen** as a new LVGL screen under `main/display/screen/desk_screen/`,
   registered on the home page: clock and Vietnamese lunar calendar (logic from
   xteink-pokemon-game), battery and Wi-Fi status, using the vendor's RTC,
   power policy and standby.
3. Weather and PC stats for Desk, over the vendor's Wi-Fi/HTTP stack, with
   their own endpoints (not CloudZao's).
4. A Desk standby face that refreshes once a minute under the vendor's light
   sleep, measured on the device.
5. Later: Lua apps (or the vendor's ELF app ABI), the Pokémon game tied to the
   vendor reader's reading time, then the Game Boy screen (per-pixel EPDiy
   waveforms; risk of image retention, research first).

## Licences

- Vendor code: MIT (see `LICENSE`), copyright Shenzhen Xinzhi Future
  Technology Co., Ltd. and contributors.
- The panel driver in `main/boards/metalio-e-ink4-plus/display/` (`epdiy.c`,
  `output_lcd/`, `waveforms/`) is the vendor's S31 port of
  [EPDiy](https://github.com/vroland/epdiy), which upstream licenses under
  LGPL-3.0; the vendor repo does not carry that licence text next to it
  (its `tools/firmware-pocket-skill/.../components/epdiy/LICENSE` does).
  Releasing binaries carries LGPL obligations (notice, and a way to relink).
- Other components keep their own licences.
- Code ported from xteink-pokemon-game keeps that project's licence and
  attribution; Pokémon names and artwork belong to their rights holders.
