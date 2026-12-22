# mac-genie (archived)

Taken out of whlite on 2026-12-14 at the user's request. The code is kept here as it was last built (mod version 1.3.0).

To bring it back:
1. Move `main.cpp`, `genie.hlsl`, `shaders.h` (and the other files of the tool) back to `mods/mac-genie/`, `defaults.txt` to `ui/defaults/mac-genie.txt`,
   `mod-mac-genie.res` to `src/`, `compile_genie.py` to `scripts/`.
2. Add `mac-genie\tmac-genie.exe\t@tool\t\t1` back to `mods/mods.default.cfg`, the 'mac-genie' entries back to `ui/index.html` (title, ORDER, settings), and run `python scripts/gen_schema.py`.
3. The Dock hooks it used (icon rectangles in `Local\whlite-genie-rects`, WM_APP+10..13 to `whlite_genie_msg`) are in `dock-main.with-genie-hooks.cpp`; the
   current Dock has them removed. Add `-lhid` back to the tool link line in `build.ps1` (its touchpad input).

## Window animations (mac-genie)

Minimising works like on macOS: the window flows as a genie (or shrinks, to taste) into its icon in the Dock, in 650 ms like macOS. A click on that icon of a
minimised window unfolds it from there, and a new window unfolds out of its icon when it opens. The picture is taken with `PrintWindow` the moment the minimise
button is pressed (or when a window opens) and goes straight to a GPU texture, so it costs no working set; it lies over the window from the press on, so no frame is
missed. DWM's own minimise transition is switched off for that one window, and a window that opens is made transparent (alpha 0) until its animation ends; closing the
tool gives every window back as it was. Windows that are not DPI aware, and windows that use their own transparency, keep Windows' own animation.

