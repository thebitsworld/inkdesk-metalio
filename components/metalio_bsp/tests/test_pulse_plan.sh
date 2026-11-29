#!/bin/bash
# Host test of the pulse-scan planner (display/pulse_plan.h).
# From the repository: bash components/metalio_bsp/tests/test_pulse_plan.sh
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
OUT=${TMPDIR:-/tmp}/pulse_plan_test
mkdir -p "$OUT"
gcc -O2 -g -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$D/display" \
    "$D/tests/test_pulse_plan.c" -o "$OUT/test_pulse_plan"
"$OUT/test_pulse_plan"
