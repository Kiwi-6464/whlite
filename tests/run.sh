#!/bin/sh
# Builds and runs a test: run.sh <folder for the output> [dock|panel|island] [arguments]. Nothing is shown on screen.
root=$(cd "$(dirname "$0")/.." && pwd); out=${1:-$root/tests/out}; t=${2:-dock}; mkdir -p "$out"
[ $# -gt 0 ] && shift; [ $# -gt 0 ] && shift
[ "$t" = dock -o "$t" = dsoft ] && uni=-municode
"C:/Users/iwert/Apps/whlite-toolchain/Compiler/bin/clang++.exe" -std=c++20 -O2 -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -target x86_64-w64-mingw32 $uni -static \
  -Wno-pragma-pack -Wno-deprecated-declarations -Wno-deprecated-volatile "$root/tests/${t}_test.cpp" -o "$out/${t}_test.exe" -ld2d1 -ld3d11 -ldxgi -ldcomp -ldwrite -lwindowscodecs -ldwmapi -lshlwapi -lshell32 \
  -lole32 -loleaut32 -luuid -lversion -luser32 -lgdi32 -ladvapi32 -lpowrprof -liphlpapi -lwinmm -lwinhttp -lwlanapi -lwbemuuid -lruntimeobject -lwindowsapp -lpsapi || exit 1
cd "$out" && "./${t}_test.exe" "$@"
