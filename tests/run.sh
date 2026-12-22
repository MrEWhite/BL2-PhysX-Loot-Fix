#!/bin/bash
# tests/run.sh <folder with bl2/game.exe and tps/game.exe>
# Runs the mod against the games' own code, with stand-ins for PhysX. Needs MinGW-w64, CMake, Wine and Xvfb,
# and your own copies of Borderlands2.exe and BorderlandsPreSequel.exe under those two names.
G=$(realpath "$1"); cd "$(dirname "$0")/.."
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build --target BL2-PhysX-Loot-Fix loot_fix_test >/dev/null || exit 1
mkdir -p run; cp build/BL2-PhysX-Loot-Fix.asi build/loot_fix_test.exe run/; cd run
W="env -i PATH=/usr/bin:/bin HOME=$HOME WINEDEBUG=-all WINEARCH=win32 WINEPREFIX=${WINEPREFIX:-$HOME/.wine-lootfix} WINEDLLOVERRIDES=mscoree,mshtml="
# Each game at two load addresses, then an executable whose code another mod has already changed.
for t in "bl2 20000000" "bl2 30000000" "tps 20000000" "tps 30000000" "bl2 20000000 hooked"; do set -- $t
  echo "=== $t"; rm -f *.log; timeout 60 $W xvfb-run -a wine loot_fix_test.exe "Z:$G/$1/game.exe" $1 $2 BL2-PhysX-Loot-Fix.asi $3; echo "exit $?"; cat BL2-PhysX-Loot-Fix.log; done
