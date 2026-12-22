// What is behind one of our windows, blurred. Made here: on Windows build 26300 every blur Windows offers comes out black.
// A copy of just that piece of the screen, shrunk to an eighth and smoothed; it stays in memory and goes nowhere.
#pragma once
#include "gfx.h"
#include <dwmapi.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x11
#endif

namespace wh {

constexpr UINT WM_BEHIND = WM_APP + 77;   // to the window: there is a new picture, draw again
constexpr int kBehindScale = 8;

inline bool BlurOn() {   // follows the transparency switch of Windows and high contrast
    static ULONGLONG next = 0; static bool on = true; ULONGLONG now = GetTickCount64();
    if (now < next) return on;
    next = now + 3000;
    DWORD v = 1, n = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &v, &n);
    HIGHCONTRASTW hc = { sizeof(hc) }; SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    return on = v && !(hc.dwFlags & HCF_HIGHCONTRASTON);
}

class Behind {
   public:
    ~Behind() { Stop(); gfx::Release(m_bmp); }

    // Copies the screen at r (screen pixels). self: our own window when it is on screen there; it is left out of the copy, not off the screen.
    void Grab(RECT r, HWND self = nullptr) {
        int w = r.right - r.left, h = r.bottom - r.top; if (w < 8 || h < 8 || !BlurOn()) return;
        int sw = std::max(1, w / kBehindScale), sh = std::max(1, h / kBehindScale);
        BITMAPINFO bi = {}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), sw, -sh, 1, 32, BI_RGB }; void* px = nullptr;
        HDC s = GetDC(nullptr), a = CreateCompatibleDC(s), b = CreateCompatibleDC(s); HBITMAP full = CreateCompatibleBitmap(s, w, h), small_ = CreateDIBSection(s, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
        HGDIOBJ oa = SelectObject(a, full), ob = SelectObject(b, small_);
        bool hidden = self && SetWindowDisplayAffinity(self, WDA_EXCLUDEFROMCAPTURE);
        if (hidden) { DwmFlush(); DwmFlush(); }
        bool ok = (!self || hidden) && BitBlt(a, 0, 0, w, h, s, r.left, r.top, SRCCOPY);
        if (hidden) SetWindowDisplayAffinity(self, WDA_NONE);
        if (ok) { SetStretchBltMode(b, HALFTONE); ok = StretchBlt(b, 0, 0, sw, sh, a, 0, 0, w, h, SRCCOPY); GdiFlush(); }
        if (ok && px) Put((const DWORD*)px, sw, sh);
        SelectObject(a, oa); SelectObject(b, ob); DeleteObject(full); DeleteObject(small_); DeleteDC(a); DeleteDC(b); ReleaseDC(nullptr, s);
    }

    void Put(const DWORD* px, int w, int h) {   // smooths and keeps it
        std::vector<float> v(w * h * 3), t(v.size()); double sum = 0;
        for (int i = 0; i < w * h; i++) for (int c = 0; c < 3; c++) v[i * 3 + c] = (float)((px[i] >> (8 * c)) & 255);
        auto pass = [&](int n, int m, int step, int line) {   // running average of 7 along each line, edges repeated
            for (int j = 0; j < m; j++) for (int c = 0; c < 3; c++) {
                auto at = [&](int i) { return v[(j * line + std::clamp(i, 0, n - 1) * step) * 3 + c]; }; float q = 0;
                for (int i = -3; i <= 3; i++) q += at(i);
                for (int i = 0; i < n; i++) { t[(j * line + i * step) * 3 + c] = q / 7.f; q += at(i + 4) - at(i - 3); }
            }
            v.swap(t);
        };
        for (int k = 0; k < 3; k++) { pass(w, h, 1, w); pass(h, w, w, 1); }   // three times: as good as a Gaussian
        std::vector<DWORD> out(w * h);
        for (int i = 0; i < w * h; i++) {
            float b = v[i * 3], g = v[i * 3 + 1], r = v[i * 3 + 2], l = 0.11f * b + 0.59f * g + 0.30f * r; sum += l;
            auto C = [&](float x) { return (DWORD)std::clamp(l + (x - l) * 1.35f, 0.f, 255.f); };   // livelier colours: smoothing makes them dull
            out[i] = 0xFF000000u | C(r) << 16 | C(g) << 8 | C(b);
        }
        AcquireSRWLockExclusive(&m_lock); m_px.swap(out); m_w = w; m_h = h; m_lum = (float)(sum / (w * h) / 255.0); m_new = true; ReleaseSRWLockExclusive(&m_lock);
    }

    void Drop() { AcquireSRWLockExclusive(&m_lock); gfx::Release(m_bmp); std::vector<DWORD>().swap(m_px); m_new = false; m_lum = -1.f; ReleaseSRWLockExclusive(&m_lock); }   // forget it, also on the graphics card
    float Lum() { AcquireSRWLockShared(&m_lock); float l = m_lum; ReleaseSRWLockShared(&m_lock); return l; }   // 0 dark .. 1 bright; -1: nothing yet

    ID2D1Bitmap* Bitmap(ID2D1DeviceContext* rt) {
        AcquireSRWLockExclusive(&m_lock);
        if (m_new) { m_new = false; gfx::Release(m_bmp); rt->CreateBitmap({ (UINT32)m_w, (UINT32)m_h }, m_px.data(), m_w * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96), &m_bmp); }
        ReleaseSRWLockExclusive(&m_lock); return m_bmp;
    }

    // For a window that stays on screen. Shown(true) just before it appears; from then on a new copy each time another window comes to the front or that window has moved.
    // shortcut: a page that scrolls or a video behind it is not followed, use a real live blur once Windows draws one here again.
    void Shown(HWND h, bool on) {
        if (on == m_on) return;
        m_on = on; m_win = h; if (!on) return;
        RECT r; GetWindowRect(h, &r); Grab(r);
        if (!m_ev) { m_ev = CreateEventW(nullptr, FALSE, FALSE, nullptr); m_thread = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { ((Behind*)p)->Watch(); return 0; }, this, 0, nullptr); }
        SetEvent(m_ev);
    }
    void Stop() { if (!m_thread) return; m_quit = true; SetEvent(m_ev); WaitForSingleObject(m_thread, 1000); CloseHandle(m_thread); CloseHandle(m_ev); m_thread = m_ev = nullptr; }

   private:
    struct Sign { HWND w; RECT r; RECT mine; };
    Sign Now() { Sign s; memset(&s, 0, sizeof(s)); s.w = GetForegroundWindow(); if (s.w) GetWindowRect(s.w, &s.r); GetWindowRect(m_win, &s.mine); return s; }
    void Watch() {
        Sign done = Now(), last = done;
        while (!m_quit) {
            WaitForSingleObject(m_ev, m_on ? 200 : INFINITE); if (m_quit || !m_on) continue;
            Sign s = Now(); bool still = !memcmp(&s, &last, sizeof(s)); last = s;
            if (!still || !memcmp(&s, &done, sizeof(s))) continue;   // wait until the window has stopped moving
            done = s; Grab(s.mine, m_win); PostMessageW(m_win, WM_BEHIND, 0, 0);
        }
    }
    SRWLOCK m_lock = SRWLOCK_INIT; std::vector<DWORD> m_px; int m_w = 0, m_h = 0; float m_lum = -1.f; bool m_new = false; ID2D1Bitmap* m_bmp = nullptr;
    std::atomic<bool> m_on{ false }, m_quit{ false }; std::atomic<HWND> m_win{ nullptr }; HANDLE m_ev = nullptr, m_thread = nullptr;
};

inline Behind* g_back = nullptr;   // for the window being drawn: the picture, and where its top left corner lies in the window
inline float g_backX = 0, g_backY = 0;

}  // namespace wh
