#!/bin/bash
# Host test of the Telex composer (main/telex.cc). Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
BUILD=$(mktemp -d)
g++ -std=gnu++20 -O1 -Wall -I"$R/main" -I"$CT/Utf8" "$T/test_telex.cc" "$R/main/telex.cc" "$R/main/vn_legacy.cc" \
  "$CT/Utf8/Utf8.cpp" -o "$BUILD/test_telex"
"$BUILD/test_telex"
rm -rf "$BUILD"
