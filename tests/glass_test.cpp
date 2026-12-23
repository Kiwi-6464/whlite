// The live glass, on own windows outside the screen: does it follow what lies behind it, how fast, and does it cost nothing when nothing happens?
#include "../sdk/skin.h"
#include <psapi.h>
#include <cstdio>
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static double Now() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart * 1000.0 / f.QuadPart; }
static double Mb() { PROCESS_MEMORY_COUNTERS_EX c = { sizeof(c) }; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&c, sizeof(c)); return c.PrivateUsage / 1048576.0; }
static double Cpu() {   // milliseconds of the processor so far, from its cycles: the usual figure moves in steps of 16 ms
    static auto q = (BOOL(WINAPI*)(HANDLE, PULONG64))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryProcessCycleTime"); auto cyc = [] { ULONG64 c = 0; q(GetCurrentProcess(), &c); return (double)c; };
    static const double per = [&] { LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); double c = cyc(); QueryPerformanceCounter(&a); do QueryPerformanceCounter(&b); while (b.QuadPart - a.QuadPart < f.QuadPart / 10); return (cyc() - c) / 100; }(); return cyc() / per;
}
static int g_told; static HWND g_top;
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) { if (m == wh::WM_BEHIND) { g_told++; return 0; } return DefWindowProcW(h, m, w, l); }
static void Pump(double ms) { double e = Now() + ms; MSG m; do { MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_ALLINPUT, MWMO_INPUTAVAILABLE); while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); } while (Now() < e); }
struct Win { HWND h; gfx::Surface s; void Make(int x, int y, int w, int hh) { h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"glasstest", L"", WS_POPUP, x, y, w, hh, 0, 0, 0, 0); s.Create(h, w, hh); ShowWindow(h, SW_SHOWNA); } void Paint(unsigned c, float a = 1) { auto* rt = s.Begin(); rt->Clear(D2D1::ColorF(c, a)); s.End(0); } };
static ID2D1DeviceContext* cx; static ID2D1Bitmap1 *own, *cpu;
static unsigned See(wh::Glass& g, int x, int y) {   // draws the glass and reads one point of it
    g.Take(); wh::g_back = &g; cx->SetTarget(own); cx->BeginDraw(); cx->Clear(D2D1::ColorF(0, 0)); wh::SkinBody(cx, D2D1::RectF(20, 20, 280, 180), 24, 1, 1, wh::PART_PIECE); cx->EndDraw(); cx->SetTarget(nullptr); wh::g_back = nullptr;
    cpu->CopyFromBitmap(nullptr, own, nullptr); D2D1_MAPPED_RECT m; cpu->Map(D2D1_MAP_OPTIONS_READ, &m); unsigned p = *(unsigned*)(m.bits + y * m.pitch + x * 4); cpu->Unmap(); return p;
}
static bool Is(unsigned p, unsigned c) { for (int s : { 0, 8, 16 }) if (std::abs((int)(p >> s & 255) - (int)(c >> s & 255)) > 26) return false; return p >> 24 > 250; }

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    gfx::G().soft = argc > 1 && !strcmp(argv[1], "soft"); gfx::F().Init(); gfx::G().Init(); printf("%s\n", gfx::G().soft ? "processor" : "graphics card");
    WNDCLASSW wc = {}; wc.lpfnWndProc = Proc; wc.lpszClassName = L"glasstest"; RegisterClassW(&wc);
    const int X = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 4000, Y = 300;   // outside every screen
    Win a, b, top; a.Make(X, Y, 600, 400); b.Make(X + 700, Y, 200, 200); top.Make(X + 100, Y + 100, 300, 200); g_top = top.h; a.Paint(0x2060c0); b.Paint(0xc03020);
    auto fm = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED); gfx::G().dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &cx);
    cx->CreateBitmap({ 300, 200 }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, fm, 96, 96), &own); cx->CreateBitmap({ 300, 200 }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, fm, 96, 96), &cpu);
    wh::Glass g; unsigned p = See(g, 150, 100); CHECK(p >> 24 < 110, "without a picture it is simply see-through (%08x)", p); Pump(200); double m0 = Mb();
    for (int k = 0; k < 2; k++) { double t = Now(); g.On(top.h, { 0, 0, 300, 200 }); double u = Now(); while (!g.Live() && Now() - t < 1000) { Pump(1); g.Take(); } See(g, 150, 100); printf("our window waits %.1f ms, first picture after %.0f ms\n", u - t, Now() - t); CHECK(u - t < 12, "nothing stands still for it"); CHECK(g.Fading(), "the first picture fades in"); Pump(160); p = See(g, 150, 100); CHECK(Is(p, 0x2060c0), "it shows the window behind it: %08x", p); if (!k) { printf("memory of the glass %.1f MB\n", Mb() - m0); g.Off(); Pump(100); } }

    auto follow = [&](const char* what, int n, auto act, auto want) {   // from the change until the glass shows it
        double sum = 0, worst = 0; int got = 0;
        for (int i = 0; i < n; i++) { Pump(60); See(g, 150, 100); double t = Now(); act(i); while (Now() - t < 400) { Pump(0); p = See(g, 150, 100); if (Is(p, want(i))) { double d = Now() - t; sum += d; worst = std::max(worst, d); got++; break; } } }
        printf("%s: %d of %d, %.0f ms on average, worst %.0f\n", what, got, n, got ? sum / got : 0, worst); CHECK(got == n && sum / n < 60, "%s", what);
    };
    follow("another colour behind it", 20, [&](int i) { a.Paint(i % 2 ? 0x2060c0 : 0x103060); }, [](int i) { return i % 2 ? 0x2060c0u : 0x103060u; });
    follow("a window slides behind it", 20, [&](int i) { SetWindowPos(b.h, nullptr, i % 2 ? X + 700 : X + 150, Y + 50 * (i % 2 ? 0 : 1) + 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); wh::GlassChanged(); }, [](int i) { return i % 2 ? 0x103060u + 0x103060u : 0xc03020u; });
    SetWindowPos(b.h, top.h, X + 150, Y + 60, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE); wh::GlassChanged(); Pump(100); CHECK(Is(p = See(g, 150, 100), 0xc03020), "red in front: %08x", p);
    SetWindowPos(b.h, a.h, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); wh::GlassChanged(); Pump(100); CHECK(!Is(p = See(g, 150, 100), 0xc03020), "red behind the other one: %08x", p);
    ShowWindow(b.h, SW_HIDE); wh::GlassChanged(); Pump(300);

    {   // on a real window, the way Windows puts it on screen: a second glass above it looks at the first one
        Win eye; eye.Make(X + 100, Y + 100, 300, 200); SetWindowPos(eye.h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); wh::Glass e; e.On(eye.h, { 0, 0, 300, 200 }); double sum = 0; int got = 0;
        auto show = [&] { g.Take(); auto* rt = top.s.Begin(); wh::g_back = &g; wh::SkinBody(rt, D2D1::RectF(4, 4, 296, 196), 24, 1, 1, wh::PART_PIECE); wh::g_back = nullptr; top.s.End(0); };
        for (int i = 0; i < 20; i++) { Pump(10); show(); e.Take(); }
        for (int i = 0; i < 10; i++) { unsigned c = i % 2 ? 0x2060c0 : 0x7a2060; int n = g_told; a.Paint(c); double t = Now(); while (Now() - t < 500) { Pump(0); if (g_told != n) { n = g_told; show(); } if (Is(p = See(e, 150, 100), c)) { sum += Now() - t; got++; break; } } }
        printf("a real window of glass on screen: %d of 10, %.0f ms on average (seen through a second glass)\n", got, got ? sum / got : 0); CHECK(got == 10, "the glass on screen shows what is behind it, now %08x", p); DestroyWindow(eye.h);
    }

    {   // drawn again without a change it is the same picture (on the processor it then comes from a copy), and what one cannot see is let go
        auto full = [&] { See(g, 0, 0); D2D1_MAPPED_RECT m; cpu->Map(D2D1_MAP_OPTIONS_READ, &m); std::vector<BYTE> v(300 * 200 * 4); for (int y = 0; y < 200; y++) memcpy(&v[y * 1200], m.bits + y * m.pitch, 1200); cpu->Unmap(); return v; };
        a.Paint(0x2060c0); Pump(300); full(); auto one = full(), two = full(), three = full(); CHECK(one == two && two == three, "the same again"); a.Paint(0xc06020); Pump(300); auto four = full(), five = full(), six = full(); CHECK(four != three && four == five && five == six, "another one, and that again");
        a.Paint(0x406080); Pump(200); g.News(); See(g, 150, 100); a.Paint(0x406180); Pump(200); bool tiny = g.News(); a.Paint(0x407080); Pump(200); bool big = g.News(); CHECK(big && tiny != gfx::G().soft, "a change to see is drawn (%d), a tiny one not on the processor (%d)", big, tiny); See(g, 150, 100);
        a.Paint(0x2060c0); Pump(200); g.News(); See(g, 150, 100); a.Paint(0xc06020); Pump(200); See(g, 150, 100); a.Paint(0x2060c0); Pump(200); CHECK(g.News(), "back to what was drawn before the last one: also something new"); See(g, 150, 100);
    }

    // text: white over dark, dark over bright, and it changes along
    a.Paint(0xf4f4f8); Pump(400); for (int i = 0; i < 30; i++) { See(g, 150, 100); Pump(12); } CHECK(wh::g_ink == 1.f, "dark text on a white window, %.2f", wh::g_ink); a.Paint(0x101018); Pump(400); for (int i = 0; i < 30; i++) { See(g, 150, 100); Pump(12); } CHECK(wh::g_ink == 0.f, "white text on a dark window, %.2f", wh::g_ink);

    // changed several times while the program was busy: afterwards it shows the last one
    int bad = 0; for (int k = 0; k < 10; k++) { See(g, 150, 100); for (int i = 0; i < 6; i++) { a.Paint(i % 2 ? 0x802020 : 0x208020); Sleep(20); } a.Paint(k % 2 ? 0x2060c0 : 0x604010); Sleep(60); for (int i = 0; i < 20; i++) { Pump(5); p = See(g, 150, 100); } if (!Is(p, k % 2 ? 0x2060c0 : 0x604010)) bad++; } CHECK(!bad, "after a busy moment it stays behind %d of 10 times", bad);

    int n = g_told; double c = Cpu(), t = Now(); Pump(2000); printf("nothing happens for 2 s: %d messages, %.2f%% of a core\n", g_told - n, (Cpu() - c) / (Now() - t) * 100); CHECK(g_told - n <= 1, "it rests");
    n = 0; c = Cpu(); t = Now(); while (Now() - t < 2000) { a.Paint(0x202020 + (n++ % 200)); Pump(15); g.Take(); } printf("a film behind it: %.2f%% of a core\n", (Cpu() - c) / (Now() - t) * 100);
    g.On(top.h, { 128, 0, 224, 64 }); Pump(200); g.Take(); n = 0; c = Cpu(); t = Now(); while (Now() - t < 2000) { a.Paint(0x202020 + (n++ % 200)); Pump(15); g.Take(); } printf("a film behind a small piece of it: %.2f%% of a core\n", (Cpu() - c) / (Now() - t) * 100);
    a.Paint(0x2060c0); Pump(200); See(g, 150, 30); Pump(150); CHECK(Is(p = See(g, 150, 30), 0x2060c0), "a small piece is at the right place: %08x", p); g.On(top.h, { 0, 0, 300, 200 }); Pump(200); CHECK(Is(p = See(g, 240, 150), 0x2060c0), "and the whole again: %08x", p);
    g.Off(); Pump(100); n = g_told; for (int i = 0; i < 10; i++) { a.Paint(i % 2 ? 0xffffff : 0); Pump(16); } CHECK(g_told == n, "hidden it does not look any more"); printf("memory at the end %.1f MB more\n", Mb() - m0);
    printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); fflush(stdout); ExitProcess(fails);
}
