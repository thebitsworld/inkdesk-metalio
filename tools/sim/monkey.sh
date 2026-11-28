#!/bin/bash
# Random-touch runs of the simulator under ASan/UBSan, each from a fresh card (a copy of
# ~/pokemon-sim-sd/pokemon). Run from WSL: STEPS=4000 SEEDS="1 2 3" bash tools/sim/monkey.sh
cd "$(dirname "$0")/../.."
export SIM_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
export ASAN_OPTIONS=halt_on_error=1:detect_leaks=0
export UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1
STEPS=${STEPS:-2000}
for seed in ${SEEDS:-1 2 3}; do
  rm -rf ~/monkey-sd && mkdir -p ~/monkey-sd && cp -r ~/pokemon-sim-sd/pokemon ~/monkey-sd/pokemon
  out=$(bash tools/sim/sim.sh --sd ~/monkey-sd --shots /tmp/monkey-shots --seed $seed \
        --script "explore; tap 300,1040; tap 500,750; tap 340,1140; tap 180,700; tap 340,1140; minutes 90; minutes 90; minutes 90; monkey $STEPS; shot end" 2>&1)
  rc=$?
  echo "=== seed $seed rc=$rc"
  echo "$out" | grep -E "MONKEY|ERROR: AddressSanitizer|runtime error|SUMMARY|#[0-9]+ 0x.* in .*(pokemon|home_view|sim_main|ui\.cc)" | head -25
  ls ~/monkey-sd/.inkdesk/pokemon 2>/dev/null | head -3
done
