#!/bin/bash
# Host test of components/desk: xteink-pokemon-game's own test/desk files
# (lunar calendar, weather, PC agent, Pomodoro), run with a small gtest
# stand-in over our JSON reader. Needs that repository (XTEINK, default
# ~/xteink-pokemon-game). Run from WSL in the repo.
set -e
T=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$T/../.." && pwd)
XTEINK=${XTEINK:-~/xteink-pokemon-game}
D=$R/components/desk
BUILD=$(mktemp -d)
echo '#include <gtest/gtest.h>
int main() { return main_impl(); }' > "$BUILD/main.cc"
g++ -std=gnu++20 -O1 -w -I"$T/mini_gtest" -I"$D" "$BUILD/main.cc" "$XTEINK"/test/desk/*.cpp \
  "$D"/Lunar.cpp "$D"/Pomodoro.cpp "$D"/DeskWeather.cpp "$D"/OpenMeteo.cpp "$D"/AgentStats.cpp "$D"/json_lite.cc \
  -o "$BUILD/test_desk"
"$BUILD/test_desk"
rm -rf "$BUILD"
