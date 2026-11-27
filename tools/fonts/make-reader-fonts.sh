#!/bin/bash
# Generate inkdesk's built-in reading fonts with CrossInk's fontconvert.py.
#   bash tools/fonts/make-reader-fonts.sh                     # Bitter 14 Regular
#   SIZE=18 STYLES="Regular Bold" bash tools/fonts/make-reader-fonts.sh
#   FAMILY=LexendDeca PREFIX=lexend SIZE=16 bash tools/fonts/make-reader-fonts.sh
# Needs the TTFs of CrossInk (XTEINK=path to a CrossInk or xteink-pokemon-game
# checkout, default ~/xteink-pokemon-game) and a Python venv with fonttools,
# freetype-py, pyyaml, zopfli (created on first run at ~/.venvs/fontconvert).
set -euo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd)
XTEINK=${XTEINK:-~/xteink-pokemon-game}
SRC=$XTEINK/lib/EpdFont/builtinFonts/source
OUT=$R/components/crossink_text/fonts
VENV=~/.venvs/fontconvert
FAMILY=${FAMILY:-Bitter}
PREFIX=${PREFIX:-bitter} # header and symbol names: <prefix>_<size>_<style>

if [ ! -x "$VENV/bin/python" ]; then
  python3 -m venv "$VENV"
  "$VENV/bin/pip" install -q -r "$XTEINK/lib/EpdFont/scripts/requirements.txt"
fi

# Same render settings CrossInk uses for its reading fonts.
ARGS=(--2bit --compress --pnum --darken-aa --zopfli)
SIZE=${SIZE:-14}
for style in ${STYLES:-Regular}; do   # e.g. STYLES="Regular Bold Italic"
  lower=$(echo "$style" | tr '[:upper:]' '[:lower:]')
  name="${PREFIX}_${SIZE}_${lower}"
  "$VENV/bin/python" "$OUT/fontconvert.py" "$name" "$SIZE" "$SRC/$FAMILY/$FAMILY-$style.ttf" "${ARGS[@]}" > "$OUT/$name.h"
  echo "generated $OUT/$name.h ($(wc -c < "$OUT/$name.h") bytes)"
done
for lic in "$XTEINK/lib/EpdFont/scalableFonts/licenses/$FAMILY-OFL.txt" "$SRC/$FAMILY/OFL.txt"; do
  if [ -f "$lic" ]; then cp "$lic" "$R/components/crossink_text/licenses/$FAMILY-OFL.txt"; break; fi
done
