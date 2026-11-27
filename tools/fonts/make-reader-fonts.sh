#!/bin/bash
# Generate inkdesk's built-in reading fonts with CrossInk's fontconvert.py.
#   bash tools/fonts/make-reader-fonts.sh
# Needs the TTFs from xteink-pokemon-game (XTEINK=path, default ~/xteink-pokemon-game)
# and a Python venv with fonttools, freetype-py, pyyaml, zopfli (created on
# first run at ~/.venvs/fontconvert).
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd)
XTEINK=${XTEINK:-~/xteink-pokemon-game}
SRC=$XTEINK/lib/EpdFont/builtinFonts/source
OUT=$R/components/crossink_text/fonts
VENV=~/.venvs/fontconvert

if [ ! -x "$VENV/bin/python" ]; then
  python3 -m venv "$VENV"
  "$VENV/bin/pip" install -q -r "$XTEINK/lib/EpdFont/scripts/requirements.txt"
fi

# Same render settings CrossInk uses for its reading fonts.
ARGS=(--2bit --compress --pnum --darken-aa --zopfli)
SIZE=${SIZE:-14}
for style in ${STYLES:-Regular}; do   # e.g. STYLES="Regular Bold Italic"
  lower=$(echo "$style" | tr '[:upper:]' '[:lower:]')
  name="bitter_${SIZE}_${lower}"
  "$VENV/bin/python" "$OUT/fontconvert.py" "$name" "$SIZE" "$SRC/Bitter/Bitter-$style.ttf" "${ARGS[@]}" > "$OUT/$name.h"
  echo "generated $OUT/$name.h ($(wc -c < "$OUT/$name.h") bytes)"
done
cp "$XTEINK/lib/EpdFont/scalableFonts/licenses/Bitter-OFL.txt" "$R/components/crossink_text/licenses/"
