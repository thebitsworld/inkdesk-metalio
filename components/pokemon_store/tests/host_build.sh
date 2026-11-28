#!/usr/bin/env bash
# Build pokemon_store + pokemon_core on the PC and run the save and service tests.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
STORE="$(dirname "$HERE")"
CORE="$STORE/../pokemon_core"
OUT="${TMPDIR:-/tmp}/pokemon_store_host"
mkdir -p "$OUT/gen"
python3 "$CORE/gen/gen_headers.py" "$OUT/gen"
FLAGS=(-std=c++20 -O1 -DCROSSINK_ENABLE_POKEMON=1 -DPOKEMON_SERVICE_HOST_TEST=1 -Wall -Wextra -Wno-unused-parameter
       -I"$STORE/src" -I"$STORE/include" -I"$CORE/src" -I"$OUT/gen")
# device_service.cpp is the device singleton; the tests build their own objects.
SRCS=("$CORE"/src/*.cpp)
for f in "$STORE"/src/*.cpp; do [[ "$f" == */device_service.cpp ]] || SRCS+=("$f"); done
g++ "${FLAGS[@]}" "${SRCS[@]}" "$HERE/store_test.cpp" -o "$OUT/store_test"
g++ "${FLAGS[@]}" "${SRCS[@]}" "$HERE/service_test.cpp" -o "$OUT/service_test"
"$OUT/store_test" "$OUT/card_store"
"$OUT/service_test" "$OUT/card_service"
# The device glue too (the singleton, export/import of the save file).
g++ "${FLAGS[@]}" "$CORE"/src/*.cpp "$STORE"/src/*.cpp "$HERE/transfer_test.cpp" -o "$OUT/transfer_test"
"$OUT/transfer_test" "$OUT/card_transfer"
