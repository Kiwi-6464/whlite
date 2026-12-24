<p align="center"><img src="docs/hero.png" alt="whlite: a glass Dock, Dynamic Island and widgets for Windows 11"></p>

<h1 align="center">whlite</h1>

<p align="center">
  A macOS-style desktop for Windows 11, made of calm glass.<br>
  <b>Written in C++, drawn with Direct2D, light on memory.</b>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Windows%2011-0078D4?style=for-the-badge" alt="Windows 11">
  <img src="https://img.shields.io/badge/C%2B%2B20-00599C?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++20">
  <img src="https://img.shields.io/badge/Direct2D-1F6FEB?style=for-the-badge" alt="Direct2D">
</p>

## The Dock

Icons grow smoothly under your pointer. Weather, processor, battery and clock sit in the same Dock.

<p align="center"><img src="docs/dock.png" alt="The Dock with magnified icons and information tiles"></p>

Click a tile and it folds out above the Dock.

<p align="center">
  <img src="docs/weather.png" width="49%" alt="Weather forecast">
  <img src="docs/calendar.png" width="49%" alt="Calendar">
</p>

- Drag an app, shortcut or folder in to pin it, pull it out to remove it.
- Scroll over an app to change the volume of just that app.
- Quick settings for Wi-Fi, Bluetooth, volume and brightness.
- Hides itself while you play a game or watch a video full screen.

## Dynamic Island

Your music, the calendar, shortcuts and system figures at the top of the screen, in the same live glass as the Dock. Works with Spotify and your browser.

<p align="center"><img src="docs/island.png" width="600" alt="Dynamic Island with music and shortcuts"></p>
<p align="center"><img src="docs/island-stats.png" width="600" alt="Dynamic Island with processor, temperature, memory and disk"></p>

## Widgets

Clocks, a calendar, a focus timer, notes, storage and more, right on your desktop.

<p align="center"><img src="docs/widgets.png" alt="Desktop widgets"></p>

## Statistics

Processor, graphics card, memory and frame rate on top of your game, as see-through as you like.

<p align="center"><img src="docs/stats.png" width="600" alt="Processor, graphics card, memory and frame rate"></p>

## Settings

What you change most is on the first page. Wallpapers come straight from your own Wallpaper Engine library.

<p align="center"><img src="docs/settings.png" width="760" alt="The settings, black with blue"></p>

## Also included

| Part | What it does |
| --- | --- |
| **Launchpad** | All your apps in one grid, on a tap of the Windows key |
| **Wallpaper** | Plays video and image wallpapers, and pauses when a window covers the screen |
| **Window borders** | Removes the line around windows |

You switch every part on or off separately. whlite speaks English, German, French, Spanish and Dutch, or follows the language of Windows. A language is one column in [`ui/lang.tsv`](ui/lang.tsv).

## Status

This is a personal project, built and tested on one Windows 11 PC. There is no download yet.
To build it yourself, set the path to your own clang (llvm-mingw) at the top of `build.ps1` and run:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

The pictures above are drawn by the app's own code on a sample background.
How everything works: [technical notes](docs/TECHNICAL.md) and [architecture](ARCHITECTURE.md).

## Credits

Dock ideas come from [Lucent](https://github.com/Ayoub-Yone/Lucent) (MIT), and hooks use [MinHook](https://github.com/TsudaKageyu/minhook) (BSD-2).
See [third-party notices](THIRD_PARTY_NOTICES.md). Not affiliated with Apple or Microsoft.
