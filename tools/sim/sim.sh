#!/bin/bash
# The inkdesk simulator (Thêm › Pokémon and the reader, on the PC): an SDL2
# window the size of the panel, the mouse as the finger, the real UI code, the
# real game on a directory standing in for the SD card. Run from WSL (WSLg shows
# the window):
#   bash tools/sim/sim.sh [--sd DIR] [--book FILE] [--zoom 0.6] [--time-scale 60]
#                         [--script "tap 500,900; turns 40; shot name"] [--shots DIR]
# See tools/sim/README.md for the keys and the script steps.
set -e
T=$(cd "$(dirname "$0")" && pwd)
H=$T/../host-render
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
SDLROOT=${SDL_DEV:-$HOME/sdl-dev/root}
SD=$HOME/pokemon-sim-sd
SHOTS=/tmp/inkdesk-sim
args=("$@")
for ((i = 0; i < ${#args[@]}; i++)); do
  case "${args[$i]}" in
    --sd) SD=${args[$((i + 1))]} ;;
    --shots) SHOTS=${args[$((i + 1))]} ;;
  esac
done
mkdir -p "$SD/books" "$SD/.inkdesk/cache" "$SD/.inkdesk/apps" "$SHOTS"
# The Lua apps of the repository on the card (newer files only: an app's own saves stay).
cp -ru "$R/apps/." "$SD/.inkdesk/apps/" 2>/dev/null || true
rm -f "$SD/.inkdesk/apps/README.md" "$SD/.inkdesk/apps/catalog.json"
OUT=$SD/.inkdesk
# SIM_FLAGS (e.g. "-fsanitize=address,undefined -g") builds a separate copy with them.
CACHE=${SIM_CACHE:-$HOME/.cache/inkdesk-sim${SIM_FLAGS:+-san}} # SIM_CACHE: a build of its own
BUILD=$CACHE/gen
OBJ=$CACHE/obj
PREV=$(mktemp -d)
mkdir -p "$BUILD" "$OBJ"
cp -a "$BUILD/." "$PREV/" 2>/dev/null || true
mkdir -p "$BUILD/inc"
for n in esp_heap_caps esp_memory_utils esp_timer esp_log; do echo "#include \"$H/host_stubs.h\"" > "$BUILD/inc/$n.h"; done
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
extern "C" uint8_t metalio_panel_get_pixel(int x, int y);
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
# Generated files that did not change keep their old time, so make rebuilds only what changed.
find "$BUILD" -type f | while read -r f; do
  p="$PREV${f#$BUILD}"
  if [ -f "$p" ] && cmp -s "$f" "$p"; then touch -r "$p" "$f"; fi
done
rm -rf "$PREV"

# ---- Build: one object per source, rebuilt when it or a header it includes changes ----
CXXSRCS=(
  "$T/sim_main.cc" "$R/main/pokemon_app.cc" "$R/main/pokemon_battle.cc" "$R/main/pokemon_move_effect.cc" "$R/main/pokemon_reading.cc" "$R"/components/pokemon_store/src/*.cpp
  $R/main/{text_page,fonts,epub_text,txt_book,hyphenator,vn_legacy,highlights,telex,suggest,note_editor,reader_view,bookmarks,settings_view,sleep_image,clock_view,reading_stats,stats_view,dictionary,book_search,sd_fonts,thumbnail,library_view,wifi_view,toc_view,settings,kosync_map,md5,net_util,opds,panel_view,ttf_font,battery_icon}.cc
  "$BUILD/wifi_stub.cc" "$BUILD/kosync_stub.cc"
  $R/main/{lua_canvas,lua_apps,lua_runner,peer_link,link_radio,apps_app,app_store}.cc
  $UI_SRCS
  $ID/src/image_gray.cc
  $CT/Epub/htmlEntities.cpp $CT/EpdFont/EpdFont.cpp $CT/EpdFont/FontDecompressor.cpp $CT/Utf8/Utf8.cpp $CT/InflateReader/InflateReader.cpp
)
CSRCS=("$CT/uzlib/tinflate.c" "$CT/uzlib/uzlib_checksums.c" "$R"/components/lua/src/*.c)
PRE=("$BUILD/hyph.o" "$BUILD/vendor_decoders.o" "$BUILD/qrcodegen.o")
FLAGS="-std=gnu++20 -O1 -w -MMD -MP ${SIM_FLAGS:-} -I$R/components/pokemon_core/src -I$BUILD/gen -DCROSSINK_ENABLE_POKEMON=1 -DPOKEMON_SERVICE_HOST_TEST=1 \
  -I$R/components/pokemon_store/src -I$R/components/pokemon_store/include -I$SDLROOT/usr/include/SDL2 -I$SDLROOT/usr/include/x86_64-linux-gnu \
  -I$BUILD/inc -I$CT/EpdFont -I$CT/Utf8 -I$CT/InflateReader -I$CT/uzlib -I$CT/Memory -I$CT/compat -I$CT/fonts -I$CT/Epub -I$R/main \
  -I$R/components/stb_truetype -I$R/components/lua/src -I$DK -I$R/components/qrcodegen -I$ID/include -I$ID/src \
  -DINKDESK_CACHE_DIR=\\\"$OUT/cache\\\" -DINKDESK_NOTES_DIR=\\\"$OUT/notes\\\" -DINKDESK_DICT_DIR=\\\"$OUT/dict\\\" \
  -DINKDESK_FONT_DIR=\\\"$OUT/fonts\\\" -DMETALIO_SD_MOUNT=\\\"$SD\\\""
MK=$CACHE/Makefile
{
  echo "all: $CACHE/sim"
  OBJS=""
  for s in "${CXXSRCS[@]}"; do
    o="$OBJ/$(echo "$s" | md5sum | cut -c1-8)_$(basename "$s").o"
    OBJS="$OBJS $o"
    printf '%s: %s\n\tg++ %s -c $< -o $@\n' "$o" "$s" "$FLAGS"
    echo "-include ${o%.o}.d"
  done
  for s in "${CSRCS[@]}"; do
    o="$OBJ/$(echo "$s" | md5sum | cut -c1-8)_$(basename "$s").o"
    OBJS="$OBJS $o"
    printf '%s: %s\n\tgcc -O2 -w %s -I%s -c $< -o $@\n' "$o" "$s" "${SIM_FLAGS:-}" "$CT/uzlib"
  done
  printf '%s: %s %s\n\tg++ $^ %s -l:libSDL2-2.0.so.0 -lm -o $@\n' "$CACHE/sim" "$OBJS" "${PRE[*]}" "${SIM_FLAGS:-}"
} > "$MK"
make -s -j"$(nproc)" -f "$MK"

# ---- Run, then turn the shots (PGM) into PNG ----
rm -f "$SHOTS"/*.pgm "$SHOTS"/*.png
"$CACHE/sim" --shots "$SHOTS" --book "$R/main/assets/sample_vi.txt" --apps-mirror "$R/apps" "$@"
PY=$(ls ~/.espressif/python_env/*/bin/python 2>/dev/null | head -1)
"${PY:-python3}" - "$SHOTS" <<'PYEOF'
import glob, sys
from PIL import Image
for f in sorted(glob.glob(sys.argv[1] + "/*.pgm")):
    Image.open(f).save(f[:-4] + ".png")
    print(f[:-4] + ".png")
PYEOF
