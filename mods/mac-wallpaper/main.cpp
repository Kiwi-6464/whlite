// ==WindhawkMod==
// @id              mac-wallpaper
// @name            Wallpaper
// @description     Plays your Wallpaper Engine wallpaper (video or image) itself: instant at startup, a fraction of the memory.
// @version         1.0.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Wallpaper:
  - Source: engine
    $name: Bron
    $options:
      - engine: Wallpaper Engine (je huidige wallpaper)
      - file: Eigen bestand
  - File: ""
    $name: Eigen bestand
    $description: Volledig pad naar een video (mp4, webm, mkv, mov) of afbeelding (jpg, png, bmp, gif). Alleen bij Bron = Eigen bestand.
  - Fit: fill
    $name: Passen op het scherm
    $options:
      - fill: Vullen (randen worden bijgesneden)
      - fit: Passend (zwarte randen)
      - stretch: Uitrekken
  - Volume: 0
    $name: Volume
    $description: 0 is stil. Geluid van een achtergrond is meestal ongewenst.
    $min: 0
    $max: 100
  - PauseFullscreen: true
    $name: Pauzeren als een venster het scherm bedekt
    $description: Bij een volledig scherm, een gemaximaliseerd venster of de Launchpad staat de video stil en kost niets.
  - PauseBattery: false
    $name: Pauzeren op batterij
    $description: Spaart stroom als de laptop niet aan de lader zit, maar dan staat de wallpaper stil.
*/
// ==/WindhawkModSettings==

// whlite wallpaper player. Reads the wallpaper Wallpaper Engine has selected (its config.json), plays video through Media Foundation on the
// GPU (hardware decoding) or draws an image once, and puts the result on the desktop behind the icons. Wallpaper types that need Wallpaper
// Engine's own scene/web engine are not played; their preview image is shown instead.
#include "../../sdk/whlite_sdk.h"
#include "../../sdk/backdrop.h"
#include <d3d11.h>
#include <d2d1.h>
#include <dwrite_3.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

struct Cfg { bool engine = true; std::wstring file; int fit = 0; int volume = 0; bool pauseFs = true, pauseBat = false; } g_cfg;

enum Kind { K_NONE, K_VIDEO, K_IMAGE, K_SCENE };
struct Src { Kind kind = K_NONE; std::wstring path, preview; };

HWND g_win = nullptr, g_msg = nullptr, g_prog = nullptr;
RECT g_mon = {};
int g_W = 0, g_H = 0;
ID3D11Device* g_dev = nullptr; ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain1* g_sc = nullptr;
IDCompositionDesktopDevice* g_dc = nullptr; IDCompositionTarget* g_tg = nullptr; IDCompositionVisual2* g_vis = nullptr;
IMFDXGIDeviceManager* g_mgr = nullptr; UINT g_mgrToken = 0;
IMFMediaEngineEx* g_eng = nullptr;
Src g_src; std::wstring g_srcKey;
int g_vw = 0, g_vh = 0;
bool g_cover = false, g_battery = false, g_displayOff = false, g_playing = false, g_shown = false, g_failed = false;
FILETIME g_engCfgTime = {};
std::wstring g_engCfg;
HWINEVENTHOOK g_hooks[3] = {};
HPOWERNOTIFY g_pn[2] = {};
UINT g_tbCreated = 0;
bool g_mfStarted = false;
bool g_drawn = false;   // a still picture (image or scene) is in the swap chain: it survives a new window, only a video must be hooked up again
bool g_winNew = false, g_boost = false;   // Attach made a window; the process runs a little faster until the first picture is up
ULONGLONG g_t0 = 0; int g_msGpu = 0, g_msAttach = 0;   // start-up timing for the log
bool g_wlTry = true, g_wl = false, g_wlReady = false;   // windowless mode: Media Foundation puts the video on screen itself, this process stays asleep
constexpr UINT WM_ENGINE = WM_APP + 1;
constexpr UINT_PTR kFrame = 1, kCheck = 2, kTrim = 3, kClock = 4, kShell = 5;
const wchar_t* kWinClass = L"whlite_wallpaper";
const wchar_t* kMsgClass = L"whlite_wallpaper_msg";

void Log(const wchar_t* what, HRESULT hr = 0) {   // errors and decisions only, never per frame
    std::wstring p = wh::Root() + L"\\logs\\mac-wallpaper.txt";
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz; if (GetFileSizeEx(h, &sz) && sz.QuadPart > 20000) { CloseHandle(h); DeleteFileW(p.c_str()); return; }
    wchar_t b[600]; SYSTEMTIME t; GetLocalTime(&t);
    int n = swprintf(b, 600, L"%02d:%02d:%02d %ls 0x%08lx\r\n", t.wHour, t.wMinute, t.wSecond, what, (unsigned long)hr);
    std::string u(WideCharToMultiByte(CP_UTF8, 0, b, n, nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, b, n, &u[0], (int)u.size(), nullptr, nullptr);
    DWORD w; WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h);
}

int SinceStart() {   // ms since the process was created (the loader starts it at logon: this is what the user waits for)
    FILETIME c, e, k, u, now; if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return -1;
    GetSystemTimeAsFileTime(&now);
    return (int)(((((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime) - (((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime)) / 10000);
}

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.engine = s.Str(L"Wallpaper.Source", L"engine") != L"file";
    g_cfg.file = s.Str(L"Wallpaper.File", L"");
    std::wstring f = s.Str(L"Wallpaper.Fit", L"fill");
    g_cfg.fit = f == L"fit" ? 1 : f == L"stretch" ? 2 : 0;
    g_cfg.volume = std::clamp(s.Int(L"Wallpaper.Volume", 0), 0, 100);
    g_cfg.pauseFs = s.Bool(L"Wallpaper.PauseFullscreen", true);
    g_cfg.pauseBat = s.Bool(L"Wallpaper.PauseBattery", false);
    g_wlTry = s.Int(L"Wallpaper.Windowless", 1) != 0;   // hidden switch for diagnosing
}

// ---- finding the wallpaper -------------------------------------------------------------------------------------------------
bool ReadText(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    if (sz.QuadPart > 8 * 1024 * 1024) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart); DWORD got = 0;
    bool ok = ReadFile(h, &out[0], (DWORD)out.size(), &got, nullptr) != 0; CloseHandle(h);
    out.resize(got); return ok;
}
std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w;
}
// "key": "value" after position `from`; handles escapes. Returns the position after the value, or npos.
size_t JsonStr(const std::string& j, size_t from, const char* key, std::string& out) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k, from); if (p == std::string::npos) return p;
    p = j.find(':', p + k.size()); if (p == std::string::npos) return p;
    p = j.find_first_not_of(" \t\r\n", p + 1); if (p == std::string::npos || j[p] != '"') return std::string::npos;
    out.clear();
    for (p++; p < j.size() && j[p] != '"'; p++) {
        if (j[p] == '\\' && p + 1 < j.size()) {
            p++;
            if (j[p] == 'u' && p + 4 < j.size()) { unsigned c = (unsigned)strtoul(j.substr(p + 1, 4).c_str(), nullptr, 16); p += 4; wchar_t w = (wchar_t)c; char b[8]; int n = WideCharToMultiByte(CP_UTF8, 0, &w, 1, b, 8, nullptr, nullptr); out.append(b, n); }
            else out += j[p] == 'n' ? '\n' : j[p] == 't' ? '\t' : j[p];
        } else out += j[p];
    }
    return p;
}
std::wstring Backslash(std::wstring s) { for (auto& c : s) if (c == L'/') c = L'\\'; return s; }
std::wstring DirOf(const std::wstring& p) { size_t i = p.find_last_of(L'\\'); return i == std::wstring::npos ? L"" : p.substr(0, i); }
std::wstring ExtOf(const std::wstring& p) { size_t i = p.find_last_of(L'.'); size_t s = p.find_last_of(L'\\'); return i == std::wstring::npos || (s != std::wstring::npos && i < s) ? L"" : Lower(p.substr(i + 1)); }
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool IsVideo(const std::wstring& e) { static const wchar_t* v[] = { L"mp4", L"m4v", L"mov", L"webm", L"mkv", L"avi", L"wmv" }; for (auto* x : v) if (e == x) return true; return false; }
bool IsImage(const std::wstring& e) { static const wchar_t* v[] = { L"jpg", L"jpeg", L"png", L"bmp", L"gif", L"tif", L"tiff", L"webp", L"jxr" }; for (auto* x : v) if (e == x) return true; return false; }

std::wstring RegStr(HKEY root, const wchar_t* sub, const wchar_t* val) {
    HKEY k; wchar_t b[MAX_PATH]; DWORD n = sizeof(b), t = 0; std::wstring r;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ | KEY_WOW64_32KEY, &k) == ERROR_SUCCESS) { if (RegQueryValueExW(k, val, nullptr, &t, (BYTE*)b, &n) == ERROR_SUCCESS && t == REG_SZ) r = b; RegCloseKey(k); }
    return r;
}

// Wallpaper Engine lives in a Steam library: look in Steam's own folder and in every library from libraryfolders.vdf
std::wstring FindEngineConfig() {
    std::vector<std::wstring> roots;
    std::wstring s = Backslash(RegStr(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath")); if (!s.empty()) roots.push_back(s);
    s = Backslash(RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath")); if (!s.empty()) roots.push_back(s);
    roots.push_back(L"C:\\Program Files (x86)\\Steam");
    std::vector<std::wstring> all = roots;
    for (auto& r : roots) {
        std::string v; if (!ReadText(r + L"\\steamapps\\libraryfolders.vdf", v)) continue;
        for (size_t p = 0; (p = v.find("\"path\"", p)) != std::string::npos;) {
            std::string val; size_t e = JsonStr(v, p, "path", val); if (e == std::string::npos) break;
            all.push_back(Backslash(Wide(val))); p = e;   // vdf escapes backslashes the same way as json
        }
    }
    for (auto& r : all) { std::wstring c = r + L"\\steamapps\\common\\wallpaper_engine\\config.json"; if (Exists(c)) return c; }
    return L"";
}

// the preview next to a project (what the workshop shows), used when the wallpaper itself cannot be played here
std::wstring PreviewIn(const std::wstring& dir) {
    std::string pj, pv;
    if (ReadText(dir + L"\\project.json", pj) && JsonStr(pj, 0, "preview", pv) != std::string::npos) { std::wstring p = dir + L"\\" + Backslash(Wide(pv)); if (Exists(p)) return p; }
    for (auto* n : { L"preview.jpg", L"preview.png", L"preview.gif" }) { std::wstring p = dir + L"\\" + n; if (Exists(p)) return p; }
    return L"";
}

Src Classify(const std::wstring& fileIn) {
    Src s; std::wstring file = Backslash(fileIn);
    if (file.empty() || !Exists(file)) return s;
    std::wstring ext = ExtOf(file), dir = DirOf(file);
    if (_wcsicmp(file.c_str() + (file.size() > 12 ? file.size() - 12 : 0), L"project.json") == 0) {   // the project itself: it names the real file
        std::string pj, f; if (ReadText(file, pj) && JsonStr(pj, 0, "file", f) != std::string::npos) { std::wstring real = dir + L"\\" + Backslash(Wide(f)); if (Exists(real)) { file = real; ext = ExtOf(file); } }
    }
    if (IsVideo(ext)) { s.kind = K_VIDEO; s.path = file; s.preview = PreviewIn(dir); return s; }
    if (IsImage(ext)) { s.kind = K_IMAGE; s.path = file; return s; }
    { std::wstring pkg = ext == L"pkg" ? file : dir + L"\\scene.pkg";   // a scene wallpaper: its layers are in the package
      if (Exists(pkg)) { s.kind = K_SCENE; s.path = pkg; s.preview = PreviewIn(dir); return s; } }
    std::wstring pv = PreviewIn(dir);   // scene, web or application wallpaper: needs the real engine
    if (!pv.empty()) { s.kind = K_IMAGE; s.path = pv; }
    return s;
}

Src Resolve() {
    if (!g_cfg.engine) return Classify(g_cfg.file);
    if (g_engCfg.empty() || !Exists(g_engCfg)) g_engCfg = FindEngineConfig();
    if (g_engCfg.empty()) return Src();
    WIN32_FILE_ATTRIBUTE_DATA fa; if (GetFileAttributesExW(g_engCfg.c_str(), GetFileExInfoStandard, &fa)) g_engCfgTime = fa.ftLastWriteTime;
    std::string j; if (!ReadText(g_engCfg, j)) return Src();
    size_t p = j.find("\"selectedwallpapers\""); if (p == std::string::npos) return Src();
    std::string f; if (JsonStr(j, p, "file", f) == std::string::npos) return Src();
    return Classify(Wide(f));
}

// ---- GPU ---------------------------------------------------------------------------------------------------------------------
bool InitGpu() {
    IDXGIFactory6* f6 = nullptr; IDXGIAdapter1* ad = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f6)))) { f6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_MINIMUM_POWER, IID_PPV_ARGS(&ad)); f6->Release(); }   // the integrated GPU: the least power for video
    UINT fl = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL lv[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    HRESULT hr = D3D11CreateDevice(ad, ad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, fl, lv, 3, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(ad, ad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, fl, lv + 1, 2, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
    Rel(ad);
    if (FAILED(hr)) { Log(L"d3d device", hr); return false; }
    ID3D11Multithread* mt = nullptr;
    if (SUCCEEDED(g_dev->QueryInterface(IID_PPV_ARGS(&mt)))) { mt->SetMultithreadProtected(TRUE); mt->Release(); }
    IDXGIDevice* dxd = nullptr; if (FAILED(g_dev->QueryInterface(IID_PPV_ARGS(&dxd)))) return false;
    hr = DCompositionCreateDevice3(dxd, __uuidof(IDCompositionDesktopDevice), (void**)&g_dc); dxd->Release();
    if (FAILED(hr)) { Log(L"dcomp device", hr); return false; }
    hr = MFCreateDXGIDeviceManager(&g_mgrToken, &g_mgr);
    if (SUCCEEDED(hr)) hr = g_mgr->ResetDevice(g_dev, g_mgrToken);
    if (FAILED(hr)) { Log(L"mf device manager", hr); return false; }
    return true;
}

bool MakeSwapChain() {
    Rel(g_sc);
    IDXGIDevice* dxd = nullptr; IDXGIAdapter* a = nullptr; IDXGIFactory2* fac = nullptr;
    if (FAILED(g_dev->QueryInterface(IID_PPV_ARGS(&dxd))) || FAILED(dxd->GetAdapter(&a)) || FAILED(a->GetParent(IID_PPV_ARGS(&fac)))) { Rel(dxd); Rel(a); return false; }
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = g_W; sd.Height = g_H; sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = fac->CreateSwapChainForComposition(g_dev, &sd, nullptr, &g_sc);
    fac->Release(); a->Release(); dxd->Release();
    if (FAILED(hr)) { Log(L"swapchain", hr); return false; }
    if (g_vis) { g_vis->SetContent(g_sc); g_dc->Commit(); }
    return true;
}

// ---- the window on the desktop -------------------------------------------------------------------------------------------------
LRESULT CALLBACK WallProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
    return DefWindowProcW(h, m, w, l);
}

void Zorder() {   // directly below the desktop icons, above everything else that sits on the desktop layer (also Wallpaper Engine's own window)
    if (!g_win || !g_prog) return;
    HWND dv = FindWindowExW(g_prog, nullptr, L"SHELLDLL_DefView", nullptr);
    SetWindowPos(g_win, dv ? dv : HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void Layout() {
    POINT pt = { 0, 0 }; HMONITOR m = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(m, &mi); g_mon = mi.rcMonitor;
    g_W = g_mon.right - g_mon.left; g_H = g_mon.bottom - g_mon.top;
    if (!g_win || !g_prog) return;
    POINT p = { g_mon.left, g_mon.top }; ScreenToClient(g_prog, &p);
    SetWindowPos(g_win, nullptr, p.x, p.y, g_W, g_H, SWP_NOZORDER | SWP_NOACTIVATE);
}

bool Attach() {
    g_prog = FindWindowW(L"Progman", nullptr);
    if (!g_prog) return false;
    { DWORD_PTR r = 0; SendMessageTimeoutW(g_prog, 0x052C, 0xD, 1, SMTO_NORMAL, 1000, &r); }   // Explorer builds its own wallpaper layer (a WorkerW) under the icons: ours goes between that and the icons
    if (g_win && (!IsWindow(g_win) || GetParent(g_win) != g_prog)) {   // Explorer restarted: the window went down with Progman
        Rel(g_vis); Rel(g_tg); if (IsWindow(g_win)) DestroyWindow(g_win); g_win = nullptr;
    }
    if (!g_win) {
        g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kWinClass, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!g_win) return false;
        SetParent(g_win, g_prog);
        LONG st = GetWindowLongW(g_win, GWL_STYLE); st = (st & ~WS_POPUP) | WS_CHILD; SetWindowLongW(g_win, GWL_STYLE, st);
        Layout();
        SetWindowPos(g_win, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        HRESULT h1 = g_dc->CreateTargetForHwnd(g_win, TRUE, &g_tg), h2 = SUCCEEDED(h1) ? g_dc->CreateVisual(&g_vis) : h1;
        if (SUCCEEDED(h1) && SUCCEEDED(h2)) {
            HRESULT h3 = g_sc ? g_vis->SetContent(g_sc) : S_OK, h4 = g_tg->SetRoot(g_vis), h5 = g_dc->Commit();
            Log(L"attached to desktop: content/root/commit", FAILED(h3) ? h3 : FAILED(h4) ? h4 : h5);
        } else Log(L"attach: composition target failed", FAILED(h1) ? h1 : h2);
        g_shown = false; g_winNew = true;
    }
    Zorder();
    return true;
}

void ShowWall(bool on);
void Apply(bool force);
void BootDone();

// The window is there (again). A still picture is still in the swap chain: show it. Only a video, or a picture that was never drawn, is started again.
void AfterAttach() {
    bool fresh = g_winNew; g_winNew = false;
    if (!fresh) return;
    if (g_drawn && g_src.kind != K_VIDEO) ShowWall(true); else Apply(true);
}

void ShowWall(bool on) {
    if (!g_win) return;
    if (on == g_shown) return;
    g_shown = on;
    if (on) BootDone();   // the first picture is there (also a video's first frame)
    ShowWindow(g_win, on ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (on) Zorder();
}

// ---- image -------------------------------------------------------------------------------------------------------------------
bool PresentPx(const unsigned* px) {   // a finished screen-sized picture into both buffers of the flip chain
    { wh::Backdrop b; b.Rows(px, g_W, g_H, 0, g_H); b.Soften(); b.Save(); }   // for the glass of the widgets
    for (int i = 0; i < 2; i++) {
        ID3D11Texture2D* bb = nullptr;
        if (FAILED(g_sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return false;
        g_ctx->UpdateSubresource(bb, 0, nullptr, px, g_W * 4, 0);
        bb->Release();
        HRESULT hp = g_sc->Present(0, 0); if (FAILED(hp)) { Log(L"present failed", hp); return false; }
    }
    return true;
}

bool DrawImage(const std::wstring& path) {
    if (!g_sc || g_W <= 0) return false;
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* cv = nullptr; IWICBitmapScaler* sc = nullptr;
    bool ok = false;
    std::vector<unsigned> px;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr)) &&
        SUCCEEDED(wic->CreateFormatConverter(&cv)) && SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
        UINT iw = 0, ih = 0; cv->GetSize(&iw, &ih);
        if (iw && ih) {
            double sx = (double)g_W / iw, sy = (double)g_H / ih;
            if (g_cfg.fit == 0) sx = sy = std::max(sx, sy); else if (g_cfg.fit == 1) sx = sy = std::min(sx, sy);
            UINT sw = std::max(1u, (UINT)std::lround(iw * sx)), sh = std::max(1u, (UINT)std::lround(ih * sy));
            px.assign((size_t)g_W * g_H, 0xFF000000u);
            if (SUCCEEDED(wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(cv, sw, sh, WICBitmapInterpolationModeFant))) {
                int ox = ((int)sw - g_W) / 2, oy = ((int)sh - g_H) / 2;   // negative = black border, positive = cropped
                int cx0 = std::max(0, ox), cy0 = std::max(0, oy), dx0 = std::max(0, -ox), dy0 = std::max(0, -oy);
                int cw = std::min((int)sw - cx0, g_W - dx0), ch = std::min((int)sh - cy0, g_H - dy0);
                if (cw > 0 && ch > 0) {
                    std::vector<unsigned> tmp((size_t)cw * ch); WICRect r = { cx0, cy0, cw, ch };
                    if (SUCCEEDED(sc->CopyPixels(&r, cw * 4, (UINT)(tmp.size() * 4), (BYTE*)tmp.data()))) {
                        for (int y = 0; y < ch; y++) memcpy(&px[(size_t)(dy0 + y) * g_W + dx0], &tmp[(size_t)y * cw], (size_t)cw * 4);
                        ok = true;
                    }
                }
            }
        }
    }
    Rel(sc); Rel(cv); Rel(fr); Rel(dec); Rel(wic);
    return ok && PresentPx(px.data());
}

#include "format.h"
#include "scene.h"

// ---- video -------------------------------------------------------------------------------------------------------------------
struct Notify : IMFMediaEngineNotify {
    STDMETHODIMP QueryInterface(REFIID r, void** o) override {
        if (r == IID_IUnknown || r == __uuidof(IMFMediaEngineNotify)) { *o = static_cast<IMFMediaEngineNotify*>(this); return S_OK; }
        *o = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP EventNotify(DWORD ev, DWORD_PTR p1, DWORD p2) override { PostMessageW(g_msg, WM_ENGINE, ev, (LPARAM)p1); (void)p2; return S_OK; }
} g_notify;

void StopEngine() {
    if (g_playing) { KillTimer(g_msg, kFrame); g_playing = false; }
    if (g_eng) { g_eng->Shutdown(); Rel(g_eng); }
    g_vw = g_vh = 0; g_wlReady = false;
    if (g_vis && g_sc) { g_vis->SetContent(g_sc); g_dc->Commit(); }   // back to our own picture (an image)
}

bool StartEngine() {
    if (g_eng) return true;
    if (!g_mfStarted) { if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return false; g_mfStarted = true; }
    IMFMediaEngineClassFactory* cf = nullptr; IMFAttributes* at = nullptr; IMFMediaEngine* e = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&cf));
    if (SUCCEEDED(hr)) hr = MFCreateAttributes(&at, 4);
    if (SUCCEEDED(hr)) {
        at->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, g_mgr);
        at->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, &g_notify);
        at->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
        hr = cf->CreateInstance(0, at, &e);
    }
    if (SUCCEEDED(hr)) hr = e->QueryInterface(IID_PPV_ARGS(&g_eng));
    Rel(e); Rel(at); Rel(cf);
    if (FAILED(hr)) { Log(L"media engine", hr); g_eng = nullptr; return false; }
    g_wl = false; g_wlReady = false;
    if (g_wlTry && g_dc) { hr = g_eng->EnableWindowlessSwapchainMode(TRUE); g_wl = SUCCEEDED(hr); if (FAILED(hr)) Log(L"windowless mode not available", hr); }
    g_eng->SetLoop(TRUE);
    g_eng->SetPreload(MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC);
    return true;
}

// Muted is not the same as off: the engine still decodes and renders the audio track. At volume 0 the audio streams are switched off.
void DropAudio() {
    if (!g_eng || g_cfg.volume > 0) return;
    DWORD n = 0; if (FAILED(g_eng->GetNumberOfStreams(&n))) return;
    for (DWORD i = 0; i < n; i++) {
        PROPVARIANT pv; PropVariantInit(&pv);
        if (SUCCEEDED(g_eng->GetStreamAttribute(i, MF_MT_MAJOR_TYPE, &pv))) {
            if (pv.vt == VT_CLSID && pv.puuid && *pv.puuid == MFMediaType_Audio) { g_eng->SetStreamSelection(i, FALSE); Log(L"audio stream off", (HRESULT)i); }
            PropVariantClear(&pv);
        }
    }
}

void ApplyAudio() { if (g_eng) { g_eng->SetMuted(g_cfg.volume == 0); g_eng->SetVolume(g_cfg.volume / 100.0); } }

bool WantPlay() { return !(g_cover && g_cfg.pauseFs) && !(g_battery && g_cfg.pauseBat) && !g_displayOff; }

void ApplyPlay() {   // pausing stops decoding and the 60 Hz timer: the last frame stays on screen
    if (!g_eng || !g_vw) return;
    bool want = WantPlay();
    if (want != g_playing) Log(want ? L"play" : L"pause", (HRESULT)(g_cover | g_battery << 1 | g_displayOff << 2));
    if (want && !g_playing) { g_eng->Play(); if (!g_wl) SetTimer(g_msg, kFrame, 10, nullptr); g_playing = true; }
    else if (!want && g_playing) { g_eng->Pause(); if (!g_wl) KillTimer(g_msg, kFrame); g_playing = false; }
}

void VideoRects(MFVideoNormalizedRect& src, RECT& dst) {
    src = { 0.f, 0.f, 1.f, 1.f }; dst = { 0, 0, g_W, g_H };
    if (!g_vw || !g_vh || g_H <= 0) return;
    double va = (double)g_vw / g_vh, sa = (double)g_W / g_H;
    if (g_cfg.fit == 0) {   // fill: crop the video to the screen's shape
        if (va > sa) { float c = (float)((1.0 - sa / va) / 2.0); src.left = c; src.right = 1.f - c; }
        else { float c = (float)((1.0 - va / sa) / 2.0); src.top = c; src.bottom = 1.f - c; }
    } else if (g_cfg.fit == 1) {   // fit: black bars
        if (va > sa) { int h = (int)(g_W / va); dst.top = (g_H - h) / 2; dst.bottom = dst.top + h; }
        else { int w = (int)(g_H * va); dst.left = (g_W - w) / 2; dst.right = dst.left + w; }
    }
}

void UpdateStream() {   // windowless mode: tell the engine where the picture goes
    if (!g_eng || !g_wl) return;
    MFVideoNormalizedRect s; RECT d; VideoRects(s, d); MFARGB black = { 0, 0, 0, 255 };
    g_eng->UpdateVideoStream(&s, &d, &black);
}

void Tick() {
    if (!g_eng || !g_sc || !g_vw) return;
    LONGLONG pts = 0;
    if (g_eng->OnVideoStreamTick(&pts) != S_OK) return;
    ID3D11Texture2D* bb = nullptr;
    if (FAILED(g_sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return;
    MFVideoNormalizedRect src; RECT dst; VideoRects(src, dst);
    MFARGB black = { 0, 0, 0, 255 };
    HRESULT hr = g_eng->TransferVideoFrame(bb, &src, &dst, &black);
    bb->Release();
    if (FAILED(hr)) return;
    g_sc->Present(0, 0);
    { static int n = 0; if (n++ == 0) Log(L"first frame"); }
    if (!g_shown) ShowWall(true);   // first picture is there: only now the window appears, so there is never a black flash
}

void OpenVideo(const Src& s) {
    if (!StartEngine()) { g_failed = true; return; }
    g_vw = g_vh = 0;
    if (g_playing) { KillTimer(g_msg, kFrame); g_playing = false; }
    wchar_t url[2048]; DWORD n = 2048;
    if (FAILED(UrlCreateFromPathW(s.path.c_str(), url, &n, 0))) wcscpy(url, s.path.c_str());
    BSTR b = SysAllocString(url); g_eng->SetSource(b); SysFreeString(b);
    ApplyAudio();
    g_eng->Load();
}

bool HookSurface() {   // windowless: put the engine's own swap chain into our visual (again after the engine replaces it)
    HANDLE sh = nullptr; IUnknown* surf = nullptr;
    HRESULT hr = g_eng->GetVideoSwapchainHandle(&sh);
    if (SUCCEEDED(hr) && sh) hr = g_dc->CreateSurfaceFromHandle(sh, &surf); else if (SUCCEEDED(hr)) hr = E_FAIL;
    bool ok = SUCCEEDED(hr) && g_vis;
    if (ok) { g_wlReady = true; g_vis->SetContent(surf); g_dc->Commit(); Log(L"windowless video surface"); }
    else Log(L"windowless failed", hr);
    Rel(surf);
    return ok;
}

void LogStats() {   // frames drawn and dropped by the engine since the last call
    static unsigned long long r0 = 0, d0 = 0; static void* last = nullptr;
    if (!g_eng || !g_playing || !wh::S().Int(L"Wallpaper.Debug", 0)) return;   // hidden switch: frame statistics in the log
    if (last != (void*)g_eng) { last = g_eng; r0 = d0 = 0; }
    auto get = [&](MF_MEDIA_ENGINE_STATISTIC id) { PROPVARIANT pv; PropVariantInit(&pv); unsigned long long v = 0; if (SUCCEEDED(g_eng->GetStatistics(id, &pv))) v = pv.vt == VT_UI8 ? pv.uhVal.QuadPart : pv.vt == VT_I8 ? (unsigned long long)pv.hVal.QuadPart : pv.ulVal; PropVariantClear(&pv); return v; };
    unsigned long long r = get(MF_MEDIA_ENGINE_STATISTIC_FRAMES_RENDERED), d = get(MF_MEDIA_ENGINE_STATISTIC_FRAMES_DROPPED);
    Log((L"frames rendered +" + std::to_wstring(r - r0) + L" dropped +" + std::to_wstring(d - d0) + L" (per 5 s)").c_str());
    r0 = r; d0 = d;
}

void OnEngine(DWORD ev, LPARAM p1) {
    if (!g_eng) return;
    { static int n = 0; if (ev != MF_MEDIA_ENGINE_EVENT_TIMEUPDATE && n++ < 40) Log(L"engine event", (HRESULT)ev); }
    if (ev == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA || ev == MF_MEDIA_ENGINE_EVENT_CANPLAY || ev == MF_MEDIA_ENGINE_EVENT_LOADEDDATA) {
        DWORD w = 0, h = 0;
        if (!g_vw && SUCCEEDED(g_eng->GetNativeVideoSize(&w, &h)) && w && h) { g_vw = (int)w; g_vh = (int)h; }
        { static int n = 0; if (n++ < 4) Log((L"video " + std::to_wstring(g_vw) + L"x" + std::to_wstring(g_vh) + L" cover=" + std::to_wstring(g_cover) + L" battery=" + std::to_wstring(g_battery) + L" off=" + std::to_wstring(g_displayOff)).c_str()); }
        { static void* last = nullptr; if (last != (void*)g_eng) { last = (void*)g_eng; DropAudio(); } }
        if (g_vw && g_wl && !g_wlReady) {
            UpdateStream();
            if (!HookSurface()) {   // the engine cannot do this here: play the old way, one frame at a time
                g_wlTry = false; Src s = g_src; StopEngine(); OpenVideo(s); return;
            }
        }
        if (g_vw) ApplyPlay();
    } else if (ev == MF_MEDIA_ENGINE_EVENT_FORMATCHANGE) {
        if (g_wl && g_wlReady) { UpdateStream(); HookSurface(); }
    } else if (ev == MF_MEDIA_ENGINE_EVENT_ENDED) {
        if (g_playing) { g_eng->SetCurrentTime(0); g_eng->Play(); }
    } else if (ev == MF_MEDIA_ENGINE_EVENT_PLAYING || ev == MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY) {
        SetTimer(g_msg, kTrim, 2500, nullptr);
        if (g_wlReady && !g_shown) ShowWall(true);
    } else if (ev == MF_MEDIA_ENGINE_EVENT_ERROR) {
        Log(L"video error, showing the preview", (HRESULT)p1);
        std::wstring pv = g_src.preview; StopEngine();
        g_failed = true;
        if (!pv.empty() && DrawImage(pv)) { ShowWall(true); g_failed = false; }
    }
}

void BootDone() { if (g_boost) { g_boost = false; SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS); } }

// one line in the log the first time a picture is on screen: where the start-up time went
void Ready(ULONGLONG drawStart) {
    static bool done = false;
    BootDone();
    if (done) return; done = true;
    wchar_t b[200]; swprintf(b, 200, L"picture on screen %d ms after the process started (graphics %d, desktop %d, picture %d)", SinceStart(), g_msGpu, g_msAttach, (int)(GetTickCount64() - drawStart));
    Log(b);
}

// ---- choosing what to show ---------------------------------------------------------------------------------------------------------
void Apply(bool force) {
    if (!force && g_cfg.engine && !g_failed && !g_engCfg.empty()) {   // cheap check first: has Wallpaper Engine's config been written since?
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(g_engCfg.c_str(), GetFileExInfoStandard, &fa) && CompareFileTime(&fa.ftLastWriteTime, &g_engCfgTime) == 0) return;
    }
    Src s = Resolve();
    std::wstring key = std::to_wstring((int)s.kind) + L"|" + s.path + L"|" + std::to_wstring(g_cfg.fit) + L"|" + std::to_wstring(g_W) + L"x" + std::to_wstring(g_H);
    if (!force && key == g_srcKey) return;
    g_srcKey = key; g_src = s; g_failed = false; g_drawn = false; ClearClocks();
    Log((L"source: " + std::to_wstring((int)s.kind) + L" " + s.path).c_str());
    if (!g_win || !g_sc) return;
    if (s.kind == K_NONE) { StopEngine(); ShowWall(false); return; }   // nothing we can play: leave the desktop to Windows or Wallpaper Engine
    wh::SetWsCap(s.kind == K_VIDEO ? 40 : 20);   // a picture needs no decoder: a tighter ceiling
    ULONGLONG a0 = GetTickCount64();
    if (s.kind == K_SCENE) {
        StopEngine();
        if (DrawScene(s.path) || (!s.preview.empty() && DrawImage(s.preview))) { g_drawn = true; ShowWall(true); Ready(a0); } else { ShowWall(false); g_failed = true; }
        return;
    }
    if (s.kind == K_IMAGE) {
        StopEngine();
        if (DrawImage(s.path)) { g_drawn = true; ShowWall(true); Ready(a0); } else { ShowWall(false); g_failed = true; }
        return;
    }
    DeleteFileW(wh::Backdrop::Path().c_str());   // shortcut: no soft picture of a video, the widgets are see-through black on it; copy a frame now and then when that is wanted
    OpenVideo(s);
}

// ---- pausing ------------------------------------------------------------------------------------------------------------------------
void UpdateCover() {
    bool c = false;
    HWND fg = GetForegroundWindow();
    if (fg && fg != g_win && IsWindowVisible(fg) && !IsIconic(fg)) {
        wchar_t cls[64] = L""; GetClassNameW(fg, cls, 64);
        static const wchar_t* skip[] = { L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"SHELLDLL_DefView", L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow", L"NotifyIconOverflowWindow", L"TopLevelWindowForOverflowXamlIsland" };
        bool sk = false; for (auto* x : skip) if (!wcscmp(cls, x)) sk = true;
        DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
        if (!sk && pid != GetCurrentProcessId()) {
            RECT r; GetWindowRect(fg, &r);
            RECT ix; IntersectRect(&ix, &r, &g_mon);
            double area = (double)(ix.right - ix.left) * (ix.bottom - ix.top), full = (double)g_W * g_H;
            c = full > 0 && (area >= full * 0.9 || (IsZoomed(fg) && area >= full * 0.75));
        }
    }
    if (c != g_cover) { g_cover = c; ApplyPlay(); }
}

void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG idObj, LONG, DWORD, DWORD) {
    if (ev == EVENT_OBJECT_LOCATIONCHANGE && (idObj != OBJID_WINDOW || h != GetForegroundWindow())) return;
    UpdateCover();
}

int g_shellTry = 0;

// The driver can reset the GPU (a TDR): every texture, swap chain and the video decoder are gone and the wallpaper stays black until all of it is made again.
void RecoverGpu() {
    Log(L"graphics device lost: rebuilding", g_dev ? g_dev->GetDeviceRemovedReason() : E_FAIL);
    StopEngine(); ClearClocks();
    Rel(g_sc); Rel(g_vis); Rel(g_tg); Rel(g_dc); Rel(g_mgr); Rel(g_ctx); Rel(g_dev);
    if (g_win && IsWindow(g_win)) DestroyWindow(g_win);
    g_win = nullptr; g_shown = false; g_drawn = false; g_srcKey.clear();
    if (!InitGpu() || !MakeSwapChain()) return;   // the next check tries again
    if (Attach()) { g_winNew = false; Apply(true); }
}

LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_tbCreated && m) { g_shellTry = 0; SetTimer(h, kShell, 150, nullptr); return 0; }   // the later tries below catch a desktop that is not finished yet
    switch (m) {
        case WM_ENGINE: OnEngine((DWORD)w, l); return 0;
        case WM_TIMER:
            if (w == kTrim) {   // the decoder and driver pages are only needed while a frame is made: hand them back, also right after loading (that is the peak)
                static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
                if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
                SetTimer(h, kTrim, 8000, nullptr);
            }
            else if (w == kFrame) Tick();
            else if (w == kClock) UpdateClocks();
            else if (w == kShell) {   // Explorer restarted: put the wallpaper back at once, and look again a few times while it settles
                if (Attach()) AfterAttach();   // the same picture again: not drawn a second time
                if (g_win && IsWindow(g_win)) ShowWindow(g_win, g_shown ? SW_SHOWNOACTIVATE : SW_HIDE);
                Zorder();
                static const UINT next[] = { 1500, 4000, 9000 };
                if (g_shellTry < 3) SetTimer(h, kShell, next[g_shellTry++], nullptr); else KillTimer(h, kShell);
            }
            else if (w == kCheck) {
                static int n = 0; n++;
                if (n >= 8) BootDone();   // never stays boosted, whatever happened
                if (!g_dev || FAILED(g_dev->GetDeviceRemovedReason())) { RecoverGpu(); return 0; }
                if (!g_win || !IsWindow(g_win) || !g_prog || !IsWindow(g_prog) || GetParent(g_win) != g_prog) { if (Attach()) { AfterAttach(); SetTimer(h, kCheck, 5000, nullptr); } }   // every quarter second while Explorer starts up, then every 5 s
                else if (n % 10 == 0) Zorder();
                if (n % 2 == 0 && g_win) Apply(false);   // Wallpaper Engine's config changed: another wallpaper
                if (n % 5 == 0) UpdateCover();
                LogStats();
            }
            return 0;
        case WM_DISPLAYCHANGE:
            Layout(); if (g_sc) { g_sc->ResizeBuffers(0, g_W, g_H, DXGI_FORMAT_UNKNOWN, 0); } Apply(true); UpdateStream(); return 0;
        case WM_POWERBROADCAST:
            if (w == PBT_POWERSETTINGCHANGE) {
                auto* ps = (POWERBROADCAST_SETTING*)l;
                static const GUID acdc = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48 } };
                static const GUID disp = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
                if (ps->DataLength >= 4) {
                    DWORD v = *(DWORD*)ps->Data;
                    if (ps->PowerSetting == acdc) g_battery = v == 1;
                    else if (ps->PowerSetting == disp) g_displayOff = v == 0;
                    ApplyPlay();
                }
            }
            return TRUE;
        default:
    }
    return DefWindowProcW(h, m, w, l);
}

bool Init() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LoadCfg();
    WNDCLASSW wc = {}; wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = WallProc; wc.lpszClassName = kWinClass; RegisterClassW(&wc);
    wc.lpfnWndProc = MsgProc; wc.lpszClassName = kMsgClass; RegisterClassW(&wc);
    g_msg = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kMsgClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);   // top-level but hidden: it gets display and power messages
    if (!g_msg) return false;
    g_tbCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS); g_boost = true;   // the desktop waits for this at logon: back to normal once the picture is up
    ULONGLONG t1 = GetTickCount64();
    if (!InitGpu()) return false;
    Layout(); MakeSwapChain();
    g_msGpu = (int)(GetTickCount64() - t1);
    SYSTEM_POWER_STATUS sp; if (GetSystemPowerStatus(&sp)) g_battery = sp.ACLineStatus == 0;
    static const GUID acdc = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48 } };
    static const GUID disp = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
    g_pn[0] = RegisterPowerSettingNotification(g_msg, &acdc, DEVICE_NOTIFY_WINDOW_HANDLE);
    g_pn[1] = RegisterPowerSettingNotification(g_msg, &disp, DEVICE_NOTIFY_WINDOW_HANDLE);
    g_hooks[0] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_hooks[1] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    g_hooks[2] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    t1 = GetTickCount64();
    bool att = Attach(); g_msAttach = (int)(GetTickCount64() - t1);
    SetTimer(g_msg, kCheck, att ? 5000 : 250, nullptr);   // no desktop yet (we start before Explorer at logon): look every quarter second
    if (g_win) { g_winNew = false; Apply(true); UpdateCover(); }
    return true;
}

void SettingsChanged() { LoadCfg(); ApplyAudio(); Apply(true); UpdateStream(); ApplyPlay(); }

void Uninit() {
    for (auto& h : g_hooks) if (h) UnhookWinEvent(h);
    for (auto& p : g_pn) if (p) UnregisterPowerSettingNotification(p);
    KillTimer(g_msg, kFrame); KillTimer(g_msg, kCheck);
    if (g_win) DestroyWindow(g_win);
    if (g_msg) DestroyWindow(g_msg);
    // no engine shutdown, no MFShutdown: they can block for seconds and the process is about to end, Windows frees everything
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-wallpaper", cb);
}
