// The Dynamic Island drawn to PNG files.
#define wWinMain island_wWinMain
#include "../mods/mac-island/main.cpp"
#undef wWinMain
#include "shot.h"
#include <cstdio>
int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); F().Init(); gfx::G().Init(); InitializeCriticalSection(&g_mcs);
    LoadCfg(); g_cfg.w = 140; g_cfg.h = 34; g_cfg.ew = 680; g_cfg.eh = 276; g_surfW = 900; g_dpi = 1.25f; Fonts(); int bad = 0; g_peek = 1; 
    g_dpi = 1.25f; Fonts(); g_app = L"Kladblok"; g_cpu = 0.23f; g_ram = 0.61f; g_disk = 0.48f;
    for (int lv : { 0, 1 }) for (const wchar_t* th : { L"glass" }) for (int k = 0; k < 6; k++) {   // compact, clock, music, music page, system, volume
        g_cfg.level = lv; g_cfg.w = lv ? 140 : 120; g_cfg.h = lv ? 34 : 30; g_cfg.ew = lv ? 680 : 540; g_cfg.eh = lv ? 276 : 206; g_surfW = (int)Px(g_cfg.ew + 60.f); int H = (int)Px(g_cfg.eh + 30.f);
        g_grow = k ? 1.f : 0.f; g_page = k < 3 ? 0 : k - 2; g_pageAnim = (float)g_page; g_v.has = k == 2 || k == 3; g_v.playing = true; g_v.title = L"Een liedje met een lange titel"; g_v.artist = L"Artiest"; g_v.dur = 215;
        wchar_t f[40]; swprintf(f, 40, L"island_%d%ls%d.png", lv, th, k);
        HRESULT hr = ShotGlass(f, g_surfW, H, k % 3, [&](ID2D1DeviceContext* rt) { Paint(rt); }); if (FAILED(hr)) { bad++; printf("FAIL %ls %lx\n", f, hr); }
    }
    printf(bad ? "FAILED\n" : "ALL OK\n"); return bad;
}
