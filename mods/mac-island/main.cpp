// ==WindhawkMod==
// @id              mac-island
// @name            macOS Dynamic Island
// @description     A pill at the top of the screen: now playing with album art and controls, clock, system stats, volume and charger pop-ups.
// @version         2.0.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Pill:
  - Size: medium
    $name: Size
    $options:
      - small: Small
      - medium: Medium
      - large: Large
  - Width: 140
    $name: Width (px)
  - Height: 34
    $name: Height (px)
  - OpenWidth: 680
    $name: Open width (px)
  - OpenHeight: 276
    $name: Open height (px)
  - Style: notch
    $name: Shape
    $options:
      - notch: Notch (attached to the top edge)
      - floating: Floating pill
  - TopMargin: 6
    $name: Gap to the top edge (px)
- Behavior:
  - AlwaysVisible: true
    $name: Always show the small pill
    $description: Off hides the pill above the screen until the cursor touches the top edge.
  - ExpandOnHover: true
    $name: Grow when the cursor is on the pill
  - PopOnCharger: true
    $name: Pop-up when the charger is plugged in or out
  - PopOnVolume: true
    $name: Pop-up when the volume changes
  - PopOnTrack: true
    $name: Pop-up when the song changes
  - ScrollVolume: true
    $name: Scroll on the small pill to change the volume
    $description: When the pill is open, scrolling flips between its pages (music, clock, system, volume).
  - HideInFullscreen: true
    $name: Hide in fullscreen apps and games
- Content:
  - ShowBattery: true
    $name: Show battery
  - Use24h: true
    $name: 24-hour clock
  - ShowApp: true
    $name: Show the active app name
*/
// ==/WindhawkModSettings==

#include "../../sdk/whlite_sdk.h"
#include "../../sdk/gfx.h"
#include "../../sdk/popup.h"
#include "../../sdk/media.h"

#include <windowsx.h>
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <iphlpapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

using gfx::F;

namespace {

constexpr const wchar_t* kClass = L"whlite_mac_island";
constexpr UINT_PTR kFrame = 1, kPoll = 2;
gfx::Pacer g_pacer;   // one frame per display refresh while something moves
constexpr int kPages = 4;   // 0 home, 1 music, 2 system, 3 volume

struct Preset { int w, h, ew, eh; };
constexpr Preset kPreset[3] = { { 120, 30, 540, 206 }, { 140, 34, 680, 276 }, { 160, 38, 760, 320 } };   // small / medium / large; the sliders hold these values after a size is picked

struct Cfg {
    int w = 140, h = 34, ew = 680, eh = 256, margin = 6;
    float scale = 0.72f; int level = 1;
    bool notch = true, always = true, expand = true, charger = true, volume = true, track = true, scrollVol = true, hideFs = true, battery = true, h24 = true, app = true;
} g_cfg;
D2D1_COLOR_F Ink(float a) { return wh::SkinInk(a); }   // text and signs

// ---- now playing (Windows media session: Spotify, browsers, players ...) ------------------------------------------------------
// A worker thread talks to the WinRT session manager; the UI thread only copies the finished state.
struct Media {
    std::wstring title, artist;
    bool has = false, playing = false;
    double pos = 0, dur = 0;
    ULONGLONG tick = 0;     // when pos was valid
    IWICBitmap* art = nullptr;
    float ar = 0.4f, ag = 0.6f, ab = 1.f;   // accent colour from the cover
    int gen = 0;            // bumps when the cover changes
} g_m;
CRITICAL_SECTION g_mcs;
std::atomic<int> g_cmd{ 0 };            // 1 previous, 2 play/pause, 3 next
std::atomic<double> g_seekTo{ -1.0 };
std::atomic<bool> g_stopMedia{ false };
HANDLE g_mediaThread;
HANDLE g_wake;   // set by the media session events and by button presses; the worker sleeps until then

IWICBitmap* DecodeCover(const std::vector<uint8_t>& buf, float& r, float& g, float& b) {
    IWICBitmap* out = nullptr;
    IWICStream* st = nullptr; IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICBitmapScaler* sc = nullptr;
    if (SUCCEEDED(F().wic->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)buf.data(), (DWORD)buf.size())) &&
        SUCCEEDED(F().wic->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr)) &&
        SUCCEEDED(F().wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, 160, 160, WICBitmapInterpolationModeFant))) {
        out = gfx::WicPremultiplied(sc);
    }
    if (sc) sc->Release(); if (fr) fr->Release(); if (dec) dec->Release(); if (st) st->Release();
    if (out) {   // average colour, pushed up in brightness so it reads on black
        std::vector<uint8_t> px(160 * 160 * 4);
        if (SUCCEEDED(out->CopyPixels(nullptr, 160 * 4, (UINT)px.size(), px.data()))) {
            double sr = 0, sg = 0, sb = 0; int n = 0;
            for (size_t i = 0; i < px.size(); i += 16) { sb += px[i]; sg += px[i + 1]; sr += px[i + 2]; n++; }
            if (n) { r = (float)(sr / n / 255.0); g = (float)(sg / n / 255.0); b = (float)(sb / n / 255.0); float m = std::max({ r, g, b, 0.01f }); float k = 0.85f / m; r = std::min(1.f, r * k); g = std::min(1.f, g * k); b = std::min(1.f, b * k); }
        }
    }
    return out;
}

DWORD WINAPI MediaThread(LPVOID) {
    using namespace winrt::Windows::Media::Control;
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) { return 0; }
    GlobalSystemMediaTransportControlsSessionManager mgr{ nullptr };
    try { mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get(); } catch (...) { return 0; }
    std::wstring lastKey, curId;
    GlobalSystemMediaTransportControlsSession cur{ nullptr };
    winrt::event_token t1{}, t2{}, t3{};
    auto wake = [](auto&&, auto&&) { SetEvent(g_wake); };
    auto sub = [&](GlobalSystemMediaTransportControlsSession ses) {   // react to changes instead of polling
        if (cur) { try { cur.MediaPropertiesChanged(t1); cur.PlaybackInfoChanged(t2); cur.TimelinePropertiesChanged(t3); } catch (...) {} }
        cur = ses;
        if (cur) { t1 = cur.MediaPropertiesChanged(wake); t2 = cur.PlaybackInfoChanged(wake); t3 = cur.TimelinePropertiesChanged(wake); }
    };
    auto mgrTok = mgr.CurrentSessionChanged(wake);
    while (!g_stopMedia) {
        bool force = true;
        try {
            auto ses = mgr.GetCurrentSession();
            std::wstring id = ses ? std::wstring(ses.SourceAppUserModelId().c_str()) : std::wstring();
            if (id != curId || (bool)ses != (bool)cur) { curId = id; sub(ses); }
            if (ses) {
                int cmd = g_cmd.exchange(0);
                if (cmd == 1) { ses.TrySkipPreviousAsync(); force = true; }
                else if (cmd == 2) { ses.TryTogglePlayPauseAsync(); force = true; }
                else if (cmd == 3) { ses.TrySkipNextAsync(); force = true; }
                double sk = g_seekTo.exchange(-1.0);
                if (sk >= 0) { ses.TryChangePlaybackPositionAsync((int64_t)(sk * 1e7)); force = true; }
            }
            if (force) {
                if (!ses) {
                    EnterCriticalSection(&g_mcs); g_m.has = false; g_m.playing = false; LeaveCriticalSection(&g_mcs);
                } else {
                    auto props = ses.TryGetMediaPropertiesAsync().get();
                    auto info = ses.GetPlaybackInfo();
                    auto tl = ses.GetTimelineProperties();
                    bool playing = info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    double start = tl.StartTime().count() / 1e7, end = tl.EndTime().count() / 1e7;
                    double dur = std::max(0.0, end - start), pos = tl.Position().count() / 1e7 - start;
                    if (playing) pos += std::max(0.0, std::chrono::duration<double>(winrt::clock::now() - tl.LastUpdatedTime()).count());
                    if (dur > 0) pos = std::min(pos, dur);
                    std::wstring title = props.Title().c_str(), artist = props.Artist().c_str();
                    std::wstring key = title + L"\x1" + artist;
                    IWICBitmap* art = nullptr; float ar = 0.4f, ag = 0.6f, ab = 1.f; bool newArt = false;
                    if (key != lastKey) {
                        lastKey = key; newArt = true;
                        try {
                            auto ref = props.Thumbnail();
                            if (ref) {
                                auto stream = ref.OpenReadAsync().get();
                                uint32_t size = (uint32_t)stream.Size();
                                if (size > 0 && size < 8u * 1024 * 1024) {
                                    winrt::Windows::Storage::Streams::DataReader rd(stream);
                                    rd.LoadAsync(size).get();
                                    std::vector<uint8_t> buf(size);
                                    rd.ReadBytes(buf);
                                    art = DecodeCover(buf, ar, ag, ab);
                                }
                            }
                        } catch (...) {}
                    }
                    EnterCriticalSection(&g_mcs);
                    g_m.has = !title.empty() || !artist.empty();
                    g_m.title = title; g_m.artist = artist; g_m.playing = playing; g_m.pos = pos; g_m.dur = dur; g_m.tick = gfx::Ms();
                    if (newArt) { if (g_m.art) g_m.art->Release(); g_m.art = art; g_m.ar = ar; g_m.ag = ag; g_m.ab = ab; g_m.gen++; }
                    LeaveCriticalSection(&g_mcs);
                }
            }
        } catch (...) {}
        WaitForSingleObject(g_wake, 2500);
        if (!g_stopMedia) Sleep(60);   // let a burst of events settle into one refresh
    }
    try { mgr.CurrentSessionChanged(mgrTok); sub(nullptr); } catch (...) {}
    return 0;
}

// UI-side copy
struct View {
    std::wstring title, artist;
    bool has = false, playing = false;
    double pos = 0, dur = 0;
    ULONGLONG tick = 0;
    ID2D1Bitmap* art = nullptr;
    IWICBitmap* artWic = nullptr;
    int gen = -1;
    float ar = 0.4f, ag = 0.6f, ab = 1.f;
} g_v;

HWND g_win;
gfx::Surface g_surf; wh::Glass g_behind;
RECT g_mon;
int g_surfW, g_surfH;
float g_dpi = 1.f;
float g_peek, g_peekT = 1.f, g_peekV;   // 0 hidden above the screen, 1 shown
float g_grow, g_growT, g_growV;         // 0 compact, 1 expanded
float g_evW, g_evV;                     // extra width of the compact pill (px)
bool g_ticking, g_slowTimer;
int g_page;
float g_pageAnim, g_pageV;      // the page you are on, where the picture is while it slides, and how fast
float g_scroll;
bool g_dragVol, g_dragSeek;
RECT g_gear, g_volRect, g_seekRect, g_muteRect, g_dot[kPages], g_btn[4];
float g_cpu, g_ram, g_disk;
double g_netDown, g_netUp;
ULONGLONG g_statTick;
ULARGE_INTEGER g_prevIdle, g_prevKernel, g_prevUser;
DWORD g_prevIn, g_prevOut;
ULONGLONG g_last, g_showUntil;
bool g_hidden, g_tracking, g_clickOpen;   // g_clickOpen: opened by a click while hover-expand is off
int g_acKnown = -1, g_tick;
float g_volKnown = -1.f; int g_muteKnown = -1;
std::wstring g_app, g_event;
std::wstring g_lastTrackKey;
HWND g_lastFg;
IDWriteTextFormat *g_huge, *g_title, *g_small, *g_tiny, *g_icon, *g_fl, *g_clk;
RECT g_tile[8];
IAudioEndpointVolume* g_vol;
ID2D1StrokeStyle* g_round;

enum { B_NONE, B_PREV, B_PLAY, B_NEXT };

float Px(float v) { return v * g_dpi; }
float Ease(float t) { return t * t * (3.f - 2.f * t); }

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.w = std::clamp(s.Int(L"Pill.Width", 140), 80, 500);
    g_cfg.h = std::clamp(s.Int(L"Pill.Height", 34), 20, 80);
    {   // size: small shows less than medium, medium less than large
        std::wstring z = s.Str(L"Pill.Size", L"medium");
        g_cfg.level = z == L"small" ? 0 : z == L"large" ? 2 : 1;
        static const float sc[3] = { 0.74f, 0.78f, 0.88f };
        g_cfg.scale = sc[g_cfg.level];
        g_cfg.ew = std::clamp(s.Int(L"Pill.OpenWidth", kPreset[g_cfg.level].ew), 400, 900);
        g_cfg.eh = std::clamp(s.Int(L"Pill.OpenHeight", kPreset[g_cfg.level].eh), 160, 340);
    }
    g_cfg.notch = s.Str(L"Pill.Style", L"notch") != L"floating";
    g_cfg.margin = g_cfg.notch ? 0 : std::clamp(s.Int(L"Pill.TopMargin", 6), 0, 60);
    
    g_cfg.always = s.Bool(L"Behavior.AlwaysVisible", true);
    g_cfg.expand = s.Bool(L"Behavior.ExpandOnHover", true);
    g_cfg.charger = s.Bool(L"Behavior.PopOnCharger", true);
    g_cfg.volume = s.Bool(L"Behavior.PopOnVolume", true);
    g_cfg.track = s.Bool(L"Behavior.PopOnTrack", true);
    g_cfg.scrollVol = s.Bool(L"Behavior.ScrollVolume", true);
    g_cfg.hideFs = s.Bool(L"Behavior.HideInFullscreen", true);
    g_cfg.battery = s.Bool(L"Content.ShowBattery", true);
    g_cfg.h24 = s.Bool(L"Content.Use24h", true);
    g_cfg.app = s.Bool(L"Content.ShowApp", true);
}

void Fonts() {
    for (auto* f : { &g_huge, &g_title, &g_small, &g_tiny, &g_icon, &g_fl, &g_clk }) if (*f) { (*f)->Release(); *f = nullptr; }
    g_huge = gfx::Font(L"Segoe UI Variable Display", Px(46.f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_title = gfx::Font(L"Segoe UI Variable Display", Px(17.f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_small = gfx::Font(L"Segoe UI Variable Text", Px(13.f), DWRITE_FONT_WEIGHT_NORMAL);
    g_tiny = gfx::Font(L"Segoe UI Variable Text", Px(11.5f), DWRITE_FONT_WEIGHT_MEDIUM);
    g_icon = gfx::Font(L"Segoe UI Symbol", Px(16.f), DWRITE_FONT_WEIGHT_NORMAL);
    g_fl = gfx::Font(L"Segoe Fluent Icons", Px(18.f), DWRITE_FONT_WEIGHT_NORMAL);
    g_clk = gfx::Font(L"Segoe UI Variable Text", Px(16.f) / std::max(0.01f, g_cfg.scale) * std::min(1.f, g_cfg.scale + 0.12f), DWRITE_FONT_WEIGHT_NORMAL);   // compact clock: readable at every size
    for (auto* f : { &g_huge, &g_title, &g_small, &g_tiny, &g_icon, &g_fl, &g_clk }) if (*f) {
        (*f)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ell = nullptr;
        if (SUCCEEDED(F().dw->CreateEllipsisTrimmingSign(*f, &ell))) { DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; (*f)->SetTrimming(&tr, ell); ell->Release(); }
    }
}

void Place() {
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_mon = mi.rcMonitor;
    g_dpi = GetDpiForWindow(g_win) / 96.f * g_cfg.scale;
    int w = (int)Px((float)g_cfg.ew + 60.f), h = (int)Px((float)(g_cfg.eh + g_cfg.margin + 24));
    if (w != g_surfW || h != g_surfH) {
        g_surfW = w; g_surfH = h;
        if (g_surf.W()) g_surf.Resize(w, h); else g_surf.Create(g_win, w, h);
        Fonts();
    }
    SetWindowPos(g_win, HWND_TOPMOST, g_mon.left + (g_mon.right - g_mon.left - w) / 2, g_mon.top, w, h, SWP_NOACTIVATE);
}

float TextW(IDWriteTextFormat* f, const std::wstring& s) {
    IDWriteTextLayout* tl = nullptr; float w = 0;
    if (SUCCEEDED(F().dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4000.f, 100.f, &tl))) { DWRITE_TEXT_METRICS m; tl->GetMetrics(&m); w = m.widthIncludingTrailingWhitespace; tl->Release(); }
    return w;
}

struct Shape { float l, t, r, b, rad; };
Shape Geo() {
    float e = Ease(g_grow);
    float w = Px((float)g_cfg.w + g_evW) + (Px((float)g_cfg.ew) - Px((float)g_cfg.w + g_evW)) * e;
    if (w < Px((float)g_cfg.w)) w = Px((float)g_cfg.w);
    float h = Px((float)g_cfg.h) + (Px((float)g_cfg.eh) - Px((float)g_cfg.h)) * e;
    float top = Px((float)g_cfg.margin) - (1.f - Ease(g_peek)) * (h + Px((float)g_cfg.margin) + Px(12.f));
    float cx = g_surfW / 2.f;
    float rad = g_cfg.notch ? Px(13.f + 17.f * e) : std::min(h / 2.f, Px(17.f + 21.f * e));
    return { cx - w / 2.f, top, cx + w / 2.f, top + h, rad };
}

bool EventActive() { return !g_event.empty() && gfx::Ms() < g_showUntil; }
void Pop(const std::wstring& text, int ms) { g_event = text; g_showUntil = gfx::Ms() + ms; }

void PublishMedia();
// Copy what the media thread found; called from the poll timer.
void SyncMedia() {
    EnterCriticalSection(&g_mcs);
    g_v.has = g_m.has; g_v.playing = g_m.playing; g_v.title = g_m.title; g_v.artist = g_m.artist;
    g_v.pos = g_m.pos; g_v.dur = g_m.dur; g_v.tick = g_m.tick;
    if (g_v.gen != g_m.gen) {
        g_v.gen = g_m.gen;
        if (g_v.art) { g_v.art->Release(); g_v.art = nullptr; }
        if (g_v.artWic) { g_v.artWic->Release(); g_v.artWic = nullptr; }
        g_v.artWic = g_m.art; if (g_v.artWic) g_v.artWic->AddRef();
        g_v.ar = g_m.ar; g_v.ag = g_m.ag; g_v.ab = g_m.ab;
    }
    LeaveCriticalSection(&g_mcs);
    std::wstring key = g_v.title + L"\x1" + g_v.artist;
    if (g_v.has && key != g_lastTrackKey) {
        bool first = g_lastTrackKey.empty() && !g_event.size();
        g_lastTrackKey = key;
        if (g_cfg.track && g_v.playing && !first) Pop(g_v.title, 3500);
    }
    PublishMedia();
}

// What plays, for the Dock's music tile: one shared block in memory (title, artist, colour and a 96 px cover), so only this tool talks to
// Windows' media sessions. The Dock gets a message when it changes.
using wh::SharedMedia;
void PublishMedia() {
    static HANDLE fm = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedMedia), L"Local\\whlite-media");
    static SharedMedia* sm = fm ? (SharedMedia*)MapViewOfFile(fm, FILE_MAP_WRITE, 0, 0, sizeof(SharedMedia)) : nullptr;
    static std::wstring lastKey; static int lastGen = -1; static bool lastPlaying, lastHas;
    if (!sm) return;
    std::wstring key = g_v.title + L"\x1" + g_v.artist;
    if (key == lastKey && g_v.gen == lastGen && g_v.playing == lastPlaying && g_v.has == lastHas) return;
    lastKey = key; lastGen = g_v.gen; lastPlaying = g_v.playing; lastHas = g_v.has;
    sm->has = g_v.has; sm->playing = g_v.playing; sm->ar = g_v.ar; sm->ag = g_v.ag; sm->ab = g_v.ab;
    wcsncpy(sm->title, g_v.title.c_str(), 127); sm->title[127] = 0;
    wcsncpy(sm->artist, g_v.artist.c_str(), 127); sm->artist[127] = 0;
    sm->cw = sm->ch = 0;
    IWICBitmapScaler* sc = nullptr;
    if (g_v.artWic && SUCCEEDED(F().wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(g_v.artWic, 96, 96, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(sc->CopyPixels(nullptr, 96 * 4, sizeof(sm->px), sm->px))) sm->cw = sm->ch = 96;
    if (sc) sc->Release();
    sm->seq++; sm->magic = wh::kMediaMagic;
    static UINT msg = RegisterWindowMessageW(L"whlite-media-changed");
    if (HWND dock = FindWindowW(L"whlite_mac_dock", L"Dock")) PostMessageW(dock, msg, 0, 0);
}

double MediaPos() {
    double p = g_v.pos;
    if (g_v.playing) p += (gfx::Ms() - g_v.tick) / 1000.0;
    return g_v.dur > 0 ? std::min(p, g_v.dur) : p;
}

// ---- volume --------------------------------------------------------------------------------------------------------------
bool VolInit() {
    if (g_vol) return true;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) { dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&g_vol); dev->Release(); }
    en->Release();
    return g_vol != nullptr;
}

void PollVolume() {
    if (!VolInit()) return;
    float v = 0; BOOL mute = FALSE;
    if (FAILED(g_vol->GetMasterVolumeLevelScalar(&v)) || FAILED(g_vol->GetMute(&mute))) { g_vol->Release(); g_vol = nullptr; return; }
    if (g_volKnown >= 0 && g_cfg.volume && (fabsf(v - g_volKnown) > 0.004f || mute != g_muteKnown)) {
        wchar_t b[48];
        if (mute) wcscpy(b, wh::Tr(L"Gedempt")); else swprintf(b, 48, L"Volume %d%%", (int)(v * 100.f + 0.5f));
        Pop(b, 1600);
    }
    g_volKnown = v; g_muteKnown = mute;
}

static void Spring(float& x, float& v, float target, float omega, float dt) {
    // exact solution of the critically damped spring over dt: the same motion at 30, 60 or 144 frames a second
    float d = x - target, c = v + omega * d, e = std::exp(-omega * dt);
    x = target + (d + c * dt) * e;
    v = (v - omega * c * dt) * e;
    if (std::fabs(x - target) < 0.0015f && std::fabs(v) < 0.02f) { x = target; v = 0.f; }
}

void SampleStats() {
    ULONGLONG now = gfx::Ms();
    double secs = g_statTick ? (now - g_statTick) / 1000.0 : 0;
    g_statTick = now;
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        ULARGE_INTEGER i = { { fi.dwLowDateTime, fi.dwHighDateTime } }, k = { { fk.dwLowDateTime, fk.dwHighDateTime } }, u = { { fu.dwLowDateTime, fu.dwHighDateTime } };
        if (g_prevKernel.QuadPart) {
            double di = (double)(i.QuadPart - g_prevIdle.QuadPart), dk = (double)(k.QuadPart - g_prevKernel.QuadPart), du = (double)(u.QuadPart - g_prevUser.QuadPart);
            double total = dk + du;
            if (total > 0) g_cpu = (float)std::clamp((total - di) / total, 0.0, 1.0);
        }
        g_prevIdle = i; g_prevKernel = k; g_prevUser = u;
    }
    MEMORYSTATUSEX ms = { sizeof(ms) };
    if (GlobalMemoryStatusEx(&ms)) g_ram = ms.dwMemoryLoad / 100.f;
    ULARGE_INTEGER freeB, totalB, totalFree;
    if (GetDiskFreeSpaceExW(L"C:\\", &freeB, &totalB, &totalFree) && totalB.QuadPart) g_disk = 1.f - (float)((double)freeB.QuadPart / (double)totalB.QuadPart);
    ULONG sz = 0;
    if (GetIfTable(nullptr, &sz, FALSE) == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<char> buf(sz);
        MIB_IFTABLE* tab = (MIB_IFTABLE*)buf.data();
        if (GetIfTable(tab, &sz, FALSE) == NO_ERROR) {
            DWORD in = 0, out = 0;
            for (DWORD n = 0; n < tab->dwNumEntries; n++) {
                auto& r = tab->table[n];
                if (r.dwType == IF_TYPE_SOFTWARE_LOOPBACK || r.dwOperStatus != IF_OPER_STATUS_OPERATIONAL) continue;
                in += r.dwInOctets; out += r.dwOutOctets;
            }
            if (secs > 0 && g_prevIn + g_prevOut) { g_netDown = (DWORD)(in - g_prevIn) / secs; g_netUp = (DWORD)(out - g_prevOut) / secs; }
            g_prevIn = in; g_prevOut = out;
        }
    }
}

std::wstring Rate(double bps) {
    wchar_t b[32];
    if (bps >= 1048576.0) swprintf(b, 32, L"%.1f MB/s", bps / 1048576.0);
    else swprintf(b, 32, L"%d KB/s", (int)(bps / 1024.0));
    return b;
}

std::wstring Clock(double s) {
    int t = (int)(s + 0.5); wchar_t b[16];
    swprintf(b, 16, L"%d:%02d", t / 60, t % 60);
    return b;
}

// ---- drawing helpers -------------------------------------------------------------------------------------------------------
void Text(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, const std::wstring& s, IDWriteTextFormat* f, float x0, float y0, float x1, float y1, float alpha, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
    f->SetTextAlignment(al);
    br->SetColor(Ink(alpha));
    rt->DrawText(s.c_str(), (UINT32)s.size(), f, D2D1::RectF(x0, y0, x1, y1), br);
}

void Bar(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float x0, float x1, float y, float h, float frac, D2D1_COLOR_F col, float a) {
    br->SetColor(Ink(0.16f * a));
    rt->FillRoundedRectangle({ D2D1::RectF(x0, y, x1, y + h), h / 2, h / 2 }, br);
    col.a *= a; br->SetColor(col);
    float w = std::max(h, (x1 - x0) * std::clamp(frac, 0.f, 1.f));
    rt->FillRoundedRectangle({ D2D1::RectF(x0, y, x0 + w, y + h), h / 2, h / 2 }, br);
}

// geometry must come from the factory the render target belongs to
ID2D1Factory* FactoryOf(ID2D1RenderTarget* rt) { ID2D1Factory* f = nullptr; rt->GetFactory(&f); if (f) f->Release(); return f; }

void Poly(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, const D2D1_POINT_2F* p, int n) {
    ID2D1PathGeometry* g = nullptr; ID2D1GeometrySink* sk = nullptr;
    if (FAILED(FactoryOf(rt)->CreatePathGeometry(&g))) return;
    if (SUCCEEDED(g->Open(&sk))) {
        sk->BeginFigure(p[0], D2D1_FIGURE_BEGIN_FILLED);
        sk->AddLines(p + 1, n - 1);
        sk->EndFigure(D2D1_FIGURE_END_CLOSED);
        sk->Close(); sk->Release();
        rt->FillGeometry(g, br);
    }
    g->Release();
}

D2D1_COLOR_F Good(bool ac, int pct) { return ac ? D2D1::ColorF(0.22f, 0.85f, 0.42f) : pct <= 20 ? D2D1::ColorF(1.f, 0.31f, 0.27f) : Ink(0.85f); }
bool g_invert;   // draw a glyph in the colour of the ground, on a filled button
// transport icons, drawn so they stay sharp at any size: kind 0 previous, 1 play, 2 pause, 3 next
void Glyph(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, int kind, float cx, float cy, float s, float a) {
    br->SetColor(g_invert ? wh::SkinInkOut(a) : Ink(a));
    if (kind == 1) { D2D1_POINT_2F p[3] = { { cx - s * 0.36f, cy - s * 0.5f }, { cx + s * 0.52f, cy }, { cx - s * 0.36f, cy + s * 0.5f } }; Poly(rt, br, p, 3); }
    else if (kind == 2) {
        float w = s * 0.24f, h = s * 0.5f;
        rt->FillRoundedRectangle({ D2D1::RectF(cx - s * 0.36f, cy - h, cx - s * 0.36f + w, cy + h), w / 3, w / 3 }, br);
        rt->FillRoundedRectangle({ D2D1::RectF(cx + s * 0.36f - w, cy - h, cx + s * 0.36f, cy + h), w / 3, w / 3 }, br);
    } else {
        float d = kind == 0 ? -1.f : 1.f;
        D2D1_POINT_2F p1[3] = { { cx - d * s * 0.52f + (kind == 0 ? s * 0.05f : 0), cy - s * 0.42f }, { cx - d * s * 0.52f + (kind == 0 ? s * 0.05f : 0), cy + s * 0.42f }, { cx + d * s * 0.02f, cy } };
        D2D1_POINT_2F p2[3] = { { cx + d * s * 0.02f, cy - s * 0.42f }, { cx + d * s * 0.02f, cy + s * 0.42f }, { cx + d * s * 0.56f, cy } };
        Poly(rt, br, p1, 3); Poly(rt, br, p2, 3);
    }
}

// play / pause: a filled round button, the only strong shape on the page
void PlayButton(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, float r, float a) {
    br->SetColor(Ink(a)); rt->FillEllipse({ { cx, cy }, r, r }, br);
    g_invert = true; Glyph(rt, br, g_v.playing ? 2 : 1, cx, cy, r * 0.82f, a); g_invert = false;
}

void Ring(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, float r, float th, float frac, D2D1_COLOR_F col, float a) {
    if (!g_round) { D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND); FactoryOf(rt)->CreateStrokeStyle(sp, nullptr, 0, &g_round); }
    br->SetColor(Ink(0.14f * a));
    rt->DrawEllipse({ { cx, cy }, r, r }, br, th);
    frac = std::clamp(frac, 0.f, 1.f);
    if (frac < 0.01f) return;
    col.a *= a; br->SetColor(col);
    if (frac > 0.995f) { rt->DrawEllipse({ { cx, cy }, r, r }, br, th, g_round); return; }
    float ang = -1.5707963f + 6.2831853f * frac;
    ID2D1PathGeometry* g = nullptr; ID2D1GeometrySink* sk = nullptr;
    if (FAILED(FactoryOf(rt)->CreatePathGeometry(&g))) return;
    if (SUCCEEDED(g->Open(&sk))) {
        sk->BeginFigure({ cx, cy - r }, D2D1_FIGURE_BEGIN_HOLLOW);
        sk->AddArc(D2D1::ArcSegment({ cx + r * cosf(ang), cy + r * sinf(ang) }, { r, r }, 0.f, D2D1_SWEEP_DIRECTION_CLOCKWISE, frac > 0.5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sk->EndFigure(D2D1_FIGURE_END_OPEN);
        sk->Close(); sk->Release();
        rt->DrawGeometry(g, br, th, g_round);
    }
    g->Release();
}

// album cover with rounded corners (a bitmap brush fills the rounded rectangle)
void Cover(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, const D2D1_RECT_F& r, float rad, float a) {
    if (g_v.artWic && !g_v.art) rt->CreateBitmapFromWicBitmap(g_v.artWic, &g_v.art);
    if (g_v.art) {
        ID2D1BitmapBrush* bb = nullptr;
        if (SUCCEEDED(rt->CreateBitmapBrush(g_v.art, &bb))) {
            float s = (r.right - r.left) / 160.f;
            bb->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(r.left, r.top));
            bb->SetOpacity(a);
            bb->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            rt->FillRoundedRectangle({ r, rad, rad }, bb);
            bb->Release();
            return;
        }
    }
    br->SetColor(D2D1::ColorF(0.16f, 0.16f, 0.2f, a));
    rt->FillRoundedRectangle({ r, rad, rad }, br);
    float w = r.right - r.left;
    g_icon->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); br->SetColor(D2D1::ColorF(1, 1, 1, 0.5f * a));   // the empty cover is dark
    rt->DrawText(L"\u266A", 1, g_icon, r, br);
    (void)w;
}

// four bouncing bars, in the cover colour; flat when paused
void Equalizer(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float x, float cy, float h, float a) {
    D2D1_COLOR_F c = D2D1::ColorF(g_v.ar, g_v.ag, g_v.ab, a);
    br->SetColor(c);
    double t = gfx::Ms() / 1000.0;
    float bw = Px(2.6f), gap = Px(2.4f);
    for (int i = 0; i < 4; i++) {
        float k = g_v.playing ? 0.35f + 0.65f * (0.5f + 0.5f * (float)sin(t * (5.2 + i * 1.7) + i * 1.9)) : 0.22f;
        float bh = h * k;
        float bx = x + i * (bw + gap);
        rt->FillRoundedRectangle({ D2D1::RectF(bx, cy - bh / 2, bx + bw, cy + bh / 2), bw / 2, bw / 2 }, br);
    }
}

// ---- pages ---------------------------------------------------------------------------------------------------------------
void DrawMusic(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, const Shape& s, float L, float R, float a, bool cur) {
    float pad = Px(20.f);
    if (!g_v.has) {
        Text(rt, br, L"\uE8D6", g_fl, L, s.t + Px(40.f), R, s.t + Px(66.f), 0.35f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
        Text(rt, br, wh::Tr(L"Er speelt niets"), g_small, L, s.t + Px(68.f), R, s.t + Px(92.f), 0.55f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
        Text(rt, br, wh::Tr(L"Start muziek of een video; het verschijnt hier."), g_tiny, L, s.t + Px(92.f), R, s.t + Px(112.f), 0.35f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
        return;
    }
    float art = Px(74.f), ax = L + pad, ay = s.t + Px(18.f);
    Cover(rt, br, D2D1::RectF(ax, ay, ax + art, ay + art), Px(12.f), a);
    float tx = ax + art + Px(14.f), tr = R - pad - Px(28.f);
    Text(rt, br, g_v.title.empty() ? wh::Tr(L"Onbekend nummer") : g_v.title, g_title, tx, ay + Px(8.f), tr, ay + Px(32.f), a);
    Text(rt, br, g_v.artist, g_small, tx, ay + Px(32.f), tr, ay + Px(54.f), 0.6f * a);
    Equalizer(rt, br, R - pad - Px(17.f), ay + Px(14.f), Px(15.f), 0.95f * a);
    // progress
    double pos = MediaPos(); float frac = g_v.dur > 0 ? (float)(pos / g_v.dur) : 0.f;
    float by = s.t + Px(112.f), x0 = L + pad + Px(34.f), x1 = R - pad - Px(34.f);
    Text(rt, br, Clock(pos), g_tiny, L + pad, by - Px(8.f), x0 - Px(4.f), by + Px(14.f), 0.55f * a);
    Text(rt, br, g_v.dur > 0 ? Clock(g_v.dur) : L"--:--", g_tiny, x1 + Px(4.f), by - Px(8.f), R - pad, by + Px(14.f), 0.55f * a, DWRITE_TEXT_ALIGNMENT_TRAILING);
    Bar(rt, br, x0, x1, by, Px(5.f), frac, Ink(0.92f), a);
    if (cur) g_seekRect = { (LONG)x0, (LONG)(by - Px(9.f)), (LONG)x1, (LONG)(by + Px(14.f)) };
    // controls
    float cx = (L + R) / 2.f, cy = s.t + Px(142.f);
    Glyph(rt, br, 0, cx - Px(62.f), cy, Px(17.f), 0.92f * a);
    PlayButton(rt, br, cx, cy, Px(18.f), a);
    Glyph(rt, br, 3, cx + Px(62.f), cy, Px(17.f), 0.92f * a);
    if (cur) {
        g_btn[B_PREV] = { (LONG)(cx - Px(84.f)), (LONG)(cy - Px(18.f)), (LONG)(cx - Px(40.f)), (LONG)(cy + Px(18.f)) };
        g_btn[B_PLAY] = { (LONG)(cx - Px(22.f)), (LONG)(cy - Px(20.f)), (LONG)(cx + Px(22.f)), (LONG)(cy + Px(20.f)) };
        g_btn[B_NEXT] = { (LONG)(cx + Px(40.f)), (LONG)(cy - Px(18.f)), (LONG)(cx + Px(84.f)), (LONG)(cy + Px(18.f)) };
    }
}

void Card(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, const D2D1_RECT_F& r, float rad, float alpha) {
    br->SetColor(Ink(alpha));
    rt->FillRoundedRectangle({ r, rad, rad }, br);
    br->SetColor(Ink(alpha * 0.7f));
    rt->DrawRoundedRectangle({ D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), rad, rad }, br, 1.f);
}

void TileAction(int i) {
    auto key = [](WORD vk, bool shift) {
        INPUT in[8] = {}; int n = 0;
        auto add = [&](WORD k, bool up) { in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = k; in[n].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0; n++; };
        add(VK_LWIN, false); if (shift) add(VK_SHIFT, false); add(vk, false); add(vk, true); if (shift) add(VK_SHIFT, true); add(VK_LWIN, true);
        SendInput(n, in, sizeof(INPUT));
    };
    switch (i) {
        case 0: ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL); break;   // explorer already de-elevates itself
        case 1: wh::Open(L"ms-settings:"); break;
        case 2: key('S', true); break;
        case 3: key('V', false); break;
        case 4: key('A', false); break;
        case 5: key(VK_TAB, false); break;
        case 6: wh::Open(L"calc.exe"); break;
        case 7: LockWorkStation(); break;
    }
}

// home: player (or clock) on the left, week + shortcuts on the right
void DrawHome(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, const Shape& s, float L, float R, float a, bool cur, const wchar_t* tm, const SYSTEMTIME& t, const SYSTEM_POWER_STATUS& sp, bool hasBat) {
    int lv = g_cfg.level;
    float pad = Px(lv == 0 ? 24.f : 28.f), top = s.t + Px(lv == 0 ? 24.f : 28.f), bot = s.b - Px(lv == 0 ? 34.f : 38.f);
    float lw = Px(lv == 0 ? 232.f : 270.f), x0 = L + pad, xr = x0 + lw + Px(lv == 0 ? 18.f : 24.f), x1 = R - pad;
    // ---- left card
    Card(rt, br, D2D1::RectF(x0, top, x0 + lw, bot), Px(18.f), 0.07f * a);
    float cx0 = x0 + Px(18.f), cx1 = x0 + lw - Px(18.f);
    if (g_v.has) {
        bool lo = lv == 0; float art = Px(lo ? 50.f : 66.f), ay = top + Px(lo ? 14.f : 18.f);
        Cover(rt, br, D2D1::RectF(cx0, ay, cx0 + art, ay + art), Px(11.f), a);
        float tx = cx0 + art + Px(12.f);
        Text(rt, br, g_v.title.empty() ? wh::Tr(L"Onbekend nummer") : g_v.title, g_title, tx, ay + Px(lo ? 0.f : 6.f), cx1 - Px(22.f), ay + Px(lo ? 24.f : 30.f), a);
        Text(rt, br, g_v.artist, g_small, tx, ay + Px(lo ? 24.f : 30.f), cx1 - Px(22.f), ay + Px(lo ? 46.f : 52.f), 0.6f * a);
        Equalizer(rt, br, cx1 - Px(15.f), ay + Px(14.f), Px(14.f), 0.95f * a);
        double pos = MediaPos(); float frac = g_v.dur > 0 ? (float)(pos / g_v.dur) : 0.f;
        float by = top + Px(lo ? 80.f : 124.f), bx0 = cx0 + Px(30.f), bx1 = cx1 - Px(30.f);
        Text(rt, br, Clock(pos), g_tiny, cx0, by - Px(8.f), bx0 - Px(3.f), by + Px(14.f), 0.55f * a);
        Text(rt, br, g_v.dur > 0 ? Clock(g_v.dur) : L"--:--", g_tiny, bx1 + Px(3.f), by - Px(8.f), cx1, by + Px(14.f), 0.55f * a, DWRITE_TEXT_ALIGNMENT_TRAILING);
        Bar(rt, br, bx0, bx1, by, Px(5.f), frac, Ink(0.92f), a);
        float cx = (x0 + x0 + lw) / 2.f, cy = top + Px(lo ? 118.f : 166.f);
        Glyph(rt, br, 0, cx - Px(56.f), cy, Px(16.f), 0.92f * a);
        PlayButton(rt, br, cx, cy, Px(g_cfg.level ? 18.f : 15.f), a);
        Glyph(rt, br, 3, cx + Px(56.f), cy, Px(16.f), 0.92f * a);
        if (cur) {
            g_seekRect = { (LONG)bx0, (LONG)(by - Px(9.f)), (LONG)bx1, (LONG)(by + Px(14.f)) };
            g_btn[B_PREV] = { (LONG)(cx - Px(78.f)), (LONG)(cy - Px(17.f)), (LONG)(cx - Px(34.f)), (LONG)(cy + Px(17.f)) };
            g_btn[B_PLAY] = { (LONG)(cx - Px(20.f)), (LONG)(cy - Px(19.f)), (LONG)(cx + Px(20.f)), (LONG)(cy + Px(19.f)) };
            g_btn[B_NEXT] = { (LONG)(cx + Px(34.f)), (LONG)(cy - Px(17.f)), (LONG)(cx + Px(78.f)), (LONG)(cy + Px(17.f)) };
        }
    } else {
        Text(rt, br, tm, g_huge, cx0, top + Px(12.f), cx1, top + Px(70.f), a);
        wchar_t dt[64]; GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &t, L"dddd d MMMM", dt, 64, nullptr);
        Text(rt, br, dt, g_small, cx0, top + Px(70.f), cx1, top + Px(92.f), 0.6f * a);
        float fy = bot - Px(32.f); br->SetColor(Ink(0.09f * a)); rt->FillRectangle(D2D1::RectF(cx0, fy - Px(6.f), cx1, fy - Px(5.f)), br);
        if (hasBat) {
            bool ac = sp.ACLineStatus == 1; wchar_t b[24]; swprintf(b, 24, L"%d%%", sp.BatteryLifePercent);
            Ring(rt, br, cx0 + Px(7.f), fy + Px(10.f), Px(6.f), Px(2.2f), sp.BatteryLifePercent / 100.f, Good(ac, sp.BatteryLifePercent), a);
            Text(rt, br, b, g_small, cx0 + Px(20.f), fy - Px(1.f), cx1, fy + Px(21.f), 0.75f * a);
        }
        if (g_cfg.app && !g_app.empty()) Text(rt, br, g_app, g_small, cx0 + (hasBat ? Px(64.f) : 0.f), fy - Px(1.f), cx1, fy + Px(21.f), 0.55f * a, hasBat ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    // ---- right: month + time/battery, week strip (medium and large only)
    if (lv >= 1) {
    wchar_t mo[48]; GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &t, L"MMMM yyyy", mo, 48, nullptr);
    if (mo[0] >= L'a' && mo[0] <= L'z') mo[0] -= 32;
    Text(rt, br, mo, g_title, xr, top - Px(2.f), xr + Px(180.f), top + Px(24.f), a);
    std::wstring right = tm;
    if (hasBat) { wchar_t b[16]; swprintf(b, 16, L"   %d%%", sp.BatteryLifePercent); right += b; }
    if (g_v.has) Text(rt, br, right, g_small, x1 - Px(130.f), top, x1, top + Px(22.f), 0.6f * a, DWRITE_TEXT_ALIGNMENT_TRAILING);
    {
        static const wchar_t* dn[7] = { wh::Tr(L"MA"), wh::Tr(L"DI"), wh::Tr(L"WO"), wh::Tr(L"DO"), wh::Tr(L"VR"), wh::Tr(L"ZA"), wh::Tr(L"ZO") };
        FILETIME ft; SystemTimeToFileTime(&t, &ft);
        int mon = (t.wDayOfWeek + 6) % 7;
        float cw = (x1 - xr) / 7.f, sy = top + Px(36.f);
        for (int i = 0; i < 7; i++) {
            ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime; u.QuadPart += (LONGLONG)(i - mon) * 864000000000LL;
            FILETIME f2 = { u.LowPart, (DWORD)u.HighPart }; SYSTEMTIME d; FileTimeToSystemTime(&f2, &d);
            float cx = xr + cw * (i + 0.5f), cy = sy + Px(23.f);
            bool today = i == mon;
            Text(rt, br, dn[i], g_tiny, cx - cw / 2, sy - Px(2.f), cx + cw / 2, sy + Px(14.f), (today ? 0.9f : 0.4f) * a, DWRITE_TEXT_ALIGNMENT_CENTER);
            if (today) { br->SetColor(D2D1::ColorF(0.04f, 0.52f, 1.f, a)); rt->FillEllipse({ { cx, cy + Px(2.f) }, Px(13.f), Px(13.f) }, br); }
            wchar_t n[4]; swprintf(n, 4, L"%d", d.wDay);
            if (today) { br->SetColor(D2D1::ColorF(1, 1, 1, a)); g_small->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); rt->DrawText(n, (UINT32)wcslen(n), g_small, D2D1::RectF(cx - cw / 2, cy - Px(8.f), cx + cw / 2, cy + Px(12.f)), br); }
            else Text(rt, br, n, g_small, cx - cw / 2, cy - Px(8.f), cx + cw / 2, cy + Px(12.f), 0.8f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    }
    // ---- shortcut tiles
    static const wchar_t* ic[8] = { L"", L"", L"", L"", L"", L"", L"", L"" };
    static const wchar_t* nm[8] = { wh::Tr(L"Bestanden"), wh::Tr(L"Instellingen"), L"Screenshot", wh::Tr(L"Klembord"), wh::Tr(L"Netwerk"), wh::Tr(L"Vensters"), wh::Tr(L"Rekenen"), wh::Tr(L"Vergrendel") };
    POINT cp; GetCursorPos(&cp); ScreenToClient(g_win, &cp);
    int cols = lv == 0 ? 2 : 4, cnt = cols * 2;
    float gap = Px(10.f), tw = (x1 - xr - (cols - 1) * gap) / cols, ty0 = lv == 0 ? top : top + Px(lv == 1 ? 90.f : 96.f), tb = lv >= 2 ? bot - Px(46.f) : bot, th = (tb - ty0 - gap) / 2.f;
    for (int i = 0; i < cnt; i++) {
        float tx = xr + (i % cols) * (tw + gap), ty = ty0 + (i / cols) * (th + gap);
        RECT rc = { (LONG)tx, (LONG)ty, (LONG)(tx + tw), (LONG)(ty + th) };
        bool hov = cur && PtInRect(&rc, cp);
        Card(rt, br, D2D1::RectF(tx, ty, tx + tw, ty + th), Px(14.f), (hov ? 0.17f : 0.075f) * a);
        float my = ty + th / 2.f; Text(rt, br, ic[i], g_fl, tx, my - Px(21.f), tx + tw, my + Px(3.f), (hov ? 1.f : 0.9f) * a, DWRITE_TEXT_ALIGNMENT_CENTER);
        float ly = my + Px(5.f);
        Text(rt, br, nm[i], g_tiny, tx, ly, tx + tw, ly + Px(16.f), (hov ? 0.95f : 0.66f) * a, DWRITE_TEXT_ALIGNMENT_CENTER);
        if (cur) g_tile[i] = rc;
    }
    if (lv >= 2) {   // large: live numbers under the tiles
        float sy = bot - Px(34.f);
        Card(rt, br, D2D1::RectF(xr, sy, x1, bot), Px(12.f), 0.07f * a);
        wchar_t st[3][32]; swprintf(st[0], 32, L"CPU  %d%%", (int)(g_cpu * 100.f + 0.5f)); swprintf(st[1], 32, L"RAM  %d%%", (int)(g_ram * 100.f + 0.5f)); swprintf(st[2], 32, wh::Tr(L"Schijf  %d%%"), (int)(g_disk * 100.f + 0.5f));
        float cw = (x1 - xr) / 3.f;
        for (int i = 0; i < 3; i++) Text(rt, br, st[i], g_small, xr + cw * i, sy, xr + cw * (i + 1), bot, 0.75f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}

float CpuTemp() {   // in degrees, 0 when Windows does not tell
    static struct Q { HMODULE m = LoadLibraryW(L"pdh.dll"); HANDLE q = nullptr, c = nullptr; LONG(WINAPI* collect)(HANDLE) = nullptr; LONG(WINAPI* get)(HANDLE, DWORD, DWORD*, DWORD*, void*) = nullptr;
        Q() { if (!m) return; auto open = (LONG(WINAPI*)(LPCWSTR, DWORD_PTR, HANDLE*))GetProcAddress(m, "PdhOpenQueryW"); auto add = (LONG(WINAPI*)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*))GetProcAddress(m, "PdhAddEnglishCounterW");
            collect = (decltype(collect))GetProcAddress(m, "PdhCollectQueryData"); get = (decltype(get))GetProcAddress(m, "PdhGetFormattedCounterArrayW"); if (!open || !add || !collect || !get || open(nullptr, 0, &q) || add(q, L"\\Thermal Zone Information(*)\\Temperature", 0, &c)) q = nullptr; } } p;
    static ULONGLONG at = 0; static float deg = 0; if (!p.q || (at && gfx::Ms() - at < 1500)) return deg;
    at = gfx::Ms(); struct Item { LPWSTR name; DWORD status; double v; }; DWORD size = 0, n = 0; if (p.collect(p.q)) return deg;
    p.get(p.c, 0x200, &size, &n, nullptr); std::vector<BYTE> b(size); if (size && !p.get(p.c, 0x200, &size, &n, b.data())) { double mx = 0; for (DWORD i = 0; i < n; i++) mx = std::max(mx, ((Item*)b.data())[i].v); if (mx > 200) deg = (float)(mx - 273.15); }
    return deg;
}

void DrawSystem(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, const Shape& s, float L, float R, float a) {   // a bar for each, with the numbers that belong to it
    wchar_t v[3][48]; MEMORYSTATUSEX ms = { sizeof(ms) }; GlobalMemoryStatusEx(&ms); ULARGE_INTEGER fr = {}, all = {}; GetDiskFreeSpaceExW(L"C:\\", nullptr, &all, &fr); const double G = 1073741824.0; float deg = CpuTemp();
    if (deg > 0) swprintf(v[0], 48, L"%d%%   %.0f\u00B0C", (int)(g_cpu * 100.f + 0.5f), deg); else swprintf(v[0], 48, L"%d%%", (int)(g_cpu * 100.f + 0.5f));
    swprintf(v[1], 48, L"%.1f / %.0f GB", (ms.ullTotalPhys - ms.ullAvailPhys) / G, ms.ullTotalPhys / G); swprintf(v[2], 48, L"%.0f / %.0f GB", (all.QuadPart - fr.QuadPart) / G, all.QuadPart / G);
    const D2D1_COLOR_F red = D2D1::ColorF(1.f, 0.35f, 0.3f);
    struct Item { const wchar_t* name; float v; D2D1_COLOR_F c; } items[3] = { { L"CPU", g_cpu, g_cpu > 0.85f ? red : D2D1::ColorF(0.35f, 0.68f, 1.f) }, { L"RAM", g_ram, g_ram > 0.9f ? red : D2D1::ColorF(0.72f, 0.52f, 1.f) }, { wh::Tr(L"Schijf"), g_disk, g_disk > 0.92f ? red : D2D1::ColorF(1.f, 0.72f, 0.25f) } };
    float x0 = L + Px(28.f), x1 = R - Px(28.f);
    for (int i = 0; i < 3; i++) {
        float y = s.t + Px(16.f + 37.f * i);
        Text(rt, br, items[i].name, g_small, x0, y, x0 + Px(90.f), y + Px(22.f), 0.7f * a); Text(rt, br, v[i], g_small, x0 + Px(90.f), y, x1, y + Px(22.f), a, DWRITE_TEXT_ALIGNMENT_TRAILING);
        Bar(rt, br, x0, x1, y + Px(23.f), Px(6.f), items[i].v, items[i].c, a);
    }
    float y = s.t + Px(130.f);
    Text(rt, br, L"\u2193  " + Rate(g_netDown), g_small, x0, y, (x0 + x1) / 2, y + Px(26.f), 0.85f * a);
    Text(rt, br, L"\u2191  " + Rate(g_netUp), g_small, (x0 + x1) / 2, y, x1, y + Px(26.f), 0.85f * a, DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void DrawVolume(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, const Shape& s, float L, float R, float a, bool cur) {
    float pad = Px(28.f);
    float v = 0; BOOL mute = FALSE;
    if (VolInit()) { g_vol->GetMasterVolumeLevelScalar(&v); g_vol->GetMute(&mute); }
    wchar_t p[16]; swprintf(p, 16, mute ? wh::Tr(L"Gedempt") : L"%d%%", (int)(v * 100.f + 0.5f));
    Text(rt, br, p, g_huge, L, s.t + Px(22.f), R, s.t + Px(80.f), a, DWRITE_TEXT_ALIGNMENT_CENTER);
    float y = s.t + Px(120.f), x0 = L + pad + Px(38.f), x1 = R - pad - Px(38.f);
    Text(rt, br, mute ? L"\uE74F" : L"\uE993", g_fl, L + pad - Px(4.f), y - Px(12.f), L + pad + Px(24.f), y + Px(12.f), 0.9f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
    Bar(rt, br, x0, x1, y - Px(7.f), Px(14.f), mute ? 0.f : v, Ink(0.95f), a);
    Text(rt, br, L"\uE995", g_fl, x1 + Px(12.f), y - Px(12.f), R - pad + Px(4.f), y + Px(12.f), 0.6f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (cur) {
        g_volRect = { (LONG)x0, (LONG)(y - Px(14.f)), (LONG)x1, (LONG)(y + Px(14.f)) };
        g_muteRect = { (LONG)(L + pad - Px(8.f)), (LONG)(y - Px(16.f)), (LONG)(L + pad + Px(28.f)), (LONG)(y + Px(16.f)) };
    }
}

// ---- main drawing ---------------------------------------------------------------------------------------------------------
void UpdateRegion();

void Paint(ID2D1DeviceContext* rt) {
    Shape s = Geo();
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.14f), &br);
    float e = Ease(g_grow);
    if (g_peek > 0.01f) {
        D2D1_RECT_F body = D2D1::RectF(s.l, g_cfg.notch ? s.t - s.rad : s.t, s.r, s.b);
        wh::SkinBody(rt, body, s.rad, g_dpi, 1.f, wh::PART_ISLAND, e);

        SYSTEMTIME t; GetLocalTime(&t);
        wchar_t tm[24];
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS | (g_cfg.h24 ? TIME_FORCE24HOURFORMAT : 0), &t, nullptr, tm, 24);
        SYSTEM_POWER_STATUS sp = {};
        bool hasBat = g_cfg.battery && GetSystemPowerStatus(&sp) && sp.BatteryLifePercent != 255 && !(sp.BatteryFlag & 128);

        if (e < 0.5f) {
            // compact: with music [cover] ... [bars]; otherwise just the time and battery
            float a = 1.f - e * 2.f, pad = Px(10.f), h = s.b - s.t;
            bool music = g_v.has && g_v.playing;
            if (EventActive()) {
                float tx = s.l + pad;
                if (g_v.has && g_v.artWic) { Cover(rt, br, D2D1::RectF(s.l + Px(7.f), s.t + Px(6.f), s.l + Px(7.f) + h - Px(12.f), s.b - Px(6.f)), Px(6.f), a); tx = s.l + h; }
                Text(rt, br, g_event, g_small, tx, s.t, s.r - pad, s.b, a, g_v.has && g_v.artWic ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_CENTER);
            } else if (music) {
                Cover(rt, br, D2D1::RectF(s.l + Px(7.f), s.t + Px(6.f), s.l + Px(7.f) + h - Px(12.f), s.b - Px(6.f)), Px(6.f), a);
                Equalizer(rt, br, s.r - pad - Px(16.f), (s.t + s.b) / 2.f, Px(13.f), a);
                Text(rt, br, tm, g_clk, s.l + h, s.t - Px(0.6f), s.r - pad - Px(22.f), s.b - Px(0.6f), 0.95f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
            } else {
                Text(rt, br, tm, g_clk, s.l, s.t - Px(0.6f), s.r, s.b - Px(0.6f), a, DWRITE_TEXT_ALIGNMENT_CENTER);   // digits sit a hair low in the font box
                if (hasBat) {   // the clock stays dead centre; the battery is a small ring at the right edge (the number is on the open island)
                    D2D1_COLOR_F bc = Good(sp.ACLineStatus == 1, sp.BatteryLifePercent);
                    Ring(rt, br, s.r - pad - Px(6.f), (s.t + s.b) / 2.f, Px(6.5f), Px(2.2f), sp.BatteryLifePercent / 100.f, bc, a);
                }
            }
        } else {
            float a = (e - 0.5f) * 2.f;
            ZeroMemory(g_tile, sizeof(g_tile)); ZeroMemory(g_btn, sizeof(g_btn)); ZeroMemory(&g_gear, sizeof(g_gear)); ZeroMemory(&g_volRect, sizeof(g_volRect)); ZeroMemory(&g_seekRect, sizeof(g_seekRect)); ZeroMemory(&g_muteRect, sizeof(g_muteRect));
            float contentW = s.r - s.l;
            rt->PushAxisAlignedClip(D2D1::RectF(s.l + Px(4.f), s.t, s.r - Px(4.f), s.b), D2D1_ANTIALIAS_MODE_ALIASED);
            for (int pg = 0; pg < kPages; pg++) {
                float d = pg - g_pageAnim, off = d * contentW;
                if (std::fabs(off) >= contentW) continue;
                float pa = a * (1.f - std::min(1.f, std::fabs(d)));
                float L = s.l + off, R = s.r + off;
                bool cur = std::fabs(d) < 0.5f;
                if (pg == 0) DrawHome(rt, br, s, L, R, pa, cur, tm, t, sp, hasBat);
                else {
                    Shape sc = s; sc.t += std::max(0.f, ((s.b - s.t) - Px(176.f)) / 2.f - Px(8.f));   // these pages are drawn for a 176 high island: centre them
                    if (pg == 1) DrawMusic(rt, br, sc, L, R, pa, cur);
                    else if (pg == 2) DrawSystem(rt, br, sc, L, R, pa);
                    else DrawVolume(rt, br, sc, L, R, pa, cur);
                }
            }
            rt->PopAxisAlignedClip();
            for (int i = 0; i < kPages; i++) {
                float dx = (s.l + s.r) / 2.f + (i - (kPages - 1) / 2.f) * Px(16.f), dy = s.b - Px(13.f);
                br->SetColor(Ink((i == g_page ? 0.9f : 0.25f) * a));
                float w = Px(i == g_page ? 8.f : 2.5f), h = Px(2.5f); rt->FillRoundedRectangle({ D2D1::RectF(dx - w, dy - h, dx + w, dy + h), h, h }, br);
                g_dot[i] = { (LONG)(dx - Px(8.f)), (LONG)(dy - Px(8.f)), (LONG)(dx + Px(8.f)), (LONG)(dy + Px(8.f)) };
            }
            {   // settings
                float gx = s.r - Px(30.f), gy = s.b - Px(16.f);
                Text(rt, br, L"\uE713", g_fl, gx - Px(12.f), gy - Px(12.f), gx + Px(12.f), gy + Px(12.f), 0.5f * a, DWRITE_TEXT_ALIGNMENT_CENTER);
                g_gear = { (LONG)(gx - Px(14.f)), (LONG)(gy - Px(14.f)), (LONG)(gx + Px(14.f)), (LONG)(gy + Px(14.f)) };
            }
        }
    }
    br->Release();
}

void Render() {
    if (!g_surf.W() || g_hidden) return;
    if (g_peek > 0.01f) {   // what the glass looks at: closed only the pill, in steps so it seldom changes
        Shape s = Geo(); const float q = 32.f, m = Px(20.f); RECT r = { 0, 0, g_surfW, g_surfH };
        if (g_growT == 0.f && g_grow < 0.02f) r = { (LONG)(std::floor(std::max(0.f, s.l - m) / q) * q), 0, (LONG)(std::ceil(std::min((float)g_surfW, s.r + m) / q) * q), (LONG)(std::ceil(std::min((float)g_surfH, s.b + m) / q) * q) };
        g_behind.On(g_win, r);
    } else g_behind.Off();
    g_behind.Take(); ID2D1DeviceContext* rt = g_surf.Begin();
    if (!rt) return;
    wh::g_back = &g_behind; Paint(rt); wh::g_back = nullptr;
    g_surf.End();
    UpdateRegion();
}

void Kick();
void SetSize(int level) {
    static const wchar_t* n[3] = { L"small", L"medium", L"large" };
    wh::S().SetStr(L"Pill.Size", n[level]);
    wh::S().SetInt(L"Pill.Width", kPreset[level].w); wh::S().SetInt(L"Pill.Height", kPreset[level].h);
    wh::S().SetInt(L"Pill.OpenWidth", kPreset[level].ew); wh::S().SetInt(L"Pill.OpenHeight", kPreset[level].eh);
    LoadCfg(); g_surfW = 0; Place(); Kick();   // at once; the file watcher then sees an unchanged value
}

void Kick() {
    if (g_hidden) return;
    if (!g_ticking) { g_ticking = true; timeBeginPeriod(1); }
    g_slowTimer = false;   // the idle timer ticks every few seconds: hover must not wait for it
    if (g_pacer.Start(g_win, kFrame)) KillTimer(g_win, kFrame);
}

void UpdateRegion() {
    Shape s = Geo();
    static RECT last = { -1, -1, -1, -1 };
    RECT r = { 0, 0, 0, 0 };
    float sh = Px(14.f) * Ease(g_grow);   // room for the shadow of the open island
    if (g_peek >= 0.02f) r = { (LONG)std::max(0.f, s.l - Px(12.f) - sh), (LONG)(g_cfg.notch ? -(s.rad + Px(10.f)) * 2.f : std::max(0.f, s.t - Px(2.f))), (LONG)(s.r + Px(12.f) + sh), (LONG)(s.b + Px(8.f) + sh) };
    if (!memcmp(&r, &last, sizeof(r))) return;
    last = r;
    HRGN rg = (r.right <= r.left) ? CreateRectRgn(0, 0, 0, 0) : CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, (int)(2 * (s.rad + Px(6.f))), (int)(2 * (s.rad + Px(6.f))));
    SetWindowRgn(g_win, rg, FALSE);
}

bool CursorNearPill(const POINT& p, float pad) {
    Shape s = Geo();
    int ox = g_mon.left + (g_mon.right - g_mon.left - g_surfW) / 2;
    float x = (float)(p.x - ox), y = (float)(p.y - g_mon.top);
    return g_peek > 0.05f && x >= s.l - Px(pad) && x <= s.r + Px(pad) && y <= s.b + Px(pad);
}

bool AtTopEdge(const POINT& p) {
    float cx = (g_mon.left + g_mon.right) / 2.f;
    return p.y <= g_mon.top + 2 && fabsf(p.x - cx) <= std::max(Px(220.f), Px((float)g_cfg.w) * 1.2f);
}

void GoTo(int page) { g_page = page; g_scroll = (float)page; }

void Frame() {
    g_pacer.Ack();
    ULONGLONG now = gfx::Ms();
    float dt = g_last ? std::min(0.04f, (now - g_last) / 1000.f) : 0.016f;
    g_last = now;
    POINT p; GetCursorPos(&p);
    bool onPill = CursorNearPill(p, g_grow > 0.5f ? 12.f : 6.f);
    bool event = EventActive();
    g_peekT = (g_cfg.always || event || onPill || AtTopEdge(p)) ? 1.f : 0.f;
    if (!onPill) g_clickOpen = false;
    g_growT = ((g_cfg.expand || g_clickOpen) && onPill) ? 1.f : 0.f;
    if (g_growT == 0.f && g_grow < 0.05f) { g_page = 0; g_scroll = g_pageAnim = g_pageV = 0.f; }   // closed: next time it opens on the home page
    float wantEv = 0.f;
    if (event) wantEv = std::max(0.f, TextW(g_small, g_event) / g_dpi + (g_v.artWic ? 64.f : 44.f) - (float)g_cfg.w);
    else if (g_v.has && g_v.playing) wantEv = 76.f;
    Spring(g_evW, g_evV, wantEv, 18.f, dt);
    Spring(g_peek, g_peekV, g_peekT, g_peekT > g_peek ? 15.f : 10.f, dt);
    Spring(g_grow, g_growV, g_growT, 17.f, dt);
    Spring(g_pageAnim, g_pageV, g_scroll, 28.f, dt);
    g_peek = std::clamp(g_peek, 0.f, 1.f); g_grow = std::clamp(g_grow, 0.f, 1.f);
    if (g_grow > 0.3f && (now - g_statTick) >= 1000) SampleStats();
    Render();
    bool settled = g_peek == g_peekT && g_peekV == 0.f && g_grow == g_growT && g_growV == 0.f && g_evW == wantEv && g_evV == 0.f && g_pageAnim == g_scroll && g_pageV == 0.f && !g_behind.Fading();
    if (!settled) { wh::Awake(); g_slowTimer = false; if (g_pacer.Start(g_win, kFrame)) KillTimer(g_win, kFrame); }
    else if (g_peek == 0.f) { g_pacer.Stop(); KillTimer(g_win, kFrame); g_ticking = false; timeEndPeriod(1); g_last = 0; }
    else {
        bool animBars = g_v.has && g_v.playing && g_grow < 0.5f;
        UINT iv = onPill || event ? (g_grow > 0.5f && g_page <= 1 ? 120 : 100) : animBars ? 100 : 15000;
        g_slowTimer = iv > 120;
        g_pacer.Stop();
        SetTimer(g_win, kFrame, iv, nullptr);
    }
}

void SetVolumeFrac(float f) {
    if (!VolInit()) return;
    f = std::clamp(f, 0.f, 1.f);
    g_vol->SetMasterVolumeLevelScalar(f, nullptr);
    if (f > 0) g_vol->SetMute(FALSE, nullptr);
}

void SetVolumeDelta(int steps) {
    if (!VolInit()) return;
    float v = 0; g_vol->GetMasterVolumeLevelScalar(&v);
    v = std::clamp(v + steps * 0.02f, 0.f, 1.f);
    g_vol->SetMasterVolumeLevelScalar(v, nullptr);
    if (v > 0) g_vol->SetMute(FALSE, nullptr);
    PollVolume();
}

void SeekTo(LONG x) {
    if (g_v.dur <= 0 || g_seekRect.right <= g_seekRect.left) return;
    float f = std::clamp((x - g_seekRect.left) / (float)(g_seekRect.right - g_seekRect.left), 0.f, 1.f);
    g_seekTo = f * g_v.dur; SetEvent(g_wake);
    g_v.pos = f * g_v.dur; g_v.tick = gfx::Ms();   // show the jump at once
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case wh::WM_BEHIND: if (!g_pacer.Running() && g_behind.News()) { Render(); if (g_behind.Fading()) Kick(); } return 0;   // what lies behind the glass changed
        case WM_TIMER:
            if (w == kFrame) Frame();
            else if (w == kPoll) {
                POINT p; GetCursorPos(&p);
                if (!g_hidden && g_peekT == 0.f && AtTopEdge(p)) Kick();
                if (!g_hidden && (g_cfg.expand || g_clickOpen) && CursorNearPill(p, g_grow > 0.5f ? 12.f : 6.f) != (g_growT == 1.f)) Kick();   // hover state changed without a mouse message (cursor teleport, window moved under it)
                SyncMedia();
                if (++g_tick % 2 == 0) PollVolume();
                if (g_tick % 4 == 0) {
                    SYSTEM_POWER_STATUS sp;
                    if (GetSystemPowerStatus(&sp) && sp.ACLineStatus != 255) {
                        if (g_acKnown >= 0 && g_acKnown != sp.ACLineStatus && g_cfg.charger) {
                            wchar_t b[64];
                            if (sp.BatteryLifePercent != 255) swprintf(b, 64, sp.ACLineStatus == 1 ? wh::Tr(L"Oplader \u00B7 %d%%") : wh::Tr(L"Batterij \u00B7 %d%%"), sp.BatteryLifePercent);
                            else wcscpy(b, sp.ACLineStatus == 1 ? wh::Tr(L"Oplader aangesloten") : wh::Tr(L"Oplader losgekoppeld"));
                            Pop(b, 3500);
                        }
                        g_acKnown = sp.ACLineStatus;
                    }
                    HWND fg = GetForegroundWindow();
                    if (fg && fg != g_win && fg != g_lastFg) {
                        wchar_t cls[64] = {}; GetClassNameW(fg, cls, 64);
                        if (wcscmp(cls, L"Shell_TrayWnd") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Progman") && wcsncmp(cls, L"whlite_", 7)) {
                            g_lastFg = fg;
                            wchar_t t[128] = {}; GetWindowTextW(fg, t, 128); g_app = t;
                        }
                    }
                }
                if (g_tick % 8 == 0) {
                    QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
                    SHQueryUserNotificationState(&st);
                    bool fs = g_cfg.hideFs && (st == QUNS_BUSY || st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE);
                    if (fs != g_hidden) { g_hidden = fs; ShowWindow(g_win, fs ? SW_HIDE : SW_SHOWNA); if (fs) g_behind.Off(); else Kick(); }
                    if (!g_hidden) SetWindowPos(g_win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
                if (!g_hidden && (EventActive() || g_tick % 75 == 0)) Kick();   // clock: once every ~15 s is enough
            }
            return 0;
        case WM_MOUSEMOVE:
            if (!g_tracking) { TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); g_tracking = true; }
            if (g_dragVol && g_volRect.right > g_volRect.left) SetVolumeFrac((GET_X_LPARAM(l) - g_volRect.left) / (float)(g_volRect.right - g_volRect.left));
            if (g_dragSeek) SeekTo(GET_X_LPARAM(l));
            Kick();
            return 0;
        case WM_MOUSELEAVE: g_tracking = false; Kick(); return 0;
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
            if (g_grow > 0.5f) {
                // one page per turn of the wheel or sweep on the touchpad, and it ends at the first and the last page: a small push against the edge
                static float sum = 0; static ULONGLONG last = 0, step = 0; ULONGLONG now = gfx::Ms(); if (now - last > 200) sum = 0; last = now;
                sum -= GET_WHEEL_DELTA_WPARAM(w) * (m == WM_MOUSEHWHEEL ? -1 : 1) / 120.f; if (std::fabs(sum) < 1.f || now - step < 260) { if (now - step < 260) sum = 0; return 0; }
                int to = g_page + (sum > 0 ? 1 : -1); step = now; sum = 0;
                if (to < 0 || to >= kPages) g_pageV += to < 0 ? -2.2f : 2.2f; else GoTo(to);
                Kick();
            } else if (g_cfg.scrollVol && m == WM_MOUSEWHEEL) { SetVolumeDelta(GET_WHEEL_DELTA_WPARAM(w) / 120); Kick(); }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            if (g_grow > 0.9f && g_page == 3 && PtInRect(&g_volRect, p)) { g_dragVol = true; SetCapture(h); SetVolumeFrac((p.x - g_volRect.left) / (float)(g_volRect.right - g_volRect.left)); Kick(); }
            else if (g_grow > 0.9f && g_page <= 1 && PtInRect(&g_seekRect, p)) { g_dragSeek = true; SetCapture(h); SeekTo(p.x); Kick(); }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            if (g_dragVol || g_dragSeek) { g_dragVol = g_dragSeek = false; ReleaseCapture(); return 0; }
            if (!g_cfg.expand && g_grow < 0.5f && g_peek > 0.5f) { g_clickOpen = true; Kick(); return 0; }   // hover-expand is off: a click opens it
            if (g_grow > 0.9f) {
                if (PtInRect(&g_gear, p)) { wh::OpenSettingsWindow(); return 0; }
                for (int i = 0; i < kPages; i++) if (PtInRect(&g_dot[i], p)) { GoTo(i); Kick(); return 0; }
                if (g_page == 0) for (int i = 0; i < 8; i++) if (PtInRect(&g_tile[i], p)) { TileAction(i); return 0; }
                if (g_page <= 1) for (int i = B_PREV; i <= B_NEXT; i++) if (PtInRect(&g_btn[i], p)) {
                    g_cmd = i; SetEvent(g_wake); if (i == B_PLAY) { g_v.playing = !g_v.playing; g_v.pos = MediaPos(); g_v.tick = gfx::Ms(); }
                    Kick();
                    return 0;
                }
                if (g_page == 3 && PtInRect(&g_muteRect, p) && VolInit()) { BOOL mu = FALSE; g_vol->GetMute(&mu); g_vol->SetMute(!mu, nullptr); PollVolume(); Kick(); }
            }
            return 0;
        }
        case WM_RBUTTONUP: {
            using MI = wh::MenuItem;
            POINT p; GetCursorPos(&p);
            int cmd = wh::ShowMenu(h, p, { MI::Make(11, wh::Tr(L"Klein"), L"S", false, g_cfg.level == 0), MI::Make(12, wh::Tr(L"Middel"), L"M", false, g_cfg.level == 1), MI::Make(13, wh::Tr(L"Groot"), L"L", false, g_cfg.level == 2), MI::Sep(), MI::Make(1, wh::Tr(L"Island-instellingen…"), L"") }, wh::MENU_BELOW);
            if (cmd == 1) wh::OpenSettingsWindow();
            else if (cmd >= 11 && cmd <= 13) SetSize(cmd - 11);
            return 0;
        }
        case WM_DISPLAYCHANGE: case WM_DPICHANGED: Place(); Kick(); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, m, w, l);
}

bool Init() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wh::Smooth(); if (!F().Init()) return false;
    InitializeCriticalSection(&g_mcs);
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    LoadCfg();
    { HDC s = GetDC(nullptr); int hz = GetDeviceCaps(s, VREFRESH); ReleaseDC(nullptr, s);
      gfx::G().soft = g_cfg.level == 0 && hz <= 75; }   // the small island costs about 5 ms per picture this way and saves 35 MB; bigger ones and fast screens keep the graphics card
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kClass; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kClass, L"Island", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_win) return false;
    g_peekT = g_cfg.always ? 1.f : 0.f; g_peek = 0.f;
    Place();
    if (!g_surf.W()) return false;
    ShowWindow(g_win, SW_SHOWNA);
    SetTimer(g_win, kPoll, 200, nullptr);
    g_mediaThread = CreateThread(nullptr, 0, MediaThread, nullptr, 0, nullptr);
    Kick();
    return true;
}

void SettingsChanged() { LoadCfg(); g_surfW = 0; Place(); Kick(); }

void Uninit() {
    g_pacer.Stop(); g_behind.Off();
    g_stopMedia = true; if (g_wake) SetEvent(g_wake);
    if (g_mediaThread) { WaitForSingleObject(g_mediaThread, 1500); CloseHandle(g_mediaThread); }
    if (g_vol) g_vol->Release();
    if (g_win) DestroyWindow(g_win);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-island", cb);
}
