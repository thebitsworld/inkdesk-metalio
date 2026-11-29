#!/bin/bash
# Host test of the Game Boy cores (gb_emu): builds them with gcc and runs a
# small program the test assembles. From the repository: bash components/gb_emu/tests/test_gb_emu.sh
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
OUT=${TMPDIR:-/tmp}/gb_emu_test
mkdir -p "$OUT"
W="-Wall -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable -Wno-array-bounds"
gcc -O2 -g -DGB_EMU_HOST $W ${GB_FLAGS} -I"$D/include" -I"$D" \
    "$D/gb_emu.c" "$D/gb_peanut.c" "$D/gb_walnut.c" "$D/tests/test_gb_emu.c" -o "$OUT/test_gb_emu"
"$OUT/test_gb_emu"
g++ -O2 -std=c++17 -Wall -I"$D/include" -I"$D/../../main" "$D/tests/test_gb_layout.cc" -o "$OUT/test_gb_layout"
"$OUT/test_gb_layout"
