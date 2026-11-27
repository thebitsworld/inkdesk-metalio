#!/bin/bash
# Render reader pages on the PC (no device needed): writes PNGs to the given
# directory (default /tmp/inkdesk-pages). Run from WSL in the repo.
#   bash tools/host-render/render.sh [book.txt|book.epub] [outdir] [toc-index]
# For an EPUB the converted text is also written to <outdir>/text.txt.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
TEXT=${1:-$R/main/assets/sample_vi.txt}
OUT=${2:-/tmp/inkdesk-pages}
BUILD=$(mktemp -d)
mkdir -p "$BUILD/inc" "$OUT"
for n in esp_heap_caps esp_memory_utils esp_timer esp_log; do echo "#include \"$T/host_stubs.h\"" > "$BUILD/inc/$n.h"; done
cat > "$BUILD/inc/metalio_bsp.h" <<'H'
#pragma once
#include <cstdint>
extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray);
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray);
H
g++ -std=gnu++20 -O1 -w -I"$BUILD/inc" -I$CT/EpdFont -I$CT/Utf8 -I$CT/InflateReader -I$CT/uzlib -I$CT/Memory \
  -I$CT/compat -I$CT/fonts -I$CT/Epub -I$R/main \
  "$T/render_host.cc" $R/main/text_page.cc $R/main/fonts.cc $R/main/epub_text.cc $CT/Epub/htmlEntities.cpp \
  $CT/EpdFont/EpdFont.cpp $CT/EpdFont/FontDecompressor.cpp $CT/Utf8/Utf8.cpp $CT/InflateReader/InflateReader.cpp \
  -x c $CT/uzlib/tinflate.c $CT/uzlib/uzlib_checksums.c -o "$BUILD/render_host"
rm -f "$OUT"/page*.pgm "$OUT"/page*.png
"$BUILD/render_host" "$TEXT" "$OUT" ${3:+"$3"}
PY=$(ls ~/.espressif/python_env/*/bin/python 2>/dev/null | head -1)
"${PY:-python3}" - "$OUT" <<'PYEOF'
import glob, sys
from PIL import Image
for f in sorted(glob.glob(sys.argv[1] + "/page*.pgm")):
    Image.open(f).save(f[:-4] + ".png")
    print(f[:-4] + ".png")
PYEOF
rm -rf "$BUILD"
