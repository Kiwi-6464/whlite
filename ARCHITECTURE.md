# whlite: how it is put together

`whlite.exe` (src/loader.cpp) is the tray process. It owns the settings page (loopback HTTP, token in `ui.url`), starts one small exe per mod
and stops it again. Each mod is its own program in `mods/<id>/` and never needs the others.

| mod | what | files |
|---|---|---|
| mac-dock | the Dock | main.cpp |
| mac-island | Dynamic Island | main.cpp |
| mac-launchpad | Launchpad + Windows key | main.cpp |
| mac-widgets | desktop widgets | main.cpp |
| mac-wallpaper | wallpaper player | main.cpp (desktop window, GPU, video, image), format.h (JSON, scene.pkg, LZ4/DXT, .tex), scene.h (scene layers, clocks) |
| mac-stats | stats overlay | main.cpp (sampling runs on its own thread) |

Shared code is in `sdk/`: `whlite_sdk.h` (RunTool, settings, working-set ceiling `SetWsCap`), `gfx.h` (Direct2D on a layered window), `popup.h`, `control.h`.

## Where to look when something is wrong
* Every tool: `%LOCALAPPDATA%\whlite\logs\<id>.txt` (wallpaper logs what it attaches, draws and every device loss).
* Wallpaper hidden switch `Wallpaper.Debug = 1` (in `settings\mac-wallpaper.txt`): writes `logs\scene-last.bmp` (the composed scene), `logs\clock-last.bmp`, and frame statistics.
* The wallpaper window must sit between Explorer's own wallpaper layer (a `WorkerW` that Explorer builds when asked with message `0x052C`) and the desktop icons (`SHELLDLL_DefView`). `Attach()` asks for the layer and `Zorder()` places the window; a restart of Explorer repeats both (`TaskbarCreated`).
* A Windows key hook must not run on a busy thread (Windows drops it and the normal Start menu appears): the Launchpad hook has its own thread.
* Settings: numbers from a select are stored as text; `Settings::Int` reads both.
* Pinned Store apps (Dock) are resolved to the newest `WindowsApps\<name>_<version>_...` folder.
* Counters that are slow (PDH, GPU) never run on the thread that draws.

## Build and release
`build.ps1` (all exes), `python scripts\pack.py` (single exe `dist\whlite-single.exe`), `python scripts\gen_schema.py` (settings schema for the page).
