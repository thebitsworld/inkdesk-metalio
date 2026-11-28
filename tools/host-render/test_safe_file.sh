#!/bin/bash
# Host test of main/safe_file.cc (writes that survive a power cut). Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
BUILD=$(mktemp -d)
echo "#include \"$T/host_stubs.h\"" > "$BUILD/esp_log.h"
g++ -std=gnu++20 -O1 -Wall -I"$BUILD" -I"$R/main" "$T/test_safe_file.cc" "$R/main/safe_file.cc" -o "$BUILD/test_safe_file"
"$BUILD/test_safe_file" "$BUILD"
rm -rf "$BUILD"
