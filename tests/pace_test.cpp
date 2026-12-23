// The real Dock on a desktop that is never shown, swept from end to end while every core is kept busy: how even are the pictures?
// pace_test <1 = as it is built, 0 = as it was before: ceiling of 22 MB and normal priority> <burners per core, 0 = no load>; pace_test parts: what a picture is made of
#include <windows.h>
static POINT g_testPointer = { 5, 5 };
static BOOL TestCursor(POINT* p) { *p = g_testPointer; return TRUE; }
#define DOCK_CURSOR TestCursor
#define wWinMain dock_wWinMain
#include "../mods/mac-dock/main.cpp"
#undef wWinMain
#include <psapi.h>
#include <cstdio>
static double Now() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart * 1000.0 / f.QuadPart; }
static DWORD Faults() { PROCESS_MEMORY_COUNTERS m = { sizeof(m) }; GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m)); return m.PageFaultCount; }
static double At(std::vector<double> v, double q) { if (v.empty()) return 0; std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, (size_t)(q * v.size()))]; }
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && !strcmp(argv[1], "burn")) { ULONGLONG e = GetTickCount64() + 20000; std::vector<int> v(1 << 20); unsigned x = 1; while (GetTickCount64() < e) for (int i = 0; i < 1 << 20; i++) { x = x * 1664525 + 1013904223; v[x >> 12] += i; } return v[5] & 1; }   // like a compiler: calculating and walking through memory
    if (argc > 1 && !strcmp(argv[1], "list")) {   // reading only: what the window list costs on the user's own desktop. Shows nothing
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); F().Init(); std::vector<double> a, b; for (int i = 0; i < 12; i++) { std::vector<WinInfo> w; double t = Now(); g_seen.clear(); EnumWindows(EnumWin, (LPARAM)&w); double u = Now(); CoversScreen(); QUERY_USER_NOTIFICATION_STATE st; SHQueryUserNotificationState(&st); a.push_back(u - t); b.push_back(Now() - u); if (!i) printf("first list %.1f ms, %d windows\n", a[0], (int)w.size()); }
        printf("list %.2f ms (worst %.1f), full screen check %.2f ms (worst %.1f)\n", At(a, .5), At(a, 1), At(b, .5), At(b, 1)); return 0; }
    bool parts = argc > 1 && !strcmp(argv[1], "parts"); int now = parts || argc < 2 ? 1 : atoi(argv[1]); float load = parts ? 0 : argc > 2 ? (float)atof(argv[2]) : 1.5f;
    HDESK d = CreateDesktopW(L"whlite-test", nullptr, nullptr, 0, GENERIC_ALL, nullptr); if (!d || !SetThreadDesktop(d)) { puts("no test desktop"); return 1; }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); if (FindWindowW(L"Shell_TrayWnd", nullptr)) { puts("this is the user's desktop, stopping"); return 1; }
    wh::SetWsCap(22);
    wh::S().Init(L"dock-test"); wh::S().SetStr(L"Behavior.TaskbarMode", L"keep"); wh::S().SetInt(L"Behavior.ReserveSpace", 0); wh::S().SetInt(L"Behavior.AutoHide", 0);
    if (!Init()) { puts("no Dock"); return 1; }
    if (!now) { wh::g_capped = false; SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL); }
    MSG m; auto pump = [&](double ms) { double e = Now() + ms; while (Now() < e) { MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_ALLINPUT, MWMO_INPUTAVAILABLE); while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); } }; pump(1500);
    if (parts) {
        auto cpu = [] { FILETIME c, e, k, u; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u); return (((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000.0; };
        auto run = [&](const char* n, auto draw) { double c = 0, t = 0; for (int i = 0; i < 160; i++) { if (i == 40) { c = cpu(); t = Now(); } g_behind.Take(); auto* rt = g_layer.Begin(); wh::g_back = &g_behind; draw(rt); wh::g_back = nullptr; g_layer.End(0); } printf("%-10s %.2f ms of the processor, %.2f ms in all\n", n, (cpu() - c) / 120, (Now() - t) / 120); };
        wh::Awake(); g_hide = 0; g_hideTarget = 0; run("nothing", [](auto*) {}); run("everything", [](auto* rt) { Draw(rt); }); auto tiles = g_tiles; auto items = g_items; g_tiles.clear(); run("no tiles", [](auto* rt) { Draw(rt); }); g_items.clear(); run("glass", [](auto* rt) { Draw(rt); });
        Geo g = PillGeo(); run("empty body", [&](auto* rt) { ID2D1SolidColorBrush* b; rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, .2f), &b); rt->FillRoundedRectangle({ D2D1::RectF(200, 60, 1700, 160), 20, 20 }, b); b->Release(); }); g_tiles = tiles; g_items = items; printf("%d icons, %d tiles\n", (int)items.size(), (int)tiles.size()); ExitProcess(0); }
    SYSTEM_INFO si; GetSystemInfo(&si); std::vector<HANDLE> ps; wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH); HANDLE job = CreateJobObjectW(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl = {}; jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof(jl));
    for (int i = 0; i < (int)(si.dwNumberOfProcessors * load); i++) { wchar_t c[MAX_PATH + 9]; swprintf(c, MAX_PATH + 9, L"\"%ls\" burn", me); STARTUPINFOW s = { sizeof(s) }; PROCESS_INFORMATION p; if (CreateProcessW(nullptr, c, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &s, &p)) { AssignProcessToJobObject(job, p.hProcess); CloseHandle(p.hThread); ps.push_back(p.hProcess); } }
    float l = PillGeo().pillL, r = PillGeo().pillR; LONG y = g_mon.bottom - (LONG)Px(30.f); ((BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize"))(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); g_testPointer = { (LONG)l + 20, y }; Kick();   // at once after a rest: also what the memory costs that was given back
    
    std::vector<double> gap, cost; double t0 = Now(), last = 0; DWORD f0 = Faults(); FILETIME c0, e0, k0, u0, k1, u1; GetProcessTimes(GetCurrentProcess(), &c0, &e0, &k0, &u0);
    while (Now() - t0 < 6000) {
        MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            double a = Now(), u = std::fmod((a - t0) / 700.0, 2.0); if (u > 1) u = 2 - u; g_testPointer.x = g_mon.left + (LONG)(l + 20 + (r - l - 40) * u);   // the whole Dock in 0.7 s
            bool fr = m.message == WM_TIMER && m.wParam == kFrameTimer; DispatchMessageW(&m); if (fr) { double b = Now(); cost.push_back(b - a); if (last) gap.push_back(b - last); last = b; }
        }
    }
    GetProcessTimes(GetCurrentProcess(), &c0, &e0, &k1, &u1); auto q = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000.0; }; int late = 0; for (double g : gap) late += g > 25; PROCESS_MEMORY_COUNTERS pm = { sizeof(pm) }; GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof(pm));
    printf("%s, load %.1f: %.0f pictures a second, gap median %.1f, 95%% %.1f, 99%% %.1f, worst %.0f ms, late %d of %d | in Frame median %.1f, worst %.0f ms | processor %.2f ms and %.0f page faults a picture | %.0f MB\n", now ? "NOW" : "BEFORE", load, gap.size() / 6.0, At(gap, .5), At(gap, .95), At(gap, .99), At(gap, 1), late, (int)gap.size(), At(cost, .5), At(cost, 1), (q(k1) + q(u1) - q(k0) - q(u0)) / std::max<size_t>(1, gap.size()), (double)(Faults() - f0) / std::max<size_t>(1, gap.size()), pm.WorkingSetSize / 1048576.0);
    CloseHandle(job); Uninit(); return 0;
}
