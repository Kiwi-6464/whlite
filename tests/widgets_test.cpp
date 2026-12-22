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
                rt->SetTransform(D2D1::Matrix3x2F::Translation(x, y)); DrawBody(i, rt, br, w, h); x += w + 16; row = std::max(row, h);
            }
            rt->SetTransform(D2D1::Matrix3x2F::Identity()); br->Release();
        }); if (FAILED(hr)) bad++;
        swprintf(f, 40, L"claude%d.png", back); float cw = kDef[T_CLAUDE].w * g_dpi, ch = kDef[T_CLAUDE].h * g_dpi;
        if (FAILED(ShotGlass(f, (UINT)cw + 20, (UINT)ch + 20, back, [&](ID2D1DeviceContext* rt) { ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br); rt->SetTransform(D2D1::Matrix3x2F::Translation(10, 10)); DrawBody(T_CLAUDE, rt, br, cw, ch); rt->SetTransform(D2D1::Matrix3x2F::Identity()); br->Release(); }))) bad++;
        float m = 26.f * g_dpi; swprintf(f, 40, L"picker%d.png", back); gal::St s; s.dpi = g_dpi; s.hover = 2;
        if (FAILED(ShotGlass(f, (UINT)(gal::kW * g_dpi + 2 * m), (UINT)(gal::kH * g_dpi + 2 * m), back, [&](ID2D1DeviceContext* rt) { gal::Paint(s, rt); }, m))) bad++;
    }
    printf(bad ? "%d FAILED\n" : "ALL OK\n", bad); return bad;
}
