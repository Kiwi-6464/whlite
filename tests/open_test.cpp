// Which window comes to the front after an app is opened. On a desktop that is never shown.
#include "../sdk/whlite_sdk.h"
#include <cstdio>
static int fails; static void Check(bool ok, const char* n) { if (!ok) { fails++; printf("FAIL: %s\n", n); } }
static HWND Win(const wchar_t* cls, DWORD ex = 0) { return CreateWindowExW(ex, cls, L"App", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr); }
int main() {
    HDESK d = CreateDesktopW(L"whlite-open-test", nullptr, nullptr, 0, GENERIC_ALL, nullptr); if (!d || !SetThreadDesktop(d)) { printf("FAIL: no desktop\n"); return 1; }
    for (auto n : { L"open_a", L"whlite_x" }) { WNDCLASSW c = {}; c.lpfnWndProc = DefWindowProcW; c.lpszClassName = n; c.hInstance = GetModuleHandleW(nullptr); RegisterClassW(&c); }
    HWND was = Win(L"open_a"), other = Win(L"open_a"), low = Win(L"open_a"); ShowWindow(low, SW_MINIMIZE);
    { wh::Opened o; ULONGLONG t = o.t0;
      Check(!o.Step(was, t + 100), "windows that were there stay where they are");
      Win(L"open_a", WS_EX_TOOLWINDOW); Win(L"open_a", WS_EX_NOACTIVATE); Win(L"whlite_x"); Check(!o.Step(was, t + 800), "tool windows and our own do not count");
      HWND a = Win(L"open_a"); Check(o.Step(was, t + 900) == a, "the new window comes to the front"); Check(!o.Step(a, t + 960), "once"); Check(o.end == t + 5900, "and then a short while for the real window after a start picture");
      HWND b = Win(L"open_a"); Check(o.Step(a, t + 1500) == b, "the real window after the start picture too");
      HWND c = Win(L"open_a"); Check(!o.Step(c, t + 1600), "a window that is in front already is left alone"); }
    { wh::Opened o; ShowWindow(low, SW_RESTORE); Check(o.Step(was, o.t0 + 800 - 200) == low, "an app that was minimised comes forward"); }
    { wh::Opened o; o.Step(was, o.t0 + 100); o.Step(was, o.t0 + 800); Check(!o.Step(other, o.t0 + 900) && !o.end, "if you go on in another window, nothing is taken from you"); }
    { wh::Opened o; o.Step(nullptr, o.t0 + 100); o.Step(other, o.t0 + 400); o.Step(other, o.t0 + 900); Check(o.end != 0, "the closing Launchpad does not count as going on"); }
    printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); return fails;
}
