#!/bin/bash
# Host test of the gesture rules (main/gesture.cc). Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
BUILD=$(mktemp -d)
g++ -std=gnu++20 -O1 -Wall -I"$R/main" "$T/test_gesture.cc" "$R/main/gesture.cc" -o "$BUILD/test_gesture"
"$BUILD/test_gesture"
rm -rf "$BUILD"
