// A small glass pop-up menu drawn with Direct2D (replaces the grey native Windows menu).
// ShowMenu() blocks like TrackPopupMenu: it returns the id of the chosen item, or 0 when dismissed.
// The menu is its own topmost window, so it is never hidden behind the Dock or another overlay.
#pragma once
#include "gfx.h"
#include "skin.h"
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>

namespace wh {

struct MenuItem {
    int id = 0;
    std::wstring text;
    bool sep = false, checked = false, disabled = false, danger = false;
    std::wstring glyph;              // Segoe Fluent Icons code point, e.g. L"\uE713" (or a short letter)
    IWICBitmap* icon = nullptr;      // app icon instead of a glyph (not owned)
    static MenuItem Sep() { MenuItem m; m.sep = true; return m; }
    static MenuItem Make(int id, const std::wstring& t, const wchar_t* glyph = L"", bool danger = false, bool checked = false) { MenuItem m; m.id = id; m.text = t; m.glyph = glyph; m.danger = danger; m.checked = checked; return m; }
    static MenuItem Header(const std::wstring& t, IWICBitmap* icon = nullptr) { MenuItem m; m.text = t; m.disabled = true; m.icon = icon; return m; }
    MenuItem With(IWICBitmap* ic) const { MenuItem m = *this; m.icon = ic; return m; }
};
enum MenuAlign { MENU_BELOW, MENU_ABOVE_CENTER, MENU_ABOVE_RIGHT };

namespace menu_impl {
inline gfx::Pacer& Pace() { static gfx::Pacer p; return p; }

struct State {
    std::vector<MenuItem> items;
    std::vector<float> top;     // item tops inside the menu body, logical px
    float w = 0, h = 0;         // menu body size, logical px
    float dpi = 1.f;
    int hover = -1, result = 0;
    bool done = false, dirty = true;
    ULONGLONG t0 = 0;
    HWND hwnd = nullptr;
    gfx::Surface surf; Glass back;
    IDWriteTextFormat* font = nullptr;
    int winX = 0, winY = 0;
    bool above = false;
    float ox = 0, oy = 0;       // animation origin, window px
    IDWriteTextFormat* head = nullptr;
    IDWriteTextFormat* fl = nullptr;
    std::vector<ID2D1Bitmap*> bmps;
    bool hasIcon = false, hasCheck = false;
    bool keys[4] = {};
    bool btnDown = true;   // true at start: the click that opened the menu does not count
};

constexpr float kItemH = 34.f, kSepH = 13.f, kPad = 8.f, kMargin = 26.f, kGap = 8.f;

inline bool Selectable(const MenuItem& m) { return !m.sep && !m.disabled; }

inline int Step(State& s, int from, int dir) {
    int n = (int)s.items.size();
    for (int k = 1; k <= n; k++) { int i = ((from + dir * k) % n + n) % n; if (Selectable(s.items[i])) return i; }
    return from;
}

inline int ItemAt(State& s, float x, float y) {   // x,y in window pixels
    float m = kMargin * s.dpi;
    if (x < m || x > m + s.w * s.dpi || y < m + kPad * s.dpi) return -1;
    for (size_t i = 0; i < s.items.size(); i++) {
        float t = m + s.top[i] * s.dpi, b = t + (s.items[i].sep ? kSepH : kItemH) * s.dpi;
        if (y >= t && y < b) return Selectable(s.items[i]) ? (int)i : -1;
    }
    return -1;
}

inline void Paint(State& s, ID2D1DeviceContext* rt) {
    float dpi = s.dpi, m = kMargin * dpi, W = s.w * dpi, H = s.h * dpi;
    float t = std::min(1.f, (gfx::Ms() - s.t0) / 180.f), e = 1.f - (1.f - t) * (1.f - t) * (1.f - t);
    float sc = 0.90f + 0.10f * e;
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(s.ox, s.oy)));
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br);
    float rad = 15.f * dpi;
    SkinBody(rt, D2D1::RectF(m, m, m + W, m + H), rad, dpi, e);
    if (s.bmps.size() != s.items.size()) s.bmps.assign(s.items.size(), nullptr);
    for (size_t i = 0; i < s.items.size(); i++) {
        const MenuItem& it = s.items[i];
        float y = m + s.top[i] * dpi;
        if (it.sep) {
            br->SetColor(SkinInk(0.12f * e));
            rt->FillRectangle(D2D1::RectF(m + 14.f * dpi, y + kSepH * 0.5f * dpi, m + W - 14.f * dpi, y + kSepH * 0.5f * dpi + 1.f), br);
            continue;
        }
        bool hov = (int)i == s.hover;
        float ih = kItemH * dpi;
        D2D1_COLOR_F tc = it.disabled ? SkinInk(0.55f * e) : it.danger ? (SkinLight() ? D2D1::ColorF(0.80f, 0.13f, 0.12f, e) : D2D1::ColorF(1.f, 0.42f, 0.40f, e)) : SkinInk(0.94f * e);
        if (hov) {
            br->SetColor(it.danger ? D2D1::ColorF(0.86f, 0.24f, 0.24f, e) : D2D1::ColorF(0.04f, 0.52f, 1.f, e));
            rt->FillRoundedRectangle({ D2D1::RectF(m + 7.f * dpi, y + 1.f * dpi, m + W - 7.f * dpi, y + ih - 1.f * dpi), 9.f * dpi, 9.f * dpi }, br);
            tc = D2D1::ColorF(1, 1, 1, e);
        }
        float ix = m + 16.f * dpi, isz = 20.f * dpi;
        if (it.icon) {
            if (!s.bmps[i]) rt->CreateBitmapFromWicBitmap(it.icon, &s.bmps[i]);
            if (s.bmps[i]) rt->DrawBitmap(s.bmps[i], D2D1::RectF(ix, y + (ih - isz) / 2.f, ix + isz, y + (ih + isz) / 2.f), e, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else if (!it.glyph.empty()) {
            br->SetColor(tc);
            rt->DrawText(it.glyph.c_str(), (UINT32)it.glyph.size(), s.fl, D2D1::RectF(ix - 2.f * dpi, y, ix + isz + 2.f * dpi, y + ih), br);
        }
        br->SetColor(tc);
        if (it.checked) rt->DrawText(L"\u2713", 1, s.font, D2D1::RectF(m + W - 36.f * dpi, y, m + W - 12.f * dpi, y + ih), br);
        rt->DrawText(it.text.c_str(), (UINT32)it.text.size(), it.disabled ? s.head : s.font, D2D1::RectF(m + 16.f * dpi + (s.hasIcon ? 30.f * dpi : 0.f), y, m + W - (s.hasCheck ? 38.f : 14.f) * dpi, y + ih), br);
    }
    br->Release(); rt->SetTransform(D2D1::Matrix3x2F::Identity());
}

inline void Draw(State& s) {
    s.back.Take(); ID2D1DeviceContext* rt = s.surf.Begin();
    if (!rt) return;
    g_back = &s.back; Paint(s, rt); g_back = nullptr; s.surf.End();
    s.dirty = gfx::Ms() - s.t0 < 180 || s.back.Fading();
}

inline void Finish(State& s, int id) { if (s.done) return; s.done = true; s.result = id; if (GetCapture() == s.hwnd) ReleaseCapture(); }

inline LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    State* s = (State*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!s) return DefWindowProcW(h, msg, w, l);
    switch (msg) {
        case WM_BEHIND: s->dirty = true; return 0;   // what lies behind the glass changed
        case WM_MOUSEMOVE: {
            int i = ItemAt(*s, (float)(short)LOWORD(l), (float)(short)HIWORD(l));
            if (i != s->hover) { s->hover = i; s->dirty = true; }
            return 0;
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN:
            if (ItemAt(*s, (float)(short)LOWORD(l), (float)(short)HIWORD(l)) < 0) Finish(*s, 0);   // click outside an item: dismiss
            return 0;
        case WM_LBUTTONUP: case WM_RBUTTONUP: {
            int i = ItemAt(*s, (float)(short)LOWORD(l), (float)(short)HIWORD(l));
            if (i >= 0) Finish(*s, s->items[i].id);
            return 0;
        }
        case WM_CAPTURECHANGED: if ((HWND)l != h) Finish(*s, 0); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER: {
            Pace().Ack();
            if (s->done) return 0;
            static const int vk[4] = { VK_ESCAPE, VK_UP, VK_DOWN, VK_RETURN };
            for (int k = 0; k < 4; k++) {
                bool d = (GetAsyncKeyState(vk[k]) & 0x8000) != 0;
                if (d && !s->keys[k]) {
                    if (k == 0) Finish(*s, 0);
                    else if (k == 3) { if (s->hover >= 0) Finish(*s, s->items[s->hover].id); }
                    else { s->hover = Step(*s, s->hover < 0 ? (k == 1 ? 0 : -1) : s->hover, k == 1 ? -1 : 1); s->dirty = true; }
                }
                s->keys[k] = d;
            }
            {   // a click anywhere outside the menu closes it. Capture only works for the foreground window, so poll the buttons.
                bool down = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
                if (down && !s->btnDown) {
                    POINT c; GetCursorPos(&c); RECT r; GetWindowRect(h, &r);
                    float m = kMargin * s->dpi;
                    if (c.x < r.left + m || c.x > r.left + m + s->w * s->dpi || c.y < r.top + m || c.y > r.top + m + s->h * s->dpi) Finish(*s, 0);
                }
                s->btnDown = down;
            }
            if (!s->done && (gfx::Ms() & 0xFF) < 40) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // stay above the Dock
            if (!s->done && s->dirty) Draw(*s);
            return 0;
        }
    }
    return DefWindowProcW(h, msg, w, l);
}

}  // namespace menu_impl

// anchor: screen point. MENU_BELOW: top-left corner at the anchor. MENU_ABOVE_*: bottom edge at the anchor.
inline int ShowMenu(HWND owner, POINT anchor, std::vector<MenuItem> items, MenuAlign align = MENU_BELOW) {
    using namespace menu_impl;
    if (items.empty() || !gfx::F().Init()) return 0;
    (void)owner;
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc = {}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"whlite_menu"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc); reg = true;
    }
    State s;
    s.items = std::move(items);
    s.dpi = GetDpiForSystem() / 96.f;
    s.font = gfx::Font(L"Segoe UI Variable Text", 14.5f * s.dpi, DWRITE_FONT_WEIGHT_NORMAL);
    s.head = gfx::Font(L"Segoe UI Variable Text", 12.5f * s.dpi, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    s.fl = gfx::Font(L"Segoe Fluent Icons", 16.f * s.dpi, DWRITE_FONT_WEIGHT_NORMAL);
    if (!s.font || !s.head || !s.fl) return 0;
    s.fl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    for (auto& q : s.items) { if (q.checked) s.hasCheck = true; if (!q.glyph.empty() || q.icon) s.hasIcon = true; }
    s.font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); s.head->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    float maxw = 0, y = kPad;
    for (auto& it : s.items) {
        s.top.push_back(y);
        if (it.sep) { y += kSepH; continue; }
        IDWriteTextLayout* tl = nullptr; float tw = 0;
        if (SUCCEEDED(gfx::F().dw->CreateTextLayout(it.text.c_str(), (UINT32)it.text.size(), s.font, 2000.f, 40.f, &tl))) { DWRITE_TEXT_METRICS tm; tl->GetMetrics(&tm); tw = tm.widthIncludingTrailingWhitespace / s.dpi; tl->Release(); }
        maxw = std::max(maxw, tw);
        y += kItemH;
    }
    s.w = std::max(228.f, maxw + 16.f + 14.f + (s.hasIcon ? 30.f : 0.f) + (s.hasCheck ? 24.f : 0.f) + 10.f); s.h = y + kPad;
    float mg = kMargin * s.dpi, W = s.w * s.dpi, H = s.h * s.dpi;
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi);
    float bx = (float)anchor.x, by = (float)anchor.y;
    if (align == MENU_ABOVE_CENTER) { bx -= W / 2.f; by -= H + kGap * s.dpi; }
    else if (align == MENU_ABOVE_RIGHT) { bx -= W; by -= H; }
    if (by + H > mi.rcWork.bottom) { by = (float)anchor.y - H; }
    if (bx + W > mi.rcWork.right - 6) bx = (float)mi.rcWork.right - 6 - W;
    if (bx < mi.rcWork.left + 6) bx = (float)mi.rcWork.left + 6;
    if (by < mi.rcWork.top + 6) by = (float)mi.rcWork.top + 6;
    s.above = align != MENU_BELOW;
    s.ox = mg + (align == MENU_ABOVE_CENTER ? W / 2.f : align == MENU_ABOVE_RIGHT ? W : 0.f); s.oy = mg + (s.above ? H : 0.f);
    s.winX = (int)(bx - mg); s.winY = (int)(by - mg);
    int ww = (int)(W + 2 * mg), wh = (int)(H + 2 * mg);
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"whlite_menu", L"", WS_POPUP, s.winX, s.winY, ww, wh, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!h) { s.font->Release(); s.head->Release(); s.fl->Release(); for (auto* b : s.bmps) if (b) b->Release(); return 0; }
    s.hwnd = h;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&s);
    if (!s.surf.Create(h, ww, wh)) { DestroyWindow(h); s.font->Release(); s.head->Release(); s.fl->Release(); for (auto* b : s.bmps) if (b) b->Release(); return 0; }
    s.t0 = gfx::Ms();
    for (int k = 0; k < 4; k++) s.keys[k] = true;   // keys already held when the menu opens do not count
    Draw(s);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    s.back.On(h, { 0, 0, ww, wh });   // after it is on screen: the glass gets its picture while it comes up
    SetCapture(h);
    Pace().Start(h, 1);
    MSG m;
    while (!s.done && GetMessageW(&m, nullptr, 0, 0)) {
        if (m.message == WM_QUIT) { PostQuitMessage((int)m.wParam); break; }
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    Pace().Stop(); KillTimer(h, 1);
    if (GetCapture() == h) ReleaseCapture();
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    DestroyWindow(h);
    s.font->Release(); s.head->Release(); s.fl->Release(); for (auto* b : s.bmps) if (b) b->Release();
    return s.result;
}

}  // namespace wh
