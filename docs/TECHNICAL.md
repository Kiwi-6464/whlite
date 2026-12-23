# Technical notes

Settings: `%LOCALAPPDATA%\whlite\settings\<mod>.txt` (`name<TAB>i|s<TAB>value`). Debug log: create `%LOCALAPPDATA%\whlite\debug.flag`, restart, read `logs\`.

## WacOS

`third_party/WacOS` is a read-only clone for reference. Its license (source-available, not open source) forbids
reusing its code, redistributing it or bundling it with other software, so nothing from it is used or shipped here.
Do not commit that folder to a public repo.

## Autostart and administrator rights
"Starten met Windows" creates a logon task `whlite` that runs with the highest rights (one UAC prompt when it is set up, none at logon).
Double-clicking `whlite.exe` while the task exists starts the elevated copy through the task and opens the settings; the browser and
apps started from the Dock, Launchpad or Island are handed to Explorer, so they do not run as administrator.

## Dock (mac-dock)
A floating Dock that replaces the taskbar. Ideas from Lucent Obsidian (MIT, see `THIRD_PARTY_NOTICES.md`):
- **Magnification** is one lens with two moving numbers (place and strength); icon sizes and places both follow from it, so nothing wobbles. Style *Grow* widens the Dock like macOS and never shrinks an icon, *Make room* keeps its width.
- **Information tiles** (as on Lucent's bar): music, weather (only with a town filled in; its name goes to open-meteo.com), processor and memory, battery, time and date. Read only while the Dock is visible. They grow under the pointer like the icons and make room when icons would get small. A click folds a tile out above the Dock (`mods/mac-dock/flyout.h`): calendar, busiest programs, battery use, forecast, music buttons; its window exists only while it is open.
- **Settings page:** every choice is saved at once (no Apply button), with undo after a reset. Each part shows a few settings; the rest appears when "Standaardinstellingen gebruiken" is switched off, and switching it on again resets only those (never pins, positions or the chosen wallpaper). What a page shows is the `PAGE` table in `ui/index.html`.
- **Memory:** widgets, the statistics overlay and the small Dynamic Island (screens up to 75 Hz) are drawn by the processor (`gfx::G().soft`): about 10 instead of 40 MB each. The Dock and the Launchpad keep the graphics card, because their pictures are too large to draw smoothly otherwise (measured: 12 and 17 to 24 ms); the Launchpad lets go of it, and of all icons beyond its first page, five seconds after it closes. The settings window (Edge) starts without the graphics card, which saves about 90 MB. `tests/islandspeed_test.cpp` and `tests/launchspeed_test.cpp` measure this.
- **Dock tiles** (clock, processor, music) are under the same lens as the icons, for 55% (`kTileLens`), and the point under the pointer never moves; their text is drawn without pixel fitting so it grows smoothly. While the Launchpad is open the Dock stays away.
- **Settings, finding things:** a search box (Ctrl+F), live pictures of every choice, larger text under Systeem, and `whlite.exe --settings mac-dock` opens the page of one part (that is what the menus of the parts do).
- **Look:** everything is clear glass; there are no light or dark themes. The app in front gets a longer mark. Names are not shown above the icons. Menus, quick settings and fold-outs are the same glass (`sdk/skin.h`). The glass has no colour of its own; every piece of it gets white or dark text after how bright it is behind that piece. Desktop widgets and the overlay are clear glass without blur.
- **Volume by scrolling:** over an app's icon, only that app (matched by program file, so Edge, Firefox or Discord whose sound plays in a child process work too); over quick settings or the music, the PC.
- **What plays:** mac-island shares title, artist, colour and a 96 px cover in `Local\whlite-media`; the Dock shows it as a tile (click to pause, right-click for previous and next) and takes the cover's colour.
- **Opening apps** (`wh::Open`): Explorer starts the app (so it is not elevated) and has no right to the foreground, so `wh::Opened` waits for the new window and brings it forward, unless you go on in another window meanwhile (`tests/open_test.cpp`).
- **Drop** a program, shortcut or folder between the icons to pin it there; other files on an app's icon open with it, on the trash they go to the Recycle Bin. Pull an icon up off the Dock to remove it.
- **Quick settings** (`sdk/control.h`, `sdk/bluetooth.h`): loose pieces of glass without a sheet behind them. The round icon switches Wi-Fi or Bluetooth, the rest of that piece unfolds the list; what plays has its own piece. Clicks are queued, so connecting works while it still searches. Bluetooth lists paired and new devices nearby and pairs them.
- **Test:** `sh tests/run.sh <folder> dock|panel|island` (also `glass`, `ring`, `widgets`) checks behaviour and draws to PNG files; `sh tests/live.sh <folder>` runs the real Dock on a desktop that is never shown.
- **Game mode:** while a game or video covers the screen (borderless too), the Dock hides, runs in Windows' efficiency mode at low priority and empties its working set.
- **The glass is live** (`sdk/glass.h`, `sdk/glass.hlsl`): it shows what really lies behind it, bent by the round edge, within one or two refreshes of the screen. On build 26300 every blur of Windows itself draws black, so whlite makes it. A small helper window outside every screen holds Windows' own live thumbnails of the windows that lie behind ours, and Windows.Graphics.Capture hands that helper over as a texture; the screen itself is never copied and the picture stays in memory. While nothing changes behind the glass nothing is drawn, and with the Dock away or a game on screen nothing is looked at. `sdk/glass.ps1` compiles the shader (the build does that when it is newer). `tests/glass_test.cpp` measures delay, processor time and memory on windows outside the screen. The Launchpad keeps one smoothed copy of the desktop, made when it opens (`sdk/blur.h`).

## Wallpaper (mac-wallpaper)

Plays the wallpaper Wallpaper Engine has selected (read from its `config.json`, so it follows when you change it there), or any video/image you point it at. Video goes through Media Foundation with hardware decoding in *windowless* mode: Windows puts the frames on screen and the process stays asleep (no timers). The window sits directly below the desktop icons. It pauses when a window covers the screen, on battery (optional), and when the display is off; at volume 0 the audio track is switched off, not just muted. Video and image wallpapers are played; scene, web and application wallpapers need Wallpaper Engine's own engine, for those the preview image is shown. Off by default; to replace Wallpaper Engine, enable it here and stop Wallpaper Engine from starting with Windows. Primary monitor only.

In the settings page ("Kies je wallpaper") you pick from the wallpapers you downloaded in Wallpaper Engine (video and scene; found in every Steam library under `steamapps\workshop\content\431960`). A click sets the source and applies it at once. Scene wallpapers (`scene.pkg`) have their layers composed once at screen resolution (position, scale, alpha, additive blending); effects, particles and motion are not rendered. Web and application wallpapers cannot be played and are not listed.

**Start-up.** A scene wallpaper is composed from its layers once; the finished picture is saved in `%LOCALAPPDATA%\whlite\cache\scene.bin` (about the size of one screen, replaced when the wallpaper, its file or the screen changes). The next start reads it back in bands, so the wallpaper is on screen about a quarter of a second after the tool starts and the tool never holds the whole picture in memory. The clocks are redrawn from their saved background, so the time is always right. Windows restarting Explorer does not redraw anything: the picture lives in the swap chain.

## Stats overlay (mac-stats)
An MSI Afterburner style overlay: CPU load, per-core bars, clock and temperature, GPU load and VRAM, RAM, network, disk, battery, and the frame rate of the window in front (ETW DXGI Present events, needs the rights whlite already runs with). Ctrl+Shift+F10 shows or hides it; position, size, opacity, interval and the rows are in the settings. It samples only while visible and releases the counters when hidden.

## Desktop widgets (mac-widgets)
Clock, analog clock, calendar, system monitor, battery and a note card. Every widget is a small window that is made a child of the
desktop (`Progman`) and placed above the wallpaper layer, so it works with Wallpaper Engine (its window lives in the `WorkerW` below)
and stays below all normal windows. Drag to move (unless locked), right-click for the widget menu. Positions are saved per widget.

The Claude widget copies the Claude Code `/stats` screen (Overview and Models tabs, All / 30d / 7d, sessions, messages, tokens, streaks,
peak hour, favorite model, activity map with a hover tooltip per day). It is computed from the transcripts in `%USERPROFILE%\.claude\projects`:
a low-priority background thread reads only the bytes added since the last scan (every 30 s, progress in `cache\claude-stats.txt`), so only the
first scan takes about half a minute; after that it costs well under 1% of a core.
