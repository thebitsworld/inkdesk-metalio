# Interface (design A+)

Agreed with the owner on 28 November 2026 from the design boards (claude.ai
artifact "inkdesk UI styles"): style A (shelf, tab bar) with the filters and
stats of B and the menus and −/+ steps of C. Our own drawing kit
(`main/ui.h`), not LVGL.

## Screens

- **Tab bar** at the bottom of the four first-level screens: Hôm nay,
  Thư viện, Khám phá, Cài đặt (`ui::TabBar`). Tapping the current tab again
  goes back to its first level.
- **Hôm nay** (`home_view`): clock, solar and lunar date, the next lunar or
  public holiday, the weather (once Desk fetches it), "Đọc tiếp", today's
  tasks from `<notes>/Việc cần làm.md` (a Markdown task list, a tap ticks
  one), a saved word from `<notes>/Từ vựng.md`, the last 7 days of reading.
- **Thư viện** (`library_view`): "Đọc tiếp" card, chips (all, reading,
  unread, finished), covers 3 a row with progress under each, or a list;
  "Lưới | Danh sách" at the bottom left. Search (the round button) filters
  by title. Holding a book opens its sheet: read, mark as read / unread,
  KOReader sync, convert again (clears the cache), delete (asks twice).
- **Khám phá** (`explore_view`): online libraries, sending books over
  Wi-Fi, USB drive, KOReader sync, reading statistics, Desk.
- **Cài đặt** (`settings_view`): groups with a summary each, then the
  screens of their own (Wi-Fi, KOReader, online libraries, date and time,
  Desk).
- **Bảng nhanh** (`quick_panel`): pulled down from the top edge on any
  screen, reading included. Brightness, white/yellow mix, tiles for the
  light, Wi-Fi, USB and resting now.

## Gestures (`gesture.h`)

| Gesture | Where | Does |
| --- | --- | --- |
| Tap | everywhere | the button or row under the finger |
| Hold 0.6 s | a book in the library | its sheet (it buzzes) |
| Hold 0.6 s | a word in a book | selects words (as before) |
| Swipe left / right | lists | next / previous page (dots at the bottom) |
| Pull down from the top 64 px | everywhere | the quick panel |
| Swipe up, tap below | quick panel | closes it |
| Swipe in from the left 36 px | Settings pages, statistics | back one level |
| Swipe down, tap above | a sheet | closes it |
| Vertical drag at the left / right 48 px | a book | brightness / white-yellow (as before) |

In a book, horizontal swipes still turn pages and BOOT still leaves.

## Controls by number of choices (Settings)

- 2, on/off: a switch (`ui::Toggle`).
- 2-4 short choices: segmented buttons (`ui::Segmented`), applied at once.
- Numbers (size, minutes, %): −/+ (`ui::Stepper`).
- 5-8 choices: a sheet from the bottom (`ui::Sheet`), a tap chooses and
  closes, a tap above it cancels.
- Many choices (reading fonts): a page of their own.

A change redraws only its row (GL16 partial refresh).

## Drawing

- Sizes: `UiSize` in `fonts.h` (Lexend Deca 10-22 pt, bold digits at 36 and
  96 pt for clocks).
- `ui::Shape` draws anti-aliased strokes and fills in a 24-unit box, like
  SVG icons; `ui::DrawIcon` has the set used on screen.
- Host preview: `bash tools/host-render/render.sh <book> <outdir> --reader "<steps>"`
  with steps `home`, `library`, `libhold`, `liblist`, `explore`, `settings`,
  `stap x,y`, `sswipe`, `sback`, `quick`, `uikit`.
