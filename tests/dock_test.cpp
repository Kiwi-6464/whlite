// Tests the Dock without a window, without the screen and without the mouse: works out a pointer sweep and draws to PNG files.
// Build and run: see tests/run.sh
#include <windows.h>
static POINT g_testPointer = { 5, 5 };
static BOOL TestCursor(POINT* p) { *p = g_testPointer; return TRUE; }
#define DOCK_CURSOR TestCursor
#define wWinMain dock_wWinMain
#include "../mods/mac-dock/main.cpp"
#undef wWinMain
#include <psapi.h>
#include <cstdio>
static int fails;
#include "shot.h"
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void Shot(const wchar_t* file, D2D1_COLOR_F back, bool fly = false) {
    ID2D1DeviceContext* cx = nullptr; gfx::G().dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &cx);
    ID2D1Bitmap1 *b = nullptr, *cpu = nullptr; D2D1_SIZE_U sz = { (UINT)g_winW, (UINT)g_winH }; if (fly) sz = { (UINT)Px(g_fly.w + 2 * kFlyM), (UINT)Px(g_fly.hgt + 2 * kFlyM) };
    auto fm = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    cx->CreateBitmap(sz, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, fm, 96, 96), &b);
    cx->CreateBitmap(sz, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, fm, 96, 96), &cpu);
    cx->SetTarget(b); DropD2dIcons();
    HRESULT hr = S_OK; auto cpuMs = [] { FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u); return (((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000.0; };
    ID2D1Bitmap1* sync = nullptr; cx->CreateBitmap({ 1, 1 }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, fm, 96, 96), &sync); double ms = 0;   // reading a pixel back waits until the picture is really finished
    for (int k = 0; k < 42; k++) {
        if (k == 2) ms = -cpuMs();
        cx->BeginDraw(); cx->Clear(back); if (fly) DrawFly(cx); else Draw(cx); hr = cx->EndDraw(); D2D1_POINT_2U o = { 0, 0 }; D2D1_RECT_U one = { 0, 0, 1, 1 }; sync->CopyFromBitmap(&o, b, &one); D2D1_MAPPED_RECT mr; if (SUCCEEDED(sync->Map(D2D1_MAP_OPTIONS_READ, &mr))) sync->Unmap();
    }
    ms = (ms + cpuMs()) / 4; sync->Release();
    CHECK(SUCCEEDED(hr), "drawing %ls: %lx (the whole frame is dropped)", file, hr);
    cpu->CopyFromBitmap(nullptr, b, nullptr); D2D1_MAPPED_RECT m; cpu->Map(D2D1_MAP_OPTIONS_READ, &m);
    IWICStream* st; F().wic->CreateStream(&st); st->InitializeFromFilename(file, GENERIC_WRITE);
    IWICBitmapEncoder* e; F().wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e); e->Initialize(st, WICBitmapEncoderNoCache);
    IWICBitmapFrameEncode* fr; e->CreateNewFrame(&fr, nullptr); fr->Initialize(nullptr); fr->SetSize(sz.width, sz.height); GUID pf = GUID_WICPixelFormat32bppBGRA; fr->SetPixelFormat(&pf);
    fr->WritePixels(sz.height, m.pitch, m.pitch * sz.height, m.bits); fr->Commit(); e->Commit(); fr->Release(); e->Release(); st->Release();
    cpu->Unmap(); cpu->Release(); b->Release(); DropD2dIcons(); cx->Release();
    printf("%ls: %.2f ms of the processor per frame\n", file, ms / 10);
}
static void Run(int frames) { for (int i = 0; i < frames; i++) Animate(1 / 60.f); }

static void Sweep(const wchar_t* style) {
    g_cfg.magStyle = style; g_lens = 0; Layout();
    Strip s = Rest(); size_t n = g_items.size();
    std::vector<float> last(n), v(n, 0.f), span; std::vector<int> turns(n, 0); float minW = 1e9f, maxJump = 0, maxFar = 0, edge0 = 0, edgeMove = 0;
    g_inside = true; g_cursor = { (LONG)s.a, g_winH - 40 }; Run(60);
    for (size_t i = 0; i < n; i++) last[i] = g_items[i].cx;
    edge0 = PillGeo().pillL;
    for (float x = s.a; x < s.iconEnd; x += 7.f) {   // about 420 px a second
        g_cursor.x = (LONG)x; Animate(1 / 60.f);
        for (size_t i = 0; i < n; i++) {
            float d = g_items[i].cx - last[i]; last[i] = g_items[i].cx;
            if (std::fabs(d) > 0.05f) { if (v[i] && (d > 0) != (v[i] > 0)) turns[i]++; v[i] = d; }
            maxJump = std::max(maxJump, std::fabs(d)); minW = std::min(minW, g_items[i].w);
            if (style[0] == L'm' && std::fabs(s.left[i] - x) > Reach() + Px(80.f)) maxFar = std::max(maxFar, std::fabs(d));
        }
        edgeMove = std::max(edgeMove, std::fabs(PillGeo().pillL - edge0));
    }
    // tiles are magnetic too: they swell under the pointer and make room, smoothly, and the point under the pointer stays put
    if (!g_tiles.empty()) {
        size_t m = g_tiles.size(); std::vector<float> lx(m), lv(m); std::vector<int> tt(m); float big = 0, jump = 0;
        g_cursor.x = (LONG)(s.iconEnd - 5); Run(90); for (size_t i = 0; i < m; i++) lx[i] = g_tiles[i].x + g_tiles[i].w / 2;
        for (float x = s.iconEnd; x < s.b; x += 3.f) {
            g_cursor.x = (LONG)x; Animate(1 / 60.f);
            for (size_t i = 0; i < m; i++) { float now = g_tiles[i].x + g_tiles[i].w / 2, d = now - lx[i]; lx[i] = now; jump = std::max(jump, std::fabs(d)); if (std::fabs(d) > 0.05f) { if (lv[i] && (d > 0) != (lv[i] > 0)) tt[i]++; lv[i] = d; } big = std::max(big, g_tiles[i].w / Px(TileWidth(g_tiles[i].kind))); }
            CHECK(PillGeo().pillR > g_tiles.back().x + g_tiles.back().w, "tiles stay in the Dock");
        }
        printf("%ls: tiles swell to %.0f%%, largest step %.1f px, change direction at most %d times\n", style, big * 100, jump, *std::max_element(tt.begin(), tt.end()));
        CHECK(big > 1.08f && big < 1.35f, "tiles are magnetic, %.2f", big); CHECK(jump < Px(4.f), "tiles jump %.1f", jump); CHECK(*std::max_element(tt.begin(), tt.end()) <= 2 || jump < 0.5f, "tiles wobble");   // compact: neighbours give way and come back, less than half a pixel a frame
        float x = s.iconEnd + Px(kTileRoom); for (size_t k = 0; k < m; k++) { float w = Px(TileWidth(g_tiles[k].kind)); g_cursor.x = (LONG)(x + w / 2); Run(90); auto& tl = g_tiles[k]; CHECK(TileHit((float)g_cursor.x, PillGeo().iconBottom - 5) == (int)k && std::fabs(tl.x + tl.w / 2 - (x + w / 2)) < Px(6.f), "tile %d stays under the pointer", (int)k); x += w + Px(kTileGap); }
    }
    int t = *std::max_element(turns.begin(), turns.end());
    printf("%ls: icons change direction at most %d times, largest step %.1f px a frame, icons out of reach move %.3f px, smallest icon %.0f%%, left end moves %.1f px\n", style, t, maxJump, maxFar, 100 * minW / Base(), edgeMove);
    CHECK(maxFar < 0.05f, "icons out of reach move"); CHECK(maxJump < Px(8.f), "icons jump");
    if (style[0] == L'm') { CHECK(t == 0, "icons wobble"); CHECK(minW >= Base() * 0.995f, "icons shrink"); }
    else { CHECK(minW > Base() * 0.8f, "icons shrink too much"); CHECK(edgeMove < 1.f, "the ends move"); CHECK(t <= 2, "icons wobble"); }
}

static void Pump(int ms) { ULONGLONG e = GetTickCount64() + ms; MSG m; while (GetTickCount64() < e) { while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); Sleep(2); } }
static void Mem(const char* what) { PROCESS_MEMORY_COUNTERS_EX pm = { sizeof(pm) }; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof(pm)); printf("%s: working set %.1f MB, private %.1f MB\n", what, pm.WorkingSetSize / 1048576.0, pm.PrivateUsage / 1048576.0); }

// The real Dock, window and all, on a desktop of its own that is never shown. The exe must be in <folder>\mods\x\, so that it uses
// <folder>\settings and not the user's.
static int Live() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    HDESK d = CreateDesktopW(L"whlite-test", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!d || !SetThreadDesktop(d)) { printf("no test desktop\n"); return 1; }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FindWindowW(L"Shell_TrayWnd", nullptr)) { printf("this is the user's desktop, stopping\n"); return 1; }
    // first with a copy of the user's own settings (only the taskbar setting differs: that one would reach the real desktop)
    wh::SetWsCap(22); wh::S().Init(L"dock-test");
    wh::S().SetStr(L"Behavior.TaskbarMode", L"keep"); wh::S().SetInt(L"Behavior.ReserveSpace", 0); wh::S().SetInt(L"Behavior.AutoHide", 1);
    bool ok = Init(); CHECK(ok, "the Dock starts"); if (!ok) return 1;
    auto region = [] { RECT r = {}; HRGN g = CreateRectRgn(0, 0, 0, 0); GetWindowRgn(g_win, g); GetRgnBox(g, &r); DeleteObject(g); return r; };
    printf("own settings: %d icons, %d tiles, icon %.0f px, Dock %.0f of %d px\n", (int)g_items.size(), (int)g_tiles.size(), Base(), PillGeo().pillR - PillGeo().pillL, g_winW);
    Pump(1500); Mem("started");
    auto hidden = [&](const char* when) { RECT r = region(); CHECK(g_hide >= 1.f, "%s: hidden, at %.2f", when, g_hide); CHECK(r.right <= r.left || r.bottom <= r.top, "%s: catches no clicks", when); CHECK(!g_ticking, "%s: no frames", when); CHECK(!KillTimer(g_win, kInfoTimer), "%s: facts not read", when); };
    hidden("at start");
    if (getenv("PRESENT")) {   // where the time of one picture goes
        auto now = [] { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart * 1000.0 / f.QuadPart; };
        g_hide = 0; for (UINT sync : { 1u, 0u }) for (int flush : { 1, 0 }) { double d = 0, e = 0, w = 0, m = 0; for (int i = 0; i < 40; i++) { double t = now(); if (flush) DwmFlush(); double t0 = now(); w += t0 - t; auto* rt = g_layer.Begin(); wh::g_back = &g_behind; Draw(rt); wh::g_back = nullptr; double t1 = now(); g_layer.End(sync); double t2 = now(); d += t1 - t0; e += t2 - t1; m = std::max(m, t2 - t0); } printf("sync %u, flush %d: wait %.1f, draw %.1f, show %.1f, worst %.1f ms\n", sync, flush, w / 40, d / 40, e / 40, m); }
        return 0;
    }
    LONG mx = (g_mon.left + g_mon.right) / 2, edge = g_mon.bottom - 1;
    g_testPointer = { g_mon.left + 3, edge }; Pump(400); CHECK(g_hide >= 1.f, "the corner beside the Dock leaves it hidden");
    {   // while the Launchpad is open the Dock stays away, whatever the pointer does
        WNDCLASSW lc = {}; lc.lpfnWndProc = DefWindowProcW; lc.hInstance = GetModuleHandleW(nullptr); lc.lpszClassName = L"whlite_mac_launchpad"; RegisterClassW(&lc);
        HWND lp = CreateWindowExW(WS_EX_TOOLWINDOW, lc.lpszClassName, L"", WS_POPUP | WS_VISIBLE, 0, 0, 300, 300, nullptr, nullptr, lc.hInstance, nullptr); Pump(400);
        g_testPointer = { mx, edge }; Pump(900); CHECK(g_hide >= 1.f, "the edge does not bring it up over the Launchpad, at %.2f", g_hide);
        g_testPointer = { mx, 100 }; ShowWindow(lp, SW_HIDE); Pump(400); CHECK(g_hide >= 1.f, "stays away after the Launchpad closes");
        g_testPointer = { mx, edge }; Pump(900); CHECK(g_hide <= 0.05f, "and comes up again as usual");
        ShowWindow(lp, SW_SHOWNA); Pump(1200); CHECK(g_hide >= 1.f, "a Dock that is up leaves when the Launchpad opens, at %.2f", g_hide); DestroyWindow(lp); g_testPointer = { mx, 100 }; Pump(400);
    }
    g_testPointer = { mx, edge }; ULONGLONG t0 = GetTickCount64(); while (g_hide > 0.05f && GetTickCount64() - t0 < 3000) Pump(5); printf("comes up in %d ms\n", (int)(GetTickCount64() - t0)); CHECK(g_hide <= 0.05f, "the edge brings it up"); Pump(300);
    CHECK(g_inside && region().top < PillGeo().pillT, "takes the pointer"); CHECK(KillTimer(g_win, kInfoTimer), "facts are read again"); InfoTick();
    g_testPointer.y = (LONG)(g_mon.bottom - g_winH + PillGeo().pillT - Px(20.f)); Pump(900); CHECK(g_hide == 0.f, "20 px above the Dock it stays"); g_testPointer.y = (LONG)(g_mon.bottom - g_winH + PillGeo().pillT - 60); for (ULONGLONG w = GetTickCount64(); region().top < PillGeo().pillT - Px(9.f) && g_hideTarget < 0.5f && GetTickCount64() - w < 1000;) Pump(5); CHECK(region().top >= PillGeo().pillT - Px(9.f), "clicks above it go through before it has hidden, region from %d, Dock from %.0f", (int)region().top, PillGeo().pillT); CHECK(g_hideTarget < 0.5f, "still there");
    g_testPointer.y = 100; g_menuOpen = true; Pump(900); CHECK(g_hide == 0.f, "an open menu holds it"); g_menuOpen = false; Kick();
    t0 = GetTickCount64(); while (g_hideTarget < 0.5f && GetTickCount64() - t0 < 3000) Pump(5); int gone = (int)(GetTickCount64() - t0); printf("leaves after %d ms\n", gone); CHECK(gone > 350 && gone < 600, "waits 400 ms"); Pump(900); hidden("after leaving");
    // windows of another program, with one of its icons pinned: seen without being told
    wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH); wh::S().SetInt(L"Behavior.AutoHide", 0); wh::S().SetInt(L"Behavior.SeparateWindows", 1);
    wh::S().SetStr(L"Behavior.Pinned", me); SettingsChanged(); Pump(300); size_t before = g_items.size();
    wchar_t desk[] = L"whlite-test", cmd[MAX_PATH + 20]; swprintf(cmd, MAX_PATH + 20, L"\"%ls\" windows", me); STARTUPINFOW si = { sizeof(si) }; si.lpDesktop = desk; PROCESS_INFORMATION pi = {};
    for (int k = 0; k < 6; k++) {   // half of the times the program is killed, so that its windows are gone at once
        CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi); Pump(900); size_t during = g_items.size();
        if (k % 2) TerminateProcess(pi.hProcess, 0); WaitForSingleObject(pi.hProcess, 8000); Pump(500); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        printf("two windows opened and closed: %d, %d, %d icons\n", (int)before, (int)during, (int)g_items.size()); CHECK(during == before + 2 && g_items.size() == before, "open windows get an icon each, gone within half a second");
    }
    wh::S().SetStr(L"Behavior.Pinned", L"C:\\Windows\\explorer.exe|C:\\Windows\\System32\\notepad.exe|C:\\Windows\\regedit.exe|C:\\Windows\\System32\\cmd.exe"); SettingsChanged(); Pump(500);
    CHECK(g_items.size() >= 7 && g_tiles.size() >= 2, "icons and tiles, got %d and %d", (int)g_items.size(), (int)g_tiles.size());
    auto pins = [] { std::wstring s; for (auto& i : g_items) if (i.pinned) { s += i.key.substr(i.key.find_last_of(L'\\') + 1); s += L' '; } return s; };
    auto send = [](UINT m, WPARAM w, float x, float y) { SendMessageW(g_win, m, w, MAKELPARAM((int)x, (int)y)); };
    printf("pinned: %ls\n", pins().c_str()); size_t n = PinnedList().size(); CHECK(n == 4, "four pinned");
    float y = PillGeo().iconBottom - 10; int a = 2;
    {   // folding tiles out
        g_testPointer = { g_mon.left + 5, 5 }; int nt = (int)g_tiles.size(); auto click = [&](int i) { float x = g_tiles[i].x + g_tiles[i].w - 8; send(WM_LBUTTONDOWN, MK_LBUTTON, x, y); send(WM_LBUTTONUP, 0, x, y); };
        for (int i = 0; i < nt; i++) { TileKind k = g_tiles[i].kind; click(i); CHECK(FlyOpen() && g_fly.kind == k, "tile %d folds out", k); Pump(400); RECT r; GetWindowRect(g_fly.h, &r); CHECK(IsWindowVisible(g_fly.h) && r.top + Px(kFlyM) >= 0 && r.bottom - Px(kFlyM) <= g_mon.bottom - g_winH + PillGeo().pillT + 1, "above the Dock"); CHECK(g_menuOpen, "Dock waits"); }
        CHECK(!g_flyPace.Running(), "no frames once open"); click(nt - 1); CHECK(!FlyOpen() && !g_menuOpen, "second click folds in"); Pump(400); CHECK(!g_fly.h && !g_fly.surf, "window and memory given back");
        click(nt - 1); Pump(300); SendMessageW(g_fly.h, WM_LBUTTONUP, 0, MAKELPARAM((int)((g_fly.btns[1].r.left + g_fly.btns[1].r.right) / 2), (int)((g_fly.btns[1].r.top + g_fly.btns[1].r.bottom) / 2))); CHECK(g_fly.month == 1, "next month, at %d", g_fly.month);
        send(WM_LBUTTONDOWN, MK_LBUTTON, g_items[0].cx, 3); CHECK(!FlyOpen(), "a click beside it closes it"); Pump(300); Mem("after the panels");
    }
    send(WM_LBUTTONDOWN, MK_LBUTTON, g_items[a].cx, y); float to = g_items[a + 2].cx + 25;
    for (float x = g_items[a].cx; x < to; x += 9) { send(WM_MOUSEMOVE, MK_LBUTTON, x, y); Pump(8); }
    send(WM_LBUTTONUP, 0, to, y); Pump(400); printf("moved:  %ls\n", pins().c_str()); CHECK(g_items[a + 2].key.find(L"explorer") != std::wstring::npos, "dragging changes the order");
    send(WM_LBUTTONDOWN, MK_LBUTTON, g_items[a].cx, y); float up = g_items[a].cx;
    for (float v = y; v > 5; v -= 9) { send(WM_MOUSEMOVE, MK_LBUTTON, up, v); Pump(8); }
    CHECK(g_dragOut, "pulled off"); send(WM_LBUTTONUP, 0, up, 5); Pump(400); printf("pulled off: %ls\n", pins().c_str()); CHECK(PinnedList().size() == 3, "pulling off removes");
    PinAt({ L"C:\\Windows\\System32\\Taskmgr.exe" }, PinIndex(g_items[a + 1].cx - 2)); Pump(400); printf("dropped: %ls\n", pins().c_str()); CHECK(g_items[a + 1].key.find(L"taskmgr") != std::wstring::npos, "a dropped program lands at the mark");
    RECT r0, r1; GetWindowRect(g_win, &r0); wh::S().SetInt(L"Layout.IconSize", 40); SettingsChanged(); Pump(400); GetWindowRect(g_win, &r1);
    CHECK(r1.right - r1.left == g_mon.right - g_mon.left && r1.bottom == g_mon.bottom, "the window covers the width"); CHECK(!g_taskbarHidden, "taskbar untouched");
    FILETIME c, e, k0, u0, k1, u1; GetProcessTimes(GetCurrentProcess(), &c, &e, &k0, &u0); Pump(6000); GetProcessTimes(GetCurrentProcess(), &c, &e, &k1, &u1);
    auto q = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
    printf("at rest: %.2f%% of one core (this test's own loop included)\n", (q(k1) + q(u1) - q(k0) - q(u0)) / 10000.0 / 6000 * 100); Mem("at rest");
    for (int k = 0; k < 4; k++) { for (int i = 0; i < 40; i++) { SettingsChanged(); Refresh(false); InfoTick(); Pump(12); } char b[80]; sprintf(b, "after %d rebuilds, %lu GDI and %lu USER objects", (k + 1) * 40, GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS), GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS)); Mem(b); }
    Uninit(); printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); fflush(stdout); return fails;
}

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && !wcscmp(argv[1], L"windows")) {   // the other program in the live test: two windows for a second and a half
        for (int i = 0; i < 2; i++) CreateWindowExW(0, L"STATIC", i ? L"venster twee" : L"venster een", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 400, 300, nullptr, nullptr, nullptr, nullptr);
        Pump(1500); return 0;
    }
    if (argc > 1 && !wcscmp(argv[1], L"live")) return Live();
    if (argc > 1 && !wcscmp(argv[1], L"keys")) { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); for (int i = 2; i < argc; i++) printf("%ls -> %ls\n", argv[i], KeyOf(argv[i]).c_str()); return 0; }   // which program a shortcut stands for
    F().Init(); gfx::G().Init();
    if (argc > 2 && !wcscmp(argv[1], L"weather")) { WeatherData w; bool ok = FetchWeather(argv[2], w); printf("weather %d: %d deg, feels %d, %d..%d, code %d\n", ok, w.temp, w.feels, w.lo, w.hi, w.code); return !ok; }
    g_mon = { 0, 0, 1920, 1080 }; g_dpi = 1.25f; g_cfg.iconSize = 48; g_cfg.autoHide = true;
    g_winW = 1920; g_winH = (int)(Px(48.f) * 1.5f + Px(110.f));
    const wchar_t* ex[] = { L"C:\\Windows\\explorer.exe", L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"C:\\Windows\\System32\\notepad.exe", L"C:\\Windows\\System32\\mspaint.exe", L"C:\\Windows\\System32\\calc.exe", L"C:\\Windows\\System32\\cmd.exe", L"C:\\Windows\\System32\\Taskmgr.exe", L"C:\\Windows\\regedit.exe" };
    auto add = [&](const wchar_t* k, const wchar_t* l, int f) { Item it; it.key = k; it.launch = l; it.name = L"Voorbeeldapp"; it.launcher = f == 1; it.quick = f == 2; it.pinned = f == 3; it.running = f == 4; it.trash = f == 5; g_items.push_back(it); };
    add(L"l", L"launcher", 1); add(L"q", L"quick", 2);
    int k = 0; for (auto* e : ex) { wchar_t n[8]; swprintf(n, 8, L"p%d", k++); add(n, e, 3); }
    for (int i = 0; i < 3; i++) { wchar_t n[8]; swprintf(n, 8, L"r%d", i); add(n, ex[i], 4); }
    add(L"t", L"shell:RecycleBinFolder", 5);
    ReadInfo(); Sleep(300); ReadInfo();
    CHECK(!g_info.time.empty() && g_info.ram > 0 && g_info.cpu >= 0 && g_info.cpu <= 100, "facts on the tiles");
    g_info.batt = 83; g_info.ac = false; g_info.battLeft = 11520; g_cfg.city = L"Amsterdam"; g_info.hasWeather = true; g_info.temp = 7; g_info.feels = 4; g_info.lo = 2; g_info.hi = 9; g_info.code = 61; g_info.place = L"Amsterdam";
    g_media.has = true; g_media.playing = false; g_media.title = L"Een liedje met een lange titel"; g_media.artist = L"Artiest";
    BuildTiles(); CHECK(g_tiles.size() == 5, "five tiles"); g_hide = 0; g_hideTarget = 0; Layout();
    printf("Dock width %.0f of %d px, icon %.0f px\n", PillGeo().pillR - PillGeo().pillL, g_winW, Base());
    CHECK(PillGeo().pillL - MaxGrow() / 2 > 0 && PillGeo().pillR + MaxGrow() / 2 < g_winW, "the Dock fits, magnified too");

    Sweep(L"mac"); Sweep(L"compact");
    // the quick panel is open: whatever the pointer does, nothing may move
    g_cfg.magStyle = L"mac"; g_inside = true; g_cursor.x = (LONG)g_items[4].cx; Run(60); g_menuOpen = true; Run(5);
    std::vector<float> at; for (auto& i : g_items) at.push_back(i.cx);
    float mv = 0; for (int x = 200; x < 1700; x += 13) { g_cursor.x = x; bool m = Animate(1 / 60.f); (void)m; for (size_t i = 0; i < at.size(); i++) mv = std::max(mv, std::fabs(at[i] - g_items[i].cx)); }
    printf("quick panel open, pointer moving: icons move %.3f px\n", mv); CHECK(mv < 0.01f, "the Dock moves under an open panel");
    g_menuOpen = false;
    // a window opens and closes: everything glides, nothing jumps
    g_inside = false; g_cursor.x = 0; Run(90);
    float a0 = g_items[0].cx, L0 = PillGeo().pillL; { Glide gl; Item it = g_items[10]; it.key = L"new"; g_items.insert(g_items.begin() + 12, it); }
    CHECK(std::fabs(g_items[0].cx - a0) < 0.6f && std::fabs(PillGeo().pillL - L0) < 0.6f, "a new window makes the Dock jump"); Run(3); Shot(L"open.png", D2D1::ColorF(0.35f, 0.42f, 0.50f)); Run(90);
    { Glide gl; g_items.erase(g_items.begin() + 12); } Run(90); CHECK(std::fabs(g_items[0].cx - a0) < 0.6f, "back in place");
    // a Store app that was updated is still the same app
    CHECK(KeyOf(L"C:\\Program Files\\WindowsApps\\Claude_19.1.0.0_x64__abc\\app\\claude.exe") == KeyOf(L"C:\\Program Files\\WindowsApps\\Claude_19.1.7.0_x64__abc\\app\\Claude.exe"), "an update makes another app of it");
    CHECK(KeyOf(L"C:\\Program Files\\WindowsApps\\A_1_x64__p\\a.exe") != KeyOf(L"C:\\Program Files\\WindowsApps\\B_1_x64__p\\a.exe") && KeyOf(L"C:\\x_1_2\\a.exe") == L"c:\\x_1_2\\a.exe", "other apps stay apart");
    // pinning by dropping
    float mark; CHECK(PinIndex(0.f, &mark) == 0 && mark > 0, "pin before the first"); CHECK(PinIndex(g_items[5].cx + 1) == 4, "pin after the fourth, got %d", (int)PinIndex(g_items[5].cx + 1)); CHECK(PinIndex(5000.f) == 8, "pin at the end");
    CHECK(Pinnable(L"C:\\Windows") && Pinnable(L"C:\\a.LNK") && !Pinnable(L"C:\\a.txt"), "what can be pinned");
    g_dropMark = mark; PinIndex(g_items[5].cx + 1, &g_dropMark); Shot(L"rest.png", D2D1::ColorF(0.35f, 0.42f, 0.50f)); g_dropMark = -1;
    g_inside = true; g_cursor.x = (LONG)g_items[4].cx; g_hover = 4; Run(60); Shot(L"hover.png", D2D1::ColorF(0.35f, 0.42f, 0.50f));
    g_hover = -1; g_hoverTile = 2; g_media.playing = true; g_cursor.x = (LONG)g_tiles[2].x + 20; Run(60); Shot(L"tile.png", D2D1::ColorF(0.35f, 0.42f, 0.50f));
    g_media.has = false; BuildTiles(); g_hoverTile = -1; g_cfg.magStyle = L"compact"; g_hover = 6; g_cursor.x = (LONG)g_items[6].cx; g_lens = 0; Run(60); Shot(L"light.png", D2D1::ColorF(0.75f, 0.80f, 0.86f));
    g_cfg.magStyle = L"mac"; g_info.code = 1; g_info.ac = true; Run(60); Shot(L"glass.png", D2D1::ColorF(0.12f, 0.10f, 0.14f));
    // the panels, over white, dark and colours
    g_media.has = true; g_media.playing = false; g_info.nDays = 6; g_info.wind = 21; g_info.humid = 82; g_info.rain = 65; { Info::Day d[6] = { { 61, 9, 2 }, { 3, 8, 1 }, { 0, 5, -3 }, { 73, 2, -4 }, { 80, 6, 0 }, { 2, 9, 4 } }; std::copy(d, d + 6, g_info.days); }
    for (int i = 0; i < 60; i++) { g_cpuHist[i] = 22 + 18 * std::sin(i * 0.4f); g_ramHist[i] = 34 + 3 * std::sin(i * 0.1f); }
    TopProcs(); Sleep(400); g_fly.procs = TopProcs(); CHECK(g_fly.procs.size() == 5 && g_fly.procs[0].mb > 20 && g_fly.procs[0].mb >= g_fly.procs[4].mb, "busiest programs");
    for (auto& pr : g_fly.procs) CHECK(pr.cpu >= 0 && pr.cpu <= 100.5, "processor share %.1f", pr.cpu);
    for (int sk = 2; sk < 3; sk++) for (int back = 0; back < 3; back++) {
        wchar_t f[40]; wh::g_glassLight = back == 0; swprintf(f, 40, L"dock%d%d.png", sk, back);
        CHECK(SUCCEEDED(ShotGlass(f, g_winW, g_winH, back, [&](ID2D1DeviceContext* rt) { Draw(rt); })), "Dock look");
        for (int k = T_MEDIA; k <= T_CLOCK; k++) { g_fly.kind = (TileKind)k; FlySize(); g_fly.ox = Px(180); g_fly.t0 = 0; swprintf(f, 40, L"fly%d%d%d.png", sk, back, k); CHECK(SUCCEEDED(ShotGlass(f, (UINT)Px(g_fly.w + 2 * kFlyM), (UINT)Px(g_fly.hgt + 2 * kFlyM), back, [&](ID2D1DeviceContext* rt) { DrawFly(rt); }, Px(kFlyM))), "fold-out look"); }
    }
    wh::g_glassLight = false;
    g_cfg.magStyle = L"mac"; g_hover = -1; BuildTiles(); g_hoverTile = 2; Layout(); g_inside = true; g_cursor.x = (LONG)(g_tiles[2].x + g_tiles[2].w / 2); Run(90); Shot(L"tilebig.png", D2D1::ColorF(0.35f, 0.42f, 0.50f));
    // very many windows: the tiles make room first, only then icons get smaller; everything still fits
    g_cfg.magStyle = L"mac"; for (int i = 0; i < 6; i++) { Item it = g_items[10]; it.key = L"k" + std::to_wstring(i); g_items.insert(g_items.begin() + 12, it); } BuildTiles(); printf("%d icons: %d tiles, icon %.0f px\n", (int)g_items.size(), (int)g_tiles.size(), Base()); CHECK(Base() >= Px(48.f) * 0.9f, "tiles make room for icons");
    for (int i = 0; i < 26; i++) { Item it = g_items[10]; it.key = L"m" + std::to_wstring(i); g_items.insert(g_items.begin() + 12, it); } BuildTiles(); Layout();
    printf("%d icons: icon %.0f px, Dock %.0f px\n", (int)g_items.size(), Base(), PillGeo().pillR - PillGeo().pillL); CHECK(Rest().b - Rest().a < g_winW, "many windows fit");
    PROCESS_MEMORY_COUNTERS_EX pm = { sizeof(pm) }; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof(pm)); printf("private memory %.1f MB\n", pm.PrivateUsage / 1048576.0);
    printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); return fails;
}
