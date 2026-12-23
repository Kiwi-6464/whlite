// ==WindhawkMod==
// @id              mac-widgets
// @name            Desktop widgets
// @description     Clock, calendar, system monitor and more on the desktop. Sits on top of the wallpaper (also Wallpaper Engine) and below every window.
// @version         1.0.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Widgets:
  - Clock: true
    $name: Digitale klok
  - Analog: false
    $name: Analoge klok
  - Calendar: false
    $name: Kalender
  - System: false
    $name: Systeemmonitor
  - Battery: false
    $name: Batterij
  - Note: false
    $name: Notitie
  - Countdown: false
    $name: Aftellen
  - Timer: false
    $name: Focus-timer
  - World: false
    $name: Wereldklok
  - Net: false
    $name: Netwerksnelheid
  - Progress: false
    $name: Voortgang van dag en jaar
  - Quote: false
    $name: Spreuk van de dag
  - Storage: false
    $name: Opslag
  - Claude: false
    $name: Claude-gebruik
  - NoteText: "Typ hier je notitie in de instellingen."
    $name: Tekst van de notitie
- Size:
  - Clock: medium
    $name: Digitale klok
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Analog: medium
    $name: Analoge klok
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Calendar: medium
    $name: Kalender
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - System: medium
    $name: Systeemmonitor
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Battery: medium
    $name: Batterij
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Note: medium
    $name: Notitie
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Countdown: medium
    $name: Aftellen
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Timer: medium
    $name: Focus-timer
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - World: medium
    $name: Wereldklok
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Net: medium
    $name: Netwerksnelheid
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Progress: medium
    $name: Voortgang
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Quote: medium
    $name: Spreuk van de dag
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Storage: medium
    $name: Opslag
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
  - Claude: large
    $name: Claude-gebruik
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
      - xlarge: Extra groot
- Countdown:
  - Name: Vakantie
    $name: Waar tel je naartoe
  - Date: "2027-07-01"
    $name: Datum (jjjj-mm-dd)
- Timer:
  - Minutes: 25
    $name: Duur van de timer
    $min: 1
    $max: 120
- World:
  - Cities: "Londen, New York, Tokio"
    $name: Steden (gescheiden door komma's)
    $description: "Kies uit: Amsterdam, Londen, Parijs, New York, Los Angeles, Chicago, Toronto, Tokio, Seoul, Beijing, Singapore, Sydney, Auckland, Dubai, Delhi, Moskou, Sao Paulo."
- Behavior:
  - HoldToMove: true
    $name: Vergrendeld tot je lang indrukt
    $description: "Aan: widgets staan vast. Houd een widget even ingedrukt, dan wiebelen ze en kun je ze slepen, verwijderen of van grootte veranderen. Uit: je kunt ze altijd direct slepen."
  - DesktopMenu: true
    $name: Lang op het bureaublad indrukken opent de widgetgalerij
  - HoldTime: medium
    $name: Hoe lang indrukken
    $options:
      - short: Kort
      - medium: Middel
      - long: Lang
  - Snap: true
    $name: Raster
    $description: "Aan: een widget klikt bij het slepen vast op een raster, en tegen de rand van het scherm."
  - GridSize: medium
    $name: Rastergrootte
    $options:
      - small: Klein
      - medium: Middel
      - large: Groot
  - Use24h: true
    $name: 24-uursklok
  - ShowSeconds: false
    $name: Seconden tonen
*/
// ==/WindhawkModSettings==

#include <winsock2.h>
#include <iphlpapi.h>
#include "../../sdk/backdrop.h"
#include "../../sdk/whlite_sdk.h"
#include "../../sdk/gfx.h"
#include "../../sdk/popup.h"

#include <windowsx.h>
#include <sddl.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

enum Type { T_CLOCK, T_ANALOG, T_CALENDAR, T_SYSTEM, T_BATTERY, T_NOTE, T_COUNTDOWN, T_TIMER, T_WORLD, T_NET, T_PROGRESS, T_QUOTE, T_STORAGE, T_CLAUDE, T_COUNT };
struct Def { const wchar_t* key; const wchar_t* name; float w, h; };
const Def kDef[T_COUNT] = {
    { L"Clock", wh::Tr(L"Digitale klok"), 300, 140 },   { L"Analog", wh::Tr(L"Analoge klok"), 190, 190 },  { L"Calendar", wh::Tr(L"Kalender"), 290, 300 },
    { L"System", wh::Tr(L"Systeemmonitor"), 290, 160 }, { L"Battery", wh::Tr(L"Batterij"), 160, 160 },     { L"Note", wh::Tr(L"Notitie"), 270, 160 },
    { L"Countdown", wh::Tr(L"Aftellen"), 230, 160 },    { L"Timer", wh::Tr(L"Focus-timer"), 200, 210 },       { L"World", wh::Tr(L"Wereldklok"), 290, 190 },
    { L"Net", wh::Tr(L"Netwerksnelheid"), 290, 160 },   { L"Progress", wh::Tr(L"Voortgang"), 320, 150 },     { L"Quote", wh::Tr(L"Spreuk van de dag"), 300, 150 },
    { L"Storage", wh::Tr(L"Opslag"), 290, 190 },        { L"Claude", wh::Tr(L"Claude-gebruik"), 520, 290 } };

struct Widget {
    int type = 0;
    float scale = 1.f;
    HWND hwnd = nullptr;
    std::unique_ptr<gfx::Surface> surf;
    ID2D1Bitmap1* kept = nullptr; unsigned long long keptOf = 0; POINT keptAt = {};   // how it looks, without the card that follows the pointer
    bool dark = false;   // dark text, on a bright part of the wallpaper
    int w = 0, h = 0;          // pixels
    int x = 0, y = 0;          // screen position, pixels
    bool placed = false;
    unsigned long long stamp = ~0ull;
    bool dragging = false; POINT grab = {};
    bool pressed = false, longDone = false; POINT press = {}; float phase = 0;
};

struct Cfg { bool on[T_COUNT] = {}; int size[T_COUNT] = {}; std::wstring note; bool hold = true, desktopMenu = true, h24 = true, secs = false, snap = true; int grid = 1, holdMs = 700, timerMin = 25; std::wstring cdName, cdDate, cities; } g_cfg;
const wchar_t* kSizeKey[4] = { L"small", L"medium", L"large", L"xlarge" };
const float kSizeScale[4] = { 0.8f, 1.f, 1.3f, 1.7f };
float g_cur = 1.f;   // scale of the widget being drawn

std::vector<std::unique_ptr<Widget>> g_w;
HWND g_msg = nullptr, g_prog = nullptr;
float g_dpi = 1.f;
float g_cpu = 0, g_ram = 0, g_disk = 0;
float g_down = 0, g_up = 0, g_hist[60] = {};   // bytes per second
struct Drive { wchar_t letter; float used; double freeGb, totalGb; std::wstring label; }; std::vector<Drive> g_drives;
struct TimerSt { bool running = false, done = false; ULONGLONG end = 0, remain = 0; } g_timer;
bool g_edit = false, g_menu = false, g_gallery = false, g_forcePanel = false; ULONGLONG g_editLast = 0;
gfx::Pacer g_editPace;   // the wobble in edit mode, one frame per display refresh
inline gfx::Pacer& GalPace() { static gfx::Pacer p; return p; }
int g_batt = -1; bool g_charging = false;
constexpr UINT_PTR kTick = 1;
constexpr const wchar_t* kClass = L"whlite_widget";

float U() { return g_dpi * g_cur; }

// ---- fonts -----------------------------------------------------------------------------------------------------------
std::map<std::wstring, IDWriteTextFormat*> g_fonts;
IDWriteTextFormat* Fmt(float px, DWRITE_FONT_WEIGHT wt, int align = 0, const wchar_t* fam = L"Segoe UI Variable Text") {
    wchar_t key[120]; swprintf(key, 120, L"%ls|%d|%d|%d", fam, (int)(px * 10), (int)wt, align);
    auto f = g_fonts.find(key);
    if (f != g_fonts.end()) return f->second;
    IDWriteTextFormat* t = gfx::Font(fam, px, wt);
    if (t) {
        int ha = align % 10;   // 10 and up: also centred vertically
        t->SetTextAlignment(ha == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : ha == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        if (align >= 10) t->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        t->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    g_fonts[key] = t;
    return t;
}
void DropFonts() { for (auto& [k, v] : g_fonts) if (v) v->Release(); g_fonts.clear(); }

// ---- colours ---------------------------------------------------------------------------------------------------------
wh::Backdrop g_soft; ULONGLONG g_softOf = 0; ID2D1Bitmap* g_softBmp = nullptr; RECT g_screen = {};   // the wallpaper, small and soft
bool g_dark = false;   // of the widget being drawn
D2D1_COLOR_F Ink(float a = 1.f) { if (a >= 0.4f) a = std::max(a, 0.78f); return g_dark ? D2D1::ColorF(0.05f, 0.05f, 0.07f, a) : D2D1::ColorF(1, 1, 1, a); }   // on glass grey text needs body; below 0.4 it is a fill
D2D1_COLOR_F Accent(float a = 1.f) { return D2D1::ColorF(0.04f, 0.52f, 1.f, a); }

void Txt(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c) {
    if (!f) return;
    if (c.r > 0.5f && c.a > 0.4f) for (float o : { 1.f, 2.f }) { br->SetColor(D2D1::ColorF(0, 0, 0, 0.26f)); rt->DrawText(s.c_str(), (UINT32)s.size(), f, D2D1::RectF(r.left, r.top + o, r.right, r.bottom + o), br); }
    br->SetColor(c);
    rt->DrawText(s.c_str(), (UINT32)s.size(), f, r, br);
}

void Arc(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float cx, float cy, float r, float startDeg, float sweepDeg, float width) {
    if (sweepDeg < 0.5f) return;
    ID2D1Factory* fac = nullptr; rt->GetFactory(&fac); if (!fac) return;
    ID2D1PathGeometry* pg = nullptr; ID2D1GeometrySink* sk = nullptr; ID2D1StrokeStyle* ss = nullptr;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
    fac->CreateStrokeStyle(sp, nullptr, 0, &ss);
    if (SUCCEEDED(fac->CreatePathGeometry(&pg)) && SUCCEEDED(pg->Open(&sk))) {
        auto pt = [&](float deg) { float a = deg * 3.14159265f / 180.f; return D2D1::Point2F(cx + r * std::cos(a), cy + r * std::sin(a)); };
        float s = std::min(sweepDeg, 359.9f);
        sk->BeginFigure(pt(startDeg), D2D1_FIGURE_BEGIN_HOLLOW);
        float done = 0;
        while (done < s - 0.01f) {   // arcs are added in pieces of at most 170 degrees
            float step = std::min(170.f, s - done);
            sk->AddArc(D2D1::ArcSegment(pt(startDeg + done + step), D2D1::SizeF(r, r), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            done += step;
        }
        sk->EndFigure(D2D1_FIGURE_END_OPEN); sk->Close();
        rt->DrawGeometry(pg, br, width, ss);
    }
    if (sk) sk->Release(); if (pg) pg->Release(); if (ss) ss->Release(); fac->Release();
}

// Frosted glass: the wallpaper behind it goes soft, so the widget stands out without being dark. A veil in the colour opposite to the text keeps that readable.
// sx, sy: where on the screen it lies. Without a soft picture (a video, another wallpaper program, the gallery) it is see-through black.
void Panel(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H, float rad, float sx, float sy) {
    D2D1_ROUNDED_RECT rr = { D2D1::RectF(0.5f, 0.5f, W - 0.5f, H - 0.5f), rad, rad };
    auto grad = [&](std::initializer_list<D2D1_GRADIENT_STOP> st, D2D1_POINT_2F q, auto draw) {
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* gb = nullptr; rt->CreateGradientStopCollection(st.begin(), (UINT32)st.size(), &gs);
        if (gs) rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, 0 }, q), gs, &gb);
        if (gb) { draw(gb); gb->Release(); } if (gs) gs->Release();
    };
    auto White = [](float a) { return D2D1::ColorF(1, 1, 1, a); };
    ID2D1BitmapBrush* bb = nullptr;
    if (!g_forcePanel && !g_soft.px.empty()) {
        constexpr int BW = wh::Backdrop::W, BH = wh::Backdrop::H;
        if (!g_softBmp) rt->CreateBitmap(D2D1::SizeU(BW, BH), g_soft.px.data(), BW * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)), &g_softBmp);
        if (g_softBmp) rt->CreateBitmapBrush(g_softBmp, D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR),
            D2D1::BrushProperties(1.f, D2D1::Matrix3x2F::Scale((g_screen.right - g_screen.left) / (float)BW, (g_screen.bottom - g_screen.top) / (float)BH) * D2D1::Matrix3x2F::Translation(g_screen.left - sx, g_screen.top - sy)), &bb);
    }
    if (bb) { rt->FillRoundedRectangle(rr, bb); bb->Release(); br->SetColor(g_dark ? White(0.40f) : D2D1::ColorF(0.03f, 0.03f, 0.05f, 0.30f)); } else br->SetColor(D2D1::ColorF(0, 0, 0, 0.62f));
    rt->FillRoundedRectangle(rr, br);
    grad({ { 0.f, White(0.14f) }, { 0.4f, White(0.03f) }, { 1.f, White(0.02f) } }, { 0, H }, [&](ID2D1Brush* b) { rt->FillRoundedRectangle(rr, b); });
    if (g_dark) { br->SetColor(D2D1::ColorF(0, 0, 0, 0.14f)); rt->DrawRoundedRectangle(rr, br, 1.f); }   // a white edge cannot be seen on white
    else grad({ { 0.f, White(0.55f) }, { 0.35f, White(0.22f) }, { 0.65f, White(0.18f) }, { 1.f, White(0.42f) } }, { W, H }, [&](ID2D1Brush* b) { rt->DrawRoundedRectangle(rr, b, 1.f); });
}

// ---- widget drawing ----------------------------------------------------------------------------------------------------
std::wstring DateText(const SYSTEMTIME& t, const wchar_t* fmt) {
    wchar_t b[80] = L"";
    GetDateFormatEx(wh::Loc(), 0, &t, fmt, b, 80, nullptr);
    return b;
}

void DrawClock(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME t; GetLocalTime(&t);
    wchar_t tm[24];
    if (g_cfg.h24) swprintf(tm, 24, g_cfg.secs ? L"%02d:%02d:%02d" : L"%02d:%02d", t.wHour, t.wMinute, t.wSecond);
    else swprintf(tm, 24, g_cfg.secs ? L"%d:%02d:%02d" : L"%d:%02d", t.wHour % 12 == 0 ? 12 : t.wHour % 12, t.wMinute, t.wSecond);
    std::wstring ts = tm; if (!g_cfg.h24) ts += t.wHour < 12 ? L" am" : L" pm";
    float fs = (g_cfg.secs ? 52.f : 66.f) * u;
    Txt(rt, br, ts, Fmt(fs, DWRITE_FONT_WEIGHT_LIGHT, 1, L"Segoe UI Variable Display"), D2D1::RectF(0, H * 0.5f - fs * 0.78f, W, H * 0.5f + fs * 0.4f), Ink(0.97f));
    std::wstring d = DateText(t, L"dddd d MMMM");
    Txt(rt, br, d, Fmt(17.f * u, DWRITE_FONT_WEIGHT_MEDIUM, 1), D2D1::RectF(0, H - 46.f * u, W, H - 14.f * u), Ink(0.6f));
}

void DrawAnalog(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME t; GetLocalTime(&t);
    float cx = W / 2, cy = H / 2, R = std::min(W, H) / 2 - 12.f * u;
    ID2D1Factory* fac = nullptr; rt->GetFactory(&fac); ID2D1StrokeStyle* ss = nullptr;
    if (fac) fac->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0, &ss);
    for (int i = 0; i < 60; i++) {
        float a = i * 6.f * 3.14159265f / 180.f, major = i % 5 == 0 ? 1.f : 0.f;
        float r1 = R - (major ? 11.f : 6.f) * u, r2 = R - 2.f * u;
        br->SetColor(Ink(major ? 0.85f : 0.3f));
        rt->DrawLine({ cx + std::sin(a) * r1, cy - std::cos(a) * r1 }, { cx + std::sin(a) * r2, cy - std::cos(a) * r2 }, br, (major ? 2.4f : 1.2f) * u, ss);
    }
    auto hand = [&](float deg, float len, float wid, D2D1_COLOR_F c) {
        float a = deg * 3.14159265f / 180.f; br->SetColor(c);
        rt->DrawLine({ cx - std::sin(a) * len * 0.12f, cy + std::cos(a) * len * 0.12f }, { cx + std::sin(a) * len, cy - std::cos(a) * len }, br, wid, ss);
    };
    hand((t.wHour % 12 + t.wMinute / 60.f) * 30.f, R * 0.5f, 5.f * u, Ink(0.95f));
    hand((t.wMinute + t.wSecond / 60.f) * 6.f, R * 0.78f, 3.4f * u, Ink(0.95f));
    if (g_cfg.secs) hand(t.wSecond * 6.f, R * 0.84f, 1.6f * u, Accent());
    br->SetColor(Accent()); rt->FillEllipse({ { cx, cy }, 4.5f * u, 4.5f * u }, br);
    if (ss) ss->Release(); if (fac) fac->Release();
}

void DrawCalendar(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME t; GetLocalTime(&t);
    std::wstring head = DateText(t, L"MMMM yyyy"); if (!head.empty()) head[0] = towupper(head[0]);
    Txt(rt, br, head, Fmt(19.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(20.f * u, 14.f * u, W - 20.f * u, 44.f * u), Ink(0.95f));
    static const wchar_t* dn[7] = { wh::Tr(L"ma"), wh::Tr(L"di"), wh::Tr(L"wo"), wh::Tr(L"do"), wh::Tr(L"vr"), wh::Tr(L"za"), wh::Tr(L"zo") };
    float cw = (W - 28.f * u) / 7.f, x0 = 14.f * u, y0 = 56.f * u, rh = (H - y0 - 12.f * u) / 7.f;
    for (int i = 0; i < 7; i++) Txt(rt, br, dn[i], Fmt(12.5f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 11), D2D1::RectF(x0 + i * cw, y0, x0 + (i + 1) * cw, y0 + rh), Ink(0.45f));
    SYSTEMTIME f = t; f.wDay = 1; FILETIME ft; SystemTimeToFileTime(&f, &ft); FileTimeToSystemTime(&ft, &f);
    int first = (f.wDayOfWeek + 6) % 7;   // Monday = 0
    static const int dm[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int days = dm[t.wMonth - 1] + (t.wMonth == 2 && ((t.wYear % 4 == 0 && t.wYear % 100 != 0) || t.wYear % 400 == 0) ? 1 : 0);
    for (int d = 1; d <= days; d++) {
        int idx = first + d - 1, col = idx % 7, row = idx / 7 + 1;
        D2D1_RECT_F r = D2D1::RectF(x0 + col * cw, y0 + row * rh, x0 + (col + 1) * cw, y0 + (row + 1) * rh);
        bool today = d == t.wDay;
        if (today) { br->SetColor(Accent()); rt->FillEllipse({ { (r.left + r.right) / 2, (r.top + r.bottom) / 2 }, std::min(cw, rh) / 2 - 1.f * u, std::min(cw, rh) / 2 - 1.f * u }, br); }
        wchar_t n[4]; swprintf(n, 4, L"%d", d);
        Txt(rt, br, n, Fmt(14.f * u, today ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, 11), r, today ? D2D1::ColorF(1, 1, 1, 1) : Ink(col >= 5 ? 0.55f : 0.9f));
    }
}

void Bar(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, D2D1_RECT_F r, float v, D2D1_COLOR_F c) {
    float h = r.bottom - r.top;
    br->SetColor(Ink(0.14f)); rt->FillRoundedRectangle({ r, h / 2, h / 2 }, br);
    float w = std::max(h, (r.right - r.left) * std::clamp(v, 0.f, 1.f));
    br->SetColor(c); rt->FillRoundedRectangle({ D2D1::RectF(r.left, r.top, r.left + w, r.bottom), h / 2, h / 2 }, br);
}

void DrawSystem(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U();
    struct Row { const wchar_t* n; float v; D2D1_COLOR_F c; } rows[3] = {
        { L"Processor", g_cpu, D2D1::ColorF(0.30f, 0.66f, 1.f, 1.f) }, { wh::Tr(L"Geheugen"), g_ram, D2D1::ColorF(0.70f, 0.50f, 1.f, 1.f) }, { wh::Tr(L"Schijf C:"), g_disk, D2D1::ColorF(1.f, 0.62f, 0.25f, 1.f) } };
    float rh = (H - 24.f * u) / 3.f;
    for (int i = 0; i < 3; i++) {
        float y = 12.f * u + i * rh;
        Txt(rt, br, rows[i].n, Fmt(14.f * u, DWRITE_FONT_WEIGHT_MEDIUM, 0), D2D1::RectF(20.f * u, y + 4.f * u, W * 0.6f, y + 26.f * u), Ink(0.9f));
        wchar_t p[8]; swprintf(p, 8, L"%d%%", (int)std::lround(rows[i].v * 100.f));
        Txt(rt, br, p, Fmt(14.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 2), D2D1::RectF(W * 0.5f, y + 4.f * u, W - 20.f * u, y + 26.f * u), Ink(0.7f));
        Bar(rt, br, D2D1::RectF(20.f * u, y + 30.f * u, W - 20.f * u, y + 38.f * u), rows[i].v, rows[i].c);
    }
}

void DrawBattery(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(), cx = W / 2, cy = H / 2 - 6.f * u, R = std::min(W, H) / 2 - 24.f * u;
    br->SetColor(Ink(0.14f)); rt->DrawEllipse({ { cx, cy }, R, R }, br, 9.f * u);
    float v = g_batt < 0 ? 0.f : g_batt / 100.f;
    br->SetColor(g_charging ? D2D1::ColorF(0.30f, 0.80f, 0.45f, 1.f) : v < 0.2f ? D2D1::ColorF(1.f, 0.35f, 0.32f, 1.f) : Accent());
    Arc(rt, br, cx, cy, R, -90.f, 360.f * v, 9.f * u);
    wchar_t b[16]; if (g_batt < 0) wcscpy(b, L"\u2013"); else swprintf(b, 16, L"%d%%", g_batt);
    Txt(rt, br, b, Fmt(30.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, L"Segoe UI Variable Display"), D2D1::RectF(cx - R, cy - 20.f * u, cx + R, cy + 20.f * u), Ink(0.96f));
    const wchar_t* st = g_batt < 0 ? wh::Tr(L"Geen batterij") : g_charging ? wh::Tr(L"Aan het opladen") : wh::Tr(L"Op batterij");
    Txt(rt, br, st, Fmt(12.5f * u, DWRITE_FONT_WEIGHT_MEDIUM, 1), D2D1::RectF(0, H - 28.f * u, W, H - 6.f * u), Ink(0.55f));
}

void DrawNote(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U();
    IDWriteTextFormat* f = Fmt(17.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0);
    if (!f) return;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    br->SetColor(Ink(0.92f));
    rt->DrawText(g_cfg.note.c_str(), (UINT32)g_cfg.note.size(), f, D2D1::RectF(20.f * u, 16.f * u, W - 20.f * u, H - 12.f * u), br);
}


// ---- more widgets ------------------------------------------------------------------------------------------------------
int DaysFromCivil(int y, unsigned m, unsigned d) {   // days since 1970-01-01
    y -= m <= 2; int era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int)doe - 719468;
}

void DrawCountdown(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME t; GetLocalTime(&t);
    int y, m, d;
    Txt(rt, br, g_cfg.cdName, Fmt(16.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1), D2D1::RectF(14.f * u, 14.f * u, W - 14.f * u, 40.f * u), Ink(0.9f));
    if (swscanf(g_cfg.cdDate.c_str(), L"%d-%d-%d", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31) {
        Txt(rt, br, wh::Tr(L"Stel een datum in"), Fmt(15.f * u, DWRITE_FONT_WEIGHT_NORMAL, 1), D2D1::RectF(0, H / 2 - 12.f * u, W, H / 2 + 12.f * u), Ink(0.6f));
        return;
    }
    int n = DaysFromCivil(y, m, d) - DaysFromCivil(t.wYear, t.wMonth, t.wDay);
    wchar_t big[16]; swprintf(big, 16, L"%d", std::abs(n));
    const wchar_t* sub = n == 0 ? wh::Tr(L"Vandaag!") : n > 0 ? (n == 1 ? wh::Tr(L"dag te gaan") : wh::Tr(L"dagen te gaan")) : (n == -1 ? wh::Tr(L"dag geleden") : wh::Tr(L"dagen geleden"));
    if (n == 0) wcscpy(big, L"\U0001F389");
    Txt(rt, br, big, Fmt(54.f * u, DWRITE_FONT_WEIGHT_LIGHT, 1, n == 0 ? L"Segoe UI Emoji" : L"Segoe UI Variable Display"), D2D1::RectF(0, 38.f * u, W, 108.f * u), Ink());
    Txt(rt, br, sub, Fmt(15.f * u, DWRITE_FONT_WEIGHT_MEDIUM, 1), D2D1::RectF(0, H - 40.f * u, W, H - 12.f * u), Ink(0.65f));
}

ULONGLONG TimerTotal() { return (ULONGLONG)g_cfg.timerMin * 60000ull; }
ULONGLONG TimerLeft() {
    if (g_timer.running) { ULONGLONG n = gfx::Ms(); return g_timer.end > n ? g_timer.end - n : 0; }
    return g_timer.remain ? g_timer.remain : TimerTotal();
}
void TimerClick() {
    if (g_timer.done) { g_timer = TimerSt(); return; }
    if (g_timer.running) { g_timer.remain = TimerLeft(); g_timer.running = false; }
    else { g_timer.end = gfx::Ms() + TimerLeft(); g_timer.running = true; }
}
void TimerReset() { g_timer = TimerSt(); }

void DrawTimer(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(), cx = W / 2, cy = H / 2 - 8.f * u, R = std::min(W, H) / 2 - 30.f * u;
    ULONGLONG left = TimerLeft(), total = TimerTotal();
    br->SetColor(Ink(0.14f)); rt->DrawEllipse({ { cx, cy }, R, R }, br, 8.f * u);
    float frac = total ? (float)left / (float)total : 0.f;
    br->SetColor(g_timer.done ? D2D1::ColorF(0.30f, 0.80f, 0.45f, 1.f) : D2D1::ColorF(1.f, 0.55f, 0.25f, 1.f));
    Arc(rt, br, cx, cy, R, -90.f, g_timer.done ? 359.f : 360.f * frac, 8.f * u);
    unsigned s = (unsigned)((left + 999) / 1000); wchar_t b[16]; swprintf(b, 16, L"%02u:%02u", s / 60, s % 60);
    Txt(rt, br, b, Fmt(34.f * u, DWRITE_FONT_WEIGHT_LIGHT, 1, L"Segoe UI Variable Display"), D2D1::RectF(cx - R, cy - 24.f * u, cx + R, cy + 24.f * u), Ink(0.97f));
    const wchar_t* hint = g_timer.done ? wh::Tr(L"Klaar! Tik om te resetten") : g_timer.running ? wh::Tr(L"Tik om te pauzeren") : g_timer.remain ? wh::Tr(L"Gepauzeerd, tik om verder te gaan") : wh::Tr(L"Tik om te starten");
    Txt(rt, br, hint, Fmt(12.5f * u, DWRITE_FONT_WEIGHT_MEDIUM, 1), D2D1::RectF(6.f * u, H - 30.f * u, W - 6.f * u, H - 8.f * u), Ink(0.55f));
}

struct City { const wchar_t* name; const wchar_t* zone; };
const City kCities[] = { { L"Amsterdam", L"W. Europe Standard Time" }, { L"Londen", L"GMT Standard Time" }, { L"Parijs", L"Romance Standard Time" }, { L"New York", L"Eastern Standard Time" },
    { L"Los Angeles", L"Pacific Standard Time" }, { L"Chicago", L"Central Standard Time" }, { L"Toronto", L"Eastern Standard Time" }, { L"Tokio", L"Tokyo Standard Time" },
    { L"Seoul", L"Korea Standard Time" }, { L"Beijing", L"China Standard Time" }, { L"Singapore", L"Singapore Standard Time" }, { L"Sydney", L"AUS Eastern Standard Time" },
    { L"Auckland", L"New Zealand Standard Time" }, { L"Dubai", L"Arabian Standard Time" }, { L"Delhi", L"India Standard Time" }, { L"Moskou", L"Russian Standard Time" },
    { L"Sao Paulo", L"E. South America Standard Time" } };

bool ZoneInfo(const wchar_t* zone, TIME_ZONE_INFORMATION* tz) {
    std::wstring key = std::wstring(L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\") + zone;
    BYTE b[44]; DWORD n = sizeof(b);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"TZI", RRF_RT_REG_BINARY, nullptr, b, &n) != ERROR_SUCCESS || n < 44) return false;
    *tz = {}; tz->Bias = *(LONG*)b; tz->StandardBias = *(LONG*)(b + 4); tz->DaylightBias = *(LONG*)(b + 8);
    memcpy(&tz->StandardDate, b + 12, 16); memcpy(&tz->DaylightDate, b + 28, 16);
    return true;
}

std::vector<std::wstring> SplitList(const std::wstring& s) {
    std::vector<std::wstring> out; size_t p = 0;
    while (p <= s.size()) {
        size_t c = s.find(L',', p); std::wstring a = s.substr(p, c == std::wstring::npos ? std::wstring::npos : c - p);
        while (!a.empty() && a.front() == L' ') a.erase(a.begin()); while (!a.empty() && a.back() == L' ') a.pop_back();
        if (!a.empty()) out.push_back(a);
        if (c == std::wstring::npos) break; p = c + 1;
    }
    return out;
}

void DrawWorld(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME utc, loc; GetSystemTime(&utc); GetLocalTime(&loc);
    struct Row { std::wstring name; SYSTEMTIME t; };
    std::vector<Row> rows;
    for (auto& nme : SplitList(g_cfg.cities)) {
        for (auto& c : kCities) if (_wcsicmp(c.name, nme.c_str()) == 0 || _wcsicmp(wh::Tr(c.name), nme.c_str()) == 0) {
            TIME_ZONE_INFORMATION tz; SYSTEMTIME l;
            if (ZoneInfo(c.zone, &tz) && SystemTimeToTzSpecificLocalTime(&tz, &utc, &l)) rows.push_back({ wh::Tr(c.name), l });
        }
        if (rows.size() >= 4) break;
    }
    if (rows.empty()) { Txt(rt, br, wh::Tr(L"Kies steden in de instellingen"), Fmt(14.f * u, DWRITE_FONT_WEIGHT_NORMAL, 1), D2D1::RectF(0, H / 2 - 12.f * u, W, H / 2 + 12.f * u), Ink(0.6f)); return; }
    float rh = (H - 16.f * u) / (float)rows.size();
    for (size_t i = 0; i < rows.size(); i++) {
        float y = 8.f * u + i * rh;
        if (i) { br->SetColor(Ink(0.1f)); rt->FillRectangle(D2D1::RectF(20.f * u, y, W - 20.f * u, y + 1.f), br); }
        int dd = DaysFromCivil(rows[i].t.wYear, rows[i].t.wMonth, rows[i].t.wDay) - DaysFromCivil(loc.wYear, loc.wMonth, loc.wDay);
        const wchar_t* day = dd == 0 ? wh::Tr(L"Vandaag") : dd > 0 ? wh::Tr(L"Morgen") : wh::Tr(L"Gisteren");
        Txt(rt, br, rows[i].name, Fmt(17.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(20.f * u, y + rh / 2 - 21.f * u, W * 0.55f, y + rh / 2 + 3.f * u), Ink(0.95f));
        Txt(rt, br, day, Fmt(12.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(20.f * u, y + rh / 2 + 1.f * u, W * 0.55f, y + rh / 2 + 20.f * u), Ink(0.5f));
        wchar_t b[16];
        if (g_cfg.h24) swprintf(b, 16, L"%02d:%02d", rows[i].t.wHour, rows[i].t.wMinute); else swprintf(b, 16, L"%d:%02d %ls", rows[i].t.wHour % 12 == 0 ? 12 : rows[i].t.wHour % 12, rows[i].t.wMinute, rows[i].t.wHour < 12 ? L"am" : L"pm");
        Txt(rt, br, b, Fmt(28.f * u, DWRITE_FONT_WEIGHT_LIGHT, 2, L"Segoe UI Variable Display"), D2D1::RectF(W * 0.4f, y + rh / 2 - 20.f * u, W - 20.f * u, y + rh / 2 + 20.f * u), Ink(0.97f));
    }
}

std::wstring Speed(float bps) {
    wchar_t b[32];
    if (bps >= 1048576.f) swprintf(b, 32, L"%.1f MB/s", bps / 1048576.f); else if (bps >= 1024.f) swprintf(b, 32, L"%.0f KB/s", bps / 1024.f); else swprintf(b, 32, L"%.0f B/s", bps);
    return b;
}

void DrawNet(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U();
    D2D1_COLOR_F cd = D2D1::ColorF(0.30f, 0.66f, 1.f, 1.f), cu = D2D1::ColorF(0.40f, 0.85f, 0.55f, 1.f);
    br->SetColor(cd); rt->FillEllipse({ { 26.f * u, 28.f * u }, 4.f * u, 4.f * u }, br);
    Txt(rt, br, L"Download", Fmt(12.5f * u, DWRITE_FONT_WEIGHT_MEDIUM, 0), D2D1::RectF(36.f * u, 18.f * u, W / 2, 40.f * u), Ink(0.6f));
    Txt(rt, br, Speed(g_down), Fmt(20.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(20.f * u, 38.f * u, W / 2, 66.f * u), Ink(0.97f));
    br->SetColor(cu); rt->FillEllipse({ { W / 2 + 16.f * u, 28.f * u }, 4.f * u, 4.f * u }, br);
    Txt(rt, br, L"Upload", Fmt(12.5f * u, DWRITE_FONT_WEIGHT_MEDIUM, 0), D2D1::RectF(W / 2 + 26.f * u, 18.f * u, W - 10.f * u, 40.f * u), Ink(0.6f));
    Txt(rt, br, Speed(g_up), Fmt(20.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(W / 2 + 10.f * u, 38.f * u, W - 10.f * u, 66.f * u), Ink(0.97f));
    float mx = 64.f * 1024.f; for (float v : g_hist) mx = std::max(mx, v);
    float x0 = 20.f * u, x1 = W - 20.f * u, yb = H - 16.f * u, yt = 82.f * u;
    ID2D1Factory* fac = nullptr; rt->GetFactory(&fac); ID2D1StrokeStyle* ss = nullptr;
    if (fac) fac->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND), nullptr, 0, &ss);
    br->SetColor(Ink(0.1f)); rt->FillRectangle(D2D1::RectF(x0, yb, x1, yb + 1.f), br);
    br->SetColor(cd);
    for (int i = 1; i < 60; i++) {
        float xa = x0 + (x1 - x0) * (i - 1) / 59.f, xb = x0 + (x1 - x0) * i / 59.f;
        float ya = yb - (yb - yt) * g_hist[i - 1] / mx, yb2 = yb - (yb - yt) * g_hist[i] / mx;
        rt->DrawLine({ xa, ya }, { xb, yb2 }, br, 2.f * u, ss);
    }
    if (ss) ss->Release(); if (fac) fac->Release();
}

void DrawProgress(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME t; GetLocalTime(&t);
    float day = (t.wHour * 3600.f + t.wMinute * 60.f + t.wSecond) / 86400.f;
    float week = (((t.wDayOfWeek + 6) % 7) + day) / 7.f;
    static const int dm[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (t.wYear % 4 == 0 && t.wYear % 100 != 0) || t.wYear % 400 == 0;
    int dim = dm[t.wMonth - 1] + (t.wMonth == 2 && leap ? 1 : 0), doy = t.wDay - 1; for (int i = 0; i < t.wMonth - 1; i++) doy += dm[i] + (i == 1 && leap ? 1 : 0);
    float month = (t.wDay - 1 + day) / dim, year = (doy + day) / (leap ? 366.f : 365.f);
    struct R { const wchar_t* n; float v; D2D1_COLOR_F c; } rs[4] = { { wh::Tr(L"Dag"), day, D2D1::ColorF(1.f, 0.45f, 0.40f, 1.f) }, { L"Week", week, D2D1::ColorF(1.f, 0.72f, 0.25f, 1.f) },
        { wh::Tr(L"Maand"), month, D2D1::ColorF(0.40f, 0.85f, 0.55f, 1.f) }, { wh::Tr(L"Jaar"), year, D2D1::ColorF(0.30f, 0.66f, 1.f, 1.f) } };
    float cw = W / 4.f, R = std::min(cw / 2 - 10.f * u, H / 2 - 30.f * u);
    for (int i = 0; i < 4; i++) {
        float cx = cw * (i + 0.5f), cy = H / 2 - 8.f * u;
        br->SetColor(Ink(0.14f)); rt->DrawEllipse({ { cx, cy }, R, R }, br, 6.f * u);
        br->SetColor(rs[i].c); Arc(rt, br, cx, cy, R, -90.f, 360.f * rs[i].v, 6.f * u);
        wchar_t b[8]; swprintf(b, 8, L"%d%%", (int)(rs[i].v * 100));
        Txt(rt, br, b, Fmt(14.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1), D2D1::RectF(cx - R, cy - 10.f * u, cx + R, cy + 12.f * u), Ink(0.95f));
        Txt(rt, br, rs[i].n, Fmt(12.5f * u, DWRITE_FONT_WEIGHT_MEDIUM, 1), D2D1::RectF(cx - cw / 2, H - 34.f * u, cx + cw / 2, H - 10.f * u), Ink(0.6f));
    }
}

const wchar_t* kQuotes[] = { wh::Tr(L"Kleine stappen brengen je ook ver."), wh::Tr(L"Begin waar je staat, gebruik wat je hebt."), wh::Tr(L"Rust is ook vooruitgang."), wh::Tr(L"Doe vandaag iets waar je morgen blij mee bent."),
    wh::Tr(L"Wie niet waagt, die niet wint."), wh::Tr(L"Alles begint met een eerste keer."), wh::Tr(L"Een goede dag begint met een goed idee."), wh::Tr(L"Focus op wat je kunt veranderen."),
    wh::Tr(L"Fouten maken is leren in actie."), wh::Tr(L"Geduld is de sleutel tot bijna alles."), wh::Tr(L"Even doorbijten, het wordt al lichter."), wh::Tr(L"Wat je aandacht geeft, groeit."),
    wh::Tr(L"Elke expert was ooit beginner."), wh::Tr(L"Maak het eerst werkend, dan mooi."), wh::Tr(L"Je bent verder dan je denkt.") };

void DrawQuote(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); SYSTEMTIME t; GetLocalTime(&t);
    int idx = (DaysFromCivil(t.wYear, t.wMonth, t.wDay) % 15 + 15) % 15;
    Txt(rt, br, L"“", Fmt(46.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0, L"Georgia"), D2D1::RectF(16.f * u, 4.f * u, 80.f * u, 56.f * u), Accent());
    IDWriteTextFormat* f = Fmt(18.f * u, DWRITE_FONT_WEIGHT_MEDIUM, 0);
    if (f) { f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP); Txt(rt, br, kQuotes[idx], f, D2D1::RectF(22.f * u, 44.f * u, W - 22.f * u, H - 12.f * u), Ink(0.94f)); }
}

// ---- Claude Code statistics, like the /stats screen: the session transcripts in %USERPROFILE%\.claude\projects are read once, each file from where it stopped ----
struct DayUse { long long msgs = 0, tok = 0, sess = 0; long long hour[24] = {}; std::map<int, long long> model; };
struct FileSt { long long off = 0; bool started = false; };
std::map<int, DayUse> g_use;                 // by local day number (days since 1601-01-01; Monday = 0 mod 7)
std::vector<std::string> g_models;
std::map<std::wstring, FileSt> g_files;
std::unordered_set<unsigned long long> g_ids;   // messages already counted: resumed sessions repeat old ones
CRITICAL_SECTION g_ucs; bool g_ucsInit = false;
volatile LONG g_scanBusy = 0, g_useVer = 0; ULONGLONG g_lastScan = 0, g_lastSave = 0, g_scanBytes = 0; bool g_useLoaded = false, g_dirtyUse = false;
int g_ctab = 0, g_crange = 0;               // Overview/Models, All/30d/7d

bool LocalTs(const char* ts, int& day, int& hour) {
    SYSTEMTIME st = {}; auto n = [&](int o, int l) { int v = 0; for (int i = 0; i < l; i++) v = v * 10 + (ts[o + i] - '0'); return v; };
    st.wYear = (WORD)n(0, 4); st.wMonth = (WORD)n(5, 2); st.wDay = (WORD)n(8, 2); st.wHour = (WORD)n(11, 2); st.wMinute = (WORD)n(14, 2); st.wSecond = (WORD)n(17, 2);
    FILETIME a, b; if (!SystemTimeToFileTime(&st, &a) || !FileTimeToLocalFileTime(&a, &b)) return false;
    ULONGLONG v = ((ULONGLONG)b.dwHighDateTime << 32) | b.dwLowDateTime;
    day = (int)(v / 864000000000ull); hour = (int)(v / 36000000000ull % 24);
    return true;
}
int TodayDay() { SYSTEMTIME s; GetLocalTime(&s); FILETIME a; SystemTimeToFileTime(&s, &a); return (int)((((ULONGLONG)a.dwHighDateTime << 32) | a.dwLowDateTime) / 864000000000ull); }
unsigned long long Fnv(std::string_view s) { unsigned long long h = 1469598103934665603ull; for (char c : s) { h ^= (unsigned char)c; h *= 1099511628211ull; } return h; }
long long NumAfter(std::string_view s, size_t from, std::string_view key) {
    size_t k = s.find(key, from); if (k == std::string_view::npos) return 0;
    long long v = 0; for (k += key.size(); k < s.size() && s[k] >= '0' && s[k] <= '9'; k++) v = v * 10 + (s[k] - '0');
    return v;
}
std::wstring UsageCache() { return wh::Root() + L"\\cache\\claude-stats.txt"; }
std::string ToUtf8(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr); std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr); return s; }
std::wstring FromUtf8(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n); return w; }
int ModelIdx(const std::string& m) {   // call with the lock held
    for (size_t i = 0; i < g_models.size(); i++) if (g_models[i] == m) return (int)i;
    g_models.push_back(m); return (int)g_models.size() - 1;
}

void LoadUsage() {
    HANDLE h = CreateFileW(UsageCache().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = GetFileSize(h, nullptr), got = 0; std::string d(n, 0);
    if (n && ReadFile(h, &d[0], n, &got, nullptr)) {
        EnterCriticalSection(&g_ucs);
        size_t pos = 0;
        while (pos < got) {
            size_t e = d.find('\n', pos); if (e == std::string::npos) e = got;
            std::string ln = d.substr(pos, e - pos); pos = e + 1;
            if (ln.size() < 3) continue;
            std::vector<std::string> f; for (size_t s = 0, k; s <= ln.size(); s = k + 1) { k = ln.find('\t', s); if (k == std::string::npos) k = ln.size(); f.push_back(ln.substr(s, k - s)); }
            if (ln[0] == 'D' && f.size() >= 7) {
                DayUse& u = g_use[atoi(f[1].c_str())]; u.msgs = atoll(f[2].c_str()); u.tok = atoll(f[3].c_str()); u.sess = atoll(f[4].c_str());
                const char* c = f[5].c_str(); for (int i = 0; i < 24 && *c; i++) { u.hour[i] = strtoll(c, (char**)&c, 10); if (*c == ',') c++; }
                c = f[6].c_str(); while (*c) { int mi = (int)strtol(c, (char**)&c, 10); if (*c == ':') c++; u.model[mi] = strtoll(c, (char**)&c, 10); if (*c == ';') c++; }
            } else if (ln[0] == 'M' && f.size() >= 3) { size_t i = (size_t)atoi(f[1].c_str()); if (g_models.size() <= i) g_models.resize(i + 1); g_models[i] = f[2]; }
            else if (ln[0] == 'I') { const char* c = ln.c_str() + 2; while (*c) { g_ids.insert(strtoull(c, (char**)&c, 16)); while (*c == ' ') c++; } }
            else if (ln[0] == 'F' && f.size() >= 4) { FileSt s; s.off = atoll(f[1].c_str()); s.started = f[2] == "1"; g_files[FromUtf8(f[3])] = s; }
        }
        LeaveCriticalSection(&g_ucs);
    }
    CloseHandle(h);
}

void SaveUsage() {
    std::string o; char b[64];
    EnterCriticalSection(&g_ucs);
    for (size_t i = 0; i < g_models.size(); i++) o += "M\t" + std::to_string(i) + "\t" + g_models[i] + "\n";
    for (auto& kv : g_use) {
        const DayUse& u = kv.second;
        o += "D\t" + std::to_string(kv.first) + "\t" + std::to_string(u.msgs) + "\t" + std::to_string(u.tok) + "\t" + std::to_string(u.sess) + "\t";
        for (int i = 0; i < 24; i++) o += std::to_string(u.hour[i]) + (i < 23 ? "," : "");
        o += "\t"; for (auto& m : u.model) o += std::to_string(m.first) + ":" + std::to_string(m.second) + ";";
        o += "\n";
    }
    int k = 0; for (unsigned long long id : g_ids) { if (k % 16 == 0) o += k ? "\nI" : "I"; snprintf(b, 64, " %llx", id); o += b; k++; }
    if (k) o += "\n";
    for (auto& kv : g_files) o += "F\t" + std::to_string(kv.second.off) + "\t" + (kv.second.started ? "1" : "0") + "\t" + ToUtf8(kv.first) + "\n";
    LeaveCriticalSection(&g_ucs);
    CreateDirectoryW((wh::Root() + L"\\cache").c_str(), nullptr);
    std::wstring tmp = UsageCache() + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { DWORD n; bool ok = WriteFile(h, o.data(), (DWORD)o.size(), &n, nullptr) && n == o.size(); CloseHandle(h); if (ok) MoveFileExW(tmp.c_str(), UsageCache().c_str(), MOVEFILE_REPLACE_EXISTING); }
}

bool ScanFile(const std::wstring& path, FileSt& fs) {
    bool sub = path.find(L"\\subagents\\") != std::wstring::npos;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; bool changed = false;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > fs.off) {
        LARGE_INTEGER to; to.QuadPart = fs.off; SetFilePointerEx(h, to, nullptr, FILE_BEGIN);
        std::string carry, buf(1 << 20, 0); DWORD got = 0; long long consumed = fs.off;
        while (ReadFile(h, &buf[0], (DWORD)buf.size(), &got, nullptr) && got) {
            carry.append(buf.data(), got);
            size_t pos = 0, e;
            while ((e = carry.find('\n', pos)) != std::string::npos) {
                std::string_view ln(carry.data() + pos, e - pos); pos = e + 1;
                bool isA = ln.substr(ln.size() > 6000 ? ln.size() - 6000 : 0).find("\"type\":\"assistant\"") != std::string_view::npos;   // the type sits next to the timestamp at the end of the line
                if (!isA && fs.started) continue;
                size_t tp = ln.rfind("\"timestamp\":\""); int day, hour;
                if (tp == std::string_view::npos || tp + 33 > ln.size() || !LocalTs(ln.data() + tp + 13, day, hour)) continue;
                EnterCriticalSection(&g_ucs);
                if (!fs.started) { fs.started = true; if (!sub) { g_use[day].sess++; g_use[day].hour[hour]++; } changed = true; }   // the peak hour counts when sessions start
                if (isA) {
                    DayUse& d = g_use[day]; if (!sub) d.msgs++; changed = true;
                    size_t u = ln.find("\"usage\":{"), ip = u == std::string_view::npos ? u : ln.rfind("\"id\":\"msg_", u);
                    if (ip != std::string_view::npos) {
                        size_t ie = ln.find('"', ip + 6);
                        if (ie != std::string_view::npos && g_ids.insert(Fnv(ln.substr(ip + 6, ie - ip - 6))).second) {
                            long long tk = NumAfter(ln, u, "\"input_tokens\":") + NumAfter(ln, u, "\"cache_creation_input_tokens\":") + NumAfter(ln, u, "\"cache_read_input_tokens\":") + NumAfter(ln, u, "\"output_tokens\":");
                            d.tok += tk;
                            size_t mp = ln.rfind("\"model\":\"", u);
                            if (mp != std::string_view::npos) { size_t me = ln.find('"', mp + 9); std::string m(ln.substr(mp + 9, me - mp - 9)); if (m.size() > 3 && m[0] != '<') d.model[ModelIdx(m)] += tk; }
                        }
                    }
                }
                LeaveCriticalSection(&g_ucs);
            }
            consumed += (long long)pos; carry.erase(0, pos);
            g_scanBytes += got; Sleep(2);   // spread the first read of a large history out instead of a CPU spike
        }
        EnterCriticalSection(&g_ucs); fs.off = consumed; LeaveCriticalSection(&g_ucs);
    }
    CloseHandle(h);
    return changed;
}

void WalkTranscripts(const std::wstring& dir, bool& changed) {
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { WalkTranscripts(full, changed); continue; }   // sub-agent runs (subagents folder) add tokens but are no sessions or messages
        size_t n = wcslen(fd.cFileName); if (n < 7 || _wcsicmp(fd.cFileName + n - 6, L".jsonl")) continue;
        EnterCriticalSection(&g_ucs); FileSt fs = g_files[full]; LeaveCriticalSection(&g_ucs);
        long long size = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (size <= fs.off) continue;
        if (ScanFile(full, fs)) changed = true;
        EnterCriticalSection(&g_ucs); g_files[full] = fs; LeaveCriticalSection(&g_ucs);
        changed = true;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

DWORD WINAPI UsageThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);   // low CPU and I/O priority: never in the way
    if (!g_useLoaded) { LoadUsage(); g_useLoaded = true; InterlockedIncrement(&g_useVer); }
    wchar_t up[MAX_PATH]; bool changed = false;
    if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH)) WalkTranscripts(std::wstring(up) + L"\\.claude\\projects", changed);
    if (changed) { g_dirtyUse = true; InterlockedIncrement(&g_useVer); }
    ULONGLONG now = gfx::Ms();
    if (g_dirtyUse && (g_scanBytes > (64ull << 20) || now - g_lastSave > 300000)) { SaveUsage(); g_dirtyUse = false; g_lastSave = now; }   // not on every 30 s delta
    g_scanBytes = 0;
    InterlockedExchange(&g_scanBusy, 0);
    static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
    if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);   // the read buffers and long lines are gone again
    return 0;
}

void MaybeScanUsage(ULONGLONG now) {
    if (!g_cfg.on[T_CLAUDE] || g_scanBusy || (g_lastScan && now - g_lastScan < 30000)) return;
    g_lastScan = now; InterlockedExchange(&g_scanBusy, 1);
    HANDLE t = CreateThread(nullptr, 0, UsageThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else InterlockedExchange(&g_scanBusy, 0);
}

std::wstring Thousands(long long v) { std::wstring s = std::to_wstring(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, L","); return s; }
std::wstring Big(double v) {
    wchar_t b[32];
    if (v >= 1e9) swprintf(b, 32, L"%.1fB", v / 1e9); else if (v >= 1e6) swprintf(b, 32, L"%.1fM", v / 1e6); else if (v >= 1e3) swprintf(b, 32, L"%.1fK", v / 1e3); else swprintf(b, 32, L"%.0f", v);
    return b;
}
std::wstring ModelName(const std::string& m) {   // claude-opus-5-5 -> Opus 5.5
    std::string s = m; if (s.rfind("claude-", 0) == 0) s = s.substr(7);
    std::wstring o; bool first = true, num = false;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == '-') continue;
        size_t e = s.find('-', i); if (e == std::string::npos) e = s.size();
        std::string part = s.substr(i, e - i); i = e;
        bool digits = !part.empty() && isdigit((unsigned char)part[0]);
        if (first) { part[0] = (char)toupper((unsigned char)part[0]); o = FromUtf8(part); first = false; }
        else o += (digits && num ? L"." : L" ") + FromUtf8(part);
        num = digits;
    }
    return o.empty() ? FromUtf8(m) : o;
}

std::wstring BigFine(double v) {   // the total grows by a few million per message: one decimal (4.2B) looked frozen
    wchar_t b[32];
    if (v >= 1e9) swprintf(b, 32, L"%.3fB", v / 1e9); else if (v >= 1e6) swprintf(b, 32, L"%.2fM", v / 1e6); else return Big(v);
    return b;
}
const float kHx = 12, kHy = 146, kHp = 16, kHc = 12.5f; const int kHcols = 31;   // activity map: origin, pitch, cell size, columns (design dip)
HWND g_tracked = nullptr; int g_chover = -1;                           // day under the cursor, -1 for none
int HeatDayAt(float x, float y, int today) {
    float fx = (x - kHx) / kHp, fy = (y - kHy) / kHp; int c = (int)std::floor(fx), r = (int)std::floor(fy);
    if (fx < 0 || fy < 0 || c >= kHcols || r >= 7) return -1;   // the gap between two days belongs to the day before it: the card must not blink while the pointer moves over the map
    int dd = today - ((kHcols - 1 - c) * 7 + ((today + 1) % 7 - r)); return dd > today ? -1 : dd;
}
// design coordinates (dip at scale 1): the tabs and range buttons are drawn and hit-tested from the same table
const D2D1_RECT_F kTabR[2] = { { 12, 10, 84, 36 }, { 90, 10, 152, 36 } };
const D2D1_RECT_F kRngR[3] = { { 390, 10, 424, 36 }, { 430, 10, 468, 36 }, { 474, 10, 508, 36 } };

void DrawClaudeTip(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br) {
    float u = U(); int today = TodayDay(); if (g_ctab) return;
    if (g_chover >= 0 && g_chover <= today) {   // hover: date and the day's numbers
        DayUse d; if (g_ucsInit) EnterCriticalSection(&g_ucs); auto it = g_use.find(g_chover); if (it != g_use.end()) d = it->second; if (g_ucsInit) LeaveCriticalSection(&g_ucs);
        FILETIME ft; ULONGLONG v = (ULONGLONG)g_chover * 864000000000ull + 432000000000ull; ft.dwLowDateTime = (DWORD)v; ft.dwHighDateTime = (DWORD)(v >> 32);
        SYSTEMTIME st; FileTimeToSystemTime(&ft, &st);
        static const wchar_t* mn[12] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
        static const wchar_t* wd[7] = { L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat", L"Sun" };
        wchar_t l1[48], l2[80]; swprintf(l1, 48, L"%ls, %ls %d, %d", wd[g_chover % 7], mn[st.wMonth - 1], st.wDay, st.wYear);
        if (d.msgs > 0) swprintf(l2, 80, L"%lld messages \u00B7 %ls tokens \u00B7 %lld session%ls", d.msgs, Big((double)d.tok).c_str(), d.sess, d.sess == 1 ? L"" : L"s"); else wcscpy(l2, L"No activity");
        int back = today - g_chover, row = (today + 1) % 7, c = kHcols - 1 - ((back + (6 - row)) / 7), r = ((row - back) % 7 + 7) % 7;
        float tw = 236.f, th = 44.f, cx = kHx + c * kHp + kHc / 2, cy = kHy + r * kHp;
        float tx = std::clamp(cx - tw / 2, 6.f, 520.f - tw - 6.f), ty = cy - th - 6.f; if (ty < 44.f) ty = cy + kHc + 6.f;
        D2D1_RECT_F bx = D2D1::RectF(tx * u, ty * u, (tx + tw) * u, (ty + th) * u);
        br->SetColor(D2D1::ColorF(0.10f, 0.10f, 0.12f, 0.97f)); rt->FillRoundedRectangle({ bx, 7.f * u, 7.f * u }, br);
        br->SetColor(D2D1::ColorF(1.f, 1.f, 1.f, 0.16f)); rt->DrawRoundedRectangle({ bx, 7.f * u, 7.f * u }, br, 1.f);
        Txt(rt, br, l1, Fmt(12.5f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(bx.left + 10.f * u, bx.top + 5.f * u, bx.right - 6.f * u, bx.top + 23.f * u), D2D1::ColorF(1.f, 1.f, 1.f, 0.97f));
        Txt(rt, br, l2, Fmt(11.5f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(bx.left + 10.f * u, bx.top + 23.f * u, bx.right - 6.f * u, bx.bottom - 3.f * u), D2D1::ColorF(1.f, 1.f, 1.f, 0.62f));
    }
}

void DrawClaude(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U(); int today = TodayDay();
    int minDay = g_crange == 0 ? 0 : g_crange == 1 ? today - 29 : today - 6;
    long long sess = 0, msgs = 0, tok = 0, days = 0, hours[24] = {}; std::map<int, long long> mt; std::map<int, long long> heat; std::vector<std::string> names; std::vector<int> act;
    if (g_ucsInit) EnterCriticalSection(&g_ucs);
    for (auto& kv : g_use) {
        const DayUse& d = kv.second;
        if (d.msgs > 0) act.push_back(kv.first);
        heat[kv.first] = d.msgs;
        if (kv.first < minDay) continue;
        sess += d.sess; msgs += d.msgs; tok += d.tok; if (d.msgs > 0) days++;
        for (int i = 0; i < 24; i++) hours[i] += d.hour[i];
        for (auto& m : d.model) mt[m.first] += m.second;
    }
    names = g_models;
    if (g_ucsInit) LeaveCriticalSection(&g_ucs);
    // streaks over all the days with activity
    long long longest = 0, run = 0, cur = 0; int prev = -100;
    for (int d : act) { run = d == prev + 1 ? run + 1 : 1; longest = std::max(longest, run); prev = d; }
    if (!act.empty() && (prev == today || prev == today - 1)) cur = run;
    int peak = -1; long long pm = 0; for (int i = 0; i < 24; i++) if (hours[i] > pm) { pm = hours[i]; peak = i; }
    int fav = -1; long long fm = 0; for (auto& m : mt) if (m.second > fm) { fm = m.second; fav = m.first; }

    // header: tabs left, range buttons right
    auto pill = [&](D2D1_RECT_F r, const wchar_t* s, bool on) {
        D2D1_RECT_F q = { r.left * u, r.top * u, r.right * u, r.bottom * u };
        br->SetColor(on ? Ink(0.94f) : Ink(0.13f)); rt->FillRoundedRectangle({ q, 9.f * u, 9.f * u }, br);
        Txt(rt, br, s, Fmt(12.5f * u, on ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM, 11), q, on ? (g_dark ? D2D1::ColorF(1, 1, 1, 1) : D2D1::ColorF(0.1f, 0.1f, 0.11f, 1.f)) : Ink(0.88f));
    };
    pill(kTabR[0], L"Overview", g_ctab == 0); pill(kTabR[1], L"Models", g_ctab == 1);
    pill(kRngR[0], L"All", g_crange == 0); pill(kRngR[1], L"30d", g_crange == 1); pill(kRngR[2], L"7d", g_crange == 2);

    if (g_ctab == 0) {
        std::wstring lab[8] = { L"Sessions", L"Messages", L"Total tokens", L"Active days", L"Current streak", L"Longest streak", L"Peak hour", L"Favorite model" }, val[8];
        val[0] = Thousands(sess); val[1] = Thousands(msgs); val[2] = tok ? BigFine((double)tok) : L"0"; val[3] = std::to_wstring(days);
        val[4] = std::to_wstring(cur) + L"d"; val[5] = std::to_wstring(longest) + L"d";
        val[6] = peak < 0 ? L"-" : std::to_wstring(peak % 12 == 0 ? 12 : peak % 12) + (peak < 12 ? L" AM" : L" PM");
        val[7] = fav >= 0 && fav < (int)names.size() ? ModelName(names[fav]) : L"-";
        float cw = (520.f - 24.f - 18.f) / 4.f;
        for (int i = 0; i < 8; i++) {
            float x = (12.f + (i % 4) * (cw + 6.f)) * u, y = (46.f + (i / 4) * 48.f) * u;
            br->SetColor(Ink(0.08f)); rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + cw * u, y + 42.f * u), 6.f * u, 6.f * u }, br);
            Txt(rt, br, lab[i], Fmt(11.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(x + 9.f * u, y + 5.f * u, x + cw * u - 4.f * u, y + 21.f * u), Ink(0.62f));
            Txt(rt, br, val[i], Fmt(15.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(x + 9.f * u, y + 20.f * u, x + cw * u - 4.f * u, y + 40.f * u), Ink(0.97f));
        }
        // activity map: columns are weeks (Sunday on top), the last one is this week
        float cell = kHc * u, pitch = kHp * u, x0 = kHx * u, y0 = kHy * u;
        int cols = kHcols, row = (today + 1) % 7;
        long long mx = 1; for (int c = 0; c < cols; c++) for (int r = 0; r < 7; r++) { int dd = today - ((cols - 1 - c) * 7 + (row - r)); auto it = heat.find(dd); if (dd <= today && it != heat.end()) mx = std::max(mx, it->second); }
        static const D2D1_COLOR_F lv[4] = { { 0.62f, 0.77f, 0.97f, 1.f }, { 0.42f, 0.62f, 0.94f, 1.f }, { 0.22f, 0.46f, 0.89f, 1.f }, { 0.14f, 0.33f, 0.80f, 1.f } };
        for (int c = 0; c < cols; c++) for (int r = 0; r < 7; r++) {
            int dd = today - ((cols - 1 - c) * 7 + (row - r)); if (dd > today) continue;
            auto it = heat.find(dd); long long m = it == heat.end() ? 0 : it->second;
            br->SetColor(m <= 0 ? Ink(0.08f) : lv[std::min(3, (int)(4.0 * m / (double)(mx + 1)))]);
            float x = x0 + c * pitch, y = y0 + r * pitch;
            rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + cell, y + cell), 2.f * u, 2.f * u }, br);
        }
        if (tok > 0) {
            double r = (double)tok / 182000.0, mag = 1; while (r / mag >= 100) mag *= 10;
            long long rr = (long long)(std::floor(r / mag + 0.5) * mag); if (rr < 1) rr = 1;
            Txt(rt, br, L"You've used ~" + Thousands(rr) + L"× more tokens than Pride and Prejudice", Fmt(11.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(12.f * u, 262.f * u, W - 12.f * u, 282.f * u), Ink(0.55f));
        } else if (g_scanBusy || !g_useLoaded) Txt(rt, br, L"Reading your Claude Code sessions…", Fmt(11.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(12.f * u, 262.f * u, W - 12.f * u, 282.f * u), Ink(0.55f));
    } else {
        std::vector<std::pair<long long, int>> v; for (auto& m : mt) v.push_back({ m.second, m.first });
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
        static const D2D1_COLOR_F pal[5] = { { 0.22f, 0.46f, 0.89f, 1.f }, { 0.85f, 0.47f, 0.34f, 1.f }, { 0.40f, 0.78f, 0.55f, 1.f }, { 0.70f, 0.55f, 0.95f, 1.f }, { 0.95f, 0.75f, 0.30f, 1.f } };
        for (int i = 0; i < (int)v.size() && i < 5; i++) {
            float y = (50.f + i * 38.f) * u, x0 = 12.f * u, x1 = W - 12.f * u; double share = tok ? (double)v[i].first / (double)tok : 0;
            std::wstring nm = v[i].second < (int)names.size() ? ModelName(names[v[i].second]) : L"-"; wchar_t pc[48]; swprintf(pc, 48, L"%.1f%%  ·  %ls", share * 100.0, Big((double)v[i].first).c_str());
            Txt(rt, br, nm, Fmt(13.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(x0, y, x1 - 140.f * u, y + 20.f * u), Ink(0.95f));
            Txt(rt, br, pc, Fmt(12.f * u, DWRITE_FONT_WEIGHT_NORMAL, 2), D2D1::RectF(x1 - 160.f * u, y + 1.f * u, x1, y + 21.f * u), Ink(0.6f));
            Bar(rt, br, D2D1::RectF(x0, y + 23.f * u, x1, y + 29.f * u), (float)share, pal[i]);
        }
        if (v.empty()) Txt(rt, br, L"No model data in this range yet.", Fmt(12.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(12.f * u, 60.f * u, W - 12.f * u, 90.f * u), Ink(0.55f));
    }
}

bool ClaudeHover(Widget& w, bool leave) {   // true when the day under the cursor changed
    int d = -1;
    if (!leave && g_ctab == 0) { POINT c; GetCursorPos(&c); float u = g_dpi * w.scale; d = HeatDayAt((c.x - w.x) / u, (c.y - w.y) / u, TodayDay()); }
    if (d == g_chover) return false;
    g_chover = d; return true;
}

bool ClaudeClick(Widget& w) {   // tabs and range buttons; true when something changed
    POINT c; GetCursorPos(&c); float u = g_dpi * w.scale, x = (c.x - w.x) / u, y = (c.y - w.y) / u;
    auto in = [&](const D2D1_RECT_F& r) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; };
    bool ch = false;
    for (int i = 0; i < 2; i++) if (in(kTabR[i]) && g_ctab != i) { g_ctab = i; g_chover = -1; ch = true; }   // kept in memory and saved on exit: a settings write would reload every widget
    for (int i = 0; i < 3; i++) if (in(kRngR[i]) && g_crange != i) { g_crange = i; ch = true; }
    return ch;
}

std::wstring Gb(double g) { wchar_t b[32]; if (g >= 1000) swprintf(b, 32, L"%.1f TB", g / 1024.0); else swprintf(b, 32, L"%.0f GB", g); return b; }

void DrawStorage(ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    float u = U();
    if (g_drives.empty()) return;
    if (g_drives.size() == 1) {   // one disk: a big ring with the numbers beside it
        const Drive& d = g_drives[0];
        float R = std::min(H / 2 - 24.f * u, 56.f * u), cx = 24.f * u + R + 8.f * u, cy = H / 2;
        br->SetColor(Ink(0.14f)); rt->DrawEllipse({ { cx, cy }, R, R }, br, 10.f * u);
        br->SetColor(d.used > 0.9f ? D2D1::ColorF(1.f, 0.40f, 0.35f, 1.f) : Accent()); Arc(rt, br, cx, cy, R, -90.f, 360.f * d.used, 10.f * u);
        wchar_t p[8]; swprintf(p, 8, L"%d%%", (int)std::lround(d.used * 100));
        Txt(rt, br, p, Fmt(24.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, L"Segoe UI Variable Display"), D2D1::RectF(cx - R, cy - 18.f * u, cx + R, cy + 12.f * u), Ink(0.97f));
        Txt(rt, br, wh::Tr(L"gebruikt"), Fmt(11.5f * u, DWRITE_FONT_WEIGHT_NORMAL, 1), D2D1::RectF(cx - R, cy + 10.f * u, cx + R, cy + 28.f * u), Ink(0.5f));
        float tx = cx + R + 22.f * u;
        wchar_t n[40]; swprintf(n, 40, L"%lc: %ls", d.letter, d.label.c_str());
        Txt(rt, br, n, Fmt(15.f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(tx, cy - 60.f * u, W - 12.f * u, cy - 36.f * u), Ink(0.96f));
        Txt(rt, br, Gb(d.freeGb), Fmt(26.f * u, DWRITE_FONT_WEIGHT_LIGHT, 0, L"Segoe UI Variable Display"), D2D1::RectF(tx, cy - 32.f * u, W - 12.f * u, cy + 4.f * u), Ink(0.97f));
        Txt(rt, br, wh::Tr(L"vrij"), Fmt(12.5f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(tx, cy + 4.f * u, W - 12.f * u, cy + 22.f * u), Ink(0.55f));
        Txt(rt, br, wh::Tr(L"van ") + Gb(d.totalGb), Fmt(12.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(tx, cy + 22.f * u, W - 8.f * u, cy + 40.f * u), Ink(0.5f));
        Txt(rt, br, Gb(d.totalGb - d.freeGb) + wh::Tr(L" gebruikt"), Fmt(12.f * u, DWRITE_FONT_WEIGHT_NORMAL, 0), D2D1::RectF(tx, cy + 40.f * u, W - 8.f * u, cy + 58.f * u), Ink(0.5f));
        return;
    }
    float rh = (H - 12.f * u) / (float)g_drives.size();
    for (size_t i = 0; i < g_drives.size(); i++) {
        const Drive& d = g_drives[i]; float y = 8.f * u + i * rh;
        wchar_t n[48]; swprintf(n, 48, L"%lc: %ls", d.letter, d.label.c_str());
        Txt(rt, br, n, Fmt(14.5f * u, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0), D2D1::RectF(20.f * u, y + rh / 2 - 26.f * u, W * 0.62f, y + rh / 2 - 4.f * u), Ink(0.95f));
        Txt(rt, br, Gb(d.freeGb) + wh::Tr(L" vrij van ") + Gb(d.totalGb), Fmt(12.f * u, DWRITE_FONT_WEIGHT_NORMAL, 2), D2D1::RectF(W * 0.35f, y + rh / 2 - 25.f * u, W - 20.f * u, y + rh / 2 - 4.f * u), Ink(0.55f));
        Bar(rt, br, D2D1::RectF(20.f * u, y + rh / 2 + 4.f * u, W - 20.f * u, y + rh / 2 + 12.f * u), d.used, d.used > 0.9f ? D2D1::ColorF(1.f, 0.40f, 0.35f, 1.f) : Accent());
    }
}

void DrawPanel(int type, ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H, float sx, float sy) {
    if (type != T_ANALOG) { Panel(rt, br, W, H, 24.f * U(), sx, sy); return; }
    const float r = std::min(W, H) / 2 - 4.f * U(), x = W / 2 - r, y = H / 2 - r; D2D1_MATRIX_3X2_F was; rt->GetTransform(&was);
    rt->SetTransform(D2D1::Matrix3x2F::Translation(x, y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was)); Panel(rt, br, 2 * r, 2 * r, r, sx + x, sy + y); rt->SetTransform(was);
}

void DrawBody(int type, ID2D1DeviceContext* rt, ID2D1SolidColorBrush* br, float W, float H) {
    switch (type) {
        case T_CLOCK: DrawClock(rt, br, W, H); break;
        case T_ANALOG: DrawAnalog(rt, br, W, H); break;
        case T_CALENDAR: DrawCalendar(rt, br, W, H); break;
        case T_SYSTEM: DrawSystem(rt, br, W, H); break;
        case T_BATTERY: DrawBattery(rt, br, W, H); break;
        case T_NOTE: DrawNote(rt, br, W, H); break;
        case T_COUNTDOWN: DrawCountdown(rt, br, W, H); break;
        case T_TIMER: DrawTimer(rt, br, W, H); break;
        case T_WORLD: DrawWorld(rt, br, W, H); break;
        case T_NET: DrawNet(rt, br, W, H); break;
        case T_PROGRESS: DrawProgress(rt, br, W, H); break;
        case T_QUOTE: DrawQuote(rt, br, W, H); break;
        case T_STORAGE: DrawStorage(rt, br, W, H); break;
        case T_CLAUDE: DrawClaude(rt, br, W, H); break;
    }
}

unsigned long long StampOf(const Widget& w, const SYSTEMTIME& t);
void Draw(Widget& w) {
    if (!w.surf) return;
    ID2D1DeviceContext* rt = w.surf->Begin();
    if (!rt) return;
    g_cur = w.scale;
    rt->SetTransform(D2D1::Matrix3x2F::Identity());   // the context keeps the wobble transform of the previous frame otherwise
    float W = (float)w.w, H = (float)w.h, u = U();
    ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br);
    if (br) {
        // Drawing a widget costs 3 to 10 ms, showing a picture of it a fraction: the wobble, dragging and the card on the activity map only move that picture.
        SYSTEMTIME t; GetLocalTime(&t); unsigned long long of = StampOf(w, t); if (w.type == T_CLAUDE) of /= 100000;   // without the day under the pointer
        if (g_soft.px.empty()) w.dark = false; else { const float l = g_soft.Light({ w.x, w.y, w.x + w.w, w.y + w.h }, g_screen); w.dark = l > (w.dark ? 0.52f : 0.62f); }
        g_dark = w.dark; of = of * 4 + w.dark * 2 + w.dragging; const POINT at = w.dragging ? POINT{} : POINT{ w.x, w.y };   // in your hand the glass slides over the wallpaper, so there the picture is without it
        if (!w.kept || w.keptOf != of || w.keptAt.x != at.x || w.keptAt.y != at.y || w.stamp == ~0ull) {
            if (!w.dragging) DrawPanel(w.type, rt, br, W, H, (float)w.x, (float)w.y);
            DrawBody(w.type, rt, br, W, H); rt->Flush(); gfx::Release(w.kept);
            D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
            if (SUCCEEDED(rt->CreateBitmap({ (UINT32)w.w, (UINT32)w.h }, nullptr, 0, &bp, &w.kept)) && FAILED(w.kept->CopyFromRenderTarget(nullptr, rt, nullptr))) gfx::Release(w.kept);
            w.keptOf = of; w.keptAt = at; w.stamp = StampOf(w, t); rt->Clear(D2D1::ColorF(0, 0.f));
        }
        if (g_edit && !w.dragging) {   // jiggle mode: a small wobble, like on a phone; the one in your hand hangs still
            float ang = std::sin(gfx::Ms() / 70.0 + w.phase) * 1.1f;
            rt->SetTransform(D2D1::Matrix3x2F::Scale(0.95f, 0.95f, D2D1::Point2F(W / 2, H / 2)) * D2D1::Matrix3x2F::Rotation(ang, D2D1::Point2F(W / 2, H / 2)));
        }
        if (w.dragging || !w.kept) DrawPanel(w.type, rt, br, W, H, (float)w.x, (float)w.y);
        if (w.kept) rt->DrawBitmap(w.kept); else DrawBody(w.type, rt, br, W, H);
        if (w.type == T_CLAUDE && !g_edit) DrawClaudeTip(rt, br);
        if (g_edit) {   // delete badge
            br->SetColor(D2D1::ColorF(0.95f, 0.27f, 0.25f, 1.f)); rt->FillEllipse({ { 14.f * u, 14.f * u }, 11.f * u, 11.f * u }, br);
            br->SetColor(D2D1::ColorF(1, 1, 1, 1)); rt->FillRoundedRectangle({ D2D1::RectF(8.f * u, 12.5f * u, 20.f * u, 15.5f * u), 1.5f * u, 1.5f * u }, br);
        }
        br->Release();
    }
    w.surf->End(0);   // never wait for the screen: the desktop, and with it the pointer, would wait too
}

// Whose wallpaper is on the desktop? Ours leaves a soft picture; of Windows' own we make one; of another program we know nothing.
void LoadSoft() {
    static const ULONGLONG start = gfx::Ms(); static std::wstring from; HWND prog = FindWindowW(L"Progman", nullptr), ours = prog ? FindWindowExW(prog, nullptr, L"whlite_wallpaper", nullptr) : nullptr; std::wstring path;
    if ((ours && IsWindowVisible(ours)) || gfx::Ms() - start < 8000) path = wh::Backdrop::Path();   // at logon ours may still be on its way
    else {
        bool other = false;
        EnumChildWindows(prog, [](HWND h, LPARAM p) -> BOOL { wchar_t c[64] = L""; GetClassNameW(h, c, 64); RECT r; GetWindowRect(h, &r); if (IsWindowVisible(h) && r.right - r.left > 700 && wcsncmp(c, L"whlite_", 7) && wcscmp(c, L"SHELLDLL_DefView") && wcscmp(c, L"SysListView32") && wcscmp(c, L"WorkerW")) *(bool*)p = true; return TRUE; }, (LPARAM)&other);
        wchar_t b[MAX_PATH] = L""; if (!other) SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, b, 0); path = b;
    }
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    const ULONGLONG of = path.empty() ? 0 : wh::Backdrop::Written(path); if (of == g_softOf && path == from && EqualRect(&g_screen, &mi.rcMonitor)) return;
    g_softOf = of; from = path; g_screen = mi.rcMonitor; g_soft.px.clear(); gfx::Release(g_softBmp);
    if (of && path == wh::Backdrop::Path()) g_soft.Load();
    else if (of) {   // cut to the shape of the screen, as Windows does by default
        const int w = 960, h = std::max(1, (int)(w * (g_screen.bottom - g_screen.top) / std::max(1L, g_screen.right - g_screen.left))); IWICBitmapDecoder* d = nullptr; IWICBitmapFrameDecode* f = nullptr; IWICBitmapScaler* sc = nullptr; UINT iw = 0, ih = 0;
        if (SUCCEEDED(gfx::F().wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &f)) && SUCCEEDED(f->GetSize(&iw, &ih)) && iw && ih && SUCCEEDED(gfx::F().wic->CreateBitmapScaler(&sc))) {
            const double k = std::max((double)w / iw, (double)h / ih); const int sw = std::max(w, (int)std::lround(iw * k)), sh = std::max(h, (int)std::lround(ih * k));
            if (SUCCEEDED(sc->Initialize(f, sw, sh, WICBitmapInterpolationModeFant))) if (IWICBitmap* b = gfx::WicPremultiplied(sc)) {
                std::vector<unsigned> px((size_t)w * h); WICRect r = { (sw - w) / 2, (sh - h) / 2, w, h }; if (SUCCEEDED(b->CopyPixels(&r, w * 4, (UINT)px.size() * 4, (BYTE*)px.data()))) { g_soft.Rows(px.data(), w, h, 0, h); g_soft.Soften(); } b->Release();
            }
        }
        gfx::Release(sc); gfx::Release(f); gfx::Release(d);
    }
    for (auto& w : g_w) w->stamp = ~0ull;
}

// ---- windows ---------------------------------------------------------------------------------------------------------------
HWND FindProg() { return FindWindowW(L"Progman", nullptr); }

POINT ToProg(int sx, int sy) {   // screen -> client coordinates of Progman
    POINT p = { sx, sy };
    if (g_prog) ScreenToClient(g_prog, &p);
    return p;
}

void Move(Widget& w) {
    POINT p = ToProg(w.x, w.y);
    SetWindowPos(w.hwnd, nullptr, p.x, p.y, w.w, w.h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Raise() {   // above the wallpaper (also the Wallpaper Engine window) and the desktop icons, below every normal window
    for (auto it = g_w.rbegin(); it != g_w.rend(); ++it) if ((*it)->hwnd) SetWindowPos((*it)->hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void Size(Widget& w) { w.scale = kSizeScale[g_cfg.size[w.type]]; w.w = (int)std::lround(kDef[w.type].w * g_dpi * w.scale); w.h = (int)std::lround(kDef[w.type].h * g_dpi * w.scale); }

void Clamp(Widget& w) {
    HMONITOR m = MonitorFromPoint({ w.x + w.w / 2, w.y + w.h / 2 }, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(m, &mi);
    w.x = std::clamp(w.x, (int)mi.rcMonitor.left + 4, std::max((int)mi.rcMonitor.left + 4, (int)mi.rcMonitor.right - w.w - 4));
    w.y = std::clamp(w.y, (int)mi.rcMonitor.top + 4, std::max((int)mi.rcMonitor.top + 4, (int)mi.rcMonitor.bottom - w.h - 4));
}

// ---- no overlap: widgets never sit on or behind each other ------------------------------------------------------------------
bool Hits(const Widget& w, int x, int y, int gap) {
    for (auto& o : g_w) {
        if (o.get() == &w || !o->placed || !o->hwnd) continue;
        if (x < o->x + o->w + gap && x + w.w + gap > o->x && y < o->y + o->h + gap && y + w.h + gap > o->y) return true;
    }
    return false;
}

bool Fits(const Widget& w, int x, int y, const MONITORINFO& mi) {
    return x >= mi.rcMonitor.left + 4 && y >= mi.rcMonitor.top + 4 && x + w.w <= mi.rcMonitor.right - 4 && y + w.h <= mi.rcMonitor.bottom - 4;
}

// Dragging: the other widgets are walls. w goes from where it is towards x, y, first sideways and then up or down, and stops against the first one in its way: so it slides along
// them and never passes through, however fast the pointer went.
void Slide(Widget& w, int x, int y) {
    const int gap = (int)std::lround(8.f * g_dpi); const int x0 = w.x, y0 = w.y;
    auto each = [&](auto f) { for (auto& o : g_w) if (o.get() != &w && o->placed && o->hwnd && !(x0 < o->x + o->w + gap && x0 + w.w + gap > o->x && y0 < o->y + o->h + gap && y0 + w.h + gap > o->y)) f(*o); };   // one it already lies on does not hold it
    each([&](Widget& o) { if (y0 < o.y + o.h + gap && y0 + w.h + gap > o.y) { if (x0 < o.x) x = std::min(x, o.x - gap - w.w); else x = std::max(x, o.x + o.w + gap); } });
    each([&](Widget& o) { if (x < o.x + o.w + gap && x + w.w + gap > o.x) { if (y0 < o.y) y = std::min(y, o.y - gap - w.h); else y = std::max(y, o.y + o.h + gap); } });
    w.x = x; w.y = y;
}

// Moves w to the nearest free spot (flush against the widget it would overlap, or anywhere on the monitor as a last resort).
void Resolve(Widget& w) {
    int gap = (int)std::lround(8.f * g_dpi);
    if (!Hits(w, w.x, w.y, gap)) return;
    HMONITOR m = MonitorFromPoint({ w.x + w.w / 2, w.y + w.h / 2 }, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(m, &mi);
    long long best = -1; int bx = w.x, by = w.y;
    auto tryPos = [&](int x, int y) {
        if (!Fits(w, x, y, mi) || Hits(w, x, y, gap)) return;
        long long d = (long long)(x - w.x) * (x - w.x) + (long long)(y - w.y) * (y - w.y);
        if (best < 0 || d < best) { best = d; bx = x; by = y; }
    };
    for (auto& o : g_w) {
        if (o.get() == &w || !o->placed || !o->hwnd) continue;
        tryPos(o->x - w.w - gap, w.y); tryPos(o->x + o->w + gap, w.y); tryPos(w.x, o->y - w.h - gap); tryPos(w.x, o->y + o->h + gap);
        tryPos(o->x - w.w - gap, o->y); tryPos(o->x + o->w + gap, o->y); tryPos(o->x, o->y - w.h - gap); tryPos(o->x, o->y + o->h + gap);
    }
    if (best < 0) {   // boxed in: scan the whole monitor
        int step = std::max(10, (int)(10.f * g_dpi));
        for (int y = mi.rcMonitor.top + 4; y + w.h <= mi.rcMonitor.bottom - 4; y += step)
            for (int x = mi.rcMonitor.left + 4; x + w.w <= mi.rcMonitor.right - 4; x += step) tryPos(x, y);
    }
    if (best >= 0) { w.x = bx; w.y = by; }
}

void SavePos(Widget& w) { wchar_t v[40]; swprintf(v, 40, L"%d,%d", w.x, w.y); wh::S().SetStr((std::wstring(L"Pos.") + kDef[w.type].key).c_str(), v); }

bool LoadPos(Widget& w) {
    std::wstring s = wh::S().Str((std::wstring(L"Pos.") + kDef[w.type].key).c_str(), L"");
    int x, y;
    if (swscanf(s.c_str(), L"%d,%d", &x, &y) != 2) return false;
    w.x = x; w.y = y; return true;
}

// Default places: columns along the right edge, top to bottom, then further left; never on top of another widget.
void AutoPlace() {
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int step = std::max(10, (int)(20.f * g_dpi)), pad = (int)(40.f * g_dpi);
    for (auto& up : g_w) {
        Widget& w = *up;
        if (w.placed) continue;
        bool done = false;
        for (int x = wa.right - pad - w.w; x >= wa.left + pad && !done; x -= step)
            for (int y = wa.top + pad; y + w.h <= wa.bottom - pad && !done; y += step) {
                bool hit = false;
                for (auto& o : g_w) if (o->placed && o.get() != &w && x < o->x + o->w + step && x + w.w + step > o->x && y < o->y + o->h + step && y + w.h + step > o->y) { hit = true; break; }
                if (!hit) { w.x = x; w.y = y; done = true; }
            }
        if (!done) { w.x = wa.right - pad - w.w; w.y = wa.top + pad; }
        w.placed = true; Clamp(w); Resolve(w); SavePos(w);
    }
}

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp);

// ---- snap grid ---------------------------------------------------------------------------------------------------------
const float kGridDip[3] = { 10.f, 20.f, 40.f };
struct GridWin { HWND hwnd = nullptr; std::unique_ptr<gfx::Surface> surf; } g_grid;

float Cell() { return kGridDip[g_cfg.grid] * g_dpi; }

// The window's left/top edge (or right/bottom edge) lands on the nearest grid line of its monitor.
void Snap(Widget& w) {
    if (!g_cfg.snap) return;
    HMONITOR m = MonitorFromPoint({ w.x + w.w / 2, w.y + w.h / 2 }, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(m, &mi);
    float c = Cell();
    auto line = [&](int v, int origin) { return origin + (int)std::lround((v - origin) / c) * c; };
    auto pick = [&](int pos, int size, int origin) {
        int a = (int)std::lround(line(pos, origin)), b = (int)std::lround(line(pos + size, origin)) - size;
        return std::abs(a - pos) <= std::abs(b - pos) ? a : b;
    };
    w.x = pick(w.x, w.w, mi.rcMonitor.left); w.y = pick(w.y, w.h, mi.rcMonitor.top);
}

void Raise();

void ShowGrid(const Widget& w) {
    if (!g_cfg.snap || g_grid.hwnd || !g_prog) return;
    HMONITOR m = MonitorFromPoint({ w.x + w.w / 2, w.y + w.h / 2 }, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(m, &mi);
    int W = mi.rcMonitor.right - mi.rcMonitor.left, H = mi.rcMonitor.bottom - mi.rcMonitor.top;
    static bool reg = false;
    if (!reg) { WNDCLASSW gc = {}; gc.lpfnWndProc = DefWindowProcW; gc.hInstance = GetModuleHandleW(nullptr); gc.lpszClassName = L"whlite_widget_grid"; RegisterClassW(&gc); reg = true; }
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"whlite_widget_grid", L"", WS_POPUP, 0, 0, W, H, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);   // layered: otherwise the whole screen is cut out of the wallpaper window below
    if (!h) return;
    SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
    SetParent(h, g_prog);
    LONG st = GetWindowLongW(h, GWL_STYLE); st = (st & ~WS_POPUP) | WS_CHILD | WS_VISIBLE; SetWindowLongW(h, GWL_STYLE, st);
    POINT p = { mi.rcMonitor.left, mi.rcMonitor.top }; ScreenToClient(g_prog, &p);
    SetWindowPos(h, HWND_TOP, p.x, p.y, W, H, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    auto s = std::make_unique<gfx::Surface>();
    if (!s->Create(h, W, H)) { DestroyWindow(h); return; }
    if (ID2D1DeviceContext* rt = s->Begin()) {
        ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br);
        if (br) {
            float c = Cell(), r = std::max(1.2f, 1.6f * g_dpi);
            br->SetColor(D2D1::ColorF(0, 0, 0, 0.18f)); rt->FillRectangle(D2D1::RectF(0, 0, (float)W, (float)H), br);   // slight dimming so the dots read on any wallpaper
            for (float y = 0; y <= H; y += c) for (float x = 0; x <= W; x += c) {
                br->SetColor(D2D1::ColorF(1, 1, 1, 0.55f)); rt->FillEllipse({ { x, y }, r, r }, br);
            }
            br->Release();
        }
        s->End();
    }
    g_grid.hwnd = h; g_grid.surf = std::move(s);
    Raise();
}

void HideGrid() {
    g_grid.surf.reset();
    if (g_grid.hwnd) DestroyWindow(g_grid.hwnd);
    g_grid.hwnd = nullptr;
}

bool Attach(Widget& w) {
    g_prog = FindProg();
    if (!g_prog) return false;
    if (!w.hwnd) {
        // WS_EX_LAYERED: without it the system treats the widget as opaque and cuts its rectangle out of the wallpaper window below, so the glass showed the old static Windows wallpaper
        w.hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP, 0, 0, w.w, w.h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!w.hwnd) return false;
        SetLayeredWindowAttributes(w.hwnd, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(w.hwnd, GWLP_USERDATA, (LONG_PTR)&w);
    }
    SetParent(w.hwnd, g_prog);
    LONG st = GetWindowLongW(w.hwnd, GWL_STYLE); st = (st & ~WS_POPUP) | WS_CHILD | WS_VISIBLE; SetWindowLongW(w.hwnd, GWL_STYLE, st);
    POINT p = ToProg(w.x, w.y);
    SetWindowPos(w.hwnd, HWND_TOP, p.x, p.y, w.w, w.h, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return true;
}

bool Build(Widget& w) {
    Size(w);
    if (!w.placed && LoadPos(w)) { w.placed = true; Clamp(w); int ox = w.x, oy = w.y; Resolve(w); if (w.x != ox || w.y != oy) SavePos(w); }
    if (!w.placed) { AutoPlace(); }
    if (!Attach(w)) return false;
    w.surf = std::make_unique<gfx::Surface>();
    if (!w.surf->Create(w.hwnd, w.w, w.h)) { w.surf.reset(); return false; }
    w.stamp = ~0ull;
    return true;
}

void DestroyW(Widget& w) {
    gfx::Release(w.kept); w.surf.reset();
    if (w.hwnd && IsWindow(w.hwnd)) { SetWindowLongPtrW(w.hwnd, GWLP_USERDATA, 0); DestroyWindow(w.hwnd); }
    w.hwnd = nullptr;
}

Widget* Find(int type) { for (auto& w : g_w) if (w->type == type) return w.get(); return nullptr; }

void LoadCfg() {
    auto& s = wh::S();
    for (int i = 0; i < T_COUNT; i++) g_cfg.on[i] = s.Bool((std::wstring(L"Widgets.") + kDef[i].key).c_str(), i == T_CLOCK);
    static bool sel = false; if (!sel) { sel = true; g_ctab = s.Int(L"Claude.Tab", 0) ? 1 : 0; g_crange = std::clamp(s.Int(L"Claude.Range", 0), 0, 2); }
    for (int i = 0; i < T_COUNT; i++) {
        std::wstring v = s.Str((std::wstring(L"Size.") + kDef[i].key).c_str(), L"medium"); g_cfg.size[i] = 1;
        for (int k = 0; k < 4; k++) if (v == kSizeKey[k]) g_cfg.size[i] = k;
    }
    g_cfg.snap = s.Bool(L"Behavior.Snap", true);
    { std::wstring gs = s.Str(L"Behavior.GridSize", L"medium"); g_cfg.grid = gs == L"small" ? 0 : gs == L"large" ? 2 : 1; }
    g_cfg.hold = s.Bool(L"Behavior.HoldToMove", true);
    g_cfg.desktopMenu = s.Bool(L"Behavior.DesktopMenu", true);
    { std::wstring ht = s.Str(L"Behavior.HoldTime", L"medium"); g_cfg.holdMs = ht == L"short" ? 400 : ht == L"long" ? 1100 : 700; }
    g_cfg.timerMin = std::clamp(s.Int(L"Timer.Minutes", 25), 1, 120);
    g_cfg.cdName = s.Str(L"Countdown.Name", wh::Tr(L"Vakantie")); g_cfg.cdDate = s.Str(L"Countdown.Date", L"2027-07-01");
    g_cfg.cities = s.Str(L"World.Cities", L"Londen, New York, Tokio");
    g_cfg.h24 = s.Bool(L"Behavior.Use24h", true);
    g_cfg.secs = s.Bool(L"Behavior.ShowSeconds", false);
    g_cfg.note = s.Str(L"Widgets.NoteText", wh::Tr(L"Typ hier je notitie in de instellingen."));
}

// Creates/removes windows to match the settings and resizes them after a scale change.
void Sync() {
    for (int i = 0; i < T_COUNT; i++) {
        Widget* w = Find(i);
        if (g_cfg.on[i] && !w) { auto n = std::make_unique<Widget>(); n->type = i; g_w.push_back(std::move(n)); w = g_w.back().get(); Build(*w); }
        else if (!g_cfg.on[i] && w) { DestroyW(*w); g_w.erase(std::find_if(g_w.begin(), g_w.end(), [&](auto& p) { return p.get() == w; })); continue; }
        if (w && w->hwnd && kSizeScale[g_cfg.size[i]] != w->scale) {   // size changed: grow/shrink around the top-left corner
            Size(*w); Clamp(*w); Resolve(*w); Move(*w);
            if (w->surf) w->surf->Resize(w->w, w->h);
            SavePos(*w);
        }
        if (w) w->stamp = ~0ull;   // redraw
    }
}

// ---- data --------------------------------------------------------------------------------------------------------------------
void Sample() {
    static ULONGLONG idle0 = 0, kern0 = 0, user0 = 0;
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        auto q = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
        ULONGLONG i = q(fi), k = q(fk), u = q(fu);
        if (kern0) { ULONGLONG di = i - idle0, dt = (k - kern0) + (u - user0); if (dt) g_cpu = 1.f - (float)di / (float)dt; }
        idle0 = i; kern0 = k; user0 = u;
    }
    MEMORYSTATUSEX ms = { sizeof(ms) }; if (GlobalMemoryStatusEx(&ms)) g_ram = ms.dwMemoryLoad / 100.f;
    ULARGE_INTEGER fr, tot, tf;
    if (GetDiskFreeSpaceExW(L"C:\\", &fr, &tot, &tf) && tot.QuadPart) g_disk = 1.f - (float)((double)fr.QuadPart / (double)tot.QuadPart);
    {   // network
        static unsigned long long lastIn = 0, lastOut = 0; static ULONGLONG lastT = 0;
        ULONG sz = 0; GetIfTable(nullptr, &sz, FALSE);
        std::vector<BYTE> buf(sz ? sz : 1);
        if (sz && GetIfTable((PMIB_IFTABLE)buf.data(), &sz, FALSE) == NO_ERROR) {
            auto* tb = (PMIB_IFTABLE)buf.data(); unsigned long long in = 0, out = 0;
            for (DWORD i = 0; i < tb->dwNumEntries; i++) { auto& r = tb->table[i]; if ((r.dwType == 6 || r.dwType == 71) && r.dwOperStatus == 5) { in += r.dwInOctets; out += r.dwOutOctets; } }
            ULONGLONG now = gfx::Ms();
            if (lastT && now > lastT && in >= lastIn && out >= lastOut) { double dt = (now - lastT) / 1000.0; g_down = (float)((in - lastIn) / dt); g_up = (float)((out - lastOut) / dt); }
            lastIn = in; lastOut = out; lastT = now;
            for (int i = 0; i < 59; i++) g_hist[i] = g_hist[i + 1];
            g_hist[59] = g_down;
        }
    }
    {   // fixed drives
        g_drives.clear(); DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26 && g_drives.size() < 4; i++) if (mask & (1u << i)) {
            wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
            if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
            ULARGE_INTEGER fr, tot, tf;
            if (GetDiskFreeSpaceExW(root, &fr, &tot, &tf) && tot.QuadPart) {
                wchar_t lb[64] = L""; GetVolumeInformationW(root, lb, 64, nullptr, nullptr, nullptr, nullptr, 0);
                g_drives.push_back({ root[0], 1.f - (float)((double)fr.QuadPart / (double)tot.QuadPart), (double)fr.QuadPart / 1073741824.0, (double)tot.QuadPart / 1073741824.0, lb[0] ? lb : wh::Tr(L"Lokale schijf") });
            }
        }
    }
    SYSTEM_POWER_STATUS sp = {};
    if (GetSystemPowerStatus(&sp) && sp.BatteryLifePercent <= 100 && !(sp.BatteryFlag & 128)) { g_batt = sp.BatteryLifePercent; g_charging = sp.ACLineStatus == 1; }
    else g_batt = -1;
}

unsigned long long StampOf(const Widget& w, const SYSTEMTIME& t) {
    switch (w.type) {
        case T_CLOCK: case T_ANALOG: return (unsigned long long)t.wHour * 3600 + t.wMinute * 60 + (g_cfg.secs ? t.wSecond : 0);
        case T_CALENDAR: return t.wYear * 400ull + t.wMonth * 32 + t.wDay;
        case T_SYSTEM: return (unsigned long long)(g_cpu * 100) * 1000000 + (unsigned long long)(g_ram * 100) * 1000 + (unsigned long long)(g_disk * 100);
        case T_BATTERY: return (unsigned long long)(g_batt + 2) * 2 + (g_charging ? 1 : 0);
        case T_COUNTDOWN: case T_QUOTE: return t.wYear * 400ull + t.wMonth * 32 + t.wDay;
        case T_TIMER: return TimerLeft() / 1000 * 4 + (g_timer.running ? 1 : 0) + (g_timer.done ? 2 : 0);
        case T_WORLD: return t.wHour * 60ull + t.wMinute;
        case T_NET: return (unsigned long long)g_down * 31 + (unsigned long long)g_up;
        case T_PROGRESS: return (unsigned long long)t.wHour * 60 + t.wMinute;
        case T_CLAUDE: return (((unsigned long long)g_useVer * 100000 + (unsigned long long)TodayDay()) * 16 + g_ctab * 4 + g_crange + (g_scanBusy ? 8 : 0)) * 100000 + (unsigned long long)(g_chover + 1);
        case T_STORAGE: { unsigned long long h = 7; for (auto& d : g_drives) h = h * 131 + (unsigned long long)(d.used * 1000); return h; }
    }
    return 1;
}

HANDLE GalleryEvent() {   // other whlite parts (and tests) can open the gallery by setting this event
    static HANDLE ev = nullptr;
    if (!ev) {
        SECURITY_ATTRIBUTES sa = { sizeof(sa) }; PSECURITY_DESCRIPTOR sd = nullptr;
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)", SDDL_REVISION_1, &sd, nullptr)) sa.lpSecurityDescriptor = sd;
        ev = CreateEventW(&sa, FALSE, FALSE, L"Local\\whlite-widgets-gallery");
        if (sd) LocalFree(sd);
    }
    return ev;
}

void Tick() {
    static ULONGLONG lastSample = 0, lastKeep = 0;
    if (HANDLE ev = GalleryEvent()) if (WaitForSingleObject(ev, 0) == WAIT_OBJECT_0) { POINT c; GetCursorPos(&c); PostMessageW(g_msg, WM_APP + 2, c.x, c.y); }
    ULONGLONG now = gfx::Ms();
    if (now - lastSample > 1000) { lastSample = now; Sample(); MaybeScanUsage(now); }
    if (now - lastKeep > 2000) {   // Explorer restarted or something moved above us: put the widgets back
        lastKeep = now; LoadSoft();
        HWND prog = FindProg();
        if (prog) {
            bool lost = prog != g_prog;
            for (auto& w : g_w) if (!w->hwnd || !IsWindow(w->hwnd) || GetParent(w->hwnd) != prog) lost = true;
            if (lost) { g_prog = prog; for (auto& w : g_w) { if (w->hwnd && !IsWindow(w->hwnd)) w->hwnd = nullptr; gfx::Release(w->kept); w->surf.reset(); if (w->hwnd) DestroyW(*w); Build(*w); } }
            else if (!g_w.empty()) {
                HWND top = GetWindow(prog, GW_CHILD);
                bool ours = false; for (auto& w : g_w) if (w->hwnd == top) ours = true;
                if (!ours) Raise();
            }
        }
    }
    if (g_timer.running && gfx::Ms() >= g_timer.end) { g_timer.running = false; g_timer.done = true; g_timer.remain = 0; MessageBeep(MB_ICONASTERISK); }
    if (g_edit) return;   // the fast edit timer redraws everything
    SYSTEMTIME t; GetLocalTime(&t);
    for (auto& w : g_w) {
        if (!w->surf || w->dragging) continue;
        unsigned long long s = StampOf(*w, t);
        if (s != w->stamp) { Draw(*w); w->stamp = s; }
    }
}

// ---- input -----------------------------------------------------------------------------------------------------------------
void Remove(int type) { wh::S().SetInt((std::wstring(L"Widgets.") + kDef[type].key).c_str(), 0); LoadCfg(); PostMessageW(g_msg, WM_APP + 1, 0, 0); }   // the window goes away outside its own message

void EnterEdit() {
    if (g_edit) return;
    g_edit = true; g_editLast = gfx::Ms();
    g_editPace.Start(g_msg, 2);
    for (auto& w : g_w) w->stamp = ~0ull;
}

void ExitEdit() {
    if (!g_edit) return;
    g_edit = false; g_editPace.Stop(); KillTimer(g_msg, 2); HideGrid();
    for (auto& w : g_w) { w->stamp = ~0ull; w->dragging = false; }
}

bool OverAnyWidget() {
    POINT c; GetCursorPos(&c);
    for (auto& w : g_w) if (c.x >= w->x && c.x < w->x + w->w && c.y >= w->y && c.y < w->y + w->h) return true;
    return false;
}

// Called ~25x a second while editing: wobble, and leave the mode on Esc, a click elsewhere or after a minute of nothing.
void EditTick() {
    ULONGLONG now = gfx::Ms();
    for (auto& w : g_w) if (w->surf) Draw(*w);
    if (g_menu) { g_editLast = now; return; }
    static bool wasDown = true;
    bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (down) g_editLast = now;
    if (down && !wasDown && !OverAnyWidget()) ExitEdit();
    wasDown = down;
    if (g_edit && ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) || now - g_editLast > 60000)) ExitEdit();
}

// ---- widget gallery (long press on the empty desktop) ---------------------------------------------------------------------
namespace gal {
constexpr float kCols = 4, kCellW = 176, kCellH = 118, kGap = 10, kPad = 18, kHead = 58;
constexpr float kW = kPad * 2 + kCols * kCellW + (kCols - 1) * kGap;
constexpr float kH = kHead + 4 * (kCellH + kGap) + kPad - kGap;
struct St { HWND hwnd = nullptr; gfx::Surface surf; wh::Glass back; float dpi = 1; bool done = false, dirty = true, btnDown = true; int hover = -1; int action = 0; ULONGLONG t0 = 0; };

D2D1_RECT_F Cell(int i) { float x = kPad + (i % 4) * (kCellW + kGap), y = kHead + (i / 4) * (kCellH + kGap); return D2D1::RectF(x, y, x + kCellW, y + kCellH); }
D2D1_RECT_F BtnEdit() { return D2D1::RectF(kW - kPad - 190.f, 14.f, kW - kPad - 86.f, 44.f); }
D2D1_RECT_F BtnDone() { return D2D1::RectF(kW - kPad - 76.f, 14.f, kW - kPad, 44.f); }
bool In(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
int Hit(float x, float y) {
    if (In(BtnEdit(), x, y)) return 100;
    if (In(BtnDone(), x, y)) return 101;
    for (int i = 0; i < T_COUNT; i++) if (In(Cell(i), x, y)) return i;
    return -1;
}

void Paint(St& s, ID2D1DeviceContext* rt) {
    float d = s.dpi, m = 26.f * d, W = kW * d, H = kH * d;
    float tt = std::min(1.f, (gfx::Ms() - s.t0) / 160.f), e = 1.f - (1.f - tt) * (1.f - tt) * (1.f - tt);
    rt->SetTransform(D2D1::Matrix3x2F::Scale(0.94f + 0.06f * e, 0.94f + 0.06f * e, D2D1::Point2F(m + W / 2, m + H / 2)));
    ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br);
    if (!br) return;
    float rad = 22.f * d;
    wh::SkinBody(rt, D2D1::RectF(m, m, m + W, m + H), rad, d, e);
    br->SetColor(D2D1::ColorF(0.04f, 0.05f, 0.08f, 0.34f * e)); rt->FillRoundedRectangle({ D2D1::RectF(m, m, m + W, m + H), rad, rad }, br);   // its text is always white, also over a white window
    auto R = [&](D2D1_RECT_F r) { return D2D1::RectF(m + r.left * d, m + r.top * d, m + r.right * d, m + r.bottom * d); };
    IDWriteTextFormat* title = Fmt(21.f * d, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0);
    IDWriteTextFormat* small = Fmt(12.5f * d, DWRITE_FONT_WEIGHT_MEDIUM, 1);
    IDWriteTextFormat* btn = Fmt(13.f * d, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    IDWriteTextFormat* ic = Fmt(14.f * d, DWRITE_FONT_WEIGHT_NORMAL, 1, L"Segoe Fluent Icons");
    br->SetColor(D2D1::ColorF(1, 1, 1, 0.95f * e)); if (title) rt->DrawText(L"Widgets", 7, title, R(D2D1::RectF(kPad + 4, 14, 300, 46)), br);
    for (int b = 0; b < 2; b++) {
        D2D1_RECT_F r = R(b ? BtnDone() : BtnEdit()); bool hov = s.hover == 100 + b;
        br->SetColor(b ? D2D1::ColorF(0.04f, 0.52f, 1.f, e) : D2D1::ColorF(1, 1, 1, (hov ? 0.16f : 0.09f) * e)); if (b && hov) br->SetColor(D2D1::ColorF(0.2f, 0.6f, 1.f, e));
        rt->FillRoundedRectangle({ r, 15.f * d, 15.f * d }, br);
        br->SetColor(D2D1::ColorF(1, 1, 1, e)); const wchar_t* tx = b ? wh::Tr(L"Klaar") : wh::Tr(L"Verplaatsen"); if (btn) rt->DrawText(tx, (UINT32)wcslen(tx), btn, D2D1::RectF(r.left, r.top + 5.f * d, r.right, r.bottom), br);
    }
    g_forcePanel = true; g_cur = 1.f; bool oldEdit = g_edit; g_edit = false;
    for (int i = 0; i < T_COUNT; i++) {
        D2D1_RECT_F c = R(Cell(i)); bool on = g_cfg.on[i], hov = s.hover == i;
        br->SetColor(D2D1::ColorF(1, 1, 1, (hov ? 0.10f : 0.05f) * e)); rt->FillRoundedRectangle({ c, 14.f * d, 14.f * d }, br);
        float cw = kCellW * d, ah = 84.f * d, sc = std::min((cw - 28.f * d) / (kDef[i].w * g_dpi), ah / (kDef[i].h * g_dpi));
        sc = std::min(sc, 0.62f);
        float tw = kDef[i].w * g_dpi * sc, th = kDef[i].h * g_dpi * sc, ox = c.left + (cw - tw) / 2, oy = c.top + 8.f * d + (ah - th) / 2;
        rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(ox, oy));
        g_dark = false; DrawPanel(i, rt, br, kDef[i].w * g_dpi, kDef[i].h * g_dpi, 0, 0); DrawBody(i, rt, br, kDef[i].w * g_dpi, kDef[i].h * g_dpi);
        rt->SetTransform(D2D1::Matrix3x2F::Scale(0.94f + 0.06f * e, 0.94f + 0.06f * e, D2D1::Point2F(m + W / 2, m + H / 2)));
        br->SetColor(D2D1::ColorF(1, 1, 1, 0.8f * e)); if (small) rt->DrawText(kDef[i].name, (UINT32)wcslen(kDef[i].name), small, D2D1::RectF(c.left, c.bottom - 24.f * d, c.right, c.bottom - 4.f * d), br);
        float bx = c.right - 16.f * d, by = c.top + 16.f * d;   // status badge
        br->SetColor(on ? D2D1::ColorF(0.30f, 0.80f, 0.45f, e) : D2D1::ColorF(0.04f, 0.52f, 1.f, e)); rt->FillEllipse({ { bx, by }, 11.f * d, 11.f * d }, br);
        br->SetColor(D2D1::ColorF(1, 1, 1, e)); if (ic) rt->DrawText(on ? L"" : L"", 1, ic, D2D1::RectF(bx - 11.f * d, by - 11.f * d, bx + 11.f * d, by + 9.f * d), br);
    }
    g_forcePanel = false; g_edit = oldEdit;
    br->Release();
    s.dirty = tt < 1.f || s.back.Fading();
}
void Render(St& s) {
    s.back.Take(); ID2D1DeviceContext* rt = s.surf.Begin(); if (!rt) return;
    wh::g_back = &s.back; Paint(s, rt); wh::g_back = nullptr; s.surf.End();
}

LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    St* s = (St*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!s) return DefWindowProcW(h, msg, wp, lp);
    float m = 26.f * s->dpi;
    auto lx = [&](LPARAM q) { return ((float)(short)LOWORD(q) - m) / s->dpi; };
    auto ly = [&](LPARAM q) { return ((float)(short)HIWORD(q) - m) / s->dpi; };
    switch (msg) {
        case wh::WM_BEHIND: s->dirty = true; return 0;
        case WM_MOUSEMOVE: { int hv = Hit(lx(lp), ly(lp)); if (hv != s->hover) { s->hover = hv; s->dirty = true; } return 0; }
        case WM_LBUTTONUP: {
            int hv = Hit(lx(lp), ly(lp));
            if (hv >= 0 && hv < T_COUNT) {   // add / remove the widget
                wh::S().SetInt((std::wstring(L"Widgets.") + kDef[hv].key).c_str(), g_cfg.on[hv] ? 0 : 1);
                LoadCfg(); Sync(); s->dirty = true;
            } else if (hv == 100) { s->action = 1; s->done = true; }
            else if (hv == 101) s->done = true;
            return 0;
        }
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER: {
            GalPace().Ack();
            if (s->done) return 0;
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) s->done = true;
            bool down = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
            if (down && !s->btnDown) { POINT c; GetCursorPos(&c); RECT r; GetWindowRect(h, &r); if (c.x < r.left + m || c.x > r.left + m + kW * s->dpi || c.y < r.top + m || c.y > r.top + m + kH * s->dpi) s->done = true; }
            s->btnDown = down;
            if ((gfx::Ms() & 0xFF) < 50) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (!s->done && s->dirty) Render(*s);
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace gal

void OpenGallery(POINT at) {
    if (g_gallery) return;
    g_gallery = true;
    static bool reg = false;
    if (!reg) { WNDCLASSW wc = {}; wc.lpfnWndProc = gal::Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"whlite_widget_gallery"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); RegisterClassW(&wc); reg = true; }
    gal::St s; s.dpi = g_dpi;
    float mg = 26.f * s.dpi, W = gal::kW * s.dpi, H = gal::kH * s.dpi;
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
    int x = (int)((mi.rcWork.left + mi.rcWork.right) / 2 - W / 2 - mg), y = (int)((mi.rcWork.top + mi.rcWork.bottom) / 2 - H / 2 - mg);
    int ww = (int)(W + 2 * mg), wh2 = (int)(H + 2 * mg);
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"whlite_widget_gallery", L"", WS_POPUP, x, y, ww, wh2, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!h || !s.surf.Create(h, ww, wh2)) { if (h) DestroyWindow(h); g_gallery = false; return; }
    s.hwnd = h; s.t0 = gfx::Ms();
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&s);
    gal::Render(s);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    s.back.On(h, { 0, 0, ww, wh2 });
    GalPace().Start(h, 1);
    MSG msg;
    while (!s.done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); break; }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    GalPace().Stop(); KillTimer(h, 1);
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    DestroyWindow(h);
    g_gallery = false;
    if (s.action == 1) EnterEdit();
}

// Long press on the bare desktop (not on a widget, not on a window) opens the gallery. No polling: a low-level mouse hook only
// forwards button presses (and the first big move while one is armed); the hold time is a one-shot timer.
HANDLE g_hookThread = nullptr; DWORD g_hookTid = 0;
std::atomic<bool> g_armed = false; POINT g_p0 = {};
constexpr UINT WM_PRESS = WM_APP + 3, WM_CANCEL = WM_APP + 4;

LRESULT CALLBACK MouseLL(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        auto* ms = (MSLLHOOKSTRUCT*)lp;
        if (wp == WM_LBUTTONDOWN) PostMessageW(g_msg, WM_PRESS, ms->pt.x, ms->pt.y);
        else if (wp == WM_LBUTTONUP) { if (g_armed) PostMessageW(g_msg, WM_CANCEL, 0, 0); }
        else if (wp == WM_MOUSEMOVE && g_armed && (std::abs(ms->pt.x - g_p0.x) > 8 || std::abs(ms->pt.y - g_p0.y) > 8)) { g_armed = false; PostMessageW(g_msg, WM_CANCEL, 0, 0); }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

DWORD WINAPI HookThread(LPVOID) {   // a thread that does nothing else: Windows holds the pointer until the hook has answered, so it must never wait for a widget being drawn
    HHOOK k = SetWindowsHookExW(WH_MOUSE_LL, MouseLL, GetModuleHandleW(nullptr), 0); MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    if (k) UnhookWindowsHookEx(k); return 0;
}

void OnPress(POINT c) {
    g_armed = false; KillTimer(g_msg, 3);
    if (g_edit || g_gallery || g_menu || !g_cfg.desktopMenu) return;
    HWND hw = WindowFromPoint(c), root = hw ? GetAncestor(hw, GA_ROOT) : nullptr;
    wchar_t cls[32] = L""; if (root) GetClassNameW(root, cls, 32);
    if ((!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) && !OverAnyWidget()) { g_armed = true; g_p0 = c; SetTimer(g_msg, 3, g_cfg.holdMs, nullptr); }
}

void OnHold() {
    KillTimer(g_msg, 3);
    if (!g_armed) return;
    g_armed = false;
    POINT c; GetCursorPos(&c);
    OpenGallery(c);
}

bool Draggable() { return g_edit || !g_cfg.hold; }

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Widget* w = (Widget*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!w) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, Draggable() ? IDC_SIZEALL : (w->type == T_TIMER ? IDC_HAND : IDC_ARROW))); return TRUE;
        case WM_LBUTTONDOWN: {
            float u = g_dpi * w->scale; int px = GET_X_LPARAM(lp), py = GET_Y_LPARAM(lp);
            if (g_edit && px < 28 * u && py < 28 * u) { Remove(w->type); return 0; }   // red badge
            GetCursorPos(&w->press); w->pressed = true; w->longDone = false; SetCapture(h);
            if (Draggable()) { w->dragging = true; w->grab = w->press; w->grab.x -= w->x; w->grab.y -= w->y; }
            else SetTimer(h, 7, g_cfg.holdMs, nullptr);   // hold to start editing
            g_editLast = gfx::Ms();
            return 0;
        }
        case WM_TIMER:
            if (wp == 7) {
                KillTimer(h, 7);
                if (w->pressed && !w->dragging) {   // long press: jiggle mode, and the widget under the finger can be dragged right away
                    EnterEdit(); w->longDone = true;
                    w->dragging = true; GetCursorPos(&w->grab); w->grab.x -= w->x; w->grab.y -= w->y;
                }
            }
            return 0;
        case WM_MOUSELEAVE: g_tracked = nullptr; if (w->type == T_CLAUDE && ClaudeHover(*w, true)) Draw(*w); return 0;
        case WM_MOUSEMOVE:
            if (w->type == T_CLAUDE && !w->dragging && !g_edit) {
                if (g_tracked != h) { TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 }; TrackMouseEvent(&te); g_tracked = h; }
                if (ClaudeHover(*w, false)) Draw(*w);   // at once: the 0.5 s tick would make the tooltip lag
            }
            if (w->pressed && !w->dragging && !w->longDone) {   // moved before the hold time: not a long press
                POINT c; GetCursorPos(&c);
                if (std::abs(c.x - w->press.x) > 6 || std::abs(c.y - w->press.y) > 6) { KillTimer(h, 7); w->pressed = false; if (GetCapture() == h) ReleaseCapture(); }
            } else if (w->dragging) {
                POINT c; GetCursorPos(&c);
                if (!g_grid.hwnd && (std::abs(c.x - w->press.x) > 3 || std::abs(c.y - w->press.y) > 3)) ShowGrid(*w);
                const int x0 = w->x, y0 = w->y; w->x = c.x - w->grab.x; w->y = c.y - w->grab.y; Clamp(*w); const int x = w->x, y = w->y; w->x = x0; w->y = y0; Slide(*w, x, y); Move(*w); if (!g_edit) Draw(*w);   // follows the pointer; the grid has its say when it is let go
                g_editLast = gfx::Ms();
            }
            return 0;
        case WM_LBUTTONUP: case WM_CAPTURECHANGED: {
            bool click = w->pressed && !w->dragging && !w->longDone && m == WM_LBUTTONUP;
            KillTimer(h, 7);
            if (w->dragging) { HideGrid(); const int x = w->x, y = w->y; Snap(*w); Clamp(*w); if (Hits(*w, w->x, w->y, (int)std::lround(8.f * g_dpi))) { w->x = x; w->y = y; } Resolve(*w); Move(*w); SavePos(*w); w->stamp = ~0ull; }
            w->dragging = false;
            if (m == WM_LBUTTONUP && GetCapture() == h) ReleaseCapture();
            w->pressed = false;
            if (click && w->type == T_TIMER) { TimerClick(); w->stamp = ~0ull; }
            if (click && w->type == T_CLAUDE && ClaudeClick(*w)) Draw(*w);   // at once, not on the next tick
            return 0;
        }
        case WM_RBUTTONUP: {
            POINT pt; GetCursorPos(&pt);
            using MI = wh::MenuItem;
            static const wchar_t* gl[4] = { L"S", L"M", L"L", L"XL" };
            static const wchar_t* nm[4] = { wh::Tr(L"Klein"), wh::Tr(L"Middel"), wh::Tr(L"Groot"), wh::Tr(L"Extra groot") };
            std::vector<MI> items = { MI::Header(kDef[w->type].name), MI::Sep() };
            for (int k = 0; k < 4; k++) items.push_back(MI::Make(10 + k, nm[k], gl[k], false, g_cfg.size[w->type] == k));
            items.push_back(MI::Sep());
            if (w->type == T_TIMER) items.push_back(MI::Make(5, wh::Tr(L"Timer resetten"), L""));
            if (g_cfg.hold && !g_edit) items.push_back(MI::Make(1, wh::Tr(L"Verplaatsen / bewerken"), L""));
            items.push_back(MI::Make(2, wh::Tr(L"Terug naar standaardplek"), L""));
            items.push_back(MI::Make(3, wh::Tr(L"Widget verwijderen"), L"", true));
            items.push_back(MI::Sep());
            items.push_back(MI::Make(4, wh::Tr(L"Widget-instellingen…"), L""));
            g_menu = true;
            int cmd = wh::ShowMenu(h, pt, items, wh::MENU_BELOW);
            g_menu = false; g_editLast = gfx::Ms();
            if (cmd >= 10 && cmd < 14) {
                wh::S().SetStr((std::wstring(L"Size.") + kDef[w->type].key).c_str(), kSizeKey[cmd - 10]);
                LoadCfg(); PostMessageW(g_msg, WM_APP + 1, 0, 0);
            }
            else if (cmd == 1) EnterEdit();
            else if (cmd == 5) { TimerReset(); w->stamp = ~0ull; }
            else if (cmd == 2) {
                int type = w->type; wh::S().SetStr((std::wstring(L"Pos.") + kDef[type].key).c_str(), L"");
                for (auto& x : g_w) x->placed = false;
                for (auto& x : g_w) if (x->type != type && LoadPos(*x)) x->placed = true;
                AutoPlace(); for (auto& x : g_w) Move(*x);
            }
            else if (cmd == 3) Remove(w->type);
            else if (cmd == 4) wh::OpenSettingsWindow();
            return 0;
        }
    }
    return DefWindowProcW(h, m, wp, lp);
}

LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_TIMER && wp == kTick) { Tick(); return 0; }
    if (m == WM_TIMER && wp == 2) { g_editPace.Ack(); EditTick(); return 0; }
    if (m == WM_TIMER && wp == 3) { OnHold(); return 0; }
    if (m == WM_PRESS) { OnPress({ (LONG)wp, (LONG)lp }); return 0; }
    if (m == WM_CANCEL) { g_armed = false; KillTimer(g_msg, 3); return 0; }
    if (m == WM_APP + 1) { Sync(); return 0; }
    if (m == WM_APP + 2) { OpenGallery({ (LONG)wp, (LONG)lp }); return 0; }
    return DefWindowProcW(h, m, wp, lp);
}

bool Init() {
    gfx::G().soft = true;
    if (!gfx::F().Init()) return false;
    g_dpi = GetDpiForSystem() / 96.f;
    WNDCLASSW wc = {}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kClass; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    WNDCLASSW mc = {}; mc.lpfnWndProc = MsgProc; mc.hInstance = wc.hInstance; mc.lpszClassName = L"whlite_widget_msg";
    RegisterClassW(&mc);
    g_msg = CreateWindowExW(0, L"whlite_widget_msg", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    LoadCfg();
    InitializeCriticalSection(&g_ucs); g_ucsInit = true;
    if (g_cfg.on[T_CLAUDE]) { LoadUsage(); g_useLoaded = true; MaybeScanUsage(gfx::Ms()); }   // the saved numbers are on screen with the first frame
    Sample(); LoadSoft();
    Sync();
    SetTimer(g_msg, kTick, 500, nullptr);
    g_hookThread = CreateThread(nullptr, 0, HookThread, nullptr, 0, &g_hookTid); if (g_hookThread) SetThreadPriority(g_hookThread, THREAD_PRIORITY_HIGHEST);
    return true;
}

void SettingsChanged() { LoadCfg(); Sync(); }

void Uninit() {
    wh::S().SetInt(L"Claude.Tab", g_ctab); wh::S().SetInt(L"Claude.Range", g_crange);
    if (g_hookThread) { PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0); WaitForSingleObject(g_hookThread, 1000); CloseHandle(g_hookThread); g_hookThread = nullptr; }
    HideGrid(); if (g_edit) { g_editPace.Stop(); KillTimer(g_msg, 2); }
    for (auto& w : g_w) DestroyW(*w);
    g_w.clear();
    DropFonts(); gfx::Release(g_softBmp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-widgets", cb);
}
