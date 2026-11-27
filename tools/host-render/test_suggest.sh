#!/bin/bash
# Host test of the keyboard's word suggestions (main/suggest.cc). Run from WSL
# in the repo; -v prints every suggestion list.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
CT=$R/components/crossink_text
BUILD=$(mktemp -d)
g++ -std=gnu++20 -O1 -Wall -I"$R/main" -I"$CT/Utf8" "$T/test_suggest.cc" "$R/main/suggest.cc" "$R/main/telex.cc" \
  "$R/main/vn_legacy.cc" "$CT/Utf8/Utf8.cpp" -o "$BUILD/test_suggest"
"$BUILD/test_suggest" "$@"
rm -rf "$BUILD"
