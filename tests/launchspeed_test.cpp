// Processor time and memory of the Launchpad per picture: launchspeed 0 (graphics card) | 1 (processor)
#define wWinMain lp_wWinMain
#include "../mods/mac-launchpad/main.cpp"
#undef wWinMain
#include <psapi.h>
#include <cstdio>
static double Mb() { PROCESS_MEMORY_COUNTERS_EX m{ sizeof(m) }; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof(m)); return m.PrivateUsage / 1048576.0; }
static double Now() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart * 1000.0 / f.QuadPart; }
int main(int, char** v) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); double t = Now();
    gfx::G().soft = atoi(v[1]); F().Init(); gfx::G().Init(); InitializeCriticalSection(&g_icCs); printf("%s: device %.0f ms\n", atoi(v[1]) ? "processor" : "graphics card", Now() - t);
    g_mon = { 0, 0, 1920, 1080 }; g_dpi = 1.25f; Fonts();
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 1920, 1080, 0, 0, 0, 0); g_win = h; t = Now(); g_surf.Create(h, 1920, 1080); printf("surface %.0f ms, %.1f MB\n", Now() - t, Mb());
    for (int i = 0; i < 150; i++) { App a; a.name = L"App " + std::to_wstring(i); a.parse = a.name; g_all.push_back(a); IWICBitmap* b = nullptr; std::vector<unsigned> px(128 * 128, 0xff3377aa + i * 900); F().wic->CreateBitmapFromMemory(128, 128, GUID_WICPixelFormat32bppPBGRA, 512, 65536, (BYTE*)px.data(), &b); g_icons[a.parse] = b; g_view.push_back(i); }
    { std::vector<DWORD> px(240 * 135, 0xff557799); g_behind.Put(px.data(), 240, 135); }
    printf("150 icons %.1f MB\n", Mb()); g_open = 1; t = Now(); Render(); printf("first picture %.0f ms\n", Now() - t);
    for (float pg : { 0.f, 0.5f }) { g_pageAnim = pg; double worst = 0, sum = 0; for (int i = 0; i < 80; i++) { t = Now(); g_open = 0.5f + i / 160.f; Render(); double d = Now() - t; worst = std::max(worst, d); sum += d; } printf("%s: %.1f ms per picture, worst %.1f\n", pg ? "between two pages" : "opening", sum / 80, worst); }
    printf("%.1f MB\n", Mb());
    for (int k = 0; k < 3; k++) {   // closed and opened again
        g_visible = false; g_view.clear(); Sleep_(); Sleep(300); printf("asleep %.1f MB\n", Mb()); g_view.clear(); for (int i = 0; i < 28; i++) g_view.push_back(i);
        std::vector<DWORD> px(240 * 135, 0xff557799); g_behind.Put(px.data(), 240, 135); t = Now(); g_surf.Create(h, 1920, 1080); double a = Now(); Render(); printf("awake again: device %.0f ms, first picture %.0f ms\n", a - t, Now() - a);
    }
}
