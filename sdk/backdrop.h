// The desktop picture, small and soft: whlite's own wallpaper leaves it in the cache, the widgets lay it behind their glass.
// Made once per picture, so a widget of frosted glass costs no more than a plain one.
#pragma once
#include "whlite_sdk.h"
#include <algorithm>
#include <string>
#include <vector>

namespace wh {

struct Backdrop {
    static constexpr int W = 240, H = 135;
    std::vector<unsigned> px, sum;   // px: BGRA, one byte each; sum: blue, green, red, how many
    static std::wstring Path() { return Root() + L"\\cache\\backdrop.bin"; }

    void Rows(const unsigned* p, int w, int h, int y0, int rows) {   // the big picture comes in from top to bottom, all at once or in bands
        if (!y0) sum.assign(W * H * 4, 0);
        for (int y = 0; y < rows; y++) for (int x = 0; x < w; x++) {
            const unsigned c = p[(size_t)y * w + x]; unsigned* s = &sum[((size_t)(y + y0) * H / h * W + (size_t)x * W / w) * 4];
            s[0] += c & 255; s[1] += c >> 8 & 255; s[2] += c >> 16 & 255; s[3]++;
        }
    }
    void Soften() {   // three times a sliding average looks like a real blur
        px.assign(W * H, 0); std::vector<float> a(W * H * 3), b(a.size());
        for (int i = 0; i < W * H; i++) for (int k = 0; k < 3; k++) a[i * 3 + k] = (float)sum[i * 4 + k] / std::max(1u, sum[i * 4 + 3]);
        const int R = 5;
        for (int pass = 0; pass < 6; pass++) {
            const bool flat = pass % 2 == 0;
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 3; k++) {
                float t = 0; for (int d = -R; d <= R; d++) t += a[((flat ? y : std::clamp(y + d, 0, H - 1)) * W + (flat ? std::clamp(x + d, 0, W - 1) : x)) * 3 + k];
                b[(y * W + x) * 3 + k] = t / (2 * R + 1);
            }
            a.swap(b);
        }
        for (int i = 0; i < W * H; i++) px[i] = 0xFF000000u | (unsigned)(a[i * 3 + 2] + .5f) << 16 | (unsigned)(a[i * 3 + 1] + .5f) << 8 | (unsigned)(a[i * 3] + .5f);
        sum.clear();
    }
    void Save() {
        CreateDirectoryW((Root() + L"\\cache").c_str(), nullptr); const std::wstring to = Path(), tmp = to + L".tmp"; DWORD n = 0;
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) return;
        const bool ok = WriteFile(h, px.data(), (DWORD)(px.size() * 4), &n, nullptr) && n == px.size() * 4; CloseHandle(h);
        if (ok) MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING); else DeleteFileW(tmp.c_str());
    }
    bool Load() {
        HANDLE h = CreateFileW(Path().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); DWORD n = 0; px.assign(W * H, 0);
        const bool ok = h != INVALID_HANDLE_VALUE && ReadFile(h, px.data(), (DWORD)(px.size() * 4), &n, nullptr) && n == px.size() * 4; if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (!ok) px.clear(); return ok;
    }
    static ULONGLONG Written(const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA a; return GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) ? (ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime : 0; }
    // How bright it is behind a part of the screen, 0 to 1.
    float Light(RECT r, RECT screen) const {
        const int w = std::max(1L, screen.right - screen.left), h = std::max(1L, screen.bottom - screen.top); double t = 0; int n = 0;
        for (int y = std::clamp((int)(r.top - screen.top) * H / h, 0, H - 1); y <= std::clamp((int)(r.bottom - screen.top) * H / h, 0, H - 1); y++) for (int x = std::clamp((int)(r.left - screen.left) * W / w, 0, W - 1); x <= std::clamp((int)(r.right - screen.left) * W / w, 0, W - 1); x++) {
            const unsigned c = px[y * W + x]; t += (.11 * (c & 255) + .59 * (c >> 8 & 255) + .30 * (c >> 16 & 255)) / 255; n++;
        }
        return n ? (float)(t / n) : 0;
    }
};

}  // namespace wh
