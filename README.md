# inkdesk-metalio

Own firmware for the **Metalio E-INK4 Plus** (4.7" e-paper, ESP32-S31, Wi-Fi
model): a smart, multi-purpose Vietnamese e-reader (see [ROADMAP.md](ROADMAP.md)).

> Tóm tắt: firmware riêng cho Metalio E-INK4 Plus. Chỉ lấy phần **driver phần
> cứng** từ firmware mã nguồn mở của CloudZao (`components/metalio_bsp`); toàn bộ
> ứng dụng là code của mình. Code của hãng chỉ để tham khảo (tag
> `vendor/v2.0.83`). Build bằng ESP-IDF 6.1 trong WSL, nạp từ Windows.
> **Sao lưu toàn bộ flash trước lần nạp đầu tiên.**

## Layout

| Path | What |
| --- | --- |
| `components/metalio_bsp/` | Hardware layer taken from CloudZao v2.0.83: EPDiy panel driver + waveforms, TPS65185, TCA9555, touch, keys, frontlight, gauge/charger, RTC, accelerometer, S31 sleep fixes. Provenance and edits: [its README](components/metalio_bsp/README.md) |
| `components/crossink_text/` | Font and UTF-8 libraries from xteink-pokemon-game (EpdFont, Utf8, uzlib), with small shims instead of Arduino. [README](components/crossink_text/README.md) |
| `main/` | inkdesk application: library, reader for TXT and EPUB (`text_page.cc`, `reader_view.cc`, `txt_book.cc`, `epub_text.cc`), USB drive screen, hardware test |
| `tools/fonts/` | Regenerates the built-in fonts with CrossInk's `fontconvert.py` |
| `tools/host-render/` | Renders reader pages to PNG on the PC, no device needed |
| `partitions.csv` | 16 MB layout: 2 x 4 MB app slots, 7.8 MB `storage`, NVS, coredump |
| `tools/flash/` | Windows scripts: `backup.ps1`, `flash.ps1`, `restore.ps1` |
| `patches/esp-idf/` | Vendor SDMMC patch for ESP-IDF v6.1 (needed once SD is ported) |
| `docs/vendor/` | Vendor notes kept for reference (power policy, Bluetooth audio protocol) |
| `docs/REFERENCES.md` | What inkdesk takes from other e-reader firmware (CrossInk, CrossPoint, dpReader, DuoReader) |

## Vendor code as reference

The project started on 26 November 2026 as a fork of
[CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus)
(MIT). On 27 November it was cut down to the drivers; the full vendor tree is
in git, not in the working tree:

- tag `vendor/v2.0.83`: CloudZao's v2.0.83 as published (commit `7cfae83`);
- tag `fork/vendor-tree-2.0.83`: our last full-tree fork state;
- remote `upstream`: CloudZao (push disabled), for newer releases.

```bash
git worktree add ../metalio-vendor vendor/v2.0.83        # browse the vendor tree
git fetch upstream && git diff vendor/v2.0.83 upstream/main -- main/boards   # driver changes upstream
```

## Build (WSL Ubuntu-26.04)

ESP-IDF **v6.1**, target `esp32s31` (still a preview target in v6.1):

```bash
git clone -b v6.1 --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git ~/esp/v6.1
git -C ~/esp/v6.1 apply ~/inkdesk-metalio/patches/esp-idf/sdmmc-preserve-write-error.patch
~/esp/v6.1/install.sh esp32s31
. ~/esp/v6.1/export.sh
cd ~/inkdesk-metalio
idf.py --preview set-target esp32s31   # once, creates sdkconfig from sdkconfig.defaults
idf.py build
```

The app is about 620 KB of a 4 MB slot (27 November 2026).

## Flash (Windows)

Needs Windows Python with `pip install esptool` (v5). Find the COM port in
Device Manager (USB Serial/JTAG, VID 303A).

1. **Back up first** (whole 16 MB + eFuse summary). The script warns if secure
   boot or flash encryption looks enabled; then a self-built image cannot boot.

   ```powershell
   powershell -ExecutionPolicy Bypass -File tools\flash\backup.ps1 -Port COM5 -Label dpreader
   ```

2. First flash, or after changing `partitions.csv`: full write (bootloader,
   table, app; erases NVS/otadata). The layout differs from dpReader and the
   stock firmware, so the first flash must be `-Full`.

   ```powershell
   powershell -ExecutionPolicy Bypass -File tools\flash\flash.ps1 -Port COM5 -Full
   ```

3. Later: app only (`flash.ps1 -Port COM5`).

Go back with `restore.ps1 -Port COM5 -Image <backup>.backup.bin`. The panel's
VCOM lives in the Bluetooth chip, not in the ESP flash, so flashing never
erases it. Never write eFuses.

Serial log: `python -m serial.tools.miniterm COM5 115200` (pyserial comes with
esptool).

## The app (`main/app_main.cc`)

**Books:** copy `.txt` files (UTF-8, UTF-16 with BOM, or the old Vietnamese
encodings Windows-1258, TCVN3/ABC and VNI, which are detected) or
`.epub` files into the `books` folder on the microSD card (the root folder
works too). An EPUB is converted to text the first time it is opened
(paragraphs, headings and line breaks kept; images, styles and table layout
dropped) and the result is cached in `/sd/.inkdesk/`, so later opens are
fast.

**Copying over USB (no need to take the card out):** in the library, touch
**Chép qua USB** (top right). The card shows up on the PC as a removable drive
(USB mass storage, high speed). Copy the books, **eject the drive on the PC**,
then touch **Xong** (or press BOOT). While the drive is active the device's
serial port (COM port: logs, flashing) is switched off; it comes back after
Xong.

**Boot:** mounts the card and reopens the last book at the saved position;
otherwise shows the library.

**Library:** touch a book to open it; Vol+/Vol- page the list; BOOT opens
the hardware test; **Chép qua USB** hands the card to a PC. A built-in
Vietnamese sample is always listed.

**Reader:** Bitter 14 pt (serif), justified, about 38 characters per line;
chapter headings in Bitter 16 bold, centred; footer with percentage and the
current chapter (or the title). Touch the middle of the page for the table
of contents (EPUB): touch a chapter to jump there, the header or BOOT to go
back. Touch the right half or press Vol- for the
next page, the left half or Vol+ for the previous one; BOOT returns to the
library. Pages use a GL16 update; every 8th turn is a clean refresh. The
position is saved in NVS on every turn.

On the device (27 November 2026): layout + draw about 100 ms, GL16 page
refresh about 0.73 s, clean refresh about 1.55 s.

![Reader page rendered on the PC](docs/images/reader-spike-page1.png)

Render the same pages on the PC (WSL): `bash tools/host-render/render.sh [book.txt|book.epub]`
(`tools/host-render/make_test_epub.py` builds an EPUB with the awkward cases).

**Highlights:** hold a word until the device buzzes, optionally slide to
another word, and let go: the words are selected and a bar offers
**Tô sáng** (highlight), **Xoá tô sáng** (remove) and **Huỷ** (cancel).
Highlights show with a light gray background, are listed under **Tô sáng ›**
in the table of contents, and are written to `/sd/notes/<title>.md` after
every change.

**Hardware test:** frame, 16-step gray ramp, black square at
the logical top-left (orientation); touch draws dots (fast DU); Vol+ redraws,
Vol- vibrates; BOOT returns to the library.

**Both:** short power press toggles the frontlight; long press (3 s) sends the
vendor power-off pulse. Battery, RTC, accelerometer and touch are logged every
10 s.

## Licences

- Vendor code: MIT (`LICENSE`), Shenzhen Xinzhi Future Technology Co., Ltd.
  and contributors.
- The EPDiy port in `components/metalio_bsp/display/` derives from
  [EPDiy](https://github.com/vroland/epdiy), LGPL-3.0: releasing binaries
  carries LGPL obligations (notice, and a way to relink).
- Code from xteink-pokemon-game (`components/crossink_text`): MIT, Dave Allie
  and the CrossPoint Reader organization. Lexend Deca and Bitter fonts:
  SIL OFL 1.1.
