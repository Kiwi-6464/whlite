// Every widget and the widget picker, drawn to PNG files over white, dark and colours.
#define wWinMain wd_wWinMain
#include "../mods/mac-widgets/main.cpp"
#undef wWinMain
#include "shot.h"
#include <cstdio>
int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); gfx::F().Init(); gfx::G().soft = true; gfx::G().Init(); int bad = 0;
    LoadCfg(); g_dpi = 1.25f; g_cfg.note = L"Melk kopen"; g_drives = { { L'C', 0.61f, 190, 476, L"Windows" } };
    g_useLoaded = true; g_models = { "claude-opus-5-6" };
    for (int i = 0; i < 200; i++) if (i % 9) { DayUse& d = g_use[TodayDay() - i]; d.sess = 2 + i % 5; d.msgs = 40 + i * 37 % 300; d.tok = 900000 + i * 7000; d.hour[14] = 9; d.model[0] = d.tok; }
    for (int back = 0; back < 3; back++) {
        wchar_t f[40]; swprintf(f, 40, L"widgets%d.png", back);
        HRESULT hr = ShotGlass(f, 1600, 1000, back, [&](ID2D1DeviceContext* rt) {
            ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br); float x = 20, y = 20, row = 0;
            for (int i = 0; i < T_COUNT; i++) {
                float w = kDef[i].w * g_dpi, h = kDef[i].h * g_dpi; if (x + w > 1590) { x = 20; y += row + 16; row = 0; }
                rt->SetTransform(D2D1::Matrix3x2F::Translation(x, y)); DrawPanel(i, rt, br, w, h, 0, 0); DrawBody(i, rt, br, w, h); x += w + 16; row = std::max(row, h);
            }
            rt->SetTransform(D2D1::Matrix3x2F::Identity()); br->Release();
        }); if (FAILED(hr)) bad++;
        swprintf(f, 40, L"claude%d.png", back); float cw = kDef[T_CLAUDE].w * g_dpi, ch = kDef[T_CLAUDE].h * g_dpi;
        if (FAILED(ShotGlass(f, (UINT)cw + 20, (UINT)ch + 20, back, [&](ID2D1DeviceContext* rt) { ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br); rt->SetTransform(D2D1::Matrix3x2F::Translation(10, 10)); DrawPanel(T_CLAUDE, rt, br, cw, ch, 0, 0); DrawBody(T_CLAUDE, rt, br, cw, ch); rt->SetTransform(D2D1::Matrix3x2F::Identity()); br->Release(); }))) bad++;
        float m = 26.f * g_dpi; swprintf(f, 40, L"picker%d.png", back); gal::St s; s.dpi = g_dpi; s.hover = 2;
        if (FAILED(ShotGlass(f, (UINT)(gal::kW * g_dpi + 2 * m), (UINT)(gal::kH * g_dpi + 2 * m), back, [&](ID2D1DeviceContext* rt) { gal::Paint(s, rt); }))) bad++;
    }
    {   // a widget being dragged never passes through another one, and slides along it
        for (int i = 0; i < 2; i++) { g_w.push_back(std::make_unique<Widget>()); g_w[i]->w = g_w[i]->h = 100; g_w[i]->placed = true; g_w[i]->hwnd = GetDesktopWindow(); }
        Widget &a = *g_w[0], &b = *g_w[1]; b.x = 500; b.y = 500; const int gap = (int)std::lround(8.f * g_dpi);
        auto go = [&](int x, int y, int tx, int ty, int ex, int ey) { a.x = x; a.y = y; Slide(a, tx, ty); if (a.x != ex || a.y != ey) { printf("slide to %d,%d ended at %d,%d\n", tx, ty, a.x, a.y); bad++; } };
        go(100, 500, 900, 500, 400 - gap, 500); go(900, 500, 100, 560, 600 + gap, 560); go(500, 100, 500, 900, 500, 400 - gap); go(500, 900, 520, 100, 520, 600 + gap); go(100, 100, 900, 100, 900, 100); go(500, 500, 700, 500, 700, 500);
        srand(1); a.x = a.y = 0; for (int i = 0; i < 20000; i++) { Slide(a, rand() % 1100, rand() % 1100); if (Hits(a, a.x, a.y, gap)) { bad++; break; } }
        g_w.clear();
    }
    printf(bad ? "%d FAILED\n" : "ALL OK\n", bad); return bad;
}
