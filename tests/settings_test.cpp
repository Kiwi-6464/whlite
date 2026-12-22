// A tool and the settings page that write the same file at the same time: nothing may get lost.
#include "../sdk/whlite_sdk.h"
#include <atomic>
#include <cstdio>
static std::wstring f; static std::atomic<bool> stop{ false };
static void Page(int n) { std::string s = "Theme\ts\t" + std::to_string(n) + "\nPinned\ts\tkeep\n" + std::string(20000, '#') + "\n"; HANDLE h; while ((h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)) == INVALID_HANDLE_VALUE) Sleep(1); DWORD w; WriteFile(h, s.data(), 9000, &w, nullptr); Sleep(3); WriteFile(h, s.data() + 9000, (DWORD)s.size() - 9000, &w, nullptr); CloseHandle(h); }
int main() {
    std::wstring d = wh::Root() + L"\\settings"; CreateDirectoryW(d.c_str(), nullptr); f = d + L"\\t.txt"; Page(0); wh::S().Init(L"t"); int bad = 0, empty = 0;
    for (int i = 1; i <= 150; i++) {
        HANDLE t = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { Page((int)(INT_PTR)p); return 0; }, (LPVOID)(INT_PTR)i, 0, nullptr); bool seen = false;
        for (int k = 0; k < 200 && !seen; k++) { wh::S().Reload(); if (wh::S().Str(L"Pinned") != L"keep") empty++; seen = wh::S().Str(L"Theme") == std::to_wstring(i); if (!seen) Sleep(1); }
        WaitForSingleObject(t, INFINITE); CloseHandle(t); if (!seen) bad++;
    }
    printf("missed %d of 150, defaults seen %d times\n", bad, empty);
    Page(777); wh::S().SetStr(L"Mine", L"x"); bool kept = wh::S().Str(L"Theme") == L"777" && wh::S().TakeMissed(); printf("own save keeps the page's change: %d\n", kept);
    DeleteFileW(f.c_str()); bad = bad || empty || !kept; printf(bad ? "FAILED\n" : "ALL OK\n"); return bad;
}
