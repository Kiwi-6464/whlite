// How much processor time and memory the Island costs per picture: island_speed 0 (graphics card) | 1 (processor)
#define wWinMain island_wWinMain
#include "../mods/mac-island/main.cpp"
#undef wWinMain
#include <psapi.h>
static double Cpu() {   // milliseconds of the processor so far, from its cycles: the usual figure moves in steps of 16 ms
    static auto q = (BOOL(WINAPI*)(HANDLE, PULONG64))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryProcessCycleTime"); auto cyc = [] { ULONG64 c = 0; q(GetCurrentProcess(), &c); return (double)c; };
    static const double per = [&] { LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); double c = cyc(); QueryPerformanceCounter(&a); do QueryPerformanceCounter(&b); while (b.QuadPart - a.QuadPart < f.QuadPart / 10); return (cyc() - c) / 100; }(); return cyc() / per;
}
int main(int, char** v) {
    CoInitialize(nullptr); InitializeCriticalSection(&g_mcs); gfx::G().soft = atoi(v[1]); gfx::F().Init(); gfx::G().Init();
    g_dpi = 1.25f; g_cfg.level = 0; g_cfg.w = 120; g_cfg.h = 30; g_cfg.ew = 540; g_cfg.eh = 206; Fonts(); g_surfW = (int)Px(600.f); int H = (int)Px(236.f);
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, g_surfW, H, 0, 0, 0, 0); gfx::Surface s; if (!s.Create(h, g_surfW, H)) { puts("FAIL"); return 1; }
    g_v.has = g_v.playing = true; g_v.title = L"Een liedje"; g_v.artist = L"Artiest"; g_v.dur = 215; g_peek = 1.f;
    std::vector<DWORD> px(g_surfW * H); for (size_t i = 0; i < px.size(); i++) px[i] = 0xFF000000 | (DWORD)(i * 2654435761u >> 8);
    for (int film : { 0, 1 }) for (float grow : { 0.f, 1.f }) {   // at rest behind the glass, or something new every picture
        g_grow = grow; g_behind.Put(px.data(), g_surfW, H); double c = Cpu(); for (int i = 0; i < 150; i++) { if (film) g_behind.Put(px.data(), g_surfW, H); g_behind.Take(); ID2D1DeviceContext* rt = s.Begin(); wh::g_back = &g_behind; Paint(rt); wh::g_back = nullptr; s.End(0); Sleep(8); }
        PROCESS_MEMORY_COUNTERS_EX m{ sizeof(m) }; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof(m));
        printf("%s, %s%s: %.2f ms per picture, %.1f MB\n", atoi(v[1]) ? "processor" : "graphics card", grow ? "open" : "small", film ? ", a film behind it" : "", (Cpu() - c) / 150, m.PrivateUsage / 1048576.0);
    }
}
