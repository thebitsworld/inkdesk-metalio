#!/bin/bash
# Host test of the Lua apps and two-device play (test_lua_apps.cc). Run from
# WSL in the repo: bash tools/host-render/test_lua_apps.sh [app-id]
# With an app id, only that app is run (VERBOSE=1 shows what it logs).
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
BUILD=${BUILD:-$(mktemp -d)}
SD=$BUILD/sd
rm -rf "$SD"
mkdir -p "$SD/.inkdesk/apps" "$BUILD/inc" "$BUILD/obj"
cp -r "$R/apps/." "$SD/.inkdesk/apps/"
rm -f "$SD/.inkdesk/apps/README.md" "$SD/.inkdesk/apps/catalog.json"
for n in esp_heap_caps esp_memory_utils esp_timer esp_log; do echo "#include \"$T/host_stubs.h\"" > "$BUILD/inc/$n.h"; done
cat > "$BUILD/inc/metalio_bsp.h" <<'H'
#pragma once
#include <cstdint>
#define METALIO_LOGICAL_W 684
#define METALIO_LOGICAL_H 1216
typedef enum { METALIO_REFRESH_CLEAN, METALIO_REFRESH_FULL, METALIO_REFRESH_GRAY, METALIO_REFRESH_FAST, METALIO_REFRESH_GAME } metalio_refresh_t;
inline int metalio_panel_fast_begin(void) { return 0; }
inline void metalio_panel_fast_end(void) {}
inline bool metalio_panel_fast_active(void) { return false; }
extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray);
extern "C" uint8_t metalio_panel_get_pixel(int x, int y);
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
inline bool MetalioRtc_TimeValid(void) { return true; }
H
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
# Lua and the fonts once (they are big), the rest each time.
for f in "$R"/components/lua/src/*.c "$CT/uzlib/tinflate.c" "$CT/uzlib/uzlib_checksums.c"; do
  o="$BUILD/obj/$(basename "$f").o"
  [ -f "$o" ] || gcc -O2 -w ${SAN:-} -c "$f" -o "$o" &
done
[ -f "$BUILD/obj/fonts.o" ] || g++ -std=gnu++20 -O1 -w -I"$BUILD/inc" -I$CT/EpdFont -I$CT/fonts -c "$R/main/fonts.cc" -o "$BUILD/obj/fonts.o" &
wait
g++ -std=gnu++20 -O1 -g -Wall -Wno-unused-function ${SAN:-} -DMETALIO_SD_MOUNT="\"$SD\"" -DAPPS_MIRROR="\"$R/apps\"" \
  -I"$BUILD/inc" -I"$R/main" -I"$R/components/lua/src" -I"$R/components/desk" \
  -I$CT/EpdFont -I$CT/Utf8 -I$CT/InflateReader -I$CT/uzlib -I$CT/Memory -I$CT/compat -I$CT/fonts -I$CT/Epub \
  "$T/test_lua_apps.cc" "$R"/main/{lua_canvas,lua_apps,lua_runner,peer_link,app_store,ui,text_page,hyphenator,battery_icon}.cc \
  "$R/components/desk/json_lite.cc" $CT/EpdFont/EpdFont.cpp $CT/EpdFont/FontDecompressor.cpp $CT/Utf8/Utf8.cpp \
  $CT/InflateReader/InflateReader.cpp "$BUILD"/obj/*.o "$BUILD/hyph.o" -lm -o "$BUILD/test_lua_apps" 2>&1 | grep -E "error|undefined" | head -40 || true
"$BUILD/test_lua_apps" "$@"
