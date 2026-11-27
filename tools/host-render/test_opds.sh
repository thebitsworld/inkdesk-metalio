#!/bin/bash
# Host test of the OPDS parser (main/opds.cc). Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
BUILD=$(mktemp -d)
g++ -std=gnu++20 -O1 -Wall -I"$R/main" "$T/test_opds.cc" "$R/main/opds.cc" "$R/main/net_util.cc" -o "$BUILD/test_opds"
"$BUILD/test_opds"
rm -rf "$BUILD"
