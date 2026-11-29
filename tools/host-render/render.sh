#!/bin/bash
# Render reader pages on the PC (no device needed): writes PNGs to the given
# directory (default /tmp/inkdesk-pages). Run from WSL in the repo.
#   bash tools/host-render/render.sh [book.txt|book.epub] [outdir] [toc-index] [--check] [--hl] [--note "<keys>"]
# The book goes through TxtBook as on the device; its cache files are kept in
# <outdir>/cache and the whole text is written to <outdir>/text.txt.
# --check also pages through the whole book and compares every page break
# made through the text window with a layout of the full text.
# --hl adds highlights on the first page through Highlights (saved in
# <outdir>/cache, exported to <outdir>/notes), reloads them, draws them and
# checks the round trip.
# --note "<keys>" types the keys on the note editor's on-screen keyboard
# (through its key positions) and saves the screen as page-note.png.
# --kosync checks the KOSync helpers and maps every EPUB paragraph to a
# KOReader XPointer and back.
# --reader "<steps>" opens the book in ReaderView and runs steps separated by
# ";": menu, close, next, prev, mark (bookmark), "cycle N" (setting N's next
# choice), settings (the settings screen), clock (the clock setting), stats (the stats
# screen, from <outdir>/cache/stats.txt), "define <word>" (dictionaries
# from <outdir>/dict), "search <words>" (the results list), thumb (save the
# cover thumbnail), library (the library of <outdir>/sd), wifi and transfer
# (the Wi-Fi screens with made-up networks), kosync, syncchoice, "opds <feed.xml>",
# opdsbook (the KOSync and OPDS screens with made-up data), or "x,y" (a touch on the open menu); the
# screen after each step is page-rN.png.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
TEXT=${1:-$R/main/assets/sample_vi.txt}
OUT=${2:-/tmp/inkdesk-pages}
shift 2 2>/dev/null || shift $#
BUILD=$(mktemp -d)
mkdir -p "$BUILD/inc" "$OUT/cache"
for n in esp_heap_caps esp_memory_utils esp_timer esp_log; do echo "#include \"$T/host_stubs.h\"" > "$BUILD/inc/$n.h"; done
cat > "$BUILD/inc/metalio_bsp.h" <<'H'
#pragma once
#include <cstdint>
#define METALIO_LOGICAL_W 684
#define METALIO_LOGICAL_H 1216
#ifndef METALIO_SD_MOUNT
#define METALIO_SD_MOUNT "/sd"
#endif
typedef enum { METALIO_REFRESH_CLEAN, METALIO_REFRESH_FULL, METALIO_REFRESH_GRAY, METALIO_REFRESH_FAST, METALIO_REFRESH_GAME } metalio_refresh_t;
inline int metalio_panel_fast_begin(void) { return 0; }
inline void metalio_panel_fast_end(void) {}
inline bool metalio_panel_fast_active(void) { return false; }
extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray);
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray);
extern "C" void metalio_panel_clear(void);
extern "C" int metalio_panel_refresh(metalio_refresh_t kind);
extern "C" int metalio_panel_refresh_area(metalio_refresh_t kind, int x, int y, int w, int h);
extern "C" void metalio_panel_set_rotation(int quarter_turns);
extern "C" int metalio_panel_rotation(void);
extern "C" int metalio_panel_width(void);
extern "C" int metalio_panel_height(void);
typedef struct { int level; int mv; bool charging; } metalio_battery_t;
inline metalio_battery_t metalio_battery(void) { return {82, 3900, false}; }
inline bool metalio_audio_capturing(void) { return false; }
H
cat > "$BUILD/inc/metalio_rtc.h" <<'H'
#pragma once
#include <cstdint>
inline bool MetalioRtc_TimeValid(void) { return true; } // the PC's clock
inline bool MetalioRtc_SetSystemTime(int64_t) { return true; }
H
cat > "$BUILD/inc/frontlight.h" <<'H'
#pragma once
enum class FrontlightCct { kWarm = 0, kCool, kBoth, kOff };
H
cat > "$BUILD/inc/metalio_touch.h" <<'H'
#pragma once
#include <cstdint>
typedef struct { bool ok; uint32_t samples, read_errors, irqs; int last_error, raw_x, raw_y, irq_level, pause_depth; } metalio_touch_stats_t;
inline metalio_touch_stats_t metalio_touch_stats(void) { return {}; }
H
cat > "$BUILD/inc/nvs.h" <<'H'
#pragma once
#include <cstddef>
#include <cstdint>
typedef int esp_err_t;
typedef uint32_t nvs_handle_t;
enum { ESP_OK = 0, ESP_FAIL = -1 };
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
inline esp_err_t nvs_open(const char*, nvs_open_mode_t, nvs_handle_t*) { return ESP_FAIL; } // no saved positions
inline esp_err_t nvs_get_u32(nvs_handle_t, const char*, uint32_t*) { return ESP_FAIL; }
inline esp_err_t nvs_set_u32(nvs_handle_t, const char*, uint32_t) { return ESP_FAIL; }
inline esp_err_t nvs_get_str(nvs_handle_t, const char*, char*, size_t*) { return ESP_FAIL; }
inline esp_err_t nvs_set_str(nvs_handle_t, const char*, const char*) { return ESP_FAIL; }
inline esp_err_t nvs_get_u8(nvs_handle_t, const char*, uint8_t*) { return ESP_FAIL; }
inline esp_err_t nvs_set_u8(nvs_handle_t, const char*, uint8_t) { return ESP_FAIL; }
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
inline esp_err_t nvs_erase_key(nvs_handle_t, const char*) { return ESP_OK; }
inline void nvs_close(nvs_handle_t) {}
H
# Wi-Fi is the device's: a stand-in that has one saved network.
cat > "$BUILD/wifi_stub.cc" <<'CC'
#include "wifi.h"
Wifi& Wifi::Get() { static Wifi w; return w; }
std::vector<Wifi::Network> Wifi::Scan() { return {{"Nha Minh 5G", -48, true}, {"Cafe Sach", -70, false}, {"TP-Link_A1B2", -82, true}}; }
bool Wifi::Connect(const std::string&, const std::string&) { return false; }
bool Wifi::ConnectSaved() { return false; }
void Wifi::Stop() {}
std::string Wifi::SavedSsid() const { return "Nha Minh 5G"; }
void Wifi::Forget() {}
void Wifi::Forget(const std::string&) {}
bool Wifi::ConnectKnown(const std::string&) { return false; }
std::vector<std::string> Wifi::SavedSsids() const { return {"Nha Minh 5G", "Van phong 2.4G"}; }
bool Wifi::IsSaved(const std::string& s) const { return s == "Nha Minh 5G" || s == "Van phong 2.4G"; }
bool Wifi::SyncTime() { return false; }
CC
# KOSync's account is the device's (NVS, network): a stand-in with none.
cat > "$BUILD/kosync_stub.cc" <<'CC'
#include "kosync.h"
KoSync& KoSync::Get() { static KoSync k; return k; }
CC
# No network on the PC preview: requests get no answer.
cat > "$BUILD/http_stub.cc" <<'CC'
#include "http.h"
HttpResponse HttpRequest(const char*, const std::string&, const HttpHeaders&, const std::string&, size_t) { return {}; }
CC
# Desk's fetch task: no tasks on the PC (the fetch is refused).
mkdir -p "$BUILD/inc/freertos"
cat > "$BUILD/inc/freertos/FreeRTOS.h" <<'H'
#pragma once
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
H
cat > "$BUILD/inc/freertos/task.h" <<'H'
#pragma once
typedef void (*TaskFunction_t)(void*);
inline int xTaskCreate(TaskFunction_t, const char*, unsigned, void*, unsigned, void*) { return 0; }
inline void vTaskDelete(void*) {}
inline void vTaskDelay(unsigned) {}
H
ID=$R/components/image_decode
# The interface kit and the screens built on it (design A+).
DK=$R/components/desk
UI_SRCS="$R/main/pokemon_view.cc $R/main/pokemon_art.cc $R/components/pokemon_core/src/*.cpp $R/main/ui.cc $R/main/gesture.cc $R/main/explore_view.cc $R/main/quick_panel.cc $R/main/home_view.cc \
  $R/main/desk_view.cc $R/main/desk_service.cc $R/main/key_map.cc $R/main/safe_file.cc $R/main/file_ops.cc $R/main/files_view.cc $BUILD/http_stub.cc \
  $DK/Lunar.cpp $DK/Pomodoro.cpp $DK/DeskWeather.cpp $DK/OpenMeteo.cpp $DK/AgentStats.cpp $DK/json_lite.cc"
gcc -O1 -w -I"$BUILD/inc" -I$ID/src -c $ID/src/vendor_decoders.c -o "$BUILD/vendor_decoders.o"
gcc -O1 -w -c $R/components/qrcodegen/qrcodegen.c -o "$BUILD/qrcodegen.o"
# The firmware embeds the hyphenation patterns with EMBED_TXTFILES; same symbols here.
cat > "$BUILD/hyph.S" <<S
.section .rodata
.global _binary_hyph_en_us_pat_txt_start
_binary_hyph_en_us_pat_txt_start:
.incbin "$R/main/assets/hyph-en-us.pat.txt"
.byte 0
.global _binary_hyph_en_us_pat_txt_end
_binary_hyph_en_us_pat_txt_end:
S
gcc -c "$BUILD/hyph.S" -o "$BUILD/hyph.o"
python3 "$R/components/pokemon_core/gen/gen_headers.py" "$BUILD/gen" >/dev/null
g++ -std=gnu++20 -O1 -w -I$R/components/pokemon_core/src -I"$BUILD/gen" -DCROSSINK_ENABLE_POKEMON=1 -I"$BUILD/inc" -I$CT/EpdFont -I$CT/Utf8 -I$CT/InflateReader -I$CT/uzlib -I$CT/Memory \
  -I$CT/compat -I$CT/fonts -I$CT/Epub -I$R/main -I$R/components/stb_truetype -I$DK -I$R/components/qrcodegen -I$ID/include -I$ID/src -DINKDESK_CACHE_DIR="\"$OUT/cache\"" \
  -DINKDESK_NOTES_DIR="\"$OUT/notes\"" -DINKDESK_DICT_DIR="\"$OUT/dict\"" -DINKDESK_FONT_DIR="\"$OUT/fonts\"" -DMETALIO_SD_MOUNT="\"$OUT/sd\"" \
  "$T/render_host.cc" $R/main/text_page.cc $R/main/fonts.cc $R/main/epub_text.cc $R/main/txt_book.cc \
  $R/main/hyphenator.cc $R/main/vn_legacy.cc $R/main/highlights.cc $R/main/telex.cc $R/main/suggest.cc $R/main/note_editor.cc $R/main/reader_view.cc $R/main/bookmarks.cc $R/main/settings_view.cc $R/main/sleep_image.cc $R/main/clock_view.cc $R/main/reading_stats.cc $R/main/stats_view.cc $R/main/dictionary.cc $R/main/book_search.cc $R/main/sd_fonts.cc $R/main/thumbnail.cc $R/main/library_view.cc $R/main/wifi_view.cc "$BUILD/wifi_stub.cc" "$BUILD/kosync_stub.cc" $R/main/toc_view.cc $R/main/settings.cc $R/main/kosync_map.cc $R/main/md5.cc $R/main/net_util.cc $R/main/opds.cc $R/main/panel_view.cc $R/main/ttf_font.cc $R/main/battery_icon.cc $UI_SRCS "$BUILD/hyph.o" $ID/src/image_gray.cc "$BUILD/vendor_decoders.o" "$BUILD/qrcodegen.o" \
  $CT/Epub/htmlEntities.cpp $CT/EpdFont/EpdFont.cpp $CT/EpdFont/FontDecompressor.cpp $CT/Utf8/Utf8.cpp \
  $CT/InflateReader/InflateReader.cpp -x c $CT/uzlib/tinflate.c $CT/uzlib/uzlib_checksums.c -lm -o "$BUILD/render_host"
rm -f "$OUT"/page*.pgm "$OUT"/page*.png
"$BUILD/render_host" "$TEXT" "$OUT" "$@"
PY=$(ls ~/.espressif/python_env/*/bin/python 2>/dev/null | head -1)
"${PY:-python3}" - "$OUT" <<'PYEOF'
import glob, sys
from PIL import Image
for f in sorted(glob.glob(sys.argv[1] + "/page*.pgm")):
    Image.open(f).save(f[:-4] + ".png")
    print(f[:-4] + ".png")
PYEOF
rm -rf "$BUILD"
