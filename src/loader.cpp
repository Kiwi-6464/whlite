// whlite.exe - standalone replacement for the Windhawk engine.
//   whlite.exe                tray app: injects the runtime, runs Invisible Borders
//   whlite.exe --install      copies everything to %LOCALAPPDATA%\whlite, imports
//                             the mods + settings from an existing Windhawk install
//   whlite.exe -tool-mod <id> host process for "tool mods" (Dynamic Island)
#define WIN32_LEAN_AND_MEAN
#include "../sdk/lang.h"
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <string.h>
#include <wchar.h>

// MinGW's swprintf treats %s as narrow; the msvcrt variant takes wide strings.
#define swprintf _snwprintf

#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#define COLOR_NONE_VAL 0xFFFFFFFEu
#define COLOR_DEFAULT_VAL 0xFFFFFFFFu

static const WCHAR* kWindhawkMods = L"C:\\ProgramData\\Windhawk\\Engine\\Mods\\64";
static const WCHAR* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const WCHAR* kRunName = L"whlite";

static WCHAR g_exe[MAX_PATH];
static WCHAR g_root[MAX_PATH];
static WCHAR g_dll[MAX_PATH];

// ---------------------------------------------------------------------------
// Small helpers.
// ---------------------------------------------------------------------------
static bool g_quiet;
static void Msg(const WCHAR* text, UINT icon = MB_ICONINFORMATION) { if (g_quiet) return; MessageBoxW(nullptr, text, L"whlite", MB_OK | icon); }

static bool ReadAll(const WCHAR* path, char** out, size_t* len) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    char* b = (char*)calloc((size_t)sz.QuadPart + 2, 1);
    DWORD got = 0;
    ReadFile(h, b, (DWORD)sz.QuadPart, &got, nullptr);
    CloseHandle(h);
    *out = b; *len = got;
    return true;
}

static bool WriteUtf8(const WCHAR* path, const WCHAR* text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    char* s = (char*)malloc(n + 1);
    WideCharToMultiByte(CP_UTF8, 0, text, -1, s, n, nullptr, nullptr);
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = false;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w;
        ok = WriteFile(h, s, n ? n - 1 : 0, &w, nullptr);
        CloseHandle(h);
    }
    free(s);
    return ok;
}

// Growable wide string builder.
struct Buf {
    WCHAR* p = nullptr; size_t n = 0, cap = 0;
    void add(const WCHAR* s, size_t l) {
        if (n + l + 1 > cap) { cap = (n + l + 1) * 2; p = (WCHAR*)realloc(p, cap * sizeof(WCHAR)); }
        memcpy(p + n, s, l * sizeof(WCHAR)); n += l; p[n] = 0;
    }
    void add(const WCHAR* s) { add(s, wcslen(s)); }
    void addEsc(const WCHAR* s) {
        for (; *s; s++) {
            switch (*s) {
                case L'\\': add(L"\\\\"); break;
                case L'\n': add(L"\\n"); break;
                case L'\r': add(L"\\r"); break;
                case L'\t': add(L"\\t"); break;
                default: add(s, 1); break;
            }
        }
    }
};

static bool WildMatch(const WCHAR* pat, const WCHAR* s) {
    while (*pat) {
        if (*pat == L'*') {
            while (*pat == L'*') pat++;
            if (!*pat) return true;
            for (; *s; s++) if (WildMatch(pat, s)) return true;
            return false;
        }
        if (!*s) return false;
        if (*pat != L'?' && towlower(*pat) != towlower(*s)) return false;
        pat++; s++;
    }
    return !*s;
}

static bool ListMatches(const WCHAR* list, const WCHAR* name) {
    WCHAR tmp[512];
    wcsncpy(tmp, list, 511); tmp[511] = 0;
    for (WCHAR* tok = wcstok(tmp, L"|"); tok; tok = wcstok(nullptr, L"|")) {
        if (WildMatch(tok, name)) return true;
    }
    return false;
}

static void InitPaths() {
    GetModuleFileNameW(nullptr, g_exe, MAX_PATH);
    wcscpy(g_root, g_exe);
    *wcsrchr(g_root, L'\\') = 0;
    swprintf(g_dll, MAX_PATH, L"%s\\windhawk.dll", g_root);
}

// ---------------------------------------------------------------------------
// mods.cfg
// ---------------------------------------------------------------------------
struct ModCfg {
    WCHAR id[96], dll[128], include[512], exclude[256];
    bool disabled;
};
static ModCfg g_cfg[32];
static int g_cfgN;

static void LoadCfg() {
    g_cfgN = 0;
    WCHAR p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%s\\mods.cfg", g_root);
    char* raw; size_t len;
    if (!ReadAll(p, &raw, &len)) return;
    int n = MultiByteToWideChar(CP_UTF8, 0, raw, (int)len, nullptr, 0);
    WCHAR* w = (WCHAR*)calloc(n + 2, sizeof(WCHAR));
    MultiByteToWideChar(CP_UTF8, 0, raw, (int)len, w, n);
    free(raw);
    for (WCHAR* line = w; *line;) {
        WCHAR* nl = wcschr(line, L'\n');
        if (nl) *nl = 0;
        size_t ll = wcslen(line);
        if (ll && line[ll - 1] == L'\r') line[ll - 1] = 0;
        WCHAR* f[5] = {}; int nf = 0;
        for (WCHAR* s = line; nf < 5;) {
            f[nf++] = s;
            WCHAR* t = wcschr(s, L'\t');
            if (!t) break;
            *t = 0; s = t + 1;
        }
        if (nf == 5 && f[0][0] != L'#' && g_cfgN < 32) {
            ModCfg& c = g_cfg[g_cfgN++];
            wcsncpy(c.id, f[0], 95); wcsncpy(c.dll, f[1], 127);
            wcsncpy(c.include, f[2], 511); wcsncpy(c.exclude, f[3], 255);
            c.disabled = wcscmp(f[4], L"1") == 0;
        }
        if (!nl) break;
        line = nl + 1;
    }
    free(w);
}


// New mods that ship with a newer whlite appear in mods.cfg (disabled) without touching the user's choices.
static void MergeDefaultCfg() {
    WCHAR a[MAX_PATH], b[MAX_PATH];
    swprintf(a, MAX_PATH, L"%s\\mods.cfg", g_root);
    swprintf(b, MAX_PATH, L"%s\\mods.default.cfg", g_root);
    char *cur = nullptr, *def = nullptr; size_t cl = 0, dl = 0;
    if (!ReadAll(b, &def, &dl)) return;
    if (!ReadAll(a, &cur, &cl)) { cur = (char*)calloc(1, 2); cl = 0; }
    std::string out(cur, cl);
    if (!out.empty() && out.back() != '\n') out += "\n";
    bool changed = false;
    size_t pos = 0;
    std::string d(def, dl);
    while (pos < d.size()) {
        size_t nl = d.find('\n', pos);
        std::string line = d.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? d.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t t = line.find('\t');
        if (line.empty() || line[0] == '#' || t == std::string::npos) continue;
        std::string idTab = line.substr(0, t + 1);
        bool have = out.compare(0, idTab.size(), idTab) == 0 || out.find("\n" + idTab) != std::string::npos;
        if (!have) { out += line + "\n"; changed = true; }
    }
    if (changed) {
        HANDLE h = CreateFileW(a, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(h); }
    }
    free(cur); free(def);
}

static ModCfg* FindCfg(const WCHAR* id) {
    for (int i = 0; i < g_cfgN; i++) if (wcscmp(g_cfg[i].id, id) == 0) return &g_cfg[i];
    return nullptr;
}

// Reads an int setting ("name\ti\tvalue") from settings\<id>.txt.
static int ReadIntSetting(const WCHAR* id, const WCHAR* name, int def) {
    WCHAR p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%s\\settings\\%s.txt", g_root, id);
    char* raw; size_t len;
    if (!ReadAll(p, &raw, &len)) return def;
    char key[200];
    WideCharToMultiByte(CP_UTF8, 0, name, -1, key, 190, nullptr, nullptr);
    strcat(key, "\ti\t");
    char* hit = strstr(raw, key);
    int r = def;
    if (hit && (hit == raw || hit[-1] == '\n')) r = atoi(hit + strlen(key));
    free(raw);
    return r;
}

// ---------------------------------------------------------------------------
// Install / import from Windhawk.
// ---------------------------------------------------------------------------
static bool RegStr(HKEY k, const WCHAR* name, WCHAR* out, DWORD chars) {
    DWORD type, sz = chars * sizeof(WCHAR);
    out[0] = 0;
    return RegQueryValueExW(k, name, nullptr, &type, (BYTE*)out, &sz) == ERROR_SUCCESS && type == REG_SZ;
}

static void DumpKeyValues(HKEY k, Buf& out) {
    for (DWORD i = 0;; i++) {
        WCHAR name[512]; DWORD nl = 512, type = 0, dl = 0;
        if (RegEnumValueW(k, i, name, &nl, nullptr, &type, nullptr, &dl) != ERROR_SUCCESS) break;
        BYTE* data = (BYTE*)calloc(dl + 4, 1);
        DWORD dl2 = dl; nl = 512;
        RegEnumValueW(k, i, name, &nl, nullptr, &type, data, &dl2);
        if (type == REG_DWORD) {
            WCHAR v[32]; swprintf(v, 32, L"%d", (int)*(DWORD*)data);
            out.addEsc(name); out.add(L"\ti\t"); out.add(v); out.add(L"\n");
        } else if (type == REG_SZ) {
            out.addEsc(name); out.add(L"\ts\t"); out.addEsc((WCHAR*)data); out.add(L"\n");
        } else if (type == REG_BINARY) {
            out.addEsc(name); out.add(L"\tb\t");
            static const WCHAR hx[] = L"0123456789abcdef";
            for (DWORD b = 0; b < dl2; b++) { WCHAR c[2] = { hx[data[b] >> 4], hx[data[b] & 15] }; out.add(c, 2); }
            out.add(L"\n");
        }
        free(data);
    }
}

static void RunIcacls(const WCHAR* dir, const WCHAR* grant) {
    WCHAR cmd[1024];
    swprintf(cmd, 1024, L"icacls \"%s\" /grant \"%s\" /t /q", dir, grant);
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi;
    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 30000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
}

static bool Install() {
    WCHAR local[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return false;
    WCHAR dest[MAX_PATH];
    swprintf(dest, MAX_PATH, L"%s\\whlite", local);
    const WCHAR* sub[] = { L"", L"\\mods", L"\\settings", L"\\storage", L"\\logs" };
    for (auto s : sub) { WCHAR d[MAX_PATH]; swprintf(d, MAX_PATH, L"%s%s", dest, s); CreateDirectoryW(d, nullptr); }

    // 1. our binaries
    WCHAR a[MAX_PATH], b[MAX_PATH];
    swprintf(b, MAX_PATH, L"%s\\whlite.exe", dest);
    CopyFileW(g_exe, b, FALSE);
    swprintf(a, MAX_PATH, L"%s\\windhawk.dll", g_root);
    swprintf(b, MAX_PATH, L"%s\\windhawk.dll", dest);
    if (!CopyFileW(a, b, FALSE)) { Msg(wh::Tr(L"windhawk.dll naast whlite.exe ontbreekt."), MB_ICONERROR); return false; }

    // 2. mods from Windhawk
    HKEY mods;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Windhawk\\Engine\\Mods", 0, KEY_READ | KEY_WOW64_64KEY, &mods) != ERROR_SUCCESS) {
        Msg(wh::Tr(L"Geen Windhawk-instellingen gevonden in het register."), MB_ICONERROR);
        return false;
    }
    Buf cfg;
    cfg.add(L"# id\\tdll\\tinclude\\texclude\\tdisabled\n");
    int count = 0;
    for (DWORD i = 0;; i++) {
        WCHAR id[128]; DWORD il = 128;
        if (RegEnumKeyExW(mods, i, id, &il, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY mk;
        if (RegOpenKeyExW(mods, id, 0, KEY_READ | KEY_WOW64_64KEY, &mk) != ERROR_SUCCESS) continue;
        WCHAR lib[128], inc[512], exc[256];
        RegStr(mk, L"LibraryFileName", lib, 128);
        RegStr(mk, L"Include", inc, 512);
        RegStr(mk, L"Exclude", exc, 256);
        DWORD dis = 0, sz = sizeof(dis);
        RegQueryValueExW(mk, L"Disabled", nullptr, nullptr, (BYTE*)&dis, &sz);

        swprintf(a, MAX_PATH, L"%s\\%s", kWindhawkMods, lib);
        swprintf(b, MAX_PATH, L"%s\\mods\\%s", dest, lib);
        if (lib[0] && CopyFileW(a, b, FALSE)) {
            // Tool mods run in whlite.exe instead of windhawk.exe.
            WCHAR inc2[512]; wcscpy(inc2, inc);
            WCHAR* hit = wcsstr(inc2, L"windhawk.exe");
            if (hit) { WCHAR rest[512]; wcscpy(rest, hit + 12); wcscpy(hit, L"whlite.exe"); wcscat(inc2, rest); }
            // Invisible borders is handled natively by the tray app, not injected.
            bool native = wcscmp(id, L"invisible-borders") == 0;
            cfg.add(id); cfg.add(L"\t"); cfg.add(lib); cfg.add(L"\t"); cfg.add(inc2); cfg.add(L"\t");
            cfg.add(exc); cfg.add(L"\t"); cfg.add(dis ? L"1" : L"0"); cfg.add(L"\n");
            count++;
        } else {
            Msg(wh::Tr(L"Mod-DLL niet gevonden, overgeslagen."), MB_ICONWARNING);
        }

        // settings
        HKEY sk;
        if (RegOpenKeyExW(mk, L"Settings", 0, KEY_READ | KEY_WOW64_64KEY, &sk) == ERROR_SUCCESS) {
            Buf out; DumpKeyValues(sk, out);
            RegCloseKey(sk);
            swprintf(b, MAX_PATH, L"%s\\settings\\%s.txt", dest, id);
            WriteUtf8(b, out.p ? out.p : L"");
            free(out.p);
        }
        RegCloseKey(mk);

        // local storage (only when we don't have our own yet)
        swprintf(b, MAX_PATH, L"%s\\storage\\%s.values", dest, id);
        if (GetFileAttributesW(b) == INVALID_FILE_ATTRIBUTES) {
            WCHAR path[256]; swprintf(path, 256, L"SOFTWARE\\Windhawk\\Engine\\ModsWritable\\%s\\LocalStorage", id);
            HKEY ls;
            Buf out;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WOW64_64KEY, &ls) == ERROR_SUCCESS) {
                DumpKeyValues(ls, out);
                RegCloseKey(ls);
            }
            // Never phone home: -1 disables the styler stats timer.
            if (wcsstr(id, L"styler")) out.add(L"statsTimerLastTime\tb\tffffffffffffffff\n");
            if (out.p) WriteUtf8(b, out.p);
            free(out.p);
        }
    }
    RegCloseKey(mods);

    // libc++/libunwind that the compiled mods link against
    const WCHAR* rt[] = { L"libc++.whl", L"libunwind.whl" };
    for (auto f : rt) {
        swprintf(a, MAX_PATH, L"%s\\%s", kWindhawkMods, f);
        swprintf(b, MAX_PATH, L"%s\\mods\\%s", dest, f);
        CopyFileW(a, b, FALSE);
    }

    swprintf(b, MAX_PATH, L"%s\\mods.cfg", dest);
    WriteUtf8(b, cfg.p);
    free(cfg.p);

    // AppContainer processes (Start menu, search) need to read the folder.
    RunIcacls(dest, L"*S-1-15-2-1:(OI)(CI)(RX)");
    RunIcacls(dest, L"*S-1-15-2-2:(OI)(CI)(RX)");

    WCHAR m[256]; swprintf(m, 256, wh::Tr(L"%d mods ge\u00efmporteerd naar %s."), count, dest);
    Msg(m);
    return true;
}

// Windows waits several seconds before it starts Run-key programs; this per-user switch removes that wait.
static void NoStartupDelay() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        DWORD z = 0; RegSetValueExW(k, L"StartupDelayInMSec", 0, REG_DWORD, (BYTE*)&z, sizeof(z)); RegCloseKey(k);
    }
}

// Start-menu entry, so whlite can be found and opened (and closed) even while the Dock hides the taskbar.
static void EnsureStartMenuShortcut() {
    WCHAR dir[MAX_PATH], lnk[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, dir))) return;
    swprintf(lnk, MAX_PATH, L"%s\\whlite.lnk", dir);
    if (GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES) return;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW* sl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
        sl->SetPath(g_exe); sl->SetArguments(L"--settings"); sl->SetWorkingDirectory(g_root);
        sl->SetIconLocation(g_exe, 0); sl->SetDescription(L"whlite: Dock, Island en Launchpad");
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) { pf->Save(lnk, TRUE); pf->Release(); }
        sl->Release();
    }
}

static bool IsElevated() {
    HANDLE tok; TOKEN_ELEVATION e = {}; DWORD n = 0; bool r = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) { if (GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n)) r = e.TokenIsElevated != 0; CloseHandle(tok); }
    return r;
}

// Logon task "whlite" that runs with the highest rights without a UAC prompt each time; it also starts sooner than a Run-key entry.
static bool TaskExists() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Schedule\\TaskCache\\Tree\\whlite", 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k); return true;
}

static DWORD RunHidden(WCHAR* cmd, bool wait) {
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return (DWORD)-1;
    DWORD code = 0;
    if (wait) { WaitForSingleObject(pi.hProcess, 15000); GetExitCodeProcess(pi.hProcess, &code); }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}

static bool CreateTask() {
    WCHAR user[256], dom[256], tmp[MAX_PATH], xmlPath[MAX_PATH];
    if (!GetEnvironmentVariableW(L"USERNAME", user, 256)) return false;
    if (!GetEnvironmentVariableW(L"USERDOMAIN", dom, 256)) wcscpy(dom, L".");
    GetTempPathW(MAX_PATH, tmp); swprintf(xmlPath, MAX_PATH, L"%swhlite-task.xml", tmp);
    WCHAR xml[2400];
    swprintf(xml, 2400, L"\xFEFF<?xml version=\"1.0\" encoding=\"UTF-16\"?><Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
        L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>%s\\%s</UserId></LogonTrigger></Triggers>"
        L"<Principals><Principal id=\"A\"><UserId>%s\\%s</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
        L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        L"<AllowStartOnDemand>true</AllowStartOnDemand><ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority></Settings>"
        L"<Actions Context=\"A\"><Exec><Command>%s</Command></Exec></Actions></Task>", dom, user, dom, user, g_exe);
    HANDLE f = CreateFileW(xmlPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w; WriteFile(f, xml, (DWORD)(wcslen(xml) * sizeof(WCHAR)), &w, nullptr); CloseHandle(f);
    WCHAR cmd[MAX_PATH + 100]; swprintf(cmd, MAX_PATH + 100, L"schtasks.exe /create /tn whlite /xml \"%s\" /f", xmlPath);
    DWORD rc = RunHidden(cmd, true);
    DeleteFileW(xmlPath);
    return rc == 0;
}

// whlite.exe --autostart on|off: a logon task with the highest rights (one UAC prompt to set it up); falls back to the Run key.
static int SetAutostart(bool on) {
    if (on) NoStartupDelay();
    if (!IsElevated()) {
        SHELLEXECUTEINFOW sei = { sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS; sei.lpVerb = L"runas"; sei.lpFile = g_exe; sei.lpParameters = on ? L"--autostart on" : L"--autostart off"; sei.nShow = SW_HIDE;
        if (ShellExecuteExW(&sei)) { if (sei.hProcess) { WaitForSingleObject(sei.hProcess, 30000); CloseHandle(sei.hProcess); } return 0; }
        // UAC declined: plain Run key (no administrator rights)
    } else {
        WCHAR del[] = L"schtasks.exe /delete /tn whlite /f";
        if (!on) { if (TaskExists()) RunHidden(del, true); }
        else if (CreateTask()) {
            HKEY r; if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &r) == ERROR_SUCCESS) { RegDeleteValueW(r, kRunName); RegCloseKey(r); }
            return 0;
        }
    }
    HKEY run;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &run) != ERROR_SUCCESS) return 1;
    if (on) {
        WCHAR cmd[MAX_PATH + 4]; swprintf(cmd, MAX_PATH + 4, L"\"%s\"", g_exe);
        RegSetValueExW(run, kRunName, 0, REG_SZ, (BYTE*)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(WCHAR)));
    } else {
        RegDeleteValueW(run, kRunName);
    }
    RegCloseKey(run);
    return 0;
}

// ---------------------------------------------------------------------------
// Process helpers.
// ---------------------------------------------------------------------------
static DWORD g_session;

static bool ProcessNameOfPid(DWORD pid, WCHAR* out, DWORD chars) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    WCHAR full[MAX_PATH]; DWORD l = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(h, 0, full, &l);
    CloseHandle(h);
    if (!ok) return false;
    WCHAR* b = wcsrchr(full, L'\\');
    wcsncpy(out, b ? b + 1 : full, chars - 1); out[chars - 1] = 0;
    return true;
}

// Returns the base address of our runtime inside the process, or null.
static BYTE* FindRuntime(DWORD pid) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (s == INVALID_HANDLE_VALUE) return nullptr;
    MODULEENTRY32W me = { sizeof(me) };
    BYTE* r = nullptr;
    for (BOOL ok = Module32FirstW(s, &me); ok; ok = Module32NextW(s, &me)) {
        if (_wcsicmp(me.szExePath, g_dll) == 0) { r = me.modBaseAddr; break; }
    }
    CloseHandle(s);
    return r;
}

static bool Inject(DWORD pid) {
    HANDLE p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                           FALSE, pid);
    if (!p) return false;
    SIZE_T bytes = (wcslen(g_dll) + 1) * sizeof(WCHAR);
    void* remote = VirtualAllocEx(p, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = false;
    if (remote && WriteProcessMemory(p, remote, g_dll, bytes, nullptr)) {
        HANDLE t = CreateRemoteThread(p, nullptr, 0, (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"),
                                      remote, 0, nullptr);
        if (t) {
            WaitForSingleObject(t, 10000);
            DWORD code = 0; GetExitCodeThread(t, &code);
            ok = code != 0;
            CloseHandle(t);
        }
    }
    if (remote) VirtualFreeEx(p, remote, 0, MEM_RELEASE);
    CloseHandle(p);
    return ok;
}

static void RemoteUnload(DWORD pid) {
    BYTE* base = FindRuntime(pid);
    if (!base) return;
    HMODULE local = LoadLibraryExW(g_dll, nullptr, DONT_RESOLVE_DLL_REFERENCES);   // no DllMain
    if (!local) return;
    BYTE* proc = (BYTE*)GetProcAddress(local, "WhLite_Unload");
    if (proc) {
        HANDLE p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                               FALSE, pid);
        if (p) {
            HANDLE t = CreateRemoteThread(p, nullptr, 0, (LPTHREAD_START_ROUTINE)(base + (proc - (BYTE*)local)), nullptr, 0, nullptr);
            if (t) { WaitForSingleObject(t, 15000); CloseHandle(t); }
            CloseHandle(p);
        }
    }
    FreeLibrary(local);
}

// Names the runtime should be injected into (explicit names only, never "*").
static bool IsInjectTarget(const WCHAR* name) {
    for (int i = 0; i < g_cfgN; i++) {
        ModCfg& c = g_cfg[i];
        if (c.disabled || wcschr(c.include, L'*') || wcschr(c.include, L'\\')) continue;
        if (ListMatches(c.include, name) && _wcsicmp(name, L"whlite.exe") != 0) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Injection watcher.
// ---------------------------------------------------------------------------
struct Seen { DWORD pid; FILETIME created; };
static Seen g_seen[128];
static int g_seenN;
static DWORD g_injectTimes[16];   // tick counts, crash-loop guard
static int g_injectTimesN;
static bool g_paused;

static bool WasSeen(DWORD pid, const FILETIME& ct) {
    for (int i = 0; i < g_seenN; i++)
        if (g_seen[i].pid == pid && CompareFileTime(&g_seen[i].created, &ct) == 0) return true;
    return false;
}

static bool AnyInjectCfg() {   // is any mod enabled that needs the runtime in other processes? (our own tools and the border mod do not)
    for (int i = 0; i < g_cfgN; i++) {
        ModCfg& c = g_cfg[i];
        if (c.disabled || wcschr(c.include, L'*') || wcschr(c.include, L'\\') || c.include[0] == L'@' || !c.include[0]) continue;
        if (_wcsicmp(c.include, L"whlite.exe") != 0) return true;
    }
    return false;
}

static void ScanAndInject() {
    if (g_paused || !AnyInjectCfg()) return;   // no process snapshot every few seconds when there is nothing to inject
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
        if (!IsInjectTarget(pe.szExeFile)) continue;
        DWORD sess = 0;
        if (!ProcessIdToSessionId(pe.th32ProcessID, &sess) || sess != g_session) continue;

        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!h) continue;
        FILETIME ct, et, kt, ut;
        bool got = GetProcessTimes(h, &ct, &et, &kt, &ut);
        CloseHandle(h);
        if (!got || WasSeen(pe.th32ProcessID, ct)) continue;

        // Give a fresh process a moment to finish starting up.
        FILETIME now; GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER a, b; a.LowPart = ct.dwLowDateTime; a.HighPart = ct.dwHighDateTime;
        b.LowPart = now.dwLowDateTime; b.HighPart = now.dwHighDateTime;
        if (b.QuadPart - a.QuadPart < 15000000ull) continue;   // < 1.5 s old

        if (g_seenN < 128) { g_seen[g_seenN].pid = pe.th32ProcessID; g_seen[g_seenN].created = ct; g_seenN++; }
        else { g_seenN = 0; }

        if (FindRuntime(pe.th32ProcessID)) continue;

        // Crash-loop guard: shell restarting over and over after injection.
        DWORD tick = GetTickCount();
        if (_wcsicmp(pe.szExeFile, L"explorer.exe") == 0) {
            int recent = 0;
            for (int i = 0; i < g_injectTimesN; i++) if (tick - g_injectTimes[i] < 90000) recent++;
            if (recent >= 4) {
                g_paused = true;
                MessageBoxW(nullptr, L"explorer.exe restarted several times in a row after injection.\nInjection is paused; start whlite again to continue.",
                            L"whlite", MB_OK | MB_ICONWARNING | MB_SYSTEMMODAL);
                break;
            }
            if (g_injectTimesN < 16) g_injectTimes[g_injectTimesN++] = tick;
            else { memmove(g_injectTimes, g_injectTimes + 1, 15 * sizeof(DWORD)); g_injectTimes[15] = tick; }
        }
        Inject(pe.th32ProcessID);
    }
    CloseHandle(s);
}

static void UnloadEverywhere() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
        if (IsInjectTarget(pe.szExeFile)) RemoteUnload(pe.th32ProcessID);
    }
    CloseHandle(s);
}

// ---------------------------------------------------------------------------
// Invisible Borders (native replacement for the Windhawk mod).
// ---------------------------------------------------------------------------
static bool g_bordersOn;
static bool g_special;
static WCHAR g_exclude[256];

static bool IsValidWindow(HWND h) {
    DWORD st = (DWORD)GetWindowLongPtrW(h, GWL_STYLE);
    return (st & WS_THICKFRAME) == WS_THICKFRAME || (st & WS_CAPTION) == WS_CAPTION ||
           (g_special && (st & WS_OVERLAPPED) == WS_OVERLAPPED && (st & WS_POPUP) != WS_POPUP);
}

static void SetBorder(HWND h, DWORD color) {
    if (color == COLOR_NONE_VAL && !IsValidWindow(h)) return;
    if (color == COLOR_NONE_VAL && g_exclude[0]) {
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        WCHAR n[MAX_PATH];
        if (ProcessNameOfPid(pid, n, MAX_PATH) && ListMatches(g_exclude, n)) return;
    }
    DwmSetWindowAttribute(h, DWMWA_BORDER_COLOR, &color, sizeof(color));
}

static BOOL CALLBACK EnumApply(HWND h, LPARAM lp) {
    if (IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) SetBorder(h, (DWORD)lp);
    return TRUE;
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND h, LONG idObj, LONG, DWORD, DWORD) {
    if (h && idObj == OBJID_WINDOW && GetAncestor(h, GA_ROOT) == h) SetBorder(h, COLOR_NONE_VAL);
}

// ---------------------------------------------------------------------------
// Tool-mod host (Dynamic Island).
// ---------------------------------------------------------------------------
static int RunToolHost(const WCHAR* id, DWORD parentPid) {
    HMODULE rt = LoadLibraryW(g_dll);   // runtime's DllMain loads the mods matching whlite.exe
    if (!rt) return 1;
    WCHAR evName[160]; swprintf(evName, 160, L"Local\\whlite-stop-%s", id);
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, evName);
    HANDLE parent = parentPid ? OpenProcess(SYNCHRONIZE, FALSE, parentPid) : nullptr;
    HANDLE hs[2] = { ev, parent };
    WaitForMultipleObjects(parent ? 2 : 1, hs, FALSE, INFINITE);
    auto unload = (LPTHREAD_START_ROUTINE)GetProcAddress(rt, "WhLite_Unload");
    if (unload) unload(nullptr);   // island's Wh_ModUninit ends with ExitProcess
    return 0;
}


// The Dock hides the Windows taskbar. If it was stopped or killed, put the taskbar back the way the user had it.
static void RestoreTaskbar() {
    WCHAR f[MAX_PATH]; swprintf(f, MAX_PATH, L"%s\\taskbar.restore", g_root);
    char* d = nullptr; size_t n = 0;
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (ReadAll(f, &d, &n) && n && tray) {
        APPBARDATA abd = { sizeof(abd), tray };
        abd.lParam = atoi(d);
        SHAppBarMessage(ABM_SETSTATE, &abd);
    }
    free(d);
    DeleteFileW(f);
    if (tray) ShowWindow(tray, SW_SHOWNA);
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr));) ShowWindow(h, SW_SHOWNA);
}

// Tool mods: "@tool" = standalone exe in <root>\mods (whlite SDK), "whlite.exe" = legacy Windhawk tool mod hosted by us.
struct Tool { WCHAR id[96]; PROCESS_INFORMATION pi; };
static Tool g_tools[16];

static bool IsToolCfg(const ModCfg& c) { return _wcsicmp(c.include, L"@tool") == 0 || _wcsicmp(c.include, L"whlite.exe") == 0; }

static Tool* FindTool(const WCHAR* id, bool create) {
    for (auto& t : g_tools) if (wcscmp(t.id, id) == 0) return &t;
    if (!create) return nullptr;
    for (auto& t : g_tools) if (!t.id[0]) { wcsncpy(t.id, id, 95); return &t; }
    return nullptr;
}

static bool ToolRunning(const WCHAR* id) {
    Tool* t = FindTool(id, false);
    return t && t->pi.hProcess && WaitForSingleObject(t->pi.hProcess, 0) == WAIT_TIMEOUT;
}

static void EnsureTools() {
    for (int i = 0; i < g_cfgN; i++) {
        ModCfg& c = g_cfg[i];
        if (!IsToolCfg(c) || c.disabled) continue;
        Tool* t = FindTool(c.id, true);
        if (!t) continue;
        if (t->pi.hProcess && WaitForSingleObject(t->pi.hProcess, 0) == WAIT_TIMEOUT) continue;
        if (t->pi.hProcess) { CloseHandle(t->pi.hProcess); CloseHandle(t->pi.hThread); t->pi = {}; }
        WCHAR cmd[MAX_PATH * 2 + 160];
        if (_wcsicmp(c.include, L"@tool") == 0) {
            // every tool is called whlite.exe (in mods\<id>\): Task Manager then shows whlite and its tools as one expandable group
            WCHAR np[MAX_PATH]; swprintf(np, MAX_PATH, L"%s\\mods\\%s\\whlite.exe", g_root, c.id);
            if (GetFileAttributesW(np) != INVALID_FILE_ATTRIBUTES) swprintf(cmd, MAX_PATH * 2 + 160, L"\"%s\" -parent %lu", np, GetCurrentProcessId());
            else swprintf(cmd, MAX_PATH * 2 + 160, L"\"%s\\mods\\%s\" -parent %lu", g_root, c.dll, GetCurrentProcessId());
        }
        else swprintf(cmd, MAX_PATH * 2 + 160, L"\"%s\" -tool-mod \"%s\" -parent %lu", g_exe, c.id, GetCurrentProcessId());
        STARTUPINFOW si = { sizeof(si) };
        CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, g_root, &si, &t->pi);
    }
}

static void StopTool(Tool* t) {
    if (!t->pi.hProcess) return;
    WCHAR evName[160]; swprintf(evName, 160, L"Local\\whlite-stop-%s", t->id);
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, evName);
    if (ev) { SetEvent(ev); CloseHandle(ev); }
    if (WaitForSingleObject(t->pi.hProcess, 4000) == WAIT_TIMEOUT) TerminateProcess(t->pi.hProcess, 0);
    if (wcscmp(t->id, L"mac-dock") == 0) RestoreTaskbar();
}

// After "apply": stop tools that were disabled; legacy tools restart (they cannot reload settings live).
static void ApplyTools() {
    for (auto& t : g_tools) {
        if (!t.id[0] || !t.pi.hProcess) continue;
        ModCfg* c = FindCfg(t.id);
        if (!c || c->disabled || _wcsicmp(c->include, L"whlite.exe") == 0) StopTool(&t);
    }
}

static void StopAllTools() { for (auto& t : g_tools) if (t.id[0]) StopTool(&t); }

// ---------------------------------------------------------------------------
// Single-exe payload: [count u32] { pathLen u32, path utf8, dataLen u64, data }...
// followed by trailer { payloadOffset u64, "WHLPAYLD" }. Written by scripts/pack.py.
// ---------------------------------------------------------------------------
static void MkDirs(const WCHAR* path) {
    WCHAR tmp[MAX_PATH];
    wcsncpy(tmp, path, MAX_PATH - 1); tmp[MAX_PATH - 1] = 0;
    for (WCHAR* q = tmp + 3; *q; q++) if (*q == L'\\') { *q = 0; CreateDirectoryW(tmp, nullptr); *q = L'\\'; }
    CreateDirectoryW(tmp, nullptr);
}

static bool SameContent(const WCHAR* path, const BYTE* data, size_t len) {
    char* cur; size_t cl;
    if (!ReadAll(path, &cur, &cl)) return false;
    bool same = cl == len && memcmp(cur, data, len) == 0;
    free(cur);
    return same;
}

// Returns true when this exe carries a payload (and extracts it into dest).
static bool ExtractPayload(const WCHAR* dest) {
    char* all; size_t len;
    if (!ReadAll(g_exe, &all, &len) || len < 16 || memcmp(all + len - 8, "WHLPAYLD", 8) != 0) { return false; }
    unsigned long long off = *(unsigned long long*)(all + len - 16);
    if (off >= len) { free(all); return false; }
    const BYTE* p = (const BYTE*)all + off;
    const BYTE* end = (const BYTE*)all + len - 16;
    unsigned count = *(unsigned*)p; p += 4;
    WCHAR marker[MAX_PATH]; swprintf(marker, MAX_PATH, L"%s\\.acl-done", dest);
    bool firstRun = GetFileAttributesW(marker) == INVALID_FILE_ATTRIBUTES;
    MkDirs(dest);
    for (unsigned i = 0; i < count && p + 4 <= end; i++) {
        unsigned pl = *(unsigned*)p; p += 4;
        char rel8[300]; if (pl >= sizeof(rel8)) break;
        memcpy(rel8, p, pl); rel8[pl] = 0; p += pl;
        unsigned long long dl = *(unsigned long long*)p; p += 8;
        const BYTE* data = p; p += dl;
        WCHAR rel[300]; MultiByteToWideChar(CP_UTF8, 0, rel8, -1, rel, 300);
        WCHAR full[MAX_PATH]; swprintf(full, MAX_PATH, L"%s\\%s", dest, rel);
        bool userData = _wcsnicmp(rel, L"settings\\", 9) == 0 || _wcsnicmp(rel, L"storage\\", 8) == 0 || _wcsicmp(rel, L"mods.cfg") == 0;
        bool exists = GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES;
        if (exists && (userData || SameContent(full, data, (size_t)dl))) continue;
        WCHAR dir[MAX_PATH]; wcscpy(dir, full); *wcsrchr(dir, L'\\') = 0; MkDirs(dir);
        HANDLE h = CreateFileW(full, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;    // locked by a running shell: updated after the next restart
        DWORD w; WriteFile(h, data, (DWORD)dl, &w, nullptr); CloseHandle(h);
    }
    free(all);
    const WCHAR* sub[] = { L"\\logs", L"\\storage", L"\\settings", L"\\mods", L"\\symbols" };
    for (auto sd : sub) { WCHAR d2[MAX_PATH]; swprintf(d2, MAX_PATH, L"%s%s", dest, sd); CreateDirectoryW(d2, nullptr); }
    if (firstRun) {
        // AppContainer processes (Start menu, search) must be able to read the folder.
        RunIcacls(dest, L"*S-1-15-2-1:(OI)(CI)(RX)");
        RunIcacls(dest, L"*S-1-15-2-2:(OI)(CI)(RX)");
        WriteUtf8(marker, L"1");
    }
    return true;
}

static bool AutostartOn() {
    HKEY run; bool on = TaskExists();
    if (on) return true;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &run) == ERROR_SUCCESS) {
        on = RegQueryValueExW(run, kRunName, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        RegCloseKey(run);
    }
    return on;
}

// ---------------------------------------------------------------------------
// Settings UI: tiny loopback HTTP server. Serves <root>\ui\* and reads/writes the
// settings files; all logic lives in ui\index.html.
// ---------------------------------------------------------------------------
enum { WM_TRAY = WM_APP + 1, WM_ACT, ID_TIMER = 1, ID_SETTINGS = 99, ID_RESTART = 100, ID_DEBUG, ID_FOLDER, ID_AUTOSTART, ID_EXIT };
enum { ACT_APPLY = 1, ACT_RESTART_SHELL, ACT_AUTOSTART_ON, ACT_AUTOSTART_OFF, ACT_QUIT, ACT_LANGUAGE };

static SOCKET g_srv = INVALID_SOCKET;
static char g_tok[40];
static int g_port;
static HWND g_hwnd;

static int SetAutostart(bool on);

static void SendAll(SOCKET c, const char* d, size_t n) {
    while (n) { int k = send(c, d, (int)(n > 65536 ? 65536 : n), 0); if (k <= 0) return; d += k; n -= k; }
}

static void Reply(SOCKET c, int code, const char* ctype, const char* body, size_t len) {
    char h[256];
    int n = snprintf(h, sizeof(h), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : code == 404 ? "Not Found" : "Error", ctype, len);
    SendAll(c, h, n);
    if (len) SendAll(c, body, len);
}
static void ReplyText(SOCKET c, int code, const char* t) { Reply(c, code, "text/plain; charset=utf-8", t, strlen(t)); }

static const char* Hdr(const char* req, const char* name) {
    size_t nl = strlen(name);
    for (const char* p = strstr(req, "\r\n"); p && p[2]; p = strstr(p + 2, "\r\n")) {
        if (_strnicmp(p + 2, name, nl) == 0 && p[2 + nl] == ':') { const char* v = p + 3 + nl; while (*v == ' ') v++; return v; }
    }
    return nullptr;
}

static void UrlDecode(const char* in, size_t n, char* out, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < cap; i++) {
        if (in[i] == '%' && i + 2 < n + 0 && isxdigit((unsigned char)in[i + 1]) && isxdigit((unsigned char)in[i + 2])) { char h[3] = { in[i + 1], in[i + 2], 0 }; out[o++] = (char)strtol(h, nullptr, 16); i += 2; }
        else if (in[i] == '+') out[o++] = ' ';
        else out[o++] = in[i];
    }
    out[o] = 0;
}

static bool QueryParam(const char* q, const char* key, char* out, size_t cap) {
    out[0] = 0;
    size_t kl = strlen(key);
    while (q && *q) {
        const char* amp = strchr(q, '&');
        size_t seg = amp ? (size_t)(amp - q) : strlen(q);
        if (seg > kl && strncmp(q, key, kl) == 0 && q[kl] == '=') { UrlDecode(q + kl + 1, seg - kl - 1, out, cap); return true; }
        q = amp ? amp + 1 : nullptr;
    }
    return false;
}

// "mods.cfg" or "settings/<name>" only.
static bool SafeFile(const char* name, WCHAR* path) {
    if (strcmp(name, "mods.cfg") == 0) { swprintf(path, MAX_PATH, L"%s\\mods.cfg", g_root); return true; }
    if (strncmp(name, "settings/", 9) != 0) return false;
    const char* f = name + 9;
    size_t l = strlen(f);
    if (!l || l > 100 || strstr(f, "..")) return false;
    for (size_t i = 0; i < l; i++) if (!(isalnum((unsigned char)f[i]) || f[i] == '.' || f[i] == '-' || f[i] == '_')) return false;
    swprintf(path, MAX_PATH, L"%s\\settings\\%S", g_root, f);
    return true;
}


// ---------------------------------------------------------------------------
// Wallpaper Engine items for the settings page: only what the user downloaded (Steam workshop, app 431960).
// ---------------------------------------------------------------------------
static std::string JsonField(const std::string& j, const char* key) {   // first "key": "text" or "key": number, unescaped to UTF-8
    std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k); if (p == std::string::npos) return "";
    p = j.find(':', p + k.size()); if (p == std::string::npos) return "";
    p++; while (p < j.size() && (unsigned char)j[p] <= ' ') p++;
    std::string o;
    if (p < j.size() && j[p] == '"') {
        for (p++; p < j.size() && j[p] != '"'; p++) {
            if (j[p] != '\\' || p + 1 >= j.size()) { o += j[p]; continue; }
            char c = j[++p];
            if (c == 'u' && p + 4 < j.size()) {
                unsigned v = (unsigned)strtoul(j.substr(p + 1, 4).c_str(), nullptr, 16); p += 4;
                if (v < 0x80) o += (char)v; else if (v < 0x800) { o += (char)(0xC0 | v >> 6); o += (char)(0x80 | (v & 63)); }
                else { o += (char)(0xE0 | v >> 12); o += (char)(0x80 | ((v >> 6) & 63)); o += (char)(0x80 | (v & 63)); }
            } else o += c == 'n' || c == 't' ? ' ' : c;
        }
    }
    return o;
}

// like JsonField, but only for a key of the outermost object (project.json repeats "type" and "title" inside its properties)
static std::string JsonTop(const std::string& j, const char* key) {
    int depth = 0; size_t kl = strlen(key);
    for (size_t i = 0; i < j.size(); i++) {
        char c = j[i];
        if (c == '{' || c == '[') depth++; else if (c == '}' || c == ']') depth--;
        else if (c == '"') {
            size_t s = i + 1, e = s; while (e < j.size() && j[e] != '"') e += j[e] == '\\' ? 2 : 1;
            if (depth == 1 && e - s == kl && !j.compare(s, kl, key)) { size_t k = e + 1; while (k < j.size() && (unsigned char)j[k] <= ' ') k++; if (k < j.size() && j[k] == ':') return JsonField(j.substr(i), key); }
            i = e;
        }
    }
    return "";
}

static std::wstring SteamReg(HKEY root, const WCHAR* sub, const WCHAR* val) {
    WCHAR b[MAX_PATH]; DWORD n = sizeof(b);
    if (RegGetValueW(root, sub, val, RRF_RT_REG_SZ | 0x00010000 /* RRF_SUBKEY_WOW6464KEY */, nullptr, b, &n) != ERROR_SUCCESS) return L"";
    for (WCHAR* q = b; *q; q++) if (*q == L'/') *q = L'\\';
    return b;
}

static std::vector<std::wstring> SteamLibraries() {
    std::vector<std::wstring> roots, all;
    std::wstring s = SteamReg(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"); if (!s.empty()) roots.push_back(s);
    s = SteamReg(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath"); if (!s.empty()) roots.push_back(s);
    roots.push_back(L"C:\\Program Files (x86)\\Steam");
    all = roots;
    for (auto& r : roots) {
        std::wstring f = r + L"\\steamapps\\libraryfolders.vdf"; char* d; size_t n;
        if (!ReadAll(f.c_str(), &d, &n)) continue;
        std::string v(d, n); free(d);
        for (size_t p = 0; (p = v.find("\"path\"", p)) != std::string::npos;) {
            size_t a = v.find('"', p + 6), b = a == std::string::npos ? a : v.find('"', a + 1); if (b == std::string::npos) break;
            std::string val; for (size_t i = a + 1; i < b; i++) { if (v[i] == '\\' && i + 1 < b) i++; val += v[i]; }
            int w = MultiByteToWideChar(CP_UTF8, 0, val.c_str(), -1, nullptr, 0); std::wstring ws(w > 0 ? w - 1 : 0, L'\0'); if (w > 1) MultiByteToWideChar(CP_UTF8, 0, val.c_str(), -1, &ws[0], w);
            if (!ws.empty()) all.push_back(ws);
            p = b;
        }
    }
    return all;
}

struct WeItem { std::wstring dir; std::string id, title, type; };
static std::vector<WeItem> WorkshopItems() {
    std::vector<WeItem> out; std::vector<std::wstring> seen;
    for (auto& lib : SteamLibraries()) {
        std::wstring base = lib + L"\\steamapps\\workshop\\content\\431960";
        bool dup = false; for (auto& s : seen) if (_wcsicmp(s.c_str(), base.c_str()) == 0) dup = true; if (dup) continue; seen.push_back(base);
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((base + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            bool digits = true; for (WCHAR* q = fd.cFileName; *q; q++) if (*q < L'0' || *q > L'9') digits = false; if (!digits) continue;
            WeItem it; it.dir = base + L"\\" + fd.cFileName; char* d; size_t n; std::wstring pj = it.dir + L"\\project.json";
            if (!ReadAll(pj.c_str(), &d, &n)) continue;
            std::string j(d, n); free(d);
            if (n >= 3 && (unsigned char)j[0] == 0xEF) j.erase(0, 3);
            it.title = JsonTop(j, "title"); it.type = JsonTop(j, "type"); for (auto& c : it.type) c = (char)tolower((unsigned char)c);
            char idb[40]; snprintf(idb, sizeof(idb), "%S", fd.cFileName); it.id = idb; if (it.title.empty()) it.title = it.id;
            out.push_back(std::move(it));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return out;
}

static std::wstring WePreview(const WeItem& it) {
    char* d; size_t n; std::wstring pj = it.dir + L"\\project.json";
    if (ReadAll(pj.c_str(), &d, &n)) {
        std::string j(d, n); free(d); std::string pv = JsonTop(j, "preview");
        if (!pv.empty() && pv.find("..") == std::string::npos) {
            int w = MultiByteToWideChar(CP_UTF8, 0, pv.c_str(), -1, nullptr, 0); std::wstring ws(w > 0 ? w - 1 : 0, L'\0'); if (w > 1) MultiByteToWideChar(CP_UTF8, 0, pv.c_str(), -1, &ws[0], w);
            for (auto& c : ws) if (c == L'/') c = L'\\';
            std::wstring f = it.dir + L"\\" + ws; if (GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES) return f;
        }
    }
    for (const WCHAR* nm : { L"preview.jpg", L"preview.png", L"preview.gif" }) { std::wstring f = it.dir + L"\\" + nm; if (GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES) return f; }
    return L"";
}

static void HandleConn(SOCKET c) {
    size_t cap = 1 << 16, len = 0;
    char* b = (char*)malloc(cap + 1);
    int hdrEnd = -1;
    while (hdrEnd < 0 && len < cap) {
        int n = recv(c, b + len, (int)(cap - len), 0);
        if (n <= 0) break;
        len += n; b[len] = 0;
        char* e = strstr(b, "\r\n\r\n");
        if (e) hdrEnd = (int)(e - b) + 4;
    }
    if (hdrEnd < 0) { free(b); return; }

    char method[8] = {}, target[1024] = {};
    if (sscanf(b, "%7s %1023s", method, target) != 2) { free(b); return; }

    size_t cl = 0;
    if (const char* v = Hdr(b, "Content-Length")) cl = (size_t)strtoull(v, nullptr, 10);
    if (cl > (2u << 20)) { ReplyText(c, 413, "too large"); free(b); return; }
    if (hdrEnd + cl > cap) { cap = hdrEnd + cl; b = (char*)realloc(b, cap + 1); }
    while (len < hdrEnd + cl) {
        int n = recv(c, b + len, (int)(hdrEnd + cl - len), 0);
        if (n <= 0) break;
        len += n;
    }
    b[len] = 0;
    if (len < hdrEnd + cl) { free(b); return; }   // cut off half way: never save half a file
    static SRWLOCK one = SRWLOCK_INIT;   // requests are read side by side and answered one at a time
    struct Turn { Turn() { AcquireSRWLockExclusive(&one); } ~Turn() { ReleaseSRWLockExclusive(&one); } } turn;
    char* body = b + hdrEnd;
    size_t bodyLen = len > (size_t)hdrEnd ? len - hdrEnd : 0;

    // Host must be exactly our loopback address (blocks DNS rebinding); token required everywhere.
    char want[48]; snprintf(want, sizeof(want), "127.0.0.1:%d", g_port);
    const char* host = Hdr(b, "Host");
    bool okHost = host && strncmp(host, want, strlen(want)) == 0 && (host[strlen(want)] == '\r' || host[strlen(want)] == 0);
    char* q = strchr(target, '?'); const char* query = q ? q + 1 : ""; if (q) *q = 0;
    char k[64] = {};
    QueryParam(query, "k", k, sizeof(k));
    if (!k[0]) if (const char* t = Hdr(b, "X-Token")) { size_t i = 0; while (t[i] && t[i] != '\r' && i < 63) { k[i] = t[i]; i++; } k[i] = 0; }
    bool authed = okHost && strcmp(k, g_tok) == 0;
    if (authed && strcmp(method, "GET") != 0) {
        const char* origin = Hdr(b, "Origin");
        char wantOrigin[64]; snprintf(wantOrigin, sizeof(wantOrigin), "http://127.0.0.1:%d", g_port);
        if (origin && strncmp(origin, wantOrigin, strlen(wantOrigin)) != 0) authed = false;
    }
    if (!authed) { ReplyText(c, 403, "forbidden"); free(b); return; }

    char name[200];
    if (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0 || strcmp(target, "/schema.json") == 0 || strcmp(target, "/lang.tsv") == 0) {
        WCHAR p[MAX_PATH];
        swprintf(p, MAX_PATH, L"%s\\ui\\%s", g_root, strcmp(target, "/schema.json") == 0 ? L"schema.json" : strcmp(target, "/lang.tsv") == 0 ? L"lang.tsv" : L"index.html");
        char* d; size_t dl;
        if (ReadAll(p, &d, &dl)) { Reply(c, 200, strcmp(target, "/schema.json") == 0 ? "application/json; charset=utf-8" : "text/html; charset=utf-8", d, dl); free(d); }
        else ReplyText(c, 404, "missing ui files");
    } else if (strcmp(target, "/logo.png") == 0) {
        WCHAR p[MAX_PATH];
        swprintf(p, MAX_PATH, L"%s\\ui\\logo.png", g_root);
        char* d; size_t dl;
        if (ReadAll(p, &d, &dl)) { Reply(c, 200, "image/png", d, dl); free(d); }
        else ReplyText(c, 404, "missing logo");
    } else if (strcmp(target, "/api/file") == 0 && QueryParam(query, "name", name, sizeof(name))) {
        WCHAR p[MAX_PATH];
        if (!SafeFile(name, p)) ReplyText(c, 403, "bad name");
        else if (strcmp(method, "PUT") == 0) {
            HANDLE h = INVALID_HANDLE_VALUE;
            for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; i++) { if (i) Sleep(10); h = CreateFileW(p, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); }   // a tool may just be reading it
            DWORD w = 0;
            bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, body, (DWORD)bodyLen, &w, nullptr);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            ReplyText(c, ok ? 200 : 500, ok ? "ok" : "write failed");
        } else {
            char* d; size_t dl;
            if (ReadAll(p, &d, &dl)) { Reply(c, 200, "text/plain; charset=utf-8", d, dl); free(d); }
            else ReplyText(c, 200, "");
        }
    } else if (strcmp(target, "/api/wallpapers") == 0) {   // id, title, type and the project file of every downloaded Wallpaper Engine item (tab separated)
        std::string o;
        for (auto& it : WorkshopItems()) {
            char pj[MAX_PATH * 3]; snprintf(pj, sizeof(pj), "%S\\project.json", it.dir.c_str());
            o += it.id + "\t" + it.title + "\t" + it.type + "\t" + pj + "\n";
        }
        Reply(c, 200, "text/plain; charset=utf-8", o.data(), o.size());
    } else if (strcmp(target, "/api/wpthumb") == 0 && QueryParam(query, "id", name, sizeof(name))) {
        bool found = false;
        for (auto& it : WorkshopItems()) if (it.id == name) {
            std::wstring pv = WePreview(it); char* d; size_t n;
            if (!pv.empty() && ReadAll(pv.c_str(), &d, &n)) {
                size_t dot = pv.find_last_of(L'.'); std::wstring e = dot == std::wstring::npos ? L"" : pv.substr(dot);
                Reply(c, 200, _wcsicmp(e.c_str(), L".png") == 0 ? "image/png" : _wcsicmp(e.c_str(), L".gif") == 0 ? "image/gif" : "image/jpeg", d, n); free(d); found = true;
            }
            break;
        }
        if (!found) ReplyText(c, 404, "no preview");
    } else if (strcmp(target, "/api/status") == 0) {
        char st[1024]; int n = snprintf(st, sizeof(st), "autostart=%d\n", AutostartOn() ? 1 : 0);
        for (int i = 0; i < g_cfgN && n < 900; i++)
            if (IsToolCfg(g_cfg[i])) n += snprintf(st + n, sizeof(st) - n, "tool.%S=%d\n", g_cfg[i].id, ToolRunning(g_cfg[i].id) ? 1 : 0);
        ReplyText(c, 200, st);
    } else if (strcmp(target, "/api/action") == 0 && strcmp(method, "POST") == 0 && QueryParam(query, "name", name, sizeof(name))) {
        int act = strcmp(name, "apply") == 0 ? ACT_APPLY : strcmp(name, "restart-shell") == 0 ? ACT_RESTART_SHELL :
                  strcmp(name, "autostart-on") == 0 ? ACT_AUTOSTART_ON : strcmp(name, "autostart-off") == 0 ? ACT_AUTOSTART_OFF :
                  strcmp(name, "quit") == 0 ? ACT_QUIT : strcmp(name, "language") == 0 ? ACT_LANGUAGE : 0;
        if (act) { PostMessageW(g_hwnd, WM_ACT, act, 0); ReplyText(c, 200, "ok"); } else ReplyText(c, 404, "unknown action");
    } else ReplyText(c, 404, "not found");
    free(b);
}

static DWORD WINAPI ServerThread(LPVOID) {
    for (;;) {
        SOCKET c = accept(g_srv, nullptr, nullptr);
        if (c == INVALID_SOCKET) break;
        DWORD to = 5000; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to)); setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
        // each on its own thread: a browser opens spare connections that stay silent, and one of those used to hold up Apply for 5 s
        HANDLE t = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD { HandleConn((SOCKET)p); closesocket((SOCKET)p); return 0; }, (LPVOID)c, 0, nullptr);
        if (t) CloseHandle(t); else closesocket(c);
    }
    return 0;
}

static bool StartServer() {
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd)) return false;
    // Reuse the previous port and token when possible, so a settings page that is still open keeps working after whlite restarts.
    int wantPort = 0;
    {
        WCHAR f[MAX_PATH]; swprintf(f, MAX_PATH, L"%s\\ui.url", g_root);
        char* d = nullptr; size_t n = 0;
        if (ReadAll(f, &d, &n) && n > 0) {
            std::string u(d, n);
            size_t pp = u.find("127.0.0.1:"), kp = u.find("?k=");
            if (pp != std::string::npos && kp != std::string::npos && u.size() - (kp + 3) >= 32) {
                wantPort = atoi(u.c_str() + pp + 10);
                memcpy(g_tok, u.c_str() + kp + 3, 32); g_tok[32] = 0;
            }
        }
        free(d);
    }
    if (!g_tok[0]) {
        unsigned char r[16]; BCryptGenRandom(nullptr, r, sizeof(r), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        for (int i = 0; i < 16; i++) snprintf(g_tok + 2 * i, 3, "%02x", r[i]);
    }
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    g_srv = INVALID_SOCKET;
    for (int attempt = 0; attempt < 2; attempt++) {
        g_srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        a.sin_port = htons((unsigned short)(attempt == 0 ? wantPort : 0));
        if (attempt == 0 && !wantPort) { closesocket(g_srv); continue; }
        if (!bind(g_srv, (sockaddr*)&a, sizeof(a)) && !listen(g_srv, 8)) break;
        closesocket(g_srv); g_srv = INVALID_SOCKET;
    }
    if (g_srv == INVALID_SOCKET) return false;
    int al = sizeof(a); getsockname(g_srv, (sockaddr*)&a, &al); g_port = ntohs(a.sin_port);
    HANDLE t = CreateThread(nullptr, 0, ServerThread, nullptr, 0, nullptr); if (t) CloseHandle(t);
    // so "whlite.exe --settings" can find a running instance
    WCHAR u[300], f[MAX_PATH]; swprintf(u, 300, L"http://127.0.0.1:%d/?k=%S", g_port, g_tok);
    swprintf(f, MAX_PATH, L"%s\\ui.url", g_root); WriteUtf8(f, u);
    return true;
}

// The settings page runs in a browser "app" window; give that window our own icon instead of the browser's.
static HANDLE g_iconThread;
static DWORD WINAPI IconThread(LPVOID) {
    HICON big = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    HICON small_ = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);
    for (int i = 0; i < 60 && big; i++) {
        Sleep(250);
        HWND w = nullptr;
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            WCHAR t[64] = {}; GetWindowTextW(h, t, 64);
            if (IsWindowVisible(h) && !wcsncmp(t, L"whlite instellingen", 19)) { *(HWND*)lp = h; return FALSE; }
            return TRUE;
        }, (LPARAM)&w);
        if (w) {
            // a window left minimised or off-screen by an earlier session would look like "it will not open"
            if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
            RECT r; GetWindowRect(w, &r);
            HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
            if (!mon) SetWindowPos(w, HWND_TOP, 120, 80, 1100, 760, SWP_NOACTIVATE);
            SetForegroundWindow(w);
            SendMessageW(w, WM_SETICON, ICON_BIG, (LPARAM)big);
            SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)small_);
            Sleep(1500);   // the page may reset it while loading: once more
            SendMessageW(w, WM_SETICON, ICON_BIG, (LPARAM)big);
            SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)small_);
            return 0;
        }
    }
    return 0;
}

// An elevated whlite starts the browser with the Explorer token, so the settings page does not run as administrator.
static bool RunUnelevated(const WCHAR* exe, const WCHAR* args) {
    if (!IsElevated()) return false;
    HWND sh = GetShellWindow(); DWORD pid = 0;
    if (!sh || !GetWindowThreadProcessId(sh, &pid)) return false;
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return false;
    HANDLE tok = nullptr, tok2 = nullptr; bool ok = false;
    if (OpenProcessToken(hp, TOKEN_DUPLICATE, &tok) && DuplicateTokenEx(tok, TOKEN_ALL_ACCESS, nullptr, SecurityImpersonation, TokenPrimary, &tok2)) {
        WCHAR cmd[700]; swprintf(cmd, 700, L"\"%s\" %s", exe, args);
        STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
        ok = CreateProcessWithTokenW(tok2, 0, exe, cmd, 0, nullptr, nullptr, &si, &pi) != 0;
        if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    }
    if (tok2) CloseHandle(tok2);
    if (tok) CloseHandle(tok);
    CloseHandle(hp);
    return ok;
}

static void OpenUrl(const WCHAR* url) {
    const WCHAR* edge[] = { L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe" };
    for (auto e : edge) {
        if (GetFileAttributesW(e) == INVALID_FILE_ATTRIBUTES) continue;
        // An own profile: the page then never joins the user's normal Edge (whose background mode and startup boost would keep it running after the window is closed).
        WCHAR args[1600]; swprintf(args, 1600, L"--app=%s --user-data-dir=\"%s\\ui-profile\" --no-first-run --no-default-browser-check --disable-background-mode --disable-extensions --disable-sync --disable-component-update --disable-gpu --renderer-process-limit=1 --disable-features=SpareRendererForSitePerProcess,OptimizationHints,Translate,MediaRouter,msEdgeSidebarV2,msHubApps", url, g_root);
        if (!RunUnelevated(e, args)) ShellExecuteW(nullptr, L"open", e, args, nullptr, SW_SHOWNORMAL);
        g_iconThread = CreateThread(nullptr, 0, IconThread, nullptr, 0, nullptr);
        return;
    }
    ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

static void OpenSettings() {
    WCHAR u[300]; swprintf(u, 300, L"http://127.0.0.1:%d/?k=%S", g_port, g_tok);
    OpenUrl(u);
}

// ---------------------------------------------------------------------------
// Tray app.
// ---------------------------------------------------------------------------
static NOTIFYICONDATAW g_nid;
static HWINEVENTHOOK g_hooks[2];
static bool g_openSettings;
static WCHAR g_page[40];   // the part whose settings are asked for, e.g. mac-dock

static void ConfigureBorders() {
    ModCfg* b = FindCfg(L"invisible-borders");
    bool want = b && !b->disabled;
    if (b) {
        g_special = ReadIntSetting(L"invisible-borders", L"SpecialWindows", 0) != 0;
        wcsncpy(g_exclude, b->exclude, 255);
    }
    if (want && !g_bordersOn) {
        g_hooks[0] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
        g_hooks[1] = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    }
    if (!want && g_bordersOn) {
        for (auto& hk : g_hooks) if (hk) { UnhookWinEvent(hk); hk = nullptr; }
        EnumWindows(EnumApply, (LPARAM)COLOR_DEFAULT_VAL);
    }
    g_bordersOn = want;
    if (want) EnumWindows(EnumApply, (LPARAM)COLOR_NONE_VAL);
}

static bool DebugFlag(bool toggle) {
    WCHAR p[MAX_PATH]; swprintf(p, MAX_PATH, L"%s\\debug.flag", g_root);
    bool on = GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
    if (toggle) {
        if (on) DeleteFileW(p);
        else { HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
        on = !on;
    }
    return on;
}

static void RestartExplorer() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = { sizeof(pe) };
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
        DWORD sess = 0;
        if ((_wcsicmp(pe.szExeFile, L"explorer.exe") == 0 || _wcsicmp(pe.szExeFile, L"StartMenuExperienceHost.exe") == 0 ||
             _wcsicmp(pe.szExeFile, L"SearchHost.exe") == 0) &&
            ProcessIdToSessionId(pe.th32ProcessID, &sess) && sess == g_session) {
            HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
            if (h) { TerminateProcess(h, 0); CloseHandle(h); }
        }
    }
    CloseHandle(s);
}

// Tray tooltip with what whlite really uses in total (Task Manager shows the tools as separate rows).
struct MemEx2 { DWORD cb, PageFaultCount; SIZE_T Peak, WS, QPP, QNP, QPPP, QNPP, Pagefile, PeakPagefile, PrivateUsage, PrivateWorkingSetSize; ULONG64 SharedCommitUsage; };
static double PrivMb(HANDLE p) {
    static auto f = (BOOL(WINAPI*)(HANDLE, void*, DWORD))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo");
    MemEx2 m = {}; m.cb = sizeof(m);
    return f && p && f(p, &m, sizeof(m)) ? m.PrivateWorkingSetSize / 1048576.0 : 0.0;
}
static void UpdateTrayTip() {
    double tot = PrivMb(GetCurrentProcess()); WCHAR parts[200] = L""; int len = 0;
    for (auto& t : g_tools) if (t.id[0] && t.pi.hProcess) {
        double v = PrivMb(t.pi.hProcess); tot += v;
        len += swprintf(parts + len, 200 - len, L"%ls%ls %.1f", len ? L", " : L"", t.id[0] ? (wcsncmp(t.id, L"mac-", 4) == 0 ? t.id + 4 : t.id) : L"", v);
    }
    WCHAR tip[128]; swprintf(tip, 128, L"whlite - %.1f MB RAM (%ls)", tot, parts);
    if (wcscmp(tip, g_nid.szTip) != 0) { wcsncpy(g_nid.szTip, tip, 127); g_nid.szTip[127] = 0; g_nid.uFlags = NIF_TIP; Shell_NotifyIconW(NIM_MODIFY, &g_nid); g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; }
}

static LRESULT CALLBACK TrayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_TIMER: {
            static int n = 0; n++;
            ScanAndInject();
            EnsureTools();
            if (g_bordersOn && n % 2 == 0) EnumWindows(EnumApply, (LPARAM)COLOR_NONE_VAL);   // new windows are caught by the WinEvent hooks; this is only the safety net
            if (n % 5 == 0) UpdateTrayTip();
            if (n % 5 == 0) { auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize"); if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }
            return 0;
        }
        case WM_ACT:
            switch (w) {
                case ACT_APPLY:
                    LoadCfg();
                    ConfigureBorders();
                    ApplyTools();
                    EnsureTools();      // at once, not at the next timer tick
                    break;
                case ACT_LANGUAGE: wh::Lang() = wh::Words(); StopAllTools(); EnsureTools(); break;   // the parts read their texts when they start
                case ACT_RESTART_SHELL: RestartExplorer(); break;
                case ACT_AUTOSTART_ON: SetAutostart(true); break;
                case ACT_AUTOSTART_OFF: SetAutostart(false); break;
                case ACT_QUIT: DestroyWindow(h); break;
            }
            return 0;
        case WM_TRAY:
            if (l == WM_LBUTTONUP) OpenSettings();
            else if (l == WM_RBUTTONUP) {
                HMENU menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, ID_SETTINGS, wh::Tr(L"Instellingen\u2026"));
                AppendMenuW(menu, MF_STRING, ID_RESTART, wh::Tr(L"Herstart shell (instellingen toepassen)"));
                AppendMenuW(menu, MF_STRING | (DebugFlag(false) ? MF_CHECKED : 0), ID_DEBUG, wh::Tr(L"Debug-log (vanaf volgende herstart)"));
                AppendMenuW(menu, MF_STRING | (AutostartOn() ? MF_CHECKED : 0), ID_AUTOSTART, wh::Tr(L"Start met Windows"));
                AppendMenuW(menu, MF_STRING, ID_FOLDER, wh::Tr(L"Open map"));
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, ID_EXIT, wh::Tr(L"Afsluiten (mods uitladen)"));
                POINT pt; GetCursorPos(&pt);
                SetForegroundWindow(h);
                TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
                DestroyMenu(menu);
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(w)) {
                case ID_SETTINGS: OpenSettings(); break;
                case ID_RESTART: RestartExplorer(); break;
                case ID_DEBUG: DebugFlag(true); break;
                case ID_AUTOSTART: SetAutostart(!AutostartOn()); break;
                case ID_FOLDER: ShellExecuteW(nullptr, L"open", g_root, nullptr, nullptr, SW_SHOW); break;
                case ID_EXIT: DestroyWindow(h); break;
            }
            return 0;
        case WM_DESTROY:
            KillTimer(h, ID_TIMER);
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static int RunTray(HINSTANCE inst) {
    if (!IsElevated() && TaskExists()) {
        // a normal double-click: when nothing runs yet, start the elevated instance through its task (no UAC prompt), then it opens the settings
        HANDLE m0 = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\whlite-tray");
        bool running = m0 || GetLastError() == ERROR_ACCESS_DENIED;
        if (m0) CloseHandle(m0);
        if (!running) {
            WCHAR fl[MAX_PATH]; swprintf(fl, MAX_PATH, L"%s\\open-settings.flag", g_root); WriteUtf8(fl, L"1");
            WCHAR cmd[] = L"schtasks.exe /run /tn whlite";
            RunHidden(cmd, false);
            return 0;
        }
    }
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\whlite-tray");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        {      // already running (also a plain double-click on the exe): open its settings window
            WCHAR f[MAX_PATH]; swprintf(f, MAX_PATH, L"%s\\ui.url", g_root);
            char* d; size_t dl;
            if (ReadAll(f, &d, &dl)) { WCHAR u[300]; MultiByteToWideChar(CP_UTF8, 0, d, -1, u, 250); u[wcscspn(u, L"\r\n")] = 0; if (g_page[0]) { wcscat(u, L"&p="); wcscat(u, g_page); } OpenUrl(u); free(d); }
            if (g_iconThread) WaitForSingleObject(g_iconThread, 20000);   // keep the icon fix alive until it ran
        }
        return 0;
    }

    ProcessIdToSessionId(GetCurrentProcessId(), &g_session);
    { WCHAR fl[MAX_PATH]; swprintf(fl, MAX_PATH, L"%s\\open-settings.flag", g_root); if (DeleteFileW(fl)) g_openSettings = true; }
    MergeDefaultCfg();
    LoadCfg();
    EnsureTools();   // the Dock, Island and Launchpad start first; everything below can wait a few milliseconds
    EnsureStartMenuShortcut();
    { ModCfg* dk = FindCfg(L"mac-dock"); if (!dk || dk->disabled) RestoreTaskbar(); }

    WNDCLASSW wc = {};
    wc.lpfnWndProc = TrayProc; wc.hInstance = inst; wc.lpszClassName = L"whlite_tray";
    RegisterClassW(&wc);
    HWND hw = CreateWindowExW(0, wc.lpszClassName, L"whlite", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    g_hwnd = hw;
    StartServer();

    g_nid = { sizeof(g_nid) };
    g_nid.hWnd = hw; g_nid.uID = 1; g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy(g_nid.szTip, L"whlite - Windows tweaks");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    ConfigureBorders();
    SetTimer(hw, ID_TIMER, 3000, nullptr);
    SendMessageW(hw, WM_TIMER, ID_TIMER, 0);
    if (g_openSettings) OpenSettings();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    for (auto hk : g_hooks) if (hk) UnhookWinEvent(hk);
    if (g_bordersOn) EnumWindows(EnumApply, (LPARAM)COLOR_DEFAULT_VAL);
    StopAllTools();
    UnloadEverywhere();
    if (mutex) CloseHandle(mutex);
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    InitPaths();
    int argc; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; i++) if (wcscmp(argv[i], L"--quiet") == 0) g_quiet = true;
        for (int i = 1; i < argc; i++) {
            if (wcscmp(argv[i], L"--install") == 0) return Install() ? 0 : 1;
            if (wcscmp(argv[i], L"--settings") == 0) { g_openSettings = true; if (i + 1 < argc && wcslen(argv[i + 1]) < 40 && wcsspn(argv[i + 1], L"abcdefghijklmnopqrstuvwxyz-") == wcslen(argv[i + 1]) && argv[i + 1][0] != L'-') wcscpy(g_page, argv[i + 1]); }
            if (wcscmp(argv[i], L"--autostart") == 0 && i + 1 < argc) return SetAutostart(wcscmp(argv[i + 1], L"on") == 0);
            if (wcscmp(argv[i], L"-tool-mod") == 0 && i + 1 < argc) {
                DWORD parent = 0;
                for (int j = i + 2; j + 1 < argc; j++) if (wcscmp(argv[j], L"-parent") == 0) parent = wcstoul(argv[j + 1], nullptr, 10);
                return RunToolHost(argv[i + 1], parent);
            }
        }
    }
    // Single-exe mode: unpack to %LOCALAPPDATA%\\whlite and continue from there.
    WCHAR local[MAX_PATH], dest[MAX_PATH], destExe[MAX_PATH];
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) {
        swprintf(dest, MAX_PATH, L"%s\\whlite", local);
        swprintf(destExe, MAX_PATH, L"%s\\whlite.exe", dest);
        if (_wcsicmp(g_exe, destExe) != 0 && ExtractPayload(dest)) {   // started from the installed copy: nothing to unpack (faster start)
            CopyFileW(g_exe, destExe, FALSE);     // fails harmlessly while the installed copy is running
            ShellExecuteW(nullptr, L"open", destExe, L"--settings", dest, SW_HIDE);
            return 0;
        }
    }
    return RunTray(inst);
}
