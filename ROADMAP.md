# inkdesk-metalio roadmap

Plan agreed with the owner on 26 November 2026: turn the Metalio E-INK4 Plus
into a **smart, multi-purpose Vietnamese e-reader** with a voice assistant, a
desk/standby mode and English learning.

**Base changed on 27 November 2026:** only CloudZao's hardware drivers are
used (`components/metalio_bsp`, ESP-IDF 6.1); the application is our own and
the vendor tree is reference only (tag `vendor/v2.0.83`). See
[README.md](README.md). Items below that say "start from the vendor ..." now
mean "read the vendor code, write our own".

> Tóm tắt: biến Metalio 4 Plus thành máy đọc sách tiếng Việt thông minh: đọc
> sách là trung tâm, thêm Desk/màn chờ, trợ lý giọng nói AI, học tiếng Anh từ
> chính sách đang đọc, và app/game nhẹ. Dùng offline được; không phụ thuộc
> cloud CloudZao; pin ít nhất ngang firmware gốc.

## Principles

1. Reading is the core; every other feature serves or surrounds it.
2. Works offline; the network only adds features.
3. No dependency on CloudZao's cloud (its endpoints are blank in the public
   source anyway).
4. Standby battery life at least as good as the stock firmware; measure it.
5. Vendor code enters only as drivers in `components/metalio_bsp`, with
   minimal, marked (`inkdesk:`) edits, so upstream driver fixes can be
   compared and carried over by hand.

## Phase 0: foundation (1-2 weeks, do first)

- [x] Windows scripts for backup / restore / flash (`tools/flash/`).
- [x] Backed up the owner's unit on 27 November 2026 (dpReader 1.6.8 image,
      `C:\Users\VuTQ\metalio-backups\20261127-1125-dpreader.backup.bin`,
      SHA-256 `523E0355...36C8C8`). eFuses clean: no secure boot, no flash
      encryption, download mode enabled.
- [x] **Free flash:** driver-only BSP (`components/metalio_bsp`), new
      partitions (2 x 4 MB app, 7.8 MB storage). Bring-up app is ~370 KB.
- [x] **Bring-up on the device** (27 November 2026, inkdesk flashed with
      `flash.ps1 -Full` on COM7): panel, touch (FT6336 fw 0x04), keys,
      gauge (BQ27220), charger (CX25601N), RTC, accelerometer all answer.
      Reader page: layout + draw 50-85 ms, GL16 page refresh ~730 ms,
      clean refresh ~1.55 s. Owner checked the page: text clear and dark enough at the default VCOM 1200 mV.
- [ ] Battery sampling task (vendor `metalio_sys_mon.cc`); the app polls the
      gauge for now. The RTC reports VL (time invalid) until time is set
      (needs Wi-Fi/NTP or a manual set).
- [ ] BSP: VCOM from the Bluetooth chip, SD card, standby/light sleep,
      Bluetooth-chip audio (order and notes in
      `components/metalio_bsp/README.md`).
- [x] UI stack decided (27 November 2026): **LVGL 9.5** for system UI
      (home, settings, menus, dialogs, Desk); **reading pages and games draw
      straight into the BSP framebuffer** with libraries from
      xteink-pokemon-game (EpdFont, Epub, Txt, hyphenation, KOSync, ...).
      Not ported: its GfxRenderer/HalDisplay (1-bit SPI panels) and its
      button-driven activities.
- [x] Reading-page spike: Vietnamese text with CrossInk EpdFont (Lexend Deca
      14 pt, kerning, ligatures, NFC), justified, paged
      (`main/text_page.cc`, `components/crossink_text`); PC renderer in
      `tools/host-render`. Not yet seen on the device.
- [x] Reading font: Bitter 14 pt (serif, OFL, full Vietnamese) from
      `tools/fonts/make-reader-fonts.sh`; Lexend Deca stays for interface text.
- [x] microSD mounted at `/sd` (BSP); library of `.txt` files in `/sd/books`
      and the card root; TXT reader with saved position and reopening the last
      book on boot. Checked on the device with the built-in sample; reading
      real files from the card still to be confirmed by the owner.
- [ ] LVGL display driver on `metalio_bsp` (vendor `lv_adapter_epdiy.cc` as
      reference).
- [ ] Vietnamese UI locale (`vi`) and a font pack with full Vietnamese
      glyphs (the vendor fontpack is Han-heavy; use OFL fonts).
- [ ] Own OTA: signed manifest on GitHub Releases; CI build on GitHub
      Actions.

## Phase 1: reading (4-6 weeks)

- [x] EPUB as text (27 November 2026): own converter (ZIP, OPF spine,
      XHTML to paragraphs), cached on the card, same reader and saved
      position as TXT. Read "A Little Life" (7.3 MB EPUB) on the device.
- [x] Headings (Bitter 16 bold, centred) and table of contents from the
      EPUB 3 nav or EPUB 2 NCX, anchors inside chapters, current chapter in
      the footer; touch the middle of a page to open it (27 November 2026).
- [ ] EPUB next: italics/bold runs, images, footnotes; or port
      CrossInk `lib/Epub` if its layout model is wanted (needs `HalStorage`,
      `Print`). Hyphenation, margins, bookmarks.
- [x] Copy books over USB: the SD card as a PC drive from the library
      (checked on the device on 27 November 2026; needed a GPIO36 hold fix,
      see `components/metalio_bsp/README.md`).
- [x] Ghosting on page turns: METALIO_REFRESH_GRAY now runs GL16 over every
      pixel (vendor "Clear" profile) instead of only changed pixels; checked
      on the device on 27 November 2026, plus a clean refresh every 8 turns.
- [x] Reader speed: glyph prewarm was fed the rest of the book and its page
      slots were never freed (every page after the fourth decoded glyph by
      glyph); now one page window per page. Opening a second large EPUB ran
      out of PSRAM (string doubling while the previous book was still
      loaded): the old book is released first and the text reserved once.
- [ ] TXT: legacy Vietnamese encodings (Windows-1258, TCVN3/VNI) and files
      larger than 8 MB (stream instead of loading into PSRAM).
- [ ] Long-press a word: offline English-Vietnamese dictionary on SD;
      save the word to a word list with its sentence.
- [ ] Highlights and notes, exported as Markdown / `My Clippings.txt`.
- [ ] Reading stats: minutes per day, streak, daily goal.
- [ ] KOSync progress sync, OPDS catalogues, Wi-Fi/USB book transfer (vendor
      has USB MSC and AP/Wi-Fi transfer).
- [ ] Page turns from volume keys, bezel keys and BLE remotes; auto-rotate
      from the accelerometer (vendor has both).

## Phase 2: Desk and standby (3-4 weeks)

- [ ] Desk screen in LVGL: clock, Vietnamese lunar calendar (logic from
      xteink-pokemon-game `src/activities/desk/`), weather (Open-Meteo, no
      key), PC stats via a desktop agent.
- [ ] Standby faces refreshed once a minute under the vendor's light sleep;
      measure current and set a target (for example more than a week of
      standby).
- [ ] Calendar (ICS), local to-do list, frontlight schedule.
- [ ] Word of the day and current book on the standby face.

## Phase 3: voice assistant (3-5 weeks)

- [ ] Keep the vendor's Bluetooth-audio-chip speaker/mic path (UART AT mode
      1 + I2S 16 kHz; see `docs/ble_chip-audio-protocol.md`).
- [ ] Push-to-talk through xiaozhi.me or a self-hosted xiaozhi-server instead
      of CloudZao's cloud (the firmware is xiaozhi-esp32 based).
- [ ] Book-aware AI: explain / translate / summarise a selected passage or
      chapter.
- [ ] Read-aloud with cloud TTS; voice notes transcribed into book notes.

## Phase 4: English learning (4-6 weeks)

- [ ] Spaced-repetition review (FSRS) fed by the reading word list plus topic
      packs.
- [ ] Card types: meaning choice, picture choice, listen-and-choose, gap
      fill, spelling; pronunciation audio pre-generated (Piper, Opus on SD).
- [ ] Speaking practice with the AI as a tutor; pronunciation check via ASR.
- [ ] Design the content pack format so it can later become a shared,
      multi-device content store (Xteink, Waveshare touch boards): device
      profiles, per-profile packs, signed manifests (idea discussed, not
      started).

## Phase 5: apps, games, ecosystem (ongoing)

- [ ] Small apps through the vendor's ELF app ABI (`tools/elf_app/`) or an
      embedded Lua VM: Pomodoro, calculator, caro.
- [ ] Pokémon companion rewarded by reading and learning time.
- [ ] Game Boy screen last: per-pixel EPDiy waveforms, research first
      (image-retention risk).
- [ ] Send books/articles to the device (Telegram bot or small web page);
      progress sync with the owner's Xteink X4.

## Cross-cutting

- Resource budget after every feature: flash, internal RAM, PSRAM (Wi-Fi +
  BLE + audio + TLS together is tight).
- Battery log per release: standby, reading, Wi-Fi.
- PC simulator (LVGL on SDL) for UI work without flashing.
- Licences: vendor MIT, EPDiy LGPL-3.0, fonts OFL, dictionary data CC BY-SA;
  an About/licences screen on the device.

## Risks

| Risk | Mitigation |
| --- | --- |
| Missing a vendor driver fix | Diff `main/boards` between `vendor/v2.0.83` and `upstream/main` on each release; carry fixes into `metalio_bsp` |
| Losing vendor app behaviour we relied on (sleep order, refresh guards) | Port it into the BSP deliberately, with the vendor source next to it in git |
| Out of flash or RAM | Phase 0 cleanup and partitions; measure per feature |
| Poor battery with Desk + AI | Vendor light sleep, measured on the device, radios off when idle |
| Content without clean licences | Open sources only; source and licence per item |
| Bricking while flashing | Always back up; never write eFuses |

## Open decisions (owner)

1. ~~Keep merging CloudZao releases, or hard-fork?~~ Decided 27 November
   2026: drivers only, vendor code as reference.
2. Default UI language: Vietnamese only, or Vietnamese + English from the
   start?
3. AI backend: xiaozhi.me (free, fast) or a self-hosted server?

## Handover notes (state on 27 November 2026)

- Repo: `thebitsworld/inkdesk-metalio` (private). WSL clone
  `~/inkdesk-metalio` in Ubuntu-26.04; remotes `origin` (ours) and
  `upstream` (CloudZao, push disabled). Run git inside WSL.
- The driver-only rewrite is on branch `rewrite/bsp`; tags
  `vendor/v2.0.83` and `fork/vendor-tree-2.0.83` keep the vendor tree (local
  until pushed).
- Toolchain: ESP-IDF v6.1 at `~/esp/v6.1` with the vendor SDMMC patch.
  `idf.py --preview set-target esp32s31` once, then `idf.py build`.
- Device: runs dpReader 1.6.8 (flashed by the seller); no stock image. Its
  partition table (app at `0x10000`, NVS at `0xfb0000`) differs from ours, so
  the first inkdesk flash is `tools/flash/flash.ps1 -Full`, after
  `backup.ps1`. Backed up and flashed on 27 November 2026 (see phase 0);
  the device shows on Windows as COM7 (USB Serial/JTAG). Serial log:
  `python -m serial.tools.miniterm COM7 115200`.
- The panel runs at the default VCOM 1200 mV until reading it from the
  Bluetooth chip is ported.
- Reading spike: on boot the device shows a Vietnamese sample text; the same
  pages render on the PC with `bash tools/host-render/render.sh`. EPDiy and
  CrossInk both define `EpdGlyph`/`EpdFont`: keep `epdiy.h` out of app code
  (`metalio_bsp.h` does not include it).
- Research notes (FreeInk/CrossPoint status, kiikoread/dpReader, WeeOS binary
  analysis): xteink-pokemon-game `docs/development/metalio-e-ink4-plus.md`
  on branch `docs/metalio-plus-research-2026-11` (local, not pushed).
- Downloaded third-party binaries for analysis only (do not commit):
  `~/analysis/dpreader-1.6.8`, `~/analysis/weeos/`.
