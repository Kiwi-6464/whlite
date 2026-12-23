// What plays, as the Island publishes it for the others: one shared block in memory (title, artist, colour and a 96 px cover), so only that tool talks to Windows' media sessions.
#pragma once
#include <windows.h>

namespace wh {

struct SharedMedia { unsigned magic, seq; int has, playing; float ar, ag, ab; wchar_t title[128], artist[128]; int cw, ch; unsigned char px[96 * 96 * 4]; };
constexpr unsigned kMediaMagic = 0x4D454431u;

template <class Fn> inline bool ReadShared(Fn fn) {   // false: the Island is not running
    HANDLE fm = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\whlite-media"); if (!fm) return false;
    if (auto* sm = (const SharedMedia*)MapViewOfFile(fm, FILE_MAP_READ, 0, 0, sizeof(SharedMedia))) { if (sm->magic == kMediaMagic) fn(*sm); UnmapViewOfFile(sm); }
    CloseHandle(fm); return true;
}

inline void MediaKey(WORD vk) {
    INPUT in[2] = {}; in[0].type = in[1].type = INPUT_KEYBOARD; in[0].ki.wVk = in[1].ki.wVk = vk; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

}  // namespace wh
