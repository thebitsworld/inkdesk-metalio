#!/bin/bash
# Host test of the battle logic (no window, no UI). Run from WSL.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
OUT=${TMPDIR:-/tmp}/pokemon_battle_host
mkdir -p "$OUT/gen"
python3 "$R/components/pokemon_core/gen/gen_headers.py" "$OUT/gen" >/dev/null
g++ -std=c++20 -O1 -w -DCROSSINK_ENABLE_POKEMON=1 -DPOKEMON_SERVICE_HOST_TEST=1 \
  -I"$R/components/pokemon_core/src" -I"$R/components/pokemon_store/src" -I"$R/components/pokemon_store/include" \
  -I"$OUT/gen" -I"$R/main" \
  "$R"/components/pokemon_core/src/*.cpp "$R"/components/pokemon_store/src/*.cpp "$R/main/pokemon_battle.cc" \
  "$T/battle_test.cc" -o "$OUT/battle_test"
"$OUT/battle_test" "$OUT/card" "$@"
