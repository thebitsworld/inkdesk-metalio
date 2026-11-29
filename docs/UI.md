# Interface (design A+)

Agreed with the owner on 28 November 2026 from the design boards (claude.ai
artifact "inkdesk UI styles"): style A (shelf, tab bar) with the filters and
stats of B and the menus and −/+ steps of C. Our own drawing kit
(`main/ui.h`), not LVGL.

## Screens

- **Tab bar** at the bottom of the four first-level screens: Hôm nay,
  Thư viện, Cài đặt, Thêm (`ui::TabBar`; "Thêm" is "more": the apps). Tapping the current tab again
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
- **Thêm** (`explore_view`, more): the apps: file manager, transferring
  files over Wi-Fi (the file manager web page) or USB, online libraries,
  KOReader sync, reading statistics, Desk, Pokémon, Ghi âm; later
  dictionary, translator. The rows share the height above the tab bar.
- **Ứng dụng** (`apps_app`, in Thêm): the Lua apps on the card
  (`.inkdesk/apps`, and `.crosspoint/apps` of a card shared with an Xteink),
  seven a page with icon, name, a line of description and "?" for the
  guide. A tap opens the app, holding a row its page (open, guide, display:
  Phóng to / Giữa / Toàn màn). In an app: BOOT and the left touch key are
  "back", held they leave the app; Vol+/Vol− up/down; the middle and right
  touch keys left/right, the right one held "confirm". "Chơi hai máy"
  (`smudge.link_pair`): Tạo phòng shows a 4-digit code, Vào phòng types it.
  No quick panel while an app runs. A script error shows its message with
  Mở lại / Đóng. **Cửa hàng** (top right; a big button when no app is on the
  card): joins Wi-Fi as the other network features do, lists
  `apps/catalog.json` of the repository on GitHub with Cài / Đã cài /
  Cập nhật; an app's page installs, updates, opens or removes it (removing
  asks twice and keeps what the app saved). Wi-Fi goes off when the store is
  left.
- **Ghi âm** (`recorder_view`, a test of the mic and speaker): hold the round
  button to record (up to 10 s), let go to hear it back; the time and a
  level meter (−60..0 dBFS) move with DU refreshes meanwhile. Each recording
  goes to "/sd/Ghi âm" as a 16 kHz mono WAV (named by date and time, or
  "Bản ghi 001" without a clock). "Nghe lại" plays it again, a tap stops it;
  −/+ or the volume keys set the speaker volume (software, saved). Opening
  it runs the Opus smoke test (its line at the bottom). Back: the back
  button, BOOT or the left touch key; the power key leaves and rests.
- **Mic mark**: whenever the microphone captures, the status line shows a
  black "Mic" pill in its middle (`ui::StatusBar`, any screen).
- **Quản lý tệp** (`files_view`, `file_ops`): the card's folders and files;
  a tap opens a folder, a book, or a .bin in the update screen; holding an
  entry: open, rename, delete (asked twice); "+ Thư mục mới". The open
  book cannot be deleted or renamed.
- **Truyền tệp qua Wi-Fi** (`book_server`): a file manager web page
  (as CrossPoint's): browse, upload into the open folder with progress,
  download, rename, delete, new folder; JSON API under /api. Over a saved
  network, or with none about, the device's own Wi-Fi ("Phát Wi-Fi riêng
  của máy": inkdesk-XXXX, an 8-digit password kept, http://192.168.4.1).
- **Cài đặt** (`settings_view`): groups with a summary each, then the
  screens of their own (Wi-Fi, KOReader, online libraries, date and time,
  Desk).
- **Bảng nhanh** (`quick_panel`): pulled down from the top edge on any
  screen, reading included. Brightness, white/yellow mix, tiles for the
  light, Wi-Fi, USB and resting now.
- **Desk** (`desk_view`, `desk_service`, after the X4 Pro): four pages
  swiped sideways (main, month, PC, Pomodoro); a tap on the main page or
  BOOT leaves. Open from Khám phá, Cài đặt › Desk or the weather on Hôm
  nay. Stood on its side (accelerometer, or "Ngang" in the settings) the
  main page is drawn landscape (`metalio_panel_set_rotation`).
  - Weather: Open-Meteo (forecast and air quality, plain HTTP, no key) for
    the city in Cài đặt › Desk, or the place found from the IP address;
    every 10 minutes on the charger, 30 min / 1 h / 2 h on battery; none
    in the quiet hours. The last forecast is kept in the cache folder.
  - PC: `desk_agent.py` from xteink-pokemon-game's `tools/desk-agent` on
    the PC (the same one the X4 Pro uses), address typed in the settings
    (port 8765 by default); polled every minute on the charger while Desk
    is on screen (Wi-Fi stays on then), else with the weather. No mDNS
    discovery yet.
  - Resting: with "Hiện Desk khi nghỉ" (default: while charging) the
    standby screen is Desk's main page, woken each minute by the timer
    for the clock (a partial refresh, a full one on the hour) and the
    weather when due. On the charger it never powers off.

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

## Keys (Cài đặt › Đọc và phím › Phím và cử chỉ, `key_map`)

As CrossInk's Controls and dpReader's "Phím cứng & cử chỉ": a short and a
long press (0.5 s) for Vol+, Vol−, the side key (BOOT, "AI"), the three
touch keys under the screen, and a short press for power (held 3 s it
powers off), each chosen from one list of actions (pages, chapters, light,
quick panel, reader menu, contents, bookmark, search, sync, Hôm nay,
library, Desk, rest, clean refresh, font size, leave the book). They apply
on the reading page; elsewhere the keys navigate (volume and the right
touch key: next page, the middle touch key: previous page, BOOT and the
left touch key: back one level (the tabs: Hôm nay), the left one held:
Hôm nay). Touch keys by default, the owner's layout: left back / held Hôm
nay, middle left, right right. Switches turn off the
light gestures on the page edges; "Rung khi bấm phím" (off, light, medium,
strong) ticks the motor when a key or touch key goes down, "Rung khi chạm màn hình"
when a finger touches the screen (each key of the on-screen keyboard too). The touch keys are found from the panel's
raw coordinates past the display (y 1600, x 100/200/300, vendor
`TOUCH_VK_*`); a touch there never reaches the screen below.

## Book text's tone (Cài đặt › Trang sách)

As Tenor Reader (reader.tenor.vn, 1.0.7): "Độ đậm chữ" and "Tương phản
chữ" from −5 to +5 (0 as the fonts were made) and "Làm mịn chữ" (off: no
gray edges). `TextPage::SetTone` maps each 2-bit glyph coverage to a gray:
contrast steepens the edges around half ink, darkness moves them (and at
the light end lightens the strokes); from +3 the strokes also get a pixel
wider (faux bold, same spacing), since two edge grays alone change little at
this resolution. The reading menu (swipe up or tap the middle of the page)
has them too: a row "Độ đậm" / "Tương phản" −/+ and "Làm mịn" among its
buttons; the page above it is drawn again with each change. Book text only; the interface keeps
the fonts' own tone.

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

## Firmware update (Cài đặt › Cập nhật phần mềm, `updater`)

As Tenor Reader: the image goes to the OTA slot not running, is checked
(ESP image, SHA-256, chip, project "inkdesk") and boots once; it is kept
when that boot drew its first screen, read the card, has touch and ran 15 s,
else the bootloader goes back (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) and
the device says so once. Refused under 30% battery without the charger.
Sources: "/sd/inkdesk-update.bin" (copied over USB, or any .bin sent on
the Wi-Fi page), or an address typed on the device (downloaded to that
file). The cable (`flash.ps1`, the web installer's update) now writes the
bootloader and the initial otadata with the app, NVS kept, so the app in
ota_0 boots even after an update without the cable.

## Wi-Fi for a task (`EnsureOnline`)

Every task asked for by hand that needs the network (sending books, KOSync
login and syncing a book, online libraries, "Lấy giờ", downloading an
update, the quick panel's Wi-Fi tile) goes the same way: already joined;
else a saved network in reach is joined (up to 8 saved, the last used
first); else the network list comes up, titled with the task ("Chọn mạng
cho: Đồng bộ KOReader"), and the task goes on by itself once a network is
picked or typed; leaving the list gives the task up and goes back to its
screen. Tasks that run by themselves (automatic sync, Desk's weather)
only join a saved network and never bring the list up.
