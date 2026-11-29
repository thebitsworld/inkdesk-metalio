# What inkdesk learns from other e-reader firmware

Other firmware for this device, or for readers like it, and what inkdesk has
taken from each, is taking now, or could take next. Notes date from 28 November
2026. Update this page when an idea is adopted or dropped.

**Rule for closed firmware (dpReader, DuoReader):** take ideas from their public
pages only. Do not use their binaries, and do not decompile or copy them.
DuoReader's licence forbids reverse engineering and redistribution.

## The references

| Firmware | Device | Source | Where |
|---|---|---|---|
| CrossInk (uxjulia/CrossInk) | Xteink X4/X3 (buttons, no touch) | Open (MIT) | WSL `~/ref/CrossInk` |
| CrossPoint (crosspoint-reader) | Xteink X4 | Open (MIT) | WSL `~/ref/crosspoint-reader` |
| CrossPoint Paper S3 port (juicecultus) | M5Stack Paper S3 (touch) | Open | WSL `~/ref/crosspoint-reader-papers3` |
| dpReader31 (dephia31) | **Metalio E-INK4 Plus** (this device) | Closed; docs and screenshots only | WSL `~/ref/dpReader31` (docs, releases) |
| DuoReader, Beta 1.0.2 | **Metalio E-INK4 Plus** (this device) | Closed; public page only | https://duoreader.pages.dev/ |

inkdesk already uses code from the CrossInk family: EpdFont, Utf8, uzlib
(`components/crossink_text`), and `fontconvert.py` for the built-in fonts.

## Already adopted

| Idea | From | In inkdesk |
|---|---|---|
| Reading layout settings: size, line spacing, margins, alignment, indent, paragraph spacing | CrossInk, CrossPoint | `Settings::Layout`, reader menu (ROADMAP item 11) |
| Settings shared by every book, not per book | dpReader 1.4.4+ | NVS "settings" |
| A bottom sheet over the page that previews each change live | CrossInk "drawer" | `ReaderView::DrawMenu` |
| Keep the reading position when the layout changes, by text offset | CrossInk (`visibleTextOffset`) | Page starts are byte offsets; `SetLayout` restarts from the same byte |
| Tap zones: left third back, rest forward, middle opens the menu | CrossInk, CrossPoint | `App::OnReaderTouch` |
| Swipe left/right turns the page; a vertical swipe opens the menu | CrossInk, dpReader | Thresholds 60 px horizontal, 100 px vertical |
| Light from the edges: left edge brightness, right edge warmth, live while dragging | dpReader | `App::OnTouchMove` (item 12) |
| Bookmarks, list, jump | dpReader, CrossInk | `main/bookmarks.cc`, ribbon in the top right corner |
| Progress track in the menu, touched to jump | CrossInk (go to %), CrossPoint toolbar | Menu row 2 |
| Thin progress line in the footer | CrossInk status bar | `DrawFooter` |
| Lexend Deca and Bitter as reading fonts, built with CrossInk's settings (`--2bit --compress --darken-aa`) | CrossInk | `tools/fonts/make-reader-fonts.sh` |
| Clean refresh every N pages | CrossInk, CrossPoint, dpReader | Settings, "Làm sạch màn hình" |
| On-screen keyboard laid out like Gboard | (owner's request) | `main/note_editor.cc` |
| Status bar choices: left/right ends, a book or chapter progress line, clock | CrossInk | Settings "Chân trang …", `ReaderView::DrawFooter` |
| Sleep screen with the book's cover, % read, battery, today's reading | DuoReader, dpReader | `ReaderView::ShowSleepScreen` |
| Power-off screen choices (text, a chosen or random picture as JPEG/PNG/BMP from a card folder the owner picks, `/sleep` by default, cover, reading stats, dark, blank), also for standby | CrossInk (xteink-pokemon-game sleep screens) | Settings "Nghỉ và tắt máy", `main/sleep_image.cc`, `App::DrawOffScreen` |
| Reading stats per day, daily goal, streak, 7-day bars | dpReader, DuoReader | `main/reading_stats.cc`, `main/stats_view.cc` |
| Dictionary on a held word (StarDict, dictzip), save the word | CrossInk, DuoReader | `main/dictionary.cc` |
| Search in the book, marks and case ignored | DuoReader | `main/book_search.cc` |
| Fonts from the SD card (CrossInk .cpfont v4) | CrossInk, DuoReader | `main/sd_fonts.cc`, `tools/fonts/README.md` |
| Library as a grid of covers | DuoReader | `main/library_view.cc`, `main/thumbnail.cc` |
| Volume keys: direction, hold for chapters (500 ms) | dpReader | Settings "Phím âm lượng", "Giữ phím âm lượng" |
| Frontlight on/off by the hour | dpReader | Settings "Tự bật/tắt đèn lúc" |
| Word and letter spacing | CrossInk | Settings "Khoảng cách từ/chữ" |
| Wi-Fi: send books from a phone's browser, network time | dpReader, DuoReader | `main/wifi.cc`, `main/book_server.cc`, `main/wifi_view.cc` |
| KOReader position sync (KOSync): partial-MD5 document ids, XPointer positions | CrossPoint (`lib/KOReaderSync`), all | `main/kosync.cc`, `main/kosync_map.cc`, reader menu sync button |
| OPDS catalogues: browse, search, download | CrossPoint, dpReader, DuoReader | `main/opds.cc`, Wi-Fi › "Thư viện mạng" |
| Install from the browser (Web Serial, esptool-js): back up, install, restore | dpReader, DuoReader | `tools/web-installer/` |

## Worth taking next (ranked by value for the effort)

Items 1-12 and 14 below were done on 28 November 2026, except MOBI/AZW3
and library filters (see the table above and ROADMAP handover items 13-14).
Still open: MOBI/AZW3 (needs sample files), per-book overrides, library
filters.


1. **Status bar choices** (CrossInk): clock, battery, page within the chapter,
   time left in the chapter or book, book %, chapter title. Each item can go
   left, centre or right, and the bar can be hidden. dpReader shows
   "Chương 3 · …" and "Trang 42 / 100 (42%)".
2. **Lock/sleep screen with the book's cover** (DuoReader, dpReader): a large
   framed cover with the time, % read, battery and today's reading time.
   DuoReader adds the lunar date (lịch âm). inkdesk shows a band "Đang nghỉ".
3. **Reading stats and a daily goal** (dpReader, DuoReader, ROADMAP Phase 1):
   minutes today, active days, a 7-day chart, a daily goal.
4. **Dictionary on a word hold** (CrossInk StarDict, DuoReader; ROADMAP Phase 1):
   StarDict files on the SD card, and a word list made into flashcards
   (DuoReader "thẻ học từ vựng").
5. **Fonts from the SD card** (DuoReader, CrossInk, dpReader): with them the
   firmware stops growing with each built-in font. The app is 2.7 MB of a
   7.2 MB slot.
6. **Search in the book** (DuoReader).
7. **More formats**: MOBI, PRC and AZW3 without DRM (DuoReader).
8. **Library**: a cover grid or a list, filters by author and folder (DuoReader).
9. **Wi-Fi**:
   - send books from a phone (DuoReader, dpReader);
   - KOSync position sync (all of them);
   - OPDS catalogues with browse and search (dpReader, DuoReader).
10. **Configurable hardware keys**: short press and long press each get an
    action (dpReader: long press 500 ms, power key 700 ms; a long press does
    not also fire the short one). Volume keys turn pages.
11. **Frontlight schedule** for each channel, on/off times (dpReader).
12. **Install from the browser** with Web Serial and esptool-js (dpReader,
    DuoReader): a backup of the original ROM first, and a restore. inkdesk
    flashes with `tools/flash/flash.ps1`.
13. **Per-book overrides** of the layout (CrossInk): only the fields that
    differ from the global settings are saved.
14. **Word and letter spacing**, darker text, focus/bionic reading (CrossInk).

## Later or bigger

- **AI assistant on the AI key** (DuoReader "Dizi", ROADMAP Phase 3). Ideas:
  - xiaozhi.me, or the user's own API key, as the backend;
  - reading help with the book, chapter and selection as context: explain,
    translate, summarize the page, hard words;
  - English tutoring, voice notes;
  - a robot face whose expression changes with the answer.
- **Decorative reading frames** (DuoReader): a plain frame, or a robot, cat or
  dog peeking over the edge.
- **Music playback, voice recording** (DuoReader).
- **Speed-limit display for driving**, fed by an app over Bluetooth (DuoReader).
  This is outside a reader's scope; noted only.

## Lessons about this hardware from the references

- **Fire touch actions on lift, not on press.** Then a swipe can start on a
  button (dpReader bottom nav). The Paper S3 port turns pages on press, so a
  swipe that starts in a side zone turns twice.
- **Drain touch input for about 200 ms after a screen change** (Paper S3 port
  `clearState`): a finger still down must not act on the new screen.
  inkdesk does this for the note keyboard only.
- **Status bar text a few pixels away from the screen edge** (CrossPoint): it
  avoids ghosting of descenders at the edge.
- **Fewer full flashes** (DuoReader "bớt một lần nháy màn", "nền trắng hơn" by
  VCOM). Page turns use GRAY now, a CLEAN refresh every 8 turns, and the VCOM
  comes from the unit.
- **Two-finger tap** as Back (Paper S3 port). It needs both touch points,
  which the BSP reads since ROADMAP item 9.
