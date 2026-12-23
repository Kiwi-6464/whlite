// ==WindhawkMod==
// @id              mac-stats
// @name            Stats overlay
// @description     An overlay like MSI Afterburner's: CPU, GPU, memory, network, disk, battery and the frame rate of the game in front. Ctrl+Shift+F10 shows and hides it.
// @version         1.0.0
// @author          whlite
// @tool            true
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- Stats:
  - Visible: false
    $name: Tonen
    $description: Ook te wisselen met Ctrl+Shift+F10.
  - Position: topleft
    $name: Plaats
    $options:
      - topleft: Linksboven
      - topright: Rechtsboven
      - bottomleft: Linksonder
      - bottomright: Rechtsonder
  - Scale: 100
    $name: Grootte
    $min: 60
    $max: 200
  - Transparency: 90
    $name: Doorzichtigheid
    $min: 0
    $max: 100
  - Interval: 1000
    $name: Verversen
    $options:
      - 500: Elke halve seconde
      - 1000: Elke seconde
      - 2000: Elke 2 seconden
  - Graph: true
    $name: Grafiekjes
  - Cores: true
    $name: Balkjes per processorkern
  - ShowCpu: true
    $name: Processor
  - ShowGpu: true
    $name: Videokaart
  - ShowRam: true
    $name: Geheugen
  - ShowNet: true
    $name: Netwerk
  - ShowDisk: true
    $name: Schijf
  - ShowBattery: true
    $name: Batterij
  - ShowFps: true
    $name: Beelden per seconde
*/
// ==/WindhawkModSettings==

#include "../../sdk/whlite_sdk.h"
#include "../../sdk/gfx.h"

#include <iphlpapi.h>
#include <tlhelp32.h>
#include <evntrace.h>
#include <evntcons.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using gfx::F;

namespace {

constexpr UINT_PTR kTick = 1;
const wchar_t* kClass = L"whlite_stats";
HWND g_win = nullptr;
gfx::Surface g_layer;
bool g_visible = false;
int g_hot = 0;

struct Cfg { bool visible = false, graph = true, cores = true, cpu = true, gpu = true, ram = true, net = true, disk = true, bat = true, fps = true; int pos = 0, scale = 100, clear = 90, interval = 1000; } g_cfg;

// ---- sampling -----------------------------------------------------------------------------------------------------------------------
constexpr int kHist = 60;
struct Series { float v[kHist] = {}; int n = 0; void Push(float x) { if (n < kHist) v[n++] = x; else { memmove(v, v + 1, (kHist - 1) * sizeof(float)); v[kHist - 1] = x; } } };

struct Stats {
    float cpu = 0, gpu = -1, ramPct = 0, diskPct = -1, tempC = -1, fps = -1, gpuMemGb = -1;
    double ramUsedGb = 0, ramTotalGb = 0, mhz = 0, netDown = 0, netUp = 0, diskR = 0, diskW = 0;
    int batt = -1; bool ac = true; int battMin = -1;
    std::vector<float> core;
    Series sCpu, sGpu, sFps;
} g_st;

typedef LONG(WINAPI* NtQsi)(ULONG, PVOID, ULONG, PULONG);
struct SPPI { LARGE_INTEGER idle, kernel, user, dpc, intr; ULONG cnt; };
std::vector<SPPI> g_prevCore;
ULONGLONG g_prevIdle = 0, g_prevTot = 0;
ULONGLONG g_prevIn = 0, g_prevOut = 0, g_prevT = 0;

// PDH, loaded on demand: the library is only needed while the overlay is on screen
typedef LONG(WINAPI* PdhOpenQ)(LPCWSTR, DWORD_PTR, HANDLE*);
typedef LONG(WINAPI* PdhAddC)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*);
typedef LONG(WINAPI* PdhCollect)(HANDLE);
typedef LONG(WINAPI* PdhArr)(HANDLE, DWORD, LPDWORD, LPDWORD, PVOID);
typedef LONG(WINAPI* PdhClose)(HANDLE);
struct PdhFns { HMODULE m = nullptr; PdhOpenQ open = nullptr; PdhAddC add = nullptr; PdhCollect collect = nullptr; PdhArr arr = nullptr; PdhClose close = nullptr; } g_pdh;
HANDLE g_q = nullptr, g_cGpu = nullptr, g_cGpuMem = nullptr, g_cDisk = nullptr, g_cDR = nullptr, g_cDW = nullptr, g_cTemp = nullptr;
bool g_pdhFirst = true;

struct PdhItem { LPWSTR name; DWORD status; DWORD fmt; double v; };   // PDH_FMT_COUNTERVALUE_ITEM_W for doubles (x64 layout)
bool PdhOpen() {
    if (g_q) return true;
    g_pdh.m = LoadLibraryW(L"pdh.dll"); if (!g_pdh.m) return false;
    g_pdh.open = (PdhOpenQ)GetProcAddress(g_pdh.m, "PdhOpenQueryW"); g_pdh.add = (PdhAddC)GetProcAddress(g_pdh.m, "PdhAddEnglishCounterW");
    g_pdh.collect = (PdhCollect)GetProcAddress(g_pdh.m, "PdhCollectQueryData"); g_pdh.arr = (PdhArr)GetProcAddress(g_pdh.m, "PdhGetFormattedCounterArrayW"); g_pdh.close = (PdhClose)GetProcAddress(g_pdh.m, "PdhCloseQuery");
    if (!g_pdh.open || !g_pdh.add || !g_pdh.collect || !g_pdh.arr || g_pdh.open(nullptr, 0, &g_q)) { g_q = nullptr; return false; }
    g_pdh.add(g_q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_cGpu);
    g_pdh.add(g_q, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &g_cGpuMem);
    g_pdh.add(g_q, L"\\PhysicalDisk(_Total)\\% Disk Time", 0, &g_cDisk);
    g_pdh.add(g_q, L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec", 0, &g_cDR);
    g_pdh.add(g_q, L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec", 0, &g_cDW);
    g_pdh.add(g_q, L"\\Thermal Zone Information(*)\\Temperature", 0, &g_cTemp);
    g_pdh.collect(g_q); g_pdhFirst = true;
    return true;
}
void PdhShut() { if (g_q) { g_pdh.close(g_q); g_q = nullptr; } g_cGpu = g_cGpuMem = g_cDisk = g_cDR = g_cDW = g_cTemp = nullptr; if (g_pdh.m) { FreeLibrary(g_pdh.m); g_pdh.m = nullptr; } }

// all instances of an array counter as (name, value); 0x200 = PDH_FMT_DOUBLE
bool PdhArray(HANDLE c, std::vector<std::pair<std::wstring, double>>& out) {
    out.clear(); if (!c) return false;
    DWORD sz = 0, cnt = 0; LONG r = g_pdh.arr(c, 0x200, &sz, &cnt, nullptr);
    if (r != (LONG)0x800007D2 /* PDH_MORE_DATA */ || !sz) return false;
    std::vector<char> buf(sz); r = g_pdh.arr(c, 0x200, &sz, &cnt, buf.data()); if (r) return false;
    auto* it = (PdhItem*)buf.data();
    for (DWORD i = 0; i < cnt; i++) if (it[i].status == 0 || it[i].status == 0x00000001) out.emplace_back(it[i].name ? it[i].name : L"", it[i].v);
    return true;
}

// a line in logs\mac-stats.txt (what the frame counter could not do, and why)
void LogLine(const std::wstring& s) {
    std::wstring p = wh::Root() + L"\\logs\\mac-stats.txt"; CreateDirectoryW((wh::Root() + L"\\logs").c_str(), nullptr);
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME t; GetLocalTime(&t); wchar_t b[32]; swprintf(b, 32, L"%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    std::string u; std::wstring l = std::wstring(b) + s + L"\r\n"; int n = WideCharToMultiByte(CP_UTF8, 0, l.c_str(), -1, nullptr, 0, nullptr, nullptr); u.resize(n > 0 ? n - 1 : 0); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, l.c_str(), -1, &u[0], n, nullptr, nullptr);
    DWORD w; WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h);
}

// ---- frame rate: Present events of the DXGI provider (needs the administrator rights this tool already has) -------------------------
const GUID kDxgi = { 0xCA11C036, 0x0102, 0x4A2D, { 0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9 } };
// OpenGL and Vulkan games (Minecraft Java) never call DXGI Present; the kernel's own provider sees every frame they hand to the compositor.
const GUID kDxgKrnl = { 0x802EC45A, 0x1E99, 0x4B83, { 0x99, 0x20, 0x87, 0xC9, 0x82, 0x77, 0xBA, 0x9D } };
std::map<DWORD, std::vector<double>> g_ktimes;   // the same from the kernel provider: event 43 is one frame handed to the compositor
bool g_dbgHist = false;
std::map<unsigned long long, unsigned> g_hist;   // debug: (event id, pid) -> count
const wchar_t* kSession = L"whlite-stats-fps";
TRACEHANDLE g_sess = 0, g_trace = INVALID_PROCESSTRACE_HANDLE; HANDLE g_etwThread = nullptr;
CRITICAL_SECTION g_ecs; std::map<DWORD, std::vector<double>> g_times; bool g_ecsInit = false;   // per process: when (seconds, QPC) it called Present

void WINAPI OnEvent(PEVENT_RECORD r) {
    if (g_ecsInit && IsEqualGUID(r->EventHeader.ProviderId, kDxgKrnl)) {
        static double kf = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
        EnterCriticalSection(&g_ecs);
        if (r->EventHeader.EventDescriptor.Id == 43) {
            auto& v = g_ktimes[r->EventHeader.ProcessId]; v.push_back((double)r->EventHeader.TimeStamp.QuadPart / kf);
            if (v.size() > 2400) v.erase(v.begin(), v.begin() + 1200);
        } else if (g_dbgHist) g_hist[((unsigned long long)r->EventHeader.EventDescriptor.Id << 32) | r->EventHeader.ProcessId]++;
        LeaveCriticalSection(&g_ecs);
        return;
    }
    if (r->EventHeader.EventDescriptor.Id == 42 && g_ecsInit) {
        static double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
        double ts = (double)r->EventHeader.TimeStamp.QuadPart / freq;   // the session runs on QPC time: the moment of the Present, not of its delivery
        EnterCriticalSection(&g_ecs);
        auto& v = g_times[r->EventHeader.ProcessId]; v.push_back(ts);
        if (v.size() > 2400) v.erase(v.begin(), v.begin() + 1200);
        LeaveCriticalSection(&g_ecs);
    }
}
DWORD WINAPI EtwThread(LPVOID) { ProcessTrace(&g_trace, 1, nullptr, nullptr); return 0; }

void EtwStop() {
    if (g_sess || g_trace != INVALID_PROCESSTRACE_HANDLE) {
        std::vector<char> b(sizeof(EVENT_TRACE_PROPERTIES) + 512, 0); auto* p = (EVENT_TRACE_PROPERTIES*)b.data(); p->Wnode.BufferSize = (ULONG)b.size(); p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        ControlTraceW(g_sess, kSession, p, EVENT_TRACE_CONTROL_STOP);
        if (g_trace != INVALID_PROCESSTRACE_HANDLE) { CloseTrace(g_trace); g_trace = INVALID_PROCESSTRACE_HANDLE; }
        g_sess = 0;
    }
    if (g_etwThread) { WaitForSingleObject(g_etwThread, 1500); CloseHandle(g_etwThread); g_etwThread = nullptr; }
}
void EtwStart() {
    if (g_sess) return;
    if (!g_ecsInit) { InitializeCriticalSection(&g_ecs); g_ecsInit = true; }
    std::vector<char> b(sizeof(EVENT_TRACE_PROPERTIES) + 512, 0); auto* p = (EVENT_TRACE_PROPERTIES*)b.data();
    p->Wnode.BufferSize = (ULONG)b.size(); p->Wnode.Flags = WNODE_FLAG_TRACED_GUID; p->Wnode.ClientContext = 1;
    p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE; p->BufferSize = 16; p->MinimumBuffers = 2; p->MaximumBuffers = 4; p->FlushTimer = 1; p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    ULONG r = StartTraceW(&g_sess, kSession, p);
    if (r == ERROR_ALREADY_EXISTS) { ControlTraceW(0, kSession, p, EVENT_TRACE_CONTROL_STOP); p->Wnode.BufferSize = (ULONG)b.size(); r = StartTraceW(&g_sess, kSession, p); }   // left over from a crash
    if (r) { g_sess = 0; LogLine(L"frame counter: StartTrace failed " + std::to_wstring(r)); return; }
    ULONG er = EnableTraceEx2(g_sess, &kDxgi, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, 0, 0, 0, nullptr);
    if (er) { LogLine(L"frame counter: EnableTraceEx2 failed " + std::to_wstring(er)); EtwStop(); return; }
    {   // the kernel hands over only event 43 (a frame to the compositor): thousands of other scheduler events a second never reach this process
        struct { BOOLEAN FilterIn; UCHAR Reserved; USHORT Count; USHORT Events[1]; } ids = {};   // EVENT_FILTER_EVENT_ID, missing from the MinGW headers
        ids.FilterIn = TRUE; ids.Count = 1; ids.Events[0] = 43;
        EVENT_FILTER_DESCRIPTOR fd = {}; fd.Ptr = (ULONGLONG)&ids; fd.Size = sizeof(ids); fd.Type = 0x80000200;   // EVENT_FILTER_TYPE_EVENT_ID
        ENABLE_TRACE_PARAMETERS ep = {}; ep.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        bool all = wh::S().Int(L"Stats.Debug", 0) == 2;   // the debug histogram wants every event
        if (!all) { ep.EnableFilterDesc = &fd; ep.FilterDescCount = 1; }
        er = EnableTraceEx2(g_sess, &kDxgKrnl, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, 0xFF, 0, 0, &ep);
    }
    if (er) LogLine(L"frame counter: DxgKrnl not enabled " + std::to_wstring(er));
    EVENT_TRACE_LOGFILEW lf = {}; lf.LoggerName = (LPWSTR)kSession; lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD; lf.EventRecordCallback = OnEvent;
    g_trace = OpenTraceW(&lf); if (g_trace == INVALID_PROCESSTRACE_HANDLE) { LogLine(L"frame counter: OpenTrace failed " + std::to_wstring(GetLastError())); EtwStop(); return; }
    LogLine(L"frame counter: running");
    g_etwThread = CreateThread(nullptr, 0, EtwThread, nullptr, 0, nullptr);
}

// The frame rate of what the user is looking at: the window in front, the processes it started (a browser or Electron app draws in a GPU process),
// and for a full-screen game whatever draws most (never DWM or whlite itself).
float MeasureFps(double) {
    // ETW hands events over in bursts of about a second, so counting what arrived per sample jumps between nothing and double. The rate is taken
    // from the moments of the Presents themselves: the events in the last second before the newest one.
    static double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
    LARGE_INTEGER q; QueryPerformanceCounter(&q); double now = q.QuadPart / freq;
    std::map<DWORD, float> rate;
    g_dbgHist = wh::S().Int(L"Stats.Debug", 0) == 2;
    if (g_dbgHist) {
        EnterCriticalSection(&g_ecs); std::map<unsigned long long, unsigned> h; h.swap(g_hist); LeaveCriticalSection(&g_ecs);
        std::wstring s = L"dxgkrnl:"; for (auto& kv : h) if (kv.second >= 25) s += L" id" + std::to_wstring(kv.first >> 32) + L"/pid" + std::to_wstring((DWORD)kv.first) + L"=" + std::to_wstring(kv.second);
        LogLine(s);
    }
    EnterCriticalSection(&g_ecs);
    auto scan = [&](std::map<DWORD, std::vector<double>>& m, bool fillOnly) {
        for (auto it = m.begin(); it != m.end();) {
            auto& v = it->second;
            if (v.empty() || now - v.back() > 10.0) { it = m.erase(it); continue; }
            double T = v.back();
            if (now - T <= 3.0 && !(fillOnly && rate.count(it->first))) {   // still drawing; the kernel counts only fill what DXGI did not report
                size_t i = v.size(); while (i > 0 && v[i - 1] > T - 1.0) i--;
                size_t n = v.size() - i;
                double span = n > 1 ? T - v[i] : 0;
                if (n >= 4 && span > 0.2) rate[it->first] = (float)((n - 1) / span);
            }
            ++it;
        }
    };
    scan(g_times, false); scan(g_ktimes, true);
    LeaveCriticalSection(&g_ecs);
    if (rate.empty()) return -1;
    bool dbg = wh::S().Int(L"Stats.Debug", 0) != 0;
    HWND fg = GetForegroundWindow(); DWORD fpid = 0; GetWindowThreadProcessId(fg, &fpid);
    static std::map<DWORD, DWORD> parent; static std::map<DWORD, std::wstring> name; static ULONGLONG snapAt = 0;   // the process list changes slowly: a snapshot every 3 s, not every sample
    if (GetTickCount64() - snapAt > 3000 || (rate.size() && !parent.count(rate.begin()->first))) {
        snapAt = GetTickCount64(); parent.clear(); name.clear();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); PROCESSENTRY32W pe = { sizeof(pe) };
        if (snap != INVALID_HANDLE_VALUE) { for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) { parent[pe.th32ProcessID] = pe.th32ParentProcessID; name[pe.th32ProcessID] = pe.szExeFile; } CloseHandle(snap); }
    }
    auto underFg = [&](DWORD pid) { for (int i = 0; i < 8 && pid; i++) { if (pid == fpid) return true; auto it = parent.find(pid); if (it == parent.end()) break; pid = it->second; } return false; };
    float best = 0;
    for (auto& kv : rate) if (fpid && underFg(kv.first)) best = std::max(best, kv.second);
    if (best <= 0) {   // a full-screen game whose window is not the process that draws
        RECT r; MONITORINFO mi = { sizeof(mi) }; bool full = false;
        if (fg && GetWindowRect(fg, &r) && GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi))
            full = r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
        if (full) for (auto& kv : rate) {
            const std::wstring& n = name[kv.first];
            if (_wcsicmp(n.c_str(), L"dwm.exe") == 0 || _wcsnicmp(n.c_str(), L"whlite", 6) == 0 || kv.first == GetCurrentProcessId()) continue;
            best = std::max(best, kv.second);
        }
    }
    if (dbg) { std::wstring s = L"front pid " + std::to_wstring(fpid) + L" fps " + std::to_wstring((int)best) + L" |"; for (auto& kv : rate) s += L" " + std::to_wstring(kv.first) + L"(" + name[kv.first] + L")=" + std::to_wstring((int)kv.second); LogLine(s); }
    return best >= 10 ? best : -1;   // idle windows that draw a few times a second are not worth a row
}

// ---- one sample ------------------------------------------------------------------------------------------------------------------------
CRITICAL_SECTION g_cs; bool g_csInit = false;
bool g_quick = false;   // first sample after showing: no PDH and no ETW yet, so the overlay is on screen at once
void Sample() {
    Stats ns; { EnterCriticalSection(&g_cs); ns = g_st; LeaveCriticalSection(&g_cs); }
    ULONGLONG now = GetTickCount64(); double dt = g_prevT ? (now - g_prevT) / 1000.0 : 0; if (dt < 0.05) dt = 0;
    // cpu
    FILETIME i, k, u; GetSystemTimes(&i, &k, &u);
    auto q = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
    ULONGLONG idle = q(i), tot = q(k) + q(u);
    if (g_prevTot && tot > g_prevTot) ns.cpu = (float)(100.0 * (1.0 - (double)(idle - g_prevIdle) / (double)(tot - g_prevTot)));
    g_prevIdle = idle; g_prevTot = tot; ns.cpu = std::clamp(ns.cpu, 0.f, 100.f);
    static NtQsi nt = (NtQsi)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    SYSTEM_INFO si; GetSystemInfo(&si); int nc = (int)si.dwNumberOfProcessors;
    if (g_cfg.cores && nt) {
        std::vector<SPPI> cur(nc); ULONG got = 0;
        if (!nt(8, cur.data(), (ULONG)(cur.size() * sizeof(SPPI)), &got)) {
            ns.core.assign(nc, 0);
            if ((int)g_prevCore.size() == nc) for (int c = 0; c < nc; c++) {
                double d = (double)(cur[c].kernel.QuadPart + cur[c].user.QuadPart - g_prevCore[c].kernel.QuadPart - g_prevCore[c].user.QuadPart), id = (double)(cur[c].idle.QuadPart - g_prevCore[c].idle.QuadPart);
                ns.core[c] = d > 0 ? (float)std::clamp(100.0 * (1.0 - id / d), 0.0, 100.0) : 0.f;   // kernel time includes idle
            }
            g_prevCore = cur;
        }
    }
    if (g_cfg.cpu) {
        static HMODULE pp = LoadLibraryW(L"powrprof.dll");
        typedef LONG(WINAPI * CNPI)(int, PVOID, ULONG, PVOID, ULONG); static CNPI cn = pp ? (CNPI)GetProcAddress(pp, "CallNtPowerInformation") : nullptr;
        if (cn) { struct PPI { ULONG n, mx, cur, lim, mi, ci; }; std::vector<PPI> pi(nc); if (!cn(11, nullptr, 0, pi.data(), (ULONG)(pi.size() * sizeof(PPI)))) { double m = 0; for (auto& x : pi) m = std::max(m, (double)x.cur); ns.mhz = m; } }
    }
    // memory
    MEMORYSTATUSEX ms = { sizeof(ms) }; GlobalMemoryStatusEx(&ms);
    ns.ramPct = (float)ms.dwMemoryLoad; ns.ramTotalGb = ms.ullTotalPhys / 1073741824.0; ns.ramUsedGb = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.0;
    // battery
    SYSTEM_POWER_STATUS ps; if (GetSystemPowerStatus(&ps) && ps.BatteryFlag != 128) { ns.batt = ps.BatteryLifePercent == 255 ? -1 : ps.BatteryLifePercent; ns.ac = ps.ACLineStatus == 1; ns.battMin = ps.BatteryLifeTime == (DWORD)-1 ? -1 : (int)(ps.BatteryLifeTime / 60); } else ns.batt = -1;
    // network
    if (g_cfg.net) {   // per interface, with 32-bit counters: a difference modulo 2^32 survives a wrap
        static std::map<DWORD, std::pair<DWORD, DWORD>> prev; static std::vector<char> buf(16384);
        ULONG sz = (ULONG)buf.size(); if (GetIfTable((PMIB_IFTABLE)buf.data(), &sz, FALSE) == ERROR_INSUFFICIENT_BUFFER) { buf.resize(sz); GetIfTable((PMIB_IFTABLE)buf.data(), &sz, FALSE); }
        auto* t = (PMIB_IFTABLE)buf.data(); double din = 0, dout = 0; std::map<DWORD, std::pair<DWORD, DWORD>> cur;
        for (DWORD n = 0; n < t->dwNumEntries; n++) {
            auto& r = t->table[n]; if (r.dwType == IF_TYPE_SOFTWARE_LOOPBACK || r.dwOperStatus < IF_OPER_STATUS_CONNECTED) continue;
            cur[r.dwIndex] = { r.dwInOctets, r.dwOutOctets };
            auto it = prev.find(r.dwIndex); if (it != prev.end()) { din += (DWORD)(r.dwInOctets - it->second.first); dout += (DWORD)(r.dwOutOctets - it->second.second); }
        }
        prev = cur;
        if (g_prevT && dt > 0) { ns.netDown = din / dt; ns.netUp = dout / dt; }
    }
    // pdh: gpu, vram, disk, temperature
    static unsigned tick = 0; bool gpuDue = g_cfg.interval >= 2000 || (tick++ % 2) == 0;   // the GPU counters are the expensive ones: every other sample is enough
    if (!g_quick && PdhOpen() && g_pdh.collect(g_q) == 0) {
        std::vector<std::pair<std::wstring, double>> v;
        if (g_cfg.gpu && gpuDue && PdhArray(g_cGpu, v)) {
            std::map<std::wstring, double> byType;   // all processes added up per engine type; the busiest type is the load
            for (auto& e : v) { size_t p = e.first.find(L"engtype_"); if (p != std::wstring::npos) byType[e.first.substr(p + 8)] += e.second; }
            double mx = 0; for (auto& kv : byType) if (kv.first.rfind(L"3D", 0) == 0 || kv.first.rfind(L"Compute", 0) == 0 || kv.first.rfind(L"VideoDecode", 0) == 0 || kv.first.rfind(L"VideoProcessing", 0) == 0 || kv.first.rfind(L"Copy", 0) == 0) mx = std::max(mx, kv.second);
            ns.gpu = (float)std::min(100.0, mx);
        }
        if (g_cfg.gpu && gpuDue && PdhArray(g_cGpuMem, v)) { double s = 0; for (auto& e : v) s += e.second; if (s > 0) ns.gpuMemGb = (float)(s / 1073741824.0); }
        if (g_cfg.disk) {
            if (PdhArray(g_cDisk, v) && !v.empty()) ns.diskPct = (float)std::min(100.0, v[0].second);
            if (PdhArray(g_cDR, v) && !v.empty()) ns.diskR = v[0].second; if (PdhArray(g_cDW, v) && !v.empty()) ns.diskW = v[0].second;
        }
        if (g_cfg.cpu && PdhArray(g_cTemp, v)) { double mx = 0; for (auto& e : v) mx = std::max(mx, e.second); if (mx > 200) ns.tempC = (float)(mx - 273.15); }
    }
    // frame rate of the window in front
    static ULONGLONG fpsAt = 0;
    if (g_cfg.fps && g_sess) {
        float f = MeasureFps(dt);
        if (f > 0) { ns.fps = ns.fps > 0 ? 0.6f * f + 0.4f * ns.fps : f; fpsAt = now; }   // a little smoothing: the number does not jitter
        else if (now - fpsAt > 3000) ns.fps = -1;                                       // a sample without news keeps the last value for 3 s
    } else ns.fps = -1;
    g_prevT = now;
    ns.sCpu.Push(ns.cpu); if (ns.gpu >= 0) ns.sGpu.Push(ns.gpu); if (ns.fps >= 0) ns.sFps.Push(ns.fps);
    EnterCriticalSection(&g_cs); g_st = std::move(ns); LeaveCriticalSection(&g_cs);
}

// ---- drawing -------------------------------------------------------------------------------------------------------------------------------
IDWriteTextFormat* g_fL = nullptr; IDWriteTextFormat* g_fV = nullptr; float g_fontScale = 0;
float S() { return (GetDpiForSystem() / 96.f) * g_cfg.scale / 100.f; }

std::wstring Rate(double b) { wchar_t t[32]; if (b >= 1048576) swprintf(t, 32, L"%.1f MB/s", b / 1048576); else swprintf(t, 32, L"%.0f KB/s", b / 1024); return t; }

struct Row { std::wstring label, value; D2D1_COLOR_F col; const Series* graph = nullptr; float gmax = 100; float bar = -1; };

std::vector<Row> Rows(const Stats& st) {
    std::vector<Row> r; wchar_t t[96];
    if (g_cfg.cpu) {
        std::wstring v; swprintf(t, 96, L"%.0f%%", st.cpu); v = t;
        if (st.mhz > 0) { swprintf(t, 96, L"  %.1f GHz", st.mhz / 1000); v += t; }
        if (st.tempC > 0) { swprintf(t, 96, L"  %.0f\u00B0C", st.tempC); v += t; }
        r.push_back({ L"CPU", v, D2D1::ColorF(0.36f, 0.68f, 1.f), g_cfg.graph ? &st.sCpu : nullptr, 100.f });
    }
    if (g_cfg.gpu && st.gpu >= 0) {
        swprintf(t, 96, L"%.0f%%", st.gpu); std::wstring v = t; if (st.gpuMemGb > 0) { swprintf(t, 96, L"  %.1f GB", st.gpuMemGb); v += t; }
        r.push_back({ L"GPU", v, D2D1::ColorF(0.40f, 0.85f, 0.50f), g_cfg.graph ? &st.sGpu : nullptr, 100.f });
    }
    if (g_cfg.ram) { swprintf(t, 96, L"%.1f / %.0f GB", st.ramUsedGb, st.ramTotalGb); r.push_back({ L"RAM", t, D2D1::ColorF(0.74f, 0.55f, 1.f), nullptr, 100.f, st.ramPct }); }
    if (g_cfg.net) { swprintf(t, 96, L"\u2193 %ls  \u2191 %ls", Rate(st.netDown).c_str(), Rate(st.netUp).c_str()); r.push_back({ L"NET", t, D2D1::ColorF(0.30f, 0.85f, 0.85f) }); }
    if (g_cfg.disk && st.diskPct >= 0) { swprintf(t, 96, L"%.0f%%  R %ls  W %ls", st.diskPct, Rate(st.diskR).c_str(), Rate(st.diskW).c_str()); r.push_back({ L"SSD", t, D2D1::ColorF(1.f, 0.65f, 0.28f) }); }
    if (g_cfg.bat && st.batt >= 0) { swprintf(t, 96, L"%d%%%ls", st.batt, st.ac ? wh::Tr(L"  laadt") : L""); r.push_back({ L"BAT", t, D2D1::ColorF(0.95f, 0.85f, 0.35f), nullptr, 100.f, (float)st.batt }); }
    if (g_cfg.fps && st.fps >= 0) { swprintf(t, 96, L"%.0f  %.1f ms", st.fps, 1000.0 / st.fps); r.push_back({ L"FPS", t, D2D1::ColorF(1.f, 0.88f, 0.30f), g_cfg.graph ? &st.sFps : nullptr, 0.f }); }
    return r;
}

bool Covered() {   // a game or film fills the screen: reading the screen would cost frames
    HWND f = GetForegroundWindow(); RECT r; if (!f || f == GetShellWindow() || !GetWindowRect(f, &r)) return false;
    wchar_t c[32] = {}; GetClassNameW(f, c, 32); if (!wcscmp(c, L"WorkerW") || !wcsncmp(c, L"whlite", 6)) return false;
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi); RECT u; return UnionRect(&u, &r, &mi.rcMonitor) && EqualRect(&u, &r) && !IsZoomed(f);
}

// How bright the screen is behind each strip of 4 pixels, once per refresh: every line of text picks white or dark for itself.
std::vector<float> g_lum;
void Look(RECT r) {
    const int w = r.right - r.left, h = r.bottom - r.top, n = std::max(1, h / 4); g_lum.resize(n, 0.f);
    if (Covered()) { std::fill(g_lum.begin(), g_lum.end(), 0.f); return; }
    BITMAPINFO bi = {}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), 8, -n, 1, 32, BI_RGB }; void* px = nullptr; HDC s = GetDC(nullptr), d = CreateCompatibleDC(s); HBITMAP b = CreateDIBSection(s, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
    if (b) {
        HGDIOBJ o = SelectObject(d, b); SetStretchBltMode(d, HALFTONE); const bool ok = StretchBlt(d, 0, 0, 8, n, s, r.left, r.top, w, h, SRCCOPY); GdiFlush();
        if (ok) for (int y = 0; y < n; y++) { float q = 0; for (int x = 0; x < 8; x++) { DWORD c = ((DWORD*)px)[y * 8 + x]; q += 0.11f * (c & 255) + 0.59f * (c >> 8 & 255) + 0.30f * (c >> 16 & 255); } g_lum[y] = q / (8 * 255); }
        SelectObject(d, o); DeleteObject(b);
    }
    DeleteDC(d); ReleaseDC(nullptr, s);
}

void Draw() {
    if (!g_win || !g_visible) return;
    Stats st; { EnterCriticalSection(&g_cs); st = g_st; LeaveCriticalSection(&g_cs); }
    float s = S(); auto rows = Rows(st);
    float rowH = 22.f * s, pad = 12.f * s, labW = 44.f * s, valW = 214.f * s, gH = 18.f * s;
    float h = pad * 2; for (auto& r : rows) h += rowH + (r.graph ? gH : 0) + (r.bar >= 0 ? 5.f * s : 0);
    if (g_cfg.cores && !st.core.empty() && g_cfg.cpu) h += 26.f * s;
    if (rows.empty()) { ShowWindow(g_win, SW_HIDE); return; }
    const float m = std::ceil(20.f * s), W = std::ceil(pad * 2 + labW + valW), H = std::ceil(h); const int ww = (int)(W + 2 * m), hh = (int)(H + 2 * m);   // m: room for the shadow
    if (g_layer.W() != ww || g_layer.H() != hh) g_layer.Resize(ww, hh);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi); const float mg = 14 * s;
    const int x = (int)((g_cfg.pos & 1) ? mi.rcMonitor.right - W - mg - m : mi.rcMonitor.left + mg - m), y0 = (int)((g_cfg.pos & 2) ? mi.rcMonitor.bottom - H - mg - 40 * s - m : mi.rcMonitor.top + mg - m);
    SetWindowPos(g_win, HWND_TOPMOST, x, y0, ww, hh, SWP_NOACTIVATE);
    Look({ x + (int)m, y0 + (int)m, x + (int)(m + W), y0 + (int)(m + H) });
    auto* rt = g_layer.Begin(); if (!rt) return;
    if (g_fontScale != s) { gfx::Release(g_fL); gfx::Release(g_fV); g_fL = gfx::Font(L"Segoe UI Variable Text", 12.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD); g_fV = gfx::Font(L"Segoe UI Variable Text", 13.f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD); g_fontScale = s; }
    ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &br);
    if (br) {
        const D2D1_RECT_F box = D2D1::RectF(m, m, m + W, m + H);
        br->SetColor(D2D1::ColorF(0, 0, 0, 1 - g_cfg.clear / 100.f)); rt->FillRoundedRectangle({ box, 14.f * s, 14.f * s }, br);
        br->SetColor(D2D1::ColorF(0.55f, 0.57f, 0.62f, 0.55f)); rt->DrawRoundedRectangle({ D2D1::RectF(box.left + 0.5f, box.top + 0.5f, box.right - 0.5f, box.bottom - 0.5f), 14.f * s, 14.f * s }, br, 1.f);   // a grey that shows on black and on white
        rt->SetTransform(D2D1::Matrix3x2F::Translation(m, m));
        const D2D1_COLOR_F black = D2D1::ColorF(0, 0, 0); bool dark = false;   // dark: this line is written dark, because the page behind it is bright
        auto look = [&](float y0, float y1) { float q = 0; int a = std::clamp((int)(y0 / 4), 0, (int)g_lum.size() - 1), b = std::clamp((int)(y1 / 4), a, (int)g_lum.size() - 1); for (int k = a; k <= b; k++) q += g_lum[k]; static std::map<int, bool> was; bool& w = was[(int)y0]; dark = w = q / (b - a + 1) > (w ? 0.45f : 0.60f); };   // stays as it was in between, so it does not flicker
        auto well = [&](float y0, float y1) { look(y0, y1); return dark ? D2D1::ColorF(0.55f, 0.56f, 0.60f, 0.55f) : D2D1::ColorF(0.25f, 0.26f, 0.29f, 0.72f); };   // what bars and graphs lie in
        auto tone = [&](D2D1_COLOR_F c) { float k = dark ? std::min(1.f, 0.40f / (0.30f * c.r + 0.59f * c.g + 0.11f * c.b)) : 1.f; return D2D1::ColorF(c.r * k, c.g * k, c.b * k); };   // the names keep their colour, deep enough to read on a light page
        auto text = [&](const std::wstring& t, IDWriteTextFormat* f, float x0, float x1, float y, D2D1_COLOR_F c) {
            if (!dark) { br->SetColor(D2D1::ColorF(0, 0, 0, 0.35f)); rt->DrawText(t.c_str(), (UINT32)t.size(), f, D2D1::RectF(x0, y + s, x1, y + rowH + s), br); }   // a soft shadow below the letters
            br->SetColor(c); rt->DrawText(t.c_str(), (UINT32)t.size(), f, D2D1::RectF(x0, y, x1, y + rowH), br);
        };
        float y = pad;
        for (auto& r : rows) {
            look(y, y + rowH);
            text(r.label, g_fL, pad, pad + labW, y, tone(r.col)); text(r.value, g_fV, pad + labW, pad + labW + valW, y, dark ? black : D2D1::ColorF(1, 1, 1));
            y += rowH;
            if (r.bar >= 0) {
                br->SetColor(well(y, y + 4)); rt->FillRoundedRectangle({ D2D1::RectF(pad, y, W - pad, y + 3.f * s), 1.5f * s, 1.5f * s }, br);
                br->SetColor(r.col); rt->FillRoundedRectangle({ D2D1::RectF(pad, y, pad + (W - 2 * pad) * std::clamp(r.bar / 100.f, 0.f, 1.f), y + 3.f * s), 1.5f * s, 1.5f * s }, br);
                y += 5.f * s;
            }
            if (r.graph && r.graph->n > 1) {
                float mx = r.gmax; if (mx <= 0) { mx = 30; for (int i = 0; i < r.graph->n; i++) mx = std::max(mx, r.graph->v[i] * 1.15f); }
                float gx = pad, gw = W - 2 * pad, gy1 = y + gH;
                br->SetColor(well(y, y + gH)); rt->FillRectangle(D2D1::RectF(gx, y, gx + gw, y + gH), br);
                br->SetColor(r.col);
                for (int i = 0; i < r.graph->n; i++) {
                    float bh = std::clamp(r.graph->v[i] / mx, 0.f, 1.f) * (gH - 2.f * s), x0 = gx + gw * (kHist - r.graph->n + i) / kHist;
                    rt->FillRectangle(D2D1::RectF(x0, gy1 - bh, x0 + gw / kHist - 0.6f, gy1), br);
                }
                y += gH;
            }
            if (&r == &rows.front() && g_cfg.cores && !st.core.empty() && g_cfg.cpu) {
                float n = (float)st.core.size(), gap = 2.f * s, cwid = (W - 2 * pad - gap * (n - 1)) / n, ch = 20.f * s;
                const D2D1_COLOR_F track = well(y, y + ch);
                for (int c = 0; c < (int)n; c++) {
                    float x = pad + c * (cwid + gap), fill = std::clamp(st.core[c] / 100.f, 0.f, 1.f) * ch;
                    br->SetColor(track); rt->FillRectangle(D2D1::RectF(x, y + 2.f * s, x + cwid, y + 2.f * s + ch), br);
                    br->SetColor(D2D1::ColorF(0.36f, 0.68f, 1.f)); rt->FillRectangle(D2D1::RectF(x, y + 2.f * s + ch - fill, x + cwid, y + 2.f * s + ch), br);
                }
                y += 26.f * s;
            }
        }
        rt->SetTransform(D2D1::Matrix3x2F::Identity()); br->Release();
    }
    g_layer.End(0);
    if (!IsWindowVisible(g_win)) { ShowWindow(g_win, SW_SHOWNA); }
}

// ---- sampling thread: the counters are slow, so they never run on the thread that draws ---------------------------------------------------------
constexpr UINT WM_STATS = WM_APP + 1;
HANDLE g_wthread = nullptr, g_wstop = nullptr;
DWORD WINAPI Worker(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (g_cfg.fps) EtwStart();
    DWORD wait = 80;   // the first round comes soon and brings what the quick first sample left out
    while (WaitForSingleObject(g_wstop, wait) == WAIT_TIMEOUT) {
        Sample(); PostMessageW(g_win, WM_STATS, 0, 0);
        wait = (DWORD)g_cfg.interval;
    }
    PdhShut();   // the counters were opened on this thread
    return 0;
}
void StopWorker() {
    if (!g_wthread) return;
    SetEvent(g_wstop); WaitForSingleObject(g_wthread, 3000);
    CloseHandle(g_wthread); CloseHandle(g_wstop); g_wthread = g_wstop = nullptr;
}

// ---- window --------------------------------------------------------------------------------------------------------------------------------
void SetVisible(bool v) {
    if (v == g_visible) { if (v) Draw(); return; }
    g_visible = v;
    if (v) {
        g_prevT = 0; g_prevTot = 0; g_prevCore.clear();
        g_quick = true; Sample(); g_quick = false; Draw();
        g_wstop = CreateEventW(nullptr, TRUE, FALSE, nullptr); g_wthread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    } else {
        StopWorker(); ShowWindow(g_win, SW_HIDE);
        EtwStop(); { EnterCriticalSection(&g_cs); g_st.sCpu = Series(); g_st.sGpu = Series(); g_st.sFps = Series(); LeaveCriticalSection(&g_cs); }
        static auto trim = (BOOL(WINAPI*)(HANDLE, SIZE_T, SIZE_T))GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessWorkingSetSize"); if (trim) trim(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    }
}

void LoadCfg() {
    auto& s = wh::S();
    g_cfg.visible = s.Bool(L"Stats.Visible", false);
    std::wstring p = s.Str(L"Stats.Position", L"topleft"); g_cfg.pos = p == L"topright" ? 1 : p == L"bottomleft" ? 2 : p == L"bottomright" ? 3 : 0;
    g_cfg.scale = std::clamp(s.Int(L"Stats.Scale", 100), 60, 200); g_cfg.clear = std::clamp(s.Int(L"Stats.Transparency", 90), 0, 100);
    g_cfg.interval = std::clamp(s.Int(L"Stats.Interval", 1000), 500, 5000);
    g_cfg.graph = s.Bool(L"Stats.Graph", true); g_cfg.cores = s.Bool(L"Stats.Cores", true);
    g_cfg.cpu = s.Bool(L"Stats.ShowCpu", true); g_cfg.gpu = s.Bool(L"Stats.ShowGpu", true); g_cfg.ram = s.Bool(L"Stats.ShowRam", true); g_cfg.net = s.Bool(L"Stats.ShowNet", true);
    g_cfg.disk = s.Bool(L"Stats.ShowDisk", true); g_cfg.bat = s.Bool(L"Stats.ShowBattery", true); g_cfg.fps = s.Bool(L"Stats.ShowFps", true);
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_STATS: if (g_visible) Draw(); return 0;
        case WM_HOTKEY: { bool v = !g_visible; wh::S().SetInt(L"Stats.Visible", v ? 1 : 0); g_cfg.visible = v; SetVisible(v); return 0; }
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_DISPLAYCHANGE: case WM_DPICHANGED: if (g_visible) Draw(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

bool Init() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!F().Init()) return false;
    InitializeCriticalSection(&g_cs); g_csInit = true;
    LoadCfg();
    WNDCLASSW wc = {}; wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = kClass; RegisterClassW(&wc);
    g_win = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_win) return false;
    gfx::G().soft = true;   // a small picture, twice a second: the graphics card would only cost memory
    if (!g_layer.Create(g_win, 10, 10)) return false;
    g_hot = RegisterHotKey(g_win, 1, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_F10) ? 1 : 0;
    if (g_cfg.visible) SetVisible(true);
    return true;
}

void SettingsChanged() {
    LoadCfg();
    if (g_visible) { if (g_cfg.fps) EtwStart(); else EtwStop(); }
    SetVisible(g_cfg.visible);
}

void Uninit() {
    if (g_visible) SetVisible(false);
    if (g_hot) UnregisterHotKey(g_win, 1);
    if (g_win) DestroyWindow(g_win);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    wh::ToolCallbacks cb = { Init, SettingsChanged, Uninit };
    return wh::RunTool(L"mac-stats", cb);
}
