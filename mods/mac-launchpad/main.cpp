// ==WindhawkMod==
// @id              mac-launchpad
// @name            macOS Launchpad
// @description     Full-screen app grid with search, in place of the Windows Start menu. Opens with the Windows key or from the Dock.
// @version         1.0.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Launchpad:
  - ReplaceWinKey: true
    $name: Windows-toets opent de Launchpad
    $description: Een losse tik op de Windows-toets opent de Launchpad in plaats van het Startmenu. Windows-toets + andere toetsen werken gewoon.
  - IconSize: 84
    $name: Icoongrootte (px)
    $min: 48
    $max: 128
  - Columns: 7
    $name: Kolommen
    $min: 4
    $max: 10
  - Rows: 4
    $name: Rijen
    $min: 2
    $max: 6
*/
// ==/WindhawkModSettings==

#include "../../sdk/whlite_sdk.h"
#include "../../sdk/gfx.h"
#include "../../sdk/popup.h"
#include "../../sdk/blur.h"

#include <windowsx.h>
#include <mmsystem.h>
#include <powrprof.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include <map>
#include <atomic>
#include <set>
#include <propsys.h>

using gfx::F;

namespace {

constexpr const wchar_t* kClass = L"whlite_mac_launchpad";
constexpr UINT_PTR kFrame = 1, kPrime = 2, kSleep = 3;
constexpr UINT WM_WARM = WM_APP + 21;   // the Windows key went down: the graphics card may start already
constexpr UINT WM_FRAMEQ = WM_APP + 20;
constexpr UINT WM_TOGGLE = WM_APP + 10;

struct Cfg {
    bool winKey = true;
    int icon = 84, cols = 7, rows = 4;
} g_cfg;

struct App {
    std::wstring name, lname, parse;
    IDWriteTextLayout* lay = nullptr;   // built once, drawn every frame
    int group = 2, score = 0, pinIdx = 0;   // 0 pinned, 1 often used, 2 the rest
    IWICBitmap* wic = nullptr;
    ID2D1Bitmap* d2d = nullptr;
    bool tried = false;
    bool file = false;   // found by searching the disk (not in the Start menu)
    bool junk = false;   // uninstallers, readmes, help files
    bool doc = false;    // documents and links (pdf, txt, url...): only found by searching
    bool hidden = false; // hidden by the user: only found by searching
    bool nofav = false;  // taken out of "Meest gebruikt" by the user: still in "Alle apps"
    bool folder = false; int inFolder = -1;   // a folder is a pseudo app (inFolder = its index in g_folders); an app inside a folder carries that index
    int dslot = -1; float ox = 0, oy = 0;      // while dragging: the slot it was last shown in and the slide offset still to play
    std::wstring exe; bool exeTried = false;   // real file behind the entry, looked up once
};

HWND g_win;
wh::Behind g_behind;   // the blurred desktop, only while open
gfx::Surface g_surf;
RECT g_mon;
float g_dpi = 1.f;
std::vector<App> g_all;
std::vector<int> g_view;
std::wstring g_query;
int g_sel, g_page, g_wheelAcc;
float g_pageAnim, g_pageV, g_open, g_openV, g_openT;
bool g_visible, g_ticking, g_listed;
ULONGLONG g_swallowUntil = 0;   // the click that closes a popup menu is not also a click on the Launchpad
bool g_press = false, g_dragging = false; int g_dragIdx = -1, g_dropIdx = -1; POINT g_pressPt = {}, g_dragPt = {};
struct Folder { std::wstring name; std::vector<std::wstring> items; };
std::vector<Folder> g_folders;
int g_openFolder = -1, g_fDrag = -1, g_folderTgt = -1, g_candIdx = -1;   // open folder, member being dragged out, folder to drop on, candidate that still has to wait
bool g_rename = false, g_animOff = false; std::wstring g_rname; ULONGLONG g_candT = 0, g_edgeT = 0;
ULONGLONG g_listTick, g_last;
IDWriteTextFormat *g_label, *g_search, *g_hint;
HHOOK g_hook;
bool g_winDown, g_combo;

float Px(float v) { return v * g_dpi; }
void FreeShot();
void QueueIcons();
void MakeBlur(ID2D1DeviceContext* dc, int w, int h);

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.winKey = s.Bool(L"Launchpad.ReplaceWinKey", true);
    g_cfg.icon = std::clamp(s.Int(L"Launchpad.IconSize", 84), 48, 128);
    g_cfg.cols = std::clamp(s.Int(L"Launchpad.Columns", 7), 4, 10);
    g_cfg.rows = std::clamp(s.Int(L"Launchpad.Rows", 4), 2, 6);
}

void Spring(float& x, float& v, float target, float omega, float dt) {
    // exact solution of the critically damped spring over dt: the same motion at 30, 60 or 144 frames a second
    float d = x - target, c = v + omega * d, e = std::exp(-omega * dt);
    x = target + (d + c * dt) * e;
    v = (v - omega * c * dt) * e;
    if (std::fabs(x - target) < 0.0015f && std::fabs(v) < 0.02f) { x = target; v = 0.f; }
}

std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }

std::wstring Rot13(std::wstring s) {
    for (auto& c : s) {
        if (c >= L'a' && c <= L'z') c = (wchar_t)((c - L'a' + 13) % 26 + L'a');
        else if (c >= L'A' && c <= L'Z') c = (wchar_t)((c - L'A' + 13) % 26 + L'A');
    }
    return s;
}

// How often each app has been used, from the usage counters Windows keeps (UserAssist, names are ROT13).
std::map<std::wstring, double> LoadUsage() {
    std::map<std::wstring, double> out;
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist", 0, KEY_READ, &root) != ERROR_SUCCESS) return out;
    wchar_t sub[128];
    for (DWORD i = 0; RegEnumKeyW(root, i, sub, 128) == ERROR_SUCCESS; i++) {
        HKEY k;
        if (RegOpenKeyExW(root, (std::wstring(sub) + L"\\Count").c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        wchar_t name[1024]; BYTE data[128];
        for (DWORD j = 0;; j++) {
            DWORD nl = 1024, dl = sizeof(data), type;
            LONG r = RegEnumValueW(k, j, name, &nl, nullptr, &type, data, &dl);
            if (r == ERROR_MORE_DATA) continue;
            if (r != ERROR_SUCCESS) break;
            if (dl < 16) continue;
            DWORD run = *(DWORD*)(data + 4), focus = *(DWORD*)(data + 8);
            double& s = out[Lower(Rot13(name))];
            s = std::max(s, run + focus / 1800000.0);   // a launch, or half an hour in front of the window
        }
        RegCloseKey(k);
    }
    RegCloseKey(root);
    return out;
}

// the real .exe behind a list entry (plain path, or {known folder GUID}\relative path); empty for Store apps
std::wstring ExePath(const std::wstring& parse) {
    std::wstring r;
    if (parse.size() > 2 && parse[1] == L':' && parse[2] == L'\\') r = parse;
    else if (!parse.empty() && parse[0] == L'{') {
        size_t e = parse.find(L'}'); GUID g;
        if (e != std::wstring::npos && SUCCEEDED(CLSIDFromString(parse.substr(0, e + 1).c_str(), &g))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(g, 0, nullptr, &p)) && p) { r = std::wstring(p) + parse.substr(e + 1); CoTaskMemFree(p); }
        }
    }
    if (r.size() < 5 || _wcsicmp(r.c_str() + r.size() - 4, L".exe") != 0 || GetFileAttributesW(r.c_str()) == INVALID_FILE_ATTRIBUTES) return L"";
    return r;
}

// ---- what you really use: Windows' own counters (UserAssist) have been frozen for months on this PC, so the Launchpad keeps its own ----
struct Use { int runs = 0; long long sec = 0; ULONGLONG last = 0; };   // last: FILETIME of the latest use
std::map<std::wstring, Use> g_use;     // key: lower-case AppUserModelID, or "exe:<name>"
bool g_useDirty = false; ULONGLONG g_useSaved = 0; int g_useVer = 0, g_rankVer = -1;
HWINEVENTHOOK g_fgHook = nullptr; std::wstring g_fgKey; ULONGLONG g_fgSince = 0; std::set<HWND> g_counted;

ULONGLONG NowFt() { FILETIME f; GetSystemTimeAsFileTime(&f); return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }
std::wstring Stem(const std::wstring& path) {
    size_t s = path.find_last_of(L"\\/"); std::wstring n = Lower(path.substr(s == std::wstring::npos ? 0 : s + 1));
    if (n.size() > 4 && n.compare(n.size() - 4, 4, L".exe") == 0) n.resize(n.size() - 4);
    return n;
}
std::wstring NoSpace(std::wstring s) { s.erase(std::remove(s.begin(), s.end(), L' '), s.end()); return s; }
std::wstring UseFile() { return wh::Root() + L"\\cache\\app-usage.txt"; }

void LoadUse() {
    HANDLE h = CreateFileW(UseFile().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = GetFileSize(h, nullptr), got = 0; std::string d(n, 0);
    if (n && ReadFile(h, &d[0], n, &got, nullptr)) {
        std::wstring w(MultiByteToWideChar(CP_UTF8, 0, d.data(), (int)got, nullptr, 0), 0);
        MultiByteToWideChar(CP_UTF8, 0, d.data(), (int)got, &w[0], (int)w.size());
        for (size_t a = 0; a < w.size();) {
            size_t e = w.find(L'\n', a); if (e == std::wstring::npos) e = w.size();
            std::wstring ln = w.substr(a, e - a); a = e + 1;
            size_t t1 = ln.find(L'\t'), t2 = t1 == std::wstring::npos ? t1 : ln.find(L'\t', t1 + 1), t3 = t2 == std::wstring::npos ? t2 : ln.find(L'\t', t2 + 1), t4 = t3 == std::wstring::npos ? t3 : ln.find(L'\t', t3 + 1);
            if (t4 == std::wstring::npos || ln[0] != L'U') continue;
            Use u; u.runs = _wtoi(ln.c_str() + t2 + 1); u.sec = _wtoi64(ln.c_str() + t3 + 1); u.last = _wcstoui64(ln.c_str() + t4 + 1, nullptr, 10);
            g_use[ln.substr(t1 + 1, t2 - t1 - 1)] = u;
        }
    }
    CloseHandle(h);
}

void SaveUse() {
    std::wstring o; wchar_t b[96];
    for (auto& kv : g_use) { swprintf(b, 96, L"\t%d\t%lld\t%llu\n", kv.second.runs, kv.second.sec, kv.second.last); o += L"U\t" + kv.first + b; }
    std::string u8(WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), &u8[0], (int)u8.size(), nullptr, nullptr);
    CreateDirectoryW((wh::Root() + L"\\cache").c_str(), nullptr);
    HANDLE h = CreateFileW(UseFile().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(h, u8.data(), (DWORD)u8.size(), &n, nullptr); CloseHandle(h); }
    g_useDirty = false; g_useSaved = gfx::Ms();
}

std::wstring FgKey(HWND h) {
    wchar_t cls[64] = {}; GetClassNameW(h, cls, 64);
    static const wchar_t* skip[] = { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW", L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow", L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow", L"ForegroundStaging" };
    if (!wcsncmp(cls, L"whlite_", 7)) return L"";
    for (auto* s : skip) if (!wcscmp(cls, s)) return L"";
    static auto getStore = (HRESULT(WINAPI*)(HWND, REFIID, void**))GetProcAddress(GetModuleHandleW(L"shell32.dll"), "SHGetPropertyStoreForWindow");
    static const PROPERTYKEY kAumid = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5 };
    if (getStore) {
        IPropertyStore* ps = nullptr; std::wstring key;
        if (SUCCEEDED(getStore(h, IID_PPV_ARGS(&ps))) && ps) {
            PROPVARIANT pv; PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(kAumid, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal && *pv.pwszVal) key = Lower(pv.pwszVal);
            PropVariantClear(&pv); ps->Release();
        }
        if (!key.empty()) return key;
    }
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!p) return L"";
    wchar_t path[MAX_PATH]; DWORD n = MAX_PATH; bool ok = QueryFullProcessImageNameW(p, 0, path, &n); CloseHandle(p);
    if (!ok) return L"";
    std::wstring st = Stem(path);
    if (st == L"applicationframehost" || st == L"searchhost" || st == L"startmenuexperiencehost" || st == L"shellexperiencehost" || st == L"lockapp" || st == L"logonui") return L"";
    return L"exe:" + Lower(path);   // the full path: x86 and x64 PowerShell are different apps
}

void CALLBACK FgProc(HWINEVENTHOOK, DWORD, HWND h, LONG idObj, LONG, DWORD, DWORD) {
    if (!h || idObj != OBJID_WINDOW) return;
    ULONGLONG now = gfx::Ms();
    if (!g_fgKey.empty() && g_fgSince) {   // time in front for the window we are leaving
        long long s = (long long)((now - g_fgSince) / 1000); if (s > 1800) s = 1800;   // an hour in front of an idle window is not use
        Use& u = g_use[g_fgKey]; u.sec += s; u.last = NowFt(); g_useDirty = true;
    }
    g_fgKey = FgKey(h); g_fgSince = now;
    if (!g_fgKey.empty() && !g_counted.count(h)) {   // a window seen for the first time counts as one use
        if (g_counted.size() > 512) g_counted.clear();
        g_counted.insert(h);
        Use& u = g_use[g_fgKey]; u.runs++; u.last = NowFt(); g_useDirty = true; g_useVer++;
    }
    if (g_useDirty && now - g_useSaved > 120000) SaveUse();
}

std::wstring DosPath(const std::wstring& dev) {   // \Device\HarddiskVolume3\x -> C:\x
    if (dev.rfind(L"\\Device\\", 0) != 0) return dev;
    for (wchar_t d = L'A'; d <= L'Z'; d++) {
        wchar_t drv[3] = { d, L':', 0 }, tgt[260];
        static auto qdd = (DWORD(WINAPI*)(LPCWSTR, LPWSTR, DWORD))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryDosDeviceW");
        if (qdd && qdd(drv, tgt, 260)) { size_t n = wcslen(tgt); if (dev.size() > n && dev.compare(0, n, tgt) == 0 && dev[n] == L'\\') return std::wstring(drv) + dev.substr(n); }
    }
    return dev;
}

// last start time per program from the Background Activity Moderator (needs administrator rights, which this tool has)
std::map<std::wstring, ULONGLONG> LoadBam() {
    std::map<std::wstring, ULONGLONG> out; HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\bam\\State\\UserSettings", 0, KEY_READ, &root) != ERROR_SUCCESS) return out;
    wchar_t sid[128];
    for (DWORD i = 0; RegEnumKeyW(root, i, sid, 128) == ERROR_SUCCESS; i++) {
        HKEY k; if (RegOpenKeyExW(root, sid, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        wchar_t name[1024]; BYTE data[64];
        for (DWORD j = 0;; j++) {
            DWORD nl = 1024, dl = sizeof(data), type; LONG r = RegEnumValueW(k, j, name, &nl, nullptr, &type, data, &dl);
            if (r == ERROR_MORE_DATA) continue;
            if (r != ERROR_SUCCESS) break;
            if (type != REG_BINARY || dl < 8) continue;
            ULONGLONG ft = *(ULONGLONG*)data; ULONGLONG& s = out[Lower(DosPath(name))]; s = std::max(s, ft);
        }
        RegCloseKey(k);
    }
    RegCloseKey(root);
    return out;
}

std::vector<std::wstring> PinnedNames() {   // parse names of pinned apps, in order
    std::vector<std::wstring> v;
    std::wstring s = wh::S().Str(L"Launchpad.PinnedApps", L"");
    size_t a = 0;
    while (a < s.size()) { size_t b = s.find(L'|', a); if (b == std::wstring::npos) b = s.size(); if (b > a) v.push_back(s.substr(a, b - a)); a = b + 1; }
    return v;
}

// Folders live in one setting: name~item|item|item^name~item|item  (no characters that can occur in an app id)
void LoadFolders() {
    g_folders.clear();
    std::wstring s = wh::S().Str(L"Launchpad.Folders", L"");
    for (size_t a = 0; a < s.size();) {
        size_t b = s.find(L'^', a); if (b == std::wstring::npos) b = s.size();
        std::wstring f = s.substr(a, b - a); a = b + 1;
        size_t n = f.find(L'~'); if (n == std::wstring::npos || n == 0) continue;
        Folder fo; fo.name = f.substr(0, n);
        for (size_t c = n + 1; c < f.size();) { size_t d = f.find(L'|', c); if (d == std::wstring::npos) d = f.size(); if (d > c) fo.items.push_back(f.substr(c, d - c)); c = d + 1; }
        g_folders.push_back(std::move(fo));
    }
}
void SaveFolders() {
    std::wstring s;
    for (auto& f : g_folders) { if (!s.empty()) s += L'^'; s += f.name + L'~'; for (auto& i : f.items) s += i + L'|'; }
    wh::S().SetStr(L"Launchpad.Folders", s.empty() ? L"|" : s);
}
void SetPins(const std::vector<std::wstring>& v) { std::wstring j; for (auto& s : v) j += s + L"|"; wh::S().SetStr(L"Launchpad.PinnedApps", j.empty() ? L"|" : j); }

// Order: apps you pinned yourself, then everything you actually use (most used first), then the handy everyday apps, then the rest A to Z.
static const wchar_t* kHandy[] = { L"microsoft edge", L"google chrome", L"firefox", L"file explorer", L"verkenner", L"verkenner", L"settings", L"instellingen", L"terminal", L"windows terminal", L"calculator", L"rekenmachine",
    L"notepad", L"kladblok", L"snipping tool", L"knipprogramma", L"task manager", L"taakbeheer", L"paint", L"spotify", L"discord", L"word", L"excel", L"powerpoint", L"outlook", L"teams", L"onenote", L"foto", L"photos",
    L"camera", L"clock", L"klok", L"agenda", L"calendar", L"mail", L"microsoft store", L"visual studio code", L"steam", L"whatsapp", L"vlc", L"obs studio" };

bool IsDoc(const std::wstring& parse, const std::wstring& lname) {
    static const wchar_t* ext[] = { L"pdf", L"txt", L"rtf", L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"chm", L"htm", L"html", L"mht", L"url", L"xml", L"md", L"log", L"ini", L"hlp", L"json", L"csv", L"odt", L"lnk" };
    auto has = [&](const std::wstring& s) {
        size_t d = s.rfind(L'.'); if (d == std::wstring::npos || d + 1 >= s.size() || s.size() - d > 6) return false;
        std::wstring e = Lower(s.substr(d + 1)); if (e.find_first_of(L"\\/!") != std::wstring::npos) return false;
        for (auto* x : ext) if (e == x) return true;
        return false;
    };
    return parse.find(L'!') == std::wstring::npos && (has(parse) || has(lname));
}

// apps pinned to the taskbar: what you chose yourself counts as used
std::vector<std::wstring> TaskbarPins() {
    std::vector<std::wstring> v; wchar_t ap[MAX_PATH];
    if (!GetEnvironmentVariableW(L"APPDATA", ap, MAX_PATH)) return v;
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((std::wstring(ap) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\*.lnk").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return v;
    do { std::wstring n = Lower(fd.cFileName); if (n.size() > 4) n.resize(n.size() - 4); v.push_back(n); } while (FindNextFileW(h, &fd));
    FindClose(h); return v;
}

// helpers, variants and admin tools: found by searching, not in the grid (unless you use or pin them)
bool IsNoise(const std::wstring& parse, const std::wstring& lname) {
    std::wstring p = Lower(parse);
    static const wchar_t* path[] = { L"\\bin\\", L"\\windows kits\\", L"\\administrative tools\\", L"\\documentation\\", L"\\samples\\" };
    for (auto* s : path) if (p.find(s) != std::wstring::npos) return true;
    static const wchar_t* name[] = { L"tutorial", L"unload kernel", L"application verifier", L"developer command prompt", L"developer powershell", L"debuggable package", L"add-in manager", L"design assistant",
        L"multi-sheet plot", L"project editor", L"property mapping", L"style library", L"resource transfer", L"reset utility", L"read-only mode", L"python 3", L"idle (python", L"git bash", L"git cmd", L"git gui", L"git faq",
        L"blend for visual studio", L"component services", L"computerbeheer", L"computer management", L"event viewer", L"logboek", L"broncontrole", L"geheugendiagnose", L"memory diagnostic", L"systeemconfiguratie",
        L"system configuration", L"systeeminformatie", L"system information", L"afdrukbeheer", L"print management", L"prestatiemeter", L"performance monitor", L"resource monitor", L"odbc", L"iscsi", L"herstelstation",
        L"recovery drive", L"windows tools", L"windows-hulpprogramma", L"aan de slag", L"get started", L"sample ", L"tools for ", L"documentation", L"documentatie", L"(32-bit)", L"(x86)", L"ise (x86)", L"app manager", L"feedback", L"reset settings", L"energy star", L"pc privacy", L"hardware diagnostics", L"hulp vragen", L"klikken om te doen", L"telemetry log", L"recording manager", L"spreadsheet compare",
        L"language preferences", L"stappenbeschrijving", L"opdrachtenpalet", L"speciale tekens", L"supplier content", L"safe exam", L"seb configuration", L"on the web", L"microsoft news", L"mixed reality", L"live-ondertitels", L"spraaktoegang",
        L"schermtoetsenbord", L"defragmenteren", L"skype for business", L"people", L"family", L"files" };
    for (auto* s : name) if (lname.find(s) != std::wstring::npos) return true;
    return false;
}

bool IsJunk(const std::wstring& n) {
    static const wchar_t* bad[] = { L"uninstall", L"deinstall", L"verwijder", L"readme", L"release notes", L"documentation", L"documentatie", L"license", L"licentie", L"manual", L"handleiding", L"website", L"eula", L" help", L"help ", L"support", L"updater", L"update service" };
    for (auto* b : bad) if (n.find(b) != std::wstring::npos) return true;
    return n == L"help";
}

void Rank() {
    std::sort(g_all.begin(), g_all.end(), [](const App& a, const App& b) { return a.lname < b.lname; });
    for (size_t i = g_all.size(); i-- > 0;) if (g_all[i].folder) { if (g_all[i].d2d) g_all[i].d2d->Release(); if (g_all[i].lay) g_all[i].lay->Release(); g_all.erase(g_all.begin() + i); }
    for (auto& a : g_all) a.inFolder = -1;
    for (size_t k = 0; k < g_folders.size(); k++) for (auto& it : g_folders[k].items) for (auto& a : g_all) if (!a.file && a.parse == it) { a.inFolder = (int)k; break; }
    for (size_t k = 0; k < g_folders.size(); k++) { App x; x.folder = true; x.inFolder = (int)k; x.name = g_folders[k].name; x.lname = Lower(x.name); x.parse = L"folder:" + x.name; x.exeTried = true; g_all.push_back(std::move(x)); }
    if (wh::S().Int(L"Launchpad.Ranking", 0) < 2) { wh::S().SetStr(L"Launchpad.PinnedApps", L"|"); wh::S().SetInt(L"Launchpad.Ranking", 2); }   // old automatic taskbar pins are dropped once
    auto pins = PinnedNames();
    std::wstring hid = L"|" + Lower(wh::S().Str(L"Launchpad.Hidden", L"")), nof = L"|" + Lower(wh::S().Str(L"Launchpad.NotFavorite", L""));
    static std::vector<std::wstring> tbPins; static ULONGLONG pinTick = 0;
    if (!pinTick || gfx::Ms() - pinTick > 60000) { tbPins = TaskbarPins(); pinTick = gfx::Ms(); }
    struct BamE { std::wstring path, stem; ULONGLONG ft; };
    static std::map<std::wstring, double> ua; static std::map<std::wstring, ULONGLONG> bam; static std::vector<BamE> bamList; static ULONGLONG cacheTick = 0;
    if (!cacheTick || gfx::Ms() - cacheTick > 300000) {
        ua = LoadUsage(); bam = LoadBam(); cacheTick = gfx::Ms();
        bamList.clear(); for (auto& kv : bam) bamList.push_back({ kv.first, Stem(kv.first), kv.second });
    }   // registry reads are slow: not on every opening
    ULONGLONG now = NowFt();
    auto daysSince = [&](ULONGLONG ft) { return ft && ft < now ? (double)(now - ft) / 864000000000.0 : 9999.0; };
    for (auto& a : g_all) {
        if (a.folder) {   // a folder is only ever where you put it
            a.group = 2; a.pinIdx = 0; a.score = 0; a.junk = a.doc = a.hidden = a.nofav = false;
            for (size_t i = 0; i < pins.size(); i++) if (pins[i] == a.parse) { a.group = 0; a.pinIdx = (int)i; }
            continue;
        }
        a.group = 2; a.pinIdx = 0; a.junk = IsJunk(a.lname) || IsNoise(a.parse, a.lname); a.doc = IsDoc(a.parse, a.lname); a.hidden = hid.find(L"|" + Lower(a.parse) + L"|") != std::wstring::npos; a.nofav = nof.find(L"|" + Lower(a.parse) + L"|") != std::wstring::npos;
        if (!a.exeTried) { a.exe = Lower(ExePath(a.parse)); a.exeTried = true; }
        const std::wstring& ep = a.exe;
        std::vector<std::wstring> keys = { Lower(a.parse) };
        if (!ep.empty()) keys.push_back(L"exe:" + ep);   // exact file, so the x86 and x64 PowerShell stay apart
        double own = 0, recent = 0, old = 0;
        auto ownOf = [&](const Use& u) { return (u.runs * 3.0 + u.sec / 600.0) * (0.3 + 0.7 / (1.0 + daysSince(u.last) / 14.0)); };
        for (auto& k : keys) {
            auto f = g_use.find(k);
            if (f != g_use.end()) own = std::max(own, ownOf(f->second));
            auto u = ua.find(k); if (u != ua.end()) old = std::max(old, u->second * 0.25);
        }
        if (ep.empty()) {   // Store apps and shortcuts without a file: the window was recorded under its program path
            std::wstring pl = Lower(a.parse), pkg = pl.find(L'!') != std::wstring::npos ? pl.substr(0, pl.find(L'_')) : L"";
            std::wstring needle = pkg.empty() ? L"" : L"\\windowsapps\\" + pkg + L"_", ns = NoSpace(a.lname);
            for (auto& kv : g_use) {
                if (kv.first.rfind(L"exe:", 0) != 0) continue;
                if ((!needle.empty() && kv.first.find(needle) != std::wstring::npos) || (needle.empty() && ns.size() > 2 && Stem(kv.first.substr(4)) == ns)) own = std::max(own, ownOf(kv.second));
            }
        }
        auto recency = [&](ULONGLONG ft) { double d = daysSince(ft); if (d < 90) recent = std::max(recent, 25.0 / (1.0 + d / 7.0)); };
        if (!ep.empty()) {
            auto b = bam.find(ep); if (b != bam.end()) recency(b->second);
            size_t sl = ep.find_last_of(L'\\'); std::wstring dir = sl == std::wstring::npos ? L"" : ep.substr(0, sl + 1);   // launchers start another program in the same folder (blender-launcher -> blender)
            if (!a.junk && dir.size() > 12 && dir.find(L"\\windows\\") == std::wstring::npos) for (auto& e : bamList) if (e.path.compare(0, dir.size(), dir) == 0) recency(e.ft);
        }
        else {   // Store apps (package folder) and shortcuts without a resolvable file: match on the package name or on the program name
            std::wstring pl = Lower(a.parse); std::wstring pkg = pl.find(L'!') != std::wstring::npos ? pl.substr(0, pl.find(L'_')) : L"";
            std::wstring needle = pkg.empty() ? L"" : L"\\windowsapps\\" + pkg + L"_", ns = NoSpace(a.lname);
            for (auto& e : bamList) if ((!needle.empty() && e.path.find(needle) != std::wstring::npos) || (needle.empty() && ns.size() > 2 && e.stem == ns)) recency(e.ft);
        }
        double pin = 0;
        for (auto& n : tbPins) if (n == a.lname) { pin = 60; break; }
        bool real = own > 0 || recent > 0 || pin > 0;
        double s = own + recent + old + pin;
        if (s < 1.0) for (size_t i = 0; i < sizeof(kHandy) / sizeof(kHandy[0]); i++) if (a.lname == kHandy[i] || a.lname.rfind(kHandy[i], 0) == 0) { s = std::max(s, 1.0 + (40 - (int)i) * 0.01); break; }
        a.score = (int)(s * 100);
        if (a.score > 0 && !a.doc && (!a.junk || real) && !a.nofav) a.group = 1;   // nofav: stays in All apps, leaves Most used
        for (size_t i = 0; i < pins.size(); i++) if (pins[i] == a.parse) { a.group = 0; a.pinIdx = (int)i; }
    }
    {   // "X (64-bit)", "X (32-bit)" and "X": one app, the one you use most stays
        auto base = [](const std::wstring& n) { size_t p = n.find(L" ("); std::wstring b = p == std::wstring::npos ? n : n.substr(0, p); while (!b.empty() && b.back() == L' ') b.pop_back(); return b; };
        std::map<std::wstring, int> best;
        for (int i = 0; i < (int)g_all.size(); i++) { if (g_all[i].group == 0 || g_all[i].folder) continue; auto& b = best[base(g_all[i].lname)]; if (!b || g_all[i].score > g_all[b - 1].score) b = i + 1; }
        for (int i = 0; i < (int)g_all.size(); i++) { App& a = g_all[i]; if (a.group == 0 || a.folder) continue; int w = best[base(a.lname)] - 1; if (w != i && g_all[w].group >= 1 && !a.file) { a.junk = true; if (a.group == 1 && a.score <= g_all[w].score) a.group = 2; } }
    }
    std::stable_sort(g_all.begin(), g_all.end(), [](const App& a, const App& b) {
        if (a.group != b.group) return a.group < b.group;
        if (a.group == 0) return a.pinIdx < b.pinIdx;
        if (a.group == 1) return a.score > b.score;
        return a.junk < b.junk;   // the rest A to Z, uninstallers and help files at the very end
    });
    g_rankVer = g_useVer;
    if (wh::S().Int(L"Launchpad.Debug", 0)) {   // Launchpad.Debug=1 in settings\mac-launchpad.txt writes the order to cache\rank-debug.txt
        std::wstring o; for (size_t i = 0; i < g_all.size(); i++) o += std::to_wstring(i + 1) + L"\tg" + std::to_wstring(g_all[i].group) + L"\ts" + std::to_wstring(g_all[i].score) + (g_all[i].doc ? L"\tDOC" : L"\t") + (g_all[i].junk ? L"\tNOISE" : L"\t") + (g_all[i].hidden ? L"\tHIDDEN" : L"\t") + L"\t" + g_all[i].name + L"\n";
        std::string u8(WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), nullptr, 0, nullptr, nullptr), 0); WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), &u8[0], (int)u8.size(), nullptr, nullptr);
        HANDLE f = CreateFileW((wh::Root() + L"\\cache\\rank-debug.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, u8.data(), (DWORD)u8.size(), &w, nullptr); CloseHandle(f); }
    }
}

// ---- programs that are not in the Start menu: file name search ----------------------------------------------------------------
std::wstring PrettyName(const std::wstring& path) {
    size_t s = path.find_last_of(L'\\'); std::wstring n = path.substr(s == std::wstring::npos ? 0 : s + 1);
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".exe") == 0) n.resize(n.size() - 4);
    bool up = true;
    for (auto& c : n) { if (c == L'-' || c == L'_') c = L' '; if (up) c = towupper(c); up = c == L' '; }
    return n;
}

constexpr UINT WM_FOUND = WM_APP + 12;
std::atomic<int> g_scanGen{ 0 };
CRITICAL_SECTION g_hitCs;
std::vector<std::wstring> g_hits;

void ScanDir(const std::wstring& dir, const std::wstring& q, int depth, std::vector<std::wstring>& out, int gen, ULONGLONG until) {
    if (gen != g_scanGen || out.size() >= 24 || gfx::Ms() > until) return;
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> subs;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth > 0 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && n != L"node_modules" && n != L".git" && n != L"WinSxS") subs.push_back(dir + L"\\" + n); continue; }
        std::wstring l = Lower(n);
        if (l.size() > 4 && l.compare(l.size() - 4, 4, L".exe") == 0 && l.find(q) != std::wstring::npos && l.find(L"unins") == std::wstring::npos && l.find(L"crash") == std::wstring::npos && l.find(L"setup") == std::wstring::npos && l.find(L"installer") == std::wstring::npos) out.push_back(dir + L"\\" + n);
    } while (FindNextFileW(h, &fd) && out.size() < 24);
    FindClose(h);
    for (auto& s : subs) ScanDir(s, q, depth - 1, out, gen, until);
}

DWORD WINAPI ScanThread(LPVOID arg) {
    auto* a = (std::pair<int, std::wstring>*)arg;
    int gen = a->first; std::wstring q = a->second; delete a;
    std::vector<std::wstring> out;
    ULONGLONG until = gfx::Ms() + 1500;
    wchar_t env[MAX_PATH];
    auto root = [&](const wchar_t* var, const wchar_t* sub, int depth) {
        if (!GetEnvironmentVariableW(var, env, MAX_PATH)) return;
        ScanDir(std::wstring(env) + sub, q, depth, out, gen, until);
    };
    root(L"USERPROFILE", L"\\Desktop", 3); root(L"USERPROFILE", L"\\Downloads", 4); root(L"LOCALAPPDATA", L"\\Programs", 3);
    root(L"ProgramFiles", L"", 3); root(L"ProgramFiles(x86)", L"", 3); root(L"USERPROFILE", L"\\Documents", 2);
    if (gen == g_scanGen) { EnterCriticalSection(&g_hitCs); g_hits = out; LeaveCriticalSection(&g_hitCs); PostMessageW(g_win, WM_FOUND, gen, 0); }
    return 0;
}

void StartScan() {
    int gen = ++g_scanGen;
    if (g_query.size() < 3) return;
    HANDLE t = CreateThread(nullptr, 0, ScanThread, new std::pair<int, std::wstring>(gen, Lower(g_query)), 0, nullptr);
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t); }
}

// the app list is kept on disk: right after a start or an update the grid is there at once, the real list is refreshed in the background
std::wstring ListFile() { return wh::Root() + L"\\cache\\app-list.txt"; }
void SaveAppList() {
    std::wstring o; for (auto& a : g_all) if (!a.file && !a.folder) o += a.name + L"\t" + a.parse + L"\n";
    std::string u8(WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), &u8[0], (int)u8.size(), nullptr, nullptr);
    CreateDirectoryW((wh::Root() + L"\\cache").c_str(), nullptr);
    HANDLE h = CreateFileW(ListFile().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(h, u8.data(), (DWORD)u8.size(), &n, nullptr); CloseHandle(h); }
}
bool LoadAppList() {
    HANDLE h = CreateFileW(ListFile().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(h, nullptr), got = 0; std::string d(n, 0);
    bool ok = n && ReadFile(h, &d[0], n, &got, nullptr) && got;
    CloseHandle(h);
    if (!ok) return false;
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, d.data(), (int)got, nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, d.data(), (int)got, &w[0], (int)w.size());
    for (size_t a = 0; a < w.size();) {
        size_t e = w.find(L'\n', a); if (e == std::wstring::npos) e = w.size();
        std::wstring ln = w.substr(a, e - a); a = e + 1;
        size_t tb = ln.find(L'\t'); if (tb == std::wstring::npos || tb == 0) continue;
        App x; x.name = ln.substr(0, tb); x.lname = Lower(x.name); x.parse = ln.substr(tb + 1); g_all.push_back(std::move(x));
    }
    if (g_all.empty()) return false;
    Rank(); QueueIcons();
    g_listed = true; g_listTick = gfx::Ms() - 600000;   // stale on purpose: refreshed shortly after start
    return true;
}

// ---- app list ---------------------------------------------------------------------------------------------------------
void ListApps() {
    for (auto& a : g_all) { if (a.d2d) a.d2d->Release(); if (a.lay) a.lay->Release(); }
    g_all.clear();
    IShellItem* root = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&root)))) {
        IEnumShellItems* en = nullptr;
        if (SUCCEEDED(root->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&en)))) {
            IShellItem* it = nullptr;
            while (en->Next(1, &it, nullptr) == S_OK) {
                PWSTR n = nullptr, pp = nullptr;
                if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &n)) && SUCCEEDED(it->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &pp)) && n && pp && *n) {
                    App a; a.name = n; a.lname = Lower(n); a.parse = pp;
                    g_all.push_back(std::move(a));
                }
                if (n) CoTaskMemFree(n);
                if (pp) CoTaskMemFree(pp);
                it->Release();
            }
            en->Release();
        }
        root->Release();
    }
    {   // programs the user added by hand (search result > "Toevoegen aan Launchpad")
        std::wstring s = wh::S().Str(L"Launchpad.ExtraApps", L"");
        for (size_t a0 = 0; a0 < s.size();) {
            size_t b0 = s.find(L'|', a0); if (b0 == std::wstring::npos) b0 = s.size();
            std::wstring pth = s.substr(a0, b0 - a0); a0 = b0 + 1;
            if (pth.empty() || GetFileAttributesW(pth.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            bool dup = false; for (auto& e : g_all) if (Lower(e.parse) == Lower(pth)) dup = true;
            if (dup) continue;
            App x; x.name = PrettyName(pth); x.lname = Lower(x.name); x.parse = pth; g_all.push_back(std::move(x));
        }
    }
    Rank();
    QueueIcons();
    g_listed = true; g_listTick = gfx::Ms();
    SaveAppList();
}

void StartScan();

void Filter(bool scan = true) {
    g_view.clear();
    std::wstring q = Lower(g_query);
    if (q.size() < 3) while (!g_all.empty() && g_all.back().file) { if (g_all.back().d2d) g_all.back().d2d->Release(); if (g_all.back().lay) g_all.back().lay->Release(); g_all.pop_back(); }
    bool all = wh::S().Int(L"Launchpad.ShowAll", 1) != 0;   // default: only what you pinned or use; the button next to the search field shows everything
    if (!all && q.empty()) { int n = 0; for (auto& a : g_all) if (!(a.file || a.doc || a.junk || a.hidden) && a.group <= 1) n++; if (n < 8) all = true; }   // nothing learned yet: do not show an empty grid
    for (size_t i = 0; i < g_all.size(); i++) {   // documents, uninstallers and hidden apps only show up when you search for them
        const App& a = g_all[i];
        if (q.empty() ? (a.folder || (!(a.file || a.hidden) && a.inFolder < 0 && (a.group <= 1 || !(a.doc || a.junk)) && (all || a.group <= 1))) : (!a.folder && a.lname.find(q) != std::wstring::npos)) g_view.push_back((int)i);
    }
    g_sel = 0; g_page = 0;
    if (scan) StartScan();
}

int PerPage() { return g_cfg.cols * g_cfg.rows; }
int Pages() { return std::max(1, ((int)g_view.size() + PerPage() - 1) / PerPage()); }

void Fonts() {
    for (auto* f : { &g_label, &g_search, &g_hint }) if (*f) { (*f)->Release(); *f = nullptr; }
    g_label = gfx::Font(L"Segoe UI Variable Text", Px(13.f), DWRITE_FONT_WEIGHT_MEDIUM);
    g_search = gfx::Font(L"Segoe UI Variable Text", Px(16.f), DWRITE_FONT_WEIGHT_NORMAL);
    g_hint = gfx::Font(L"Segoe UI Variable Text", Px(14.f), DWRITE_FONT_WEIGHT_NORMAL);
    for (auto* f : { &g_label, &g_search, &g_hint }) if (*f) {
        (*f)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ell = nullptr;
        if (SUCCEEDED(F().dw->CreateEllipsisTrimmingSign(*f, &ell))) { DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; (*f)->SetTrimming(&tr, ell); ell->Release(); }
    }
    g_label->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    g_label->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
}

// ---- layout -----------------------------------------------------------------------------------------------------------
struct Grid { float x0, y0, cw, ch; };
Grid GridGeo() {
    float W = (float)(g_mon.right - g_mon.left), H = (float)(g_mon.bottom - g_mon.top);
    float cw = std::min(Px(g_cfg.icon + 64.f), (W - Px(160.f)) / g_cfg.cols);
    float ch = Px(g_cfg.icon + 52.f);
    ch = std::min(ch, (H - Px(250.f)) / g_cfg.rows);
    return { (W - cw * g_cfg.cols) / 2.f, Px(130.f), cw, ch };
}

int CellAt(float x, float y) {
    if (g_openFolder >= 0) return -1;   // an open folder covers the grid
    Grid g = GridGeo();
    float W = (float)(g_mon.right - g_mon.left);
    float px = x - (0 - g_pageAnim + g_page) * W;   // only the settled page is clickable
    int c = (int)((px - g.x0) / g.cw), r = (int)((y - g.y0) / g.ch);
    if (px < g.x0 || y < g.y0 || c < 0 || c >= g_cfg.cols || r < 0 || r >= g_cfg.rows) return -1;
    int idx = g_page * PerPage() + r * g_cfg.cols + c;
    return idx < (int)g_view.size() ? idx : -1;
}

// ---- drawing ----------------------------------------------------------------------------------------------------------
// Extracting a shell icon takes milliseconds; doing that while a page slides in is what made scrolling stutter. A worker thread
// does it ahead of time (pinned apps first); drawing only looks the finished icon up.
CRITICAL_SECTION g_icCs;
std::map<std::wstring, IWICBitmap*> g_icons;   // while closed only those of the first page
std::vector<std::wstring> g_queue;
HANDLE g_icEvent, g_icThread;
std::atomic<bool> g_icStop{ false };
constexpr UINT WM_ICONS = WM_APP + 11;

DWORD WINAPI IconThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // shell icon handlers want an STA
    int sinceNotify = 0;
    while (!g_icStop) {
        std::wstring name;
        EnterCriticalSection(&g_icCs);
        if (!g_queue.empty()) { name = g_queue.front(); g_queue.erase(g_queue.begin()); }
        LeaveCriticalSection(&g_icCs);
        if (name.empty()) {
            if (sinceNotify) { PostMessageW(g_win, WM_ICONS, 0, 0); static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize"); if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }   // all icons loaded: give the scratch memory back
            sinceNotify = 0; WaitForSingleObject(g_icEvent, 3000); continue;
        }
        IWICBitmap* w = gfx::Neat(gfx::CachedShellIconWic(name.size() > 2 && name[1] == L':' ? name : L"shell:AppsFolder\\" + name, 128));
        EnterCriticalSection(&g_icCs); g_icons[name] = w; LeaveCriticalSection(&g_icCs);
        if (++sinceNotify >= 24) { PostMessageW(g_win, WM_ICONS, 0, 0); sinceNotify = 0; }
    }
    return 0;
}

void QueueIcons() {
    EnterCriticalSection(&g_icCs);
    g_queue.clear();
    for (auto& a : g_all) if (!a.folder && !g_icons.count(a.parse)) g_queue.push_back(a.parse);   // g_all is already in rank order
    LeaveCriticalSection(&g_icCs);
    SetEvent(g_icEvent);
}

ID2D1Bitmap* IconOf(ID2D1RenderTarget* rt, App& a) {
    if (a.d2d) return a.d2d;
    IWICBitmap* w = nullptr;
    EnterCriticalSection(&g_icCs);
    auto f = g_icons.find(a.parse);
    if (f != g_icons.end()) w = f->second;
    LeaveCriticalSection(&g_icCs);
    if (w) rt->CreateBitmapFromWicBitmap(w, &a.d2d);
    return a.d2d;
}

void DropLayouts() { for (auto& a : g_all) if (a.lay) { a.lay->Release(); a.lay = nullptr; } }

void Hide();
D2D1_POINT_2F PowerPos() { return { (float)(g_mon.right - g_mon.left) - Px(60.f), (float)(g_mon.bottom - g_mon.top) - Px(56.f) }; }

void PowerMenu(HWND h) {
    using MI = wh::MenuItem;
    POINT pt = { (LONG)(g_mon.left + PowerPos().x + Px(20.f)), (LONG)(g_mon.top + PowerPos().y - Px(24.f)) };
    int cmd = wh::ShowMenu(h, pt, { MI::Make(1, wh::Tr(L"Slaapstand"), L"\uE708"), MI::Make(2, wh::Tr(L"Afsluiten"), L"\uE7E8"), MI::Make(3, wh::Tr(L"Opnieuw opstarten"), L"\uE777"), MI::Sep(), MI::Make(4, wh::Tr(L"Vergrendelen"), L"\uE72E"), MI::Make(5, wh::Tr(L"Afmelden"), L"\uF3B1"), MI::Sep(), MI::Make(6, wh::Tr(L"whlite afsluiten"), L"\uE711", true) }, wh::MENU_ABOVE_RIGHT);
    if (!cmd) { g_swallowUntil = gfx::Ms() + 450; return; }
    Hide();
    switch (cmd) {
        case 1: SetSuspendState(FALSE, FALSE, FALSE); break;
        case 2: ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE); break;
        case 3: ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE); break;
        case 4: LockWorkStation(); break;
        case 5: ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/l", nullptr, SW_HIDE); break;
        case 6: if (HWND tr = FindWindowW(L"whlite_tray", nullptr)) PostMessageW(tr, WM_APP + 2, 5, 0); break;
    }
}

D2D1_RECT_F AllPill() {   // button right of the search field: all apps / most used
    float W = (float)(g_mon.right - g_mon.left), sw = Px(300.f), sx = (W - sw) / 2.f;
    return D2D1::RectF(sx + sw + Px(12.f), Px(56.f), sx + sw + Px(12.f) + Px(120.f), Px(56.f) + Px(36.f));
}
// ---- folders and dragging -----------------------------------------------------------------------------------------------
int FindIdx(const std::wstring& parse) { for (size_t i = 0; i < g_all.size(); i++) if (!g_all[i].folder && g_all[i].parse == parse) return (int)i; return -1; }
std::vector<int> FolderMembers(int fk) {
    std::vector<int> v;
    if (fk >= 0 && fk < (int)g_folders.size()) for (auto& it : g_folders[fk].items) { int i = FindIdx(it); if (i >= 0) v.push_back(i); }
    return v;
}
// while dragging, the other icons take the places they would have after the drop; the dragged one waits at the drop place
int DispSlot(int i) {
    if (!g_dragging || g_fDrag >= 0 || g_dropIdx < 0 || g_dragIdx < 0) return i;
    if (i == g_dragIdx) return g_dropIdx;
    int s = i > g_dragIdx ? i - 1 : i;
    return s >= g_dropIdx ? s + 1 : s;
}
void ResetSlots() { for (auto& a : g_all) { a.dslot = -1; a.ox = a.oy = 0; } g_animOff = false; }
void EndDrag() { g_press = g_dragging = false; g_dropIdx = g_folderTgt = g_candIdx = g_fDrag = -1; g_edgeT = 0; ResetSlots(); }

void StepSlots(float dt) {   // icons slide to their new place instead of jumping
    Grid gd = GridGeo(); int per = PerPage(), cols = g_cfg.cols; bool any = false;
    float k = 1.f - std::exp(-dt * 16.f);
    for (int i = 0; i < (int)g_view.size(); i++) {
        App& a = g_all[g_view[i]];
        if (g_dragging && g_fDrag < 0) {
            int s = DispSlot(i);
            if (a.dslot >= 0 && a.dslot != s && a.dslot / per == s / per) { a.ox += (float)((a.dslot % per) % cols - (s % per) % cols) * gd.cw; a.oy += (float)((a.dslot % per) / cols - (s % per) / cols) * gd.ch; }
            a.dslot = s;
        }
        if (a.ox != 0.f || a.oy != 0.f) {
            a.ox -= a.ox * k; a.oy -= a.oy * k;
            if (std::fabs(a.ox) < 0.5f) a.ox = 0.f; if (std::fabs(a.oy) < 0.5f) a.oy = 0.f;
            if (a.ox != 0.f || a.oy != 0.f) any = true;
        }
    }
    g_animOff = any;
}

// Where is the pointer while dragging: on the middle of another icon for a moment = make a folder, anywhere else = take that place.
void UpdateDrop(POINT pt) {
    int n = (int)g_view.size(); if (n == 0 || g_dragIdx < 0 || g_dragIdx >= n) return;
    Grid gd = GridGeo(); float W = (float)(g_mon.right - g_mon.left), iconS = Px((float)g_cfg.icon); int per = PerPage();
    float px = pt.x - (0 - g_pageAnim + g_page) * W, py = (float)pt.y;
    int c = std::clamp((int)std::floor((px - gd.x0) / gd.cw), 0, g_cfg.cols - 1), r = std::clamp((int)std::floor((py - gd.y0) / gd.ch), 0, g_cfg.rows - 1);
    int slot = std::clamp(g_page * per + r * g_cfg.cols + c, 0, n - 1);
    int occ = -1; for (int i = 0; i < n; i++) if (i != g_dragIdx && DispSlot(i) == slot) { occ = i; break; }
    bool canMerge = occ >= 0 && !g_all[g_view[g_dragIdx]].folder;
    float cx = gd.x0 + c * gd.cw + gd.cw / 2.f, cy = gd.y0 + r * gd.ch + Px(8.f) + iconS / 2.f;
    bool inGrid = px >= gd.x0 && px < gd.x0 + g_cfg.cols * gd.cw && py >= gd.y0 && py < gd.y0 + g_cfg.rows * gd.ch;
    ULONGLONG now = gfx::Ms();
    if (canMerge && inGrid && std::hypot(px - cx, py - cy) < iconS * 0.4f) {
        if (g_candIdx != occ) { g_candIdx = occ; g_candT = now; }
        g_folderTgt = now - g_candT >= 350 ? occ : -1;
    } else { g_candIdx = -1; g_folderTgt = -1; g_dropIdx = slot; }
}

struct FGeo { D2D1_RECT_F panel, title; float x0, y0; int cols, rows; };
FGeo FolderGeo(int n) {
    Grid g = GridGeo(); float W = (float)(g_mon.right - g_mon.left), H = (float)(g_mon.bottom - g_mon.top);
    FGeo f; f.cols = n <= 4 ? std::max(n, 2) : (n <= 8 ? 4 : 5); f.rows = std::max(1, (n + f.cols - 1) / f.cols);
    float pw = f.cols * g.cw + Px(64.f), ph = f.rows * g.ch + Px(110.f);
    float l = (W - pw) / 2.f, tp = std::max(Px(20.f), (H - ph) / 2.f - Px(10.f));
    f.panel = D2D1::RectF(l, tp, l + pw, tp + ph); f.title = D2D1::RectF(l + Px(60.f), tp + Px(18.f), l + pw - Px(60.f), tp + Px(60.f));
    f.x0 = l + Px(32.f); f.y0 = tp + Px(78.f);
    return f;
}
int FolderCellAt(float x, float y) {
    if (g_openFolder < 0) return -1;
    int n = (int)FolderMembers(g_openFolder).size(); if (!n) return -1;
    FGeo f = FolderGeo(n); Grid g = GridGeo();
    int c = (int)std::floor((x - f.x0) / g.cw), r = (int)std::floor((y - f.y0) / g.ch);
    if (x < f.x0 || y < f.y0 || c < 0 || c >= f.cols || r < 0 || r >= f.rows) return -1;
    int i = r * f.cols + c; return i < n ? i : -1;
}
bool InRect(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; }

void DrawFolderIcon(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, D2D1_RECT_F ir, int fk, float alpha, D2D1_COLOR_F fg) {
    float s = ir.right - ir.left;
    br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.20f * alpha));
    rt->FillRoundedRectangle({ ir, s * 0.22f, s * 0.22f }, br);
    if (fk < 0 || fk >= (int)g_folders.size()) return;
    float pad = s * 0.10f, cell = (s - 2 * pad) / 3.f, ic = cell * 0.84f; int shown = 0;
    for (auto& it : g_folders[fk].items) {
        if (shown >= 9) break;
        int ai = FindIdx(it); if (ai < 0) continue;
        float x = ir.left + pad + (shown % 3) * cell + (cell - ic) / 2.f, y = ir.top + pad + (shown / 3) * cell + (cell - ic) / 2.f; shown++;
        if (ID2D1Bitmap* bmp = IconOf(rt, g_all[ai])) rt->DrawBitmap(bmp, D2D1::RectF(x, y, x + ic, y + ic), alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
}

// one icon with its name, in the grid and in an open folder
void DrawCell(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, App& a, float cx, float top, D2D1_COLOR_F fg, float o, float ia, bool tgt) {
    Grid gd = GridGeo(); float iconS = Px((float)g_cfg.icon), is = iconS * (tgt ? 1.14f : 1.f);
    if (tgt) { br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.22f * o)); rt->FillRoundedRectangle({ D2D1::RectF(cx - gd.cw / 2.f + Px(6.f), top, cx + gd.cw / 2.f - Px(6.f), top + gd.ch - Px(4.f)), Px(14.f), Px(14.f) }, br); }
    D2D1_RECT_F ir = D2D1::RectF(cx - is / 2.f, top + Px(8.f) + (iconS - is) / 2.f, cx + is / 2.f, top + Px(8.f) + (iconS + is) / 2.f);
    if (a.folder) DrawFolderIcon(rt, br, ir, a.inFolder, o * ia, fg);
    else if (ID2D1Bitmap* bmp = IconOf(rt, a)) rt->DrawBitmap(bmp, ir, o * ia, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    else { br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.10f * o)); rt->FillRoundedRectangle({ ir, iconS * 0.22f, iconS * 0.22f }, br); }
    if (!a.lay) {
        F().dw->CreateTextLayout(a.name.c_str(), (UINT32)a.name.size(), g_label, gd.cw - Px(8.f), gd.ch, &a.lay);
        if (a.lay) a.lay->SetMaxHeight(Px(20.f));
    }
    br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.92f * o * (ia < 1.f ? 0.4f : 1.f)));
    if (a.lay) rt->DrawTextLayout(D2D1::Point2F(cx - gd.cw / 2.f + Px(4.f), top + Px(8.f) + iconS + Px(6.f)), a.lay, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Render() {
    if (!g_surf.W()) return;
    auto* rt = g_surf.Begin();
    if (!rt) return;
    float W = (float)(g_mon.right - g_mon.left), H = (float)(g_mon.bottom - g_mon.top);
    float o = std::clamp(g_open, 0.f, 1.f);
    float sc = 1.05f - 0.05f * o;
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(W / 2.f, H / 2.f)));
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br);

    ID2D1Bitmap* shot = g_behind.Bitmap(rt);
    if (shot) rt->DrawBitmap(shot, D2D1::RectF(0, 0, W, H), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    // tint over the blurred desktop
    float lum = g_behind.Lum(); br->SetColor(D2D1::ColorF(0.04f, 0.05f, 0.08f, (shot ? std::clamp(lum > 0.30f ? (lum - 0.30f) / (lum - 0.06f) : 0.f, 0.22f, 0.70f) : 0.86f) * o));   // the brighter the desktop, the more: white names must stay readable
    rt->FillRectangle(D2D1::RectF(-W, -H, 2 * W, 2 * H), br);
    D2D1_COLOR_F fg = D2D1::ColorF(1, 1, 1, 1);

    // search field
    float sw = Px(300.f), sh = Px(36.f), sx = (W - sw) / 2.f, sy = Px(56.f);
    br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.13f * o));
    rt->FillRoundedRectangle({ D2D1::RectF(sx, sy, sx + sw, sy + sh), sh / 2, sh / 2 }, br);
    g_search->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); g_search->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    g_hint->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); g_hint->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.55f * o));
    rt->DrawText(L"⌕", 1, g_hint, D2D1::RectF(sx + Px(14.f), sy, sx + Px(34.f), sy + sh), br);
    if (g_query.empty()) rt->DrawText(wh::Tr(L"Zoeken"), 6, g_hint, D2D1::RectF(sx + Px(38.f), sy, sx + sw, sy + sh), br);
    else { br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, o)); rt->DrawText(g_query.c_str(), (UINT32)g_query.size(), g_search, D2D1::RectF(sx + Px(38.f), sy, sx + sw - Px(12.f), sy + sh), br); }

    if (g_query.empty()) {   // all apps / most used
        D2D1_RECT_F pr = AllPill(); bool allOn = wh::S().Int(L"Launchpad.ShowAll", 1) != 0;
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.13f * o)); rt->FillRoundedRectangle({ pr, (pr.bottom - pr.top) / 2, (pr.bottom - pr.top) / 2 }, br);
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.8f * o));
        g_hint->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); g_hint->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const wchar_t* lbl = allOn ? wh::Tr(L"Meest gebruikt") : wh::Tr(L"Alle apps");
        rt->DrawText(lbl, (UINT32)wcslen(lbl), g_hint, pr, br);
        g_hint->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    // grid (all pages, sliding)
    Grid gd = GridGeo();
    float iconS = Px((float)g_cfg.icon);
    int per = PerPage();
    for (int idx = 0; idx < (int)g_view.size(); idx++) {
        int slot = DispSlot(idx), pg = slot / per, k = slot % per;
        if (pg < (int)std::floor(g_pageAnim) || pg > (int)std::ceil(g_pageAnim)) continue;
        App& a = g_all[g_view[idx]];
        float off = (pg - g_pageAnim) * W;
        int c = k % g_cfg.cols, r = k / g_cfg.cols;
        float cx = gd.x0 + c * gd.cw + gd.cw / 2.f + off + a.ox, top = gd.y0 + r * gd.ch + a.oy;
        if (idx == g_sel && !g_dragging) {
            br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.14f * o));
            rt->FillRoundedRectangle({ D2D1::RectF(cx - gd.cw / 2.f + Px(6.f), top, cx + gd.cw / 2.f - Px(6.f), top + gd.ch - Px(4.f)), Px(14.f), Px(14.f) }, br);
        }
        DrawCell(rt, br, a, cx, top, fg, o, g_dragging && idx == g_dragIdx ? 0.25f : 1.f, g_dragging && idx == g_folderTgt);
    }
    if (g_openFolder >= 0 && g_openFolder < (int)g_folders.size()) {   // open folder: a panel over the dimmed grid
        auto mem = FolderMembers(g_openFolder); FGeo fgm = FolderGeo((int)mem.size());
        br->SetColor(D2D1::ColorF(0, 0, 0, 0.38f * o)); rt->FillRectangle(D2D1::RectF(-W, -H, 2 * W, 2 * H), br);
        br->SetColor(D2D1::ColorF(0.10f, 0.11f, 0.15f, 0.72f * o));
        rt->FillRoundedRectangle({ fgm.panel, Px(30.f), Px(30.f) }, br);
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.10f * o)); rt->DrawRoundedRectangle({ fgm.panel, Px(30.f), Px(30.f) }, br, Px(1.f));
        if (g_rename) { br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.12f * o)); rt->FillRoundedRectangle({ fgm.title, Px(12.f), Px(12.f) }, br); }
        std::wstring ttl = g_rename ? g_rname + L"|" : g_folders[g_openFolder].name;
        g_search->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); g_search->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, o)); rt->DrawText(ttl.c_str(), (UINT32)ttl.size(), g_search, fgm.title, br);
        g_search->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        for (size_t i = 0; i < mem.size(); i++)
            DrawCell(rt, br, g_all[mem[i]], fgm.x0 + (i % fgm.cols) * gd.cw + gd.cw / 2.f, fgm.y0 + (i / fgm.cols) * gd.ch, fg, o, g_dragging && (int)i == g_fDrag ? 0.25f : 1.f, false);
    }
    {   // the icon under the pointer
        App* da = nullptr;
        if (g_dragging && g_fDrag < 0 && g_dragIdx >= 0 && g_dragIdx < (int)g_view.size()) da = &g_all[g_view[g_dragIdx]];
        else if (g_dragging && g_fDrag >= 0 && g_openFolder >= 0) { auto mem = FolderMembers(g_openFolder); if (g_fDrag < (int)mem.size()) da = &g_all[mem[g_fDrag]]; }
        if (da) {
            float s = iconS * 1.12f; D2D1_RECT_F dr = D2D1::RectF(g_dragPt.x - s / 2.f, g_dragPt.y - s / 2.f, g_dragPt.x + s / 2.f, g_dragPt.y + s / 2.f);
            if (da->folder) DrawFolderIcon(rt, br, dr, da->inFolder, 0.92f * o, fg);
            else if (ID2D1Bitmap* bmp = IconOf(rt, *da)) rt->DrawBitmap(bmp, dr, 0.92f * o, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
    }
    if (g_view.empty() && !g_query.empty()) {
        g_hint->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.6f * o));
        rt->DrawText(wh::Tr(L"Geen apps gevonden"), 18, g_hint, D2D1::RectF(0, H / 2 - Px(20.f), W, H / 2 + Px(20.f)), br);
    }
    // page dots
    int pages = Pages();
    if (pages > 1) for (int i = 0; i < pages; i++) {
        float dx = W / 2.f + (i - (pages - 1) / 2.f) * Px(18.f), dy = H - Px(50.f);
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, (i == g_page ? 0.85f : 0.28f) * o));
        rt->FillEllipse({ { dx, dy }, Px(4.f), Px(4.f) }, br);
    }
    {   // power button, like the Start menu has
        D2D1_POINT_2F c = PowerPos(); float r = Px(8.f);
        br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.13f * o));
        rt->FillEllipse({ c, Px(19.f), Px(19.f) }, br);
        ID2D1Factory* fac = nullptr; rt->GetFactory(&fac);
        ID2D1PathGeometry* pg = nullptr; ID2D1GeometrySink* sk = nullptr;
        ID2D1StrokeStyle* ss = nullptr;
        if (fac) {
            D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
            fac->CreateStrokeStyle(sp, nullptr, 0, &ss);
            if (SUCCEEDED(fac->CreatePathGeometry(&pg)) && SUCCEEDED(pg->Open(&sk))) {
                float dx = r * 0.64f, dy = r * 0.77f;
                sk->BeginFigure({ c.x + dx, c.y - dy }, D2D1_FIGURE_BEGIN_HOLLOW);
                sk->AddArc(D2D1::ArcSegment({ c.x - dx, c.y - dy }, { r, r }, 0.f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sk->EndFigure(D2D1_FIGURE_END_OPEN); sk->Close(); sk->Release();
                br->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.85f * o));
                rt->DrawGeometry(pg, br, Px(2.f), ss);
                rt->DrawLine({ c.x, c.y - r - Px(1.f) }, { c.x, c.y - Px(1.5f) }, br, Px(2.f), ss);
            }
            if (pg) pg->Release();
            if (ss) ss->Release();
            fac->Release();
        }
    }
    br->Release();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_surf.End();
}

void Kick() { if (!g_ticking) { g_ticking = true; timeBeginPeriod(1); PostMessageW(g_win, WM_FRAMEQ, 0, 0); } }   // each frame waits for the display inside Present, so the next one is posted right away: no timer jitter on top of vsync

void Frame() {
    ULONGLONG now = gfx::Ms();
    float dt = g_last ? std::min(0.04f, (now - g_last) / 1000.f) : 0.016f;
    g_last = now;
    Spring(g_open, g_openV, g_openT, 26.f, dt);
    Spring(g_pageAnim, g_pageV, (float)g_page, 15.f, dt);
    if (g_open < 0.f) g_open = 0.f;
    if (g_dragging && g_fDrag < 0) {
        UpdateDrop(g_dragPt);   // the wait before a folder is made runs here, so it works while the pointer rests
        float W = (float)(g_mon.right - g_mon.left); int edge = g_dragPt.x < Px(60.f) && g_page > 0 ? -1 : (g_dragPt.x > W - Px(60.f) && g_page < Pages() - 1 ? 1 : 0);
        if (!edge) g_edgeT = 0; else if (!g_edgeT) g_edgeT = now; else if (now - g_edgeT > 500) { g_page += edge; g_edgeT = 0; }   // at the screen edge the next page comes
    }
    StepSlots(dt);
    wh::Awake(); Render();
    bool settled = g_open == g_openT && g_openV == 0.f && g_pageAnim == (float)g_page && g_pageV == 0.f && !g_dragging && !g_animOff;
    if (settled) {
        g_ticking = false; timeEndPeriod(1); g_last = 0;
        if (g_openT == 0.f && g_visible) {
            g_visible = false; g_openFolder = -1; g_rename = false; EndDrag();
            ShowWindow(g_win, SW_HIDE); FreeShot(); SetTimer(g_win, kSleep, 5000, nullptr);
            if (gfx::Ms() - g_listTick > 300000) SetTimer(g_win, kPrime, 3000, nullptr);   // stale list: refresh in the background of the closed state
            for (auto& a : g_all) if (a.d2d) { a.d2d->Release(); a.d2d = nullptr; }   // GPU icons are rebuilt on the next open
            static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
            if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        }
    }
}

// ---- show / hide ------------------------------------------------------------------------------------------------------
// The blurred screen behind the grid: a small copy made just before the Launchpad appears (sdk/blur.h), no work for the graphics card.
void CaptureScreen() { g_behind.Drop(); g_behind.Grab(g_mon); }
void FreeShot() { g_behind.Drop(); }

// Closed for a while: hand everything back except what the next opening shows first.
void Sleep_() {
    if (g_visible) return;
    FreeShot(); DropLayouts();
    for (auto& a : g_all) if (a.d2d) { a.d2d->Release(); a.d2d = nullptr; }
    g_surf.Free();   // the graphics card itself stays on: starting it again was most of the wait at the next opening
    std::set<std::wstring> keep; g_query.clear(); Filter();
    for (size_t i = 0; i < g_view.size() && i < (size_t)PerPage(); i++) { App& a = g_all[g_view[i]]; if (!a.folder) keep.insert(a.parse); else if (a.inFolder >= 0) for (int m : FolderMembers(a.inFolder)) keep.insert(g_all[m].parse); }
    EnterCriticalSection(&g_icCs);
    g_queue.clear();
    for (auto it = g_icons.begin(); it != g_icons.end();) if (keep.count(it->first)) ++it; else { if (it->second) it->second->Release(); it = g_icons.erase(it); }
    LeaveCriticalSection(&g_icCs);
    HeapCompact(GetProcessHeap(), 0);
    static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize");
    if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

void Place() {
    MONITORINFO mi = { sizeof(mi) };
    POINT pt;
    GetCursorPos(&pt);
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_mon = mi.rcMonitor;
    g_dpi = GetDpiForWindow(g_win) / 96.f;
    int w = g_mon.right - g_mon.left, h = g_mon.bottom - g_mon.top;
    static int lw, lh; static float ld;
    SetWindowPos(g_win, HWND_TOPMOST, g_mon.left, g_mon.top, w, h, SWP_NOACTIVATE);
    if (g_surf.W() && w == lw && h == lh && ld == g_dpi) return;   // same screen as last time: nothing to rebuild
    lw = w; lh = h; ld = g_dpi;
    if (g_surf.W()) g_surf.Resize(w, h); else g_surf.Create(g_win, w, h);
    Fonts(); DropLayouts();
}

void Show() {
    if (!g_listed) ListApps();   // refreshing the list takes a second or two: that happens after closing, never while opening
    if (g_rankVer != g_useVer) Rank();   // what you opened since the last time moves up
    g_query.clear(); Filter(); g_openFolder = -1; g_rename = false;
    Place();
    g_pageAnim = 0; g_pageV = 0;
    KillTimer(g_win, kSleep); QueueIcons();
    CaptureScreen();
    g_visible = true; g_openT = 1.f; g_open = 0.f; g_openV = 0.f;
    Render();   // blur and icons are built now, invisible, so the opening animation itself never stutters
    ShowWindow(g_win, SW_SHOW);
    keybd_event(VK_MENU, 0, 0, 0); keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);   // lets SetForegroundWindow succeed
    SetForegroundWindow(g_win);
    Kick();
}

void Hide() { if (g_visible) { g_openT = 0.f; Kick(); } }

// desktop apps outside Program Files have a plain file path as id: open that directly, everything else through the apps folder
std::wstring TargetOf(const std::wstring& parse) { return parse.size() > 2 && parse[1] == L':' && parse[2] == L'\\' ? parse : L"shell:AppsFolder\\" + parse; }


void Reorder(int from, int to) {   // drag and drop: the apps up to the new place are pinned in the order you see
    if (from < 0 || to < 0 || from == to || from >= (int)g_view.size() || to >= (int)g_view.size()) return;
    size_t oldPins = PinnedNames().size();
    std::vector<int> v = g_view; int mv = v[from]; v.erase(v.begin() + from); v.insert(v.begin() + to, mv);
    size_t keep = std::min(v.size(), std::max((size_t)to + 1, oldPins));
    std::wstring joined; for (size_t i = 0; i < keep; i++) joined += g_all[v[i]].parse + L"|";
    std::wstring moved = g_all[mv].parse;
    wh::S().SetStr(L"Launchpad.PinnedApps", joined.empty() ? L"|" : joined);
    Rank(); Filter(false);
    for (size_t i = 0; i < g_view.size(); i++) if (g_all[g_view[i]].parse == moved) { g_sel = (int)i; g_page = g_sel / PerPage(); }
    Kick();
}

void ToggleAll() { wh::S().SetInt(L"Launchpad.ShowAll", wh::S().Int(L"Launchpad.ShowAll", 1) ? 0 : 1); Filter(); Kick(); }

void LaunchApp(int ai, bool admin = false) {
    if (ai < 0 || ai >= (int)g_all.size()) return;
    if (g_all[ai].folder) { g_openFolder = g_all[ai].inFolder; g_rename = false; Kick(); return; }
    const std::wstring parse = g_all[ai].parse;
    std::wstring exe = admin ? ExePath(parse) : L"";
    std::wstring target = TargetOf(parse);
    Hide();
    if (!exe.empty()) { auto* o = new wh::Opened; ShellExecuteW(nullptr, L"runas", exe.c_str(), nullptr, exe.substr(0, exe.find_last_of(L'\\')).c_str(), SW_SHOWNORMAL); wh::WatchOpened(o); }   // from this (elevated) tool no prompt, otherwise Windows asks
    else wh::Open(target);
}

void Launch(int viewIdx, bool admin = false) { if (viewIdx >= 0 && viewIdx < (int)g_view.size()) LaunchApp(g_view[viewIdx], admin); }

void Refresh() { int pg = g_page; Rank(); Filter(false); g_page = std::min(pg, Pages() - 1); g_sel = g_page * PerPage(); Kick(); }

void MakeFolder(int from, int to) {   // dropped on another app (or folder): both go into a folder that takes the other one's place
    if (from < 0 || to < 0 || from == to || from >= (int)g_view.size() || to >= (int)g_view.size()) return;
    App d = g_all[g_view[from]], t = g_all[g_view[to]];
    if (d.folder) return;
    std::wstring fpar;
    if (t.folder) { g_folders[t.inFolder].items.push_back(d.parse); fpar = t.parse; }
    else {
        std::wstring nm = wh::Tr(L"Map");
        for (int n = 2;; n++) { bool used = false; for (auto& f : g_folders) if (f.name == nm) used = true; if (!used) break; nm = wh::Tr(L"Map ") + std::to_wstring(n); }
        g_folders.push_back({ nm, { t.parse, d.parse } }); fpar = L"folder:" + nm;
    }
    SaveFolders();
    size_t oldPins = PinnedNames().size();
    std::vector<std::wstring> v; size_t tp = 0;
    for (int i = 0; i < (int)g_view.size(); i++) { if (i == from) continue; if (i == to) tp = v.size(); v.push_back(i == to ? fpar : g_all[g_view[i]].parse); }
    v.resize(std::min(v.size(), std::max(tp + 1, oldPins)));
    SetPins(v);
    EndDrag(); Rank(); Filter(false);
    for (size_t i = 0; i < g_view.size(); i++) if (g_all[g_view[i]].parse == fpar) { g_sel = (int)i; g_page = g_sel / PerPage(); }
    Kick();
}

void DissolveFolder(int fk, int* keepOpen = nullptr) {
    if (fk < 0 || fk >= (int)g_folders.size()) return;
    std::wstring fpar = L"folder:" + g_folders[fk].name; std::vector<std::wstring> items = g_folders[fk].items;
    auto pins = PinnedNames();
    for (auto& it : items) pins.erase(std::remove(pins.begin(), pins.end(), it), pins.end());
    auto fp = std::find(pins.begin(), pins.end(), fpar);
    if (fp != pins.end()) { size_t pos = fp - pins.begin(); pins.erase(fp); pins.insert(pins.begin() + pos, items.begin(), items.end()); }
    g_folders.erase(g_folders.begin() + fk); g_openFolder = -1; g_rename = false;
    SaveFolders(); SetPins(pins); Refresh();
}

void RemoveFromFolder(int fk, int i) {   // dragged out of an open folder
    auto mem = FolderMembers(fk); if (i < 0 || i >= (int)mem.size()) return;
    std::wstring p = g_all[mem[i]].parse, fpar = L"folder:" + g_folders[fk].name;
    auto& items = g_folders[fk].items; items.erase(std::remove(items.begin(), items.end(), p), items.end());
    if (items.size() <= 1) { DissolveFolder(fk); return; }   // a folder with one app left is just that app
    auto pins = PinnedNames(); pins.erase(std::remove(pins.begin(), pins.end(), p), pins.end());
    auto fp = std::find(pins.begin(), pins.end(), fpar);
    if (fp != pins.end()) pins.insert(fp + 1, p);
    SaveFolders(); SetPins(pins); Refresh();
}

void CommitRename() {
    if (!g_rename) return; g_rename = false;
    if (g_openFolder < 0 || g_openFolder >= (int)g_folders.size()) return;
    std::wstring nn; for (wchar_t ch : g_rname) if (ch != L'~' && ch != L'^' && ch != L'|' && ch >= 32) nn += ch;
    while (!nn.empty() && nn.back() == L' ') nn.pop_back();
    std::wstring old = g_folders[g_openFolder].name;
    if (nn.empty() || nn == old) return;
    for (auto& f : g_folders) if (f.name == nn) return;
    auto pins = PinnedNames(); for (auto& p : pins) if (p == L"folder:" + old) p = L"folder:" + nn;
    g_folders[g_openFolder].name = nn; SaveFolders(); SetPins(pins); Refresh();
}

void FolderUp(HWND h, float x, float y) {   // mouse button released while a folder is open
    bool was = g_dragging, pressed = g_press; int fi = g_fDrag;
    g_press = g_dragging = false; g_fDrag = -1;
    if (GetCapture() == h) ReleaseCapture();
    int fk = g_openFolder; if (fk < 0 || fk >= (int)g_folders.size()) { g_openFolder = -1; Kick(); return; }
    auto mem = FolderMembers(fk); FGeo f = FolderGeo((int)mem.size());
    bool inPanel = InRect(f.panel, x, y);
    if (pressed && was && fi >= 0) { if (!inPanel) RemoveFromFolder(fk, fi); Kick(); return; }   // pulled out of the panel
    if (g_rename && !InRect(f.title, x, y)) CommitRename();
    if (pressed && fi >= 0 && fi < (int)mem.size() && inPanel) { LaunchApp(mem[fi]); return; }
    if (InRect(f.title, x, y)) { if (!g_rename) { g_rename = true; g_rname = g_folders[fk].name; } Kick(); return; }
    if (!inPanel) { g_openFolder = -1; g_rename = false; Kick(); }
}

void SetSel(int s) {
    if (g_view.empty()) return;
    g_sel = std::clamp(s, 0, (int)g_view.size() - 1);
    g_page = g_sel / PerPage();
    Kick();
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_WARM: if (!g_visible && !g_surf.W()) { Place(); SetTimer(h, kSleep, 5000, nullptr); } return 0;
        case WM_ICONS: if (g_visible) Kick(); return 0;
        case WM_FOUND: {
            if ((int)w != g_scanGen) return 0;
            while (!g_all.empty() && g_all.back().file) { if (g_all.back().d2d) g_all.back().d2d->Release(); if (g_all.back().lay) g_all.back().lay->Release(); g_all.pop_back(); }
            EnterCriticalSection(&g_hitCs); auto hits = g_hits; LeaveCriticalSection(&g_hitCs);
            for (auto& pth : hits) {
                bool dup = false; for (auto& e : g_all) if (Lower(e.parse) == Lower(pth)) dup = true;
                if (dup) continue;
                App x; x.name = PrettyName(pth); x.lname = Lower(pth.substr(pth.find_last_of(L'\\') + 1)); x.parse = pth; x.file = true; x.group = 3;
                g_all.push_back(std::move(x));
            }
            QueueIcons(); Filter(false); Kick();
            return 0;
        }
        case WM_TOGGLE: if (g_visible && g_openT > 0.5f) Hide(); else Show(); return 0;
        case WM_FRAMEQ:
            if (g_ticking) {
                MSG im; while (PeekMessageW(&im, nullptr, 0, 0, PM_REMOVE | PM_QS_INPUT)) { TranslateMessage(&im); DispatchMessageW(&im); }   // posted messages come before input: let the mouse and keys through every frame
                Frame();
                if (g_ticking) PostMessageW(h, WM_FRAMEQ, 0, 0);
            }
            return 0;
        case WM_TIMER:
            if (w == kSleep) { KillTimer(h, kSleep); Sleep_(); }
            if (w == kPrime) { KillTimer(h, kPrime); if (!g_visible && (!g_listed || gfx::Ms() - g_listTick > 300000)) ListApps(); }   // warm up shortly after start: app list and icons are ready before the first open
            return 0;
        case WM_LBUTTONDOWN: {
            if (gfx::Ms() < g_swallowUntil) return 0;
            POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            if (g_openFolder >= 0) {
                int i = g_rename ? -1 : FolderCellAt((float)pt.x, (float)pt.y);
                if (i >= 0) { g_press = true; g_dragging = false; g_dragIdx = -1; g_fDrag = i; g_pressPt = pt; SetCapture(h); }
                return 0;
            }
            int c = g_query.empty() ? CellAt((float)pt.x, (float)pt.y) : -1;   // drag to rearrange: not while searching
            if (c >= 0) { g_press = true; g_dragging = false; g_dragIdx = c; g_dropIdx = -1; g_fDrag = -1; g_pressPt = pt; SetCapture(h); }
            return 0;
        }
        case WM_CAPTURECHANGED: if (g_dragging) { EndDrag(); Kick(); } return 0;
        case WM_MOUSEMOVE: {
            POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            if (g_press && !g_dragging && std::hypot((float)(pt.x - g_pressPt.x), (float)(pt.y - g_pressPt.y)) > Px(8.f)) {
                g_dragging = true; ResetSlots();
                if (g_fDrag < 0) { g_dropIdx = g_dragIdx; g_candIdx = g_folderTgt = -1; }
            }
            if (g_dragging) { g_dragPt = pt; if (g_fDrag < 0) UpdateDrop(pt); Kick(); return 0; }
            if (g_openFolder >= 0) return 0;
            int c = CellAt((float)pt.x, (float)pt.y);
            if (c >= 0 && c != g_sel) { g_sel = c; Kick(); }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (gfx::Ms() < g_swallowUntil) { g_press = false; return 0; }
            float x = (float)GET_X_LPARAM(l), y = (float)GET_Y_LPARAM(l);
            if (g_openFolder >= 0) { FolderUp(h, x, y); return 0; }
            if (g_press) {
                bool was = g_dragging; int from = g_dragIdx, to = g_dropIdx, tgt = g_folderTgt;
                if (GetCapture() == h) ReleaseCapture();
                if (was) {
                    if (tgt >= 0) MakeFolder(from, tgt);
                    else { EndDrag(); if (to >= 0 && to != from) Reorder(from, to); else Kick(); }
                    return 0;
                }
                EndDrag();
            }
            int c = CellAt(x, y);
            if (c >= 0) { Launch(c, (w & MK_CONTROL) && (w & MK_SHIFT)); return 0; }   // Ctrl+Shift+click: as administrator
            int pages = Pages();
            float W = (float)(g_mon.right - g_mon.left), H = (float)(g_mon.bottom - g_mon.top);
            { D2D1_POINT_2F pc = PowerPos(); if (std::hypot(x - pc.x, y - pc.y) <= Px(22.f)) { PowerMenu(h); return 0; } }
            if (pages > 1 && y > H - Px(70.f) && y < H - Px(30.f))   // only a page dot itself is a button: everything else down here is empty space and closes
                for (int i = 0; i < pages; i++) if (std::fabs(x - (W / 2.f + (i - (pages - 1) / 2.f) * Px(18.f))) < Px(9.f) && std::fabs(y - (H - Px(50.f))) < Px(12.f)) { g_page = i; g_sel = i * PerPage(); Kick(); return 0; }
            { D2D1_RECT_F pr = AllPill(); if (g_query.empty() && x >= pr.left && x <= pr.right && y >= pr.top && y <= pr.bottom) { ToggleAll(); return 0; } }
            float sw = Px(300.f), sx = (W - sw) / 2.f;
            if (x >= sx && x <= sx + sw && y >= Px(56.f) && y <= Px(92.f)) return 0;   // inside the search field
            Hide();   // click on empty space closes
            return 0;
        }
        case WM_RBUTTONUP: {
            if (gfx::Ms() < g_swallowUntil) return 0;
            if (g_openFolder >= 0) {   // inside an open folder
                POINT pt; GetCursorPos(&pt); int fk = g_openFolder, i = FolderCellAt((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
                auto mem = FolderMembers(fk);
                std::vector<wh::MenuItem> fm;
                if (i >= 0 && i < (int)mem.size()) { fm.push_back(wh::MenuItem::Make(2, wh::Tr(L"Openen"), L"\uE8A7")); if (!ExePath(g_all[mem[i]].parse).empty()) fm.push_back(wh::MenuItem::Make(6, wh::Tr(L"Als administrator uitvoeren"), L"\uE7EF")); fm.push_back(wh::MenuItem::Sep()); fm.push_back(wh::MenuItem::Make(22, wh::Tr(L"Uit map halen"), L"\uE74D")); }
                else { fm.push_back(wh::MenuItem::Make(20, wh::Tr(L"Naam wijzigen"), L"\uE70F")); fm.push_back(wh::MenuItem::Make(21, wh::Tr(L"Map opheffen"), L"\uE74D", true)); }
                int cm = wh::ShowMenu(h, pt, fm, wh::MENU_BELOW);
                if (!cm) { g_swallowUntil = gfx::Ms() + 450; g_press = false; return 0; }
                if (cm == 2) LaunchApp(mem[i]); else if (cm == 6) LaunchApp(mem[i], true);
                else if (cm == 22) RemoveFromFolder(fk, i);
                else if (cm == 20) { g_rename = true; g_rname = g_folders[fk].name; Kick(); }
                else if (cm == 21) DissolveFolder(fk);
                return 0;
            }
            int c = CellAt((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
            if (c < 0) return 0;
            App& a = g_all[g_view[c]];
            if (a.folder) {
                POINT pt; GetCursorPos(&pt); int fk = a.inFolder;
                std::vector<wh::MenuItem> fm = { wh::MenuItem::Make(2, wh::Tr(L"Openen"), L"\uE8A7"), wh::MenuItem::Make(20, wh::Tr(L"Naam wijzigen"), L"\uE70F"), wh::MenuItem::Sep(), wh::MenuItem::Make(21, wh::Tr(L"Map opheffen"), L"\uE74D", true) };
                int cm = wh::ShowMenu(h, pt, fm, wh::MENU_BELOW);
                if (!cm) { g_swallowUntil = gfx::Ms() + 450; g_press = false; return 0; }
                if (cm == 2) Launch(c); else if (cm == 20) { g_openFolder = fk; g_rename = true; g_rname = g_folders[fk].name; Kick(); } else if (cm == 21) DissolveFolder(fk);
                return 0;
            }
            POINT pt; GetCursorPos(&pt);
            std::vector<wh::MenuItem> mi = { wh::MenuItem::Make(2, wh::Tr(L"Openen"), L"\uE8A7") };
            if (!ExePath(a.parse).empty()) mi.push_back(wh::MenuItem::Make(6, wh::Tr(L"Als administrator uitvoeren"), L"\uE7EF"));
            mi.push_back(wh::MenuItem::Sep());
            if (a.file) mi.push_back(wh::MenuItem::Make(4, wh::Tr(L"Toevoegen aan Launchpad"), L"\uE710"));
            else mi.push_back(wh::MenuItem::Make(1, a.group == 0 ? wh::Tr(L"Losmaken van Launchpad") : wh::Tr(L"Vastmaken aan Launchpad"), a.group == 0 ? L"\uE77A" : L"\uE718"));
            mi.push_back(wh::MenuItem::Make(3, wh::Tr(L"Houd in Dock"), L"\uE718"));
            if (!a.file && a.group != 0) mi.push_back(a.nofav ? wh::MenuItem::Make(10, wh::Tr(L"Toevoegen aan Meest gebruikt"), L"\uE734") : wh::MenuItem::Make(9, wh::Tr(L"Verwijderen uit Meest gebruikt"), L"\uE738"));
            if (!a.file) mi.push_back(a.hidden ? wh::MenuItem::Make(8, wh::Tr(L"Weer tonen in Launchpad"), L"\uE7B3") : wh::MenuItem::Make(7, wh::Tr(L"Verbergen (alleen via zoeken)"), L"\uED1A"));
            bool isExtra = false; { std::wstring ex = L"|" + Lower(wh::S().Str(L"Launchpad.ExtraApps", L"")); if (!a.file && ex.find(L"|" + Lower(a.parse) + L"|") != std::wstring::npos) isExtra = true; }
            if (isExtra) mi.push_back(wh::MenuItem::Make(5, wh::Tr(L"Verwijderen uit Launchpad"), L"\uE74D", true));
            int cmd = wh::ShowMenu(h, pt, mi, wh::MENU_BELOW);
            if (!cmd) { g_swallowUntil = gfx::Ms() + 450; g_press = false; return 0; }   // first click outside: only the popup goes away
            if (cmd == 4 || cmd == 5) {
                std::wstring cur = wh::S().Str(L"Launchpad.ExtraApps", L""), out2, me = a.parse;
                for (size_t a0 = 0; a0 < cur.size();) { size_t b0 = cur.find(L'|', a0); if (b0 == std::wstring::npos) b0 = cur.size(); std::wstring e = cur.substr(a0, b0 - a0); a0 = b0 + 1; if (!e.empty() && _wcsicmp(e.c_str(), me.c_str()) != 0) out2 += e + L"|"; }
                if (cmd == 4) out2 += me + L"|";
                wh::S().SetStr(L"Launchpad.ExtraApps", out2.empty() ? L"|" : out2);
                g_query.clear(); ListApps(); Filter(false); Kick();
                return 0;
            }
            if (cmd == 3) { wh::Settings ds; ds.Init(L"mac-dock"); ds.SetStr(L"Behavior.PinRequest", TargetOf(a.parse)); return 0; }   // the Dock picks it up from its settings file
            if (cmd == 6) { Launch(c, true); return 0; }
            if (cmd == 7 || cmd == 8 || cmd == 9 || cmd == 10) {
                const wchar_t* key = cmd <= 8 ? L"Launchpad.Hidden" : L"Launchpad.NotFavorite";
                std::wstring cur = wh::S().Str(key, L""), out2, me = a.parse;
                for (size_t a0 = 0; a0 < cur.size();) { size_t b0 = cur.find(L'|', a0); if (b0 == std::wstring::npos) b0 = cur.size(); std::wstring e = cur.substr(a0, b0 - a0); a0 = b0 + 1; if (!e.empty() && _wcsicmp(e.c_str(), me.c_str())) out2 += e + L"|"; }
                if (cmd == 7 || cmd == 9) out2 += me + L"|";
                wh::S().SetStr(key, out2.empty() ? L"|" : out2);
                Rank(); Filter(false); Kick();
                return 0;
            }
            if (cmd == 2) Launch(c);
            else if (cmd == 1) {
                auto pins = PinnedNames();
                auto f = std::find(pins.begin(), pins.end(), a.parse);
                if (f != pins.end()) pins.erase(f); else pins.push_back(a.parse);
                std::wstring joined; for (auto& s : pins) joined += s + L"|";
                wh::S().SetStr(L"Launchpad.PinnedApps", joined.empty() ? L"|" : joined);
                std::wstring keep = a.parse;
                Rank(); Filter();
                for (size_t i = 0; i < g_view.size(); i++) if (g_all[g_view[i]].parse == keep) { g_sel = (int)i; g_page = g_sel / PerPage(); }
                Kick();
            }
            return 0;
        }
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
            if (g_openFolder >= 0) return 0;
            g_wheelAcc += GET_WHEEL_DELTA_WPARAM(w) * (m == WM_MOUSEHWHEEL ? -1 : 1);
            while (g_wheelAcc >= 120) { g_wheelAcc -= 120; g_page = std::max(0, g_page - 1); g_sel = g_page * PerPage(); }
            while (g_wheelAcc <= -120) { g_wheelAcc += 120; g_page = std::min(Pages() - 1, g_page + 1); g_sel = g_page * PerPage(); }
            Kick();
            return 0;
        case WM_KEYDOWN:
            if (g_openFolder >= 0) {   // an open folder: only Esc, Enter and the name field matter
                if (w == VK_ESCAPE) { if (g_rename) g_rename = false; else g_openFolder = -1; Kick(); }
                else if (w == VK_RETURN) { CommitRename(); Kick(); }
                else if (w == VK_BACK && g_rename && !g_rname.empty()) { g_rname.pop_back(); Kick(); }
                return 0;
            }
            switch (w) {
                case VK_TAB: if (g_query.empty()) ToggleAll(); return 0;
                case VK_ESCAPE: if (!g_query.empty()) { g_query.clear(); Filter(); Kick(); } else Hide(); return 0;
                case VK_RETURN: Launch(g_sel, (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)); return 0;   // Ctrl+Shift+Enter: as administrator
                case VK_LEFT: SetSel(g_sel - 1); return 0;
                case VK_RIGHT: SetSel(g_sel + 1); return 0;
                case VK_UP: SetSel(g_sel - g_cfg.cols); return 0;
                case VK_DOWN: SetSel(g_sel + g_cfg.cols); return 0;
                case VK_PRIOR: SetSel(g_sel - PerPage()); return 0;
                case VK_NEXT: SetSel(g_sel + PerPage()); return 0;
                case VK_BACK: if (!g_query.empty()) { g_query.pop_back(); Filter(); Kick(); } return 0;
            }
            return 0;
        case WM_CHAR:
            if (g_openFolder >= 0) { if (g_rename && w >= 32 && w != 127 && g_rname.size() < 32) { g_rname += (wchar_t)w; Kick(); } return 0; }
            if (w >= 32 && w != 127) { g_query += (wchar_t)w; Filter(); Kick(); }
            return 0;
        case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE && g_visible && g_openT > 0.5f) Hide(); return 0;
        case WM_DISPLAYCHANGE: case WM_DPICHANGED: if (g_visible) { Place(); Kick(); } return 0;
        case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, w, l);
}

// A single tap on the Windows key opens the Launchpad. Combinations (Win+E, Win+D...) are left alone.
LRESULT CALLBACK KeyHook(int n, WPARAM w, LPARAM l) {
    if (n == HC_ACTION && g_cfg.winKey) {
        auto* k = (KBDLLHOOKSTRUCT*)l;
        if (!(k->flags & LLKHF_INJECTED)) {
            bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN, up = w == WM_KEYUP || w == WM_SYSKEYUP;
            if (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN) {
                if (down) { if (!g_winDown) { g_winDown = true; g_combo = false; PostMessageW(g_win, WM_WARM, 0, 0); } }
                else if (up) {
                    if (g_winDown && !g_combo) {
                        INPUT in[2] = {};   // an unassigned key between Win down and up cancels the Start menu
                        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = 0xE8;
                        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = 0xE8; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                        SendInput(2, in, sizeof(INPUT));
                        PostMessageW(g_win, WM_TOGGLE, 0, 0);
                    }
                    g_winDown = false;
                }
            } else if (down && g_winDown) g_combo = true;
        }
    }
    return CallNextHookEx(g_hook, n, w, l);
}

// The hook runs on a thread of its own: Windows drops a low-level hook whose thread does not answer within ~300 ms (the main thread is busy loading
// icons, drawing...), and the normal Start menu then pops up.
DWORD g_hookTid = 0; HANDLE g_hookThread = nullptr;
DWORD WINAPI HookThread(LPVOID) {
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, GetModuleHandleW(nullptr), 0);
    MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
    return 0;
}

HANDLE g_toggleEvent, g_wait;
void CALLBACK OnToggleEvent(PVOID, BOOLEAN) { PostMessageW(g_win, WM_TOGGLE, 0, 0); }

bool Init() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); wh::Smooth();
    if (!F().Init()) return false;
    InitializeCriticalSection(&g_icCs); InitializeCriticalSection(&g_hitCs);
    g_icEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    LoadCfg();
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kClass; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClass, L"Launchpad", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_win) return false;
    Place();
    if (!g_surf.W()) return false;
    g_hookThread = CreateThread(nullptr, 0, HookThread, nullptr, 0, &g_hookTid);
    LoadUse(); LoadFolders();
    g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, FgProc, 0, 0, WINEVENT_OUTOFCONTEXT);   // event driven: no polling
    LoadAppList();   // instant grid from the last session
    SetTimer(g_win, kSleep, 15000, nullptr);
    SetTimer(g_win, kPrime, 5000, nullptr);   // then the real list, after the Dock and Island are up
    g_icThread = CreateThread(nullptr, 0, IconThread, nullptr, 0, nullptr);
    if (g_icThread) SetThreadPriority(g_icThread, THREAD_PRIORITY_BELOW_NORMAL);
    g_toggleEvent = CreateEventW(nullptr, FALSE, FALSE, L"Local\\whlite-launchpad-toggle");   // the Dock signals this
    if (g_toggleEvent) RegisterWaitForSingleObject(&g_wait, g_toggleEvent, OnToggleEvent, nullptr, INFINITE, WT_EXECUTEDEFAULT);
    return true;
}

void SettingsChanged() { LoadCfg(); if (g_openFolder < 0 && !g_dragging) LoadFolders(); g_rankVer = -1; }   // hidden / most-used lists may have changed: sort again at the next opening

void Uninit() {
    g_icStop = true; if (g_icEvent) SetEvent(g_icEvent);
    if (g_icThread) { WaitForSingleObject(g_icThread, 1500); CloseHandle(g_icThread); }
    if (g_hookThread) { PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0); WaitForSingleObject(g_hookThread, 1000); CloseHandle(g_hookThread); g_hookThread = nullptr; }
    if (g_fgHook) UnhookWinEvent(g_fgHook);
    if (g_useDirty) SaveUse();
    if (g_wait) UnregisterWaitEx(g_wait, INVALID_HANDLE_VALUE);
    if (g_toggleEvent) CloseHandle(g_toggleEvent);
    FreeShot();
    if (g_win) DestroyWindow(g_win);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-launchpad", cb);
}
