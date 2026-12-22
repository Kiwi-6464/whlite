// whlite runtime: replaces windhawk.dll for mods compiled against the Windhawk
// mod API. Provides the InternalWh_* exports the compiled mods import.
// Built without the C++ standard library so it is safe to load next to the
// mods' own libc++ inside explorer.exe and friends.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <dbghelp.h>

extern "C" {
#include "MinHook.h"
}

// MinGW's swprintf treats %s as narrow; the msvcrt variant takes wide strings.
#define swprintf _snwprintf

#define WH_EXPORT extern "C" __declspec(dllexport)

// ---------------------------------------------------------------------------
// ABI structs (layout must match what the compiled mods use).
// ---------------------------------------------------------------------------
struct WH_FIND_SYMBOL_OPTIONS { size_t optionsSize; PCWSTR symbolServer; BOOL noUndecoratedSymbols; };
struct WH_FIND_SYMBOL { void* address; PCWSTR symbol; PCWSTR symbolDecorated; };
struct WH_HOOK_SYMBOLS_OPTIONS { size_t optionsSize; PCWSTR symbolServer; BOOL noUndecoratedSymbols; PCWSTR onlineCacheUrl; };
struct WH_DISASM_RESULT { size_t length; char text[96]; };
struct WH_GET_URL_CONTENT_OPTIONS { size_t optionsSize; PCWSTR targetFilePath; };
struct WH_URL_CONTENT { const char* data; size_t length; int statusCode; };
struct WH_SYMBOL_STRING { PCWSTR string; size_t length; };
struct WH_SYMBOL_HOOK {
    const WH_SYMBOL_STRING* symbols;
    size_t symbolsCount;
    void** pOriginalFunction;
    void* hookFunction;
    bool optional;
};

// ---------------------------------------------------------------------------
// Tiny helpers (no STL).
// ---------------------------------------------------------------------------
static void* MemAlloc(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static void MemFree(void* p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

template <class T>
struct Vec {
    T* p = nullptr;
    size_t n = 0, cap = 0;
    void push(const T& v) {
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 8;
            T* np = (T*)MemAlloc(nc * sizeof(T));
            if (p) { memcpy(np, p, n * sizeof(T)); MemFree(p); }
            p = np; cap = nc;
        }
        p[n++] = v;
    }
    void removeAt(size_t i) { memmove(p + i, p + i + 1, (n - i - 1) * sizeof(T)); n--; }
    void clear() { MemFree(p); p = nullptr; n = cap = 0; }
};

static WCHAR* DupW(const WCHAR* s) {
    size_t l = wcslen(s);
    WCHAR* r = (WCHAR*)MemAlloc((l + 1) * sizeof(WCHAR));
    memcpy(r, s, l * sizeof(WCHAR));
    return r;
}

static WCHAR* DupWn(const WCHAR* s, size_t l) {
    WCHAR* r = (WCHAR*)MemAlloc((l + 1) * sizeof(WCHAR));
    memcpy(r, s, l * sizeof(WCHAR));
    return r;
}

// Reads a whole file; returns heap buffer (NUL padded) or null.
static char* ReadFileAll(const WCHAR* path, size_t* outLen) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (256LL << 20)) { CloseHandle(h); return nullptr; }
    char* buf = (char*)MemAlloc((size_t)sz.QuadPart + 4);
    DWORD got = 0;
    BOOL ok = ReadFile(h, buf, (DWORD)sz.QuadPart, &got, nullptr);
    CloseHandle(h);
    if (!ok) { MemFree(buf); return nullptr; }
    if (outLen) *outLen = got;
    return buf;
}

static WCHAR* Utf8ToW(const char* s, size_t len) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, (int)len, nullptr, 0);
    WCHAR* w = (WCHAR*)MemAlloc((n + 1) * sizeof(WCHAR));
    MultiByteToWideChar(CP_UTF8, 0, s, (int)len, w, n);
    return w;
}

static char* WToUtf8(const WCHAR* w, size_t* outLen) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    char* s = (char*)MemAlloc(n + 1);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, nullptr, nullptr);
    if (outLen) *outLen = n ? n - 1 : 0;
    return s;
}

static bool WriteFileAll(const WCHAR* path, const void* data, size_t len) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = WriteFile(h, data, (DWORD)len, &w, nullptr);
    CloseHandle(h);
    return ok && w == len;
}

// Case-insensitive wildcard match ('*' and '?').
static bool WildMatch(const WCHAR* pat, const WCHAR* str) {
    while (*pat) {
        if (*pat == L'*') {
            while (*pat == L'*') pat++;
            if (!*pat) return true;
            for (; *str; str++) if (WildMatch(pat, str)) return true;
            return false;
        }
        if (!*str) return false;
        if (*pat != L'?' && towlower(*pat) != towlower(*str)) return false;
        pat++; str++;
    }
    return !*str;
}

// Matches a '|' separated pattern list against a process base name.
static bool MatchList(const WCHAR* list, const WCHAR* name) {
    if (!list || !*list) return false;
    WCHAR buf[128];
    const WCHAR* s = list;
    while (*s) {
        const WCHAR* e = wcschr(s, L'|');
        size_t l = e ? (size_t)(e - s) : wcslen(s);
        if (l > 0 && l < 127) {
            memcpy(buf, s, l * sizeof(WCHAR));
            buf[l] = 0;
            if (WildMatch(buf, name)) return true;
        }
        if (!e) break;
        s = e + 1;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Globals.
// ---------------------------------------------------------------------------
static HMODULE g_self;
static WCHAR g_root[MAX_PATH];       // directory the runtime lives in
static WCHAR g_procName[MAX_PATH];   // base name of host exe
static bool g_logOn;
static CRITICAL_SECTION g_cs;        // protects everything below
static bool g_csInit;
static bool g_mhInit;

enum { KIND_INT = 1, KIND_STR = 2, KIND_BIN = 3 };

struct Setting {
    WCHAR* name;
    int kind;
    int ival;
    WCHAR* sval;
    unsigned char* bval;
    size_t blen;
};

struct HookOp {
    void* target;
    void* hook;
    void** orig;
    void* effTarget;   // what MinHook actually patched
    bool remove;
    bool applied;
};

struct Mod {
    WCHAR id[96];
    HMODULE dll;
    Vec<Setting> settings;   // user settings (read only)
    Vec<Setting> values;     // local storage (read/write)
    Vec<HookOp> hooks;
    WCHAR valuesPath[MAX_PATH];
    bool initialised;
};

static Vec<Mod*> g_mods;

struct TopHook { void* target; void* hook; };
static Vec<TopHook> g_top;  // chaining: newest hook function per original target

// ---------------------------------------------------------------------------
// Settings / values files.  Line format: name \t kind \t value
//   kind: i (int), s (string, escaped), b (binary, hex)
// ---------------------------------------------------------------------------
static void UnescapeInPlace(WCHAR* s) {
    WCHAR* o = s;
    for (WCHAR* i = s; *i; i++) {
        if (*i == L'\\' && i[1]) {
            i++;
            switch (*i) {
                case L'n': *o++ = L'\n'; break;
                case L'r': *o++ = L'\r'; break;
                case L't': *o++ = L'\t'; break;
                default: *o++ = *i; break;
            }
        } else {
            *o++ = *i;
        }
    }
    *o = 0;
}

static int HexVal(WCHAR c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

static void ParseSettings(const WCHAR* path, Vec<Setting>& out) {
    size_t len = 0;
    char* raw = ReadFileAll(path, &len);
    if (!raw) return;
    size_t off = (len >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB) ? 3 : 0;
    WCHAR* w = Utf8ToW(raw + off, len - off);
    MemFree(raw);
    WCHAR* line = w;
    while (*line) {
        WCHAR* nl = wcschr(line, L'\n');
        if (nl) *nl = 0;
        size_t ll = wcslen(line);
        if (ll && line[ll - 1] == L'\r') line[ll - 1] = 0;
        WCHAR* t1 = wcschr(line, L'\t');
        WCHAR* t2 = t1 ? wcschr(t1 + 1, L'\t') : nullptr;
        if (t1 && t2) {
            *t1 = 0; *t2 = 0;
            Setting s = {};
            s.name = DupW(line);
            UnescapeInPlace(s.name);
            WCHAR* val = t2 + 1;
            if (t1[1] == L'i') {
                s.kind = KIND_INT;
                s.ival = (int)wcstoll(val, nullptr, 10);
            } else if (t1[1] == L'b') {
                s.kind = KIND_BIN;
                size_t hl = wcslen(val);
                s.blen = hl / 2;
                s.bval = (unsigned char*)MemAlloc(s.blen);
                for (size_t k = 0; k < s.blen; k++) {
                    int a = HexVal(val[2 * k]), b = HexVal(val[2 * k + 1]);
                    s.bval[k] = (unsigned char)(((a < 0 ? 0 : a) << 4) | (b < 0 ? 0 : b));
                }
            } else {
                s.kind = KIND_STR;
                s.sval = DupW(val);
                UnescapeInPlace(s.sval);
            }
            out.push(s);
        }
        if (!nl) break;
        line = nl + 1;
    }
    MemFree(w);
}

static void AppendEscaped(Vec<WCHAR>& out, const WCHAR* s) {
    for (; *s; s++) {
        switch (*s) {
            case L'\\': out.push(L'\\'); out.push(L'\\'); break;
            case L'\n': out.push(L'\\'); out.push(L'n'); break;
            case L'\r': out.push(L'\\'); out.push(L'r'); break;
            case L'\t': out.push(L'\\'); out.push(L't'); break;
            default: out.push(*s); break;
        }
    }
}

static void FlushValues(Mod* m) {
    Vec<WCHAR> out;
    for (size_t i = 0; i < m->values.n; i++) {
        Setting& s = m->values.p[i];
        AppendEscaped(out, s.name);
        out.push(L'\t');
        if (s.kind == KIND_INT) {
            WCHAR b[32];
            swprintf(b, 32, L"i\t%d", s.ival);
            for (WCHAR* c = b; *c; c++) out.push(*c);
        } else if (s.kind == KIND_STR) {
            out.push(L's'); out.push(L'\t');
            AppendEscaped(out, s.sval ? s.sval : L"");
        } else {
            out.push(L'b'); out.push(L'\t');
            static const WCHAR hx[] = L"0123456789abcdef";
            for (size_t k = 0; k < s.blen; k++) {
                out.push(hx[s.bval[k] >> 4]);
                out.push(hx[s.bval[k] & 15]);
            }
        }
        out.push(L'\n');
    }
    out.push(0);
    size_t l = 0;
    char* u = WToUtf8(out.p, &l);
    WriteFileAll(m->valuesPath, u, l);
    MemFree(u);
    out.clear();
}

static Setting* FindSetting(Vec<Setting>& v, const WCHAR* name) {
    for (size_t i = 0; i < v.n; i++) {
        if (wcscmp(v.p[i].name, name) == 0) return &v.p[i];
    }
    return nullptr;
}

static Mod* AsMod(void* p) { return (Mod*)p; }

// ---------------------------------------------------------------------------
// Logging.
// ---------------------------------------------------------------------------
static void LogLine(Mod* m, const WCHAR* text) {
    OutputDebugStringW(text);
    WCHAR path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\logs\\%s.log", g_root, m ? m->id : L"runtime");
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    WCHAR head[64];
    swprintf(head, 64, L"%02d:%02d:%02d.%03d [%lu] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentProcessId());
    size_t l1 = 0, l2 = 0;
    char* a = WToUtf8(head, &l1);
    char* b = WToUtf8(text, &l2);
    DWORD w;
    WriteFile(h, a, (DWORD)l1, &w, nullptr);
    WriteFile(h, b, (DWORD)l2, &w, nullptr);
    WriteFile(h, "\r\n", 2, &w, nullptr);
    MemFree(a); MemFree(b);
    CloseHandle(h);
}

static void RtLog(const WCHAR* fmt, ...) {
    if (!g_logOn) return;
    WCHAR buf[1024];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf(buf, 1023, fmt, ap);
    va_end(ap);
    buf[1023] = 0;
    LogLine(nullptr, buf);
}

// ---------------------------------------------------------------------------
// InternalWh_* exports.
// ---------------------------------------------------------------------------
WH_EXPORT BOOL InternalWh_IsLogEnabled(void*) { return g_logOn; }

WH_EXPORT void InternalWh_Log(void* mod, PCWSTR format, va_list args) {
    WCHAR buf[2048];
    _vsnwprintf(buf, 2047, format, args);
    buf[2047] = 0;
    LogLine(AsMod(mod), buf);
}

WH_EXPORT int InternalWh_GetIntValue(void* mod, PCWSTR name, int def) {
    Mod* m = AsMod(mod);
    EnterCriticalSection(&g_cs);
    Setting* s = FindSetting(m->values, name);
    int r = (s && s->kind == KIND_INT) ? s->ival : def;
    LeaveCriticalSection(&g_cs);
    return r;
}

static Setting* GetOrAddValue(Mod* m, const WCHAR* name) {
    Setting* s = FindSetting(m->values, name);
    if (s) {
        MemFree(s->sval); MemFree(s->bval);
        s->sval = nullptr; s->bval = nullptr; s->blen = 0;
        return s;
    }
    Setting n = {};
    n.name = DupW(name);
    m->values.push(n);
    return &m->values.p[m->values.n - 1];
}

WH_EXPORT BOOL InternalWh_SetIntValue(void* mod, PCWSTR name, int value) {
    Mod* m = AsMod(mod);
    EnterCriticalSection(&g_cs);
    Setting* s = GetOrAddValue(m, name);
    s->kind = KIND_INT; s->ival = value;
    FlushValues(m);
    LeaveCriticalSection(&g_cs);
    return TRUE;
}

WH_EXPORT size_t InternalWh_GetStringValue(void* mod, PCWSTR name, PWSTR buf, size_t chars) {
    Mod* m = AsMod(mod);
    size_t r = 0;
    EnterCriticalSection(&g_cs);
    Setting* s = FindSetting(m->values, name);
    if (s && s->kind == KIND_STR && s->sval && wcslen(s->sval) < chars) {
        wcscpy(buf, s->sval);
        r = wcslen(buf);
    } else if (chars) {
        buf[0] = 0;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

WH_EXPORT BOOL InternalWh_SetStringValue(void* mod, PCWSTR name, PCWSTR value) {
    Mod* m = AsMod(mod);
    EnterCriticalSection(&g_cs);
    Setting* s = GetOrAddValue(m, name);
    s->kind = KIND_STR; s->sval = DupW(value ? value : L"");
    FlushValues(m);
    LeaveCriticalSection(&g_cs);
    return TRUE;
}

WH_EXPORT size_t InternalWh_GetBinaryValue(void* mod, PCWSTR name, void* buffer, size_t size) {
    Mod* m = AsMod(mod);
    size_t r = 0;
    EnterCriticalSection(&g_cs);
    Setting* s = FindSetting(m->values, name);
    if (s && s->kind == KIND_BIN && s->blen <= size) {
        memcpy(buffer, s->bval, s->blen);
        r = s->blen;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

WH_EXPORT BOOL InternalWh_SetBinaryValue(void* mod, PCWSTR name, const void* buffer, size_t size) {
    Mod* m = AsMod(mod);
    EnterCriticalSection(&g_cs);
    Setting* s = GetOrAddValue(m, name);
    s->kind = KIND_BIN;
    s->bval = (unsigned char*)MemAlloc(size);
    memcpy(s->bval, buffer, size);
    s->blen = size;
    FlushValues(m);
    LeaveCriticalSection(&g_cs);
    return TRUE;
}

WH_EXPORT BOOL InternalWh_DeleteValue(void* mod, PCWSTR name) {
    Mod* m = AsMod(mod);
    BOOL r = FALSE;
    EnterCriticalSection(&g_cs);
    for (size_t i = 0; i < m->values.n; i++) {
        if (wcscmp(m->values.p[i].name, name) == 0) {
            m->values.removeAt(i);
            FlushValues(m);
            r = TRUE;
            break;
        }
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

WH_EXPORT size_t InternalWh_GetModStoragePath(void* mod, PWSTR buf, size_t chars) {
    Mod* m = AsMod(mod);
    WCHAR path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\storage\\%s", g_root, m->id);
    CreateDirectoryW(path, nullptr);
    size_t l = wcslen(path);
    if (l >= chars) { if (chars) buf[0] = 0; return 0; }
    wcscpy(buf, path);
    return l;
}

WH_EXPORT int InternalWh_GetIntSetting(void* mod, PCWSTR name, va_list args) {
    WCHAR key[512];
    _vsnwprintf(key, 511, name, args);
    key[511] = 0;
    Mod* m = AsMod(mod);
    Setting* s = FindSetting(m->settings, key);
    return (s && s->kind == KIND_INT) ? s->ival : 0;
}

WH_EXPORT PCWSTR InternalWh_GetStringSetting(void* mod, PCWSTR name, va_list args) {
    WCHAR key[512];
    _vsnwprintf(key, 511, name, args);
    key[511] = 0;
    Mod* m = AsMod(mod);
    Setting* s = FindSetting(m->settings, key);
    return DupW((s && s->kind == KIND_STR && s->sval) ? s->sval : L"");
}

WH_EXPORT void InternalWh_FreeStringSetting(void*, PCWSTR s) { MemFree((void*)s); }

// ---- hooks ----------------------------------------------------------------
static bool EnsureMinHook() {
    if (!g_mhInit) {
        if (MH_Initialize() != MH_OK) return false;
        g_mhInit = true;
    }
    return true;
}

static TopHook* FindTop(void* target) {
    for (size_t i = 0; i < g_top.n; i++) if (g_top.p[i].target == target) return &g_top.p[i];
    return nullptr;
}

WH_EXPORT BOOL InternalWh_SetFunctionHook(void* mod, void* target, void* hook, void** orig) {
    Mod* m = AsMod(mod);
    if (!target || !hook) return FALSE;
    EnterCriticalSection(&g_cs);
    HookOp op = {};
    op.target = target; op.hook = hook; op.orig = orig;
    m->hooks.push(op);
    LeaveCriticalSection(&g_cs);
    return TRUE;
}

WH_EXPORT BOOL InternalWh_RemoveFunctionHook(void* mod, void* target) {
    Mod* m = AsMod(mod);
    EnterCriticalSection(&g_cs);
    HookOp op = {};
    op.target = target; op.remove = true;
    m->hooks.push(op);
    LeaveCriticalSection(&g_cs);
    return TRUE;
}

static bool ApplyOps(Mod* m) {
    if (!EnsureMinHook()) return false;
    bool ok = true;
    bool any = false;
    for (size_t i = 0; i < m->hooks.n; i++) {
        HookOp& op = m->hooks.p[i];
        if (op.applied) continue;
        if (op.remove) {
            // Remove the matching earlier hook.
            for (size_t j = 0; j < i; j++) {
                HookOp& h = m->hooks.p[j];
                if (h.applied && !h.remove && h.target == op.target) {
                    MH_QueueDisableHook(h.effTarget);
                    any = true;
                }
            }
            op.applied = true;
            continue;
        }
        TopHook* top = FindTop(op.target);
        void* eff = top ? top->hook : op.target;
        MH_STATUS st = MH_CreateHook(eff, op.hook, op.orig);
        if (st != MH_OK) {
            RtLog(L"MH_CreateHook(%p) failed: %d", eff, (int)st);
            ok = false;
            op.applied = true;   // don't retry forever
            continue;
        }
        MH_QueueEnableHook(eff);
        op.effTarget = eff;
        op.applied = true;
        any = true;
        if (top) top->hook = op.hook;
        else { TopHook t = { op.target, op.hook }; g_top.push(t); }
    }
    if (any) MH_ApplyQueued();
    return ok;
}

WH_EXPORT BOOL InternalWh_ApplyHookOperations(void* mod) {
    EnterCriticalSection(&g_cs);
    bool r = ApplyOps(AsMod(mod));
    LeaveCriticalSection(&g_cs);
    return r;
}

static void RemoveAllHooks(Mod* m) {
    EnterCriticalSection(&g_cs);
    if (g_mhInit) {
        for (size_t i = m->hooks.n; i-- > 0;) {
            HookOp& h = m->hooks.p[i];
            if (h.applied && !h.remove && h.effTarget) {
                MH_QueueDisableHook(h.effTarget);
            }
        }
        MH_ApplyQueued();
        for (size_t i = m->hooks.n; i-- > 0;) {
            HookOp& h = m->hooks.p[i];
            if (h.applied && !h.remove && h.effTarget) {
                MH_RemoveHook(h.effTarget);
                TopHook* top = FindTop(h.target);
                if (top && top->hook == h.hook) {
                    // Restore previous top: the hook that was installed on this target before us.
                    void* prev = nullptr;
                    for (size_t j = 0; j < i; j++) {
                        HookOp& p = m->hooks.p[j];
                        if (p.applied && !p.remove && p.target == h.target) prev = p.hook;
                    }
                    if (prev) top->hook = prev;
                    else { for (size_t k = 0; k < g_top.n; k++) if (&g_top.p[k] == top) { g_top.removeAt(k); break; } }
                }
                h.effTarget = nullptr;
            }
        }
    }
    LeaveCriticalSection(&g_cs);
}

// ---- symbols ----------------------------------------------------------------
// Resolves C++ symbol names from a module's PDB (downloaded from the public
// Microsoft symbol server on first use, resolved RVAs are cached on disk).
WH_EXPORT const WH_URL_CONTENT* InternalWh_GetUrlContent(void*, PCWSTR, const WH_GET_URL_CONTENT_OPTIONS*);
WH_EXPORT void InternalWh_FreeUrlContent(void*, const WH_URL_CONTENT*);

struct CvInfo { GUID guid; DWORD age; WCHAR pdb[MAX_PATH]; };

static bool GetCodeView(HMODULE mod, CvInfo* out) {
    BYTE* base = (BYTE*)mod;
    auto dos = (IMAGE_DOS_HEADER*)base;
    auto nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    if (!dd.VirtualAddress) return false;
    auto dir = (IMAGE_DEBUG_DIRECTORY*)(base + dd.VirtualAddress);
    for (DWORD i = 0; i < dd.Size / sizeof(IMAGE_DEBUG_DIRECTORY); i++) {
        if (dir[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW) continue;
        struct RSDS { DWORD sig; GUID guid; DWORD age; char path[1]; };
        auto cv = (RSDS*)(base + dir[i].AddressOfRawData);
        if (cv->sig != 0x53445352) continue;   // 'RSDS'
        out->guid = cv->guid; out->age = cv->age;
        const char* name = strrchr(cv->path, '\\');
        name = name ? name + 1 : cv->path;
        MultiByteToWideChar(CP_UTF8, 0, name, -1, out->pdb, MAX_PATH);
        return true;
    }
    return false;
}

static void CvKey(const CvInfo& cv, WCHAR* out) {
    swprintf(out, 64, L"%08lX%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X%lX", cv.guid.Data1, cv.guid.Data2, cv.guid.Data3,
             cv.guid.Data4[0], cv.guid.Data4[1], cv.guid.Data4[2], cv.guid.Data4[3], cv.guid.Data4[4],
             cv.guid.Data4[5], cv.guid.Data4[6], cv.guid.Data4[7], cv.age);
}

static void StripSpaces(const WCHAR* in, WCHAR* out, size_t cap) {
    size_t o = 0;
    for (; *in && o + 1 < cap; in++) if (*in != L' ') out[o++] = *in;
    out[o] = 0;
}

static void MkDirs(const WCHAR* path) {
    WCHAR tmp[MAX_PATH];
    wcsncpy(tmp, path, MAX_PATH - 1); tmp[MAX_PATH - 1] = 0;
    for (WCHAR* p = tmp + 3; *p; p++) {
        if (*p == L'\\') { *p = 0; CreateDirectoryW(tmp, nullptr); *p = L'\\'; }
    }
    CreateDirectoryW(tmp, nullptr);
}

struct EnumCtx { const WCHAR* wantStripped; ULONG64 base; ULONG64 found; };

static BOOL CALLBACK EnumSym(PSYMBOL_INFOW si, ULONG, PVOID ctx) {
    auto c = (EnumCtx*)ctx;
    WCHAR und[2048], a[2048];
    if (!UnDecorateSymbolNameW(si->Name, und, 2047, UNDNAME_COMPLETE | 0x4000 /* no __ptr64 expansion */)) return TRUE;
    StripSpaces(und, a, 2048);
    // Windhawk's symbol strings never contain the __ptr64 qualifier.
    for (WCHAR* q; (q = wcsstr(a, L"__ptr64")) != nullptr;) memmove(q, q + 7, (wcslen(q + 7) + 1) * sizeof(WCHAR));
    if (wcscmp(a, c->wantStripped) == 0) { c->found = si->Address - c->base; return FALSE; }
    return TRUE;
}

// Look up one undecorated symbol through dbghelp. Returns the RVA or 0.
static DWORD LookupInPdb(const WCHAR* pdbPath, DWORD pdbSize, const WCHAR* symbol, bool* loaded) {
    static const HANDLE kProc = (HANDLE)(ULONG_PTR)0x57484C54;   // fake process handle: keeps explorer's own dbghelp state alone
    static bool inited;
    if (!inited) {
        SymSetOptions(SYMOPT_CASE_INSENSITIVE | SYMOPT_LOAD_ANYTHING | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
        if (!SymInitializeW(kProc, nullptr, FALSE)) return 0;
        inited = true;
    }
    const ULONG64 base = 0x10000000;
    if (!*loaded) {
        SymUnloadModule64(kProc, base);
        if (!SymLoadModuleExW(kProc, nullptr, pdbPath, nullptr, base, pdbSize, nullptr, 0)) {
            RtLog(L"SymLoadModuleEx failed: %lu", GetLastError());
            return 0;
        }
        *loaded = true;
    }

    // Mask: the last identifier before '(' - the decorated name contains it verbatim.
    WCHAR plain[1024];
    StripSpaces(symbol, plain, 1024);
    WCHAR* paren = wcschr(plain, L'(');
    WCHAR ident[256] = L"*";
    if (paren) {
        WCHAR* e = paren;
        WCHAR* b = e;
        while (b > plain && (iswalnum(b[-1]) || b[-1] == L'_')) b--;
        if (e > b && (size_t)(e - b) < 240) {
            ident[0] = L'*'; memcpy(ident + 1, b, (e - b) * sizeof(WCHAR)); ident[1 + (e - b)] = L'*'; ident[2 + (e - b)] = 0;
        }
    }
    EnumCtx ctx = { plain, base, 0 };
    SymEnumSymbolsW(kProc, base, ident, EnumSym, &ctx);
    return (DWORD)ctx.found;
}

static bool WhLite_HookSymbols(Mod* m, HMODULE module, const WH_SYMBOL_HOOK* hooks, size_t count,
                               const WH_HOOK_SYMBOLS_OPTIONS*) {
    CvInfo cv;
    if (!GetCodeView(module, &cv)) { RtLog(L"HookSymbols: no CodeView info"); return false; }
    WCHAR key[64];
    CvKey(cv, key);

    WCHAR dir[MAX_PATH], cache[MAX_PATH];
    swprintf(dir, MAX_PATH, L"%s\\symbols", g_root);
    CreateDirectoryW(dir, nullptr);
    swprintf(cache, MAX_PATH, L"%s\\%s_%s.txt", dir, cv.pdb, key);

    // cache: "<symbol>\t<rva>" per line
    Vec<Setting> known;
    ParseSettings(cache, known);   // kind 'i' lines: name \t i \t value

    bool cacheDirty = false;
    bool pdbLoaded = false;
    bool ok = true;
    WCHAR pdbPath[MAX_PATH] = L"";
    DWORD pdbSize = 0;

    for (size_t i = 0; i < count; i++) {
        const WH_SYMBOL_HOOK& h = hooks[i];
        void* addr = nullptr;
        for (size_t k = 0; k < h.symbolsCount && !addr; k++) {
            WCHAR* sym = DupWn(h.symbols[k].string, h.symbols[k].length);
            Setting* hit = FindSetting(known, sym);
            DWORD rva = (hit && hit->kind == KIND_INT) ? (DWORD)hit->ival : 0;
            if (!rva) {
                if (!pdbPath[0]) {
                    swprintf(pdbPath, MAX_PATH, L"%s\\pdb\\%s\\%s", dir, key, cv.pdb);
                    if (GetFileAttributesW(pdbPath) == INVALID_FILE_ATTRIBUTES) {
                        WCHAR d2[MAX_PATH];
                        swprintf(d2, MAX_PATH, L"%s\\pdb\\%s", dir, key);
                        MkDirs(d2);
                        WCHAR url[512];
                        swprintf(url, 512, L"https://msdl.microsoft.com/download/symbols/%s/%s/%s", cv.pdb, key, cv.pdb);
                        WH_GET_URL_CONTENT_OPTIONS opt = { sizeof(opt), pdbPath };
                        RtLog(L"Downloading %s", url);
                        const WH_URL_CONTENT* c = InternalWh_GetUrlContent(nullptr, url, &opt);
                        bool good = c && c->statusCode == 200;
                        InternalWh_FreeUrlContent(nullptr, c);
                        if (!good) { DeleteFileW(pdbPath); pdbPath[0] = 0; RtLog(L"PDB download failed"); }
                    }
                    if (pdbPath[0]) {
                        WIN32_FILE_ATTRIBUTE_DATA fa;
                        pdbSize = GetFileAttributesExW(pdbPath, GetFileExInfoStandard, &fa) ? fa.nFileSizeLow : 0;
                    }
                }
                if (pdbPath[0]) rva = LookupInPdb(pdbPath, pdbSize, sym, &pdbLoaded);
                if (rva) {
                    Setting s = {}; s.name = DupW(sym); s.kind = KIND_INT; s.ival = (int)rva;
                    known.push(s);
                    cacheDirty = true;
                }
            }
            if (rva) addr = (BYTE*)module + rva;
            MemFree(sym);
        }
        if (!addr) {
            RtLog(L"Symbol not found: %.*s", (int)h.symbols[0].length, h.symbols[0].string);
            if (!h.optional) ok = false;
            continue;
        }
        if (h.pOriginalFunction) *h.pOriginalFunction = addr;
        if (h.hookFunction) InternalWh_SetFunctionHook(m, addr, h.hookFunction, h.pOriginalFunction);
    }

    if (pdbLoaded) SymUnloadModule64((HANDLE)(ULONG_PTR)0x57484C54, 0x10000000);
    if (pdbPath[0] && cacheDirty && ok) DeleteFileW(pdbPath);   // 50 MB, no longer needed once the RVAs are cached

    if (cacheDirty) {
        Vec<WCHAR> out;
        for (size_t i = 0; i < known.n; i++) {
            AppendEscaped(out, known.p[i].name);
            WCHAR b[32]; swprintf(b, 32, L"\ti\t%d\n", known.p[i].ival);
            for (WCHAR* c = b; *c; c++) out.push(*c);
        }
        out.push(0);
        size_t l; char* u = WToUtf8(out.p, &l);
        WriteFileAll(cache, u, l);
        MemFree(u); out.clear();
    }
    return ok;
}

WH_EXPORT BOOL InternalWh_HookSymbols(void* mod, HMODULE module, const WH_SYMBOL_HOOK* hooks, size_t count,
                                      const WH_HOOK_SYMBOLS_OPTIONS* options) {
    return WhLite_HookSymbols(AsMod(mod), module, hooks, count, options) ? TRUE : FALSE;
}

WH_EXPORT HANDLE InternalWh_FindFirstSymbol4(void*, HMODULE, const WH_FIND_SYMBOL_OPTIONS*, WH_FIND_SYMBOL*) { return nullptr; }
WH_EXPORT BOOL InternalWh_FindNextSymbol2(void*, HANDLE, WH_FIND_SYMBOL*) { return FALSE; }
WH_EXPORT void InternalWh_FindCloseSymbol(void*, HANDLE) {}
WH_EXPORT BOOL InternalWh_Disasm(void*, void*, WH_DISASM_RESULT*) { return FALSE; }

// ---- URL content ---------------------------------------------------------------
WH_EXPORT const WH_URL_CONTENT* InternalWh_GetUrlContent(void*, PCWSTR url, const WH_GET_URL_CONTENT_OPTIONS* options) {
    // The stylers phone home with usage stats; whlite never does that.
    if (wcsstr(url, L"/releases/download/stats-")) return nullptr;

    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = uc.dwHostNameLength = uc.dwUrlPathLength = uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url, 0, 0, &uc)) return nullptr;

    WCHAR host[256];
    if (uc.dwHostNameLength >= 256) return nullptr;
    memcpy(host, uc.lpszHostName, uc.dwHostNameLength * sizeof(WCHAR));
    host[uc.dwHostNameLength] = 0;
    size_t pl = uc.dwUrlPathLength + uc.dwExtraInfoLength;
    WCHAR* path = DupWn(uc.lpszUrlPath, pl);

    WH_URL_CONTENT* result = nullptr;
    HINTERNET ses = WinHttpOpen(L"whlite", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    HINTERNET con = ses ? WinHttpConnect(ses, host, uc.nPort, 0) : nullptr;
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (req && WinHttpSendRequest(req, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, sl = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sl, nullptr);
        Vec<char> data;
        char chunk[16384];
        DWORD got = 0;
        while (WinHttpReadData(req, chunk, sizeof(chunk), &got) && got) {
            for (DWORD i = 0; i < got; i++) data.push(chunk[i]);
        }
        result = (WH_URL_CONTENT*)MemAlloc(sizeof(WH_URL_CONTENT));
        result->statusCode = (int)status;
        if (options && options->targetFilePath) {
            if (!WriteFileAll(options->targetFilePath, data.p, data.n)) { MemFree(result); result = nullptr; }
            data.clear();
        } else {
            data.push(0);
            result->data = data.p;
            result->length = data.n - 1;
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    MemFree(path);
    return result;
}

WH_EXPORT void InternalWh_FreeUrlContent(void*, const WH_URL_CONTENT* c) {
    if (!c) return;
    MemFree((void*)c->data);
    MemFree((void*)c);
}

// ---------------------------------------------------------------------------
// Mod lifecycle.
// ---------------------------------------------------------------------------
typedef BOOL (*InitFn)();
typedef void (*VoidFn)();

static void* Sym(HMODULE h, const char* a, const char* b = nullptr) {
    void* p = (void*)GetProcAddress(h, a);
    if (!p && b) p = (void*)GetProcAddress(h, b);
    return p;
}

static void LoadMod(const WCHAR* id, const WCHAR* dllFile) {
    Mod* m = (Mod*)MemAlloc(sizeof(Mod));
    wcsncpy(m->id, id, 95);

    WCHAR p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%s\\settings\\%s.txt", g_root, id);
    ParseSettings(p, m->settings);
    swprintf(m->valuesPath, MAX_PATH, L"%s\\storage\\%s.values", g_root, id);
    ParseSettings(m->valuesPath, m->values);

    swprintf(p, MAX_PATH, L"%s\\mods\\%s", g_root, dllFile);
    m->dll = LoadLibraryExW(p, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m->dll) {
        RtLog(L"LoadLibrary %s failed: %lu", p, GetLastError());
        MemFree(m);
        return;
    }

    void** ptr = (void**)GetProcAddress(m->dll, "InternalWhModPtr");
    if (!ptr) {
        RtLog(L"%s: no InternalWhModPtr", id);
        FreeLibrary(m->dll);
        MemFree(m);
        return;
    }
    *ptr = m;

    InitFn init = (InitFn)Sym(m->dll, "_Z10Wh_ModInitv");
    if (init && !init()) {
        RtLog(L"%s: Wh_ModInit returned FALSE", id);
        // Hooks registered before failing are dropped.
        FreeLibrary(m->dll);
        MemFree(m);
        return;
    }

    InternalWh_ApplyHookOperations(m);
    VoidFn after = (VoidFn)Sym(m->dll, "_Z15Wh_ModAfterInitv");
    if (after) after();
    m->initialised = true;
    g_mods.push(m);
    RtLog(L"%s loaded in %s", id, g_procName);
}

static void UnloadAllMods() {
    // LIFO so chained hooks come off in the right order. DLLs stay mapped on
    // purpose: freeing code that another thread may still be executing is how
    // you crash explorer.exe.
    for (size_t i = g_mods.n; i-- > 0;) {
        Mod* m = g_mods.p[i];
        VoidFn before = (VoidFn)Sym(m->dll, "_Z18Wh_ModBeforeUninitv");
        if (before) before();
        RemoveAllHooks(m);
        VoidFn uninit = (VoidFn)Sym(m->dll, "_Z12Wh_ModUninitv");
        if (uninit) uninit();
    }
    g_mods.clear();
}

static void InitAll() {
    WCHAR cfg[MAX_PATH];
    swprintf(cfg, MAX_PATH, L"%s\\mods.cfg", g_root);
    size_t len = 0;
    char* raw = ReadFileAll(cfg, &len);
    if (!raw) { RtLog(L"no mods.cfg"); return; }
    WCHAR* w = Utf8ToW(raw, len);
    MemFree(raw);

    WCHAR* line = w;
    while (*line) {
        WCHAR* nl = wcschr(line, L'\n');
        if (nl) *nl = 0;
        size_t ll = wcslen(line);
        if (ll && line[ll - 1] == L'\r') line[ll - 1] = 0;
        // id \t dll \t include \t exclude \t disabled
        WCHAR* f[5] = {};
        int nf = 0;
        WCHAR* s = line;
        while (nf < 5) {
            f[nf++] = s;
            WCHAR* t = wcschr(s, L'\t');
            if (!t) break;
            *t = 0; s = t + 1;
        }
        if (nf == 5 && f[0][0] != L'#' && wcscmp(f[4], L"1") != 0 &&
            MatchList(f[2], g_procName) && !MatchList(f[3], g_procName)) {
            LoadMod(f[0], f[1]);
        }
        if (!nl) break;
        line = nl + 1;
    }
    MemFree(w);
}

static DWORD WINAPI InitThread(LPVOID) {
    EnterCriticalSection(&g_cs);
    InitAll();
    LeaveCriticalSection(&g_cs);
    return 0;
}

WH_EXPORT DWORD WINAPI WhLite_Unload(LPVOID) {
    EnterCriticalSection(&g_cs);
    UnloadAllMods();
    LeaveCriticalSection(&g_cs);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_cs);
        g_csInit = true;

        GetModuleFileNameW(inst, g_root, MAX_PATH);
        WCHAR* sl = wcsrchr(g_root, L'\\');
        if (sl) *sl = 0;

        WCHAR exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        WCHAR* b = wcsrchr(exe, L'\\');
        wcsncpy(g_procName, b ? b + 1 : exe, MAX_PATH - 1);

        WCHAR flag[MAX_PATH];
        swprintf(flag, MAX_PATH, L"%s\\debug.flag", g_root);
        g_logOn = GetFileAttributesW(flag) != INVALID_FILE_ATTRIBUTES;

        HANDLE t = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
