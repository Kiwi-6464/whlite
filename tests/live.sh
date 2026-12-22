#!/bin/sh
# The real Dock on a desktop that is never shown, with its own settings: starts, drags, pins, measures. Run tests/run.sh first.
out=${1:-$(cd "$(dirname "$0")" && pwd)/out}; mkdir -p "$out/live/mods/x" "$out/live/settings"; cp "$LOCALAPPDATA/whlite/settings/mac-dock.txt" "$out/live/settings/dock-test.txt"   # a copy, the real one is not touched
cp "$out/dock_test.exe" "$out/live/mods/x/" && "$out/live/mods/x/dock_test.exe" live
