#!/usr/bin/env bash
# Compile pokemon_core on the PC (no ESP-IDF) and run a smoke test.
# Usage: bash host_build.sh   (from anywhere; needs g++ and python3)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CORE="$(dirname "$HERE")"
OUT="${TMPDIR:-/tmp}/pokemon_core_host"
mkdir -p "$OUT/gen"
python3 "$CORE/gen/gen_headers.py" "$OUT/gen"
g++ -std=c++20 -O1 -DCROSSINK_ENABLE_POKEMON=1 -Wall -Wextra -Wno-unused-parameter \
    -I"$CORE/src" -I"$OUT/gen" \
    "$CORE"/src/*.cpp "$HERE/smoke_test.cpp" -o "$OUT/smoke"
"$OUT/smoke"
