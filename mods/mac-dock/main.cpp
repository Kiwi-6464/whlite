// ==WindhawkMod==
// @id              mac-dock
// @name            macOS Dock
// @description     A floating, magnifying Dock with running indicators, replacing the Windows taskbar.
// @version         1.0.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Layout:
  - IconSize: 48
    $name: Icon size
    $description: Size of an icon in pixels (at 100% scaling).
  - Magnify: 150
    $name: Magnification (%)
    $description: How large the icon under the cursor grows. 100 turns magnification off.
  - MagRadius: 120
    $name: Magnification reach (px)
    $description: How many pixels around the cursor icons are affected.
  - MagStyle: mac
    $name: Magnification style
    $options:
      - mac: Grow (macOS)
      - compact: Make room (the Dock keeps its width)
  - Spacing: 6
    $name: Spacing
    $description: Gap between icons in pixels.
  - ShowLauncher: true
    $name: Show the app launcher
    $description: First icon in the Dock. Opens the Launchpad (mod macOS Launchpad) or the Windows Start menu.
  - ShowQuick: true
    $name: Show quick settings
    $description: Icon for Wi-Fi, Bluetooth, volume and brightness (the Windows quick panel).
  - ShowTrash: true
    $name: Show Recycle Bin
    $description: Adds the Recycle Bin at the end of the Dock.
  - ShowMusic: true
    $name: Show what plays
    $description: The cover, title and artist of the music that plays (from the Dynamic Island), click to pause. The Dock takes its colour.
- Info:
  - ShowClock: true
    $name: Time and date
  - ShowBattery: true
    $name: Battery
  - ShowSystem: true
    $name: Processor and memory
  - WeatherCity: ""
    $name: Town for the weather
    $description: Empty shows no weather. The name of the town is sent to open-meteo.com, nothing else.
- Appearance:
  - CornerRadius: 20
    $name: Corner radius
  - ShowIndicators: true
    $name: Show a dot under running apps
- Behavior:
  - AutoHide: true
    $name: Hide the Dock automatically
    $description: Slides the Dock away until the cursor touches the bottom edge of the screen.
  - TaskbarMode: hide
    $name: Windows taskbar
    $description: What to do with the Windows taskbar while the Dock runs. It is restored when the Dock is turned off.
    $options:
      - hide: Hide it
      - leave: Leave it alone
  - ReserveSpace: false
    $name: Keep windows above the Dock
    $description: Maximised windows stop above the Dock instead of going behind it.
  - SeparateWindows: true
    $name: Show every window as its own icon
    $description: Like the Windows taskbar. Off groups windows per app (click cycles through them).
  - HideInFullscreen: true
    $name: Hide in fullscreen apps and games
    $description: Gets out of the way while a fullscreen app or game is in front.
  - BounceOnLaunch: true
    $name: Bounce icons while an app starts
  - ScrollVolume: true
    $name: Scroll over an icon to change its volume
    $description: The wheel over an app changes the volume of that app only, over quick settings the volume of the PC.
  - GameMode: true
    $name: Game mode
    $description: While a game or video fills the screen the Dock sleeps, uses as little power as Windows allows and gives its memory back.
  - Pinned: ""
    $name: Pinned apps
    $description: Paths to .exe or .lnk files (or shell:AppsFolder\AppUserModelId), separated by |. Empty uses a default set. Right-click an icon in the Dock to pin or unpin.
*/
// ==/WindhawkModSettings==

#include "../../sdk/whlite_sdk.h"
#include "../../sdk/gfx.h"
#include "../../sdk/popup.h"
#include "../../sdk/control.h"

#include <windowsx.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <propsys.h>
#include <shlwapi.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <winhttp.h>
#include <powerbase.h>
#include <memory>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>
#include <dwrite_3.h>

// PKEY_AppUserModel_ID: {9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3}, 5
static const PROPERTYKEY kAumidKey = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5 };

using gfx::F;

namespace {

constexpr UINT_PTR kFrameTimer = 1, kSlowTimer = 2, kTaskbarTimer = 3, kEventTimer = 4, kInfoTimer = 5;
HWINEVENTHOOK g_hooks[4];
bool g_evDirty;
constexpr UINT WM_APPBAR = WM_APP + 5;
constexpr const wchar_t* kClass = L"whlite_mac_dock";

struct Item {
    std::wstring key, launch, name;
    bool pinned = false, running = false, trash = false, extra = false, launcher = false, quick = false;
    bool runCopy = false;       // the entry right of the divider for an app that is also pinned on the left
    std::vector<HWND> wins;
    float born = 1.f;           // 0..1: a new icon grows in
    float cx = 0, w = 0;        // layout result (device px, window space)
    float off = 0;              // leftover slide after a re-order, decays to 0
    DWORD launchTick = 0;       // non-zero while bouncing
};

struct WinInfo { HWND h; std::wstring exe, aumid; };

HWND g_win, g_bar;
gfx::Pacer g_pacer;   // one frame per display refresh while something moves
wh::Behind g_behind; gfx::Surface g_layer;   // GPU swap chain shown through DirectComposition
std::vector<Item> g_items;
std::map<std::wstring, IWICBitmap*> g_wicIcons;
std::map<std::wstring, ID2D1Bitmap*> g_d2dIcons;
IDWriteTextFormat* g_label;
float g_dpi = 1.f;
RECT g_mon;
int g_winW, g_winH;
bool g_tracking, g_inside;
POINT g_cursor;           // window space
bool g_menuOpen = false;   // a Dock menu is open: do not auto-hide under it
float g_hide = 0.f, g_hideTarget = 0.f;   // auto-hide slide, 0 = shown
ULONGLONG g_lastFrame;
bool g_sleeping;            // game mode
bool g_fullscreenHidden;
bool g_launchpad;           // the Launchpad fills the screen: the Dock stays down
int g_volIdx = -1, g_volPct = 0; ULONGLONG g_volAt;   // what the label shows for a moment after a scroll

int g_origTaskbarState = -1;
bool g_taskbarHidden, g_moving, g_dirty, g_ticking;

// ---- settings snapshot -------------------------------------------------------------------------------------
struct Cfg {
    int iconSize = 48, magnify = 150, magRadius = 110, spacing = 6, cornerRadius = 20;
    bool quick = true, launcher = true, separate = true, hideFullscreen = true, showTrash = true, showIndicators = true, autoHide = false, reserve = true, bounce = true;
    bool scrollVolume = true, gameMode = true, music = true, showClock = true, showBattery = true, showSystem = true;
    std::wstring city;   // for the weather; empty = none
    std::wstring taskbar = L"hide", magStyle = L"mac";
} g_cfg;

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.iconSize = std::clamp(s.Int(L"Layout.IconSize", 48), 24, 128);
    g_cfg.magnify = std::clamp(s.Int(L"Layout.Magnify", 150), 100, 300);
    g_cfg.magRadius = std::clamp(s.Int(L"Layout.MagRadius", 120), 40, 400);
    g_cfg.spacing = std::clamp(s.Int(L"Layout.Spacing", 6), 0, 40);
    g_cfg.magStyle = s.Str(L"Layout.MagStyle", L"mac");
    g_cfg.showTrash = s.Bool(L"Layout.ShowTrash", true);

    g_cfg.cornerRadius = std::clamp(s.Int(L"Appearance.CornerRadius", 20), 0, 60);
    g_cfg.showIndicators = s.Bool(L"Appearance.ShowIndicators", true);
    g_cfg.autoHide = s.Bool(L"Behavior.AutoHide", true);
    g_cfg.taskbar = s.Str(L"Behavior.TaskbarMode", L"hide");
    g_cfg.reserve = s.Bool(L"Behavior.ReserveSpace", false);
    g_cfg.separate = s.Bool(L"Behavior.SeparateWindows", true);
    g_cfg.launcher = s.Bool(L"Layout.ShowLauncher", true);
    g_cfg.quick = s.Bool(L"Layout.ShowQuick", true);
    g_cfg.bounce = s.Bool(L"Behavior.BounceOnLaunch", true);
    g_cfg.hideFullscreen = s.Bool(L"Behavior.HideInFullscreen", true);
    g_cfg.scrollVolume = s.Bool(L"Behavior.ScrollVolume", true);
    g_cfg.gameMode = s.Bool(L"Behavior.GameMode", true);
    g_cfg.music = s.Bool(L"Layout.ShowMusic", true);
    g_cfg.showClock = s.Bool(L"Info.ShowClock", true);
    g_cfg.showBattery = s.Bool(L"Info.ShowBattery", true);
    g_cfg.showSystem = s.Bool(L"Info.ShowSystem", true);
    g_cfg.city = s.Str(L"Info.WeatherCity", L"");
    while (!g_cfg.city.empty() && iswspace(g_cfg.city.back())) g_cfg.city.pop_back();
}

// ---- helpers -----------------------------------------------------------------------------------------------
std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }

std::wstring ExeOfPid(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t p[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
    std::wstring r;
    if (QueryFullProcessImageNameW(h, 0, p, &n)) r = p;
    CloseHandle(h);
    return r;
}

std::wstring AumidOfWindow(HWND h) {
    std::wstring r;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&ps)))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(kAumidKey, &v)) && v.vt == VT_LPWSTR && v.pwszVal) r = v.pwszVal;
        PropVariantClear(&v);
        ps->Release();
    }
    return r;
}

std::wstring FileDescription(const std::wstring& exe) {
    DWORD dummy;
    DWORD sz = GetFileVersionInfoSizeW(exe.c_str(), &dummy);
    if (sz) {
        std::vector<char> buf(sz);
        if (GetFileVersionInfoW(exe.c_str(), 0, sz, buf.data())) {
            struct LT { WORD l, c; } *tr = nullptr; UINT len = 0;
            if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &len) && tr && len >= sizeof(LT)) {
                wchar_t q[80]; swprintf(q, 80, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->l, tr->c);
                wchar_t* d = nullptr; UINT dl = 0;
                if (VerQueryValueW(buf.data(), q, (void**)&d, &dl) && d && *d) return d;
            }
        }
    }
    std::wstring f = exe.substr(exe.find_last_of(L"\\/") == std::wstring::npos ? 0 : exe.find_last_of(L"\\/") + 1);
    size_t dot = f.find_last_of(L'.');
    return dot == std::wstring::npos ? f : f.substr(0, dot);
}

// Shortcuts made by Windows Installer hold no program, only a picture; the installer knows which program belongs to them.
std::wstring InstallerTarget(const std::wstring& lnk) {
    HMODULE m = LoadLibraryW(L"msi.dll"); if (!m) return L"";
    auto sc = (UINT(WINAPI*)(LPCWSTR, LPWSTR, LPWSTR, LPWSTR))GetProcAddress(m, "MsiGetShortcutTargetW"); auto cp = (INT(WINAPI*)(LPCWSTR, LPCWSTR, LPWSTR, LPDWORD))GetProcAddress(m, "MsiGetComponentPathW");
    wchar_t prod[40] = L"", feat[40] = L"", comp[40] = L"", path[MAX_PATH] = L""; DWORD n = MAX_PATH; std::wstring r;
    if (sc && cp && sc(lnk.c_str(), prod, feat, comp) == ERROR_SUCCESS && cp(prod, comp, path, &n) == 3 /*INSTALLSTATE_LOCAL*/) r = path;
    FreeLibrary(m); return r;
}
std::wstring ResolveLink(const std::wstring& lnk) {
    std::wstring out = lnk;
    IShellLinkW* sl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
            wchar_t t[MAX_PATH * 2];
            if (SUCCEEDED(sl->GetPath(t, MAX_PATH * 2, nullptr, 0)) && t[0]) out = t;
        }
        if (pf) pf->Release();
        sl->Release();
    }
    return out;
}

std::wstring DisplayName(const std::wstring& launch) {
    if (launch.rfind(L"shell:", 0) == 0) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(launch.c_str(), nullptr, IID_PPV_ARGS(&it)))) {
            PWSTR n = nullptr; std::wstring r;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &n)) && n) { r = n; CoTaskMemFree(n); }
            it->Release();
            if (!r.empty()) return r;
        }
        return launch;
    }
    std::wstring exe = launch;
    if (exe.size() > 4 && Lower(exe.substr(exe.size() - 4)) == L".lnk") {
        std::wstring f = exe.substr(exe.find_last_of(L"\\/") + 1);
        return f.substr(0, f.size() - 4);
    }
    return FileDescription(exe);
}

// The path of a Store app holds its version (WindowsApps\\<Name>_<version>_<arch>__<publisher>), and that changes while the Dock runs:
// without it a pinned app and its open window stay the same app after an update. Takes a lower case path.
std::wstring NoVersion(std::wstring p) {
    size_t s = p.find(L"\\windowsapps\\"); if (s == std::wstring::npos) return p;
    s += 13; size_t e = p.find(L'\\', s), a = p.find(L'_', s), b = a == std::wstring::npos ? a : p.find(L'_', a + 1);
    if (e != std::wstring::npos && b != std::wstring::npos && b < e) p.erase(a, b - a);
    return p;
}
std::wstring KeyOf(const std::wstring& launch) {
    const std::wstring prefix = L"shell:AppsFolder\\";
    if (launch.rfind(prefix, 0) == 0) return Lower(launch.substr(prefix.size()));
    if (launch.size() > 4 && Lower(launch.substr(launch.size() - 4)) == L".lnk") {
        std::wstring t = Lower(ResolveLink(launch));
        if (t.size() < 4 || t.compare(t.size() - 4, 4, L".exe")) { std::wstring m = InstallerTarget(launch); if (!m.empty()) t = Lower(m); }
        return NoVersion(t);
    }
    return NoVersion(Lower(launch));
}

std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> out; size_t pos = 0;
    while (pos <= s.size()) {
        size_t n = s.find(sep, pos);
        std::wstring part = s.substr(pos, n == std::wstring::npos ? std::wstring::npos : n - pos);
        if (!part.empty()) out.push_back(part);
        if (n == std::wstring::npos) break;
        pos = n + 1;
    }
    return out;
}

// A Store app lives in WindowsApps\<Name>_<version>_<arch>__<publisher>: after an update the pinned path is gone. Use the newest folder of the same app.
std::wstring Versioned(const std::wstring& p) {
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    size_t w = p.find(L"\\WindowsApps\\"); if (w == std::wstring::npos) return p;
    size_t s = w + 13, e = p.find(L'\\', s); if (e == std::wstring::npos) return p;
    std::wstring name = p.substr(s, e - s), rest = p.substr(e), base = p.substr(0, s);
    size_t u1 = name.find(L'_'), u2 = u1 == std::wstring::npos ? u1 : name.find(L'_', u1 + 1); if (u2 == std::wstring::npos) return p;
    std::wstring prefix = name.substr(0, u1 + 1), suffix = name.substr(u2);
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((base + prefix + L"*" + suffix).c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return p;
    std::wstring best; unsigned long long bt = 0;
    do {
        unsigned long long t = ((unsigned long long)fd.ftCreationTime.dwHighDateTime << 32) | fd.ftCreationTime.dwLowDateTime;
        if (t >= bt && GetFileAttributesW((base + fd.cFileName + rest).c_str()) != INVALID_FILE_ATTRIBUTES) { bt = t; best = base + fd.cFileName + rest; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return best.empty() ? p : best;
}

std::vector<std::wstring> PinnedListRaw() {
    std::wstring p = wh::S().Str(L"Behavior.Pinned", L"");
    if (!p.empty()) return Split(p, L'|');
    std::vector<std::wstring> d;
    // default: whatever the user had pinned to the Windows taskbar, in the order they were pinned
    {
        wchar_t env[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"APPDATA", env, MAX_PATH);
        if (n && n < MAX_PATH) {
            std::wstring dir = std::wstring(env) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\";
            WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"*.lnk").c_str(), &fd);
            std::vector<std::pair<unsigned long long, std::wstring>> found;
            if (h != INVALID_HANDLE_VALUE) {
                do { found.push_back({ ((unsigned long long)fd.ftCreationTime.dwHighDateTime << 32) | fd.ftCreationTime.dwLowDateTime, dir + fd.cFileName }); } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(found.begin(), found.end());
            for (auto& f : found) d.push_back(f.second);
            if (!d.empty()) return d;
        }
    }
    d.push_back(L"C:\\Windows\\explorer.exe");
    for (const wchar_t* e : { L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe" })
        if (GetFileAttributesW(e) != INVALID_FILE_ATTRIBUTES) { d.push_back(e); break; }
    d.push_back(L"shell:AppsFolder\\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");
    d.push_back(L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel");
    return d;
}

std::vector<std::wstring> PinnedList() {
    auto l = PinnedListRaw();
    for (auto& p : l) p = Versioned(p);
    return l;
}

void SavePinned() {
    std::wstring s;
    for (auto& it : g_items) if (it.pinned && !it.trash) { if (!s.empty()) s += L"|"; s += it.launch; }
    wh::S().SetStr(L"Behavior.Pinned", s.empty() ? L"|" : s);
}

// ---- what plays (shared by mac-island) --------------------------------------------------------------------------------------
struct SharedMedia { unsigned magic, seq; int has, playing; float ar, ag, ab; wchar_t title[128], artist[128]; int cw, ch; unsigned char px[96 * 96 * 4]; };
struct DockMedia { bool has = false, playing = false; float r = 0.4f, g = 0.6f, b = 1.f; std::wstring title, artist; unsigned seq = 0; std::vector<unsigned char> px; int cw = 0; ID2D1Bitmap* bmp = nullptr; } g_media;
UINT g_mediaMsg;
// Returns true when there is something new to show.
bool ReadMedia() {
    HANDLE fm = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\whlite-media");
    bool had = g_media.has, changed = false;
    if (fm) {
        if (auto* sm = (const SharedMedia*)MapViewOfFile(fm, FILE_MAP_READ, 0, 0, sizeof(SharedMedia))) {
            if (sm->magic == 0x4D454431u && sm->seq != g_media.seq) {
                g_media.seq = sm->seq; g_media.has = sm->has && sm->title[0]; g_media.playing = sm->playing;
                g_media.r = sm->ar; g_media.g = sm->ag; g_media.b = sm->ab; g_media.title = sm->title; g_media.artist = sm->artist;
                g_media.cw = sm->cw == 96 ? 96 : 0;
                g_media.px.assign(sm->px, sm->px + (g_media.cw ? sizeof(sm->px) : 0));
                if (g_media.bmp) { g_media.bmp->Release(); g_media.bmp = nullptr; }
                changed = true;
            }
            UnmapViewOfFile(sm);
        }
        CloseHandle(fm);
    } else if (g_media.has) { g_media.has = false; changed = true; }   // the island is not running (any more)
    return changed || had != g_media.has;
}
void MediaKey(WORD vk) {
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD; in[0].ki.wVk = in[1].ki.wVk = vk; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

// ---- information tiles (time, battery, system, weather, music) ---------------------------------------------------------------
// The same facts Lucent Obsidian shows on its bar. Read only while the Dock is visible; the weather only when a town is filled in.
enum TileKind { T_MEDIA, T_WEATHER, T_SYSTEM, T_BATTERY, T_CLOCK };
struct Tile { TileKind kind; float x = 0, w = 0; };   // window px
std::vector<Tile> g_tiles;
struct Info {
    std::wstring time, date, longDate;
    int cpu = 0, ram = 0, batt = -1; float ramUsed = 0, ramAll = 0; bool ac = false; DWORD battLeft = (DWORD)-1;
    bool hasWeather = false, day = true; int temp = 0, feels = 0, hi = 0, lo = 0, code = 0; std::wstring place;
    int wind = 0, humid = 0, rain = 0, nDays = 0; struct Day { int code, hi, lo; } days[6] = {};   // today first
} g_info;
float g_cpuHist[60], g_ramHist[60]; bool g_histInit = false;   // the last readings, for the graphs; -1 = none yet

// Returns true when something on a tile changed (then the Dock is drawn again).
bool ReadInfo() {
    Info n = g_info;
    wchar_t b[96];
    GetTimeFormatEx(L"nl-NL", TIME_NOSECONDS, nullptr, L"HH:mm", b, 96); n.time = b;
    GetDateFormatEx(L"nl-NL", 0, nullptr, L"ddd d MMM", b, 96, nullptr); n.date = b;
    GetDateFormatEx(L"nl-NL", 0, nullptr, L"dddd d MMMM yyyy", b, 96, nullptr); n.longDate = b;
    static unsigned long long li, lt;
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        auto u = [](FILETIME f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; };
        unsigned long long i = u(fi), t = u(fk) + u(fu);   // kernel time includes idle time
        if (lt && t > lt) n.cpu = std::clamp((int)std::lround(100.0 * (1.0 - (double)(i - li) / (double)(t - lt))), 0, 100);
        li = i; lt = t;
    }
    MEMORYSTATUSEX ms = { sizeof(ms) };
    if (GlobalMemoryStatusEx(&ms)) { n.ram = ms.dwMemoryLoad; n.ramAll = ms.ullTotalPhys / 1073741824.f; n.ramUsed = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.f; }
    SYSTEM_POWER_STATUS sp;
    if (GetSystemPowerStatus(&sp) && sp.BatteryLifePercent <= 100 && !(sp.BatteryFlag & 128)) { n.batt = sp.BatteryLifePercent; n.ac = sp.ACLineStatus == 1; n.battLeft = sp.BatteryLifeTime; } else n.batt = -1;
    bool changed = n.time != g_info.time || n.date != g_info.date || n.cpu != g_info.cpu || n.ram != g_info.ram || n.batt != g_info.batt || n.ac != g_info.ac;
    g_info = n;
    if (!g_histInit) { g_histInit = true; std::fill(g_cpuHist, g_cpuHist + 60, -1.f); std::fill(g_ramHist, g_ramHist + 60, -1.f); }
    std::copy(g_cpuHist + 1, g_cpuHist + 60, g_cpuHist); std::copy(g_ramHist + 1, g_ramHist + 60, g_ramHist); g_cpuHist[59] = (float)n.cpu; g_ramHist[59] = (float)n.ram;
    return changed;
}

// Which tiles there are now; true when that changed. With so many windows that the icons would get small, tiles make room first.
float Base(); float Px(float);
bool BuildTiles() {
    std::vector<Tile> t, was = g_tiles;
    if (g_cfg.music && g_media.has) t.push_back({ T_MEDIA });
    if (g_info.hasWeather && !g_cfg.city.empty()) t.push_back({ T_WEATHER });
    if (g_cfg.showSystem) t.push_back({ T_SYSTEM });
    if (g_cfg.showBattery && g_info.batt >= 0) t.push_back({ T_BATTERY });
    if (g_cfg.showClock) t.push_back({ T_CLOCK });
    g_tiles = t;
    for (TileKind k : { T_SYSTEM, T_WEATHER, T_BATTERY, T_MEDIA, T_CLOCK }) {
        if (Base() >= Px((float)g_cfg.iconSize) * 0.9f) break;
        std::erase_if(g_tiles, [k](const Tile& q) { return q.kind == k; });
    }
    bool same = was.size() == g_tiles.size();
    for (size_t i = 0; same && i < was.size(); i++) same = was[i].kind == g_tiles[i].kind;
    return !same;
}

const wchar_t* WeatherName(int c) {   // WMO weather codes
    if (c == 0) return L"Helder"; if (c <= 2) return L"Licht bewolkt"; if (c == 3) return L"Bewolkt"; if (c <= 48) return L"Mist"; if (c <= 57) return L"Motregen";
    if (c <= 67) return L"Regen"; if (c <= 77) return L"Sneeuw"; if (c <= 82) return L"Buien"; if (c <= 86) return L"Sneeuwbuien"; return L"Onweer";
}

// Weather from open-meteo.com (free, no key). Only the name of the town from the settings is sent, and only when one is filled in.
std::string HttpGet(const wchar_t* host, const std::wstring& path) {
    std::string out;
    HINTERNET s = WinHttpOpen(L"whlite", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    HINTERNET c = s ? WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    if (s) WinHttpSetTimeouts(s, 8000, 8000, 8000, 8000);
    if (r && WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
        DWORD st = 0, sz = sizeof(st), got = 0; char b[4096];
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &sz, nullptr);
        while (st == 200 && out.size() < 65536 && WinHttpReadData(r, b, sizeof(b), &got) && got) out.append(b, got);
    }
    if (r) WinHttpCloseHandle(r); if (c) WinHttpCloseHandle(c); if (s) WinHttpCloseHandle(s);
    return out;
}
bool JsonNum(const std::string& j, size_t from, const char* key, double& v) {   // "key": 1.5 or "key": [1.5, ...]
    size_t p = from == std::string::npos ? from : j.find("\"" + std::string(key) + "\":", from); if (p == std::string::npos) return false;
    const char* q = j.c_str() + p + strlen(key) + 3; while (*q == ' ' || *q == '[') q++;
    char* e = nullptr; v = strtod(q, &e); return e != q;
}
struct WeatherJob { std::wstring city; HWND to; };
struct WeatherData { std::wstring city; int temp, feels, hi, lo, code; bool day; int wind, humid, rain, nDays; Info::Day days[6]; };
std::vector<double> JsonList(const std::string& j, size_t from, const char* key) {   // "key": [1, 2.5, ...]
    std::vector<double> v; size_t p = from == std::string::npos ? from : j.find("\"" + std::string(key) + "\":[", from); if (p == std::string::npos) return v;
    for (const char* q = j.c_str() + p + strlen(key) + 4;;) { char* e = nullptr; double d = strtod(q, &e); if (e == q) break; v.push_back(d); if (*e != ',') break; q = e + 1; }
    return v;
}
bool FetchWeather(const std::wstring& city, WeatherData& w) {
    std::string u = wh::WToUtf8(city); std::wstring q;
    for (unsigned char c : u) { wchar_t h[4]; swprintf(h, 4, L"%%%02X", c); q += h; }
    std::string g = HttpGet(L"geocoding-api.open-meteo.com", L"/v1/search?count=1&language=nl&format=json&name=" + q);
    double lat, lon, t, f = 0, hi = 0, lo = 0, code = 0, day = 1;
    if (!JsonNum(g, 0, "latitude", lat) || !JsonNum(g, 0, "longitude", lon)) return false;
    wchar_t p[500]; swprintf(p, 500, L"/v1/forecast?latitude=%.2f&longitude=%.2f&current=temperature_2m,apparent_temperature,weather_code,is_day,relative_humidity_2m,wind_speed_10m&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=auto&forecast_days=6", lat, lon);
    std::string j = HttpGet(L"api.open-meteo.com", p);
    size_t cu = j.find("\"current\":"), da = j.find("\"daily\":");
    if (cu == std::string::npos || !JsonNum(j, cu, "temperature_2m", t)) return false;
    JsonNum(j, cu, "apparent_temperature", f); JsonNum(j, cu, "weather_code", code); JsonNum(j, cu, "is_day", day);
    JsonNum(j, da, "temperature_2m_max", hi); JsonNum(j, da, "temperature_2m_min", lo);
    w = { city, (int)std::lround(t), (int)std::lround(f), (int)std::lround(hi), (int)std::lround(lo), (int)code, day != 0 };
    double wi = 0, hu = 0; JsonNum(j, cu, "wind_speed_10m", wi); JsonNum(j, cu, "relative_humidity_2m", hu); w.wind = (int)std::lround(wi); w.humid = (int)std::lround(hu);
    auto dc = JsonList(j, da, "weather_code"), dh = JsonList(j, da, "temperature_2m_max"), dl = JsonList(j, da, "temperature_2m_min"), dr = JsonList(j, da, "precipitation_probability_max");
    w.rain = dr.empty() ? 0 : (int)std::lround(dr[0]);
    w.nDays = (int)std::min({ dc.size(), dh.size(), dl.size(), (size_t)6 }); for (int i = 0; i < w.nDays; i++) w.days[i] = { (int)dc[i], (int)std::lround(dh[i]), (int)std::lround(dl[i]) };
    return true;
}
constexpr UINT WM_WEATHER = WM_APP + 6;
ULONGLONG g_weatherAt;   // when to ask again; 0 = now
bool g_weatherBusy;
void AskWeather(HWND to) {   // at most every 30 minutes, a minute after a failure (no network yet after waking up)
    if (g_cfg.city.empty() || g_weatherBusy || (g_weatherAt && gfx::Ms() < g_weatherAt)) return;
    g_weatherBusy = true;
    HANDLE t = CreateThread(nullptr, 0, [](LPVOID a) -> DWORD {
        WeatherJob* j = (WeatherJob*)a; WeatherData* w = new WeatherData();
        bool ok = FetchWeather(j->city, *w);
        if (!PostMessageW(j->to, WM_WEATHER, ok, (LPARAM)w)) delete w;
        delete j; return 0;
    }, new WeatherJob{ g_cfg.city, to }, 0, nullptr);
    if (t) CloseHandle(t); else g_weatherBusy = false;
}

// ---- icons -------------------------------------------------------------------------------------------------
ID2D1Bitmap* IconFor(ID2D1RenderTarget* rt, const Item& it) {
    auto d = g_d2dIcons.find(it.launch);
    if (d != g_d2dIcons.end()) return d->second;
    IWICBitmap* wic = nullptr;
    auto w = g_wicIcons.find(it.launch);
    if (w != g_wicIcons.end()) wic = w->second;
    else {
        std::wstring path = it.trash ? L"shell:RecycleBinFolder" : it.launch;
        wic = gfx::CachedShellIconWic(path, 128);
        if (!wic && !it.wins.empty()) {
            HICON ic = (HICON)SendMessageW(it.wins[0], WM_GETICON, ICON_BIG, 0);
            if (!ic) ic = (HICON)GetClassLongPtrW(it.wins[0], GCLP_HICON);
            wic = gfx::HIconWic(ic);
        }
        g_wicIcons[it.launch] = wic = gfx::Neat(wic);
    }
    ID2D1Bitmap* bmp = nullptr;
    if (wic) rt->CreateBitmapFromWicBitmap(wic, &bmp);
    g_d2dIcons[it.launch] = bmp;
    return bmp;
}

void DropD2dIcons() { for (auto& [k, v] : g_d2dIcons) if (v) v->Release(); g_d2dIcons.clear(); if (g_media.bmp) { g_media.bmp->Release(); g_media.bmp = nullptr; } }   // all made on the surface: gone with it
void DropWicIcons() { for (auto& [k, v] : g_wicIcons) if (v) v->Release(); g_wicIcons.clear(); }   // the Dock owns them (gfx makes a new one per call)

// ---- running windows -> items --------------------------------------------------------------------------------
bool IsTaskbarWindow(HWND h) {
    if (!IsWindowVisible(h)) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) return false;
    if (GetWindow(h, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    if (ex & WS_EX_NOACTIVATE) return false;
    BOOL cloaked = FALSE;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return false;
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd") ||
        !wcscmp(cls, kClass))
        return false;
    if (GetWindowTextLengthW(h) == 0) return false;
    DWORD pid; GetWindowThreadProcessId(h, &pid);
    return pid != GetCurrentProcessId();
}

// exe path / AUMID per window never change, so look them up once (the lookups are the expensive part of a refresh)
std::map<HWND, WinInfo> g_winCache;
std::set<HWND> g_seen;

BOOL CALLBACK EnumWin(HWND h, LPARAM lp) {
    if (!IsTaskbarWindow(h)) return TRUE;
    g_seen.insert(h);
    auto it = g_winCache.find(h);
    if (it == g_winCache.end()) {
        DWORD pid; GetWindowThreadProcessId(h, &pid);
        WinInfo wi; wi.h = h; wi.exe = ExeOfPid(pid); wi.aumid = AumidOfWindow(h);
        wchar_t title[40] = {}; GetWindowTextW(h, title, 40);
        if (!wcsncmp(title, L"whlite instellingen", 19)) { wi.exe = wh::Root() + L"\\whlite.exe"; wi.aumid.clear(); }   // our settings window: whlite icon, not the browser's
        it = g_winCache.emplace(h, std::move(wi)).first;
    }
    WinInfo wi = it->second;
    if (wi.exe.size() > 10 && _wcsicmp(wi.exe.c_str() + wi.exe.size() - 10, L"msedge.exe") == 0) {   // our settings page lives in a browser window
        wchar_t title[40] = {}; GetWindowTextW(h, title, 40);
        if (!wcsncmp(title, L"whlite instellingen", 19)) { wi.exe = wh::Root() + L"\\whlite.exe"; wi.aumid.clear(); }
    }
    ((std::vector<WinInfo>*)lp)->push_back(wi);
    return TRUE;
}

Item* FindByKey(const std::wstring& k) {
    if (k.empty()) return nullptr;
    for (auto& it : g_items) if (!it.trash && it.key == k) return &it;
    return nullptr;
}

// ---- geometry --------------------------------------------------------------------------------------------------
float Px(float dip) { return dip * g_dpi; }

// A thin line separates the pinned apps from apps that are only running (and the trash from the rest), like on a Mac.
bool DividerBefore(size_t i) {
    if (i == 0 || i >= g_items.size()) return false;
    const Item& it = g_items[i];
    if (it.trash) return true;
    if (it.pinned || it.extra || it.launcher || it.quick) return false;
    size_t j = i;
    while (j > 0 && g_items[j - 1].extra) j--;
    return j > 0 && g_items[j - 1].pinned;
}
int DividerCount() { int n = 0; for (size_t i = 0; i < g_items.size(); i++) if (DividerBefore(i)) n++; return n; }

constexpr float kTileGap = 6.f, kTileRoom = 18.f;   // between tiles; between the icons and the first tile (with a divider in it)
float TileWidth(TileKind k) { return k == T_MEDIA ? 158.f : k == T_WEATHER ? 112.f : k == T_SYSTEM ? 98.f : k == T_BATTERY ? 62.f : 78.f; }
float TilesWidth() { float w = 0; for (auto& t : g_tiles) w += Px(TileWidth(t.kind)) + Px(kTileGap); return g_tiles.empty() ? 0.f : w - Px(kTileGap) + Px(kTileRoom); }

// ---- magnification -----------------------------------------------------------------------------------------------
// The whole Dock is one lens: a smooth curve that says how far a point at distance u from the pointer is pushed aside. Icon sizes and
// places both follow from it, so nothing has a motion of its own: the point under the pointer never moves, icons out of reach stand
// completely still, and there are only two moving numbers (where the lens is and how strong it is).
float g_lensX, g_lens;
bool Compact() { return g_cfg.magStyle == L"compact"; }
float Reach() { return Px((float)g_cfg.magRadius) * 1.25f; }
float Push(float u) {
    float a = g_cfg.magnify / 100.f - 1.f;
    if (Compact()) {   // the ends stay put: neighbours give a little (0.85 at most), as in Lucent (hovered 1.34)
        float s = Px((float)g_cfg.iconSize + g_cfg.spacing) * 1.05f;
        return std::min(a, 0.34f) * 1.18f * u * std::exp(-(u / s) * (u / s));
    }
    float r = Reach();
    if (std::fabs(u) >= r) return (u < 0 ? -0.5f : 0.5f) * a * r;
    return 0.5f * a * (u + r / 3.14159265f * std::sin(3.14159265f * u / r));
}
float MaxGrow() { return Compact() ? 0.f : (g_cfg.magnify / 100.f - 1.f) * Reach(); }   // how much wider the Dock gets at most

// Icon size in px, shrunk when there are so many icons that the Dock would not fit on screen.
float Base() {
    float base = Px((float)g_cfg.iconSize), gap = Px((float)g_cfg.spacing);
    float avail = (float)(g_mon.right - g_mon.left) - Px(52.f) - MaxGrow() - TilesWidth() - Px(14.f) * DividerCount();
    float need = (float)g_items.size() * (base + gap);
    return need > avail && need > 0 ? std::max(Px(18.f), avail / g_items.size() - gap) : base;
}

// The window is as wide as the screen and never changes size while the Dock runs: icons that come and go only move inside it.
// (Resizing the drawing surface for every opened window showed as a jump of the whole Dock.) Mouse input is limited by UpdateRegion.
void PositionWindow() {
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_mon = mi.rcMonitor;
    float dpi = GetDpiForWindow(g_win) / 96.f;
    if (dpi != g_dpi) { g_dpi = dpi; if (g_label) { g_label->Release(); g_label = nullptr; } }
    int w = g_mon.right - g_mon.left, h = (int)(Px((float)g_cfg.iconSize) * g_cfg.magnify / 100.f + Px(110.f));
    if (w != g_winW || h != g_winH) {
        g_winW = w; g_winH = h;
        DropD2dIcons();
        g_layer.Resize(w, h);
    }
    SetWindowPos(g_win, nullptr, g_mon.left, g_mon.bottom - g_winH, g_winW, g_winH, SWP_NOZORDER | SWP_NOACTIVATE);
}

bool g_dragging = false, g_dragOut = false;
int g_dragIdx = -1;
float g_dragX = 0, g_dragY = 0, g_dragStartX = 0, g_dragStartY = 0;
float g_offL = 0, g_offR = 0;   // the two ends of the Dock (and the tiles) gliding to their new place after icons came or went

// Everything at rest, centred on the screen, on whole pixels so the icons are sharp.
struct Strip { std::vector<float> left; float a = 0, iconEnd = 0, b = 0; };
Strip Rest() {
    Strip s;
    float base = Base(), gap = Px((float)g_cfg.spacing), extra = Px(14.f);
    size_t n = g_items.size();
    float icons = n ? n * base + (n - 1) * gap + extra * DividerCount() : 0.f;
    s.a = std::round((g_winW - icons - TilesWidth()) / 2.f);
    float x = s.a;
    for (size_t i = 0; i < n; i++) { if (DividerBefore(i)) x += extra; s.left.push_back(std::round(x)); x += base + gap; }
    s.iconEnd = s.a + icons; s.b = s.iconEnd + TilesWidth();
    return s;
}

// How far a point of the resting Dock is moved: everything is under one lens, and the point under the pointer always stays where it is.
// Tiles are wide and hold text, so they follow it for a part (kTileLens): they swell and make room like the icons, without towering over them.
constexpr float kTileLens = 0.55f;
struct Lens {
    float c, e;
    explicit Lens(const Strip& s) { c = std::clamp(g_lensX, s.a, std::max(s.a, s.b)); e = s.iconEnd; }
    float At(float x) const {
        float rest = Compact() ? 0.f : (1.f - kTileLens) * Push(e - c), v = Push(x - c);   // compact: nothing further on moves anyway
        if (c > e) return (x > e ? kTileLens * v : v - rest) * g_lens;
        return (x > e ? kTileLens * v + rest : v) * g_lens;
    }
    float End(float x) const { return Compact() ? 0.f : At(x); }   // the ends stay put in the compact style
};

void Layout() {
    Strip s = Rest(); Lens z(s);
    float base = Base();
    for (size_t i = 0; i < g_items.size(); i++) {
        auto& it = g_items[i];
        float l = s.left[i] + z.At(s.left[i]), r = s.left[i] + base + z.At(s.left[i] + base);
        it.w = r - l; it.cx = (l + r) / 2.f + it.off;
        if (g_dragging && (int)i == g_dragIdx) it.cx = g_dragX;
    }
    float x = std::round(s.iconEnd + Px(kTileRoom));
    for (auto& t : g_tiles) { float w = Px(TileWidth(t.kind)), l = x + z.At(x), r = x + w + z.At(x + w); t.x = l + g_offR; t.w = r - l; x += w + Px(kTileGap); }
}

struct Geo { float pillL, pillR, pillT, pillB, iconBottom; };
Geo PillGeo() {
    Strip s = Rest(); Lens z(s);
    float padX = Px(13.f), padT = Px(10.f), padB = Px(13.f);
    Geo g;
    g.pillL = s.a + z.End(s.a) + g_offL - padX;
    g.pillR = s.b + z.End(s.b) + g_offR + padX;
    g.pillB = g_winH - Px(10.f);
    g.pillT = g.pillB - std::round(Base() + padT + padB);
    g.iconBottom = g.pillB - padB;
    return g;
}

int ItemAt(float x) {
    for (size_t i = 0; i < g_items.size(); i++) if (x >= g_items[i].cx - g_items[i].w / 2.f - Px(3.f) && x <= g_items[i].cx + g_items[i].w / 2.f + Px(3.f)) return (int)i;
    return -1;
}
int TileAt(float x) { for (size_t i = 0; i < g_tiles.size(); i++) if (x >= g_tiles[i].x - Px(3.f) && x <= g_tiles[i].x + g_tiles[i].w + Px(3.f)) return (int)i; return -1; }
// For clicks: the height counts too, so a click just above the Dock does not start an app.
int ItemHit(float x, float y) { int i = ItemAt(x); return i >= 0 && y >= PillGeo().iconBottom - g_items[i].w - Px(8.f) ? i : -1; }
int TileHit(float x, float y) { int i = TileAt(x); return i >= 0 && y >= PillGeo().pillT - Base() * (g_tiles[i].w / Px(TileWidth(g_tiles[i].kind)) - 1.f) ? i : -1; }

void UpdateRegion();
void ActivateWindow(HWND h);

// Launchpad icon: rounded tile with a 3x3 grid of coloured dots (drawn, so there is nothing to load)
// The tile of our own two icons: a piece of glass, a little brighter than the Dock.
void IconTile(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, const D2D1_RECT_F& r) {
    float s = r.right - r.left, e = s * 0.01f;
    D2D1_GRADIENT_STOP st[2] = { { 0.f, D2D1::ColorF(1, 1, 1, 0.22f) }, { 1.f, D2D1::ColorF(1, 1, 1, 0.13f) } };
    ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* lg = nullptr; rt->CreateGradientStopCollection(st, 2, &gs);
    if (gs) rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ r.left, r.top }, { r.left, r.bottom }), gs, &lg);
    b->SetColor(D2D1::ColorF(0.05f, 0.05f, 0.08f, 0.34f)); rt->FillRoundedRectangle({ r, s * 0.23f, s * 0.23f }, b);   // smoked, so the signs stand out over anything
    if (lg) { rt->FillRoundedRectangle({ r, s * 0.23f, s * 0.23f }, lg); lg->Release(); }
    if (gs) gs->Release();
    b->SetColor(D2D1::ColorF(1, 1, 1, 0.20f));
    rt->DrawRoundedRectangle({ D2D1::RectF(r.left + e, r.top + e, r.right - e, r.bottom - e), s * 0.22f, s * 0.22f }, b, s * 0.02f);
}

void DrawLauncherIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r) {
    float s = r.right - r.left;
    ID2D1SolidColorBrush* b = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &b); if (!b) return;
    IconTile(rt, b, r);
    float cell = s * 0.15f, gap = s * 0.085f, x0 = r.left + (s - (3 * cell + 2 * gap)) / 2.f, y0 = r.top + (s - (3 * cell + 2 * gap)) / 2.f;
    for (int i = 0; i < 9; i++) {
        b->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
        float x = x0 + (i % 3) * (cell + gap), y = y0 + (i / 3) * (cell + gap);
        rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + cell, y + cell), cell * 0.34f, cell * 0.34f }, b);
    }
    b->Release();
}

// Quick-settings icon: two toggles on a tile
void DrawQuickIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r) {
    float s = r.right - r.left;
    ID2D1SolidColorBrush* b = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &b); if (!b) return;
    IconTile(rt, b, r);
    float w = s * 0.62f, h = s * 0.22f, x = r.left + (s - w) / 2.f;
    for (int i = 0; i < 2; i++) {
        float y = r.top + s * (i ? 0.58f : 0.2f);
        b->SetColor(D2D1::ColorF(1, 1, 1, i ? 0.38f : 0.95f));
        rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + w, y + h), h / 2, h / 2 }, b);
        b->SetColor(i ? D2D1::ColorF(1, 1, 1, 1) : D2D1::ColorF(0.22f, 0.23f, 0.27f, 1.f));
        float kx = i ? x + h / 2 : x + w - h / 2;
        rt->FillEllipse({ { kx, y + h / 2 }, h * 0.38f, h * 0.38f }, b);
    }
    b->Release();
}

// What plays: the cover with rounded corners (a music note on a tile in its colour without one); paused, it is dimmed with a play sign.
void DrawMediaIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, bool hover, bool sign = true) {
    float s = r.right - r.left, rad = s * 0.23f;
    ID2D1SolidColorBrush* b = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(g_media.r, g_media.g, g_media.b, 1.f), &b);
    if (!b) return;
    if (!g_media.bmp && g_media.cw) rt->CreateBitmap({ 96, 96 }, g_media.px.data(), 96 * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &g_media.bmp);
    if (g_media.bmp) {
        ID2D1BitmapBrush* bb = nullptr;
        rt->CreateBitmapBrush(g_media.bmp, &bb);
        if (bb) { bb->SetTransform(D2D1::Matrix3x2F::Scale(s / 96.f, s / 96.f) * D2D1::Matrix3x2F::Translation(r.left, r.top)); rt->FillRoundedRectangle({ r, rad, rad }, bb); bb->Release(); }
    } else {
        rt->FillRoundedRectangle({ r, rad, rad }, b);
        b->SetColor(D2D1::ColorF(1, 1, 1, 0.92f));   // a quaver: head and stem
        rt->FillEllipse({ { r.left + s * 0.42f, r.top + s * 0.68f }, s * 0.12f, s * 0.09f }, b);
        rt->FillRectangle(D2D1::RectF(r.left + s * 0.51f, r.top + s * 0.24f, r.left + s * 0.55f, r.top + s * 0.68f), b);
        rt->FillRectangle(D2D1::RectF(r.left + s * 0.51f, r.top + s * 0.24f, r.left + s * 0.68f, r.top + s * 0.31f), b);
    }
    if (sign && (!g_media.playing || hover)) {   // paused (play sign), or under the pointer while playing (pause sign)
        b->SetColor(D2D1::ColorF(0, 0, 0, g_media.playing ? 0.35f : 0.45f));
        rt->FillRoundedRectangle({ r, rad, rad }, b);
        b->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, u = s * 0.14f;
        if (g_media.playing) { rt->FillRoundedRectangle({ D2D1::RectF(cx - u, cy - u * 1.2f, cx - u * 0.35f, cy + u * 1.2f), u * 0.2f, u * 0.2f }, b); rt->FillRoundedRectangle({ D2D1::RectF(cx + u * 0.35f, cy - u * 1.2f, cx + u, cy + u * 1.2f), u * 0.2f, u * 0.2f }, b); }
        else {
            ID2D1PathGeometry* pg = nullptr; ID2D1GeometrySink* sk = nullptr;
            ID2D1Factory* fac = nullptr; rt->GetFactory(&fac);   // the surface's own factory: a path from another one makes Direct2D drop the whole frame
            if (fac) { fac->CreatePathGeometry(&pg); fac->Release(); }
            if (pg && SUCCEEDED(pg->Open(&sk))) {
                sk->BeginFigure({ cx - u * 0.8f, cy - u * 1.2f }, D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine({ cx + u * 1.1f, cy }); sk->AddLine({ cx - u * 0.8f, cy + u * 1.2f });
                sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->Close(); sk->Release();
                rt->FillGeometry(pg, b);
            }
            if (pg) pg->Release();
        }
    }
    b->Release();
}

// ---- drawing the information tiles ------------------------------------------------------------------------------------------
void Text(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, const std::wstring& s, const D2D1_RECT_F& r, float dip, bool bold, D2D1_COLOR_F col, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
    static std::map<int, IDWriteTextFormat*> fonts; static float dpi = 0;
    if (dpi != g_dpi) { for (auto& [k, f] : fonts) if (f) f->Release(); fonts.clear(); dpi = g_dpi; }
    auto& f = fonts[(int)(dip * 10) * 2 + bold];
    if (!f) {
        f = gfx::Font(L"Segoe UI Variable Text", Px(dip), bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL); if (!f) return;
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* dots = nullptr; F().dw->CreateEllipsisTrimmingSign(f, &dots);
        DWRITE_TRIMMING t = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; f->SetTrimming(&t, dots); if (dots) dots->Release();
    }
    f->SetTextAlignment(al); b->SetColor(col);
    rt->DrawTextW(s.c_str(), (UINT32)s.size(), f, r, b, D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
}

void DrawWeatherSign(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, float x, float cy, float s, int code, bool day, bool light) {
    auto dot = [&](float px, float py, float r) { rt->FillEllipse({ { x + s * px, cy + s * (py - 0.5f) }, s * r, s * r }, b); };
    bool cloud = code >= 2;
    if (code <= 2) {   // sun, or the moon at night
        b->SetColor(day ? D2D1::ColorF(1.f, 0.76f, 0.18f, 1.f) : D2D1::ColorF(0.80f, 0.84f, 0.95f, 1.f));
        dot(cloud ? 0.64f : 0.5f, cloud ? 0.34f : 0.5f, cloud ? 0.22f : 0.30f);
        if (!cloud && day) for (int k = 0; k < 8; k++) { float a = k * 0.785398f; rt->DrawLine({ x + s * (0.5f + 0.38f * std::cos(a)), cy + s * 0.38f * std::sin(a) }, { x + s * (0.5f + 0.48f * std::cos(a)), cy + s * 0.48f * std::sin(a) }, b, s * 0.07f); }
    }
    if (!cloud) return;
    bool wet = code >= 51;
    float up = wet ? -0.12f : 0.06f;
    b->SetColor(light ? D2D1::ColorF(0.62f, 0.67f, 0.75f, 1.f) : D2D1::ColorF(0.86f, 0.89f, 0.94f, 1.f));
    dot(0.30f, 0.58f + up, 0.18f); dot(0.50f, 0.46f + up, 0.23f); dot(0.70f, 0.58f + up, 0.18f);
    rt->FillRectangle(D2D1::RectF(x + s * 0.30f, cy + s * (0.08f + up), x + s * 0.70f, cy + s * (0.26f + up)), b);
    if (!wet) return;
    bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    b->SetColor(code >= 95 ? D2D1::ColorF(1.f, 0.80f, 0.2f, 1.f) : snow ? D2D1::ColorF(0.75f, 0.88f, 1.f, 1.f) : D2D1::ColorF(0.35f, 0.65f, 1.f, 1.f));
    for (int k = 0; k < 3; k++) {
        float px = 0.32f + k * 0.18f;
        if (snow) dot(px, 0.86f, 0.05f);
        else rt->DrawLine({ x + s * px, cy + s * 0.27f }, { x + s * (px - 0.05f), cy + s * 0.44f }, b, s * 0.07f);
    }
}

bool FlyTile(TileKind k);   // folded out now?
void DrawTile(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, const Tile& t, const Geo& g, bool hover) {
    float base = Base(), h = std::max(base, Px(32.f)), top = g.pillT + ((g.pillB - g.pillT) - h) / 2.f, cy = top + h / 2.f, w0 = Px(TileWidth(t.kind)), mx = t.x + t.w / 2.f;
    D2D1_RECT_F r = D2D1::RectF(mx - w0 / 2.f, top, mx + w0 / 2.f, top + h);
    D2D1_MATRIX_3X2_F was; rt->GetTransform(&was); float k = t.w / w0;   // the whole tile grows upward from its bottom edge, like an icon
    rt->SetTransform(D2D1::Matrix3x2F::Scale(k, k, D2D1::Point2F(mx, r.bottom)) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
    D2D1_COLOR_F ink = D2D1::ColorF(1, 1, 1, 0.97f), muted = D2D1::ColorF(1, 1, 1, 0.74f);
    auto shade = [&](float a) { return D2D1::ColorF(1, 1, 1, a); };
    float round = std::min(h * 0.30f, Px(14.f)); b->SetColor(D2D1::ColorF(0.06f, 0.06f, 0.08f, 0.38f)); rt->FillRoundedRectangle({ r, round, round }, b);   // smoked, so the text can be read over anything
    b->SetColor(shade(hover ? 0.15f : 0.08f)); rt->FillRoundedRectangle({ r, round, round }, b);
    float in = Px(10.f), mid = Px(0.5f);
    D2D1_RECT_F up = D2D1::RectF(r.left + in, cy - Px(17.f), r.right - in, cy + mid), low = D2D1::RectF(r.left + in, cy, r.right - in, cy + Px(15.f));   // two lines, centred together
    auto C = DWRITE_TEXT_ALIGNMENT_CENTER;
    switch (t.kind) {
        case T_CLOCK:
            up.left = low.left = r.left; up.right = low.right = r.right;
            Text(rt, b, g_info.time, up, 14.f, true, ink, C); Text(rt, b, g_info.date, low, 10.f, false, muted, C);
            break;
        case T_BATTERY: {
            float w = Px(25.f), bh = Px(12.f), x = (r.left + r.right - w - Px(3.f)) / 2.f, y = cy - Px(14.f);
            b->SetColor(shade(0.38f)); rt->DrawRoundedRectangle({ D2D1::RectF(x, y, x + w, y + bh), Px(3.8f), Px(3.8f) }, b, Px(1.1f));
            rt->FillRoundedRectangle({ D2D1::RectF(x + w + Px(1.4f), y + bh * 0.32f, x + w + Px(3.2f), y + bh * 0.68f), Px(1.f), Px(1.f) }, b);
            b->SetColor(g_info.ac ? D2D1::ColorF(0.20f, 0.78f, 0.35f, 1.f) : g_info.batt <= 20 ? D2D1::ColorF(1.f, 0.27f, 0.23f, 1.f) : ink);
            float fw = (w - Px(4.f)) * std::max(0.08f, g_info.batt / 100.f);
            rt->FillRoundedRectangle({ D2D1::RectF(x + Px(2.f), y + Px(2.f), x + Px(2.f) + fw, y + bh - Px(2.f)), Px(2.2f), Px(2.2f) }, b);
            low.left = r.left; low.right = r.right;
            Text(rt, b, std::to_wstring(g_info.batt) + L"%", low, 11.f, true, ink, C);
            break;
        }
        case T_SYSTEM:
            for (int n = 0; n < 2; n++) {   // two quiet columns: a number and what it is
                int v = n ? g_info.ram : g_info.cpu; float half = (r.right - r.left - Px(8.f)) / 2.f, l = r.left + Px(4.f) + n * half;
                Text(rt, b, std::to_wstring(v) + L"%", D2D1::RectF(l, up.top, l + half, up.bottom), 13.f, true, v >= 90 ? D2D1::ColorF(1.f, 0.42f, 0.38f, 1.f) : ink, C);
                Text(rt, b, n ? L"RAM" : L"CPU", D2D1::RectF(l, low.top, l + half, low.bottom), 10.f, false, muted, C);
            }
            break;
        case T_WEATHER:
            DrawWeatherSign(rt, b, r.left + Px(8.f), cy, Px(26.f), g_info.code, g_info.day, false);
            up.left = low.left = r.left + Px(40.f); up.right = low.right = r.right - Px(5.f);
            Text(rt, b, std::to_wstring(g_info.temp) + L"\u00B0", up, 14.5f, true, ink); Text(rt, b, WeatherName(g_info.code), low, 10.f, false, muted);
            break;
        case T_MEDIA: {
            float s = h - Px(10.f);
            DrawMediaIcon(rt, D2D1::RectF(r.left + Px(5.f), cy - s / 2.f, r.left + Px(5.f) + s, cy + s / 2.f), hover);
            up.left = low.left = r.left + s + Px(13.f); up.right = low.right = r.right - Px(8.f);
            Text(rt, b, g_media.title, up, 12.f, true, ink); Text(rt, b, g_media.artist.empty() ? (g_media.playing ? L"Speelt" : L"Gepauzeerd") : g_media.artist, low, 10.5f, false, muted);
            break;
        }
    }
    rt->SetTransform(was);
}

std::wstring TileLabel(const Tile& t) {   // what the label above a tile says: the details
    wchar_t b[200] = L"";
    switch (t.kind) {
        case T_CLOCK: return g_info.longDate;
        case T_SYSTEM: swprintf(b, 200, L"Processor %d%%  \u00B7  geheugen %.1f van %.0f GB", g_info.cpu, g_info.ramUsed, g_info.ramAll); break;
        case T_BATTERY:
            if (g_info.ac) swprintf(b, 200, g_info.batt >= 100 ? L"Batterij vol" : L"Batterij %d%%, laadt op", g_info.batt);
            else if (g_info.battLeft != (DWORD)-1) swprintf(b, 200, L"Batterij %d%%, nog %lu u %02lu min", g_info.batt, g_info.battLeft / 3600, g_info.battLeft / 60 % 60);
            else swprintf(b, 200, L"Batterij %d%%", g_info.batt);
            break;
        case T_WEATHER: swprintf(b, 200, L"%ls: %ls, voelt als %d\u00B0, vandaag %d\u00B0 tot %d\u00B0", g_info.place.c_str(), WeatherName(g_info.code), g_info.feels, g_info.lo, g_info.hi); break;
        case T_MEDIA: return g_media.artist.empty() ? g_media.title : g_media.title + L" \u2014 " + g_media.artist;
    }
    return b;
}

// ---- drawing ------------------------------------------------------------------------------------------------------
int g_hover = -1, g_hoverTile = -1;           // what is under the pointer
float g_labelX, g_labelY, g_labelA;           // the label glides from icon to icon and fades in and out
std::wstring g_labelText;
float g_dropMark = -1.f;                      // where a file dragged from Explorer would be pinned (window px)

void Draw(ID2D1DeviceContext* rt) {
    Geo g = PillGeo();
    float slide = g_hide * (g_winH - g.pillT + Px(18.f));
    rt->SetTransform(D2D1::Matrix3x2F::Translation(0, slide));

    float rad = Px((float)g_cfg.cornerRadius);
    D2D1_ROUNDED_RECT pill = { D2D1::RectF(g.pillL, g.pillT, g.pillR, g.pillB), rad, rad };
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.05f), &br);
    if (!br) return;
    D2D1_COLOR_F cover = D2D1::ColorF(g_media.r, g_media.g, g_media.b);   // the Dock takes the colour of the cover that plays
    wh::SkinBody(rt, pill.rect, rad, g_dpi, 1.f, wh::PART_DOCK, g_cfg.music && g_media.has && g_media.playing ? &cover : nullptr);

    // dividers: pinned | running | trash | information
    auto divider = [&](float x) {
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
        rt->FillRoundedRectangle({ D2D1::RectF(x - Px(0.5f), g.pillT + Px(18.f), x + Px(0.5f), g.pillB - Px(18.f)), Px(0.6f), Px(0.6f) }, br);
    };
    for (size_t i = 1; i < g_items.size(); i++) if (DividerBefore(i)) divider((g_items[i - 1].cx + g_items[i - 1].w / 2.f + g_items[i].cx - g_items[i].w / 2.f) / 2.f);
    if (!g_tiles.empty() && !g_items.empty()) divider(g_tiles[0].x - Px(kTileRoom / 2.f));

    DWORD now = (DWORD)gfx::Ms();
    HWND fgWin = GetForegroundWindow();
    auto icon = [&](Item& it) {
        float bounceY = 0, lift = 0, op = it.born;
        if (it.launchTick) {
            float t = (now - it.launchTick) / 1000.f;
            if (t > 4.f) it.launchTick = 0;
            else bounceY = std::fabs(std::sin(t * 3.14159f * 1.6f)) * Px(18.f) * std::max(0.25f, 1.f - t / 4.f);
        }
        if (g_dragging && g_dragOut && &it == &g_items[g_dragIdx]) { lift = std::min(g.iconBottom - g_dragY - it.w / 2.f, g.iconBottom - it.w - Px(2.f)); op = 0.6f; }   // pulled off the Dock: follows the pointer
        float s = it.w * (0.6f + 0.4f * it.born), y = g.iconBottom - bounceY - lift;
        D2D1_RECT_F r = D2D1::RectF(it.cx - s / 2.f, y - s, it.cx + s / 2.f, y);
        if (it.launcher) DrawLauncherIcon(rt, r);
        else if (it.quick) DrawQuickIcon(rt, r);
        else if (ID2D1Bitmap* bmp = IconFor(rt, it)) rt->DrawBitmap(bmp, &r, op, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr);
        else { br->SetColor(D2D1::ColorF(0.5f, 0.5f, 0.5f, 0.5f * op)); rt->FillRoundedRectangle({ r, s * 0.22f, s * 0.22f }, br); }

        if (g_cfg.showIndicators && it.running && !it.pinned) {   // pinned icons carry no dot: the copy right of the divider shows what is open
            bool front = std::find(it.wins.begin(), it.wins.end(), fgWin) != it.wins.end();   // the app in front gets a longer, brighter mark
            br->SetColor(D2D1::ColorF(1, 1, 1, (front ? 0.95f : 0.55f) * op));
            float hw = front ? Px(6.f) : Px(2.f), hh = Px(2.f);
            rt->FillRoundedRectangle({ D2D1::RectF(it.cx - hw, g.pillB - Px(6.5f) - hh, it.cx + hw, g.pillB - Px(6.5f) + hh), hh, hh }, br);
        }
    };
    for (size_t i = 0; i < g_items.size(); i++) if (!g_dragging || (int)i != g_dragIdx) icon(g_items[i]);
    if (g_dragging && g_dragIdx >= 0) icon(g_items[g_dragIdx]);   // on top of the others
    // Letters are not fitted to whole pixels here: while a tile grows they would jump from size to size.
    static IDWriteRenderingParams* smooth = [] {
        IDWriteFactory2* f = nullptr; IDWriteRenderingParams2* rp = nullptr; IDWriteRenderingParams* d = nullptr;
        if (SUCCEEDED(F().dw->QueryInterface(__uuidof(IDWriteFactory2), (void**)&f)) && SUCCEEDED(F().dw->CreateRenderingParams(&d)))
            f->CreateCustomRenderingParams(d->GetGamma(), d->GetEnhancedContrast(), 1.f, 0.f, DWRITE_PIXEL_GEOMETRY_FLAT, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_DISABLED, &rp);
        if (d) d->Release(); if (f) f->Release(); return (IDWriteRenderingParams*)rp;
    }();
    rt->SetTextRenderingParams(smooth);
    for (size_t i = 0; i < g_tiles.size(); i++) DrawTile(rt, br, g_tiles[i], g, (int)i == g_hoverTile || FlyTile(g_tiles[i].kind));
    rt->SetTextRenderingParams(nullptr);

    if (g_dropMark >= 0.f) {   // a file from Explorer would be pinned here
        br->SetColor(D2D1::ColorF(0.25f, 0.62f, 1.f, 1.f));
        rt->FillRoundedRectangle({ D2D1::RectF(g_dropMark - Px(1.5f), g.pillT + Px(9.f), g_dropMark + Px(1.5f), g.pillB - Px(9.f)), Px(1.5f), Px(1.5f) }, br);
    }

    if (g_labelA > 0.01f && !g_labelText.empty()) {
        if (!g_label) { g_label = gfx::Font(L"Segoe UI Variable Text", Px(12.5f), DWRITE_FONT_WEIGHT_MEDIUM); if (g_label) g_label->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); }
        IDWriteTextLayout* tl = nullptr;
        if (g_label && SUCCEEDED(F().dw->CreateTextLayout(g_labelText.c_str(), (UINT32)g_labelText.size(), g_label, Px(380.f), Px(26.f), &tl))) {
            IDWriteInlineObject* dots = nullptr; F().dw->CreateEllipsisTrimmingSign(g_label, &dots);   // one line, cut with … (browser titles are long)
            DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; tl->SetTrimming(&trim, dots); if (dots) dots->Release();
            DWRITE_TEXT_METRICS m; tl->GetMetrics(&m);
            float w = std::min(m.width, Px(380.f)) + Px(22.f), h = Px(26.f), a = g_labelA;
            float left = std::clamp(g_labelX - w / 2.f, Px(6.f), std::max(Px(6.f), g_winW - w - Px(6.f))), top = g_labelY - h;
            D2D1_ROUNDED_RECT lb = { D2D1::RectF(left, top, left + w, top + h), Px(8.f), Px(8.f) };
            br->SetColor(D2D1::ColorF(0.17f, 0.17f, 0.19f, 0.98f * a));
            rt->FillRoundedRectangle(lb, br);
            br->SetColor(D2D1::ColorF(1.f, 1.f, 1.f, 0.12f * a));
            rt->DrawRoundedRectangle(lb, br, Px(1.f));
            br->SetColor(D2D1::ColorF(1, 1, 1, 0.95f * a));
            rt->DrawTextLayout({ left + Px(11.f), top }, tl, br);
            tl->Release();
        }
    }
    br->Release();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
}

void Render() {
    if (!g_layer.W() || !g_winW) return;
    g_behind.Shown(g_win, g_hide < 0.995f);   // before it slides in
    if (auto* rt = g_layer.Begin()) { wh::g_back = &g_behind; wh::g_backX = wh::g_backY = 0; Draw(rt); wh::g_back = nullptr; g_layer.End(); }
    UpdateRegion();
}

// Mouse input only reaches the pill (plus the part of magnified icons that stick out above it), and nothing at all while the Dock is
// slid away. HTTRANSPARENT would not let clicks through to other processes' windows. The region also clips what is drawn, so it holds
// the label too while the pointer is on the Dock; it changes when the pointer comes or goes, not on every frame.
void UpdateRegion() {
    Geo g = PillGeo(); Strip s = Rest();
    bool active = g_inside || g_menuOpen || g_lens > 0.05f || g_labelA > 0.02f;   // something sticks out above the pill
    for (auto& it : g_items) active |= it.launchTick != 0;
    float grow = active ? MaxGrow() + Px(80.f) : Px(24.f), up = active ? Base() * (g_cfg.magnify / 100.f - 1.f) + Px(60.f) : Px(8.f);
    float slide = active || g_hide != g_hideTarget ? 0.f : g_hide * (g_winH - g.pillT + Px(18.f));
    static RECT last = { -1, -1, -1, -1 };
    RECT r = { 0, 0, 0, 0 };
    if (g_dragging) r = { 0, 0, g_winW, g_winH };
    else if (g_hide < 0.995f) r = { (LONG)std::max(0.f, s.a - grow), (LONG)std::max(0.f, g.pillT - up + slide), (LONG)std::min((float)g_winW, s.b + grow), (LONG)g_winH };
    if (!memcmp(&r, &last, sizeof(r))) return;
    last = r;
    SetWindowRgn(g_win, CreateRectRgn(r.left, r.top, std::max(r.left, r.right), std::max(r.top, r.bottom)), FALSE);
}

// ---- animation ----------------------------------------------------------------------------------------------------
// Everything eases to its goal at a fixed rate per second (exact for any frame rate). Returns true while it is still under way.
bool Ease(float& v, float goal, float rate, float dt, float eps) {
    if (v == goal) return false;
    v += (goal - v) * (1.f - std::exp(-rate * dt));
    if (std::fabs(goal - v) < eps) v = goal;
    return true;
}

bool Animate(float dt) {
    bool moving = false;
    Strip s = Rest();
    if (!g_menuOpen) {   // a menu or the quick panel is open: the Dock stands still, whatever the pointer does there
        float x = (float)g_cursor.x;
        bool on = g_inside && !g_dragging && g_hide < 0.5f && g_cfg.magnify > 100;
        if (on) { if (g_lens < 0.02f) g_lensX = x; else moving |= Ease(g_lensX, x, 45.f, dt, 0.15f); }
        moving |= Ease(g_lens, on ? 1.f : 0.f, 16.f, dt, 0.002f);
    }
    for (auto& it : g_items) {
        moving |= Ease(it.off, 0.f, 15.f, dt, 0.3f); moving |= Ease(it.born, 1.f, 13.f, dt, 0.01f);
        if (it.launchTick) moving = true;
    }
    moving |= Ease(g_offL, 0.f, 15.f, dt, 0.3f); moving |= Ease(g_offR, 0.f, 15.f, dt, 0.3f);
    moving |= Ease(g_hide, g_hideTarget, 16.f, dt, 0.003f);   // Lucent slides at this rate
    Layout();

    // the label: for a moment the new volume, or what letting go of a pulled-off icon does (names are not shown)
    Geo g = PillGeo();
    bool item = g_hover >= 0 && g_hover < (int)g_items.size(), tile = !item && g_hoverTile >= 0 && g_hoverTile < (int)g_tiles.size();
    bool show = g_volAt && g_volIdx == (item ? g_hover : tile ? -2 : -3) && !g_menuOpen && !g_dragging && g_hide < 0.5f;
    if (g_dragging && g_dragOut) { show = true; g_labelText = L"Loslaten om te verwijderen"; g_labelX = g_dragX; g_labelY = std::max(Px(28.f), g_dragY - Px(30.f)); }
    else if (show) {
        float gx = item ? g_items[g_hover].cx : g_tiles[g_hoverTile].x + g_tiles[g_hoverTile].w / 2.f;
        float gy = g.iconBottom - Base() * (1.f + (Compact() ? std::min(0.34f, g_cfg.magnify / 100.f - 1.f) : g_cfg.magnify / 100.f - 1.f)) - Px(9.f);
        if (g_labelA < 0.05f) { g_labelX = gx; g_labelY = gy; } else { moving |= Ease(g_labelX, gx, 26.f, dt, 0.3f); moving |= Ease(g_labelY, gy, 26.f, dt, 0.3f); }
        std::wstring text = g_volPct < 0 ? L"Geen geluid van deze app" : L"Volume " + std::to_wstring(g_volPct) + L"%";
        if (text != g_labelText) { g_labelText = text; g_dirty = true; }
    }
    if (g_volAt && gfx::Ms() - g_volAt >= 1500) { g_volAt = 0; g_dirty = true; }
    moving |= Ease(g_labelA, show ? 1.f : 0.f, 20.f, dt, 0.01f);
    return g_moving = moving || g_dragging;
}

// Which pinned place a point of the Dock belongs to: 0 = before the first pinned icon.
size_t PinIndex(float x, float* mark = nullptr) {
    size_t n = 0; float m = -1.f, half = Px((float)g_cfg.spacing) / 2.f;
    for (auto& it : g_items) {
        if (it.launcher || it.quick) { m = it.cx + it.w / 2.f + half; continue; }
        if (!it.pinned) continue;
        if (it.cx > x) { if (n == 0) m = it.cx - it.w / 2.f - half; break; }
        n++; m = it.cx + it.w / 2.f + half;
    }
    if (mark) *mark = m;
    return n;
}

void InfoTick();

#ifndef DOCK_CURSOR
#define DOCK_CURSOR GetCursorPos   // the test moves its own pointer
#endif
POINT Pointer() {   // reading it fails while the lock screen or an administrator prompt is up: then it stays where it was
    static POINT last = { -32000, -32000 }; POINT p;
    if (DOCK_CURSOR(&p)) last = p;
    return last;
}

void Frame() {
    g_pacer.Ack();
    if (g_sleeping) { g_pacer.Stop(); if (g_ticking) { g_ticking = false; timeEndPeriod(1); } g_lastFrame = 0; return; }
    ULONGLONG now = gfx::Ms();
    LARGE_INTEGER qn, qf; QueryPerformanceCounter(&qn); QueryPerformanceFrequency(&qf);   // exact frame time: whole ms make the motion uneven
    float dt = g_lastFrame ? std::min(0.05f, (float)((qn.QuadPart - (LONGLONG)g_lastFrame) / (double)qf.QuadPart)) : 0.016f;
    g_lastFrame = (ULONGLONG)qn.QuadPart;
    POINT p = Pointer();
    g_cursor = { p.x - g_mon.left, p.y - (g_mon.bottom - g_winH) };
    Geo geo = PillGeo();
    // purely geometric (no WindowFromPoint): enter on the pill, leave only a little outside it, so quick moves do not flicker
    float padX = g_inside ? Px(24.f) : Px(4.f), padTop = g_inside ? Base() * (g_cfg.magnify / 100.f - 1.f) + Px(14.f) : Px(2.f);
    bool wasInside = g_inside;
    if (!g_menuOpen) g_inside = !g_fullscreenHidden && !g_launchpad && g_hide < 0.9f && g_cursor.x >= geo.pillL - padX && g_cursor.x <= geo.pillR + padX && g_cursor.y >= geo.pillT - padTop && g_cursor.y <= g_winH + Px(4.f);
    if (g_dragging) g_inside = true;
    int hover = g_inside && !g_menuOpen && !g_dragging ? ItemAt((float)g_cursor.x) : -1, hoverTile = g_inside && !g_menuOpen && !g_dragging && hover < 0 ? TileHit((float)g_cursor.x, (float)g_cursor.y) : -1;
    if (hover != g_hover || hoverTile != g_hoverTile || g_inside != wasInside) { g_hover = hover; g_hoverTile = hoverTile; g_dirty = true; }
    {   // a file dragged over the Dock: a mark shows where it would be pinned; held still over an app, that app comes forward
        static bool downAtEntry; static int dwellIdx = -1; static ULONGLONG dwellStart; static bool fired;
        bool btn = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (g_inside && !wasInside) downAtEntry = btn;
        if (!btn || !g_inside) downAtEntry = false;
        float mark = -1.f;
        if (downAtEntry && !g_dragging && !g_menuOpen) {
            GUITHREADINFO gi = { sizeof(gi) };
            bool file = !(GetGUIThreadInfo(0, &gi) && (gi.flags & GUI_INMOVESIZE));   // not when a window is being moved
            bool middle = hover >= 0 && std::fabs(g_cursor.x - g_items[hover].cx) < g_items[hover].w * 0.28f;
            if (file && !middle) PinIndex((float)g_cursor.x, &mark);
            if (hover != dwellIdx) { dwellIdx = hover; dwellStart = now; fired = false; }
            else if (!fired && file && hover >= 0 && now - dwellStart >= 700 && !g_items[hover].wins.empty()) { fired = true; ActivateWindow(g_items[hover].wins[0]); }
        } else dwellIdx = -1;
        if (mark != g_dropMark) { g_dropMark = mark; g_dirty = true; }
    }

    // Hiding as Lucent does it: away for 400 ms with 24 px to spare before it goes, back at once when the pointer touches the edge
    // under the Dock, and never away while a menu, the quick panel or a drag needs it.
    static ULONGLONG awayAt; bool waiting = false, away = g_hideTarget > 0.5f;
    if (g_launchpad && !g_menuOpen && !g_dragging) { g_hideTarget = 1.f; awayAt = 0; }
    else if (g_cfg.autoHide && !g_menuOpen && !g_dragging) {
        bool under = g_cursor.x >= geo.pillL - Px(24.f) && g_cursor.x <= geo.pillR + Px(24.f), atEdge = under && p.y >= g_mon.bottom - 3 && p.y < g_mon.bottom + 1;
        if (g_hideTarget > 0.5f) { if (atEdge) { g_hideTarget = 0.f; awayAt = 0; } }
        else if (g_inside || (under && g_cursor.y >= geo.pillT - Px(24.f))) awayAt = 0;
        else if (!awayAt) { awayAt = now; waiting = true; }
        else if (now - awayAt >= 400) { g_hideTarget = 1.f; awayAt = 0; }
        else waiting = true;
        if (g_hideTarget < 0.5f && !awayAt && !g_inside) waiting = true;   // beside the Dock: keep looking
    } else { g_hideTarget = 0.f; awayAt = 0; }
    if (away && g_hideTarget < 0.5f) InfoTick(); else if (g_hideTarget > 0.5f) KillTimer(g_win, kInfoTimer);

    bool moving = Animate(dt);
    static bool goneDrawn;   // slid away: one last empty frame, then nothing is drawn any more
    bool gone = g_hide >= 1.f;
    if ((moving || g_dirty) && !(gone && goneDrawn)) { g_dirty = false; Render(); }
    else UpdateRegion();   // also without a new picture: the Dock must not hold on to clicks beside it
    goneDrawn = gone;
    if (!moving && !waiting && !(g_inside && !g_menuOpen)) { g_pacer.Stop(); KillTimer(g_win, kFrameTimer); if (g_ticking) { g_ticking = false; timeEndPeriod(1); } g_lastFrame = 0; UpdateRegion(); }
    else if (g_pacer.Start(g_win, kFrameTimer)) KillTimer(g_win, kFrameTimer);   // in step with the screen while the pointer is on it: a frame is drawn only when something moved
}

void Kick() { g_dirty = true; if (g_sleeping) return; if (!g_ticking) { g_ticking = true; timeBeginPeriod(1); } if (g_pacer.Start(g_win, kFrameTimer)) KillTimer(g_win, kFrameTimer); }   // 1 ms timer resolution only while animating, so frames come at an even 16 ms

// Put around a change of what is on the Dock: afterwards everything glides from where it was to its new place, new icons grow in.
struct Glide {
    std::map<std::wstring, std::pair<float, float>> old; float l = 0, r = 0; bool live;
    Glide() : live(g_winW > 0 && !g_items.empty()) {
        if (!live) return;
        Geo g = PillGeo(); l = g.pillL; r = g.pillR;
        for (auto& it : g_items) old[it.key] = { it.cx, it.born };
    }
    ~Glide() {
        g_offL = g_offR = 0; g_hover = g_hoverTile = -1;
        for (auto& it : g_items) { auto f = old.find(it.key); it.off = 0; it.born = !live ? 1.f : f != old.end() ? f->second.second : 0.f; }
        if (!g_winW) return;
        Layout();
        if (!live) return;
        Geo g = PillGeo(); g_offL = l - g.pillL; g_offR = r - g.pillR;
        for (auto& it : g_items) { auto f = old.find(it.key); if (f != old.end()) it.off = f->second.first - it.cx; }
        Layout();
    }
};

// Returns true when the set of items changed (needs relayout).
bool Refresh(bool rebuildPinned) {
    if (g_dragIdx >= 0 && !rebuildPinned) { g_evDirty = true; return false; }   // not while an icon is being dragged: done when it is let go
    if (rebuildPinned) { g_dragging = g_dragOut = false; g_dragIdx = -1; }
    Glide glide;
    bool changed = rebuildPinned;
    std::vector<std::wstring> before;
    for (auto& it : g_items) before.push_back(it.key);
    for (size_t i = g_items.size(); i-- > 0;) if (g_items[i].extra || g_items[i].launcher || g_items[i].quick) g_items.erase(g_items.begin() + i);   // made anew below
    if (rebuildPinned) {
        // keep running state/anims for items that stay, rebuild order from the pinned setting
        std::vector<Item> old = std::move(g_items);
        g_items.clear();
        for (auto& p : PinnedList()) {
            Item it; it.launch = p; it.key = KeyOf(p); it.pinned = true;
            bool dup = false;
            for (auto& x : g_items) if (x.key == it.key) dup = true;
            if (dup) continue;
            it.name = DisplayName(p);
            for (auto& o : old) if (o.key == it.key) { it.launchTick = o.launchTick; break; }
            g_items.push_back(std::move(it));
        }
        for (auto& o : old) {   // unpinned-but-running items survive as running ones
            if (o.pinned || o.trash || FindByKey(o.key)) continue;
            g_items.push_back(std::move(o));
        }
    }

    std::vector<WinInfo> wins;
    g_seen.clear();
    EnumWindows(EnumWin, (LPARAM)&wins);
    for (auto it = g_winCache.begin(); it != g_winCache.end();) it = g_seen.count(it->first) ? std::next(it) : g_winCache.erase(it);
    for (auto& it : g_items) it.wins.clear();

    for (auto& w : wins) {
        std::wstring exeKey = NoVersion(Lower(w.exe)), aumKey = Lower(w.aumid);
        bool uwp = exeKey.size() >= 21 && exeKey.compare(exeKey.size() - 21, 21, L"applicationframehost.exe") == 0;
        Item* it = FindByKey(aumKey);
        if (!it) it = FindByKey(exeKey);
        if (!it && uwp && !aumKey.empty()) it = FindByKey(aumKey);
        if (!it) {
            Item n;
            n.key = (uwp && !aumKey.empty()) ? aumKey : exeKey;
            n.launch = (uwp && !aumKey.empty()) ? L"shell:AppsFolder\\" + w.aumid : w.exe;
            if (n.launch.empty()) continue;
            n.name = DisplayName(n.launch);
            g_items.push_back(std::move(n));
            it = &g_items.back();
            changed = true;
        }
        it->wins.push_back(w.h);
        if (it->pinned) {   // the pinned icon stays on the left; the open app is also listed right of the divider
            std::wstring ck = it->key + L"#run";
            Item* c = FindByKey(ck);
            if (!c) {
                Item n; n.key = ck; n.launch = it->launch; n.name = it->name; n.runCopy = true;
                g_items.push_back(std::move(n));
                c = &g_items.back(); changed = true;
            }
            c->wins.push_back(w.h);
        }
    }

    // drop unpinned items without windows; update running flags
    for (size_t i = g_items.size(); i-- > 0;) {
        Item& it = g_items[i];
        if (it.trash) continue;
        bool nowRunning = !it.wins.empty();
        if (nowRunning != it.running) { it.running = nowRunning; changed = true; if (nowRunning) it.launchTick = 0; }
        if (!it.pinned && !it.running) { g_items.erase(g_items.begin() + i); changed = true; }
    }

    // separate-windows mode: every window beyond the first of an app becomes its own icon right after it
    if (g_cfg.separate) {
        for (size_t i = 0; i < g_items.size(); i++) {
            Item& it = g_items[i];
            if (it.trash || it.pinned || it.wins.size() < 2) { if (!it.trash) std::sort(it.wins.begin(), it.wins.end()); continue; }
            std::sort(it.wins.begin(), it.wins.end());
            std::vector<Item> ex;
            for (size_t j = 1; j < it.wins.size(); j++) {
                Item e; e.extra = true; e.running = true; e.launch = it.launch; e.name = it.name;
                wchar_t k[40]; swprintf(k, 40, L"#%llx", (unsigned long long)(ULONG_PTR)it.wins[j]);
                e.key = it.key + k; e.wins = { it.wins[j] };
                ex.push_back(std::move(e));
            }
            it.wins.resize(1);
            g_items.insert(g_items.begin() + i + 1, ex.begin(), ex.end());
            i += ex.size();
        }
    }

    if (g_cfg.quick) {
        Item q; q.quick = true; q.key = L"#quick"; q.name = L"Snelle instellingen"; q.launch = L"quick";
        g_items.insert(g_items.begin(), q);
    }
    if (g_cfg.launcher) {
        Item l; l.launcher = true; l.key = L"#launcher"; l.name = L"Launchpad"; l.launch = L"launcher";
        g_items.insert(g_items.begin(), l);
    }

    // exactly one trash, always last: apps that start later are appended behind it, so look at every item, not only the last one
    Item trash; bool hadTrash = false;   // keep the existing one (its animation state), drop any copies
    for (size_t i = 0; i < g_items.size();) { if (g_items[i].trash) { if (!hadTrash) trash = g_items[i]; hadTrash = true; g_items.erase(g_items.begin() + i); } else i++; }
    if (g_cfg.showTrash) {
        if (!hadTrash) { trash.trash = true; trash.launch = L"shell:RecycleBinFolder"; trash.name = L"Prullenbak"; trash.key = L"\x1trash"; }
        g_items.push_back(trash);
    }
    if (hadTrash != g_cfg.showTrash) changed = true;
    if (!changed) { if (before.size() != g_items.size()) changed = true; else for (size_t i = 0; i < before.size(); i++) if (before[i] != g_items[i].key) { changed = true; break; } }
    if (BuildTiles()) changed = true;
    return changed;
}

// ---- windows taskbar -------------------------------------------------------------------------------------------------
void ForEachTaskbar(void (*fn)(HWND)) {
    for (HWND h = FindWindowW(L"Shell_TrayWnd", nullptr); h; h = nullptr) fn(h);
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr));) fn(h);
}

void ApplyTaskbar(bool restore) {
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tray) return;
    APPBARDATA abd = { sizeof(abd), tray };
    // The original taskbar state is kept on disk so whlite can put it back even if this process is killed.
    std::wstring stateFile = wh::Root() + L"\\taskbar.restore";
    if (restore) {
        if (g_origTaskbarState >= 0) { abd.lParam = g_origTaskbarState; SHAppBarMessage(ABM_SETSTATE, &abd); }
        ForEachTaskbar([](HWND h) { ShowWindow(h, SW_SHOWNA); });
        g_taskbarHidden = false;
        DeleteFileW(stateFile.c_str());
        return;
    }
    if (g_cfg.taskbar != L"hide") { if (g_taskbarHidden) ApplyTaskbar(true); return; }
    if (g_origTaskbarState < 0) {
        g_origTaskbarState = (int)SHAppBarMessage(ABM_GETSTATE, &abd);
        wchar_t buf[16] = {}; DWORD got = 0;
        HANDLE f = CreateFileW(stateFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {   // a previous run was killed: the file has the true original state
            char c[16] = {}; ReadFile(f, c, 15, &got, nullptr); CloseHandle(f); if (got) g_origTaskbarState = atoi(c);
        } else {
            f = CreateFileW(stateFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) { char c[16]; int n = wsprintfA(c, "%d", g_origTaskbarState); WriteFile(f, c, n, &got, nullptr); CloseHandle(f); }
        }
        (void)buf;
    }
    if (!(g_origTaskbarState & ABS_AUTOHIDE) && !g_taskbarHidden) { abd.lParam = g_origTaskbarState | ABS_AUTOHIDE; SHAppBarMessage(ABM_SETSTATE, &abd); }
    ForEachTaskbar([](HWND h) { if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE); });
    g_taskbarHidden = true;
}

// ---- appbar: keeps maximised windows above the dock ------------------------------------------------------------------
bool g_barRegistered;
void UpdateAppBar() {
    bool want = g_cfg.reserve && !g_cfg.autoHide && !g_fullscreenHidden;
    APPBARDATA abd = { sizeof(abd), g_bar };
    if (!want) { if (g_barRegistered) { SHAppBarMessage(ABM_REMOVE, &abd); g_barRegistered = false; } return; }
    if (!g_barRegistered) { abd.uCallbackMessage = WM_APPBAR; SHAppBarMessage(ABM_NEW, &abd); g_barRegistered = true; }
    Geo g = PillGeo();
    int h = (int)(g_winH - g.pillT + Px(4.f));
    abd.uEdge = ABE_BOTTOM;
    abd.rc = { g_mon.left, g_mon.bottom - h, g_mon.right, g_mon.bottom };
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.top = abd.rc.bottom - h;
    SHAppBarMessage(ABM_SETPOS, &abd);
}

// ---- volume per app -------------------------------------------------------------------------------------------------
// The program files of an icon: of its windows and of what it launches. Audio sessions are matched by file name, because the sound
// of Edge, Discord or Spotify plays in a child process (same program, another process id) and not in the one that owns the window.
std::set<std::wstring> ItemExes(const Item& it) {
    std::set<std::wstring> r;
    auto add = [&](const std::wstring& p) { if (p.empty()) return; size_t s = p.find_last_of(L"\\/"); std::wstring f = Lower(s == std::wstring::npos ? p : p.substr(s + 1)); if (f.size() > 4 && f.compare(f.size() - 4, 4, L".exe") == 0) r.insert(f); };
    for (HWND h : it.wins) { DWORD pid = 0; GetWindowThreadProcessId(h, &pid); add(ExeOfPid(pid)); }
    std::wstring l = it.launch;
    if (l.size() > 4 && Lower(l.substr(l.size() - 4)) == L".lnk") l = ResolveLink(l);
    add(l);
    return r;
}

// Changes the volume of one app (all its sessions) or, with exes empty, of the PC. Returns the new level 0..100, or -1: no sound to change.
int ChangeVolume(const std::set<std::wstring>* exes, float step) {
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; int out = -1;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return -1;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev))) {
        if (!exes) {
            IAudioEndpointVolume* ev = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev))) {
                float v = 0; ev->GetMasterVolumeLevelScalar(&v);
                v = std::clamp(v + step, 0.f, 1.f); ev->SetMasterVolumeLevelScalar(v, nullptr); if (step > 0) ev->SetMute(FALSE, nullptr);   // louder: no longer muted
                out = (int)std::lround(v * 100); ev->Release();
            }
        } else {
            IAudioSessionManager2* mgr = nullptr; IAudioSessionEnumerator* se = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) && SUCCEEDED(mgr->GetSessionEnumerator(&se))) {
                int n = 0; se->GetCount(&n);
                float level = -1.f;
                for (int i = 0; i < n; i++) {
                    IAudioSessionControl* c = nullptr; IAudioSessionControl2* c2 = nullptr; ISimpleAudioVolume* sv = nullptr;
                    if (FAILED(se->GetSession(i, &c))) continue;
                    DWORD pid = 0;
                    if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2)))) { c2->GetProcessId(&pid); c2->Release(); }
                    std::wstring exe = pid ? ExeOfPid(pid) : L"";
                    size_t s = exe.find_last_of(L"\\/");
                    if (pid && exes->count(Lower(s == std::wstring::npos ? exe : exe.substr(s + 1))) && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&sv)))) {
                        float v = 0; sv->GetMasterVolume(&v);
                        if (level < 0) level = std::clamp(v + step, 0.f, 1.f);   // every session of the app gets the same level
                        sv->SetMasterVolume(level, nullptr); if (step > 0) sv->SetMute(FALSE, nullptr);
                        sv->Release();
                    }
                    c->Release();
                }
                if (level >= 0) out = (int)std::lround(level * 100);
            }
            if (se) se->Release();
            if (mgr) mgr->Release();
        }
        dev->Release();
    }
    en->Release();
    return out;
}

// ---- game mode ------------------------------------------------------------------------------------------------------
// While a game or video fills the screen: Windows' efficiency mode (the leaf in Task Manager), low CPU and memory priority, the
// icons and the drawing surface dropped, the working set emptied. Everything comes back when the game leaves the screen.
void GameMode(bool on) {
    if (on == g_sleeping) return;
    g_sleeping = on;
    PROCESS_POWER_THROTTLING_STATE pt = { PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, on ? (ULONG)PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0u };
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof(pt));
    MEMORY_PRIORITY_INFORMATION mp = { on ? (ULONG)MEMORY_PRIORITY_VERY_LOW : (ULONG)MEMORY_PRIORITY_NORMAL };
    SetProcessInformation(GetCurrentProcess(), ProcessMemoryPriority, &mp, sizeof(mp));
    SetPriorityClass(GetCurrentProcess(), on ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
    if (on) {
        g_pacer.Stop();
        DropD2dIcons(); DropWicIcons();
        g_layer.Resize(16, 16); g_winW = g_winH = 0;
        static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
        if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    } else { g_dirty = true; PositionWindow(); }
}

// A window in front that covers its whole screen (borderless games and F11 video too, which Windows does not report as busy).
bool CoversScreen() {
    HWND f = GetForegroundWindow();
    if (!f || f == g_win || !IsWindowVisible(f) || IsIconic(f)) return false;
    wchar_t c[64] = L""; GetClassNameW(f, c, 64);
    for (const wchar_t* s : { L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"XamlExplorerHostIslandWindow", L"MultitaskingViewFrame" }) if (!wcscmp(c, s)) return false;
    if (!wcsncmp(c, L"whlite_", 7)) return false;
    RECT r; MONITORINFO mi = { sizeof(mi) };
    if (!GetWindowRect(f, &r) || !GetMonitorInfoW(MonitorFromWindow(f, MONITOR_DEFAULTTONEAREST), &mi) || !(mi.dwFlags & MONITORINFOF_PRIMARY)) return false;   // the Dock lives on the main screen
    // a maximised app covers the screen too when the taskbar is hidden (Claude, Discord and VS Code draw their own title bar): that is no game
    return !IsZoomed(f) && r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom && !(GetWindowLongW(f, GWL_STYLE) & WS_CAPTION);
}

bool LaunchpadOpen() {
    static HWND h; if (!h || !IsWindow(h)) h = FindWindowW(L"whlite_mac_launchpad", nullptr);
    return h && IsWindowVisible(h);
}

// Gets out of the way of fullscreen apps and games and comes back. Windows' own "busy" answer is not used: with the taskbar hidden it
// says busy as long as a maximised window is open anywhere, also behind a normal one, and the Dock then vanished after closing a window.
void CheckFullscreen() {
    QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
    SHQueryUserNotificationState(&st);
    bool fs = g_cfg.hideFullscreen && (st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE || CoversScreen());
    if (fs == g_fullscreenHidden) return;
    g_fullscreenHidden = fs;
    if (fs) { ShowWindow(g_win, SW_HIDE); if (g_cfg.gameMode) GameMode(true); }
    else { GameMode(false); ShowWindow(g_win, SW_SHOWNA); InfoTick(); if (g_evDirty) SetTimer(g_win, kEventTimer, 60, nullptr); }
    SetTimer(g_win, kSlowTimer, fs ? 1000 : 3000, nullptr);   // back quickly when the game ends
    UpdateAppBar(); Kick();
}

POINT Anchor(float x, float up) { return { (LONG)(g_mon.left + x), (LONG)(g_mon.bottom - g_winH + PillGeo().iconBottom - up) }; }   // screen point just above an icon or tile, for menus
#include "flyout.h"
bool FlyTile(TileKind k) { return FlyOpen() && g_fly.kind == k; }

// Reads the facts on the tiles; runs every 2 s, only while the Dock can be seen.
void InfoTick() {
    if (g_fullscreenHidden || g_hideTarget > 0.5f) { KillTimer(g_win, kInfoTimer); return; }
    SetTimer(g_win, kInfoTimer, FlyOpen() ? 1000 : 2000, nullptr);
    AskWeather(g_win);
    bool changed = ReadInfo();
    if (FlyOpen()) { if (g_fly.kind == T_SYSTEM) g_fly.procs = TopProcs(); g_fly.dirty = true; }
    { Glide glide; if (BuildTiles()) changed = true; }
    if (changed) Kick();
}

// ---- actions ----------------------------------------------------------------------------------------------------------------
void ActivateWindow(HWND h) {
    wh::ToFront(h);
}

Item* FindByKey(const std::wstring& k);
void LaunchItem(const Item& it) {
    if (it.trash) { wh::Open(L"shell:RecycleBinFolder"); return; }
    bool self = it.launch.size() >= 10 && _wcsicmp(it.launch.c_str() + it.launch.size() - 10, L"whlite.exe") == 0;
    if (self) ShellExecuteW(nullptr, L"open", it.launch.c_str(), L"--settings", nullptr, SW_SHOWNORMAL);
    else wh::Open(Versioned(it.launch));   // the app may have been updated since the list was made
    if (Item* q = g_cfg.bounce ? FindByKey(it.key) : nullptr) { q->launchTick = (DWORD)gfx::Ms(); Kick(); }
}

void LauncherToggle() {
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\whlite-launchpad-toggle");
    if (e) { SetEvent(e); CloseHandle(e); return; }
    keybd_event(VK_LWIN, 0, 0, 0); keybd_event(VK_LWIN, 0, KEYEVENTF_KEYUP, 0);   // no Launchpad running: the normal Start menu
}

int PopMenu(POINT at, std::vector<wh::MenuItem> m) {   // the Dock stands still while the menu is open
    g_menuOpen = true; g_hideTarget = 0.f; Kick();
    int c = wh::ShowMenu(g_win, at, std::move(m), wh::MENU_ABOVE_CENTER);
    g_menuOpen = false; Kick();
    return c;
}

void ClickItem(Item it) {   // a copy: the list may be made anew while the panel is open
    if (it.quick) {   // own control panel: Wi-Fi, Bluetooth, volume, brightness
        if (gfx::Ms() - wh::cc::g_closeTick < 500) return;   // this click just closed the panel (click outside): second click = close
        g_menuOpen = true; g_hideTarget = 0.f; Kick();
        wh::ShowControlPanel(Anchor(it.cx, it.w + Px(16.f)));
        g_menuOpen = false; Kick();
        return;
    }
    if (it.launcher) { LauncherToggle(); return; }
    if (it.trash || it.wins.empty()) { LaunchItem(it); return; }
    // cycle: foreground window of this app -> next window; minimise when it is the only active one
    HWND fg = GetForegroundWindow();
    auto pos = std::find(it.wins.begin(), it.wins.end(), fg);
    if (pos == it.wins.end()) { ActivateWindow(it.wins[0]); return; }
    if (it.wins.size() == 1) { ShowWindow(*pos, SW_MINIMIZE); return; }
    ++pos; if (pos == it.wins.end()) pos = it.wins.begin();
    ActivateWindow(*pos);
}

void ClickTile(const Tile& t, float x) {   // folds the tile out; on the cover itself: play or pause
    float cover = std::max(Base(), Px(32.f)) * t.w / Px(TileWidth(t.kind));
    if (t.kind == T_MEDIA && x < t.x + cover) MediaKey(VK_MEDIA_PLAY_PAUSE); else OpenFly(t);
}
void TileMenu(Tile t) {
    enum { M_PREV = 1, M_PLAY, M_NEXT, M_HIDE, M_SETTINGS };
    using MI = wh::MenuItem; std::vector<MI> m;
    if (t.kind == T_MEDIA) {
        m.push_back(MI::Header(TileLabel(t))); m.push_back(MI::Sep());
        m.push_back(MI::Make(M_PREV, L"Vorige", L"\uE892"));
        m.push_back(MI::Make(M_PLAY, g_media.playing ? L"Pauzeren" : L"Afspelen", g_media.playing ? L"\uE769" : L"\uE768"));
        m.push_back(MI::Make(M_NEXT, L"Volgende", L"\uE893")); m.push_back(MI::Sep());
    }
    m.push_back(MI::Make(M_HIDE, L"Niet meer tonen", L"\uED1A")); m.push_back(MI::Make(M_SETTINGS, L"Dock-instellingen\u2026", L"\uE713"));
    int c = PopMenu(Anchor(t.x + t.w / 2.f, Base() + Px(14.f)), std::move(m));
    if (c == M_PREV || c == M_PLAY || c == M_NEXT) MediaKey(c == M_PREV ? VK_MEDIA_PREV_TRACK : c == M_NEXT ? VK_MEDIA_NEXT_TRACK : VK_MEDIA_PLAY_PAUSE);
    else if (c == M_SETTINGS) wh::OpenSettingsWindow();
    else if (c == M_HIDE) {
        if (t.kind == T_WEATHER) wh::S().SetStr(L"Info.WeatherCity", L"");
        else wh::S().SetInt(t.kind == T_MEDIA ? L"Layout.ShowMusic" : t.kind == T_SYSTEM ? L"Info.ShowSystem" : t.kind == T_BATTERY ? L"Info.ShowBattery" : L"Info.ShowClock", 0);
        LoadCfg(); { Glide glide; BuildTiles(); } Kick();
    }
}

// Marks this mod as disabled in mods.cfg and tells the tray to apply it (it then stops us and brings the taskbar back).
void DisableSelf() {
    std::wstring f = wh::Root() + L"\\mods.cfg";
    FILE* in = _wfopen(f.c_str(), L"rb");
    if (!in) return;
    std::string all; char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) all.append(buf, n);
    fclose(in);
    size_t p = all.find("mac-dock\t");
    if (p == std::string::npos) return;
    size_t e = all.find('\n', p); if (e == std::string::npos) e = all.size();
    size_t cr = (e > p && all[e - 1] == '\r') ? e - 1 : e;
    if (cr > p) all[cr - 1] = '1';   // last column: disabled
    FILE* out = _wfopen(f.c_str(), L"wb");
    if (!out) return;
    fwrite(all.data(), 1, all.size(), out); fclose(out);
    if (HWND tray = FindWindowW(L"whlite_tray", nullptr)) PostMessageW(tray, WM_APP + 2, 1, 0);   // ACT_APPLY
}

void ContextMenu(int index) {
    if (index < 0 || index >= (int)g_items.size()) return;
    Item it = g_items[index];   // a copy: the list may be made anew while the menu is open
    std::vector<wh::MenuItem> m;
    enum { CMD_OPEN = 1, CMD_PIN, CMD_CLOSE, CMD_SETTINGS, CMD_EMPTY, CMD_OFFPERM, CMD_QUITALL, CMD_WIN0 = 100 };
    using MI = wh::MenuItem;
    IWICBitmap* appIcon = nullptr;
    { auto w = g_wicIcons.find(it.launch); if (w != g_wicIcons.end()) appIcon = w->second; }
    if (it.trash) {
        m.push_back(MI::Make(CMD_OPEN, L"Openen", L"\uE8A7"));
        m.push_back(MI::Make(CMD_EMPTY, L"Prullenbak legen", L"\uE74D"));
    } else if (it.launcher || it.quick) {
        m.push_back(MI::Make(CMD_OFFPERM, L"Dock uitzetten", L"\uE7E8"));
        m.push_back(MI::Make(CMD_QUITALL, L"whlite afsluiten", L"\uE711", true));
    } else {
        m.push_back(MI::Header(it.name, appIcon));
        m.push_back(MI::Sep());
        for (size_t i = 0; i < it.wins.size() && i < 20; i++) {
            wchar_t t[60] = {}; GetWindowTextW(it.wins[i], t, 60);
            m.push_back(MI::Make(CMD_WIN0 + (int)i, t[0] ? t : L"(venster)", L"").With(appIcon));
        }
        if (!it.wins.empty()) m.push_back(MI::Sep());
        m.push_back(MI::Make(CMD_OPEN, it.wins.empty() ? L"Openen" : L"Nieuw venster", L"\uE8A7"));
        m.push_back(MI::Make(CMD_PIN, (it.pinned || it.runCopy) ? L"Verwijder uit Dock" : L"Houd in Dock", (it.pinned || it.runCopy) ? L"\uE77A" : L"\uE718"));
        if (!it.wins.empty()) m.push_back(MI::Make(CMD_CLOSE, L"Stop", L"\uE711", true));
    }
    m.push_back(MI::Sep());
    m.push_back(MI::Make(CMD_SETTINGS, L"Dock-instellingen\u2026", L"\uE713"));
    int cmd = PopMenu(Anchor(it.cx, it.w + Px(16.f)), std::move(m));   // centred above the icon, not at the mouse pointer
    if (!cmd) return;
    if (cmd >= CMD_WIN0) { size_t w = cmd - CMD_WIN0; if (w < it.wins.size()) ActivateWindow(it.wins[w]); return; }
    switch (cmd) {
        case CMD_OPEN: LaunchItem(it); break;
        case CMD_PIN: { Item* tg = FindByKey(it.runCopy ? it.key.substr(0, it.key.size() - 4) : it.key); if (tg) { tg->pinned = !tg->pinned; SavePinned(); } break; }
        case CMD_CLOSE: for (HWND h : it.wins) PostMessageW(h, WM_CLOSE, 0, 0); break;
        case CMD_SETTINGS: wh::OpenSettingsWindow(); break;
        case CMD_OFFPERM: DisableSelf(); break;
        case CMD_QUITALL: if (HWND tray = FindWindowW(L"whlite_tray", nullptr)) PostMessageW(tray, WM_APP + 2, 5, 0); break;   // ACT_QUIT
        case CMD_EMPTY: SHEmptyRecycleBinW(nullptr, nullptr, 0); { auto wi = g_wicIcons.find(it.launch); if (wi != g_wicIcons.end()) { if (wi->second) wi->second->Release(); g_wicIcons.erase(wi); } } DropD2dIcons(); break;
    }
}

// Dropped programs, shortcuts and folders stay in the Dock, at the place of the mark (as in Lucent).
bool Pinnable(const std::wstring& f) {
    DWORD a = GetFileAttributesW(f.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return true;
    std::wstring e = f.size() > 4 ? Lower(f.substr(f.size() - 4)) : L"";
    return e == L".exe" || e == L".lnk" || e == L".url";
}
void PinAt(const std::vector<std::wstring>& files, size_t at) {
    std::vector<std::wstring> list;
    for (auto& q : g_items) if (q.pinned && !q.trash) list.push_back(q.launch);
    at = std::min(at, list.size());
    for (auto& f : files) {
        for (size_t i = list.size(); i-- > 0;) if (KeyOf(list[i]) == KeyOf(f)) { list.erase(list.begin() + i); if (i < at) at--; }   // already there: it moves
        list.insert(list.begin() + at++, f);
    }
    std::wstring s; for (auto& x : list) { if (!s.empty()) s += L"|"; s += x; }
    wh::S().SetStr(L"Behavior.Pinned", s);
    Refresh(true); Kick();
}

// ---- window ----------------------------------------------------------------------------------------------------------------------
static bool wParamHasLeft(WPARAM w) { return (w & MK_LBUTTON) != 0; }

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_mediaMsg && g_mediaMsg) { if (ReadMedia()) { Glide glide; BuildTiles(); } g_fly.dirty = true; Kick(); return 0; }
    switch (m) {
        case WM_MOUSEMOVE:
            if (!g_tracking) { TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); g_tracking = true; }
            if (g_dragIdx >= 0 && (wParamHasLeft(w))) {
                float x = (float)GET_X_LPARAM(l), y = (float)GET_Y_LPARAM(l);
                if (!g_dragging && std::max(std::fabs(x - g_dragStartX), std::fabs(y - g_dragStartY)) > Px(8.f)) { g_dragging = true; g_items[g_dragIdx].pinned = true; UpdateRegion(); }   // dragging an open app keeps it in the Dock at its new place
                if (g_dragging) {
                    g_dragX = x; g_dragY = y;
                    g_dragOut = y < PillGeo().pillT - Px(36.f);   // pulled off the Dock: letting go removes it
                    // move the dragged icon past a neighbour once the cursor crosses that neighbour's centre
                    for (int guard = 0; guard < 4 && !g_dragOut; guard++) {
                        int d = g_dragIdx, nb = -1;
                        if (d > 0 && !g_items[d - 1].extra && !g_items[d - 1].runCopy && !g_items[d - 1].trash && !g_items[d - 1].launcher && !g_items[d - 1].quick && x < g_items[d - 1].cx) nb = d - 1;
                        else if (d + 1 < (int)g_items.size() && !g_items[d + 1].extra && !g_items[d + 1].runCopy && !g_items[d + 1].trash && !g_items[d + 1].launcher && !g_items[d + 1].quick && x > g_items[d + 1].cx) nb = d + 1;
                        if (nb < 0) break;
                        std::vector<std::pair<std::wstring, float>> before;
                        for (auto& q : g_items) before.push_back({ q.key, q.cx });
                        std::swap(g_items[d], g_items[nb]);
                        g_dragIdx = nb;
                        Layout();
                        for (size_t k = 0; k < g_items.size(); k++) if ((int)k != g_dragIdx) for (auto& bf : before) if (bf.first == g_items[k].key) { g_items[k].off += bf.second - g_items[k].cx; break; }
                        Layout();
                    }
                }
            }
            Kick();
            return 0;
        case WM_MOUSELEAVE: g_tracking = false; Kick(); return 0;
        case WM_LBUTTONDOWN: {
            if (TileHit((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l)) < 0) CloseFly();
            int i = ItemHit((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
            if (i >= 0 && !g_items[i].extra && !g_items[i].runCopy && !g_items[i].trash && !g_items[i].launcher && !g_items[i].quick) { g_dragIdx = i; g_dragStartX = g_dragX = (float)GET_X_LPARAM(l); g_dragStartY = g_dragY = (float)GET_Y_LPARAM(l); g_dragging = false; SetCapture(h); }
            return 0;
        }
        case WM_CAPTURECHANGED: if (g_dragging) { g_dragging = g_dragOut = false; g_dragIdx = -1; SavePinned(); Kick(); } else g_dragIdx = -1; if (g_evDirty) SetTimer(h, kEventTimer, 60, nullptr); return 0;
        case WM_LBUTTONUP: {
            bool wasDrag = g_dragging, out = g_dragOut; int d = g_dragIdx; float x = (float)GET_X_LPARAM(l), y = (float)GET_Y_LPARAM(l);
            g_dragging = g_dragOut = false; g_dragIdx = -1;
            if (GetCapture() == h) ReleaseCapture();
            if (g_evDirty) SetTimer(h, kEventTimer, 60, nullptr);   // windows that opened or closed during the drag
            if (wasDrag) {   // the new order is stored; no click
                if (d >= 0 && d < (int)g_items.size()) { if (out) g_items[d].pinned = false; else { float from = g_dragX; Layout(); g_items[d].off = from - g_items[d].cx; } }
                SavePinned(); if (out) Refresh(true);
                Kick(); return 0;
            }
            int i = ItemHit(x, y), k = i < 0 ? TileHit(x, y) : -1;
            if (i >= 0) ClickItem(g_items[i]); else if (k >= 0) ClickTile(Tile(g_tiles[k]), x);
            return 0;
        }
        case WM_RBUTTONUP: {
            CloseFly();
            float x = (float)GET_X_LPARAM(l), y = (float)GET_Y_LPARAM(l);
            int i = ItemHit(x, y), k = i < 0 ? TileHit(x, y) : -1;
            if (i >= 0) { ContextMenu(i); Refresh(true); Kick(); } else if (k >= 0) TileMenu(g_tiles[k]);
            return 0;
        }
        case WM_DROPFILES: {   // on the trash: into the Recycle Bin; programs, shortcuts and folders: pinned there; other files: opened with the app under them
            HDROP hd = (HDROP)w;
            POINT dp; DragQueryPoint(hd, &dp);
            std::vector<std::wstring> files;
            UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
            for (UINT k = 0; k < n && k < 64; k++) { wchar_t f[MAX_PATH * 2]; if (DragQueryFileW(hd, k, f, MAX_PATH * 2)) files.push_back(f); }
            DragFinish(hd);
            if (files.empty()) return 0;
            int i = ItemAt((float)dp.x);
            Item copy; if (i >= 0) copy = g_items[i];   // a copy: the list may be made anew while a dialog is open
            const Item* it = i >= 0 ? &copy : nullptr;
            bool onApp = it && !it->trash && !it->launcher && !it->quick && std::fabs(dp.x - it->cx) < it->w * 0.28f && (GetFileAttributesW(files[0].c_str()) & FILE_ATTRIBUTE_DIRECTORY);   // a folder right on an app: that app opens it
            if (it && it->trash) {
                std::wstring list; for (auto& f : files) { list += f; list += L'\0'; } list += L'\0';
                SHFILEOPSTRUCTW op = {}; op.hwnd = g_win; op.wFunc = FO_DELETE; op.pFrom = list.c_str(); op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_WANTNUKEWARNING;   // asks first when a file cannot go to the bin (USB stick, network)
                SHFileOperationW(&op);   // into the Recycle Bin: can be restored from there
                { auto wi = g_wicIcons.find(it->launch); if (wi != g_wicIcons.end()) { if (wi->second) wi->second->Release(); g_wicIcons.erase(wi); } } DropD2dIcons();
            } else if (!onApp && std::all_of(files.begin(), files.end(), Pinnable)) { PinAt(files, PinIndex((float)dp.x)); return 0;
            } else if (it && !it->launcher && !it->quick) {
                std::wstring args; for (auto& f : files) { if (!args.empty()) args += L' '; args += L"\"" + f + L"\""; }
                std::wstring target = it->launch;
                if (!it->wins.empty()) { DWORD pid = 0; GetWindowThreadProcessId(it->wins[0], &pid); std::wstring exe = ExeOfPid(pid); if (!exe.empty() && target.rfind(L"shell:", 0) != 0) target = exe; }
                if (Item* q = g_cfg.bounce && it->wins.empty() ? FindByKey(it->key) : nullptr) q->launchTick = (DWORD)gfx::Ms();
                wh::Open(target, SW_SHOWNORMAL, args);
            }
            Kick();
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (!g_cfg.scrollVolume) return 0;
            POINT sp = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; ScreenToClient(h, &sp);
            int i = ItemHit((float)sp.x, (float)sp.y), k = i < 0 ? TileHit((float)sp.x, (float)sp.y) : -1;
            bool pc = (i >= 0 && g_items[i].quick) || (k >= 0 && g_tiles[k].kind == T_MEDIA);
            if (!pc && (i < 0 || g_items[i].trash || g_items[i].launcher)) return 0;
            float step = GET_WHEEL_DELTA_WPARAM(w) / (float)WHEEL_DELTA * 0.04f;   // 4 % a notch; a touchpad sends smaller steps
            std::set<std::wstring> exes;
            if (!pc) exes = ItemExes(g_items[i]);
            g_volIdx = i >= 0 ? i : -2; g_volPct = pc ? ChangeVolume(nullptr, step) : exes.empty() ? -1 : ChangeVolume(&exes, step);
            g_volAt = gfx::Ms(); Kick();
            return 0;
        }
        case WM_MBUTTONUP: {
            int i = ItemHit((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
            if (i >= 0 && !g_items[i].trash && !g_items[i].launcher && !g_items[i].quick) LaunchItem(Item(g_items[i]));
            return 0;
        }
        case wh::WM_BEHIND: Kick(); return 0;
        case WM_TIMER:
            if (w == kFrameTimer) Frame();
            else if (w == kEventTimer) {
                KillTimer(h, kEventTimer);
                if (bool lp = LaunchpadOpen(); lp != g_launchpad) { g_launchpad = lp; if (lp) CloseFly(); Kick(); }
                CheckFullscreen();   // right away when a window closes or another one comes to the front
                if (g_evDirty && !g_fullscreenHidden) { g_evDirty = false; if (Refresh(false)) UpdateAppBar(); Kick(); }
            }
            else if (w == kTaskbarTimer) {
                POINT cp = Pointer();
                bool low = cp.y >= g_mon.bottom - (LONG)Px(200.f) && cp.y <= g_mon.bottom && cp.x >= g_mon.left && cp.x < g_mon.right;
                // Nothing else looks at the pointer while the Dock is away or while something is dragged over it (that sends us no mouse messages).
                if (bool lp = LaunchpadOpen(); lp != g_launchpad) { g_launchpad = lp; if (lp) CloseFly(); Kick(); }
                if (!g_ticking && !g_fullscreenHidden && !g_launchpad && low) {
                    Geo gg = PillGeo(); float x = (float)(cp.x - g_mon.left);
                    bool under = x >= gg.pillL - Px(24.f) && x <= gg.pillR + Px(24.f);
                    if (under && (g_hideTarget > 0.5f ? cp.y >= g_mon.bottom - 3 : (GetAsyncKeyState(VK_LBUTTON) & 0x8000) && cp.y >= g_mon.bottom - g_winH + gg.pillT - Px(20.f))) Kick();
                }
                // explorer shows the auto-hide taskbar again when the cursor touches the screen edge: keep it hidden
                static ULONGLONG tb; if (g_taskbarHidden && !g_fullscreenHidden && gfx::Ms() - tb >= 120) { tb = gfx::Ms(); ForEachTaskbar([](HWND h) { if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE); }); }
                {   // quick only when the pointer is near a Dock that is away: it must come up at once
                    static UINT cur = 150; UINT want = g_fullscreenHidden ? 1000 : g_cfg.autoHide && g_hideTarget > 0.5f ? (low ? 35 : 100) : 300;
                    if (want != cur) { cur = want; SetTimer(g_win, kTaskbarTimer, want, nullptr); }
                }
            }
            else if (w == kInfoTimer) InfoTick();
            else if (w == kSlowTimer) {
                CheckFullscreen(); bool fs = g_fullscreenHidden;
                if (!fs) {
                    ApplyTaskbar(false);
                    static int idleTicks = 0;
                    if (!g_moving && !g_inside && ++idleTicks % 10 == 0) { static auto f = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize"); if (f) f(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }
                    if (g_cfg.music && ReadMedia()) { { Glide glide; BuildTiles(); } Kick(); }
                    static int refreshTicks = 0;
                    if (++refreshTicks % 2 == 0 && Refresh(false)) { UpdateAppBar(); Kick(); }
                    SetWindowPos(g_win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
            return 0;
        case WM_WEATHER: {
            WeatherData* d = (WeatherData*)l; g_weatherBusy = false;
            g_weatherAt = gfx::Ms() + (w ? 30 : 1) * 60000ull;
            if (w && d->city == g_cfg.city) { g_info.hasWeather = true; g_info.temp = d->temp; g_info.feels = d->feels; g_info.hi = d->hi; g_info.lo = d->lo; g_info.code = d->code; g_info.day = d->day; g_info.place = d->city; g_info.wind = d->wind; g_info.humid = d->humid; g_info.rain = d->rain; g_info.nDays = d->nDays; std::copy(d->days, d->days + 6, g_info.days); g_fly.dirty = true; Glide glide; BuildTiles(); }
            else if (d->city != g_cfg.city) g_weatherAt = 0;
            delete d; Kick(); return 0;
        }
        case WM_POWERBROADCAST: if (w == PBT_APMRESUMEAUTOMATIC) { g_weatherAt = 0; PositionWindow(); InfoTick(); Kick(); } return TRUE;
        case WM_DISPLAYCHANGE: case WM_DPICHANGED: case WM_SETTINGCHANGE:
            PositionWindow(); UpdateAppBar(); Kick();
            return 0;
        case WM_APPBAR: return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, m, w, l);
}

// Windows opening, closing, hiding or coming to the front: refresh the icons right away instead of polling.
bool IsTaskbarWnd(HWND h) { wchar_t c[32] = {}; GetClassNameW(h, c, 32); return !wcscmp(c, L"Shell_TrayWnd") || !wcscmp(c, L"Shell_SecondaryTrayWnd"); }

// Explorer shows its auto-hidden taskbar when the cursor touches the screen edge: hide it again the moment it happens, never on a timer
void CALLBACK OnTrayEvent(HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG, DWORD, DWORD) {
    if (g_taskbarHidden && obj == OBJID_WINDOW && h && IsTaskbarWnd(h) && IsWindowVisible(h)) ShowWindow(h, SW_HIDE);
}

void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (ev == EVENT_OBJECT_SHOW && obj == OBJID_WINDOW && g_taskbarHidden && h && IsTaskbarWnd(h)) { ShowWindow(h, SW_HIDE); return; }
    if (obj != OBJID_WINDOW || child != CHILDID_SELF || !h || !g_win) return;
    // A window that closed is often gone before this message arrives: then only our own list still knows it (its icon stayed for seconds).
    if (ev != EVENT_SYSTEM_FOREGROUND && !g_winCache.count(h) && GetAncestor(h, GA_PARENT) != GetDesktopWindow()) return;
    if (ev == EVENT_SYSTEM_FOREGROUND && h != g_fly.h) CloseFly();
    g_evDirty = true;
    SetTimer(g_win, kEventTimer, 150, nullptr);   // debounce bursts
}

bool Init() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!F().Init()) return false;
    LoadCfg();

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kClass; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kClass, L"Dock", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    g_bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"DockBar", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_win) return false;

    g_mediaMsg = RegisterWindowMessageW(L"whlite-media-changed");
    ChangeWindowMessageFilterEx(g_win, g_mediaMsg, MSGFLT_ALLOW, nullptr);
    DragAcceptFiles(g_win, TRUE);   // files from Explorer, which runs without this tool's rights: let its drop messages through
    for (UINT msg : { (UINT)WM_DROPFILES, (UINT)WM_COPYDATA, 0x0049u /* WM_COPYGLOBALDATA */ }) ChangeWindowMessageFilterEx(g_win, msg, MSGFLT_ALLOW, nullptr);
    if (g_cfg.music) ReadMedia();
    if (!g_layer.Create(g_win, 400, 200)) return false;
    PositionWindow();
    ReadInfo();
    Refresh(true);
    UpdateAppBar();
    ApplyTaskbar(false);
    ShowWindow(g_win, SW_SHOWNA);
    SetTimer(g_win, kSlowTimer, 3000, nullptr);   // safety net only: window events already trigger refreshes
    g_hooks[0] = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_hooks[1] = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_hooks[3] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);   // another app in front: its mark, and fullscreen
    if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) {   // slide-in movements of the taskbar (only the taskbar's own thread, so this stays quiet)
        DWORD pid = 0, tid = GetWindowThreadProcessId(tray, &pid);
        g_hooks[2] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnTrayEvent, pid, tid, WINEVENT_OUTOFCONTEXT);
    }
    SetTimer(g_win, kTaskbarTimer, 150, nullptr);
    InfoTick();
    Kick();
    return true;
}

void SettingsChanged() {
    {   // the Launchpad asks to pin an app: add it at the end of the pinned list
        std::wstring req = wh::S().Str(L"Behavior.PinRequest", L"");
        if (!req.empty()) {
            auto list = PinnedList();
            bool dup = false; for (auto& x : list) if (KeyOf(x) == KeyOf(req)) dup = true;
            if (!dup) list.push_back(req);
            std::wstring s; for (auto& x : list) { if (!s.empty()) s += L"|"; s += x; }
            wh::S().SetStr(L"Behavior.Pinned", s);
            wh::S().SetStr(L"Behavior.PinRequest", L"");
        }
    }
    std::wstring town = g_cfg.city;
    LoadCfg();
    if (town != g_cfg.city) { g_info.hasWeather = false; g_weatherAt = 0; }
    DropD2dIcons();
    DropWicIcons();    // icons re-read, in case pinned entries changed
    PositionWindow();
    Refresh(true);
    InfoTick();
    ApplyTaskbar(false);
    UpdateAppBar();
    Kick();
}

void Uninit() {
    DestroyFly(); g_behind.Stop();
    g_pacer.Stop();
    if (g_barRegistered) { APPBARDATA abd = { sizeof(abd), g_bar }; SHAppBarMessage(ABM_REMOVE, &abd); }
    ApplyTaskbar(true);
    for (auto hk : g_hooks) if (hk) UnhookWinEvent(hk);
    if (g_win) DestroyWindow(g_win);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-dock", cb);
}
