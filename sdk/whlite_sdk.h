// whlite SDK: what a "tool mod" needs. A tool mod is a small exe in <root>\mods\<id>.exe that whlite.exe starts
// and stops. Settings live in <root>\settings\<id>.txt (same file the settings window edits) and are reloaded
// live when the file changes, so toggling something in the UI applies without a restart.
#pragma once
#include "lang.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shldisp.h>
#include <exdisp.h>
#include <servprov.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace wh {

inline std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
inline std::string WToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

// <root> is the folder that contains whlite.exe (the mod exe sits in <root>\mods).
inline std::wstring Root() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p;
    s = s.substr(0, s.find_last_of(L'\\'));            // ...\mods\<id>
    for (;;) {                                          // up to the folder that holds "mods": that is the root
        size_t k = s.find_last_of(L'\\'); if (k == std::wstring::npos) return s;
        bool mods = _wcsicmp(s.c_str() + k + 1, L"mods") == 0; s = s.substr(0, k);
        if (mods) return s;
    }
}

class Settings {
   public:
    void Init(const std::wstring& id) { m_id = id; m_path = Root() + L"\\settings\\" + id + L".txt"; for (int i = 0; i < 30 && !Load() && Busy(); i++) Sleep(10); }

    // Re-reads the file when it changed. Returns true if something changed.
    bool Reload() {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!GetFileAttributesExW(m_path.c_str(), GetFileExInfoStandard, &fa)) return false;
        if (CompareFileTime(&fa.ftLastWriteTime, &m_mtime) == 0) return false;
        return Load();   // false while the settings page is still writing it: Busy(), the caller comes back
    }
    const std::wstring& Id() const { return m_id; }
    bool Busy() const { return m_busy; }
    bool TakeMissed() { bool m = m_missed; m_missed = false; return m; }   // changes from the settings page that came in just before we saved something ourselves

    int Int(const wchar_t* name, int def = 0) const {
        auto it = m_kv.find(name);
        if (it == m_kv.end()) return def;
        if (it->second.first == 'i') return _wtoi(it->second.second.c_str());
        wchar_t* end = nullptr; long v = wcstol(it->second.second.c_str(), &end, 10);   // a select with numeric options is saved as text
        return end && end != it->second.second.c_str() && !*end ? (int)v : def;
    }
    bool Bool(const wchar_t* name, bool def = false) const { return Int(name, def ? 1 : 0) != 0; }
    std::wstring Str(const wchar_t* name, const wchar_t* def = L"") const {
        auto it = m_kv.find(name);
        if (it == m_kv.end() || it->second.first != 's') return def;
        return it->second.second;
    }
    double Dbl(const wchar_t* name, double def = 0) const {
        auto it = m_kv.find(name);
        if (it == m_kv.end()) return def;
        return wcstod(it->second.second.c_str(), nullptr);
    }

    void SetStr(const wchar_t* name, const std::wstring& v) { Sync(); m_kv[name] = { 's', v }; Save(); }
    void SetInt(const wchar_t* name, int v) { Sync(); m_kv[name] = { 'i', std::to_wstring(v) }; Save(); }

   private:
    static std::wstring Unesc(const std::wstring& s) {
        std::wstring o;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == L'\\' && i + 1 < s.size()) { i++; o += s[i] == L'n' ? L'\n' : s[i] == L'r' ? L'\r' : s[i] == L't' ? L'\t' : s[i]; }
            else o += s[i];
        }
        return o;
    }
    static std::wstring Esc(const std::wstring& s) {
        std::wstring o;
        for (wchar_t c : s) { if (c == L'\\') o += L"\\\\"; else if (c == L'\n') o += L"\\n"; else if (c == L'\r') o += L"\\r"; else if (c == L'\t') o += L"\\t"; else o += c; }
        return o;
    }
    // Our own save writes the whole file: first take over what the settings page changed in the meantime, or it would be undone.
    void Sync() { for (int i = 0; i < 30; i++) { if (Reload()) m_missed = true; if (!m_busy) return; Sleep(10); } }
    // Time and contents come from the same open file; when it is locked nothing changes here and it is read again later.
    bool Load() {
        HANDLE h = CreateFileW(m_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        m_busy = h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND;
        if (h == INVALID_HANDLE_VALUE) return false;
        FILETIME mt = {}; GetFileTime(h, nullptr, nullptr, &mt);
        DWORD sz = GetFileSize(h, nullptr), got = 0;
        std::string raw(sz, 0);
        BOOL ok = ReadFile(h, raw.data(), sz, &got, nullptr);
        CloseHandle(h);
        if (!ok || got != sz) { m_busy = true; return false; }
        m_mtime = mt; m_kv.clear();
        std::wstring w = Utf8ToW(raw);
        size_t pos = 0;
        while (pos < w.size()) {
            size_t nl = w.find(L'\n', pos);
            std::wstring line = w.substr(pos, nl == std::wstring::npos ? std::wstring::npos : nl - pos);
            pos = nl == std::wstring::npos ? w.size() : nl + 1;
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            size_t t1 = line.find(L'\t');
            size_t t2 = t1 == std::wstring::npos ? t1 : line.find(L'\t', t1 + 1);
            if (t2 == std::wstring::npos) continue;
            std::wstring name = Unesc(line.substr(0, t1));
            wchar_t type = line[t1 + 1];
            std::wstring val = line.substr(t2 + 1);
            m_kv[name] = { (char)type, type == L's' ? Unesc(val) : val };
        }
        return true;
    }
    void Save() {
        std::wstring out;
        for (auto& [k, v] : m_kv) {
            out += Esc(k) + L"\t" + (wchar_t)v.first + L"\t" + (v.first == 's' ? Esc(v.second) : v.second) + L"\n";
        }
        std::string u = WToUtf8(out);
        HANDLE h = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 30 && h == INVALID_HANDLE_VALUE; i++) { if (i) Sleep(10); h = CreateFileW(m_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); }
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD w;
        WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
        CloseHandle(h);
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(m_path.c_str(), GetFileExInfoStandard, &fa)) m_mtime = fa.ftLastWriteTime;   // our own write is not a "change"
    }

    std::wstring m_id, m_path;
    FILETIME m_mtime = {}; bool m_busy = false, m_missed = false;
    std::map<std::wstring, std::pair<char, std::wstring>> m_kv;
};

inline Settings& S() { static Settings s; return s; }

struct ToolCallbacks {
    bool (*init)();            // create windows, start timers; return false to exit
    void (*settingsChanged)(); // settings file changed on disk
    void (*uninit)();          // restore anything you changed (taskbar, work area...)
};

// A hard ceiling on the working set (megabytes): above it pages go to the standby list, a cheap soft fault when they are needed again.
// Loading the graphics drivers would otherwise take a process to 60-150 MB for a moment. Can be changed while running.
inline void SetWsCap(unsigned mb) {
    static auto cap = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T, DWORD))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSizeEx");
    if (cap) cap(GetCurrentProcess(), 1u << 20, (SIZE_T)mb << 20, 0x4 /* QUOTA_LIMITS_HARDWS_MAX_ENABLE */);
}

// While a tool moves on screen it keeps the memory it uses: against the ceiling every picture had to fetch some thousand pages back, which made
// the Dock stand still for up to half a second on a busy computer. Call it for every picture; RunTool() lowers the ceiling again after 20 s of rest.
inline ULONGLONG g_awakeAt = 0; inline bool g_capped = true;
inline void Awake() {
    g_awakeAt = GetTickCount64(); if (!g_capped) return;
    static auto cap = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T, DWORD))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSizeEx");
    g_capped = false; if (cap) cap(GetCurrentProcess(), 1u << 20, (SIZE_T)200 << 20, 0x8 /* QUOTA_LIMITS_HARDWS_MAX_DISABLE */);
}

// For what follows the pointer: goes before programs that keep every core busy, and never to the slow cores or a coarse clock as Windows does with
// programs that are not in front. Costs nothing at rest: such a tool sleeps. Programs started from here keep the normal priority.
inline void Smooth() {
    PROCESS_POWER_THROTTLING_STATE pt = { PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED | 0x4 /* IGNORE_TIMER_RESOLUTION */, 0 };
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof(pt));
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
}

// Runs the tool: single instance, stops when whlite asks (event) or when the whlite tray process is gone.
inline int RunTool(const wchar_t* id, const ToolCallbacks& cb) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring mutexName = std::wstring(L"Local\\whlite-tool-") + id;
    HANDLE mutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    std::wstring evName = std::wstring(L"Local\\whlite-stop-") + id;
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, evName.c_str());

    HANDLE parent = nullptr;
    int argc; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i + 1 < argc; i++)
        if (wcscmp(argv[i], L"-parent") == 0) parent = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(argv[i + 1], nullptr, 10));

    SetWsCap(22);   // the wallpaper raises it itself for a video (the decoder)
    S().Init(id);
    if (!cb.init || !cb.init()) return 1;

    // No polling: the loop sleeps until a message, the stop event, the parent exiting or a change in the settings folder.
    std::wstring sdir = Root() + L"\\settings";
    HANDLE chg = FindFirstChangeNotificationW(sdir.c_str(), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
    HANDLE handles[3] = { stop, parent, nullptr };
    DWORD nh = parent ? 2 : 1;
    DWORD total = nh;
    if (chg != INVALID_HANDLE_VALUE) handles[total++] = chg;
    bool quit = false;
    ULONGLONG lastTrim = GetTickCount64(), lastCheck = lastTrim; bool again = false;
    while (!quit) {
        if (GetTickCount64() - lastTrim > 30000 && GetTickCount64() - g_awakeAt > 20000) {   // hand untouched pages back every 30 s, never while it moves: what the tool really holds stays small
            lastTrim = GetTickCount64(); if (!g_capped) { g_capped = true; SetWsCap(22); }
            static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
            if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        }
        DWORD r = MsgWaitForMultipleObjectsEx(total, handles, again ? 40 : 10000, QS_ALLINPUT, MWMO_INPUTAVAILABLE);   // 10 s: safety net if a notification is ever missed
        if (r < WAIT_OBJECT_0 + nh) break;
        bool check = r == WAIT_TIMEOUT || again || GetTickCount64() - lastCheck > 5000;   // the last one: a tool that is always drawing never times out
        if (total > nh && r == WAIT_OBJECT_0 + nh) { Sleep(60); FindNextChangeNotification(chg); check = true; }   // let the writer finish
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (check) {
            lastCheck = GetTickCount64(); bool changed = S().Reload(); again = S().Busy(); changed |= S().TakeMissed();
            if (changed && cb.settingsChanged) cb.settingsChanged();
        }
    }
    if (chg != INVALID_HANDLE_VALUE) FindCloseChangeNotification(chg);
    if (cb.uninit) cb.uninit();
    if (mutex) CloseHandle(mutex);
    return 0;
}

inline bool IsElevated() {
    HANDLE tok; TOKEN_ELEVATION e = {}; DWORD n = 0; bool r = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) { if (GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n)) r = e.TokenIsElevated != 0; CloseHandle(tok); }
    return r;
}

// Starts target through the Explorer that is already running (the desktop's IShellDispatch2, the way a double click does it). An elevated tool
// must not pass its rights on to the app, and this is about four times faster than starting a new explorer.exe (90 ms against 410 ms until the window).
inline bool OpenViaDesktop(const std::wstring& target, int show, const std::wstring& args = L"") {
    IShellWindows* sw = nullptr; bool ok = false;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&sw))) || !sw) return false;
    VARIANT loc, empty; VariantInit(&loc); VariantInit(&empty); V_VT(&loc) = VT_I4; V_I4(&loc) = CSIDL_DESKTOP;
    long hwnd = 0; IDispatch* disp = nullptr;
    if (SUCCEEDED(sw->FindWindowSW(&loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &disp)) && disp) {
        IServiceProvider* sp = nullptr; IShellBrowser* br = nullptr; IShellView* sv = nullptr; IDispatch* bg = nullptr; IShellFolderViewDual* fv = nullptr; IDispatch* app = nullptr; IShellDispatch2* sd = nullptr;
        if (SUCCEEDED(disp->QueryInterface(IID_PPV_ARGS(&sp))) && SUCCEEDED(sp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&br))) && SUCCEEDED(br->QueryActiveShellView(&sv)) &&
            SUCCEEDED(sv->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&bg))) && SUCCEEDED(bg->QueryInterface(IID_PPV_ARGS(&fv))) && SUCCEEDED(fv->get_Application(&app)) && SUCCEEDED(app->QueryInterface(IID_PPV_ARGS(&sd)))) {
            BSTR f = SysAllocString(target.c_str()); VARIANT va, dir, op, sh; VariantInit(&va); VariantInit(&dir); VariantInit(&op); VariantInit(&sh);
            V_VT(&sh) = VT_I4; V_I4(&sh) = show;
            if (!args.empty()) { V_VT(&va) = VT_BSTR; V_BSTR(&va) = SysAllocString(args.c_str()); }
            ok = SUCCEEDED(sd->ShellExecuteW(f, va, dir, op, sh));
            VariantClear(&va);
            SysFreeString(f);
        }
        if (sd) sd->Release(); if (app) app->Release(); if (fv) fv->Release(); if (bg) bg->Release(); if (sv) sv->Release(); if (br) br->Release(); if (sp) sp->Release();
        disp->Release();
    }
    sw->Release();
    return ok;
}

// ---- an app that was opened comes to the front ----
// Explorer starts the app for us and has no right to the foreground, so Windows leaves the new window behind the others.
inline void ToFront(HWND h) {
    if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);
    if (SetForegroundWindow(h) && GetForegroundWindow() == h) return;
    INPUT in = {}; in.type = INPUT_MOUSE; SendInput(1, &in, sizeof(in));   // an input that does nothing: Windows lets whoever had the last input choose the front window
    if (SetForegroundWindow(h) && GetForegroundWindow() == h) return;
    MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);   // still refused: borrow the input queue of the front window for a moment (needs a queue here)
    DWORD me = GetCurrentThreadId(), fg = GetWindowThreadProcessId(GetForegroundWindow(), nullptr); bool on = fg && fg != me && AttachThreadInput(me, fg, TRUE);
    BringWindowToTop(h); SetForegroundWindow(h);
    if (on) AttachThreadInput(me, fg, FALSE);
}

// A window of an app that can be seen: not minimised, not a tool window, not one of ours.
inline bool AppWindow(HWND h) {
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE); wchar_t c[64] = L"";
    if (!IsWindowVisible(h) || IsIconic(h) || (ex & WS_EX_NOACTIVATE) || ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) || !GetWindowTextLengthW(h)) return false;
    static auto attr = (HRESULT(WINAPI*)(HWND, DWORD, PVOID, DWORD))GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmGetWindowAttribute"); DWORD cloaked = 0;
    if (attr) attr(h, 14 /*DWMWA_CLOAKED*/, &cloaked, sizeof(cloaked));
    GetClassNameW(h, c, 64); return !cloaked && wcsncmp(c, L"whlite", 6) && wcscmp(c, L"Progman") && wcscmp(c, L"WorkerW") && wcscmp(c, L"Shell_TrayWnd") && wcscmp(c, L"Shell_SecondaryTrayWnd");
}
inline std::vector<HWND> AppWindows() {
    std::vector<HWND> v; EnumWindows([](HWND h, LPARAM p) -> BOOL { if (AppWindow(h)) ((std::vector<HWND>*)p)->push_back(h); return TRUE; }, (LPARAM)&v); return v;
}

// Made before an app is opened, asked again and again afterwards: which window has to come to the front now?
struct Opened {
    std::vector<HWND> seen = AppWindows(); ULONGLONG t0 = GetTickCount64(), end = t0 + 15000; HWND base = nullptr; DWORD pid = 0;
    bool Known(HWND h) const { return std::find(seen.begin(), seen.end(), h) != seen.end(); }
    HWND Step(HWND front, ULONGLONG now) {
        std::vector<HWND> all = AppWindows();
        if (now - t0 < 700) base = front;   // the Launchpad is still closing: Windows picks a front window itself
        else if (front != base && Known(front)) { end = 0; return nullptr; }   // you went on with another window yourself: leave you alone
        for (HWND h : all) {
            if (Known(h)) continue;
            DWORD p = 0; GetWindowThreadProcessId(h, &p);
            if (pid && p != pid) continue;
            seen.push_back(h); base = h;
            if (!pid) { pid = p; end = now + 5000; }   // a start picture first, the real window a little later
            if (h != front) return h;
        }
        return nullptr;
    }
    void Watch() { t0 = GetTickCount64(); end = t0 + 15000; while (GetTickCount64() < end) { if (HWND h = Step(GetForegroundWindow(), GetTickCount64())) ToFront(h); Sleep(60); } }
};

// For an app that is started without Open(): make one before it, then call this.
inline void WatchOpened(Opened* o) { HANDLE t = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { ((Opened*)p)->Watch(); delete (Opened*)p; return 0; }, o, 0, nullptr); if (t) CloseHandle(t); else delete o; }

struct OpenJob { std::wstring target; int show; std::wstring args; };
inline DWORD WINAPI OpenThread(LPVOID p) {
    OpenJob* j = (OpenJob*)p;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Opened o; bool ok = OpenViaDesktop(j->target, j->show, j->args);
    CoUninitialize();
    if (!ok) { std::wstring a = L"\"" + j->target + L"\""; ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, j->show); }   // no desktop to ask: the slower way
    delete j; o.Watch();
    return 0;
}

// Starts a program, file or shell: target. An elevated whlite hands this to Explorer, so the app does not run as administrator too.
// The calling thread is not held up: the shell calls happen on a short-lived thread of their own.
inline void Open(const std::wstring& target, int show = SW_SHOWNORMAL, const std::wstring& args = L"") {
    AllowSetForegroundWindow(ASFW_ANY);   // you just clicked here, so the right is ours to pass on: an app that is already open can come forward itself
    if (IsElevated()) {
        OpenJob* j = new OpenJob{ target, show, args };
        HANDLE t = CreateThread(nullptr, 0, OpenThread, j, 0, nullptr);
        if (t) { CloseHandle(t); return; }
        delete j;
        std::wstring a = L"\"" + target + L"\""; ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, show);
    }
    else ShellExecuteW(nullptr, L"open", target.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, show);
}

// Opens the whlite settings window (the tray process owns it).
inline void OpenSettingsWindow() {
    std::wstring exe = Root() + L"\\whlite.exe";
    ShellExecuteW(nullptr, L"open", exe.c_str(), (L"--settings " + S().Id()).c_str(), Root().c_str(), SW_HIDE);
}

}  // namespace wh
