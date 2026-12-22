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
  - IconSize: 44
    $name: Icon size
    $description: Size of an icon in pixels (at 100% scaling).
  - Magnify: 150
    $name: Magnification (%)
    $description: How large the icon under the cursor grows. 100 turns magnification off.
  - MagRadius: 120
    $name: Magnification reach (px)
    $description: How many pixels around the cursor icons are affected.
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
- Appearance:
  - Theme: light
    $name: Glass theme
    $options:
      - light: Light glass
      - dark: Dark glass
      - clear: Clear glass
  - GlassOpacity: 100
    $name: Glass opacity (%)
    $description: 0 to 200. Lower is more transparent.
  - CornerRadius: 20
    $name: Corner radius
  - ShowLabels: true
    $name: Show app names on hover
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
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>

// PKEY_AppUserModel_ID: {9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3}, 5
static const PROPERTYKEY kAumidKey = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5 };

using gfx::F;

namespace {

constexpr UINT_PTR kFrameTimer = 1, kSlowTimer = 2, kTaskbarTimer = 3, kEventTimer = 4, kRestoreTimer = 5;
HWINEVENTHOOK g_hooks[3];
bool g_evDirty;
constexpr UINT WM_APPBAR = WM_APP + 5;
constexpr const wchar_t* kClass = L"whlite_mac_dock";

struct Item {
    std::wstring key, launch, name;
    bool pinned = false, running = false, trash = false, extra = false, launcher = false, quick = false;
    bool runCopy = false;       // the entry right of the divider for an app that is also pinned on the left
    std::vector<HWND> wins;
    float scale = 1.f, target = 1.f, vel = 0.f;
    float cx = 0, w = 0;        // layout result (device px, window space)
    float off = 0;              // leftover slide after a re-order, decays to 0
    DWORD launchTick = 0;       // non-zero while bouncing
};

struct WinInfo { HWND h; std::wstring exe, aumid; };

HWND g_win, g_bar;
gfx::Pacer g_pacer;   // one frame per display refresh while something moves
gfx::Surface g_layer;   // GPU swap chain shown through DirectComposition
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
bool g_fullscreenHidden;
bool g_noGenie;   // mac-genie is not running: the Dock animates nothing itself
void GeniePrecap(HWND h, bool pressed);
int g_origTaskbarState = -1;
bool g_taskbarHidden, g_moving, g_dirty, g_ticking;
float g_hideVel;
POINT g_lastCursor;
std::wstring g_hoverName;
int g_menuItem = -1;

// ---- settings snapshot -------------------------------------------------------------------------------------
struct Cfg {
    int iconSize = 44, magnify = 150, magRadius = 110, spacing = 6, cornerRadius = 20, glass = 100;
    bool quick = true, launcher = true, separate = true, hideFullscreen = true, showTrash = true, showLabels = true, showIndicators = true, autoHide = false, reserve = true, bounce = true;
    std::wstring theme = L"light", taskbar = L"hide";
} g_cfg;

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.iconSize = std::clamp(s.Int(L"Layout.IconSize", 44), 24, 128);
    g_cfg.magnify = std::clamp(s.Int(L"Layout.Magnify", 150), 100, 300);
    g_cfg.magRadius = std::clamp(s.Int(L"Layout.MagRadius", 120), 40, 400);
    g_cfg.spacing = std::clamp(s.Int(L"Layout.Spacing", 6), 0, 40);
    g_cfg.showTrash = s.Bool(L"Layout.ShowTrash", true);
    g_cfg.theme = s.Str(L"Appearance.Theme", L"light");
    g_cfg.glass = std::clamp(s.Int(L"Appearance.GlassOpacity", 100), 0, 200);
    g_cfg.cornerRadius = std::clamp(s.Int(L"Appearance.CornerRadius", 20), 0, 60);
    g_cfg.showLabels = s.Bool(L"Appearance.ShowLabels", true);
    g_cfg.showIndicators = s.Bool(L"Appearance.ShowIndicators", true);
    g_cfg.autoHide = s.Bool(L"Behavior.AutoHide", true);
    g_cfg.taskbar = s.Str(L"Behavior.TaskbarMode", L"hide");
    g_cfg.reserve = s.Bool(L"Behavior.ReserveSpace", false);
    g_cfg.separate = s.Bool(L"Behavior.SeparateWindows", true);
    g_cfg.launcher = s.Bool(L"Layout.ShowLauncher", true);
    g_cfg.quick = s.Bool(L"Layout.ShowQuick", true);
    g_cfg.bounce = s.Bool(L"Behavior.BounceOnLaunch", true);
    g_cfg.hideFullscreen = s.Bool(L"Behavior.HideInFullscreen", true);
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

std::wstring KeyOf(const std::wstring& launch) {
    const std::wstring prefix = L"shell:AppsFolder\\";
    if (launch.rfind(prefix, 0) == 0) return Lower(launch.substr(prefix.size()));
    if (launch.size() > 4 && Lower(launch.substr(launch.size() - 4)) == L".lnk") return Lower(ResolveLink(launch));
    return Lower(launch);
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
        g_wicIcons[it.launch] = wic;
    }
    ID2D1Bitmap* bmp = nullptr;
    if (wic) rt->CreateBitmapFromWicBitmap(wic, &bmp);
    g_d2dIcons[it.launch] = bmp;
    return bmp;
}

void DropD2dIcons() { for (auto& [k, v] : g_d2dIcons) if (v) v->Release(); g_d2dIcons.clear(); }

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

// Returns true when the set of items changed (needs relayout).
bool Refresh(bool rebuildPinned) {
    bool changed = rebuildPinned;
    // per-window icons are rebuilt every refresh; remember their animation state and the old order
    struct Anim { float scale, target, vel; };
    std::map<std::wstring, Anim> extraScale;   // these items are rebuilt on every refresh: carry their animation state over
    std::vector<std::wstring> before;
    for (auto& it : g_items) before.push_back(it.key);
    for (size_t i = g_items.size(); i-- > 0;) if (g_items[i].extra || g_items[i].launcher || g_items[i].quick) { extraScale[g_items[i].key] = { g_items[i].scale, g_items[i].target, g_items[i].vel }; g_items.erase(g_items.begin() + i); }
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
            for (auto& o : old) if (o.key == it.key) { it.scale = o.scale; it.target = o.target; it.vel = o.vel; it.cx = o.cx; it.w = o.w; break; }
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
    for (auto& it : g_items) { if (!it.trash) { if (!it.wins.empty()) {} it.wins.clear(); } }

    for (auto& w : wins) {
        std::wstring exeKey = Lower(w.exe), aumKey = Lower(w.aumid);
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
                auto f = extraScale.find(e.key); if (f != extraScale.end()) { e.scale = f->second.scale; e.target = f->second.target; e.vel = f->second.vel; }
                ex.push_back(std::move(e));
            }
            it.wins.resize(1);
            g_items.insert(g_items.begin() + i + 1, ex.begin(), ex.end());
            i += ex.size();
        }
    }

    if (g_cfg.quick) {
        Item q; q.quick = true; q.key = L"#quick"; q.name = L"Snelle instellingen"; q.launch = L"quick";
        auto f = extraScale.find(q.key); if (f != extraScale.end()) { q.scale = f->second.scale; q.target = f->second.target; q.vel = f->second.vel; }
        g_items.insert(g_items.begin(), q);
    }
    if (g_cfg.launcher) {
        Item l; l.launcher = true; l.key = L"#launcher"; l.name = L"Launchpad"; l.launch = L"launcher";
        auto f = extraScale.find(l.key); if (f != extraScale.end()) { l.scale = f->second.scale; l.target = f->second.target; l.vel = f->second.vel; }
        g_items.insert(g_items.begin(), l);
    }

    // trash is always last
    // exactly one trash, always last: apps that start later are appended behind it, so look at every item, not only the last one
    Item trash; bool hadTrash = false;   // keep the existing one (its animation state), drop any copies
    for (size_t i = 0; i < g_items.size();) { if (g_items[i].trash) { if (!hadTrash) trash = g_items[i]; hadTrash = true; g_items.erase(g_items.begin() + i); } else i++; }
    if (g_cfg.showTrash) {
        if (!hadTrash) { trash.trash = true; trash.launch = L"shell:RecycleBinFolder"; trash.name = L"Prullenbak"; trash.key = L"\x1trash"; }
        g_items.push_back(trash);
    }
    if (hadTrash != g_cfg.showTrash) changed = true;
    if (!changed) { if (before.size() != g_items.size()) changed = true; else for (size_t i = 0; i < before.size(); i++) if (before[i] != g_items[i].key) { changed = true; break; } }
    return changed;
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

// Icon size in px, shrunk when there are so many icons that the Dock would not fit on screen.
float Base() {
    float base = Px((float)g_cfg.iconSize), gap = Px((float)g_cfg.spacing);
    float avail = (float)(g_mon.right - g_mon.left) * 0.9f - Px(80.f) - base * (g_cfg.magnify / 100.f - 1.f);
    float need = (float)g_items.size() * (base + gap);
    return need > avail && need > 0 ? std::max(Px(18.f), base * avail / need) : base;
}

int AppCount() { int n = 0; for (auto& i : g_items) if (!i.trash) n++; return n; }

void PositionWindow() {
    MONITORINFO mi = { sizeof(mi) };
    POINT pt = { 0, 0 };
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_mon = mi.rcMonitor;
    UINT dpi = GetDpiForWindow(g_win);
    g_dpi = dpi / 96.f;

    float base = Base(), gap = Px((float)g_cfg.spacing);
    float mag = g_cfg.magnify / 100.f;
    int n = (int)g_items.size();
    int w = (int)(n * (base + gap) + base * (mag - 1.f) * 3.f + Px(120.f));
    w = std::min<int>(w, (g_mon.right - g_mon.left));
    w = std::max<int>(w, (int)Px(300.f));
    int h = (int)(base * mag + Px(110.f));
    if (w != g_winW || h != g_winH) {
        g_winW = w; g_winH = h;
        DropD2dIcons();
        g_layer.Resize(w, h);
    }
}

bool g_dragging = false, g_layoutMoving = false;
int g_dragIdx = -1;
float g_dragX = 0, g_dragStartX = 0;

void Layout() {
    static ULONGLONG lastT = 0;
    ULONGLONG nowT = gfx::Ms();
    float ldt = lastT ? std::min(0.05f, (nowT - lastT) / 1000.f) : 0.f; lastT = nowT;
    g_layoutMoving = false;
    float base = Base(), gap = Px((float)g_cfg.spacing);
    float total = 0;
    for (auto& it : g_items) { it.w = base * it.scale; total += it.w + gap; }
    total -= gap;
    float extra = Px(14.f);   // room for each divider
    total += extra * DividerCount();
    float x = (g_winW - total) / 2.f;
    for (size_t i = 0; i < g_items.size(); i++) {
        auto& it = g_items[i];
        if (DividerBefore(i)) x += extra;
        it.cx = x + it.w / 2.f;
        x += it.w + gap;
    }
    for (size_t i = 0; i < g_items.size(); i++) {
        auto& it = g_items[i];
        if (it.off != 0.f) { it.off *= std::exp(-ldt * 16.f); if (std::fabs(it.off) < 0.4f) it.off = 0.f; else g_layoutMoving = true; }
        it.cx += it.off;
        if (g_dragging && (int)i == g_dragIdx) { it.cx = g_dragX; g_layoutMoving = true; }
    }
}

struct Geo { float pillL, pillR, pillT, pillB, iconBottom; };
Geo PillGeo() {
    float base = Base();
    float padX = Px(14.f), padT = Px(10.f), padB = Px(14.f);
    Geo g;
    float l = 1e9f, r = -1e9f;
    for (auto& it : g_items) { l = std::min(l, it.cx - it.w / 2.f); r = std::max(r, it.cx + it.w / 2.f); }
    if (g_items.empty()) { l = r = g_winW / 2.f; }
    g.pillL = l - padX; g.pillR = r + padX;
    g.pillB = g_winH - Px(10.f);
    g.pillT = g.pillB - (base + padT + padB);
    g.iconBottom = g.pillB - padB;
    return g;
}

int ItemAt(float x) {
    for (size_t i = 0; i < g_items.size(); i++) if (x >= g_items[i].cx - g_items[i].w / 2.f - Px(3.f) && x <= g_items[i].cx + g_items[i].w / 2.f + Px(3.f)) return (int)i;
    return -1;
}

void UpdateRegion();
void ActivateWindow(HWND h);
void PublishRects();

// Launchpad icon: rounded tile with a 3x3 grid of coloured dots (drawn, so there is nothing to load)
void DrawLauncherIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r) {
    float s = r.right - r.left;
    ID2D1SolidColorBrush* b = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.93f, 0.94f, 0.97f, 1.f), &b);
    rt->FillRoundedRectangle({ r, s * 0.23f, s * 0.23f }, b);
    static const D2D1_COLOR_F cols[9] = { { 0.96f, 0.36f, 0.36f, 1 }, { 1.f, 0.7f, 0.2f, 1 }, { 0.98f, 0.85f, 0.25f, 1 }, { 0.3f, 0.78f, 0.4f, 1 }, { 0.25f, 0.7f, 0.95f, 1 }, { 0.4f, 0.45f, 0.95f, 1 }, { 0.7f, 0.4f, 0.9f, 1 }, { 0.95f, 0.4f, 0.65f, 1 }, { 0.55f, 0.58f, 0.65f, 1 } };
    float cell = s * 0.22f, gap = s * 0.07f, x0 = r.left + (s - (3 * cell + 2 * gap)) / 2.f, y0 = r.top + (s - (3 * cell + 2 * gap)) / 2.f;
    for (int i = 0; i < 9; i++) {
        b->SetColor(cols[i]);
        float x = x0 + (i % 3) * (cell + gap), y = y0 + (i / 3) * (cell + gap);
        rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + cell, y + cell), cell * 0.28f, cell * 0.28f }, b);
    }
    b->Release();
}

// Quick-settings icon: dark tile with two toggles
void DrawQuickIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r) {
    float s = r.right - r.left;
    ID2D1SolidColorBrush* b = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.17f, 0.18f, 0.22f, 1.f), &b);
    rt->FillRoundedRectangle({ r, s * 0.23f, s * 0.23f }, b);
    float w = s * 0.62f, h = s * 0.22f, x = r.left + (s - w) / 2.f;
    for (int i = 0; i < 2; i++) {
        float y = r.top + s * (i ? 0.58f : 0.2f);
        b->SetColor(i ? D2D1::ColorF(0.45f, 0.47f, 0.52f, 1.f) : D2D1::ColorF(0.25f, 0.62f, 1.f, 1.f));
        rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + w, y + h), h / 2, h / 2 }, b);
        b->SetColor(D2D1::ColorF(1, 1, 1, 1));
        float kx = i ? x + h / 2 : x + w - h / 2;
        rt->FillEllipse({ { kx, y + h / 2 }, h * 0.38f, h * 0.38f }, b);
    }
    b->Release();
}

// ---- drawing --------------------------------------------------------------------------------------------------
void Render() {
    if (!g_layer.W()) return;
    Layout();
    Geo g = PillGeo();
    auto* rt = g_layer.Begin();

    float slide = g_hide * (g_winH - g.pillT + Px(4.f));
    rt->SetTransform(D2D1::Matrix3x2F::Translation(0, slide));

    bool dark = g_cfg.theme == L"dark", clear = g_cfg.theme == L"clear";
    float k = g_cfg.glass / 100.f;
    auto alpha = [&](float a) { return std::min(1.f, a * k); };
    D2D1_COLOR_F fillTop = dark ? D2D1::ColorF(0.10f, 0.10f, 0.12f, alpha(0.52f)) : clear ? D2D1::ColorF(1, 1, 1, alpha(0.10f)) : D2D1::ColorF(1, 1, 1, alpha(0.30f));
    D2D1_COLOR_F fillBot = dark ? D2D1::ColorF(0.04f, 0.04f, 0.06f, alpha(0.60f)) : clear ? D2D1::ColorF(1, 1, 1, alpha(0.04f)) : D2D1::ColorF(0.92f, 0.94f, 1.f, alpha(0.18f));
    D2D1_COLOR_F border = dark ? D2D1::ColorF(1, 1, 1, alpha(0.22f)) : D2D1::ColorF(1, 1, 1, alpha(clear ? 0.55f : 0.60f));

    float rad = Px((float)g_cfg.cornerRadius);
    D2D1_ROUNDED_RECT pill = { D2D1::RectF(g.pillL, g.pillT, g.pillR, g.pillB), rad, rad };

    // soft shadow: a few stacked translucent rounded rects
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.05f), &br);
    for (int i = 2; i >= 1; i--) {
        float e = Px((float)i * 5.f);
        D2D1_ROUNDED_RECT s = { D2D1::RectF(g.pillL - e, g.pillT - e * 0.3f + Px(4.f), g.pillR + e, g.pillB + e * 0.6f + Px(2.f)), rad + e, rad + e };
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.05f * (3 - i) / 2.f * (dark ? 1.6f : 1.f) + 0.03f));
        rt->FillRoundedRectangle(s, br);
    }

    // glass body
    ID2D1GradientStopCollection* stops = nullptr;
    D2D1_GRADIENT_STOP gs[2] = { { 0.f, fillTop }, { 1.f, fillBot } };
    rt->CreateGradientStopCollection(gs, 2, &stops);
    ID2D1LinearGradientBrush* grad = nullptr;
    if (stops) rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, g.pillT }, { 0, g.pillB }), stops, &grad);
    if (grad) rt->FillRoundedRectangle(pill, grad);
    br->SetColor(border);
    rt->DrawRoundedRectangle(pill, br, Px(1.f));
    // inner top highlight
    D2D1_ROUNDED_RECT inner = { D2D1::RectF(g.pillL + Px(1.f), g.pillT + Px(1.f), g.pillR - Px(1.f), g.pillB - Px(1.f)), rad - Px(1.f), rad - Px(1.f) };
    br->SetColor(D2D1::ColorF(1, 1, 1, alpha(dark ? 0.06f : 0.18f)));
    rt->DrawRoundedRectangle(inner, br, Px(1.f));

    // dividers: pinned | running | trash
    for (size_t i = 1; i < g_items.size(); i++) if (DividerBefore(i)) {
        float dx = g_items[i].cx - g_items[i].w / 2.f - Px(7.f) - Px(4.f) * 0;
        br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.25f) : D2D1::ColorF(0, 0, 0, 0.18f));
        rt->DrawLine({ dx, g.pillT + Px(12.f) }, { dx, g.pillB - Px(12.f) }, br, Px(1.f));
    }

    // icons
    int hover = -1;
    float bestS = 1.02f;
    for (size_t i = 0; i < g_items.size(); i++) if (g_items[i].scale > bestS) { bestS = g_items[i].scale; hover = (int)i; }
    DWORD now = (DWORD)gfx::Ms();
    for (size_t i = 0; i < g_items.size(); i++) {
        Item& it = g_items[i];
        float bounceY = 0;
        if (it.launchTick) {
            float t = (now - it.launchTick) / 1000.f;
            if (t > 4.f) it.launchTick = 0;
            else bounceY = std::fabs(std::sin(t * 3.14159f * 1.6f)) * Px(18.f) * std::max(0.25f, 1.f - t / 4.f);
        }
        float s = it.w;
        D2D1_RECT_F r = D2D1::RectF(it.cx - s / 2.f, g.iconBottom - s - bounceY, it.cx + s / 2.f, g.iconBottom - bounceY);
        if (it.launcher) DrawLauncherIcon(rt, r);
        else if (it.quick) DrawQuickIcon(rt, r);
        else if (ID2D1Bitmap* bmp = IconFor(rt, it)) rt->DrawBitmap(bmp, r, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        else { br->SetColor(D2D1::ColorF(0.5f, 0.5f, 0.5f, 0.5f)); rt->FillRoundedRectangle({ r, s * 0.22f, s * 0.22f }, br); }

        if (g_cfg.showIndicators && it.running && !it.pinned) {   // pinned icons carry no dot: the copy right of the divider shows what is open
            br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.85f) : D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.75f));
            rt->FillEllipse({ { it.cx, g.pillB - Px(7.f) }, Px(2.2f), Px(2.2f) }, br);
        }
    }

    // label
    if (g_cfg.showLabels && hover >= 0 && g_inside) {
        Item& it = g_items[hover];
        std::wstring text = it.name;
        if (g_cfg.separate && !it.wins.empty()) { wchar_t tt[120] = {}; GetWindowTextW(it.wins[0], tt, 120); if (tt[0]) text = tt; }
        if (!g_label) g_label = gfx::Font(L"Segoe UI Variable Text", Px(13.f), DWRITE_FONT_WEIGHT_MEDIUM);
        IDWriteTextLayout* tl = nullptr;
        if (g_label && SUCCEEDED(F().dw->CreateTextLayout(text.c_str(), (UINT32)text.size(), g_label, 600.f * g_dpi, Px(24.f), &tl))) {
            DWRITE_TEXT_METRICS m; tl->GetMetrics(&m);
            float w = m.width + Px(22.f), h = Px(26.f);
            float top = g.iconBottom - it.w - Px(10.f) - h - Px(6.f);
            float left = std::clamp(it.cx - w / 2.f, Px(4.f), (float)g_winW - w - Px(4.f));
            D2D1_ROUNDED_RECT lb = { D2D1::RectF(left, top, left + w, top + h), Px(8.f), Px(8.f) };
            br->SetColor(dark ? D2D1::ColorF(0.18f, 0.18f, 0.2f, 0.92f) : D2D1::ColorF(0.96f, 0.96f, 0.98f, 0.92f));
            rt->FillRoundedRectangle(lb, br);
            br->SetColor(D2D1::ColorF(dark ? 1.f : 0.f, dark ? 1.f : 0.f, dark ? 1.f : 0.f, 0.12f));
            rt->DrawRoundedRectangle(lb, br, Px(1.f));
            br->SetColor(dark ? D2D1::ColorF(1, 1, 1, 0.95f) : D2D1::ColorF(0.1f, 0.1f, 0.12f, 1.f));
            rt->DrawTextLayout({ left + Px(11.f), top + (h - m.height) / 2.f }, tl, br);
            tl->Release();
        }
    }

    if (grad) grad->Release();
    if (stops) stops->Release();
    br->Release();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_layer.End();
    UpdateRegion();
    int x = g_mon.left + (g_mon.right - g_mon.left - g_winW) / 2;
    int y = g_mon.bottom - g_winH;
    static int lx = -99999, ly, lw, lh;
    if (x != lx || y != ly || g_winW != lw || g_winH != lh) { lx = x; ly = y; lw = g_winW; lh = g_winH; SetWindowPos(g_win, nullptr, x, y, g_winW, g_winH, SWP_NOZORDER | SWP_NOACTIVATE); }
}

// Mouse input only reaches the pill (plus the part of magnified icons and the label that stick out above it), and
// nothing at all while the dock is slid away. HTTRANSPARENT would not let clicks through to other processes' windows.
void UpdateRegion() {
    Geo g = PillGeo();
    bool active = g_inside || g_moving;
    float over = active ? Base() * (g_cfg.magnify / 100.f - 1.f) : 0.f;   // full magnified reach while active, so nothing gets clipped mid-animation
    float extra = active ? Px(60.f) : Px(8.f);   // label while hovering
    float slide = g_hide * (g_winH - g.pillT + Px(4.f));
    static RECT last = { -1, -1, -1, -1 };
    RECT r = { 0, 0, 0, 0 };
    if (g_hide < 0.98f) r = { (LONG)std::max(0.f, g.pillL - Px(40.f)), (LONG)std::max(0.f, g.pillT - over - extra + slide), (LONG)std::min((float)g_winW, g.pillR + Px(40.f)), (LONG)std::min((float)g_winH, g.pillB + Px(12.f) + slide) };
    if (!memcmp(&r, &last, sizeof(r))) return;
    last = r;
    HRGN rg = CreateRectRgn(r.left, r.top, std::max(r.left, r.right), std::max(r.top, r.bottom));
    SetWindowRgn(g_win, rg, FALSE);
}

// ---- animation ----------------------------------------------------------------------------------------------------
// Critically damped spring: smooth, no overshoot, and it keeps its velocity when the target jumps (fast mouse moves).
static void Spring(float& x, float& v, float target, float omega, float dt) {
    // exact solution of the critically damped spring over dt: the same motion at 30, 60 or 144 frames a second
    float d = x - target, c = v + omega * d, e = std::exp(-omega * dt);
    x = target + (d + c * dt) * e;
    v = (v - omega * c * dt) * e;
    if (std::fabs(x - target) < 0.0015f && std::fabs(v) < 0.02f) { x = target; v = 0.f; }
}

bool Animate(float dt) {
    bool moving = false;
    float base = Base();
    float mag = g_cfg.magnify / 100.f, radius = Px((float)g_cfg.magRadius);
    // distances use the un-magnified layout so the target does not feed back into itself
    Geo g = PillGeo();
    float gap = Px((float)g_cfg.spacing);
    float total = 0; for (size_t i = 0; i < g_items.size(); i++) total += base + gap; total -= gap;
    total += Px(14.f) * DividerCount();
    float x = (g_winW - total) / 2.f;
    bool active = g_inside && g_hide < 0.5f;
    for (size_t i = 0; i < g_items.size(); i++) {
        auto& it = g_items[i];
        if (DividerBefore(i)) x += Px(14.f);
        float cx = x + base / 2.f; x += base + gap;
        float t = 1.f;
        if (g_menuOpen) t = it.target;   // menu open: freeze the icons, the cursor over the menu must not make them wave
        else if (active && mag > 1.001f) { float d = (g_cursor.x - cx) / radius; t = 1.f + (mag - 1.f) * std::exp(-d * d * 2.2f); }
        it.target = t;
        float before = it.scale;
        Spring(it.scale, it.vel, it.target, 30.f, dt);
        if (it.scale != before || it.vel != 0.f) moving = true;
        if (it.launchTick) moving = true;
    }
    float hb = g_hide;
    Spring(g_hide, g_hideVel, g_hideTarget, 13.f, dt);
    g_hide = std::clamp(g_hide, 0.f, 1.f);
    if (g_hide != hb || g_hideVel != 0.f) moving = true;
    if (g_layoutMoving || g_dragging) moving = true;
    g_moving = moving; return moving || active;
}

void Frame() {
    g_pacer.Ack();
    ULONGLONG now = gfx::Ms();
    float dt = g_lastFrame ? std::min(0.05f, (now - g_lastFrame) / 1000.f) : 0.016f;
    g_lastFrame = now;
    POINT p; GetCursorPos(&p);
    g_cursor = { p.x - (g_mon.left + (g_mon.right - g_mon.left - g_winW) / 2), p.y - (g_mon.bottom - g_winH) };
    Geo geo = PillGeo();
    // hover test is purely geometric (no WindowFromPoint): enter on the pill, leave only well outside it, so quick moves do not flicker
    float overhang = Px((float)g_cfg.iconSize) * (g_cfg.magnify / 100.f - 1.f);
    float padX = g_inside ? Px(60.f) : Px(8.f), padTop = g_inside ? overhang + Px(40.f) : Px(6.f);
    bool over = g_menuOpen ? g_inside : !g_fullscreenHidden && g_hide < 0.9f && g_cursor.x >= geo.pillL - padX && g_cursor.x <= geo.pillR + padX && g_cursor.y >= geo.pillT - padTop && g_cursor.y <= g_winH + Px(4.f);
    bool wasInside = g_inside;
    g_inside = over;
    if (g_inside != wasInside) g_dirty = true;
    if (!g_noGenie) {   // the pointer arrives on another icon: its window's picture is taken ahead (mac-genie waits 90 ms, so sliding across the Dock costs nothing)
        static int lastHover = -1;
        int hi = g_inside && !g_menuOpen ? ItemAt((float)g_cursor.x) : -1;
        if (hi != lastHover) { lastHover = hi; if (hi >= 0 && hi < (int)g_items.size() && !g_items[hi].wins.empty()) GeniePrecap(g_items[hi].wins[0], false); }
    }
    {   // hold a dragged file over an icon for a moment: that app comes forward so you can drop it there
        static bool downAtEntry; static int dwellIdx = -1; static ULONGLONG dwellStart; static bool fired;
        bool btn = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (g_inside && !wasInside) downAtEntry = btn;
        if (g_inside && btn && downAtEntry) {
            int i = ItemAt((float)g_cursor.x);
            if (i != dwellIdx) { dwellIdx = i; dwellStart = now; fired = false; }
            else if (!fired && i >= 0 && now - dwellStart >= 700 && !g_items[i].trash && !g_items[i].launcher && !g_items[i].quick && !g_items[i].wins.empty()) { fired = true; ActivateWindow(g_items[i].wins[0]); }
        } else { dwellIdx = -1; if (!g_inside) downAtEntry = false; }
    }

    if (g_cfg.autoHide) {
        bool atEdge = p.y >= g_mon.bottom - 2 && p.x >= g_mon.left + (g_mon.right - g_mon.left - g_winW) / 2 && p.x <= g_mon.left + (g_mon.right + g_winW) / 2;
        g_hideTarget = (g_inside || atEdge || g_menuOpen) ? 0.f : 1.f;
    } else g_hideTarget = 0.f;

    bool keep = Animate(dt);
    // redraw only when something moved: icons animating, or the cursor moved over the dock
    bool cursorMoved = p.x != g_lastCursor.x || p.y != g_lastCursor.y;
    g_lastCursor = p;
    if (g_moving || cursorMoved || g_dirty) {
        g_dirty = false;
        LARGE_INTEGER q0, q1, fq; QueryPerformanceCounter(&q0);
        Render();
        QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&fq);
        static double sum = 0; static int cnt = 0;   // optional timing log: set WHLITE_PERF=1 in the environment
        sum += (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / fq.QuadPart; cnt++;
        if (cnt == 100 && GetEnvironmentVariableW(L"WHLITE_PERF", nullptr, 0)) {
            wchar_t tp[MAX_PATH], line[100]; GetTempPathW(MAX_PATH, tp); lstrcatW(tp, L"whlite-perf.log");
            int n = wsprintfW(line, L"dock render avg %d us over 100 frames", (int)(sum * 10.0));
            HANDLE f = CreateFileW(tp, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, line, n * 2, &w, nullptr); CloseHandle(f); }
        }
        if (cnt >= 100) { sum = 0; cnt = 0; }
    }
    if (!keep && !g_inside) { g_pacer.Stop(); KillTimer(g_win, kFrameTimer); g_ticking = false; timeEndPeriod(1); g_lastFrame = 0; UpdateRegion(); PublishRects(); }
    else if (g_moving) { if (g_pacer.Start(g_win, kFrameTimer)) KillTimer(g_win, kFrameTimer); }
    else { g_pacer.Stop(); SetTimer(g_win, kFrameTimer, 40, nullptr); }   // hovering but still: cheap polling
}

void Kick() { g_dirty = true; if (!g_ticking) { g_ticking = true; timeBeginPeriod(1); } if (g_pacer.Start(g_win, kFrameTimer)) KillTimer(g_win, kFrameTimer); }   // 1 ms timer resolution only while animating, so frames come at an even 16 ms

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

// ---- window animations (mac-genie) -------------------------------------------------------------------------------------------------
// Where every window's icon sits on screen, for the genie that flows a minimising window into it.
struct GenieEntry { unsigned long long hwnd; int cx, top, w; };
struct GenieTable { unsigned magic, count; GenieEntry e[64]; };
void PublishRects() {
    static HANDLE fm = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(GenieTable), L"Local\\whlite-genie-rects");
    static GenieTable* tb = fm ? (GenieTable*)MapViewOfFile(fm, FILE_MAP_WRITE, 0, 0, sizeof(GenieTable)) : nullptr;
    if (!tb) return;
    Geo g = PillGeo();
    int left = g_mon.left + (g_mon.right - g_mon.left - g_winW) / 2, top = g_mon.bottom - g_winH;
    unsigned n = 0;
    for (auto& it : g_items) for (HWND w : it.wins) {
        if (n >= 64) break;
        tb->e[n++] = { (unsigned long long)(ULONG_PTR)w, (int)(left + it.cx), (int)(top + g.iconBottom - it.w), (int)it.w };
    }
    tb->count = n; tb->magic = 0x474E4931u;
}

HWND g_restoreWnd;
// A minimised window is restored only after the genie has played: asks mac-genie, which answers with the milliseconds the animation takes.
DWORD GenieRestore(HWND h) {
    HWND m = FindWindowExW(HWND_MESSAGE, nullptr, L"whlite_genie_msg", nullptr);
    if (!m) return 0;
    DWORD_PTR r = 0;
    if (!SendMessageTimeoutW(m, WM_APP + 10, (WPARAM)h, 0, SMTO_ABORTIFHUNG, 400, &r)) return 0;
    return (DWORD)r;
}

// Before the Dock minimises a window itself: mac-genie takes the picture of it first.
void GeniePrepare(HWND h) {
    HWND m = FindWindowExW(HWND_MESSAGE, nullptr, L"whlite_genie_msg", nullptr);
    DWORD_PTR r = 0;
    if (m) SendMessageTimeoutW(m, WM_APP + 11, (WPARAM)h, 0, SMTO_ABORTIFHUNG, 400, &r);
}

// The pointer rests on (or presses) the icon of window h: mac-genie takes its picture now, so the animation needs no wait when the click comes.
void GeniePrecap(HWND h, bool pressed) {
    static HWND m = nullptr;
    if (!m || !IsWindow(m)) m = FindWindowExW(HWND_MESSAGE, nullptr, L"whlite_genie_msg", nullptr);
    if (m) PostMessageW(m, WM_APP + 13, (WPARAM)h, pressed ? 1 : 0);
}

// Before the Dock brings an open window forward: mac-genie lets a window that was hidden behind others come out of its icon.
void GenieFront(HWND h) {
    HWND m = FindWindowExW(HWND_MESSAGE, nullptr, L"whlite_genie_msg", nullptr);
    DWORD_PTR r = 0;
    if (m) SendMessageTimeoutW(m, WM_APP + 12, (WPARAM)h, 0, SMTO_ABORTIFHUNG, 600, &r);
}

// ---- actions ----------------------------------------------------------------------------------------------------------------
void ActivateWindow(HWND h) {
    if (IsIconic(h)) {
        if (!g_noGenie) { DWORD ms = GenieRestore(h); if (ms) { g_restoreWnd = h; SetTimer(g_win, kRestoreTimer, ms, nullptr); return; } }
        ShowWindow(h, SW_RESTORE);
    } else if (!g_noGenie && h != GetForegroundWindow()) GenieFront(h);
    if (SetForegroundWindow(h) && GetForegroundWindow() == h) return;
    // refused: borrow the input queue of the current foreground thread for a moment
    DWORD me = GetCurrentThreadId(), fg = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    if (fg && fg != me) AttachThreadInput(me, fg, TRUE);
    BringWindowToTop(h); SetForegroundWindow(h);
    if (fg && fg != me) AttachThreadInput(me, fg, FALSE);
}

void LaunchItem(Item& it) {
    if (it.trash) { wh::Open(L"shell:RecycleBinFolder"); return; }
    bool self = it.launch.size() >= 10 && _wcsicmp(it.launch.c_str() + it.launch.size() - 10, L"whlite.exe") == 0;
    if (self) ShellExecuteW(nullptr, L"open", it.launch.c_str(), L"--settings", nullptr, SW_SHOWNORMAL);
    else wh::Open(it.launch);
    if (g_cfg.bounce) { it.launchTick = (DWORD)gfx::Ms(); Kick(); }
}

void LauncherToggle() {
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\whlite-launchpad-toggle");
    if (e) { SetEvent(e); CloseHandle(e); return; }
    keybd_event(VK_LWIN, 0, 0, 0); keybd_event(VK_LWIN, 0, KEYEVENTF_KEYUP, 0);   // no Launchpad running: the normal Start menu
}

void ClickItem(Item& it) {
    if (it.quick) {   // own control panel: Wi-Fi, Bluetooth, volume, brightness
        RECT wr; GetWindowRect(g_win, &wr);
        Geo gg = PillGeo();
        POINT anchor = { (LONG)(wr.left + it.cx), (LONG)(wr.top + gg.iconBottom - it.w - Px(16.f)) };
        if (gfx::Ms() - wh::cc::g_closeTick < 500) return;   // this click just closed the panel (click outside): second click = close
        g_menuOpen = true; g_hideTarget = 0.f;
        wh::ShowControlPanel(anchor);
        g_menuOpen = false;
        return;
    }
    if (it.launcher) { LauncherToggle(); return; }
    if (it.trash) { LaunchItem(it); return; }
    if (it.wins.empty()) { LaunchItem(it); return; }
    // cycle: foreground window of this app -> next window; minimise when it is the only active one
    HWND fg = GetForegroundWindow();
    auto pos = std::find(it.wins.begin(), it.wins.end(), fg);
    if (pos == it.wins.end()) { ActivateWindow(it.wins[0]); return; }
    if (it.wins.size() == 1) { GeniePrepare(*pos); ShowWindow(*pos, SW_MINIMIZE); return; }
    ++pos; if (pos == it.wins.end()) pos = it.wins.begin();
    ActivateWindow(*pos);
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

void ContextMenu(int index, POINT screenPt) {
    if (index < 0) return;
    // let the magnify animation finish first (e.g. right-click on another icon while a menu was open): the menu must sit on the settled icon
    Kick();
    for (ULONGLONG t0 = gfx::Ms(); g_moving && gfx::Ms() - t0 < 260;) {
        MSG ms;
        while (PeekMessageW(&ms, nullptr, 0, 0, PM_REMOVE)) { if (ms.message == WM_QUIT) { PostQuitMessage((int)ms.wParam); return; } TranslateMessage(&ms); DispatchMessageW(&ms); }
        Sleep(8);
    }
    { int j = ItemAt((float)g_cursor.x); if (j >= 0) index = j; }
    if (index >= (int)g_items.size()) return;
    Item& it = g_items[index];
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
    // anchor: centred above the icon (above its magnified top), not at the mouse pointer
    RECT wr; GetWindowRect(g_win, &wr);
    Geo gg = PillGeo();
    POINT anchor = { (LONG)(wr.left + g_items[index].cx), (LONG)(wr.top + gg.iconBottom - g_items[index].w - Px(16.f)) };
    anchor.y = std::min<LONG>(anchor.y, screenPt.y - (LONG)Px(14.f));
    g_menuOpen = true; g_hideTarget = 0.f;
    int cmd = wh::ShowMenu(g_win, anchor, std::move(m), wh::MENU_ABOVE_CENTER);
    g_menuOpen = false;
    if (!cmd) return;
    if (cmd >= CMD_WIN0) { size_t w = cmd - CMD_WIN0; if (w < it.wins.size()) ActivateWindow(it.wins[w]); return; }
    switch (cmd) {
        case CMD_OPEN: LaunchItem(it); break;
        case CMD_PIN: { Item* tg = &it; if (it.runCopy) tg = FindByKey(it.key.substr(0, it.key.size() - 4)); if (tg) { tg->pinned = !tg->pinned; SavePinned(); } break; }   // settings change triggers the rebuild
        case CMD_CLOSE: for (HWND h : it.wins) PostMessageW(h, WM_CLOSE, 0, 0); break;
        case CMD_SETTINGS: wh::OpenSettingsWindow(); break;
        case CMD_OFFPERM: DisableSelf(); break;
        case CMD_QUITALL: if (HWND tray = FindWindowW(L"whlite_tray", nullptr)) PostMessageW(tray, WM_APP + 2, 5, 0); break;   // ACT_QUIT
        case CMD_EMPTY: SHEmptyRecycleBinW(nullptr, nullptr, 0); g_wicIcons.erase(it.launch); DropD2dIcons(); break;
    }
}

// ---- window ----------------------------------------------------------------------------------------------------------------------
static bool wParamHasLeft(WPARAM w) { return (w & MK_LBUTTON) != 0; }

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_MOUSEMOVE:
            if (!g_tracking) { TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); g_tracking = true; }
            if (g_dragIdx >= 0 && (wParamHasLeft(w))) {
                float x = (float)GET_X_LPARAM(l);
                if (!g_dragging && std::fabs(x - g_dragStartX) > Px(8.f)) { g_dragging = true; g_items[g_dragIdx].pinned = true; }   // dragging an open app keeps it in the Dock at its new place
                if (g_dragging) {
                    g_dragX = x;
                    // move the dragged icon past a neighbour once the cursor crosses that neighbour's centre
                    for (int guard = 0; guard < 4; guard++) {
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
            int i = ItemAt((float)GET_X_LPARAM(l));
            if (!g_noGenie && i >= 0 && i < (int)g_items.size() && !g_items[i].wins.empty()) GeniePrecap(g_items[i].wins[0], true);   // the press comes before the release that clicks
            if (i >= 0 && !g_items[i].extra && !g_items[i].runCopy && !g_items[i].trash && !g_items[i].launcher && !g_items[i].quick) { g_dragIdx = i; g_dragStartX = g_dragX = (float)GET_X_LPARAM(l); g_dragging = false; SetCapture(h); }
            return 0;
        }
        case WM_CAPTURECHANGED: if (g_dragging) { g_dragging = false; g_dragIdx = -1; SavePinned(); Kick(); } else g_dragIdx = -1; return 0;
        case WM_LBUTTONUP: {
            bool wasDrag = g_dragging;
            g_dragging = false; g_dragIdx = -1;
            if (GetCapture() == h) ReleaseCapture();
            if (wasDrag) { SavePinned(); Kick(); return 0; }   // new order is stored; no click
            int i = ItemAt((float)GET_X_LPARAM(l));
            if (i >= 0) ClickItem(g_items[i]);
            return 0;
        }
        case WM_RBUTTONUP: {
            int i = ItemAt((float)GET_X_LPARAM(l));
            POINT p; GetCursorPos(&p);
            ContextMenu(i, p);
            Refresh(true); Kick();
            return 0;
        }
        case WM_MBUTTONUP: {
            int i = ItemAt((float)GET_X_LPARAM(l));
            if (i >= 0 && !g_items[i].trash) LaunchItem(g_items[i]);
            return 0;
        }
        case WM_TIMER:
            if (w == kFrameTimer) Frame();
            else if (w == kRestoreTimer) {
                KillTimer(h, kRestoreTimer);
                HWND rw = g_restoreWnd; g_restoreWnd = nullptr;
                if (rw && IsWindow(rw)) { g_noGenie = true; ActivateWindow(rw); g_noGenie = false; }
            }
            else if (w == kEventTimer) {
                KillTimer(h, kEventTimer);
                if (g_evDirty && !g_fullscreenHidden) { g_evDirty = false; if (Refresh(false)) { PositionWindow(); UpdateAppBar(); Kick(); } }
            }
            else if (w == kTaskbarTimer) {
                // a drag in progress over the dock sends no mouse messages to us: wake up by polling
                if (!g_ticking && !g_fullscreenHidden && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
                    POINT cp; GetCursorPos(&cp);
                    Geo gg = PillGeo();
                    float cx2 = (float)(cp.x - (g_mon.left + (g_mon.right - g_mon.left - g_winW) / 2)), cy2 = (float)(cp.y - (g_mon.bottom - g_winH));
                    if (cx2 >= gg.pillL - Px(20.f) && cx2 <= gg.pillR + Px(20.f) && cy2 >= gg.pillT - Px(20.f)) Kick();
                }
                // auto-hide: nothing else polls while the dock is hidden, so look for the cursor at the bottom edge here
                if (g_cfg.autoHide && g_hideTarget > 0.5f && !g_fullscreenHidden) {
                    POINT cp; GetCursorPos(&cp);
                    if (cp.y >= g_mon.bottom - 2 && cp.x >= g_mon.left + (g_mon.right - g_mon.left - g_winW) / 2 && cp.x <= g_mon.left + (g_mon.right + g_winW) / 2) Kick();
                }
                // explorer shows the auto-hide taskbar again when the cursor touches the screen edge: keep it hidden
                if (g_taskbarHidden && !g_fullscreenHidden) ForEachTaskbar([](HWND h) { if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE); });
                {   // fast only while the hidden dock waits for the cursor at the screen edge; otherwise this timer can be lazy
                    static UINT cur = 150; UINT want = ((g_cfg.autoHide && g_hideTarget > 0.5f) || g_menuOpen) ? 120 : 400;
                    if (want != cur) { cur = want; SetTimer(g_win, kTaskbarTimer, want, nullptr); }
                }
            }
            else if (w == kSlowTimer) {
                // fullscreen apps/games: get out of the way
                QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
                SHQueryUserNotificationState(&st);
                bool fs = g_cfg.hideFullscreen && (st == QUNS_BUSY || st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE);
                if (fs) { HWND gw = FindWindowW(L"whlite_genie", nullptr); if (gw && IsWindowVisible(gw)) fs = g_fullscreenHidden; }   // a window animation (mac-genie) over the whole screen is no fullscreen app
                if (fs != g_fullscreenHidden) { g_fullscreenHidden = fs; ShowWindow(g_win, fs ? SW_HIDE : SW_SHOWNA); UpdateAppBar(); }
                if (!fs) {
                    ApplyTaskbar(false);
                    static int idleTicks = 0;
                    if (!g_moving && !g_inside && ++idleTicks % 10 == 0) { static auto f = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize"); if (f) f(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }
                    static int refreshTicks = 0;
                    if (++refreshTicks % 2 == 0 && Refresh(false)) { PositionWindow(); UpdateAppBar(); Kick(); }
                    
                    SetWindowPos(g_win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
            return 0;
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
    if (ev != EVENT_SYSTEM_FOREGROUND && GetAncestor(h, GA_PARENT) != GetDesktopWindow()) return;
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

    Refresh(true);
    if (!g_layer.Create(g_win, 400, 200)) return false;
    PositionWindow();
    UpdateAppBar();
    ApplyTaskbar(false);
    ShowWindow(g_win, SW_SHOWNA);
    SetTimer(g_win, kSlowTimer, 3000, nullptr);   // safety net only: window events already trigger refreshes
    g_hooks[0] = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    g_hooks[1] = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) {   // slide-in movements of the taskbar (only the taskbar's own thread, so this stays quiet)
        DWORD pid = 0, tid = GetWindowThreadProcessId(tray, &pid);
        g_hooks[2] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnTrayEvent, pid, tid, WINEVENT_OUTOFCONTEXT);
    }
    SetTimer(g_win, kTaskbarTimer, 150, nullptr);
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
    LoadCfg();
    DropD2dIcons();
    g_wicIcons.clear();    // icons re-read, in case pinned entries changed
    Refresh(true);
    g_winW = 0;            // force surface rebuild
    PositionWindow();
    ApplyTaskbar(false);
    UpdateAppBar();
    Kick();
}

void Uninit() {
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
