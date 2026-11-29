#!/bin/bash
# Host test of the AI assistant's wire formats (main/ai_proto.cc, main/ai_json.cc).
# Run from WSL in the repo: bash tools/host-render/test_ai.sh
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
BUILD=$(mktemp -d)
g++ -std=gnu++20 -O1 -g -Wall -Wextra -Wno-unused-parameter ${SAN:--fsanitize=address,undefined} -I"$R/main" -I"$R/components/desk" \
  "$T/test_ai.cc" "$R/main/ai_proto.cc" "$R/main/ai_json.cc" "$R/components/desk/json_lite.cc" -o "$BUILD/test_ai"
"$BUILD/test_ai" "$@"
rm -rf "$BUILD"
