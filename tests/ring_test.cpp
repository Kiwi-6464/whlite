// The Island on a desktop that is never shown: its pages follow the wheel and the touchpad, round and round; and how even the pictures are under load.
#define wWinMain island_wWinMain
#include "../mods/mac-island/main.cpp"
#undef wWinMain
#include <cstdio>
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static double Now() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && !strcmp(argv[1], "burn")) { ULONGLONG e = GetTickCount64() + 9000; std::vector<int> v(1 << 20); unsigned x = 1; while (GetTickCount64() < e) for (int i = 0; i < 1 << 20; i++) { x = x * 1664525 + 1013904223; v[x >> 12] += i; } return v[5] & 1; }
    HDESK d = CreateDesktopW(L"whlite-test2", nullptr, nullptr, 0, GENERIC_ALL, nullptr); if (!d || !SetThreadDesktop(d)) return puts("no test desktop"), 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); if (FindWindowW(L"Shell_TrayWnd", nullptr)) return puts("this is the user's desktop, stopping"), 1;
    CoInitialize(nullptr); wh::Smooth(); F().Init(); InitializeCriticalSection(&g_mcs); g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr); LoadCfg(); g_cfg.level = 0; gfx::G().soft = argc > 1 ? atoi(argv[1]) : 1;
    WNDCLASSW wc = {}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"ringtest"; RegisterClassW(&wc);
    g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, 0, 0, wc.hInstance, 0); Place(); if (!g_surf.W()) return puts("no picture"), 1;
    auto wheel = [](int delta) { WndProc(g_win, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), 0); };
    // the pointer is not over the Island here, so the clock of the pages is driven by hand
    auto run = [](int ms) { double e = Now() + ms, l = Now(); while (Now() < e) { double t = Now(); float dt = (float)(t - l) / 1000; l = t; if (g_scroll != g_scrollFrom && gfx::Ms() - g_wheelAt > 140) { float q = g_scroll - g_scrollFrom; GoTo(g_scrollFrom + std::copysign(std::ceil(std::max(0.f, std::fabs(q) - 0.25f)), q)); } Spring(g_pageAnim, g_pageV, g_scroll, 28.f, dt); Sleep(4); } };
    g_grow = 1.f; int seen[4] = {};
    for (int i = 0; i < 6; i++) { wheel(-120); run(350); CHECK(g_page == (i + 1) % kPages, "notch %d is at page %d", i, g_page); seen[g_page]++; CHECK(std::fabs(g_pageAnim - (i + 1)) < .02f, "and shown, at %.2f", g_pageAnim); }
    CHECK(seen[0] && seen[1] && seen[2] && seen[3], "every page comes by"); for (int i = 0; i < 8; i++) { wheel(120); run(350); } CHECK(g_page == 2 && g_scroll == -2.f, "back past the first page, at %d (%.1f)", g_page, g_scroll);
    GoTo(0); g_pageAnim = g_pageV = 0; for (int i = 0; i < 8; i++) { wheel(-6); run(10); } CHECK(g_pageAnim > .05f && g_pageAnim < .5f, "a touchpad moves it along at once, at %.2f", g_pageAnim); for (int i = 0; i < 6; i++) { wheel(-6); run(10); } run(500); CHECK(g_page == 1 && std::fabs(g_pageAnim - 1.f) < .01f, "and it goes on to the next page, at %.2f", g_pageAnim);
    wheel(-20); run(500); CHECK(g_page == 1 && std::fabs(g_pageAnim - 1.f) < .01f, "a touch by accident falls back, at %.2f", g_pageAnim); for (int i = 0; i < 40; i++) wheel(-120); CHECK(g_scroll <= g_pageAnim + 1.5f, "a hard flick does not spin on for seconds"); run(700);
    SYSTEM_INFO si; GetSystemInfo(&si); wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH); HANDLE job = CreateJobObjectW(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl = {}; jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof(jl));
    for (int i = 0; i < (int)si.dwNumberOfProcessors * 3 / 2; i++) { wchar_t c[MAX_PATH + 9]; swprintf(c, MAX_PATH + 9, L"\"%ls\" burn", me); STARTUPINFOW s = { sizeof(s) }; PROCESS_INFORMATION p; if (CreateProcessW(nullptr, c, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &s, &p)) { AssignProcessToJobObject(job, p.hProcess); CloseHandle(p.hThread); CloseHandle(p.hProcess); } }
    std::vector<DWORD> px(g_surfW * g_surfH); for (size_t i = 0; i < px.size(); i++) px[i] = 0xFF000000 | (DWORD)(i * 2654435761u >> 8); const bool film = argc > 2; g_behind.Put(px.data(), g_surfW, g_surfH);   // Windows shows nothing on this desktop, so the glass gets a picture by hand; with a second argument a new one every second time (sdk/glass.h takes at most thirty a second on the processor)
    Sleep(500); FILETIME a, b, k0, u0, k1, u1; wh::Awake(); g_peek = 1; std::vector<double> gap; GetProcessTimes(GetCurrentProcess(), &a, &b, &k0, &u0); double t0 = Now(), l = t0; for (int i = 0; Now() - t0 < 4000; i++) { if (i % 14 == 0) wheel(-120); double t = Now(); Spring(g_pageAnim, g_pageV, g_scroll, 28.f, (float)(t - l) / 1000); if (film && i % 2) { px[i % px.size()] ^= 0xffffff; g_behind.Put(px.data(), g_surfW, g_surfH); } Render(); gap.push_back(Now() - l); l = Now(); } GetProcessTimes(GetCurrentProcess(), &a, &b, &k1, &u1);
    auto q = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000.0; }; double n = (double)gap.size(), ms = (q(k1) + q(u1) - q(k0) - q(u0)) / n; std::sort(gap.begin(), gap.end());
    printf("%s, scrolling with every core busy: %.0f pictures a second, median %.1f, 99%% %.1f, worst %.0f ms, %.2f ms of the processor a picture, glass: %s%s\n", gfx::G().soft ? "processor" : "graphics card", n / 4, gap[(size_t)(n / 2)], gap[(size_t)(n * .99)], gap.back(), ms, g_behind.Live() ? "yes" : "no", film ? ", a film behind it" : "");
    CloseHandle(job); printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); fflush(stdout); ExitProcess(fails);
}
