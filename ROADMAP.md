# inkdesk-metalio roadmap

Plan agreed with the owner on 26 November 2026: turn the Metalio E-INK4 Plus
into a **smart, multi-purpose Vietnamese e-reader** with a voice assistant, a
desk/standby mode and English learning. Base: this fork of CloudZao's firmware
(ESP-IDF 6.1 + LVGL 9.5), see [FORK.md](FORK.md).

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
5. Keep our code in `main/inkdesk/` and touch vendor files as little as
   possible, so upstream releases (about weekly) can still be merged.

## Phase 0: foundation (1-2 weeks, do first)

- [ ] Windows scripts for backup / restore / flash (esptool over the COM
      port) and a pre-flash checklist. Back up the owner's unit first.
- [ ] **Free flash.** The app is `0x4f3c40` of a `0x500000` slot (1% free).
      Remove unused modules: 4G (`esp-ml307`), WorkBuddy, Baiwen/Yunxin cloud,
      the vendor App Store client. Then rework partitions (merge
      `model`/`resources`, bigger app slots, a data partition for inkdesk);
      that change needs one full flash.
- [ ] Create `main/inkdesk/` and the hooks into the vendor home screen.
- [ ] Vietnamese UI locale (`vi`) and a font pack with full Vietnamese
      glyphs (the vendor fontpack is Han-heavy; use OFL fonts).
- [ ] Own OTA: signed manifest on GitHub Releases replacing
      `cloudzao_ota_url`; CI build on GitHub Actions.

## Phase 1: reading (4-6 weeks)

- [ ] Reader polish for Vietnamese EPUB/TXT: fonts, line breaking, margins,
      TOC, bookmarks (start from the vendor reader in `main/reader/`).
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
| Upstream churn makes merges painful | Code in `main/inkdesk/`, minimal vendor edits, regular merges |
| Out of flash or RAM | Phase 0 cleanup and partitions; measure per feature |
| Poor battery with Desk + AI | Vendor light sleep, measured on the device, radios off when idle |
| Content without clean licences | Open sources only; source and licence per item |
| Bricking while flashing | Always back up; never write eFuses |

## Open decisions (owner)

1. Keep merging CloudZao releases, or hard-fork?
2. Default UI language: Vietnamese only, or Vietnamese + English from the
   start?
3. AI backend: xiaozhi.me (free, fast) or a self-hosted server?

## Handover notes (state on 26 November 2026)

- Repo: `thebitsworld/inkdesk-metalio` (private). WSL clone
  `~/inkdesk-metalio` in Ubuntu-26.04; remotes `origin` (ours) and
  `upstream` (CloudZao, push disabled). Run git inside WSL.
- Toolchain: ESP-IDF v6.1 at `~/esp/v6.1` with the vendor SDMMC patch;
  Python deps Pillow/numpy/qoi-conv installed in the IDF venv. Upstream
  v2.0.83 builds unchanged (see FORK.md "Build").
- Nothing has been flashed to the device yet; no backup of the owner's unit
  exists yet.
- Research notes (FreeInk/CrossPoint status, kiikoread/dpReader, WeeOS binary
  analysis): xteink-pokemon-game `docs/development/metalio-e-ink4-plus.md`
  on branch `docs/metalio-plus-research-2026-11` (local, not pushed).
- Downloaded third-party binaries for analysis only (do not commit):
  `~/analysis/dpreader-1.6.8`, `~/analysis/weeos/`.
