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

## Why not CrossPoint as the base (written down 29 November 2026)

The base was chosen on 26-27 November 2026 at the owner's request: the
vendor's ESP-IDF drivers, not freeink-sdk/Arduino, and an application of our
own. The reasons, reconstructed later from this repo and the code read, so
the question need not be reopened:

1. **No Metalio support then.** CrossPoint did not run on this device
   (crosspoint-reader#3648; pokemon-src
   `docs/development/metalio-e-ink4-plus.md`, 21 October 2026). The Metalio
   port of witchhunt-reader (eFlower) came later, through its own
   freeink-sdk fork.
2. **Different hardware model.** CrossPoint/CrossInk is Arduino with a
   renderer and display HAL (`GfxRenderer`/`HalDisplay`) built for 1-bit SPI
   panels with a controller, and button-driven screens. The Metalio is a
   16-gray parallel EPDiy panel with no controller, touch first, 684x1216,
   on an ESP32-S31 (RISC-V) that needs ESP-IDF 6.1. Their libraries were
   taken; their renderer and screens were not ported (Phase 0 above).
3. **Different scope.** The CrossPoint/witchhunt SCOPE.md rules out apps,
   games, audio/media playback and typed notes. inkdesk wants a voice
   assistant, mic/speaker, Desk, Lua apps, Pokémon and a Game Boy emulator:
   a fork would diverge at once and could not give back upstream.
4. **Proven drivers.** EPDiy, TPS65185, the Bluetooth audio chip and light
   sleep were already working in the vendor's ESP-IDF code, the same
   framework inkdesk uses.
5. **Control.** Plain ESP-IDF gives direct control of RAM, PSRAM and tasks.
   The witchhunt Metalio port shows the cost of the Arduino layer on the S31:
   light sleep turned off (possible PSRAM corruption on wake) and a
   workaround for SHA faults while deriving the Wi-Fi key (see "From its
   source" below).

The price: reader features CrossPoint already has (EPUB with CSS,
footnotes, KOSync, OPDS, hyphenation, many languages) had to be rebuilt and
are less mature, and upstream fixes are not inherited.

Switching to witchhunt-reader now (it has a Metalio port) is not planned: it
would drop most of inkdesk (Pokémon, audio, the assistant, Lua apps, Desk,
the touch interface), and that port runs without light sleep, so standby
battery may be worse. Keep the ESP-IDF base and keep taking MIT libraries
from the CrossPoint family at library level (`components/crossink_text`,
the progressive JPEG idea below).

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
      `components/metalio_bsp/README.md`). VCOM and standby are done
      (handover notes 2-3 below) and the card is mounted at `/sd`;
      Bluetooth-chip audio is what is left.
- Screen darkness (review of 29 November 2026). In place: VCOM read from the
  Bluetooth chip at boot (the owner's unit has no record and keeps 1200 mV),
  a "black depth" setting Vừa / Đậm / Rất đậm = 1200 / 1600 / 2000 mV (locked
  when the unit has its own VCOM), and for book text "Độ đậm chữ" and
  "Tương phản chữ" −5..+5 with "Làm mịn chữ" (`TextPage::SetTone`, docs/UI.md).
  Still to do:
  - [ ] Temperature for the waveforms: every refresh passes a fixed 25 °C
        (`kTemperatureC` in `metalio_bsp.cc`, `epd_board_ambient_temperature()`
        returns 25, as the vendor does). In the cold the page comes out
        lighter and ghosts more; read the TPS65185 thermistor instead.
        Most worth doing.
  - [ ] Darkness/contrast reach book text only: the interface (menus,
        Pokémon, Hôm nay) keeps the fonts' own tone, and EPUB pictures are
        dithered to 16 grays once at conversion with no brightness/contrast
        control. Extend if the owner finds them too light.
  - [ ] Check on the device: black depth Đậm and Rất đậm (gray background or
        ghosting at a high VCOM?) and text tone −5..+5. Only 1200 mV with the
        default tone has been seen so far.
- [x] CloudZao v2.0.85 drivers compared (30 November 2026; notes in
      `components/metalio_bsp/README.md`, "Newer vendor releases"): mostly
      moved and renamed, no driver fix needed. Taken: "Đánh thức bằng" in
      Nghỉ và tắt máy (power key only by default; also the volume keys, or
      also BOOT), key presses cancelled while the expander cannot be read,
      200 ms accelerometer sampling, the Wi-Fi transmit power capped at
      12 dBm by default with Cài đặt › Nâng cao › "Công suất phát Wi-Fi"
      (8-20 dBm). Owner checked on the device (30 November 2026): a volume
      key and BOOT wake standby; the log shows "tx power cap 48 ... now 48" at
      every Wi-Fi start and a join at -65 dBm; 84 is taken as 80 (20 dBm), so
      that is the top choice. BOOT first did not wake: the key driver's BOOT
      interrupt, made low-level by the wake setup, stayed enabled; it is now
      off while armed and the GPIO wake cause counts as BOOT. Not yet checked:
      "Nút nguồn" alone ignores the volume keys, a key held in a case.
      Physical keys: the small side key at the bottom is POWER, the big one at
      the top is BOOT ("AI").
- [ ] Serial log gone after standby (30 November 2026): once the device had
      rested and woken, COM7 stayed present (Windows: OK) but no byte came,
      even after replugging the cable while awake; only the reset of a flash
      brought the log back. Look at `ReviveUsbSerial` (metalio_standby.cc)
      and the USB Serial/JTAG state after the SD remount.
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
- [x] Books of any size: text cached on the SD card and read through a
      512 KB window (TXT and EPUB); chapter-title TOC fallback.
- [x] TXT: legacy Vietnamese encodings (27 November 2026, owner checked
      on the device). A TXT file without a BOM that is not UTF-8 is
      guessed from its first 64 KB (Windows-1258, TCVN3 or VNI: the decoding
      with the most common Vietnamese words wins; Windows-1258 when none has
      any) and decoded to NFC UTF-8 (`main/vn_legacy.cc`). TXT cache v8.
- [ ] Long-press a word: offline English-Vietnamese dictionary on SD;
      save the word to a word list with its sentence.
- [x] Highlights (27 November 2026, owner checked on the device): hold a
      word 0.6 s (buzz), optionally slide to another word, let go; bar
      "Tô sáng / Xoá tô sáng / Huỷ". Light gray background on the page; list
      from the contents ("Tô sáng ›"); saved per book in
      `/sd/.inkdesk/<key>.hl`, exported to `/sd/notes/<title>.md` on every
      change (`main/highlights.cc`, `main/highlights_view.cc`).
- [x] Notes on highlights (27 November 2026, owner checked on the device):
      "Ghi chú" in the selection bar opens an on-screen keyboard with Telex
      (`main/telex.cc`, `main/note_editor.cc`); saved and exported with the
      highlight. Typing works; fast typing still drops or misplaces about 1
      key in 40 (see handover item 9).
- [ ] `My Clippings.txt` export (Kindle format) next to the Markdown.
- [ ] Reading stats: minutes per day, streak, daily goal.
- [ ] KOSync progress sync, OPDS catalogues, Wi-Fi/USB book transfer (vendor
      has USB MSC and AP/Wi-Fi transfer).
- [ ] Page turns from volume keys, bezel keys and BLE remotes; auto-rotate
      from the accelerometer (vendor has both).

## Phase 2: Desk and standby (3-4 weeks)

- [x] Desk as on the owner's X4 Pro (xteink-pokemon-game, decided 28
      November 2026): its pure code is in `components/desk` (lunar
      calendar, Open-Meteo, PC agent, Pomodoro; its own tests pass on our
      copy). Four pages swiped sideways: main (clock, lunar date, next
      milestone, weather card with rain and AQI, PC strip, reading and
      tasks), month (lunar days, giờ hoàng đạo), PC (one desk-agent serves
      both devices), Pomodoro; a landscape main page when stood sideways.
      Drawn with our UI kit, not LVGL. Done 28 November 2026 (docs/UI.md),
      not yet tried on the device; PC agent address typed (no mDNS yet).
- [~] Standby faces refreshed once a minute under the vendor's light sleep
      (Desk's face while charging, 28 November 2026; current not measured);
      measure current and set a target (for example more than a week of
      standby).
- [ ] Calendar (ICS), local to-do list, frontlight schedule.
- [ ] Word of the day and current book on the standby face.

## Phase 3: mic, speaker and AI assistant (4-7 weeks)

Plan of 29 November 2026, details (Vietnamese) in
[docs/plan-audio-ai-apps-emulator.md](docs/plan-audio-ai-apps-emulator.md).
Mic/speaker and the text half of the assistant can start in parallel.

**Mic and speaker (1-2 weeks)**
- [x] BSP `metalio_audio`: the Bluetooth audio chip in mode 1 (local amp +
      mic): UART1 AT (`AT+RX=2`, 700 ms, `AT+MODE=1` → `SET MODE 1`), one
      owner of UART1 shared with the VCOM read; I2S as slave (the chip clocks
      it), 16 kHz, 32-bit stereo slots, capture shifted right 12 and clipped
      to 16 bit (`docs/vendor/ble_chip-audio-protocol.md`).
- [x] Capture and playback queues in PSRAM; software volume until the AT
      volume command is confirmed; audio path powered down when idle and in
      standby (mode 4 is not integrated anywhere).
- [x] Opus codec (`78/esp-opus-encoder`, as the vendor) for xiaozhi.
- [x] A "Ghi âm" test (hold to record 10 s, release to play, WAV to SD) and a
      mic-on mark in the status bar whenever it captures.
      Built and tried on the device 29 Nov 2026 (branch claude/feat-audio-912ca1):
      mic on the left slot, 16 kHz with no samples dropped, playback clear
      with no hum during panel refreshes, Opus 13 ms to encode a 60 ms frame,
      standby entered after closing. Not measured: the idle current.

**Assistant (3-5 weeks)**

Built 29 November 2026 on branch `claude/feat-ai-8b7455`: the firmware builds
and the host tests pass (`tools/host-render/test_ai.sh`, 150 checks of the
wire formats). Not yet tried on the device or against the live servers
(no keys, no flash yet): the boxes below say "built", not "works".
- [x] (built) `AiProvider` (`main/ai_provider.*`): streamed text ask;
      `AiVoice` (`main/ai_voice.*`): push-to-talk sessions with the states
      idle / connecting / activation / ready / listening / thinking /
      speaking / error, the transcript, the answer's voice. One task owns
      mic, speaker and connection. Device tools (`AiDeviceTools`): current
      page, selection, add a note (to the selection), dictionary, Pomodoro,
      list and open books; nothing for OTA, reset, keys or deleting, and
      xiaozhi's `system` commands are ignored.
- [x] (built) **xiaozhi by default** (`main/ai_xiaozhi.*`): OTA call, the
      6-digit code shown with a QR code to xiaozhi.me and polled every 5 s,
      WebSocket `hello` (Opus 16 kHz mono 60 ms), `listen start/stop`
      (manual), `stt` / `tts` sentences, Opus answer decoded at the server's
      rate, MCP `initialize` / `tools/list` / `tools/call`. The server's
      firmware offer is ignored. Server address: Cài đặt › Trợ lý AI ›
      Xiaozhi › Địa chỉ server.
- [x] (built) **Gemini** (`streamGenerateContent` SSE; Live with activity
      start/end, 16 kHz up, 24 kHz down), **ChatGPT** (Chat Completions SSE;
      Realtime GA events, 24 kHz both ways) and **Claude** (Messages API SSE,
      `anthropic-version: 2026-10-21`, effort low, server-side fallbacks for
      Opus/Sonnet 5.5). Default models are the fast, cheap ones
      (gemini-2.5-flash, gpt-5-mini, claude-haiku-5-5), changeable per vendor.
      Claude's voice: the lender's speech to text (REST), Claude's stream cut
      into sentences, each read by the lender's text to speech while the
      next streams; text only without a Gemini or ChatGPT key.
- [x] (built) Keys: typed on the device or pasted on the device's page
      `/ai` (a 6-digit pairing code in the QR code's URL; the key only in the
      POST body), NVS namespace `ai`, sent only in headers (`x-goog-api-key`,
      `Authorization`, `x-api-key`), never logged; the screen shows "…ab12";
      "Xóa key". TLS checked against the certificate bundle; mbedTLS now
      allocates in PSRAM (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`, as the vendor).
- [x] (built) Reader: "Hỏi AI" on the selection bar (Giải thích / Dịch /
      Tóm tắt) and "AI" in the reading menu (the page, or the chapter up to
      the page); the answer streams into pages, read aloud when "Đọc trả
      lời bằng giọng" is on.
- [x] (built) Thêm › Trợ lý AI: hold "Giữ để nói" or BOOT ~0.45 s to talk,
      let go to send; a short BOOT press goes back; conversation in pages
      (latest first, swipe for older); closes 60 s after the last turn with
      Wi-Fi and audio off.
- [ ] On the device: xiaozhi activation and a conversation; each vendor's
      text answer with the owner's keys; pulling the network mid-answer (the
      code gives up after 25 s without data, the WebSocket after 25 s
      without a pong); no key in the log.
- [ ] Measure internal RAM (Wi-Fi + TLS + audio; the voice task logs the
      free and minimum internal heap when a session is ready and when it
      ends) and battery per session type. If joining Wi-Fi fails or hangs,
      check the WPA key SHA fault first (see "From its source" below).
      30 November 2026: idle internal heap was ~170 KB free (278 KB on 28
      November, before audio, AI, Lua, Game Boy and BLE). Moved to PSRAM:
      the book server's upload/download buffers (24 KB), the App object
      (8.4 KB), the Game Boy block table (4 KB); Wi-Fi/LWIP buffers from
      PSRAM (CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP). Static internal RAM
      234 -> 197 KB. Built, not yet flashed: check the "heap int=" status
      line (expect ~205 KB idle), sending a book over Wi-Fi, the Game Boy
      speed, Wi-Fi throughput. Next if needed: per-task stack watermarks and
      the Bluetooth controller's internal heap.
- [ ] Read-aloud with cloud TTS; voice notes transcribed into book notes.
- [ ] Later: typed questions on the Trợ lý screen; tools for Claude's voice
      (Messages API tool use); keep the conversation across a reconnect.

**Next voice ideas (owner, 29 November 2026).** Each is a device tool the
assistant calls (as `add_note` and `pomodoro` are now: xiaozhi MCP, Gemini
and ChatGPT function calls, Claude tool use once its voice has tools), so the
model hears the request and the device does the work; the screen always shows
what was set.
- [ ] Reminders and alarms by voice ("đặt báo thức 6 giờ sáng", "nhắc tôi
      gọi mẹ lúc 8 giờ tối mai"): tools `set_alarm` / `add_reminder` /
      `list_reminders` / `cancel_reminder` taking an ISO time the model works
      out from the device clock (given in the tool description or the
      session's first message). Stored on the device (NVS or SD), shown on
      the Desk (`desk_view`, beside the calendar) and in standby; a timer
      wake from standby at the time (`s31_sleep.cc`), the speaker rings and
      the frontlight blinks, any key stops it. Needs a valid clock (NTP or
      RTC); repeats (daily, weekdays) later.
- [ ] Voice notes: "ghi chú: ..." becomes a note. In a book, the existing
      `add_note` (the selection or the page); elsewhere, a notes list of its
      own (SD, Markdown, one file per day) with the words the server heard
      and, optionally, the WAV beside them. Overlaps "voice notes transcribed
      into book notes" above.
- [ ] To-do by voice: `add_todo` / `list_todos` / `complete_todo` /
      `remove_todo` on a list on SD (a Markdown checklist, editable on a
      computer through the Wi-Fi page), shown on the Desk and ticked by
      touch. Removing asks for a spoken or tapped yes; it is the only delete
      a tool may do, and only of to-dos.
- [ ] Live interpreting: a mode of the Trợ lý screen ("Phiên dịch", two
      languages picked, e.g. Việt ⇄ Anh): each turn heard is spoken back in
      the other language, both lines on screen. Gemini Live and ChatGPT
      Realtime with a system prompt ("translate only, never answer");
      xiaozhi only if its agent is set up for it on xiaozhi.me. Push to talk
      per turn first; hands-free (server voice detection, xiaozhi `listen`
      auto) later, the mic mark on all the while it listens. Watch battery
      and internal RAM over a long session.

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

**Apps from the SD card (3-5 weeks): Lua only, with two-device play**
(decided 29 November 2026; no vendor ELF apps; details in
[docs/plan-audio-ai-apps-emulator.md](docs/plan-audio-ai-apps-emulator.md)).
- [x] Lua 5.4 "smudge" engine from xteink-pokemon-game (CrossSmudge, MIT;
      its 52 apps are in `apps/`, plus our Pomodoro): `main/lua_runner` with
      a 2 MB PSRAM heap per app, a bytecode cache on the card, a sandbox
      (own folders only, no io/os system calls, no bytecode, 15 s per
      callback), run on its own 48 KB PSRAM stack (`lua_task`); an error
      shows a message. `smudge.*` drawn by `main/lua_canvas` at 684x1216 / 16
      grays: 480x800 scaled (default), centred, or the whole panel, per app
      (manifest `display`, or the app's page); touch, long press, BOOT = back,
      volume and touch keys (`apps_app.h`). *Not yet tried on the device.*
- [x] Apps in `/sd/.inkdesk/apps/<id>/` (`manifest.json`), also reading
      `/.crosspoint/apps/`; "Ứng dụng" in Thêm with icon, name, guide ("?"),
      an app's page (open, guide, display); apps run in tools/sim
      (`app <id>` script step) and in `tools/host-render/test_lua_apps.sh`.
- [x] App store (`main/app_store`, "Cửa hàng" in Ứng dụng): our `apps/catalog.json`
      on GitHub (xteink-pokemon-game's if ours does not answer) over Wi-Fi;
      install, update (saved data kept), remove; downloaded beside the app and
      swapped in only when complete. The host test installs every catalog
      entry from the repository's `apps/` and starts it. *Needs this branch
      on `main` for the GitHub catalog to list Pomodoro and the two-reader
      games; not yet tried over a real connection.*
- [x] Two-device play (`main/peer_link`, `main/link_radio`; API and wire
      format in `apps/README.md`): host test with two simulated peers passes,
      caro, cờ tướng and tiến lên play whole games over it in the host test.
      *Not yet tried between two devices.* Plan was: a sandboxed link API for Lua (e.g.
      `smudge.link_*`): pair two devices with a 4-digit code shown on screen,
      then short messages (≤ ~250 bytes) between the same app on both, on that
      app's own channel; no raw sockets. Transport: **ESP-NOW** first (direct,
      no router; `esp_now.h` is in ESP-IDF 6.1 for esp32s31), UDP broadcast on
      the same Wi-Fi as a fallback, an internet relay maybe later. Turn-based
      games need no native speed. Two-device modes for caro, cờ tướng and
      tiến lên first. The same API in the xteink firmware would let a Metalio
      play an Xteink (its chips have ESP-NOW too).
- Why not the vendor's ELF apps (dropped 29 November 2026): native code with
  no sandbox (a bug takes the firmware down; an app can read NVS, where the
  Wi-Fi password and the AI keys live unencrypted, since NVS encryption needs
  eFuses); their `xz_app_api_t` would have to be rebuilt on our kit without
  LVGL and followed release by release; their 11 apps are small utilities;
  and their networking only connects out (no UDP bind, broadcast, multicast
  or listening), so it would not give two-device play either.
- Done when 2048, caro, sudoku, solitaire and Pomodoro run on the device, a
  failing app only shows a message, and two devices finish a game of caro
  over ESP-NOW.

**Game Boy emulator (3-6 weeks): Game Boy and Game Boy Color only**
(decided 29 November 2026; no NES or other systems).
- [ ] Peanut-GB (DMG, MIT) and Walnut-CGB (CGB, MIT) from
      xteink-pokemon-game; ROMs supplied by the owner in `/sd/games` (never
      bundled); a game library (recent, favourites).
- [ ] Picture 160x144 x4 = 640x576 centred, touch D-pad and A/B/Start/Select
      under it, volume keys; BLE gamepad later. GBC colours dithered to 16
      grays.
- [ ] Screen stage 1: fast EPDiy waveform (DU/A2) on the game area only,
      4-6 pictures a second, periodic cleaning.
- [ ] Battery saves (`.sav`) and quick saves (`.state`) on SD, saved on
      standby; sound through the speaker (after the mic/speaker work);
      emulator on one core, drawing on the other; Wi-Fi off while playing.
- [ ] Screen stage 2, research: per-pixel pulse scan as InkBoy/PaperBoy
      (~30 scans a second estimated, pokemon-src
      `docs/development/metalio-e-ink4-plus.md`). Image-retention / panel
      risk: short trials, cleaning, an off switch, measured before default.
      Written (29 November 2026, not yet tried on the device):
      `metalio_panel_pulse_*` (display/pulse_plan.h, pulse_scan.c): a
      scanner task feeds the LCD peripheral its own lines, scans back to
      back up to 85 a second while anything moves, one push of the
      METALIO_REFRESH_GAME ladder per pixel and scan (same four levels, DC
      bounded by one swing), a new picture every emulated frame; CLEANs
      every 45 s resynchronise it. Off by default: game menu row "Màn hình:
      Ổn định / Nhanh (thử nghiệm)". Gives up after 3 stalled scans and
      falls back to the waveform. Host test:
      `components/metalio_bsp/tests/test_pulse_plan.sh`. To check on the
      device: the "pulse scan:" log (scans a second, plan time), trails and
      grays in motion, heat, retention after a long session; then tune
      the ladder (CONFIG_METALIO_GAME_SWING_FRAMES) and the scan rate
      (CONFIG_METALIO_PULSE_SCAN_HZ). Not yet: a higher pixel clock for
      shorter scans, saturation pushes for deeper black and white.
      First trial on the owner's unit (29 November 2026): stage 1 fine but
      grays nearly black (the DU table's 2 and 4 of 12) -> menu row "Mức
      xám game" (Đậm / Vừa / Sáng / Rất sáng, default Vừa = 3 and 6);
      fast mode no visibly faster and more ghosting (a full swing still
      needs 12 scans; retargeting drifts the model) -> the menu now shows
      pictures and scans a second of the last stretch of play.
      Second trial: stage 1 ~4 pictures a second, fast mode up to ~26, but
      in both the old picture showed through after a few updates until a
      manual clean; grays fine at "Vừa". Cause: a 12-push swing where the
      panel's DU needs 18, so every update stopped short. The swing is now
      a setting ("Độ rõ hình game": Nhanh 12 / Cân bằng 15 / Rõ nét 18,
      default 18), and the area clean flashes black/white before GC16.
      Third trial (serial log captured): swing 18 applied and changed
      nothing, so under-drive was not the cause; the in-between grays were.
      Partial updates leave a gray a little off each time (it depends on
      the pixel's history) and that adds up; only black and white
      saturate. New default "Kiểu hình game: Đen trắng chấm": grays as
      4x4 ordered dots (85 -> 5/16 white, 170 -> 10/16), updates on the
      panel's B/W DU (METALIO_REFRESH_FAST). Owner: "much better".
      Measured: stage 1 260-273 ms an update (~2.8-3/s, the 20-frame DU is
      ~235 ms of it); fast mode 52-62 scans/s while busy but the planner
      took 7-19 ms a scan, only ~4.5 pictures/s reached it, and it looked
      jerkier than stage 1, not faster.
      Open, next session:
      * Dark floors (Oak's lab) still ghost more than light ground. Likely
        cause: the vendor DU (complete_du_build) adds 4 black pushes to
        black->black on every update of the area (keep_black LUT), so a
        pixel that stays black collects extra black drive update after
        update and no longer whitens fully when it turns. Try the game
        ladder with B/W only (MODE_DU4, dots, swing 18: 0<->18, DC
        balanced, no tails) instead of METALIO_REFRESH_FAST, or a DU copy
        without the black tail; compare in Oak's lab.
      * Speed: the B/W DU is the floor (~4/s at best). Faster needs a
        shorter B/W swing (e.g. 10-12 pushes) relying on the deep clean
        when the picture stands still, as the X4 Pro does at 40%.
      * Fast mode: plan state and drive frames went to PSRAM ("drive
        frames in PSRAM" in the log), the planner shares core 0 with the
        drawer (lower priority) and holds the engine mutex the drawer's
        pulse_frame needs. To try: drive frames and per-row state in
        internal RAM (4-bit packed state), plan only the rows of the
        changed boxes, hand pictures over without the lock (double
        buffer), drawer on the emulator's core or higher priority. With
        B/W targets a pixel crosses 18 scans of grays: fewer, larger steps
        may look less smeared. Gamepad reconnect errors in the same log
        (status 13/9) were reconnects with the pad away: expected.
- Done when Pokémon Red/Gold run at full emulated speed, stage 1 leaves no
  ghosting after cleaning, and saves load back.

- [ ] Pokémon companion rewarded by reading and learning time.
- [ ] Send books/articles to the device (Telegram bot or small web page);
      progress sync with the owner's Xteink X4.

## Ideas to consider (from eFlower, 29 November 2026)

eFlower 1.0.1 is another firmware for this device
(trungtypo.com/blog/eflower-metalio-4-plus; based on Witch(hunt) Reader and
CrossPoint Reader; licence not stated on that page, so take ideas, not code).
Not planned yet; weigh these while improving the reader:

1. Read a chapter aloud (TTS), once mic/speaker is in: volume by a right-edge
   swipe or the volume keys, BOOT to start/stop. Prefer the voices of the AI
   provider the owner has a key for (or xiaozhi). eFlower also uses Edge-TTS
   (free Vietnamese voices Hoài My, Nam Minh), but that is the Edge browser's
   unofficial service and may be blocked at any time: an extra at most.
2. API keys through a QR code: eFlower shows a device code and the key is
   pasted on a web page (needs their server). Ours without a server: a QR
   code pointing at the device's own Wi-Fi page (`book_server.cc`) to paste
   the key; `qrcodegen` is already used in `wifi_view.cc`. Fold into the
   assistant work (Phase 3).
3. Reader gestures (none of these exist yet): pinch to change the font size,
   a long edge swipe to jump 10 pages, hold the bottom edge for a bookmark,
   hold mid-page for the dictionary, top-edge / left-edge swipes for the
   frontlight; all remappable in Cài đặt › Điều khiển.
4. Auto page turn every 5-120 s, or off. Auto turns must not credit the
   Pokémon reading time (the X4 game excludes them as anti-cheat).
5. Reading stats: pages per minute, time left to finish the book, a 30-day
   chart (on top of `reading_stats`).
6. Library as a 3x3 cover grid as well as a list, tabs Thư mục / Tất cả sách,
   tested up to ~2,000 books.

Already in inkdesk: firmware update from the SD card (`updater.cc`,
`inkdesk-update.bin`), the browser flasher (`tools/web-installer`), and the
pixel-clock drop on a display-bus error (EPDiy). Not worth taking: drawing
EPUBs with their own CSS (inkdesk converts to text and lays out itself, which
is steadier and faster on e-ink) and rewriting the partition table on flash.

### From its source (witchhunt-reader, read 29 November 2026)

github.com/trungtypo-png/witchhunt-reader, MIT (Dave Allie; a fork of
Witch(hunt) Reader, itself from CrossPoint): code may be reused with credit.
There is no `eflower-1.0.0` branch, only `master` and `metalio-plus-app-pr`
(the Metalio board support, ~540 lines in `lib/hal/HalBoardSupport.cpp`,
`HalPowerManager.cpp`, `HalGPIO.cpp`, `partitions_metalio_plus.csv`); no TTS
or QReader code is published. It builds with Arduino (pioarduino), not plain
ESP-IDF, so its S31 workarounds may be toolchain-specific.

Check on the device:
- [ ] **Light sleep and PSRAM.** They turn light sleep off on this board:
      "The S31 core in this toolchain can corrupt PSRAM on light-sleep wake"
      (`HalBoardSupport::allowsLightSleep()`). Our standby light-sleeps in
      60 s slices (`s31_sleep.cc`, as the vendor does on IDF 6.1). Test: fill
      a PSRAM block with a pattern, run hundreds of standby slices, check it
      after each wake; fix (or move to deep sleep) if it ever changes.
- [ ] **Wi-Fi WPA key on the S31.** They found SHA faults in both IDF SHA
      paths and in software SHA on the Wi-Fi task while deriving the WPA key,
      and run PBKDF2 on a task of its own (`__wrap_esp_fast_psk`). We have no
      such workaround: if joining a network ever fails or hangs, look here
      first; otherwise note that it works on plain IDF.

Ideas:
- Deep-sleep standby woken by the power key through the TCA9555 expander
  INT; the INT is shared with the accelerometer, so on wake they probe the
  power key at once and go back to sleep if it was not pressed (counting the
  rejected wakes). Could replace the 30-minute power-off for long standby.
- Living beside the vendor firmware: they keep the vendor partition table
  (vendor in one OTA slot, theirs in the other), a private NVS partition
  (`witch_nvs`) and Wi-Fi settings in RAM, and their OTA update skips a slot
  holding another firmware (`OtaBootSwitch.cpp`). Not for us now (inkdesk has
  its own table), but a way to let owners switch back without reflashing.
- Reader code worth porting (MIT): progressive JPEG (`lib/ProgressiveJpeg`;
  inkdesk skips progressive JPEGs in EPUBs), building the next page while the
  panel refreshes (`BuildDuringRefresh.h`), KOReader auto-sync
  (`KOReaderAutoSync`, already planned), a footnote sheet, a printed-page
  input, a "finished book" screen, a library index for many books, Markdown
  (`lib/Md`) and XTC.
- Their web plugins with a host allow-list: only as a reference for how the
  Lua link/network API keeps apps to the hosts they declare.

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
2. ~~Default UI language~~ Decided 28 November 2026: Vietnamese and
   English (a language setting; Vietnamese stays the default).
3. ~~AI backend~~ Changed 29 November 2026 (replaces the 28 November
   "Gemini only, no backend, no xiaozhi"): **xiaozhi by default** on the
   public xiaozhi.me server (activation code, model and voice chosen there),
   plus the owner's own keys for Gemini, ChatGPT and Claude called straight
   from the device (keys in NVS, never in the firmware, URLs or the log; TLS
   checked). Claude borrows speech-to-text and text-to-speech from Gemini or
   ChatGPT. See Phase 3.

4. ~~Interface~~ Decided 28 November 2026: design A+ with touch gestures
   (tabs Hôm nay / Thư viện / Khám phá / Cài đặt, pull-down quick panel,
   controls by number of choices), our own drawing kit. See
   [docs/UI.md](docs/UI.md).
5. ~~SD-card apps~~ Decided 29 November 2026: Lua only, with a link API for
   two-device play (ESP-NOW first); the vendor's ELF apps dropped (Phase 5).
6. ~~Emulator scope~~ Decided 29 November 2026: Game Boy and Game Boy Color
   only (Phase 5).

## Handover notes (state on 27 November 2026, end of session)

**Where things are**
- Code: WSL Ubuntu-26.04, `~/inkdesk-metalio` (Windows path
  `\\wsl.localhost\Ubuntu-26.04\home\ubuntu\inkdesk-metalio`). Branch
  `main`, pushed to `origin` (github.com/thebitsworld/inkdesk-metalio,
  private). `rewrite/bsp` was fast-forwarded into `main` on 27 November
  2026 with the owner's agreement; work on `main` from now on. The old
  vendor tree stays in the tags below. Run git inside WSL.
- Tags `vendor/v2.0.83`, `fork/vendor-tree-2.0.83` (pushed) keep the vendor
  tree for reference. Remote `upstream` = CloudZao (push disabled).
- Build: `. ~/esp/v6.1/export.sh`, then `idf.py --preview set-target esp32s31`
  once (only when `sdkconfig` is missing; delete it after changing
  `sdkconfig.defaults`), then `idf.py build`.
- Second PC (Windows user `quang`, from 27 November 2026): same WSL layout
  (`~/inkdesk-metalio`, ESP-IDF in `~/esp/v6.1`, `get_idf` alias), gh/SSH
  logged in as thebitsworld, Windows Python 3.13 + esptool 5.7; the device
  is on **COM9** there. Flash from PowerShell:
  `powershell -ExecutionPolicy Bypass -File \\wsl.localhost\Ubuntu-26.04\home\ubuntu\inkdesk-metalio\tools\flash\flash.ps1 -Port COM9`
- Flash (Windows, device on **COM7**): `tools\flash\flash.ps1 -Port COM7`
  (app only; `-Full` only when `partitions.csv` changes). Serial log:
  `python tools\flash\readlog.py COM7 20` right after flashing (boot log).
  Wake the device first if it shows "Đang nghỉ" (USB is gone in standby).
- PC preview without the device: `bash tools/host-render/render.sh <book.txt|book.epub> [outdir] [toc-index] [--check]`
  (`--check` pages through the whole book through the text window). Test
  books copied from the owner's Downloads: `~/testbooks/` in WSL.
- Backup of the original flash (dpReader 1.6.8):
  `C:\Users\VuTQ\metalio-backups\20261127-1125-dpreader.backup.bin`
  (restore with `tools\flash\restore.ps1`). eFuses clean.

**Working on the device** (owner checked): panel, touch, keys, frontlight
(power key), gauge/charger, RTC (time not set: VL flag), accelerometer; SD
at `/sd`; library of `.txt`/`.epub` in `/sd/books`; reader (Bitter 14,
headings Bitter 16 bold, justified, position saved in NVS, last book
reopened on boot, no ghosting); EPUB as text with cache in `/sd/.inkdesk/`
and table of contents (touch the middle of a page); USB drive mode
("Chép qua USB" in the library). Page turn: layout 75-150 ms + GL16 refresh
~0.73 s; clean refresh every 8 turns ~1.55 s.

**Known problems, in priority order**
1. **Large books: fixed, owner checked on the device (27 November 2026):**
   "Trùng Sinh" converted in 23.8 s, window load 97 ms, paging and TOC
   jumps fine, PSRAM free 14.4 MB while reading. Books are
   now converted once to `/sd/.inkdesk/<hash>-<size>-v3.txt` (EPUB chapter
   by chapter, TXT streamed, so the 8 MB TXT limit is gone) plus a `.toc`
   index written last; the reader keeps a 512 KB window of that text
   (`TxtBook::Window`), positions stay byte offsets into it, and old caches
   of the same book are deleted. "Trùng Sinh": full 13.7 MB, 998 TOC entries
   from "Chương N:" paragraphs (its NCX has only "Start", no h1-h4). Host
   check `render.sh <book> <out> --check` pages through the whole book and
   compares every break with a full-text layout (passes for it and for 20 MB
   UTF-8/UTF-16 TXT). A "Đang chuẩn bị sách…" screen shows during the
   first conversion (`TxtBook::Open` callback).
2. **Standby: done, owner checked on the device (27 November 2026).** After
   5 min without touch/keys (not in USB mode or the hardware test) a band
   "Đang nghỉ" covers the bottom of the page and `metalio_standby_*`
   (`components/metalio_bsp/src/metalio_standby.cc`, port of vendor
   `power_hw_light_sleep_once`) parks SD, TPS, EPD bus, accelerometer INT,
   cuts P5 and light-sleeps in 60 s slices; the power key wakes it (that
   press does not switch the frontlight); 30 min of standby sends the
   power-off pulse (both timeouts now set on the settings screen). Checked: banner, wake by power key, page redraw, touch
   and keys after wake; RTC trace `previous_sleep ... phase=9` = clean exit.
   Not yet checked: standby current (needs a meter), the 30 min power-off
   on battery and on USB power.
3. VCOM: read at boot (`src/metalio_vcom.cc`: UART1 to the Bluetooth chip,
   `AT+RX=2`, `AT+MODE=1`, `AT+RDATA=470` -> `V1|-mV|panel`). The owner's
   unit answers `AT ERROR` (no record), so it keeps 1200 mV, the same as
   the vendor's default "black depth" level (1200/1600/2000 mV). A
   black-depth setting is on the settings screen (locked to the panel's own
   value when the Bluetooth chip has a record).
4. EPUB italic/bold: done (cache v4). Style marks U+E001..E004 in the text
   (`text_page.h`), from `<i>/<em>/<cite>/<b>/<strong>`, CSS class rules
   (`.c`, `span.c`) in the book's stylesheets and `style=""`; fonts Bitter
   14 italic/bold/bold-italic. Positions saved against an older cache are
   mapped by skipping the marks (`MapUnstyledPosition`; checked on 8268
   host probes and on the device: 13673543 -> 13673555).
   EPUB pictures: done (cache v6, owner checked on the device). JPEG
   (baseline) and PNG from `<img>` and SVG `<image>` are decoded at
   conversion (`components/image_decode`: TJpgDec, pngle, miniz inflate,
   ROM-clashing symbols renamed), scaled to the text box, dithered to 16
   grays and stored in `<stem>.img`; the text gets a picture line
   `U+E005 WxH@offset` (`!` = own page, for picture-only chapters such as
   covers). Pictures are never split across pages. Skipped: < 48 px,
   GIF/SVG, progressive JPEG. Device: 61 pictures decoded in 15.4 s; a cover
   page draws in ~260 ms.
   Footnotes and hyphenation: done (cache v7, owner checked on the device).
   A short `<a href="#…">` inside `<sup>` (or with note/footnote/fnref in
   type/class/role) becomes a note mark U+E006; the `.toc` index lists
   mark -> target offsets. The reader underlines the label; a tap opens a box
   with the note text, any tap/key closes it. Hyphenation: Liang with the
   en-US patterns (`main/hyphenator.cc`, `assets/hyph-en-us.pat.txt`), only
   for books declared `en` and < 1 % non-ASCII letters (Calibre labels
   Vietnamese books `en`); TXT < 0.5 %. Old positions are mapped by
   `MapOldPosition(path, pos, old_version)`.
5. Battery: done (owner checked). `src/metalio_battery.cc` monitor task
   (3 s) keeps level/mV/charging (`metalio_battery()`); the charger's
   low-battery hook draws "Pin đã cạn: máy tự tắt." before the cut. Icon +
   percentage in the reader and library footers (`main/battery_icon.cc`).
   USB diagnostic line removed.
6. Settings screen: done (owner checked). "Cài đặt" in the library header;
   rows for black depth, standby after, power off after, light colour,
   light level, clean refresh every N pages; tap a row to cycle, saved in
   NVS namespace `settings` (`main/settings.cc`, `main/settings_view.cc`).
7. Old Vietnamese TXT encodings: done, owner checked on the device
   (27 November 2026, from a second PC: user `quang`, same WSL layout, the
   device on **COM9** there). Test files `thu-tcvn3.txt`, `thu-vni.txt`,
   `thu-cp1258.txt` (the built-in sample encoded by Unikey) are in
   `/sd/books`; all three read right, and the device's cache of `thu-vni`
   (3385 bytes) matches the host conversion. `main/vn_legacy.cc`:
   `DetectTextEncoding` (UTF-8 unless invalid sequences are more than 1/20
   of the multi-byte ones; then the legacy decoding of the first 32 KB with
   the most hits in a list of common Vietnamese words) and `LegacyDecoder`
   (streaming; the last letter is held back for marks that may follow in
   the next chunk). Byte tables in `main/vn_legacy_tables.h`, generated by
   `tools/encodings/gen_vn_legacy_tables.py` (Python codecs for
   Windows-1258/1252; glibc iconv TCVN5712-1 for TCVN3 0xA0-0xFF, Windows-1252
   for 0x80-0x9F, where VN3 files have smart quotes, not the VN1 capitals).
   VNI = Windows-1252 with modifier bytes after a vowel, turned into
   combining marks. Utf8's NFC does not reorder marks, so the decoder puts
   the dot below before a circumflex/breve (ậ = ạ + ̂) and splits â/ê/ô/ă
   when Windows-1258 adds a dot below. TCVN3 has no toned capitals (old
   documents used a capitals-only font), so those come out lower case.
   Checked: every Vietnamese letter against Unikey's tables (vnconv, GPL:
   used only as a local reference, not in the repo), and a 330 KB CRLF text
   encoded by Unikey to TCVN3, VNI and Windows-1258 (decomposed and
   precomposed) comes back identical through `render.sh`; UTF-8 text is
   byte-identical to before; UTF-8 with stray bytes stays UTF-8; a Latin-1
   French line reads right. TXT caches are now v8 (`kTxtCacheVersion`);
   EPUB caches stay v7.
8. Highlights: done, owner checked on the device (27 November 2026).
   `TextPage` records a box per drawn word (`WordHits`) and draws `Mark`
   ranges as a gray background behind words (gap to the next word filled
   when the mark goes on); pages without marks are pixel-identical to
   before (host check). The main loop times each touch: held >= 0.6 s is a
   long press (`App::WantsLongPress`, buzz when it starts to count);
   `ReaderView::WordRangeAt` picks the words nearest the press and release
   points (40 px slop). `Highlights` merges overlapping ranges, stores
   begin/end/time/quote/note (tab-separated, escaped) and, when a cache
   version moves the text, finds each quote again within 32 KB (searching
   the text without marks). Host test: `render.sh <book> <out> --hl` (add,
   merge, reload, moved text, remove; draws the result). Not done:
   `My Clippings.txt`; highlights of the built-in sample are not kept.
9. Notes and the on-screen keyboard: done, owner checked (27 November 2026).
   Word suggestions added 28 November (item 10).
   - Flow: hold words -> bar "Tô sáng / Ghi chú / Xoá / Huỷ" -> "Ghi chú"
     (adds the highlight if needed) -> `NoteEditor` (header "‹ Huỷ" /
     "Lưu ›", quote, text box, keyboard: letters with "Hoa" (one capital),
     "Xoá", "?123"/"ABC" layer, "Telex" space, "Dòng" newline). BOOT cancels.
     `Highlights::SetNote` saves + exports. The list shows "Ghi chú: …".
   - Telex (`main/telex.cc`, classic tone placement hòa/thủy/người, double
     key undoes, z removes the tone): host test `bash tools/host-render/test_telex.sh`
     (59 cases, all pass). `ComposeVietnamese` (vn_legacy.cc) is shared with
     the legacy decoders. Host render of the editor:
     `render.sh <book> <out> --hl --note "<keys>"` ('^' capital, '<' backspace).
   - Speed: each update = draw ~80 ms + DU refresh ~390 ms (20-frame DU
     waveform scans the whole panel; a smaller area is not faster). So the
     keyboard acts on press, queues every press (`PressQueue` in
     app_main.cc, filled by the touch feed task through the new BSP
     `metalio_touch_set_contacts_cb`) and redraws once per batch, refreshing
     only the cursor's lines.
   - Lost/wrong keys, what was found with per-press logs (`ESP_LOGD` "press
     x,y -> key" in note_editor.cc; "keyboard closed: N presses seen" in
     app_main.cc): (1) the BSP read only touch point 1, so a finger landing
     before the previous lifted was lost -> both FT6336 points with IDs;
     (2) quick taps between two samples show only as a lift event -> lifts
     reported too, a lift of an unseen ID counts once (`OnTouchContacts`);
     (3) touch feed task raised to `configMAX_PRIORITIES - 1` (no "scan
     underrun" seen in typing tests or page turns); (4) the a..l row had
     36 px dead margins -> nearest key in the touched row; (5) touch x reads
     ~5 % too large on the owner's unit (a -2 px, h +20, m +30) -> keyboard
     x scaled by 0.95 (removed 28 November, see item 10).
   - Last test (owner, 3 lines of "mot hai ba bon nam sau bay tam chin muoi"):
     "mỏ hai ba bon nam sau by tam chin muoi", "mit hai …", "… xhin muoi":
     1-2 slips per 40 keys, neighbour keys (o/i, c/x) or a missed key. Its
     log (146 presses, 12 of them caught only at their lift, so fix (2)
     matters) is in WSL `~/logs/keyboard-test-2026-11-27.log` with every
     "press x,y -> key" line. Analysed (100 letter presses): after the 0.95
     x scale most keys are centred (h +1, i -2, m +2, n -3, u +1 px), taps
     land ~8 px low (rows are 96 px: harmless); "a" is hit at the very left
     edge (-44 px, caught by the nearest-key rule); the slips are spread,
     not bias: t and c ~-24 px, o -10 px with single taps at -28 (o->i,
     t->r, c->x). Spread is ~15-20 px against a 34 px half key, so a fixed
     correction cannot remove them; a word-level fix can (pick the nearest
     valid Vietnamese syllable by key distance: "mor"/"mit" -> "mot",
     "xhin" -> "chin"). Ideas if it must get
     better: wider hit tolerance from the per-press offsets, a y bias (taps
     land ~+10 px low), word suggestions; the 6 mm keys are the real limit.
   - BSP edits (marked `inkdesk:`, listed in components/metalio_bsp/README.md):
     metalio_touch.c two contacts + lifts, contacts callback, feed priority.
10. Word suggestions on the note keyboard: built, host-tested and flashed
   (28 November 2026), not yet checked by the owner on the device. The
   owner still mistypes a lot (6 mm keys); left as is for now, the reader
   comes first (item 11).
   - A bar of 3 words between the text box and the keyboard (text box 72 px
     shorter). Touching one replaces the word being typed and adds a space.
     Nothing is replaced on its own: space keeps what was typed.
   - `main/suggest.cc` `SuggestWords(keys)`: the Telex keys of the current
     word (`TelexComposer::WordKeys`, re-spelled after a backspace; the
     suggestion goes in with `ReplaceWord`). Matches by fold (no marks):
     marks typed must be in the word, missing ones may be added ("mot" ->
     một, "mos" -> mới); shorter input completes ("ngu" -> người); slips
     (a neighbour key, a key too many or missing) match only words of the
     same length, at a cost of 16-20 levels (4 levels = twice as common):
     "mor"/"mit" -> một, "xhin" -> chín, "by" -> bay. ~0.1 ms per word on a PC;
     the device logs "draw+suggest N ms" per update (ESP_LOGD).
   - Words: `main/vn_syllables.h`, 3500 syllables sorted by fold with a
     level, generated by `tools/suggest/gen_vn_syllables.py` from books
     (counts only; the books stay out of the repo). This table came from
     three Vietnamese web novels in the owner's Downloads, so it leans to
     fiction ("việt" is rare, "ngươi" common); regenerate from more general
     text when some is at hand.
   - Host tests: `bash tools/host-render/test_suggest.sh [-v]` (19 cases),
     `test_telex.sh` (+ WordKeys/ReplaceWord cases); `render.sh ... --note`
     takes '#1'..'#3' to touch a suggestion.
   - Same day, owner's asks: touch x correction removed (0.95, then 0.975:
     the owner saw x typed as z; the suggestion bar fixes slips instead).
     Layout as Gboard: letters / "?123" (1-0; @ # ₫ _ & - + ( ) /;
     "=\<" * " ' : ; ! ? backspace) / "=\<" (~ ` | • √ … ÷ × § ∆; $ € £ ¥ ^ °
     = { } \; "?123" % “ ” – © [ ] backspace; < > by the space). Shift,
     backspace and enter are drawn icons (the UI font has no arrows, nor
     π ™ ✓, hence … “ ” – in their places). Shift: one capital, touched
     twice caps lock (bar under the arrow), third time off. Host render:
     `--note` takes UTF-8 symbols and walks the three layers.
   - To check on the device: is the bar easy to hit (y 724-796, x split in 3), does an update stay one refresh, are the
     words the right ones while typing without marks.
11. Reader: layout settings, menu, touch gestures: done, owner checked on
   the device (28 November 2026).
   References studied (in WSL `~/ref`, shallow clones): CrossInk
   (uxjulia/CrossInk), CrossPoint (crosspoint-reader/crosspoint-reader),
   its touch port crosspoint-reader-papers3, dpReader31 (docs only, closed
   source, same device).
   - Settings (global, NVS, like dpReader 1.4.4+): font size 12/14/16/18/20
     (Bitter, 4 styles each, heading = bold of the next size; new fonts by
     `make-reader-fonts.sh` with `XTEINK=~/ref/CrossInk`, app now 2.1 MB,
     49 % free), line spacing 1,0-1,7 (of the font's own line height;
     1,2 = the old +7 px), margin 12-72 px, justified/left, first-line
     indent on/off, paragraph gap 0/10/20/32. `Settings::Layout()`,
     `Setting::kDeviceCount` keeps them off the settings screen.
   - `ReaderView::SetLayout` changes fonts/style/box and restarts the page
     list from the same first byte (pages are laid out on the fly, nothing
     to rebuild). Pictures are shrunk at draw time when the box is narrower
     than at conversion (`TextPage::DrawImage` scales, nearest pixel).
   - Menu (bottom sheet from y 560, the page stays visible above and
     changes live, GRAY refresh per change): chapter + %, progress track
     (touch to jump, to the start of that paragraph; chapter ticks when
     <= 40 chapters), "‹ Chương | Mục lục | Chương ›", steppers for size /
     spacing / margin, cycle buttons for alignment / indent / paragraph gap.
     Closes on a touch above it, a pull down, or any key.
   - Touch on the page (`OnReaderTouch`): swipe left/right (>= 60 px,
     mostly horizontal) turns; a vertical swipe (>= 100 px) opens the menu;
     tap left third back, right third forward, middle third menu (was: the
     contents). Footnote marks and long-press selection as before.
   - Footer: %, battery, chapter, and a hairline that is black as far as
     the book is read.
   - Host: `render.sh <book> <out> --reader "menu;598,848;close;next"`
     writes page-rN.png per step (ReaderView, Settings, battery stubbed).
   - Next ideas from the references: frontlight by vertical swipe on the
     left/right edge (dpReader), status bar choices, go to % keypad,
     bookmarks, a sans font (Lexend) for reading, per-book overrides
     (CrossInk), word/letter spacing, refresh-every setting in the menu.
12. Edge light, bookmarks, sans font: done, owner checked on the device
   (28 November 2026).
   - Partitions (owner's choice): LittleFS 1.44 MB (0x170000, unused so
     far), the rest split over the two OTA slots, 0x730000 (7.2 MB) each:
     app 2.7 MB, 64 % free. The -Full flash erased NVS (settings, reading
     positions); highlights, notes and bookmarks are on the SD card.
   - Light from the page edges (dpReader): a vertical drag starting within
     48 px of the left edge sets brightness, of the right edge warmth
     (`Frontlight::SetWarmth`, 0 cool .. 100 warm), 600 px for the full
     range, live while the finger moves (`App::OnTouchMove` from the hold
     loop), saved at lift (`Settings::SetLightLevel/SetLightWarmth`, NVS
     "lightpct"/"warmth"; the settings screen's colour/level choices set
     them again). Up from off switches the light on, down to 0 off; warmth
     only with the light on. A tap at the edge still turns the page.
   - Bookmarks (`main/bookmarks.cc`, `<cache>/<key>.bm`: offset, time, first
     60 characters): a ribbon at the top right of a marked page; touch the
     top right corner (110 x 100 px) or the ribbon button in the menu's
     chapter row to toggle. The menu's nav row is now "‹ Chương | Mục lục |
     Dấu trang | Chương ›"; the list reuses TocView (title/link/empty text
     are parameters now; "Mục lục ›" goes to the contents).
   - Font family: Bitter or Lexend Deca (12-20 pt, regular/italic/bold;
     bold stands for bold italic; heading = bold of the next size), a fourth
     cycle button in the menu. `make-reader-fonts.sh` takes FAMILY/PREFIX.
     App 2.7 MB (35 % of the old 4 MB slot; see the partitions below).
   - Host: `--reader` steps also take `mark`.
13. Working alone through docs/REFERENCES.md "Worth taking next", in order
   (owner's request, 28 November 2026: do them one by one, the owner tests
   everything on the device afterwards; not flashed, not pushed). **Start
   here next time: continue the list from the first item not marked done;
   then flash (-Full not needed) and hand the owner a test list.**
   - Done (built, host-rendered, committed, NOT tested on the device):
     1. Footer choices (c447304): settings rows "Chân trang bên trái/phải",
        "Vạch tiến độ"; pages left in the chapter are estimated from this
        page's bytes.
     2. Sleep screen with the cover (3f78257): "Khi nghỉ hiện". EPUB cache
        v8 (the package's cover decoded into the image file, "cover" index
        line; text unchanged): every EPUB is converted again on first open.
     3. Clock set by hand (0658b1f): Settings › Ngày giờ, TZ ICT-7, RTC
        written (BSP `MetalioRtc_SetSystemTime`); footer "Giờ và pin".
     4. Reading stats + daily goal (ed54631): library "Thống kê", stats in
        `<cache>/stats.txt`, sleep screen line. Needs the clock set.
     5. Dictionary (a540864): "Tra từ" first in the selection bar; StarDict
        in /sd/dict (.dict or .dict.dz), English base forms, "Lưu từ" to
        /sd/notes/Từ vựng.md. Host test `test_dict.sh`. IPA phonetics are
        missing from Bitter (shown without those letters).
     6. Search in the book (6ce8b67): magnifier in the menu's chapter row,
        marks/case ignored, up to 200 places in TocView. Speed on the
        device not measured (PC: 90 ms for 14 MB).
     7. Fonts from the card (9c37cd4): CrossInk .cpfont v4 in /sd/fonts
        (`<Name>_<size>.cpfont`), in the menu's "Kiểu chữ" cycle after the
        built-ins; tools/fonts/README.md shows how to make them. Test files:
        WSL ~/ref/cpfonts (NotoSans 16, LexendSD 16/20). CrossInk's
        "reading"/"builtin" intervals lack IPA (U+0250-02AF): add it for
        dictionary phonetics.
     8. Library grid of covers (9c673d7): 3 x 3, thumbnails `<cache>/<key>.thm`
        made when a book is opened; footer button "Danh sách"/"Bìa sách".
        No author/folder filters (the library does not read metadata).
     9. Settings pages, keys, light schedule (a35b79e): settings screen pages
        (11 rows); "Phím âm lượng", "Giữ phím âm lượng" (500 ms: chapter;
        keys then act on release in a book), "Tự bật/tắt đèn lúc".
    10. Wi-Fi (f170f18): Settings › Wi-Fi (scan, join with the keyboard in
        plain mode, saved in NVS "wifi"), NTP clock (+ RTC) on joining when
        unset and by "Lấy giờ", "Gửi sách": web page at http://<ip>/ (PUT
        uploads to /sd/books, .cpfont to /sd/fonts, StarDict to /sd/dict;
        list and delete). Radio off otherwise and before standby. App 3.4 MB.
        Built only: nothing of it ran yet (no Wi-Fi on the host).
   - Skipped: MOBI/AZW3. No sample files could be fetched (Gutenberg blocks
     scripted downloads); KF8 parsing without samples would be guesswork.
     Ask the owner for a few .mobi/.azw3 files.
    11. Word and letter spacing (e82fd71): settings rows "Khoảng cách từ"
        and "Khoảng cách chữ" (the menu is full).
   - Stopped here on 28 November 2026 (owner asleep). Left: per-book
     overrides, KOSync (needs an account), OPDS (catalogue browsing and
     downloads over Wi-Fi, HTTPS), web installer, library filters, MOBI/AZW3
     (sample files needed). Ask the owner which first.
   - Device checks to hand the owner: the footer choices, the sleep screen
     (cover, title frame for TXT), setting the clock and that it survives a
     reset (RTC), the stats after some reading, the goal cycle, that EPUBs
     re-convert once (cache v8) and keep their positions and bookmarks.
     Copy a StarDict dictionary (e.g. an English-Vietnamese one) to
     /sd/dict and look words up; time the first lookup (index scan) and a
     search in a large book.
     Copy ~/ref/cpfonts/*.cpfont to /sd/fonts and cycle "Kiểu chữ"; check
     the load time and that page turns stay as fast.
     Library: the grid, the view button, covers appearing after a book is
     opened. Settings: both pages; volume keys short/long in a book (and
     that the delay of acting on release is acceptable); the light schedule
     at an hour.
     Wi-Fi: scan, join (password), the clock set by NTP, "Gửi sách" from a
     phone (a book, a .cpfont, a dictionary), delete from the page, "Xong";
     watch the log for heap (internal RAM ~278 KB free before Wi-Fi) and
     that standby still works after Wi-Fi was used.
14. KOSync, OPDS, web installer (owner asked for these three next, 28
    November 2026). Built and host-tested; nothing of the network part ran
    on the device yet.
   - KOSync (2b04fd8): main/kosync.cc (protocol, NVS "kosync": server,
     user, MD5 of the password), main/kosync_map.cc (KOReader's partial
     MD5 document id; position <-> XPointer), main/http.cc
     (esp_http_client + certificate bundle, redirects by hand so reads can
     stream). Wi-Fi screen "Đồng bộ KOReader": server/user/password rows,
     "Đăng nhập", "Tạo tài khoản". Reader menu: a two-arrow button left of
     the magnifier (EPUB with a spine table and an account only): pulls;
     if another reader left the book elsewhere, "Đến chỗ đó" / "Gửi chỗ
     này", else pushes. XPointers: the EPUB index now has "spine <offset>
     <entry>" lines (no cache version bump: caches made before lack them and
     the button stays hidden until the book is converted again; the v8
     conversion on first boot of this build writes them). epub_text.cc
     EpubParagraphPath/EpubParagraphAt walk the chapter XHTML with the
     conversion's paragraph rules; `render.sh <book> <out> --kosync`
     checks every spine document's paragraph count and samples positions
     (3 books, all pass). Positions are paragraph-level (".0" text offset).
   - Found while doing it: the EPUB conversion keeps space-only paragraphs
     (spaces between block tags: thiendao has 105k such lines of 212k). They
     seem invisible on the page but waste cache space and paging work.
     Fixing it changes the text: needs a cache version bump and a position
     mapping for older caches (MapOldPosition). Not done.
   - OPDS (2b04fd8): main/opds.cc (parser: navigation and acquisition
     entries, next page, OpenSearch/template search; catalogue list file
     /sd/opds.txt "Name | URL | user | password", Project Gutenberg when
     missing). Wi-Fi screen "Thư viện mạng": catalogues, "+ Thêm địa chỉ
     OPDS…" (keyboard), feeds in TocView, a book page (PanelView) that
     downloads to /sd/books with progress and opens it. Parser test:
     tools/host-render/test_opds.sh. Live feeds could not be fetched from
     the PC: Gutenberg answered "Temporarily Down for Maintenance" to
     scripted requests and Feedbooks is behind Cloudflare, so the test feeds
     are hand-made in Gutenberg's and Calibre's shapes.
   - Web installer: tools/web-installer/index.html (esptool-js 0.7.1 from
     jsDelivr, which has the ESP32-S31 and its stub): connect (checks the
     chip), back up 16 MB to a file, install (update = app at 0x20000; full
     = bootloader, table, blank NVS + otadata, app, as flash.ps1 -Full),
     restore a 16 MB backup. pack.sh copies the build into firmware/ (not in
     git); serve with `python3 -m http.server -d tools/web-installer 8000`.
     Not run yet (no browser here).
   - Device checks: Wi-Fi › "Đồng bộ KOReader": enter a user and password,
     "Tạo tài khoản" (or log in with a KOReader account); open an EPUB, read
     a few pages, menu › sync button: expect "Đã gửi vị trí …". In KOReader
     (phone) open the same file, sync: it should land on the same paragraph;
     read on, sync there, then sync on the reader: expect the choice screen
     and "Đến chỗ đó" to land on KOReader's paragraph. Watch the log for
     "Http" lines (internal heap before TLS) and "sync: server …".
     Wi-Fi › "Thư viện mạng" › Project Gutenberg: browse, search, download
     a book, "Đọc ngay". Add a Calibre server if there is one.
     Web installer: open it on the PC (pack.sh, http.server), connect, back
     up (keep the file), "Cập nhật" install; later try "Khôi phục" with the
     backup only if a way back is wanted.
   - Left from the list: per-book overrides, library filters, MOBI/AZW3
     (sample files needed), the space-only paragraphs above.
15. Device session, 28 November 2026 (owner testing, live serial log).
   - Owner checked OK: reading, footer, reading settings, Wi-Fi join and
     NTP clock, KOSync manual sync (pulled CrossInk X4 Pro's place and
     jumped there; binary document ids match CrossInk), TTF fonts.
   - Fixed: Wi-Fi never joined (04a3dc3): JoinNetwork took the SSID by
     reference to wifi_password_for_ and cleared it first (empty SSID,
     ESP_ERR_WIFI_SSID). Joining now logs driver errors and disconnect
     reasons and shows why it failed.
   - Fixed: KOSync "cannot reach the server" (3afccc4): the router's DNS
     (172.29.225.96) timed out for sync.crosspointreader.com (a CNAME to
     railway.app). Public DNS backs the router up, HTTP looks up IPv4 only,
     each request logs its DNS time (first lookup ~9 s, then cached).
   - KOSync: default server https://sync.crosspointreader.com (CrossPoint,
     xteink-pokemon-game); Settings rows "Đồng bộ KOReader" and "Thư viện
     mạng"; options (c78dada): matching binary/file name, ask or take the
     further place, automatic sync. The owner does not want automatic sync
     (keep it off by default).
   - Library covers straight from the EPUB without opening it (28de604).
   - .ttf/.otf fonts from /sd/fonts and its subfolders (ddaa163, 55c7cf7),
     built per size into /sd/fonts/.cache with stb_truetype; no kerning.
   - Not yet tried on the device: OPDS (Gutenberg), web installer,
     dictionary (no StarDict files yet), sending books over Wi-Fi.
   - tools/flash/readlog.py <port> 0 <file> streams the log to the file until
     stopped; stop it before flashing.

**Gotchas learned this session**
- EPDiy and CrossInk both define `EpdGlyph`/`EpdFont`: app code must not
  include `epdiy.h` (`metalio_bsp.h` keeps it out).
- Stale `gpio_hold` from another firmware can pin outputs (GPIO36 USB
  switch was stuck high after dpReader): release holds before driving pins.
- `FontDecompressor::prewarmCache` scans to the string's end and its 4 page
  slots are never reused: pass one page window and `clearCache()` per page.
- Exceptions are off: a failed `std::string` growth aborts; reserve large
  buffers once and check `heap_caps_get_largest_free_block` first.
- `wsl -- bash -lc '...'` from PowerShell eats `$var`: put loops in script files.
- WSL can shut down between commands and `/tmp` is then empty: keep test
  books in `~/testbooks`, not `/tmp`.
- Running git from Windows on the `\\wsl.localhost` path shows every file as
  changed (mode bits, CRLF): run git inside WSL.
- Read the serial log with `python tools\flash\readlog.py COM7 <seconds>`
  (pyserial), not .NET `System.IO.Ports`: the latter resets the chip on
  open and its stream stalls after ~5 KB, which looked like a boot hang.
- Opening COM7 with .NET resets the chip (USB-serial reset, `rst:0x17`). During
  standby the port disappears; reopening it in a loop rebooted the device
  and looked like a wake. Test standby without the port open, then read the
  boot line `previous_sleep: cycle=N phase=P` (phase 9 = left standby
  cleanly, 6 = between slices).
- New source files in the BSP need `idf.py reconfigure` (sources are
  globbed).
- After USB drive mode the COM port can stay "not functioning" until the
  owner taps Xong (and sometimes replugs).
- `render.sh` turns pages into PNGs with the ESP-IDF Python, which has no
  Pillow on a fresh install: `~/.espressif/python_env/*/bin/python -m pip install pillow`.
- The boot log is only on the serial port while it is open: to see the
  first lines, reset with `python -m esptool --chip esp32s31 --port COMx chip-id`
  and start `readlog.py` right after (read at least 20 s; shorter reads
  stopped before the app's own lines). `TXT encoding: ...` is logged only
  when a book is converted, not when its cache is reused.
