// ==WindhawkMod==
// @id              mac-genie
// @name            Venster-animaties
// @description     Minimaliseren zoals op macOS: het venster stroomt als een genie naar zijn icoon in de Dock en komt er weer uit als je het icoon aanklikt.
// @version         1.3.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Genie:
  - Style: genie
    $name: Effect
    $options:
      - genie: Genie (het venster stroomt naar het icoon)
      - scale: Schalen (het venster krimpt naar het icoon)
  - Duration: 650
    $name: Duur (ms)
    $min: 150
    $max: 1500
  - Minimize: true
    $name: Minimaliseren animeren
  - Restore: true
    $name: Terugzetten animeren
  - Open: true
    $name: Openen animeren
  - Front: true
    $name: Naar voren halen animeren
*/
// ==/WindhawkModSettings==

// How it works. A window of another program cannot be hidden or cloaked from outside, so the animation never has to: for a minimise the real window
// is already gone when the animation starts, and for a restore the Dock asks this tool first, plays the animation while the window is still minimised,
// and only then restores it. The picture is taken at the moment the minimise button is pressed (a low-level mouse hook sees the press, WM_NCHITTEST says
// whether it was on the minimise button; the Dock asks directly when it minimises a window itself) with PrintWindow, which also works for Chromium,
// Electron and WinUI windows, and goes straight to a GPU texture. DWM's own minimise transition is switched off for that one window, and only once its
// picture exists, so nothing else about Windows' window animations changes. The picture is also shown over the window from the moment the button is
// pressed, so there is no frame between the real window going and the animation starting. Opening a window (and a restore that did not come from the Dock)
// works the other way round: the new window is made fully transparent (layered, alpha 0) at once, its picture is taken, and the picture flows out of the icon.
// Several windows can animate at the same time (minimise one, open another at once): they share one overlay and one draw.
// Between animations this tool does no work except watching for new windows.

#include "../../sdk/whlite_sdk.h"
#include "../../sdk/gfx.h"
#include <dwmapi.h>
#include <hidusage.h>
#include <hidpi.h>
#include "shaders.h"
#include <atomic>
#include <map>
#include <set>

using namespace gfx;

namespace {

constexpr wchar_t kClass[] = L"whlite_genie", kMsgClass[] = L"whlite_genie_msg";
constexpr UINT WM_RESTORE_REQ = WM_APP + 10;   // from the Dock: wParam = HWND of a minimised window; returns the milliseconds until it may be restored (0 = no animation)
constexpr UINT WM_PREPARE_REQ = WM_APP + 11;   // from the Dock, before it minimises a window itself: take the picture; returns 1 when there is one
constexpr UINT WM_FRONT_REQ = WM_APP + 12;     // from the Dock, before it brings an open window forward: returns 1 when that comes out of the icon
constexpr UINT WM_CLICKED = WM_APP + 20;       // from the mouse hook: a left button press at (wParam, lParam)
constexpr UINT WM_HOVER = WM_APP + 21;         // from the mouse hook: the pointer came near the caption buttons of window wParam
constexpr UINT WM_PRECAP_REQ = WM_APP + 13;    // from the Dock: the pointer is on (lParam 1: pressed on) the icon of window wParam; take its picture ahead if it would come out of the icon
constexpr UINT WM_ALTTAB_PRE = WM_APP + 23;    // from the keyboard hook: Tab pressed while Alt is held; wParam = how many places on
constexpr UINT WM_STANDBY = WM_APP + 24;       // Win+D, Win+M or three fingers on the touchpad: every window may be about to minimise together
constexpr UINT WM_ALTTAB = WM_APP + 22;        // from the keyboard hook: Alt is being let go after Alt+Tab; wParam = how many places on
constexpr UINT_PTR kRevert = 3, kOpen = 4, kRelease = 5, kPreHid = 6, kPre = 7, kLift = 8;

struct Cfg { bool genie = true, minimize = true, restore = true, open = true, front = true; int ms = 650; double slow = 1.0; bool debug = false; } g_cfg;

// Rectangles of the Dock icons, written by the Dock (mac-dock) so this tool knows where a window goes.
struct Entry { unsigned long long hwnd; int cx, top, w; };
struct Table { unsigned magic, count; Entry e[64]; };

// The picture of a window, kept on the GPU. il..ib: the invisible resize border of the window.
struct Snap { ID3D11Texture2D* tex = nullptr; UINT w = 0, h = 0; RECT rect = {}; float il = 0, it = 0, ir = 0, ib = 0, radius = 0; ULONGLONG at = 0; };

// One window's animation. Coordinates are on the screen; the overlay that draws them all starts at (g_ox, g_oy).
struct Anim {
    HWND target = nullptr;
    bool restore = false, dropAfter = false, armed = false, open = false;
    ULONGLONG armedAt = 0, t0 = 0, endAt = 0; int ms = 650;
    DWORD forcedTick = 0;        // GetTickCount when Windows' own minimise was switched off
    RECT r = {};                 // the visible window on screen
    double tx = 0, ty = 0, iw = 48, p = 0;   // icon: centre x, top y, width; p: where the animation is (0 window, 1 icon)
    float il = 0, it = 0, ir = 0, ib = 0;    // the invisible border in the picture
    ID3D11ShaderResourceView* srv = nullptr; float fw = 1, fh = 1, radius = 0;   // the picture (the view keeps its texture alive), its size, the corner radius
};
constexpr size_t kMaxAnims = 6;

HWND g_win, g_msg;
Surface g_surf;
Pacer g_pacer;
HWINEVENTHOOK g_hookMin, g_hookEnd, g_hookShow, g_hookUncloak, g_hookFg;
HWND g_lastFg, g_clickWin;   // the last app window in front; the window last clicked on, and when
ULONGLONG g_clickAt;
HHOOK g_mouseHook; DWORD g_hookTid; HANDLE g_hookThread;
volatile LONG g_hookEvents, g_hookDowns;   // for the log: is the mouse hook alive
std::map<HWND, Snap> g_snaps;
std::set<HWND> g_seen, g_pending;   // windows seen before (an uncloak of those is a virtual desktop coming back, not an opening); windows waiting for their picture
struct Hid { bool added; BYTE alpha; DWORD flags; COLORREF key; };
std::map<HWND, Hid> g_hid;           // windows made transparent by this tool, with what they had: all given back on exit
std::set<HWND> g_prehid;   // minimised windows made invisible ahead, for a swipe up
std::map<HWND, DWORD> g_standby;   // windows with a picture and no transition of their own, waiting for a 'show desktop': when it was made
std::set<HWND> g_forcedWins;   // windows whose transition this tool switched off: all given back on exit
std::vector<Anim> g_anims;
int g_ox, g_oy;   // the overlay's top-left on the screen

void Log(const std::wstring& s) {
    if (!g_cfg.debug) return;
    std::wstring p = wh::Root() + L"\\logs\\mac-genie.txt"; CreateDirectoryW((wh::Root() + L"\\logs").c_str(), nullptr);
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME t; GetLocalTime(&t); wchar_t b[32]; swprintf(b, 32, L"%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    std::wstring l = std::wstring(b) + s + L"\r\n"; int n = WideCharToMultiByte(CP_UTF8, 0, l.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n > 0 ? n - 1 : 0, 0); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, l.c_str(), -1, &u[0], n, nullptr, nullptr);
    DWORD w; WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h);
}

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.genie = s.Str(L"Genie.Style", L"genie") != L"scale";
    g_cfg.ms = std::clamp(s.Int(L"Genie.Duration", 650), 150, 1500);
    g_cfg.minimize = s.Int(L"Genie.Minimize", 1) != 0;
    g_cfg.restore = s.Int(L"Genie.Restore", 1) != 0;
    g_cfg.open = s.Int(L"Genie.Open", 1) != 0;
    g_cfg.front = s.Int(L"Genie.Front", 1) != 0;
    g_cfg.debug = s.Int(L"Genie.Debug", 0) != 0;
    g_cfg.slow = std::clamp(s.Int(L"Genie.Slow", 100), 100, 1000) / 100.0;   // hidden: slow motion for testing
}

// ---- a window worth animating --------------------------------------------------------------------------------------------------------
bool Animatable(HWND h) {
    if (!h || !IsWindow(h) || !IsWindowVisible(h)) return false;
    LONG st = GetWindowLongW(h, GWL_STYLE), ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (!(st & WS_MINIMIZEBOX) || (ex & WS_EX_TOOLWINDOW) || (ex & WS_EX_NOACTIVATE)) return false;
    wchar_t cls[64] = L""; GetClassNameW(h, cls, 64);
    return wcsncmp(cls, L"whlite_", 7) && wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Shell_TrayWnd");
}

void Force(HWND h, bool on) {   // DWM's own minimise / restore transition for this window
    if (on) g_forcedWins.insert(h); else { g_forcedWins.erase(h); g_standby.erase(h); }
    if (!h || !IsWindow(h)) return;
    BOOL v = on ? TRUE : FALSE; DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &v, sizeof(v));
}

// A window that is about to open is made invisible for the moment (alpha 0): the animation draws it instead. A window that is layered already (Electron
// apps such as Claude) takes part when it uses a plain alpha, which is given back exactly; one drawn with UpdateLayeredWindow is left alone.
bool Hide(HWND h) {
    if (g_hid.count(h)) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    Hid s = { !(ex & WS_EX_LAYERED), 255, LWA_ALPHA, 0 };
    if (!s.added) {
        if (!GetLayeredWindowAttributes(h, &s.key, &s.alpha, &s.flags) || (s.flags & LWA_COLORKEY) || !(s.flags & LWA_ALPHA)) return false;
    } else SetWindowLongW(h, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    if (!SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA)) { if (s.added) SetWindowLongW(h, GWL_EXSTYLE, ex); return false; }
    g_hid[h] = s;
    return true;
}
void Unhide(HWND h) {
    auto it = g_hid.find(h); if (it == g_hid.end()) return;
    Hid s = it->second; g_hid.erase(it);
    if (!IsWindow(h)) return;
    if (!s.added) { SetLayeredWindowAttributes(h, s.key, s.alpha, s.flags); return; }
    SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
    SetWindowLongW(h, GWL_EXSTYLE, GetWindowLongW(h, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

// ---- the picture --------------------------------------------------------------------------------------------------------------------------
void DropSnap(HWND h) {
    auto it = g_snaps.find(h); if (it == g_snaps.end()) return;
    Release(it->second.tex); g_snaps.erase(it);
}

// PrintWindow with PW_RENDERFULLCONTENT also gets DirectComposition windows; the picture goes to a GPU texture at once and the CPU copy is freed.
bool Capture(HWND h) {
    ULONGLONG c0 = Ms();
    if (!G().Init()) return false;
    DPI_AWARENESS_CONTEXT dc = GetWindowDpiAwarenessContext(h);
    if (GetAwarenessFromDpiAwarenessContext(dc) == DPI_AWARENESS_UNAWARE) return false;   // shortcut: PrintWindow draws such a window at its stretched size, half empty; it keeps Windows' own animation
    RECT wr; if (!GetWindowRect(h, &wr)) return false;
    int w = wr.right - wr.left, hh = wr.bottom - wr.top;
    if (w < 80 || hh < 60 || w > 8192 || hh > 8192) return false;
    HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc);
    BITMAPINFO bi = {}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -hh, 1, 32, BI_RGB };
    void* bits = nullptr; HBITMAP dib = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, sdc);
    bool ok = false;
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mdc, dib);
        ok = PrintWindow(h, mdc, 2 /* PW_RENDERFULLCONTENT */) != 0;
        SelectObject(mdc, old);
        if (ok) {
            for (DWORD* px = (DWORD*)bits, *e = px + (size_t)w * hh; px < e; px++) *px |= 0xFF000000u;   // PrintWindow leaves the alpha at 0
            D3D11_TEXTURE2D_DESC d = {}; d.Width = w; d.Height = hh; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc = { 1, 0 };
            d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA sd = { bits, (UINT)w * 4, 0 };
            Snap s;
            ok = SUCCEEDED(G().d3d->CreateTexture2D(&d, &sd, &s.tex));
            {
                if (ok) {
                    s.w = w; s.h = hh; s.rect = wr; s.at = Ms();
                    RECT fb = wr; DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &fb, sizeof(fb));   // what the eye sees, without the invisible border
                    s.il = (float)std::max<LONG>(0, fb.left - wr.left); s.it = (float)std::max<LONG>(0, fb.top - wr.top);
                    s.ir = (float)std::max<LONG>(0, wr.right - fb.right); s.ib = (float)std::max<LONG>(0, wr.bottom - fb.bottom);
                    static bool win11 = [] { auto f = (LONG(WINAPI*)(OSVERSIONINFOW*))GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"); OSVERSIONINFOW v = { sizeof(v) }; return f && f(&v) == 0 && v.dwBuildNumber >= 22000; }();
                    if (win11 && !IsZoomed(h)) {   // Windows 11 rounds the corners of a window that is not maximised (unless the app asked it not to)
                        DWORD pref = 0; if (FAILED(DwmGetWindowAttribute(h, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &pref, sizeof(pref)))) pref = 0;
                        if (pref != 1) s.radius = (float)MulDiv(pref == 3 ? 4 : 8, GetDpiForWindow(h), 96);
                    }
                    DropSnap(h); g_snaps[h] = s;
                    if (g_cfg.debug) Log(L"picture " + std::to_wstring(w) + L"x" + std::to_wstring(hh) + L" taken in " + std::to_wstring((int)(Ms() - c0)) + L" ms");
                }
            }
        }
    }
    if (dib) DeleteObject(dib);
    DeleteDC(mdc);
    return ok;
}

Anim* Find(HWND h) { for (auto& a : g_anims) if (a.target == h) return &a; return nullptr; }
bool Running() { for (auto& a : g_anims) if (!a.armed) return true; return false; }
Anim* Add(HWND h, const RECT& wr, bool restore, bool hold = false, bool defer = false);
void Go(const std::vector<HWND>& hs);
void Show();
void Remove(HWND h);

// A minimise is coming. The picture is usually there already (taken when the pointer came near the caption buttons, see Precapture); otherwise it is
// taken now. It is laid over the window exactly where it is, and only then is Windows' own minimise switched off, so whenever the real window goes, the
// picture is already in its place: not a single empty frame.
bool Prepare(HWND h) {
    if (!g_cfg.minimize || !Animatable(h) || IsIconic(h)) {
        Log(L"prepare refused: minimize=" + std::to_wstring(g_cfg.minimize) + L" animatable=" + std::to_wstring(Animatable(h)) + L" iconic=" + std::to_wstring(IsIconic(h)));
        return false;
    }
    if (Anim* a = Find(h)) { if (a->armed) return true; Remove(h); }   // this window was still coming out of its icon: it goes back in from here
    double q0 = (double)Ms();
    RECT wr = {}; GetWindowRect(h, &wr);
    auto sn = g_snaps.find(h);
    bool ready = sn != g_snaps.end() && Ms() - sn->second.at < 5000 && EqualRect(&sn->second.rect, &wr);
    if (!ready && !Capture(h)) { Log(L"no picture of the window"); return false; }
    if (IsIconic(h)) { Log(L"too late: the window minimised while its picture was taken"); return false; }   // Windows did its own minimise
    Anim* a = Add(h, g_snaps[h].rect, false, true);
    if (!a) return false;
    Force(h, true);
    a->forcedTick = GetTickCount();
    SetTimer(g_msg, kRevert, 1500, nullptr);   // nothing minimised after all (pressed, then moved away): give the window its transition back
    Log(ready ? L"picture was ready" : L"picture of the window in " + std::to_wstring((int)((double)Ms() - q0)) + L" ms");
    return true;
}

// The pointer came near the caption buttons of the window in front: take its picture now, so a press on minimise needs no time.
void Precapture(HWND h) {
    if (!g_cfg.minimize || Running() || Find(h) || !Animatable(h) || IsIconic(h)) return;   // never while something animates: taking a picture costs a few frames
    auto sn = g_snaps.find(h);
    if (sn != g_snaps.end() && Ms() - sn->second.at < 1000) return;
    bool got = Capture(h);
    Log(got ? L"picture taken ahead" : L"no picture ahead");
    if (got) SetTimer(g_msg, kRevert, 1500, nullptr);   // and it goes again when no minimise follows
}

// 'Show desktop' (Win+D, three fingers swiping down, the corner of the taskbar) minimises every window at once, and nothing says so beforehand.
// So when it is likely (the keys, three fingers on the touchpad): every window that is in view gets its picture, and Windows' own minimise is
// switched off. If the windows then minimise, OnMinimizeStart sets the genie going from these pictures; if not, Revert puts everything back.
bool AltTabbable(HWND h);
void StandbyAll() {
    static ULONGLONG last;
    if (!g_cfg.minimize || Ms() - last < 1200) return;   // also while something animates: people swipe down and up again quickly
    last = Ms();
    std::vector<HWND> list;
    EnumWindows([](HWND h, LPARAM l) -> BOOL { if (AltTabbable(h) && Animatable(h) && !IsIconic(h) && !Find(h)) ((std::vector<HWND>*)l)->push_back(h); return TRUE; }, (LPARAM)&list);
    ULONGLONG q0 = Ms(); int n = 0;
    std::vector<HWND> pick;
    for (HWND h : list) {
        RECT wr; GetWindowRect(h, &wr);
        if (pick.size() < 5 && wr.right - wr.left >= 120 && wr.bottom - wr.top >= 80) pick.push_back(h);
    }
    auto rank = [&](HWND h) { for (size_t k = 0; k < pick.size(); k++) if (pick[k] == h) return (int)k; return -1; };
    // Each picture is laid over its window, exactly where it is, as soon as it is there: when the window goes, its picture is in its place (no empty
    // frame). Pictures taken a moment ago go first, all in one frame; then the others are taken, the window in front first (a fast swipe may not wait).
    for (int pass = 0; pass < 2; pass++) {
        bool laid = false;
        for (HWND h : pick) {
            if (g_standby.count(h) || IsIconic(h)) continue;
            RECT wr; GetWindowRect(h, &wr);
            auto sn = g_snaps.find(h);
            bool fresh = sn != g_snaps.end() && sn->second.tex && Ms() - sn->second.at < 2500 && EqualRect(&sn->second.rect, &wr);
            if (!fresh && (pass == 0 || !Capture(h))) continue;
            if (IsIconic(h)) continue;   // gone while its picture was taken: Windows has it
            Force(h, true); g_standby[h] = GetTickCount(); n++;
            if (!Add(h, g_snaps[h].rect, false, true, true)) continue;
            std::stable_sort(g_anims.begin(), g_anims.end(), [&](const Anim& a, const Anim& b) { return rank(a.target) > rank(b.target); });   // the ones behind are drawn first
            laid = true;
            if (pass == 1) Show();
        }
        if (pass == 0 && laid) Show();
    }
    // Swiping up brings minimised windows back. Those with a picture (from their minimise) are made invisible now, while still minimised: the shell
    // shows them invisible, and the animation starts from the picture at once. Otherwise each would show for a frame or two first (black, for some apps).
    int hidden = 0;
    if (g_cfg.restore)
        for (auto& kv : g_snaps) {
            HWND h = kv.first;
            if (!kv.second.tex || !IsIconic(h) || !Animatable(h) || Find(h) || g_hid.count(h) || !Hide(h)) continue;
            Force(h, true); g_prehid.insert(h); hidden++;
        }
    if (hidden) { SetTimer(g_msg, kRevert, 1500, nullptr); Log(std::to_wstring(hidden) + L" minimised windows ready to come back"); }
    if (n) { SetTimer(g_msg, kRevert, 1500, nullptr); Log(L"pictures of " + std::to_wstring(n) + L" windows ready for 'show desktop' (" + std::to_wstring((int)(Ms() - q0)) + L" ms)"); }
}

void Revert() {   // a prepared window that did not minimise
    KillTimer(g_msg, kRevert);
    bool again = false;
    std::vector<HWND> stale;
    for (auto& a : g_anims) if (a.armed) { if (Ms() - a.armedAt < 1400) again = true; else stale.push_back(a.target); }   // the picture lies over a window that did not minimise after all
    for (HWND h : stale) Remove(h);
    std::vector<HWND> all; for (auto& kv : g_snaps) all.push_back(kv.first);
    for (HWND h : all) {
        if (!IsWindow(h)) { g_forcedWins.erase(h); DropSnap(h); }
        else if (IsIconic(h) || Find(h)) continue;
        else if (Ms() - g_snaps[h].at > (g_forcedWins.count(h) ? 1400u : 5000u)) { Force(h, false); DropSnap(h); }
        else again = true;
    }
    if (again) SetTimer(g_msg, kRevert, 600, nullptr);
}

// ---- where the window goes --------------------------------------------------------------------------------------------------------------
void FindIcon(HWND h, const RECT& r, double& tx, double& ty, double& iw) {
    HMONITOR m = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST); MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(m, &mi);
    tx = (mi.rcMonitor.left + mi.rcMonitor.right) / 2.0; ty = mi.rcMonitor.bottom - 64.0; iw = 48;   // no Dock icon: the middle of the bottom edge
    HANDLE fm = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\whlite-genie-rects");
    if (!fm) return;
    if (auto* t = (Table*)MapViewOfFile(fm, FILE_MAP_READ, 0, 0, sizeof(Table))) {
        if (t->magic == 0x474E4931u)
            for (unsigned i = 0; i < t->count && i < 64; i++)
                if (t->e[i].hwnd == (unsigned long long)(ULONG_PTR)h) { tx = t->e[i].cx; ty = t->e[i].top; iw = t->e[i].w; break; }
        UnmapViewOfFile(t);
    }
    CloseHandle(fm);
}

// ---- drawing ------------------------------------------------------------------------------------------------------------------------------
double Smooth(double x) { x = std::clamp(x, 0.0, 1.0); return x * x * (3 - 2 * x); }
double Lerp(double a, double b, double t) { return a + (b - a) * t; }
// Going into the icon: a sine in and out (a third of the way after 40% of the time, moving from the first frame).
// Coming out of the icon: fast at once and a soft landing. A cubic in-out stood almost still for the first 100 ms of 650, which felt like a delay.
double EaseInOut(double t) { return 0.5 - 0.5 * std::cos(3.14159265358979 * t); }
double EaseOut(double t) { return 1 - std::pow(1 - t, 2.5); }

// The picture is drawn as one bent surface: a strip of triangles, kRows rows high, with the picture mapped onto it by the GPU. No seams between rows,
// smooth slanted edges, rounded corners (genie.hlsl). Every running animation is one strip in the same vertex buffer, drawn in the same frame.
struct Vtx { float x, y, u, v, ex, ey, a, r; };
struct Pipe { ID3D11DeviceContext* ctx = nullptr; ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11InputLayout* il = nullptr; ID3D11Buffer* vb = nullptr;
              ID3D11SamplerState* smp = nullptr; ID3D11BlendState* bl = nullptr; ID3D11RasterizerState* rs = nullptr; int state = 0; } g_p;   // state: 0 not tried, 1 ready, -1 not available
constexpr int kRows = 160;

bool PipeInit() {
    if (g_p.state) return g_p.state > 0;
    g_p.state = -1;
    ID3D11Device* d = G().d3d;
    if (!d || d->GetFeatureLevel() < D3D_FEATURE_LEVEL_10_0) return false;
    d->GetImmediateContext(&g_p.ctx);
    D3D11_INPUT_ELEMENT_DESC ie[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    D3D11_BUFFER_DESC bd = { (UINT)(sizeof(Vtx) * 2 * (kRows + 1) * kMaxAnims), D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
    D3D11_SAMPLER_DESC sd = {}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    D3D11_BLEND_DESC bl = {}; auto& b = bl.RenderTarget[0];
    b.BlendEnable = TRUE; b.SrcBlend = b.SrcBlendAlpha = D3D11_BLEND_ONE; b.DestBlend = b.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; b.BlendOp = b.BlendOpAlpha = D3D11_BLEND_OP_ADD; b.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    if (!g_p.ctx || FAILED(d->CreateVertexShader(kGenieVS, sizeof(kGenieVS), nullptr, &g_p.vs)) || FAILED(d->CreatePixelShader(kGeniePS, sizeof(kGeniePS), nullptr, &g_p.ps)) ||
        FAILED(d->CreateInputLayout(ie, 4, kGenieVS, sizeof(kGenieVS), &g_p.il)) || FAILED(d->CreateBuffer(&bd, nullptr, &g_p.vb)) || FAILED(d->CreateSamplerState(&sd, &g_p.smp)) ||
        FAILED(d->CreateBlendState(&bl, &g_p.bl)) || FAILED(d->CreateRasterizerState(&rd, &g_p.rs))) { Log(L"Direct3D drawing not available: Windows animates"); return false; }
    g_p.state = 1;
    return true;
}
void PipeRelease() { Release(g_p.rs); Release(g_p.bl); Release(g_p.smp); Release(g_p.vb); Release(g_p.il); Release(g_p.ps); Release(g_p.vs); Release(g_p.ctx); g_p = Pipe(); }

// where row i of a window's picture is at moment p: its top y, and its left and right edge, in overlay pixels
void Row(const Anim& a, double p, int i, int N, double& y, double& l, double& r) {
    double W = a.r.right - a.r.left, H = a.r.bottom - a.r.top, cx = (a.r.left + a.r.right) / 2.0 - g_ox, top = a.r.top - g_oy;
    double tx = a.tx - g_ox, ty = a.ty - g_oy, u = (double)i / N;   // u: 0 top of the window, 1 bottom
    if (!g_cfg.genie) {   // scale: the whole window shrinks into the icon
        double e = Smooth(p);
        double L = Lerp(cx - W / 2, tx - a.iw / 2, e), R = Lerp(cx + W / 2, tx + a.iw / 2, e), T = Lerp(top, ty, e), B = Lerp(top + H, ty + a.iw, e);
        y = Lerp(T, B, u); l = L; r = R; return;
    }
    // the genie: the bottom of the window runs ahead of its top into the icon, so the window pours into it
    const double kk = 0.9;
    double q = Smooth(std::clamp(p * (1 + kk) - (1 - u) * kk, 0.0, 1.0));
    y = Lerp(top + u * H, ty + a.iw * 0.5, q * q * (3 - 2 * q));
    double x = Lerp(cx, tx, Smooth(q)), w = Lerp(W / 2, a.iw * 0.28, q);
    l = x - w; r = x + w;
}

// draws every animation where it is now (Anim::p) in one frame
void Draw() {
    IDXGISwapChain1* sc = g_surf.Chain();
    if (!sc || !PipeInit()) return;
    ID3D11Texture2D* bb = nullptr; if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return;
    ID3D11RenderTargetView* rtv = nullptr; G().d3d->CreateRenderTargetView(bb, nullptr, &rtv); bb->Release();
    if (!rtv) return;
    auto* c = g_p.ctx;
    const float SW = (float)g_surf.W(), SH = (float)g_surf.H();
    const UINT per = 2 * (kRows + 1);
    size_t n = std::min(g_anims.size(), kMaxAnims);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (SUCCEEDED(c->Map(g_p.vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        Vtx* v = (Vtx*)ms.pData;
        for (size_t k = 0; k < n; k++) {
            const Anim& a = g_anims[k];
            const float u0 = a.il / a.fw, u1 = (a.fw - a.ir) / a.fw, v0 = a.it / a.fh, v1 = (a.fh - a.ib) / a.fh;
            const float alpha = (float)(1.0 - Smooth((a.p - 0.80) / 0.20));
            for (int i = 0; i <= kRows; i++) {
                double y, l, r; Row(a, a.p, i, kRows, y, l, r);
                float fy = 1.f - (float)y / SH * 2.f, e = (float)i / kRows, vv = v0 + (v1 - v0) * e;
                *v++ = { (float)l / SW * 2.f - 1.f, fy, u0, vv, 0.f, e, alpha, a.radius };
                *v++ = { (float)r / SW * 2.f - 1.f, fy, u1, vv, 1.f, e, alpha, a.radius };
            }
        }
        c->Unmap(g_p.vb, 0);
    }
    float clear[4] = { 0, 0, 0, 0 }, bf[4] = { 0, 0, 0, 0 };
    c->OMSetRenderTargets(1, &rtv, nullptr); c->ClearRenderTargetView(rtv, clear);
    D3D11_VIEWPORT vp = { 0, 0, SW, SH, 0, 1 }; c->RSSetViewports(1, &vp); c->RSSetState(g_p.rs);
    UINT stride = sizeof(Vtx), off = 0;
    c->IASetVertexBuffers(0, 1, &g_p.vb, &stride, &off); c->IASetInputLayout(g_p.il); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c->VSSetShader(g_p.vs, nullptr, 0); c->PSSetShader(g_p.ps, nullptr, 0); c->PSSetSamplers(0, 1, &g_p.smp);
    c->OMSetBlendState(g_p.bl, bf, 0xffffffff);
    for (size_t k = 0; k < n; k++) { c->PSSetShaderResources(0, 1, &g_anims[k].srv); c->Draw(per, (UINT)(k * per)); }
    ID3D11RenderTargetView* noRt = nullptr; ID3D11ShaderResourceView* noSrv = nullptr;
    c->OMSetRenderTargets(1, &noRt, nullptr); c->PSSetShaderResources(0, 1, &noSrv);   // nothing may hold the buffers when the swap chain is resized
    rtv->Release();
    sc->Present(1, 0);
}

// The window flows into the icon, so the Dock stays in front of the animation.
void BehindDock() {
    HWND d = FindWindowW(L"whlite_mac_dock", nullptr);
    if (d && IsWindowVisible(d) && (GetWindowLongW(d, GWL_EXSTYLE) & WS_EX_TOPMOST))
        SetWindowPos(g_win, d, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// the overlay covers every animation: each window's rectangle and its icon
void Fit() {
    RECT u = {}; bool any = false;
    for (auto& a : g_anims) {
        RECT b = { (LONG)std::min<double>(a.r.left, a.tx - a.iw), (LONG)std::min<double>(a.r.top, a.ty) - 2, (LONG)std::max<double>(a.r.right, a.tx + a.iw), (LONG)std::max<double>(a.r.bottom, a.ty + a.iw) + 2 };
        if (any) UnionRect(&u, &u, &b); else { u = b; any = true; }
    }
    if (!any) return;
    // The overlay covers the whole monitor of each window: a second window that starts while one animates then fits already. Growing the swap chain
    // while it is on screen shows one empty (black) frame before the next picture.
    for (auto& a : g_anims) {
        MONITORINFO mi = { sizeof(mi) };
        if (GetMonitorInfoW(MonitorFromRect(&a.r, MONITOR_DEFAULTTONEAREST), &mi)) UnionRect(&u, &u, &mi.rcMonitor);
    }
    bool shown = IsWindowVisible(g_win) != FALSE;
    if (shown && u.left >= g_ox && u.top >= g_oy && u.right <= g_ox + g_surf.W() && u.bottom <= g_oy + g_surf.H()) return;   // it fits already
    if (shown) { RECT cur = { g_ox, g_oy, g_ox + g_surf.W(), g_oy + g_surf.H() }; UnionRect(&u, &u, &cur); }   // only grows while animations run
    g_ox = u.left; g_oy = u.top;
    SetWindowPos(g_win, HWND_TOPMOST, u.left, u.top, u.right - u.left, u.bottom - u.top, SWP_NOACTIVATE);
    g_surf.Resize(u.right - u.left, u.bottom - u.top);
    if (shown) BehindDock();
}

// one window's animation is over: its window comes back as it was
void Remove(HWND h) {
    for (size_t k = 0; k < g_anims.size(); k++) {
        if (g_anims[k].target != h) continue;
        Anim a = g_anims[k];
        g_anims.erase(g_anims.begin() + k);
        Log(L"done restore=" + std::to_wstring(a.restore) + L" open=" + std::to_wstring(a.open) + L" armed=" + std::to_wstring(a.armed) + L" age=" + std::to_wstring((int)(Ms() - a.t0)));
        Release(a.srv);
        if (a.open) Unhide(h);
        if (a.dropAfter) { Force(h, false); DropSnap(h); }   // the window is back: its own transition and no picture any more
        break;
    }
    if (!g_anims.empty()) { if (!Running()) g_pacer.Stop(); Draw(); return; }
    g_pacer.Stop(); KillTimer(g_win, 1);
    ShowWindow(g_win, SW_HIDE);
    g_surf.Resize(16, 16);   // the swap chain goes back to nothing: no video memory held between animations
    static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
    if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

void Frame() {
    g_pacer.Ack();
    std::vector<HWND> done;
    for (auto& a : g_anims) {
        if (a.armed) continue;
        double t = std::clamp((double)(Ms() - a.t0) / a.ms, 0.0, 1.0), e = a.restore ? EaseOut(t) : EaseInOut(t);
        if (a.open) {   // a window that is opening may still be put in its place by its app: the animation ends where the window really is
            RECT wr; if (GetWindowRect(a.target, &wr)) {
                RECT v = { wr.left + (LONG)a.il, wr.top + (LONG)a.it, wr.right - (LONG)a.ir, wr.bottom - (LONG)a.ib };
                if (v.left >= g_ox && v.top >= g_oy && v.right <= g_ox + g_surf.W() && v.bottom <= g_oy + g_surf.H()) a.r = v;
            }
        }
        a.p = a.restore ? 1.0 - e : e;
        if (t < 1.0) continue;
        if (!a.restore) { done.push_back(a.target); continue; }
        // restore: the picture stays, exactly over where the window will appear, until the window is really back
        if (!a.endAt) { a.endAt = Ms(); if (a.open) Unhide(a.target); }
        bool shown = IsWindow(a.target) && !IsIconic(a.target) && IsWindowVisible(a.target);
        // dropAfter: Windows has reported the restore, so its event cannot arrive after the animation and start a second one
        if ((shown && a.dropAfter && Ms() - a.endAt > 90) || Ms() - a.endAt > 1200) done.push_back(a.target);
    }
    for (HWND h : done) Remove(h);   // Remove draws what is left
    if (done.empty()) Draw();
    if (!Running()) g_pacer.Stop();
}

// a new animation for window h (any it had is replaced); hold: lay the picture over the window and wait for the real minimise
Anim* Add(HWND h, const RECT& wr, bool restore, bool hold, bool defer) {
    auto sn = g_snaps.find(h);
    if (sn == g_snaps.end() || !sn->second.tex) { Log(L"no picture of the window"); return nullptr; }
    static bool made = false;   // the GPU surface is made on the first animation
    if (!made) { if (!G().Init() || !PipeInit() || !g_surf.Create(g_win, 16, 16)) return nullptr; made = true; }
    if (Find(h)) Remove(h);
    if (g_anims.size() >= kMaxAnims) Remove(g_anims.front().target);
    const Snap& s = sn->second;
    Anim a; a.target = h; a.restore = restore; a.il = s.il; a.it = s.it; a.ir = s.ir; a.ib = s.ib;
    a.fw = (float)s.w; a.fh = (float)s.h; a.radius = s.radius;
    if (FAILED(G().d3d->CreateShaderResourceView(s.tex, nullptr, &a.srv))) return nullptr;
    a.r = { wr.left + (LONG)s.il, wr.top + (LONG)s.it, wr.right - (LONG)s.ir, wr.bottom - (LONG)s.ib };   // the visible window: the rectangle minus the invisible border
    FindIcon(h, a.r, a.tx, a.ty, a.iw);
    a.ms = (int)(g_cfg.ms * g_cfg.slow);
    a.p = restore ? 1.0 : 0.0;
    a.armed = hold; a.armedAt = Ms();
    g_anims.push_back(a);
    if (defer) { Fit(); return Find(h); }   // several windows at once: Go() draws them together, in one frame
    bool first = !IsWindowVisible(g_win);
    Fit();
    Draw();   // the first frame is ready before the overlay shows
    if (first) { ShowWindow(g_win, SW_SHOWNOACTIVATE); BehindDock(); }
    Anim* n = Find(h);
    n->t0 = Ms();   // the clock starts only now: making the overlay must not eat into the animation
    if (!hold) g_pacer.Start(g_win, 1);
    Log(std::wstring(hold ? L"picture laid over the window" : restore ? L"restore " : L"minimize ") + (hold ? L"" : std::to_wstring(a.r.right - a.r.left) + L"x" + std::to_wstring(a.r.bottom - a.r.top) + L" -> icon " + std::to_wstring((int)a.tx) + L"," + std::to_wstring((int)a.ty)) + L" (" + std::to_wstring(g_anims.size()) + L" at once)");
    return n;
}

void Show() {   // the pictures laid over their windows (hold): drawn once, nothing moves yet
    bool first = !IsWindowVisible(g_win);
    Draw();
    if (first) { ShowWindow(g_win, SW_SHOWNOACTIVATE); BehindDock(); }
}

// windows that were added with defer: one picture of all of them, then the clocks start together
void Go(const std::vector<HWND>& hs) {
    if (hs.empty()) return;
    bool first = !IsWindowVisible(g_win);
    Draw();
    if (first) { ShowWindow(g_win, SW_SHOWNOACTIVATE); BehindDock(); }
    for (HWND h : hs) if (Anim* a = Find(h)) a->t0 = Ms();
    g_pacer.Start(g_win, 1);
}

// ---- events ---------------------------------------------------------------------------------------------------------------------------------
// The pictures of a 'show desktop' that did not come (the swipe was another gesture, the fingers went up): they leave again.
void ReleaseStandbyHolds() {
    for (HWND h : std::vector<HWND>(g_prehid.begin(), g_prehid.end())) if (!IsWindow(h) || IsIconic(h)) { g_prehid.erase(h); Unhide(h); }   // still minimised: visible again (nobody sees it)
    for (auto& kv : g_standby) if (IsIconic(kv.first)) return;   // it is happening
    std::vector<HWND> hs;
    for (auto& a : g_anims) if (a.armed && g_standby.count(a.target)) hs.push_back(a.target);
    for (HWND h : hs) Remove(h);
}

void CALLBACK OnMinimizeStart(HWINEVENTHOOK, DWORD ev, HWND h, LONG idObj, LONG, DWORD, DWORD when) {
    Anim* a = Find(h);
    if (idObj != OBJID_WINDOW || ev != EVENT_SYSTEM_MINIMIZESTART) return;
    if (!a) {   // nobody pressed minimise: 'show desktop' with the pictures made ahead
        auto st = g_standby.find(h);
        if (st == g_standby.end()) return;
        // every window of the 'show desktop' that is gone by now goes in this one frame (each on its own, the last would start frames after the first)
        std::vector<HWND> now, cand;
        for (auto& kv : g_standby) if (kv.first == h || IsIconic(kv.first)) cand.push_back(kv.first);
        for (HWND w : cand) {
            DWORD forced = g_standby[w]; g_standby.erase(w);
            auto sn = g_snaps.find(w);
            if ((w == h && (LONG)(when - forced) < 0) || sn == g_snaps.end() || Ms() - sn->second.at > 3500 || !IsIconic(w)) { Log(L"show desktop: too late for this window"); Force(w, false); continue; }
            if (Add(w, sn->second.rect, false, false, true)) now.push_back(w);
        }
        if (!now.empty()) { Go(now); Log(L"show desktop: " + std::to_wstring(now.size()) + L" minimise from the pictures ahead"); SetTimer(g_msg, kRelease, 300, nullptr); }
        return;
    }
    if (!a->armed) {
        if (!a->restore || a->endAt) { if (a->restore) Remove(h); return; }
        // still coming out of its icon (swiped up and down again): it turns round and goes back in from where it is, no jump
        double t = std::acos(std::clamp(1.0 - 2.0 * a->p, -1.0, 1.0)) / 3.14159265358979;   // EaseInOut(t) == p
        a->restore = false; a->dropAfter = false; a->open = true;   // open: made visible again at the end, while minimised
        a->t0 = Ms() - (ULONGLONG)(t * a->ms);
        Log(L"turns round on its way out");
        return;
    }
    g_standby.erase(h);
    if ((LONG)(when - a->forcedTick) < 0) { Log(L"minimise began before Windows' own was off: Windows animates it"); Remove(h); return; }   // never two animations
    a->armed = false; a->t0 = Ms(); g_pacer.Start(g_win, 1);   // the picture is already in place: set it going
    SetTimer(g_msg, kRelease, 300, nullptr);   // the minimise is under way: Windows' own transition may come back for the restore
}

// the window of a new opening, its picture, and the animation out of its icon
void OpenNow(HWND h) {
    if (!IsWindow(h) || IsIconic(h) || !IsWindowVisible(h) || !Capture(h)) { Unhide(h); return; }
    Anim* a = Add(h, g_snaps[h].rect, true);
    if (!a) { Unhide(h); DropSnap(h); return; }
    a->open = true; a->dropAfter = true;
}
void QueueOpen(HWND h) { g_pending.insert(h); SetTimer(g_msg, kOpen, 110, nullptr); }   // a window needs a moment to paint before its picture is taken

void CALLBACK OnMinimizeEnd(HWINEVENTHOOK, DWORD ev, HWND h, LONG idObj, LONG, DWORD, DWORD) {
    if (idObj != OBJID_WINDOW || ev != EVENT_SYSTEM_MINIMIZEEND) return;
    Anim* a = Find(h);
    Log(L"minimize-end of " + std::to_wstring((unsigned long long)(ULONG_PTR)h) + (a ? L" (dock restore)" : L""));
    if (a) { a->dropAfter = true; return; }   // the Dock's own restore: the animation has it
    auto sn = g_snaps.find(h);
    if (!g_cfg.restore || !Animatable(h) || IsIconic(h)) { if (sn != g_snaps.end()) { Force(h, false); DropSnap(h); } return; }
    bool ahead = g_prehid.erase(h) > 0 && g_hid.count(h);   // made invisible before the swipe brought it back
    if (sn != g_snaps.end()) {   // restored by Windows itself (taskbar, Alt+Tab, a swipe up): the picture from the minimise is still there
        if (ahead || Hide(h)) { GetWindowRect(h, &sn->second.rect); Anim* n = Add(h, sn->second.rect, true); if (!n) { Unhide(h); Force(h, false); DropSnap(h); } else { n->open = true; n->dropAfter = true; } }
        else { Force(h, false); DropSnap(h); }
    } else if (ahead || Hide(h)) QueueOpen(h);
}

// a window comes into view: an opening (also a window an app hid and shows again, like Claude from the tray)
void CALLBACK OnShow(HWINEVENTHOOK, DWORD ev, HWND h, LONG idObj, LONG idChild, DWORD, DWORD) {
    if (idObj != OBJID_WINDOW || idChild != CHILDID_SELF || !g_cfg.open || !h || GetAncestor(h, GA_ROOT) != h) return;
    DWORD cloaked = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return;   // shown but still cloaked (store apps): its uncloak is the opening
    if (ev == EVENT_OBJECT_UNCLOAKED && g_seen.count(h)) return;   // a virtual desktop coming back is not an opening
    if (g_seen.size() > 4000) g_seen.clear();
    g_seen.insert(h);
    if (Find(h) || !Animatable(h) || IsIconic(h)) return;
    RECT r; GetWindowRect(h, &r);
    if (r.right - r.left < 240 || r.bottom - r.top < 160) return;
    if (g_cfg.debug) { wchar_t c[64] = L""; GetClassNameW(h, c, 64); Log(L"opening of " + std::to_wstring((unsigned long long)(ULONG_PTR)h) + L" (" + c + L")"); }
    if (Hide(h)) QueueOpen(h); else Log(L"cannot make it transparent: Windows animates it");
}

// the Dock is about to restore a minimised window: play the animation first
LRESULT RestoreRequest(HWND h) {
    if (!g_cfg.restore || !IsWindow(h) || !IsIconic(h) || !g_snaps.count(h)) return 0;
    RECT r = g_snaps[h].rect;   // where the window was when it was minimised: it comes back there (also snapped windows, which the placement does not know)
    Anim* a = Add(h, r, true);
    if (!a) return 0;
    Force(h, true);   // the real window then appears at once under the picture
    return (LRESULT)(a->ms + 30);
}

// A window comes forward that was mostly hidden behind the one in front: to the eye that is an opening, so it gets the opening. It is made transparent
// at once (the sooner, the less of it shows before the animation), its picture is taken, and the picture flows out of its icon to its place.
bool MostlyCovered(HWND h, HWND by) {
    RECT a, b, x;
    if (!by || by == h || !IsWindow(by) || IsIconic(by) || !IsWindowVisible(by) || !GetWindowRect(h, &a) || !GetWindowRect(by, &b)) return false;
    DWORD cl = 0; DwmGetWindowAttribute(by, DWMWA_CLOAKED, &cl, sizeof(cl));
    if (cl) return false;   // another virtual desktop, or an app that just closed: it did not cover anything
    if ((GetWindowLongW(by, GWL_EXSTYLE) & WS_EX_TOPMOST) && !(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOPMOST)) return false;   // h stays behind it anyway
    IntersectRect(&x, &a, &b);
    double area = std::max(1.0, (double)(a.right - a.left) * (a.bottom - a.top));
    return (double)(x.right - x.left) * (x.bottom - x.top) / area >= 0.5;
}
// the picture taken ahead is still good for a window that stayed behind the others: same size, 2 s old at most (a chat or a video behind may change)
bool FreshPicture(HWND h) {
    auto sn = g_snaps.find(h); RECT wr;
    return sn != g_snaps.end() && sn->second.tex && Ms() - sn->second.at < 2000 && GetWindowRect(h, &wr) && EqualRect(&wr, &sn->second.rect);
}

// Takes the picture of a covered window ahead of time, because the user is about to bring it forward. Nothing is hidden or drawn.
void PrecaptureFront(HWND h) {
    if (!g_cfg.front || !h || !IsWindow(h) || Running() || Find(h) || !Animatable(h) || IsIconic(h) || g_hid.count(h)) {
        if (g_cfg.debug) Log(L"no picture ahead: front=" + std::to_wstring(g_cfg.front) + L" running=" + std::to_wstring(Running()) + L" busy=" + std::to_wstring(h && Find(h) != nullptr) + L" animatable=" + std::to_wstring(Animatable(h)) + L" iconic=" + std::to_wstring(h && IsIconic(h)));
        return;
    }
    if (!MostlyCovered(h, GetForegroundWindow()) || FreshPicture(h)) { if (g_cfg.debug) Log(L"no picture ahead: not covered or already fresh"); return; }
    if (Capture(h)) { Log(L"picture taken ahead for coming forward"); SetTimer(g_msg, kRevert, 1500, nullptr); }
}

HWND g_precapWin;   // the window the Dock pointer rests on
HWND g_preHid;   // made transparent when Alt was let go, before Windows brought it forward
std::atomic<bool> g_altClick{ false };   // a click while the Alt+Tab list is open: the choice is made with the mouse, nothing to guess

bool ComeForward(HWND h, DWORD when = 0) {
    bool ahead = h == g_preHid;   // made transparent already when Alt was let go
    if (ahead) { g_preHid = nullptr; KillTimer(g_msg, kPreHid); }

    // transparent first, before anything else: every millisecond it stays in front is a visible flash. The animation starts at the icon, so the
    // moment it takes to make the picture only looks like the animation starting a moment later.
    if (!ahead && !Hide(h)) { Log(L"cannot make it transparent: it just comes forward"); return false; }
    DWORD hidAt = GetTickCount();
    if (!FreshPicture(h) && !Capture(h)) { Unhide(h); return false; }   // usually taken ahead already (pointer on the icon, Tab pressed): nothing to wait for   // PrintWindow draws the window's own content, also while it is transparent
    Anim* n = Add(h, g_snaps[h].rect, true);
    if (!n) { Unhide(h); DropSnap(h); return false; }
    n->open = true; n->dropAfter = true;
    Log(std::wstring(ahead ? L"(hidden ahead, at Alt release) " : L"") + L"comes forward out of its icon" + (when ? L", hidden " + std::to_wstring((int)(hidAt - when)) + L" ms after it came in front" : std::wstring()));
    return true;
}

// the Dock is about to bring an open window forward (it asks before, so nothing of the window shows before the animation)
LRESULT FrontRequest(HWND h) {
    if (!g_cfg.front || !Animatable(h) || IsIconic(h) || Find(h)) { if (g_cfg.debug) Log(L"front request refused: front=" + std::to_wstring(g_cfg.front) + L" animatable=" + std::to_wstring(Animatable(h)) + L" iconic=" + std::to_wstring(IsIconic(h)) + L" busy=" + std::to_wstring(Find(h) != nullptr)); return 0; }
    HWND fg = GetForegroundWindow();
    if (!MostlyCovered(h, fg)) { if (g_cfg.debug) Log(L"front request: not covered by the window in front"); return 0; }
    return ComeForward(h) ? 1 : 0;
}

// Alt+Tab: the window Windows is about to bring forward is the n-th in its list. Windows only tells which one once it is in front, a frame too late,
// so it is guessed when Alt is let go and made transparent before Windows draws it there. A wrong guess is undone at once (OnForeground).
bool AltTabbable(HWND h) {
    DWORD cl = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cl, sizeof(cl));
    if (!IsWindowVisible(h) || cl) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_NOACTIVATE) || ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) || (GetWindow(h, GW_OWNER) && !(ex & WS_EX_APPWINDOW))) return false;
    if (!GetWindowTextLengthW(h)) return false;
    wchar_t c[64]; GetClassNameW(h, c, 64);
    for (const wchar_t* s : { L"XamlExplorerHostIslandWindow", L"MultitaskingViewFrame", L"ForegroundStaging", L"Shell_TrayWnd", L"Progman", L"WorkerW" }) if (!wcscmp(c, s)) return false;
    return true;
}
HWND AltTabPick(int places, HWND* top) {   // the window that is `places` on in the Alt+Tab list (front to back), and the one in front
    std::vector<HWND> list;
    EnumWindows([](HWND h, LPARAM l) -> BOOL { if (AltTabbable(h)) ((std::vector<HWND>*)l)->push_back(h); return TRUE; }, (LPARAM)&list);
    int n = (int)list.size();
    if (n < 2) return nullptr;
    int i = ((places % n) + n) % n;
    if (!i) return nullptr;
    *top = list[0];
    return list[i];
}
void AltTabGuess(int places) {
    if (!g_cfg.front || g_preHid) return;
    HWND top = nullptr, h = AltTabPick(places, &top);
    if (!h) return;
    if (!Animatable(h) || IsIconic(h) || Find(h) || g_hid.count(h) || !MostlyCovered(h, top)) return;
    if (!Hide(h)) return;
    g_preHid = h;
    SetTimer(g_msg, kPreHid, 400, nullptr);   // Windows did not bring it forward after all: visible again
}

// any other way a window comes forward: Alt+Tab, the taskbar, a notification, Win+number
void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND h, LONG idObj, LONG, DWORD, DWORD when) {
    if (idObj == OBJID_WINDOW && h && !g_standby.empty()) {   // another app in front: it was another gesture (switching apps)
        if (Animatable(h)) ReleaseStandbyHolds();   // shell windows (the gesture's own, the desktop) come forward during 'show desktop' itself
    }
    if (idObj != OBJID_WINDOW || !h || !Animatable(h)) return;   // the Alt+Tab switcher, menus, the desktop: not app windows
    HWND prev = g_lastFg; g_lastFg = h;
    if (g_preHid && g_preHid != h) { Unhide(g_preHid); g_preHid = nullptr; KillTimer(g_msg, kPreHid); }   // the guess was wrong: it stays where it was
    if (h == g_preHid) { ComeForward(h, when); return; }
    if (!g_cfg.front || prev == h || IsIconic(h) || Find(h) || g_hid.count(h) || g_pending.count(h)) return;   // a restore or an opening has its own animation
    if (h == g_clickWin && Ms() - g_clickAt < 700) return;   // clicked on: it was visible where you clicked
    if (!MostlyCovered(h, prev)) return;
    ComeForward(h, when);
}

// a left button press: on the minimise button of a window? then its picture is taken before the button comes up
void Clicked(POINT pt) {
    HWND h = WindowFromPoint(pt); if (!h) return;
    h = GetAncestor(h, GA_ROOT);
    g_clickWin = h; g_clickAt = Ms();
    if (!Animatable(h) || IsIconic(h)) return;
    if (Anim* a = Find(h)) if (a->armed) return;
    DWORD_PTR hit = 0;
    BOOL ok = (BOOL)SendMessageTimeoutW(h, WM_NCHITTEST, 0, MAKELPARAM((short)pt.x, (short)pt.y), SMTO_ABORTIFHUNG | SMTO_BLOCK, 120, &hit);
    if (g_cfg.debug) { wchar_t cls[64] = L""; GetClassNameW(h, cls, 64); Log(std::wstring(L"press on ") + cls + L" hit=" + std::to_wstring(ok ? (long long)hit : -1)); }
    if (!ok || hit != HTMINBUTTON) return;
    Prepare(h);
}

LRESULT CALLBACK MouseProc(int code, WPARAM w, LPARAM l) {   // as short as can be: the system waits for it on every mouse event
    if (code == HC_ACTION && g_msg) {
        auto* m = (MSLLHOOKSTRUCT*)l;
        g_hookEvents++; if (w == WM_LBUTTONDOWN) g_hookDowns++;
        if (w == WM_LBUTTONDOWN) { g_altClick = true; PostMessageW(g_msg, WM_CLICKED, (WPARAM)(LONG_PTR)m->pt.x, (LPARAM)m->pt.y); }
        else if (w == WM_MOUSEMOVE) {   // at most every 50 ms, and only arithmetic: is the pointer in the top-right corner of the window in front?
            static DWORD last; static HWND near_;
            if (m->time - last >= 50) {
                last = m->time;
                HWND fg = GetForegroundWindow(), z = nullptr; RECT r;
                if (fg && GetWindowRect(fg, &r)) {
                    UINT dpi = GetDpiForWindow(fg); if (!dpi) dpi = 96;
                    if (m->pt.x >= r.right - MulDiv(200, dpi, 96) && m->pt.x < r.right && m->pt.y >= r.top && m->pt.y < r.top + MulDiv(60, dpi, 96)) z = fg;
                }
                if (z && z != near_) PostMessageW(g_msg, WM_HOVER, (WPARAM)z, 0);
                near_ = z;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}
HHOOK g_keyHook;
LRESULT CALLBACK KeyProc(int code, WPARAM w, LPARAM l) {   // counts Tab presses while Alt is held; nothing else
    if (code == HC_ACTION && g_msg) {
        static int places; static bool on;
        auto* k = (KBDLLHOOKSTRUCT*)l;
        bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN, alt = (k->flags & LLKHF_ALTDOWN) != 0;
        if (down && (k->vkCode == 'D' || k->vkCode == 'M') && ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000)) {
            DWORD_PTR r; SendMessageTimeoutW(g_msg, WM_STANDBY, 0, 0, SMTO_ABORTIFHUNG, 250, &r);   // before the shell minimises: the pictures first
        }
        if (down && k->vkCode == VK_TAB && alt) {
            if (!on) { on = true; places = 0; g_altClick = false; }
            places += (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
            PostMessageW(g_msg, WM_ALTTAB_PRE, (WPARAM)(INT_PTR)places, 0);   // not waited for: the hook stays short
        } else if (down && on && (k->vkCode == VK_RIGHT || k->vkCode == VK_LEFT)) { places += k->vkCode == VK_RIGHT ? 1 : -1; PostMessageW(g_msg, WM_ALTTAB_PRE, (WPARAM)(INT_PTR)places, 0); }
        else if (down && on && (k->vkCode == VK_UP || k->vkCode == VK_DOWN || k->vkCode == VK_ESCAPE || k->vkCode == VK_DELETE)) on = false;   // rows or a cancel: no guessing
        else if (!down && on && (k->vkCode == VK_LMENU || k->vkCode == VK_RMENU || k->vkCode == VK_MENU)) {
            on = false;
            DWORD_PTR r;   // synchronous: the window is transparent before Windows gets the Alt release
            if (!g_altClick && places) SendMessageTimeoutW(g_msg, WM_ALTTAB, (WPARAM)(INT_PTR)places, 0, SMTO_ABORTIFHUNG, 80, &r);
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

DWORD WINAPI HookThread(LPVOID) {
    g_hookTid = GetCurrentThreadId();
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);   // a game on every core must not make the hook answer late
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);
    g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyProc, GetModuleHandleW(nullptr), 0);
    SetTimer(nullptr, 0, 4000, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message != WM_TIMER) continue;
        if (g_cfg.debug && g_hookEvents) { Log(L"mouse hook alive: " + std::to_wstring(g_hookEvents) + L" events, " + std::to_wstring(g_hookDowns) + L" presses"); g_hookEvents = g_hookDowns = 0; }
        // Windows takes away a low-level hook that once answered too slowly, without a word: put it back every few seconds
        if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);
        if (g_keyHook) UnhookWindowsHookEx(g_keyHook);
        g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyProc, GetModuleHandleW(nullptr), 0);
    }
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    if (g_keyHook) UnhookWindowsHookEx(g_keyHook);
    return 0;
}

// A precision touchpad reports how many fingers are on it (HID usage 0x0D/0x54). Three or more: the gesture for 'show desktop' may be starting.
bool g_three;   // three or more fingers are on the touchpad
int g_lastFingers;   // only for the log
void TouchpadInput(HRAWINPUT hri) {
    static HANDLE dev; static std::vector<BYTE> pre;
    UINT sz = 0;
    if (GetRawInputData(hri, RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER)) || !sz || sz > 4096) return;
    alignas(8) BYTE buf[4096];
    if (GetRawInputData(hri, RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) != sz) return;
    auto* ri = (RAWINPUT*)buf;
    if (ri->header.dwType != RIM_TYPEHID || !ri->data.hid.dwSizeHid || !ri->data.hid.dwCount) return;
    if (ri->header.hDevice != dev) {
        UINT n = 0; GetRawInputDeviceInfoW(ri->header.hDevice, RIDI_PREPARSEDDATA, nullptr, &n);
        if (!n) return;
        pre.resize(n);
        if (GetRawInputDeviceInfoW(ri->header.hDevice, RIDI_PREPARSEDDATA, pre.data(), &n) == (UINT)-1) { pre.clear(); return; }
        dev = ri->header.hDevice;
    }
    for (DWORD i = 0; i < ri->data.hid.dwCount; i++) {
        ULONG v = 0;
        if (HidP_GetUsageValue(HidP_Input, 0x0D, 0, 0x54, &v, (PHIDP_PREPARSED_DATA)pre.data(), (PCHAR)(ri->data.hid.bRawData + i * ri->data.hid.dwSizeHid), ri->data.hid.dwSizeHid) != HIDP_STATUS_SUCCESS) continue;
        if (g_cfg.debug && v && (int)v != g_lastFingers) { g_lastFingers = (int)v; Log(L"touchpad: " + std::to_wstring(v) + L" fingers"); }
        if (v < 3) continue;   // a later report of the same frame says 0 (touchpads that send two fingers per report): not a lift
        if (!g_three) { g_three = true; Log(L"three fingers on the touchpad"); StandbyAll(); }
        SetTimer(g_msg, kLift, 250, nullptr);   // a touchpad reports as long as fingers lie on it: 250 ms of nothing, they are up
    }
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER && h == g_win) { Frame(); return 0; }
    if (m == WM_TIMER && h == g_msg && w == kRevert) { Revert(); return 0; }
    if (m == WM_TIMER && h == g_msg && w == kRelease) {
        KillTimer(g_msg, kRelease);
        for (auto& kv : g_snaps) if (IsIconic(kv.first) && !Find(kv.first)) Force(kv.first, false);
        return 0;
    }
    if (m == WM_TIMER && h == g_msg && w == kOpen) {
        KillTimer(g_msg, kOpen);
        std::set<HWND> p; p.swap(g_pending);
        for (HWND x : p) OpenNow(x);   // windows that open together animate together
        return 0;
    }
    if (m == WM_CLICKED) { Clicked({ (LONG)(LONG_PTR)w, (LONG)l }); return 0; }
    if (m == WM_HOVER) { Precapture((HWND)w); return 0; }
    if (m == WM_TIMER && h == g_msg && w == kLift) { KillTimer(g_msg, kLift); g_three = false; g_lastFingers = 0; ReleaseStandbyHolds(); return 0; }   // fingers up and nothing minimised: another gesture
    if (m == WM_STANDBY) { StandbyAll(); return 0; }
    if (m == WM_INPUT) { TouchpadInput((HRAWINPUT)l); return DefWindowProcW(h, m, w, l); }
    if (m == WM_ALTTAB) { AltTabGuess((int)(INT_PTR)w); return 0; }
    if (m == WM_ALTTAB_PRE) {   // Tab pressed: the window the switcher points at now is probably the one that comes forward
        HWND top = nullptr, c = g_cfg.front ? AltTabPick((int)(INT_PTR)w, &top) : nullptr;
        if (c && !g_preHid) PrecaptureFront(c);
        return 0;
    }
    if (m == WM_PRECAP_REQ) {   // the pointer rests on a Dock icon (or presses it): 90 ms of rest, then the picture is taken; a press does not wait
        g_precapWin = (HWND)w;
        if (l == 1) { KillTimer(g_msg, kPre); PrecaptureFront(g_precapWin); } else SetTimer(g_msg, kPre, 90, nullptr);
        return 0;
    }
    if (m == WM_TIMER && h == g_msg && w == kPre) { KillTimer(g_msg, kPre); PrecaptureFront(g_precapWin); return 0; }
    if (m == WM_TIMER && h == g_msg && w == kPreHid) { KillTimer(g_msg, kPreHid); if (g_preHid) { Unhide(g_preHid); g_preHid = nullptr; } return 0; }
    if (m == WM_RESTORE_REQ) return RestoreRequest((HWND)w);
    if (m == WM_PREPARE_REQ) return Prepare((HWND)w) ? 1 : 0;
    if (m == WM_FRONT_REQ) return FrontRequest((HWND)w);
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, w, l);
}

bool Init() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    LoadCfg();
    WNDCLASSW wc = {}; wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kClass; RegisterClassW(&wc);
    wc.lpszClassName = kMsgClass; RegisterClassW(&wc);
    g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, kClass, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    g_msg = CreateWindowExW(0, kMsgClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!g_win || !g_msg) return false;
    { RAWINPUTDEVICE rd = { 0x0D, 0x05, RIDEV_INPUTSINK, g_msg }; BOOL ok = RegisterRawInputDevices(&rd, 1, sizeof(rd)); if (g_cfg.debug) Log(ok ? L"touchpad input registered" : L"no touchpad input"); }
    ChangeWindowMessageFilterEx(g_msg, WM_STANDBY, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_msg, WM_RESTORE_REQ, MSGFLT_ALLOW, nullptr);   // the Dock may run at another integrity level
    ChangeWindowMessageFilterEx(g_msg, WM_PREPARE_REQ, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_msg, WM_FRONT_REQ, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_msg, WM_PRECAP_REQ, MSGFLT_ALLOW, nullptr);
    g_hookMin = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr, OnMinimizeStart, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_hookEnd = SetWinEventHook(EVENT_SYSTEM_MINIMIZEEND, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnMinimizeEnd, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_hookShow = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, OnShow, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_hookFg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnForeground, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_lastFg = GetForegroundWindow();
    g_hookUncloak = SetWinEventHook(EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, OnShow, 0, 0, WINEVENT_OUTOFCONTEXT);
    EnumWindows([](HWND w, LPARAM) -> BOOL { if (IsWindowVisible(w)) g_seen.insert(w); return TRUE; }, 0);   // what is open now is not an opening
    g_hookThread = CreateThread(nullptr, 0, HookThread, nullptr, 0, nullptr);
    Log(L"started");
    return true;
}

void SettingsChanged() { LoadCfg(); }

void Uninit() {
    g_pacer.Stop();
    if (g_hookTid) PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
    if (g_hookThread) { WaitForSingleObject(g_hookThread, 500); CloseHandle(g_hookThread); }
    for (HWND w : std::vector<HWND>(g_forcedWins.begin(), g_forcedWins.end())) Force(w, false);   // every window gets its own Windows animation back
    if (g_hookMin) UnhookWinEvent(g_hookMin);
    if (g_hookEnd) UnhookWinEvent(g_hookEnd);
    if (g_hookShow) UnhookWinEvent(g_hookShow);
    if (g_hookUncloak) UnhookWinEvent(g_hookUncloak);
    if (g_hookFg) UnhookWinEvent(g_hookFg);
    for (auto& kv : std::map<HWND, Hid>(g_hid)) Unhide(kv.first);   // nothing stays transparent
    while (!g_anims.empty()) Remove(g_anims.front().target);
    while (!g_snaps.empty()) DropSnap(g_snaps.begin()->first);
    PipeRelease();
    if (g_msg) DestroyWindow(g_msg);
    if (g_win) DestroyWindow(g_win);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-genie", cb);
}
