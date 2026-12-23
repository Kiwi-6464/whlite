// Control panel (Wi-Fi, Bluetooth, music, brightness, volume, switches) as flat tiles on one sheet of glass, replaces the default Windows quick-settings flyout.
// ShowControlPanel() blocks like ShowMenu: it returns when the panel is dismissed (click outside, Esc, or focus change).
#pragma once
#include "gfx.h"
#include "skin.h"
#include "media.h"
#include "bluetooth.h"
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.devices.radios.h>
#include <wlanapi.h>
#include <wbemcli.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <devicetopology.h>
#include <vector>
#include <atomic>
#include <string>
#include <algorithm>
#include <cmath>

namespace wh {
namespace cc {
inline gfx::Pacer& Pace() { static gfx::Pacer p; return p; }

inline std::atomic<int> g_wifi{ 0 }, g_bt{ 0 };          // 0 unknown / none, 1 on, 2 off
inline std::atomic<int> g_dark{ 0 };                       // 1 dark apps
inline std::atomic<int> g_bright{ -1 }, g_wantBright{ -1 };   // percent, -1 unknown
inline std::atomic<bool> g_brBusy{ false }, g_radBusy{ false };
inline ULONGLONG g_closeTick = 0;   // when the panel last closed: the click that closed it must not open it again
inline wchar_t g_ssid[80] = L"";
inline int g_startPage = 0;   // for testing the list pages on their own

// ---- radios (WinRT) -------------------------------------------------------------------------------------------------
using namespace ABI::Windows::Devices::Radios;
using namespace ABI::Windows::Foundation;
using namespace ABI::Windows::Foundation::Collections;

inline bool WaitAsync(IUnknown* op) {
    IAsyncInfo* ai = nullptr;
    if (!op || FAILED(op->QueryInterface(__uuidof(IAsyncInfo), (void**)&ai))) return false;
    AsyncStatus st = Started;
    for (int i = 0; i < 500; i++) { ai->get_Status(&st); if (st != Started) break; Sleep(10); }
    ai->Release();
    return st == Completed;
}

inline void ReadSsid() {
    HANDLE h = nullptr; DWORD ver = 0; wchar_t ssid[80] = L"";
    if (WlanOpenHandle(2, nullptr, &ver, &h) != ERROR_SUCCESS) return;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (WlanEnumInterfaces(h, nullptr, &list) == ERROR_SUCCESS && list) {
        for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
            PWLAN_CONNECTION_ATTRIBUTES a = nullptr; DWORD sz = 0; WLAN_OPCODE_VALUE_TYPE vt;
            if (WlanQueryInterface(h, &list->InterfaceInfo[i].InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &sz, (PVOID*)&a, &vt) == ERROR_SUCCESS && a) {
                if (a->isState == wlan_interface_state_connected) {
                    auto& s = a->wlanAssociationAttributes.dot11Ssid;
                    char nb[40] = {}; memcpy(nb, s.ucSSID, std::min<ULONG>(s.uSSIDLength, 32));
                    MultiByteToWideChar(CP_UTF8, 0, nb, -1, ssid, 80);
                }
                WlanFreeMemory(a);
            }
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(h, nullptr);
    AcquireSRWLockExclusive(&g_lock); wcscpy(g_ssid, ssid); ReleaseSRWLockExclusive(&g_lock);
}

inline std::atomic<int> g_radNext{ 0 };   // a switch asked for while the previous one still runs: (kind + 2) * 2 + on, 0 = none
struct RadioJob { int kind; int on; };   // kind 1 = Wi-Fi, 3 = Bluetooth, -1 = every radio (flight mode), 0 = only read

inline void RunRadio(RadioJob job) {
    RoInitialize(RO_INIT_MULTITHREADED);
    HSTRING cls = nullptr; WindowsCreateString(L"Windows.Devices.Radios.Radio", 28, &cls);
    IRadioStatics* st = nullptr;
    if (SUCCEEDED(RoGetActivationFactory(cls, __uuidof(IRadioStatics), (void**)&st)) && st) {
        for (int pass = 0, tries = 0; pass < 2; pass++) {   // pass 0: switch, pass 1: read back
            IAsyncOperation<IVectorView<Radio*>*>* op = nullptr;
            if (FAILED(st->GetRadiosAsync(&op)) || !op) break;
            IVectorView<Radio*>* v = nullptr;
            if (WaitAsync(op)) op->GetResults(&v);
            op->Release();
            unsigned n = 0; if (v) v->get_Size(&n);
            int wifi = 0, bt = 0;
            for (unsigned i = 0; i < n; i++) {
                IRadio* r = nullptr; if (FAILED(v->GetAt(i, &r)) || !r) continue;
                RadioKind k; RadioState s; r->get_Kind(&k); r->get_State((RadioState**)&s);   // header declares get_State with one pointer too many
                if (pass == 0 && job.kind && (job.kind < 0 || (int)k == job.kind)) {
                    IAsyncOperation<RadioAccessStatus>* so = nullptr;
                    if (SUCCEEDED(r->SetStateAsync((RadioState)(job.on ? 1 : 2), &so)) && so) { WaitAsync(so); so->Release(); }
                } else if (pass == 1) {
                    if ((int)k == 1 && !wifi) wifi = (int)s == 1 ? 1 : 2;
                    if ((int)k == 3 && !bt) bt = (int)s == 1 ? 1 : 2;
                }
                r->Release();
            }
            if (v) v->Release();
            int want = job.on ? 1 : 2;   // the new state can take a moment to show: read again, at most 3 s
            if (pass == 1 && job.kind && tries < 15 && (((job.kind == 1 || job.kind < 0) && wifi && wifi != want) || ((job.kind == 3 || job.kind < 0) && bt && bt != want))) { tries++; pass--; Sleep(200); continue; }
            if (pass == 1) { g_wifi = wifi; g_bt = bt; }
        }
        st->Release();
    }
    if (cls) WindowsDeleteString(cls);
    ReadSsid();
    RoUninitialize();
}
inline void (*g_radRun)(RadioJob) = RunRadio;   // the test puts its own here

inline DWORD WINAPI RadioThread(LPVOID p) {
    RadioJob job = *(RadioJob*)p; delete (RadioJob*)p;
    for (;;) {
        g_radRun(job);
        int n = g_radNext.exchange(0); if (n) { job = { n / 2 - 2, n & 1 }; continue; }   // the last click counts
        g_radBusy = false;
        if (!g_radNext.load() || g_radBusy.exchange(true)) break;   // one that came in between
        n = g_radNext.exchange(0); if (!n) { g_radBusy = false; break; } job = { n / 2 - 2, n & 1 };
    }
    if (HWND h = g_notify.load()) PostMessageW(h, WM_STATE, 1, 0);   // 1: the switches are in their new state
    return 0;
}

inline void StartRadio(int kind, int on) {
    if (g_radBusy.exchange(true)) { if (kind) g_radNext = (kind + 2) * 2 + (on ? 1 : 0); return; }
    HANDLE t = CreateThread(nullptr, 0, RadioThread, new RadioJob{ kind, on }, 0, nullptr);
    if (t) CloseHandle(t); else g_radBusy = false;
}

// ---- Wi-Fi networks (wlanapi) ---------------------------------------------------------------------------------------
struct Net { std::wstring ssid, profile; int signal = 0; bool secured = false, connected = false, known = false, enterprise = false, retry = false; int auth = 0, cipher = 0; };
inline std::vector<Net> g_nets;                  // under g_lock
inline wchar_t g_netMsg[96] = L"";                // a line under the list: "Verbinden met ...", "Verbinden mislukt", under g_lock
inline std::atomic<bool> g_netBusy{ false };
struct NetJob { int kind; Net net; std::wstring pass; };   // kind 0 = list (and scan), 1 = connect, 2 = disconnect
inline std::unique_ptr<NetJob> g_netNext;         // under g_lock: what was asked while the worker was busy
inline std::atomic<bool> g_netHurry{ false };     // the worker stops waiting and takes the next job
inline std::wstring g_netWork, g_netRetry;        // under g_lock: the network being (dis)connected; the saved network whose password is wrong

inline void NetMsg(const std::wstring& s) { AcquireSRWLockExclusive(&g_lock); wcsncpy(g_netMsg, s.c_str(), 95); g_netMsg[95] = 0; ReleaseSRWLockExclusive(&g_lock); }
inline std::wstring XmlEscape(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) { if (c == L'&') o += L"&amp;"; else if (c == L'<') o += L"&lt;"; else if (c == L'>') o += L"&gt;"; else if (c == L'"') o += L"&quot;"; else if (c == L'\'') o += L"&apos;"; else o += c; }
    return o;
}

inline void ReadNets(HANDLE h, const GUID& g) {
    PWLAN_AVAILABLE_NETWORK_LIST list = nullptr;
    std::vector<Net> out;
    if (WlanGetAvailableNetworkList(h, &g, 0, nullptr, &list) == ERROR_SUCCESS && list) {
        for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
            auto& a = list->Network[i];
            if (!a.dot11Ssid.uSSIDLength || a.dot11BssType != dot11_BSS_type_infrastructure) continue;   // hidden networks and ad-hoc
            char nb[40] = {}; memcpy(nb, a.dot11Ssid.ucSSID, std::min<ULONG>(a.dot11Ssid.uSSIDLength, 32));
            wchar_t ws[80] = L""; MultiByteToWideChar(CP_UTF8, 0, nb, -1, ws, 80);
            Net n; n.ssid = ws; n.profile = a.strProfileName; n.signal = (int)a.wlanSignalQuality;
            n.secured = a.bSecurityEnabled != FALSE; n.connected = (a.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0; n.known = (a.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0;
            n.auth = (int)a.dot11DefaultAuthAlgorithm; n.cipher = (int)a.dot11DefaultCipherAlgorithm;
            n.enterprise = n.auth == DOT11_AUTH_ALGO_RSNA || n.auth == DOT11_AUTH_ALGO_WPA || n.auth == 8 /* WPA3 enterprise */;
            bool merged = false;   // one line per network name: the entry with a profile, or the strongest
            for (auto& o : out) if (o.ssid == n.ssid) {
                merged = true;
                if (n.connected) o.connected = true;
                if (n.known && !o.known) { o.known = true; o.profile = n.profile; }
                o.signal = std::max(o.signal, n.signal);
            }
            if (!merged) out.push_back(n);
        }
        WlanFreeMemory(list);
    }
    std::stable_sort(out.begin(), out.end(), [](const Net& a, const Net& b) { if (a.connected != b.connected) return a.connected; if (a.known != b.known) return a.known; return a.signal > b.signal; });
    AcquireSRWLockExclusive(&g_lock); for (auto& o : out) o.retry = !g_netRetry.empty() && o.ssid == g_netRetry; g_nets.swap(out); ReleaseSRWLockExclusive(&g_lock);
    if (HWND w = g_notify.load()) PostMessageW(w, WM_STATE, 0, 0);
}

inline bool Connected(HANDLE h, const GUID& g, const std::wstring& ssid) {
    PWLAN_CONNECTION_ATTRIBUTES a = nullptr; DWORD sz = 0; WLAN_OPCODE_VALUE_TYPE vt; bool ok = false;
    if (WlanQueryInterface(h, &g, wlan_intf_opcode_current_connection, nullptr, &sz, (PVOID*)&a, &vt) == ERROR_SUCCESS && a) {
        if (a->isState == wlan_interface_state_connected) {
            auto& s = a->wlanAssociationAttributes.dot11Ssid;
            char nb[40] = {}; memcpy(nb, s.ucSSID, std::min<ULONG>(s.uSSIDLength, 32));
            wchar_t ws[80] = L""; MultiByteToWideChar(CP_UTF8, 0, nb, -1, ws, 80);
            ok = ssid == ws;
        }
        WlanFreeMemory(a);
    }
    return ok;
}

// What Windows reports about the attempt to connect: it says at once that it worked or why not, instead of us waiting for a time-out.
struct NetWatch { std::wstring ssid; HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr); std::atomic<int> state{ 0 }; std::atomic<DWORD> reason{ 0 }; ~NetWatch() { CloseHandle(ev); } };   // state 1 = connected, 2 = failed
inline std::wstring SsidText(const DOT11_SSID& s) { char nb[40] = {}; memcpy(nb, s.ucSSID, std::min<ULONG>(s.uSSIDLength, 32)); wchar_t ws[80] = L""; MultiByteToWideChar(CP_UTF8, 0, nb, -1, ws, 80); return ws; }
inline void WINAPI OnWlan(PWLAN_NOTIFICATION_DATA d, PVOID c) {
    if (!d || d->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM || !d->pData || d->dwDataSize < sizeof(WLAN_CONNECTION_NOTIFICATION_DATA) - sizeof(WCHAR)) return;
    if (d->NotificationCode != wlan_notification_acm_connection_complete && d->NotificationCode != wlan_notification_acm_connection_attempt_fail) return;
    auto* w = (NetWatch*)c; auto* q = (WLAN_CONNECTION_NOTIFICATION_DATA*)d->pData;
    if (SsidText(q->dot11Ssid) != w->ssid) return;
    if (q->wlanReasonCode) w->reason = q->wlanReasonCode;
    w->state = d->NotificationCode == wlan_notification_acm_connection_complete && !q->wlanReasonCode ? 1 : 2; SetEvent(w->ev);
}
inline bool KeyReason(DWORD r) { return (r & 0xFFFF0000) == 0x00040000; }   // the security part of Windows' reasons (key exchange, suspected wrong password)

inline std::wstring ProfileXml(const Net& n, const std::wstring& pass) {   // a profile like the one Windows makes
    bool key = n.secured && n.auth != 10;   // 10: "enhanced open", encrypted without a password
    const wchar_t* auth = n.auth == DOT11_AUTH_ALGO_RSNA_PSK ? L"WPA2PSK" : n.auth == DOT11_AUTH_ALGO_WPA_PSK ? L"WPAPSK" : n.auth == 9 ? L"WPA3SAE" : n.auth == 10 ? L"OWE" : L"open";
    const wchar_t* enc = !n.secured ? L"none" : n.cipher == DOT11_CIPHER_ALGO_TKIP ? L"TKIP" : L"AES";
    std::wstring x = L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" + XmlEscape(n.known && !n.profile.empty() ? n.profile : n.ssid) +
        L"</name><SSIDConfig><SSID><name>" + XmlEscape(n.ssid) + L"</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode>"
        L"<MSM><security><authEncryption><authentication>" + auth + L"</authentication><encryption>" + enc + L"</encryption><useOneX>false</useOneX></authEncryption>";
    if (key) x += L"<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>" + XmlEscape(pass) + L"</keyMaterial></sharedKey>";
    return x + L"</security></MSM></WLANProfile>";
}

inline void NetConnect(HANDLE h, const GUID& g, NetJob& job) {
    Net& n = job.net; std::wstring prof = n.known && !n.profile.empty() ? n.profile : n.ssid, old; bool made = false;
    if (Connected(h, g, n.ssid)) { NetMsg(L""); return; }
    NetMsg(wh::Tr(L"Verbinden met ") + n.ssid + L"\u2026"); Poke();
    if (!n.known || !job.pass.empty()) {
        LPWSTR x0 = nullptr; if (n.known && WlanGetProfile(h, &g, prof.c_str(), nullptr, &x0, nullptr, nullptr) == ERROR_SUCCESS && x0) { old = x0; WlanFreeMemory(x0); }   // put back when the new password is wrong
        std::wstring x = ProfileXml(n, job.pass); DWORD reason = 0;
        made = WlanSetProfile(h, &g, 0, x.c_str(), nullptr, TRUE, nullptr, &reason) == ERROR_SUCCESS;
        SecureZeroMemory(&x[0], x.size() * sizeof(wchar_t));
        if (!made) { NetMsg(wh::Tr(L"Dit netwerk lukt hier niet: open het in Windows")); return; }
    }
    NetWatch w; w.ssid = n.ssid; bool ok = false;
    WlanRegisterNotification(h, WLAN_NOTIFICATION_SOURCE_ACM, TRUE, OnWlan, &w, nullptr, nullptr);
    WLAN_CONNECTION_PARAMETERS cp = {}; cp.wlanConnectionMode = wlan_connection_mode_profile; cp.strProfile = prof.c_str(); cp.dot11BssType = dot11_BSS_type_any;
    bool asked = WlanConnect(h, &g, &cp, nullptr) == ERROR_SUCCESS;
    for (int i = 0; asked && i < 100 && !w.state && !ok && !g_netHurry; i++) { WaitForSingleObject(w.ev, 200); if (i % 5 == 4) ok = Connected(h, g, n.ssid); }   // at most 20 s
    WlanRegisterNotification(h, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
    ok = ok || w.state == 1;
    bool key = !ok && n.secured && (KeyReason(w.reason) || (made && w.state == 2));
    if (!ok && made) { if (old.empty()) WlanDeleteProfile(h, &g, prof.c_str(), nullptr); else { DWORD r = 0; WlanSetProfile(h, &g, 0, old.c_str(), nullptr, TRUE, nullptr, &r); } }   // a wrong password is not kept
    AcquireSRWLockExclusive(&g_lock); if (key && n.known) g_netRetry = n.ssid; else if (ok && g_netRetry == n.ssid) g_netRetry.clear(); ReleaseSRWLockExclusive(&g_lock);
    if (ok) NetMsg(L""); else if (!g_netHurry) NetMsg(key ? wh::Tr(L"Het wachtwoord klopt niet. Probeer het opnieuw") : wh::Tr(L"Geen verbinding: te zwak signaal of geen antwoord"));
    if (!old.empty()) SecureZeroMemory(&old[0], old.size() * sizeof(wchar_t));
}

inline bool Pause(int ms) { for (; ms > 0 && !g_netHurry && g_notify.load(); ms -= 50) Sleep(50); return !g_netHurry && g_notify.load(); }

inline void RunNet(NetJob& job) {
    if (job.kind == 0) for (int i = 0; i < 100 && g_radBusy && !g_netHurry; i++) Sleep(50);   // Wi-Fi is just being switched on
    HANDLE h = nullptr; DWORD ver = 0; GUID g = {}; bool have = false;
    if (WlanOpenHandle(2, nullptr, &ver, &h) == ERROR_SUCCESS) {
        PWLAN_INTERFACE_INFO_LIST l = nullptr;
        if (WlanEnumInterfaces(h, nullptr, &l) == ERROR_SUCCESS && l) { if (l->dwNumberOfItems) { g = l->InterfaceInfo[0].InterfaceGuid; have = true; } WlanFreeMemory(l); }
    }
    if (!have) { AcquireSRWLockExclusive(&g_lock); g_nets.clear(); ReleaseSRWLockExclusive(&g_lock); }
    else if (job.kind == 0) {
        ReadNets(h, g);                         // what Windows knows already: at once
        WlanScan(h, &g, nullptr, nullptr, nullptr);
        for (int i = 0; i < 4 && Pause(1000); i++) ReadNets(h, g);   // and what the new scan finds
    } else if (job.kind == 2) {
        WlanDisconnect(h, &g, nullptr); NetMsg(L"");
        for (int i = 0; i < 30 && Connected(h, g, job.net.ssid); i++) Sleep(100);
        ReadNets(h, g); ReadSsid();
    } else { NetConnect(h, g, job); ReadNets(h, g); ReadSsid(); }
    if (h) WlanCloseHandle(h, nullptr);
}
inline void (*g_netRun)(NetJob&) = RunNet;   // the test puts its own here

inline DWORD WINAPI NetThread(LPVOID q) {
    std::unique_ptr<NetJob> job((NetJob*)q);
    while (job) {
        if (job->kind) { AcquireSRWLockExclusive(&g_lock); g_netWork = job->net.ssid; ReleaseSRWLockExclusive(&g_lock); Poke(); }
        g_netRun(*job);
        if (!job->pass.empty()) SecureZeroMemory(&job->pass[0], job->pass.size() * sizeof(wchar_t));
        AcquireSRWLockExclusive(&g_lock); g_netWork.clear(); job = std::move(g_netNext); g_netHurry = false; if (!job) g_netBusy = false; ReleaseSRWLockExclusive(&g_lock);
    }
    Poke();
    return 0;
}

// Asked while the worker is busy: a click on Connect goes first (the search is cut short), a new search only waits its turn.
inline void StartNet(NetJob* j) {
    AcquireSRWLockExclusive(&g_lock);
    bool busy = g_netBusy.exchange(true);
    if (busy) { if (j->kind || !g_netNext) { g_netNext.reset(j); if (j->kind) g_netHurry = true; } else delete j; }
    ReleaseSRWLockExclusive(&g_lock);
    if (busy) return;
    HANDLE t = CreateThread(nullptr, 0, NetThread, j, 0, nullptr);
    if (t) CloseHandle(t); else { delete j; g_netBusy = false; }
}

// ---- brightness (WMI, the way Windows itself does it for laptop panels) ---------------------------------------------
inline int WmiBrightness(int set) {   // set < 0: read; returns the current percent or -1
    IWbemLocator* loc = nullptr; IWbemServices* svc = nullptr; int result = -1;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)&loc)) || !loc) return -1;
    BSTR ns = SysAllocString(L"ROOT\\WMI");
    HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
    SysFreeString(ns); loc->Release();
    if (FAILED(hr) || !svc) return -1;
    CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    BSTR wql = SysAllocString(L"WQL");
    if (set < 0) {
        BSTR q = SysAllocString(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
        IEnumWbemClassObject* en = nullptr;
        if (SUCCEEDED(svc->ExecQuery(wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            IWbemClassObject* o = nullptr; ULONG n = 0;
            if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &o, &n)) && o) {
                VARIANT v; VariantInit(&v);
                if (SUCCEEDED(o->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) result = v.vt == VT_UI1 ? v.bVal : (int)v.lVal;
                VariantClear(&v); o->Release();
            }
            en->Release();
        }
        SysFreeString(q);
    } else {
        BSTR q = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
        IEnumWbemClassObject* en = nullptr;
        if (SUCCEEDED(svc->ExecQuery(wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            IWbemClassObject* o = nullptr; ULONG n = 0;
            if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &o, &n)) && o) {
                VARIANT path; VariantInit(&path);
                IWbemClassObject* cls = nullptr; IWbemClassObject* sig = nullptr; IWbemClassObject* in = nullptr;
                BSTR cn = SysAllocString(L"WmiMonitorBrightnessMethods");
                if (SUCCEEDED(o->Get(L"__PATH", 0, &path, nullptr, nullptr)) && SUCCEEDED(svc->GetObject(cn, 0, nullptr, &cls, nullptr)) && cls &&
                    SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &sig, nullptr)) && sig && SUCCEEDED(sig->SpawnInstance(0, &in)) && in) {
                    VARIANT t, b; VariantInit(&t); VariantInit(&b);
                    t.vt = VT_I4; t.lVal = 1; b.vt = VT_UI1; b.bVal = (BYTE)std::clamp(set, 0, 100);
                    in->Put(L"Timeout", 0, &t, 0); in->Put(L"Brightness", 0, &b, 0);
                    BSTR mn = SysAllocString(L"WmiSetBrightness");
                    if (SUCCEEDED(svc->ExecMethod(path.bstrVal, mn, 0, nullptr, in, nullptr, nullptr))) result = set;
                    SysFreeString(mn);
                }
                SysFreeString(cn);
                if (in) in->Release(); if (sig) sig->Release(); if (cls) cls->Release();
                VariantClear(&path); o->Release();
            }
            en->Release();
        }
        SysFreeString(q);
    }
    SysFreeString(wql);
    svc->Release();
    return result;
}

inline DWORD WINAPI BrightThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        int w = g_wantBright.exchange(-1);
        if (w < 0) {
            int cur = WmiBrightness(-1);   // initial read (also runs once when nothing is waiting)
            if (cur >= 0) g_bright = cur;
            if (HWND h = g_notify.load()) PostMessageW(h, WM_STATE, 0, 0);
            g_brBusy = false;
            if (g_wantBright.load() < 0 || g_brBusy.exchange(true)) break;
            continue;
        }
        WmiBrightness(w);
    }
    CoUninitialize();
    return 0;
}

inline void StartBright() {
    if (g_brBusy.exchange(true)) return;
    HANDLE t = CreateThread(nullptr, 0, BrightThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else g_brBusy = false;
}

inline void SetBrightness(int pct) { g_bright = pct; g_wantBright = pct; StartBright(); }

// ---- small helpers ----------------------------------------------------------------------------------------------------
inline bool DarkMode() {
    DWORD v = 1, n = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &n);
    return v == 0;
}
inline void SetDarkMode(bool dark) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    DWORD v = dark ? 0 : 1;
    RegSetValueExW(k, L"AppsUseLightTheme", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    RegSetValueExW(k, L"SystemUsesLightTheme", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    RegCloseKey(k);
    DWORD_PTR r; SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 200, &r);
}

// ---- panel ------------------------------------------------------------------------------------------------------------
struct Panel {
    HWND hwnd = nullptr;
    gfx::Surface surf; Glass back; SharedMedia media = {}; ID2D1Bitmap* cover = nullptr;
    IDWriteTextFormat *font = nullptr, *small = nullptr, *icons = nullptr, *bigIcons = nullptr, *title = nullptr;
    float dpi = 1.f, ox = 0, oy = 0;
    ULONGLONG t0 = 0, lastPoll = 0, lastBat = 0;
    bool done = false, dirty = true, btnDown = true, escDown = true;
    int hover = -1;      // see HitTest
    int drag = 0;        // 1 volume, 2 brightness
    IAudioEndpointVolume* vol = nullptr;
    float volume = 0; bool muted = false;
    int battery = -1; bool charging = false;
    int after = 0;       // action to run once the panel is gone: 1 project, 2 screenshot, 3 lock
    int page = 0;        // 0 the panel, 1 the Wi-Fi networks, 2 the Bluetooth devices
    float scroll = 0;    // list pages: how far the list is scrolled
    std::vector<Net> nets; std::vector<Bt> bts;   // list pages: the rows on screen (they do not jump while one is open or under the pointer)
    std::wstring selKey; int prev = -1; float open = 1.f;   // the open row by name; the row folding in; how far the open row is folded out (0..1)
    float scrollTo = 0; ULONGLONG pageT0 = 0, lastFrame = 0, lastScan = 0; int press = -1; HWND before = nullptr;
    int sel = -1;        // list pages: the open row (it shows its button, and for a new secured network the password field)
    std::wstring pass;   // the password typed for the open row
    bool typing = false, showPass = false;
};

// Everything lies on a grid of four round buttons wide.
constexpr float kCell = 68.f, kGut = 11.f, kBar = 58.f, kFoot = 30.f, kFrame = 14.f, kMargin = kFrame + 26.f, kGap = 8.f;   // kFrame: how far the glass reaches around the tiles
constexpr float kW = 4 * kCell + 3 * kGut, kH = 4 * kCell + 2 * kBar + 6 * kGut + kFoot;

inline D2D1_RECT_F Grid(int col, int row, int cols, int rows = 1) { float q = kCell + kGut; return D2D1::RectF(col * q, row * q, (col + cols) * q - kGut, (row + rows) * q - kGut); }
inline D2D1_RECT_F Tile(int i) { return Grid(0, i, 2); }   // Wi-Fi, Bluetooth
inline D2D1_RECT_F MediaTile() { return Grid(2, 0, 2, 2); }
inline D2D1_RECT_F Small(int i) { return i < 4 ? Grid(i, 2, 1) : i < 6 ? Grid(i - 4, 3, 1) : Grid(2, 3, 2); }
inline D2D1_RECT_F Card(int i) { float y = 4 * (kCell + kGut) + (i ? 0.f : kBar + kGut); return D2D1::RectF(0, y, kW, y + kBar); }   // 0 volume, 1 brightness (above it)
inline D2D1_RECT_F Track(int i) { D2D1_RECT_F c = Card(i); return D2D1::RectF(c.left + 48.f, c.top + 39.f, c.right - 48.f, c.top + 39.f); }
inline D2D1_RECT_F Foot(int i) { return i ? D2D1::RectF(kW / 2 - 12.f, kH - kFoot, kW / 2 + 108.f, kH) : D2D1::RectF(kW / 2 - 108.f, kH - kFoot, kW / 2 - 12.f - kGut, kH); }   // battery, settings
inline D2D1_POINT_2F Transport(int i) { D2D1_RECT_F m = MediaTile(); return { (m.left + m.right) / 2 + (i - 1) * 40.f, m.bottom - 27.f }; }   // previous, play, next
inline bool In(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

// list pages: a header (back, title, switch), the rows, and the footer
constexpr float kListTop = 62.f, kListBottom = kH - 58.f, kRowH = 48.f, kOpenH = 46.f;
inline D2D1_RECT_F Footer() { return D2D1::RectF(14.f, kH - 50.f, kW - 14.f, kH - 14.f); }
inline D2D1_RECT_F Back() { return D2D1::RectF(14.f, 14.f, 50.f, 50.f); }
inline D2D1_RECT_F Switch() { return D2D1::RectF(kW - 62.f, 22.f, kW - 18.f, 44.f); }
inline int Rows(Panel& p) { return (int)(p.page == 1 ? p.nets.size() : p.bts.size()); }
inline float Extra(Panel& p, int i) { return i < 0 ? 0.f : i == p.sel ? kOpenH * p.open : i == p.prev ? kOpenH * (1.f - p.open) : 0.f; }   // height the row has unfolded
inline D2D1_RECT_F Row(Panel& p, int i) {
    float y = kListTop - p.scroll + i * kRowH + (p.sel < i ? Extra(p, p.sel) : 0.f) + (p.prev < i ? Extra(p, p.prev) : 0.f);
    return D2D1::RectF(14.f, y, kW - 14.f, y + kRowH + Extra(p, i));
}
inline float MaxScroll(Panel& p) { float h = Rows(p) * kRowH + (p.sel >= 0 ? kOpenH : 0.f); return std::max(0.f, h - (kListBottom - kListTop)); }
inline const std::wstring& Key(const Net& n) { return n.ssid; }
inline const std::wstring& Key(const Bt& b) { return b.id; }

// Takes the newest list over. While a row is open or under the pointer the rows keep their place: what is gone goes, what is new comes last.
template <class T> inline void Merge(std::vector<T>& rows, std::vector<T> now, const std::wstring& keep, bool still) {
    if (still) {
        std::vector<T> out;
        for (auto& r : rows) { auto f = std::find_if(now.begin(), now.end(), [&](const T& n) { return Key(n) == Key(r); }); if (f != now.end()) { out.push_back(*f); now.erase(f); } else if (!keep.empty() && Key(r) == keep) out.push_back(r); }
        for (auto& n : now) out.push_back(n);
        rows.swap(out);
    } else rows.swap(now);
}
inline void TakeLists(Panel& p) {
    if (!p.page) return;
    bool still = p.sel >= 0 || p.hover >= 100 || p.press >= 100;
    AcquireSRWLockShared(&g_lock); auto n = g_nets; auto b = g_bts; ReleaseSRWLockShared(&g_lock);
    if (p.page == 1) Merge(p.nets, std::move(n), p.selKey, still); else Merge(p.bts, std::move(b), p.selKey, still);
    p.sel = -1; p.prev = -1;
    if (!p.selKey.empty()) for (int i = 0; i < Rows(p); i++) if ((p.page == 1 ? Key(p.nets[i]) : Key(p.bts[i])) == p.selKey) p.sel = i;
    if (p.sel < 0) { p.selKey.clear(); p.typing = false; }
    p.scrollTo = std::clamp(p.scrollTo, 0.f, MaxScroll(p));
}
inline D2D1_RECT_F RowButton(Panel& p) { D2D1_RECT_F r = Row(p, p.sel); return D2D1::RectF(r.right - 112.f, r.top + kRowH + 6.f, r.right - 10.f, r.top + kRowH + 36.f); }
inline D2D1_RECT_F PassField(Panel& p) { D2D1_RECT_F r = Row(p, p.sel); return D2D1::RectF(r.left + 10.f, r.top + kRowH + 6.f, r.right - 120.f, r.top + kRowH + 36.f); }
inline bool NeedsPass(const Net& n) { return !n.connected && (!n.known || n.retry) && n.secured && !n.enterprise && n.auth != 10; }
struct SmallDef { const wchar_t* glyph; const wchar_t* label; };
inline const SmallDef kSmall[7] = {
    { L"\uE708", wh::Tr(L"Donkere modus") }, { L"\uE709", wh::Tr(L"Vliegtuigstand") }, { L"\uF08C", wh::Tr(L"Nachtlicht") }, { L"\uE704", L"Hotspot" }, { L"\uE70F", wh::Tr(L"Knippen") }, { L"\uE72E", wh::Tr(L"Vergrendelen") }, { L"\uE7F4", wh::Tr(L"Projecteren") } };

inline int HitTest(Panel& p, float x, float y) {
    if (p.page) {   // 30 back, 31 switch, 32 footer, 33 the open row's button, 34 its password field, 35 show the password, 100 + i a row
        if (In(Back(), x, y)) return 30;
        if (In(Switch(), x, y)) return 31;
        if (In(Footer(), x, y)) return 32;
        if (y < kListTop || y >= kListBottom) return -1;
        if (p.sel >= 0) {
            if (In(RowButton(p), x, y)) return 33;
            D2D1_RECT_F f = PassField(p);
            if (p.page == 1 && p.sel < (int)p.nets.size() && NeedsPass(p.nets[p.sel]) && In(f, x, y)) return x > f.right - 30.f ? 35 : 34;
        }
        int n = Rows(p);
        for (int i = 0; i < n; i++) if (In(Row(p, i), x, y)) return 100 + i;
        return -1;
    }
    for (int i = 0; i < 2; i++) {
        D2D1_RECT_F t = Tile(i);
        if (In(t, x, y)) return x < t.left + 60.f ? i : 2 + i;   // the round icon switches it, the rest unfolds the list (a slip must not cut the connection)
    }
    D2D1_RECT_F c = Card(0);
    if (x >= c.left + 4.f && x < c.left + 38.f && y >= c.top + 24.f && y < c.bottom) return 4;
    for (int i = 0; i < 7; i++) if (In(Small(i), x, y)) return 10 + i;
    for (int i = 0; i < 2; i++) if (In(Foot(i), x, y)) return 20 + i;
    for (int i = 0; i < 3; i++) { D2D1_POINT_2F t = Transport(i); if (p.media.has && std::fabs(x - t.x) < 20.f && std::fabs(y - t.y) < 20.f) return 40 + i; }
    return -1;
}

inline float SliderValue(int i, float x) { D2D1_RECT_F t = Track(i); return std::clamp((x - t.left) / (t.right - t.left), 0.f, 1.f); }

inline void ReadVolume(Panel& p) {
    if (!p.vol) return;
    float v = 0; BOOL m = FALSE;
    if (SUCCEEDED(p.vol->GetMasterVolumeLevelScalar(&v))) p.volume = v;
    if (SUCCEEDED(p.vol->GetMute(&m))) p.muted = m != FALSE;
}

inline void Paint(Panel& p, ID2D1DeviceContext* rt) {
    float dpi = p.dpi, m = kMargin * dpi;
    auto ease = [](float t) { t = 1.f - std::clamp(t, 0.f, 1.f); return 1.f - t * t * t; };
    ULONGLONG now = gfx::Ms(); float e = ease((now - p.t0) / 180.f), sc = 0.92f + 0.08f * e;
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(p.ox, p.oy)));
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &br);
    { float o = kFrame * dpi; SkinBody(rt, D2D1::RectF(m - o, m - o, m + kW * dpi + o, m + kH * dpi + o), 40.f * dpi, dpi, e); }
    auto R = [&](D2D1_RECT_F r) { return D2D1::RectF(m + r.left * dpi, m + r.top * dpi, m + r.right * dpi, m + r.bottom * dpi); };
    if (p.page && p.pageT0) {   // the list slides in from the right
        float q = std::min(1.f, (gfx::Ms() - p.pageT0) / 200.f), z = (1.f - q) * (1.f - q) * (1.f - q);
        D2D1_MATRIX_3X2_F was; rt->GetTransform(&was); rt->SetTransform(D2D1::Matrix3x2F::Translation(26.f * dpi * z, 0) * *D2D1::Matrix3x2F::ReinterpretBaseType(&was)); e *= 1.f - z;
    }
    D2D1_COLOR_F accent = D2D1::ColorF(0.04f, 0.52f, 1.f, e);

    if (p.page) {
        bool wifi = p.page == 1;
        int radio = wifi ? g_wifi.load() : g_bt.load();
        // header: back, title, switch
        br->SetColor(SkinInk((p.hover == 30 ? 0.13f : 0.f) * e));
        rt->FillRoundedRectangle({ R(Back()), 10.f * dpi, 10.f * dpi }, br);
        br->SetColor(SkinInk(0.9f * e));
        rt->DrawText(L"\uE72B", 1, p.icons, R(Back()), br);
        const wchar_t* ttl = wifi ? L"Wi-Fi" : L"Bluetooth";
        D2D1_RECT_F tr = R(D2D1::RectF(58.f, 14.f, kW - 70.f, 50.f));
        p.font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        rt->DrawText(ttl, (UINT32)wcslen(ttl), p.font, tr, br);
        if (radio == 1 && (wifi ? g_netBusy.load() : g_btScan.load())) { br->SetColor(SkinInk(0.5f * e)); p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); rt->DrawText(wh::Tr(L"zoeken\u2026"), 7, p.small, R(D2D1::RectF(wifi ? 104.f : 138.f, 14.f, kW - 70.f, 51.f)), br); p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR); }
        p.font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
        {
            D2D1_RECT_F s = R(Switch()); float hh = (s.bottom - s.top) / 2.f; bool on = radio == 1;
            br->SetColor(on ? accent : SkinInk((p.hover == 31 ? 0.28f : 0.2f) * e));
            rt->FillRoundedRectangle({ s, hh, hh }, br);
            br->SetColor(D2D1::ColorF(1, 1, 1, e));
            float kx = on ? s.right - hh : s.left + hh;
            rt->FillEllipse({ { kx, (s.top + s.bottom) / 2.f }, hh - 4.f * dpi, hh - 4.f * dpi }, br);
        }
        br->SetColor(SkinInk(0.10f * e));
        rt->FillRectangle(R(D2D1::RectF(14.f, kListTop - 6.f, kW - 14.f, kListTop - 5.f)), br);
        // rows
        auto& nets = p.nets; auto& bts = p.bts; wchar_t msg[96]; std::wstring busy;
        AcquireSRWLockShared(&g_lock); wcscpy(msg, g_netMsg); busy = wifi ? g_netWork : g_btWork; ReleaseSRWLockShared(&g_lock);
        int n = wifi ? (int)nets.size() : (int)bts.size();
        rt->PushAxisAlignedClip(R(D2D1::RectF(0.f, kListTop - 4.f, kW, kListBottom)), D2D1_ANTIALIAS_MODE_ALIASED);
        const wchar_t* empty = radio == 2 ? (wifi ? wh::Tr(L"Wi-Fi staat uit") : wh::Tr(L"Bluetooth staat uit")) : radio == 0 ? wh::Tr(L"Niet beschikbaar op deze pc")
                              : wifi ? (g_netBusy.load() ? wh::Tr(L"Netwerken zoeken\u2026") : wh::Tr(L"Geen netwerken gevonden")) : (g_btScan.load() ? wh::Tr(L"Apparaten zoeken\u2026") : wh::Tr(L"Niets gevonden. Zet je apparaat in koppelstand"));
        if (radio != 1 || n == 0) {
            br->SetColor(SkinInk(0.55f * e));
            p.small->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            rt->DrawText(empty, (UINT32)wcslen(empty), p.small, R(D2D1::RectF(14.f, kListTop + 40.f, kW - 14.f, kListTop + 70.f)), br);
            p.small->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            n = 0;
        }
        for (int i = 0; i < n; i++) {
            D2D1_RECT_F lr = Row(p, i);
            if (lr.bottom < kListTop - 4.f || lr.top > kListBottom) continue;
            D2D1_RECT_F r = R(lr);
            bool work = !busy.empty() && busy == (wifi ? nets[i].ssid : bts[i].id);
            bool open = i == p.sel, hov = p.hover == 100 + i;
            bool conn = wifi ? nets[i].connected : bts[i].connected;
            br->SetColor(SkinInk((open ? 0.08f + 0.02f * p.open : hov ? 0.08f : i == p.prev ? 0.10f * (1.f - p.open) : 0.f) * e));
            rt->FillRoundedRectangle({ r, 12.f * dpi, 12.f * dpi }, br);
            float cy = r.top + kRowH * dpi / 2.f, ix = r.left + 26.f * dpi;
            if (wifi) {   // signal: four bars
                int bars = nets[i].signal >= 80 ? 4 : nets[i].signal >= 55 ? 3 : nets[i].signal >= 30 ? 2 : 1;
                for (int k = 0; k < 4; k++) {
                    float bh = (5.f + k * 3.5f) * dpi, bx = ix - 9.f * dpi + k * 5.f * dpi;
                    br->SetColor(SkinInk((k < bars ? 0.95f : 0.25f) * e));
                    rt->FillRoundedRectangle({ D2D1::RectF(bx, cy + 7.f * dpi - bh, bx + 3.f * dpi, cy + 7.f * dpi), 1.f * dpi, 1.f * dpi }, br);
                }
            } else {
                ULONG major = (bts[i].cod >> 8) & 0x1F, minor = bts[i].cod & 0xFC;
                const wchar_t* g = major == 4 ? L"\uE7F6" : major == 2 ? L"\uE8EA" : major == 5 && (minor & 0x40) ? L"\uE765" : major == 5 && (minor & 0x80) ? L"\uE962" : L"\uE702";
                br->SetColor(SkinInk(0.9f * e));
                rt->DrawText(g, 1, p.bigIcons, D2D1::RectF(ix - 16.f * dpi, cy - 16.f * dpi, ix + 16.f * dpi, cy + 16.f * dpi), br);
            }
            float tx = r.left + 52.f * dpi, tw = r.right - 40.f * dpi - tx;
            const std::wstring& name = wifi ? nets[i].ssid : bts[i].name;
            br->SetColor(SkinInk(0.96f * e));
            rt->DrawText(name.c_str(), (UINT32)name.size(), p.font, D2D1::RectF(tx, cy - 22.f * dpi, tx + tw, cy + 1.f * dpi), br);
            std::wstring sub;
            if (wifi) sub = work ? (conn ? wh::Tr(L"Verbinding verbreken\u2026") : wh::Tr(L"Verbinden\u2026")) : conn ? wh::Tr(L"Verbonden") : nets[i].enterprise ? wh::Tr(L"Bedrijfsnetwerk") : nets[i].retry ? wh::Tr(L"Wachtwoord klopt niet meer") : nets[i].known ? wh::Tr(L"Opgeslagen") : nets[i].secured ? wh::Tr(L"Beveiligd") : wh::Tr(L"Open netwerk");
            else sub = work ? (conn ? wh::Tr(L"Verbinding verbreken\u2026") : bts[i].paired ? wh::Tr(L"Verbinden\u2026") : wh::Tr(L"Koppelen\u2026")) : conn ? wh::Tr(L"Verbonden") : bts[i].paired ? wh::Tr(L"Gekoppeld") : wh::Tr(L"Nieuw in de buurt");
            br->SetColor(conn ? (SkinLight() ? D2D1::ColorF(0.f, 0.38f, 0.82f, e) : D2D1::ColorF(0.45f, 0.75f, 1.f, e)) : SkinInk(0.55f * e));
            rt->DrawText(sub.c_str(), (UINT32)sub.size(), p.small, D2D1::RectF(tx, cy + 1.f * dpi, tx + tw, cy + 20.f * dpi), br);
            if (wifi && nets[i].secured) { br->SetColor(SkinInk(0.45f * e)); rt->DrawText(L"\uE72E", 1, p.icons, D2D1::RectF(r.right - 34.f * dpi, cy - 12.f * dpi, r.right - 10.f * dpi, cy + 12.f * dpi), br); }
            if (!open) continue;
            rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);   // while it unfolds
            // the open row: its button, and the password field for a new secured network
            const wchar_t* bl;
            bool needPass = wifi && NeedsPass(nets[i]);
            if (work) bl = wh::Tr(L"Bezig\u2026"); else if (wifi) bl = conn ? wh::Tr(L"Verbreken") : nets[i].enterprise ? wh::Tr(L"In Windows") : wh::Tr(L"Verbinden");
            else bl = !bts[i].paired ? wh::Tr(L"Koppelen") : !bts[i].audio() ? wh::Tr(L"Instellingen") : conn ? wh::Tr(L"Verbreken") : wh::Tr(L"Verbinden");
            D2D1_RECT_F b = R(RowButton(p));
            bool primary = !conn && !work;
            br->SetColor(primary ? accent : SkinInk((p.hover == 33 ? 0.2f : 0.13f) * e));
            rt->FillRoundedRectangle({ b, 8.f * dpi, 8.f * dpi }, br);
            if (primary && p.hover == 33) { br->SetColor(D2D1::ColorF(1, 1, 1, 0.12f * e)); rt->FillRoundedRectangle({ b, 8.f * dpi, 8.f * dpi }, br); }
            br->SetColor(primary ? D2D1::ColorF(1, 1, 1, e) : SkinInk(e));
            p.small->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            rt->DrawText(bl, (UINT32)wcslen(bl), p.small, b, br);
            p.small->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            if (needPass) {
                D2D1_RECT_F f = R(PassField(p));
                br->SetColor(D2D1::ColorF(0, 0, 0, (SkinLight() ? 0.05f : 0.35f) * e));
                rt->FillRoundedRectangle({ f, 8.f * dpi, 8.f * dpi }, br);
                br->SetColor(p.typing ? accent : SkinInk(0.2f * e));
                rt->DrawRoundedRectangle({ D2D1::RectF(f.left + 0.5f, f.top + 0.5f, f.right - 0.5f, f.bottom - 0.5f), 8.f * dpi, 8.f * dpi }, br, p.typing ? 1.5f * dpi : 1.f);
                std::wstring shown = p.pass.empty() ? std::wstring(wh::Tr(L"Wachtwoord")) : p.showPass ? p.pass : std::wstring(p.pass.size(), L'\u2022');
                if (p.typing && !p.pass.empty()) shown += L"|";
                br->SetColor(SkinInk((p.pass.empty() ? 0.45f : 0.95f) * e));
                rt->DrawText(shown.c_str(), (UINT32)shown.size(), p.small, D2D1::RectF(f.left + 10.f * dpi, f.top, f.right - 32.f * dpi, f.bottom), br);
                br->SetColor(SkinInk((p.hover == 35 || p.showPass ? 0.95f : 0.5f) * e));
                rt->DrawText(L"\uE7B3", 1, p.icons, D2D1::RectF(f.right - 30.f * dpi, f.top, f.right - 6.f * dpi, f.bottom), br);   // show the password
            } else if (!wifi && bts[i].paired && !bts[i].audio()) {
                br->SetColor(SkinInk(0.5f * e));
                rt->DrawText(wh::Tr(L"Maakt zelf verbinding"), 21, p.small, D2D1::RectF(r.left + 14.f * dpi, b.top, b.left - 8.f * dpi, b.bottom), br);
            }
            p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            rt->PopAxisAlignedClip();
        }
        rt->PopAxisAlignedClip();
        // footer: a status line or the way to Windows' own page
        D2D1_RECT_F f = R(Footer());
        const wchar_t* fl = wifi ? wh::Tr(L"Meer Wi-Fi-instellingen") : wh::Tr(L"Meer Bluetooth-instellingen");
        bool status = msg[0] != 0, ask = g_btAsk.load();
        br->SetColor(SkinInk(((!status || ask) && p.hover == 32 ? 0.13f : 0.08f) * e));
        rt->FillRoundedRectangle({ f, 12.f * dpi, 12.f * dpi }, br);
        br->SetColor(SkinInk(0.85f * e));
        p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const wchar_t* ft = status ? msg : fl;
        rt->DrawText(ft, (UINT32)wcslen(ft), p.small, D2D1::RectF(f.left + 14.f * dpi, f.top, f.right - (status ? 12.f : 40.f) * dpi, f.bottom), br);
        p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        if (!status) { br->SetColor(SkinInk(0.55f * e)); rt->DrawText(L"\uE76C", 1, p.icons, D2D1::RectF(f.right - 30.f * dpi, f.top, f.right - 6.f * dpi, f.bottom), br); }
        br->Release(); rt->SetTransform(D2D1::Matrix3x2F::Identity());
        return;   // the workers post WM_STATE when something changes
    }

    // Flat tiles, no glass on glass; they come up one after the other.
    ULONGLONG from = std::max(p.t0, p.pageT0); float u = 0;   // how much of the piece being drawn is there
    auto piece = [&](int n, D2D1_RECT_F q, float rad) {
        D2D1_RECT_F r = R(q); u = ease(((float)(now - from) - n * 14.f) / 230.f); float s = 0.80f + 0.20f * u;
        rt->SetTransform(D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2))); br->SetColor(SkinInk(0.11f * u)); rt->FillRoundedRectangle({ r, rad * dpi, rad * dpi }, br); return r;
    };
    auto text = [&](const wchar_t* s, IDWriteTextFormat* f, D2D1_RECT_F r, float a, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
        DWRITE_PARAGRAPH_ALIGNMENT was = f->GetParagraphAlignment(); f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); f->SetTextAlignment(al);
        br->SetColor(SkinInk(a * u)); rt->DrawText(s, (UINT32)wcslen(s), f, r, br, D2D1_DRAW_TEXT_OPTIONS_CLIP); f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); f->SetParagraphAlignment(was);
    };
    auto sign = [&](const wchar_t* g, D2D1_POINT_2F c, D2D1_COLOR_F col, IDWriteTextFormat* f) { float h = 20.f * dpi; br->SetColor(col); rt->DrawText(g, 1, f, D2D1::RectF(c.x - h, c.y - h, c.x + h, c.y + h), br); };
    auto disc = [&](D2D1_POINT_2F c, float rad, float a) { br->SetColor(SkinInk(a * u)); rt->FillEllipse({ c, rad * dpi, rad * dpi }, br); };

    // Wi-Fi and Bluetooth: a round switch, name and state
    int st[2] = { g_wifi.load(), g_bt.load() };
    wchar_t ssid[80]; AcquireSRWLockShared(&g_lock); wcscpy(ssid, g_ssid); ReleaseSRWLockShared(&g_lock);
    for (int i = 0; i < 2; i++) {
        D2D1_RECT_F r = piece(i * 2, Tile(i), kCell / 2); bool on = st[i] == 1, none = st[i] == 0;
        if (p.hover == 2 + i) { br->SetColor(SkinInk(0.07f * u)); rt->FillRoundedRectangle({ r, kCell / 2 * dpi, kCell / 2 * dpi }, br); }
        D2D1_POINT_2F c = { r.left + 34.f * dpi, (r.top + r.bottom) / 2 }; disc(c, 21.f, on ? (p.hover == i ? 1.f : 0.92f) : p.hover == i ? 0.24f : 0.15f);
        sign(i ? L"\uE702" : L"\uE701", c, on ? SkinInkOut(u) : SkinInk((none ? 0.35f : 0.95f) * u), p.bigIcons);
        float x = r.left + 62.f * dpi, x1 = r.right - 12.f * dpi;
        text(i ? L"Bluetooth" : L"Wi-Fi", p.font, D2D1::RectF(x, c.y - 19.f * dpi, x1, c.y + 1.f * dpi), none ? 0.5f : 0.96f);
        text(none ? wh::Tr(L"Niet aanwezig") : on ? (i == 0 && ssid[0] ? ssid : wh::Tr(L"Aan")) : wh::Tr(L"Uit"), p.small, D2D1::RectF(x, c.y, x1, c.y + 18.f * dpi), 0.62f);
    }
    {   // what plays
        auto& q = p.media; D2D1_RECT_F r = piece(1, MediaTile(), 28.f);
        float x = r.left + 16.f * dpi, x1 = r.right - 14.f * dpi, s = 44.f * dpi, y = r.top + 15.f * dpi; D2D1_RECT_F cv = D2D1::RectF(x, y, x + s, y + s);
        if (q.has && q.cw == 96 && !p.cover) rt->CreateBitmap({ 96, 96 }, q.px, 96 * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &p.cover);
        ID2D1BitmapBrush* bb = nullptr; if (p.cover) rt->CreateBitmapBrush(p.cover, &bb);
        if (bb) { bb->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR); bb->SetOpacity(u); bb->SetTransform(D2D1::Matrix3x2F::Scale(s / 96.f, s / 96.f) * D2D1::Matrix3x2F::Translation(x, y)); rt->FillRoundedRectangle({ cv, 11.f * dpi, 11.f * dpi }, bb); bb->Release(); }
        else { br->SetColor(SkinInk(0.15f * u)); rt->FillRoundedRectangle({ cv, 11.f * dpi, 11.f * dpi }, br); sign(L"\uE8D6", { x + s / 2, y + s / 2 }, SkinInk(0.8f * u), p.bigIcons); }
        text(q.has ? q.title : wh::Tr(L"Er speelt niets"), p.font, D2D1::RectF(x, y + 50.f * dpi, x1, y + 69.f * dpi), q.has ? 0.96f : 0.7f);
        if (q.has) text(q.artist, p.small, D2D1::RectF(x, y + 67.f * dpi, x1, y + 84.f * dpi), 0.62f);
        const wchar_t* g[3] = { L"\uF8AC", q.playing ? L"\uF8AE" : L"\uF5B0", L"\uF8AD" };
        for (int i = 0; i < 3; i++) { D2D1_POINT_2F c = { m + Transport(i).x * dpi, m + Transport(i).y * dpi }; if (p.hover == 40 + i) disc(c, 17.f, 0.16f); sign(g[i], c, SkinInk((q.has ? 0.95f : 0.3f) * u), p.bigIcons); }
    }
    // round switches, and the wide one beside them
    bool airplane = g_wifi.load() == 2 && (g_bt.load() == 2 || g_bt.load() == 0);
    for (int i = 0; i < 7; i++) {
        D2D1_RECT_F r = piece(3 + i, Small(i), kCell / 2); bool on = (i == 0 && g_dark.load()) || (i == 1 && airplane), hov = p.hover == 10 + i, wide = i == 6;
        D2D1_POINT_2F c = { wide ? r.left + 34.f * dpi : (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
        if (on || hov) { br->SetColor(SkinInk((on ? 0.92f : 0.12f) * u)); rt->FillRoundedRectangle({ r, kCell / 2 * dpi, kCell / 2 * dpi }, br); }
        if (wide) disc(c, 21.f, 0.15f);
        sign(kSmall[i].glyph, c, on ? SkinInkOut(u) : SkinInk(0.95f * u), p.bigIcons);
        if (wide) text(kSmall[i].label, p.font, D2D1::RectF(r.left + 62.f * dpi, r.top, r.right - 8.f * dpi, r.bottom), 0.96f);
    }
    // brightness and volume: a name, a thin line with a knob, a sign at both ends
    for (int k = 0; k < 2; k++) {
        int i = 1 - k; D2D1_RECT_F c = piece(9 + k, Card(i), 24.f); bool avail = i == 0 ? p.vol != nullptr : g_bright.load() >= 0; float dim = avail ? 1.f : 0.45f;
        float v = i == 0 ? (p.muted ? 0.f : p.volume) : std::max(0, g_bright.load()) / 100.f; wchar_t num[16]; if (avail) swprintf(num, 16, L"%d%%", (int)std::lround(v * 100.f)); else wcscpy(num, L"\u2013");
        text(i ? wh::Tr(L"Beeldscherm") : wh::Tr(L"Geluid"), p.font, D2D1::RectF(c.left + 18.f * dpi, c.top + 7.f * dpi, c.right - 70.f * dpi, c.top + 27.f * dpi), 0.96f * dim);
        text(num, p.small, D2D1::RectF(c.right - 70.f * dpi, c.top + 7.f * dpi, c.right - 18.f * dpi, c.top + 27.f * dpi), 0.62f, DWRITE_TEXT_ALIGNMENT_TRAILING);
        D2D1_RECT_F tr = R(Track(i)); float y = tr.top, h = 2.f * dpi, x = tr.left + (tr.right - tr.left) * v;
        sign(i ? L"\uEC8A" : p.muted || v <= 0.001f ? L"\uE74F" : L"\uE993", { c.left + 26.f * dpi, y }, SkinInk((i == 0 && p.hover == 4 ? 1.f : 0.8f) * dim * u), p.icons); sign(i ? L"\uE706" : L"\uE995", { c.right - 26.f * dpi, y }, SkinInk(0.8f * dim * u), p.icons);
        br->SetColor(SkinInk(0.22f * u)); rt->FillRoundedRectangle({ D2D1::RectF(tr.left, y - h, tr.right, y + h), h, h }, br);
        if (!avail) continue;
        br->SetColor(SkinInk(0.95f * u)); rt->FillRoundedRectangle({ D2D1::RectF(tr.left, y - h, std::max(x, tr.left + 2 * h), y + h), h, h }, br);
        float kw = (p.drag == i + 1 ? 15.f : 13.f) * dpi, kh = (p.drag == i + 1 ? 9.5f : 8.5f) * dpi; x = std::clamp(x, tr.left + kw - 6.f * dpi, tr.right - kw + 6.f * dpi);
        for (int q = 3; q >= 1; q--) { float o = q * 1.2f * dpi; br->SetColor(D2D1::ColorF(0, 0, 0, 0.09f * u)); rt->FillRoundedRectangle({ D2D1::RectF(x - kw - o, y - kh - o + 1.5f * dpi, x + kw + o, y + kh + o + 1.5f * dpi), kh + o, kh + o }, br); }
        br->SetColor(D2D1::ColorF(1, 1, 1, u)); rt->FillRoundedRectangle({ D2D1::RectF(x - kw, y - kh, x + kw, y + kh), kh, kh }, br);
    }
    // battery and settings
    wchar_t b[64]; if (p.battery < 0) wcscpy(b, wh::Tr(L"Geen")); else swprintf(b, 64, L"%d%%", p.battery);
    for (int i = 0; i < 2; i++) {
        D2D1_RECT_F r = piece(11 + i, Foot(i), kFoot / 2); if (p.hover == 20 + i) { br->SetColor(SkinInk(0.12f * u)); rt->FillRoundedRectangle({ r, kFoot / 2 * dpi, kFoot / 2 * dpi }, br); }
        sign(i ? L"\uE713" : p.charging ? L"\uE83E" : L"\uE83F", { r.left + 21.f * dpi, (r.top + r.bottom) / 2 }, SkinInk(0.9f * u), p.icons); text(i ? wh::Tr(L"Instellingen") : b, p.small, D2D1::RectF(r.left + 37.f * dpi, r.top, r.right - 6.f * dpi, r.bottom), 0.92f);
    }
    if (p.hover >= 10 && p.hover < 16) {   // the round ones carry no name: it comes up when the pointer is on them
        const wchar_t* s = kSmall[p.hover - 10].label; D2D1_RECT_F q = R(Small(p.hover - 10)); IDWriteTextLayout* tl = nullptr; rt->SetTransform(D2D1::Matrix3x2F::Identity());
        if (SUCCEEDED(gfx::F().dw->CreateTextLayout(s, (UINT32)wcslen(s), p.small, 400.f * dpi, 24.f * dpi, &tl))) {
            DWRITE_TEXT_METRICS tm; tl->GetMetrics(&tm); float w = tm.width + 20.f * dpi, h = 25.f * dpi, x = std::clamp((q.left + q.right - w) / 2, m, m + kW * dpi - w), y = q.top - h - 4.f * dpi;
            br->SetColor(D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.90f)); rt->FillRoundedRectangle({ D2D1::RectF(x, y, x + w, y + h), h / 2, h / 2 }, br); br->SetColor(D2D1::ColorF(1, 1, 1, 0.96f)); rt->DrawTextLayout({ x + 10.f * dpi, y + (h - tm.height) / 2 }, tl, br); tl->Release();
        }
    }
    br->Release(); rt->SetTransform(D2D1::Matrix3x2F::Identity());
}

inline void TakeMedia(Panel& p) {   // the Island tells what plays; without it nothing does
    bool there = ReadShared([&](const SharedMedia& m) { if (m.seq == p.media.seq) return; p.media = m; p.media.has = m.has && m.title[0]; gfx::Release(p.cover); p.dirty = true; });
    if (!there && p.media.has) { p.media = {}; gfx::Release(p.cover); p.dirty = true; }
}

inline void Draw(Panel& p) {
    ULONGLONG now = gfx::Ms(); float dt = p.lastFrame ? std::min(0.05f, (now - p.lastFrame) / 1000.f) : 0.016f; p.lastFrame = now;
    bool more = now - std::max(p.t0, p.pageT0) < 420;
    auto ease = [&](float& v, float to, float eps) { if (v == to) return; v += (to - v) * (1.f - std::exp(-18.f * dt)); if (std::fabs(to - v) < eps) v = to; else more = true; };
    ease(p.open, 1.f, 0.01f); ease(p.scroll, p.scrollTo, 0.4f); if (p.open == 1.f) p.prev = -1;
    p.back.Take(); ID2D1DeviceContext* rt = p.surf.Begin(); if (!rt) return;
    g_back = &p.back; Paint(p, rt); g_back = nullptr; p.surf.End();
    p.dirty = more || p.back.Fading(); if (!p.dirty) p.lastFrame = 0;
}

inline void Apply(Panel& p, int which, float x) {
    float v = SliderValue(which, x);
    if (which == 0 && p.vol) { p.vol->SetMasterVolumeLevelScalar(v, nullptr); if (p.muted && v > 0) { p.vol->SetMute(FALSE, nullptr); p.muted = false; } p.volume = v; }
    if (which == 1 && g_bright.load() >= 0) SetBrightness((int)std::lround(v * 100.f));
    p.dirty = true;
}

inline void WipePass(Panel& p) { if (!p.pass.empty()) SecureZeroMemory(p.pass.data(), p.pass.size() * sizeof(wchar_t)); p.pass.clear(); }

inline void OpenPage(Panel& p, int page) {
    if (p.page == 2 && page != 2) BtStop();
    p.pageT0 = gfx::Ms();
    p.page = page; p.scroll = p.scrollTo = 0; p.sel = p.prev = p.press = -1; p.open = 1.f; p.selKey.clear(); p.nets.clear(); p.bts.clear(); p.typing = false; p.showPass = false; p.hover = -1; p.dirty = true;
    WipePass(p); NetMsg(L""); p.lastScan = gfx::Ms();
    if (page == 1) StartNet(new NetJob{ 0 }); else if (page == 2) BtStart();
    TakeLists(p);
}

inline void Type(Panel& p) {   // typing needs the keyboard: only now does the panel take the focus
    HWND f = GetForegroundWindow(); if (f && f != p.hwnd) p.before = f;
    p.typing = true; if (p.hwnd) { SetForegroundWindow(p.hwnd); SetFocus(p.hwnd); } p.dirty = true;
}

inline void Connect(Panel& p) {   // the button of the open row
    if (p.sel < 0 || p.sel >= Rows(p)) return;
    AcquireSRWLockShared(&g_lock); std::wstring busy = p.page == 1 ? g_netWork : g_btWork; ReleaseSRWLockShared(&g_lock);
    if (busy == p.selKey) return;   // already at it
    if (p.page == 1) {
        Net n = p.nets[p.sel];
        if (n.enterprise && !n.connected) { ShellExecuteW(nullptr, L"open", L"ms-availablenetworks:", nullptr, nullptr, SW_SHOWNORMAL); p.done = true; return; }   // a school or work network asks for more than a password
        if (NeedsPass(n) && p.pass.size() < 8) { NetMsg(wh::Tr(L"Het wachtwoord is minstens 8 tekens")); Type(p); return; }
        StartNet(new NetJob{ n.connected ? 2 : 1, n, NeedsPass(n) ? p.pass : std::wstring() });
        WipePass(p); p.typing = false;
    } else {
        const Bt& b = p.bts[p.sel];
        if (b.paired && !b.audio()) { ShellExecuteW(nullptr, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL); p.done = true; return; }
        BtDo(!b.paired ? 3 : b.connected ? 2 : 1, b.id);
    }
    p.dirty = true;
}

inline void ListClick(Panel& p, int hv) {
    if (hv == 30) { OpenPage(p, 0); return; }
    if (hv == 31) {
        int s = p.page == 1 ? g_wifi.load() : g_bt.load();
        if (!s) return;
        (p.page == 1 ? g_wifi : g_bt) = s == 1 ? 2 : 1;
        StartRadio(p.page == 1 ? 1 : 3, s == 1 ? 0 : 1);
        // the list follows once the switch is really over: WM_STATE
        p.dirty = true; return;
    }
    if (hv == 32 && g_btAsk) { BtYes(); return; }
    if (hv == 32) { ShellExecuteW(nullptr, L"open", p.page == 1 ? L"ms-settings:network-wifi" : L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL); p.done = true; return; }
    if (hv == 33) { Connect(p); return; }
    if (hv == 34) { Type(p); return; }
    if (hv == 35) { p.showPass = !p.showPass; p.dirty = true; return; }
    if (hv >= 100) {
        int i = hv - 100; if (i >= Rows(p)) return;
        p.prev = p.sel; p.sel = p.sel == i ? -1 : i; p.open = 0.f; p.typing = false; p.showPass = false; WipePass(p); NetMsg(L"");
        p.selKey = p.sel < 0 ? L"" : p.page == 1 ? Key(p.nets[i]) : Key(p.bts[i]);
        if (p.page == 1 && p.sel >= 0 && NeedsPass(p.nets[i])) Type(p);   // a new secured network: straight into the password field
        if (p.sel >= 0) {   // keep the open row in view, as it will be once unfolded
            float top = i * kRowH, bottom = top + kRowH + kOpenH, view = kListBottom - kListTop;
            if (bottom - p.scrollTo > view) p.scrollTo = bottom - view;
            if (top < p.scrollTo) p.scrollTo = top;
        }
        p.scrollTo = std::clamp(p.scrollTo, 0.f, MaxScroll(p));
        p.dirty = true;
    }
}

inline LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    Panel* p = (Panel*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!p) return DefWindowProcW(h, msg, w, l);
    float m = kMargin * p->dpi;
    auto lx = [&](LPARAM q) { return ((float)(short)LOWORD(q) - m) / p->dpi; };
    auto ly = [&](LPARAM q) { return ((float)(short)HIWORD(q) - m) / p->dpi; };
    switch (msg) {
        case WM_STATE:
            if (w == 1 && p->page == 1 && g_wifi == 1 && p->nets.empty()) StartNet(new NetJob{ 0 });   // just switched on
            if (w == 1 && p->page == 2 && g_bt == 1 && p->bts.empty()) BtStart();
            TakeLists(*p); p->dirty = true; return 0;
        case WM_BEHIND: p->dirty = true; return 0;   // what lies behind the glass changed
        case WM_MOUSEMOVE: {
            float x = lx(l), y = ly(l);
            if (p->drag) { Apply(*p, p->drag - 1, x); return 0; }
            int hv = HitTest(*p, x, y);
            if (hv != p->hover) { p->hover = hv; p->dirty = true; }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float x = lx(l), y = ly(l);
            p->press = HitTest(*p, x, y);
            if (p->page) return 0;   // list pages act on the release
            for (int i = 0; i < 2; i++) {
                D2D1_RECT_F c = Card(i);
                if (y >= c.top + 24.f && y < c.bottom && x >= Track(i).left - 10.f && x <= Track(i).right + 10.f) { p->drag = i + 1; SetCapture(h); Apply(*p, i, x); return 0; }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            float x = lx(l), y = ly(l);
            if (p->drag) { p->drag = 0; p->dirty = true; ReleaseCapture(); return 0; }
            int hv = HitTest(*p, x, y), was = p->press; p->press = -1;
            if (hv != was) return 0;   // let go somewhere else: no click
            if (p->page) { ListClick(*p, hv); return 0; }
            if (hv == 0) { int s = g_wifi.load(); if (s) { g_wifi = s == 1 ? 2 : 1; StartRadio(1, s == 1 ? 0 : 1); p->dirty = true; } }
            else if (hv == 1) { int s = g_bt.load(); if (s) { g_bt = s == 1 ? 2 : 1; StartRadio(3, s == 1 ? 0 : 1); p->dirty = true; } }
            else if (hv == 2 || hv == 3) OpenPage(*p, hv - 1);
            else if (hv == 4 && p->vol) { p->muted = !p->muted; p->vol->SetMute(p->muted, nullptr); p->dirty = true; }
            else if (hv == 10) { bool d = !g_dark.load(); g_dark = d; SetDarkMode(d); p->dirty = true; }
            else if (hv == 11) { bool on = !(g_wifi.load() == 2 && (g_bt.load() == 2 || g_bt.load() == 0)); if (g_wifi.load()) g_wifi = on ? 2 : 1; if (g_bt.load()) g_bt = on ? 2 : 1; StartRadio(-1, on ? 0 : 1); p->dirty = true; }
            else if (hv == 14 || hv == 15 || hv == 16) { p->after = hv == 16 ? 1 : hv - 12; p->done = true; }
            else if (hv >= 40) { MediaKey(hv == 40 ? VK_MEDIA_PREV_TRACK : hv == 41 ? VK_MEDIA_PLAY_PAUSE : VK_MEDIA_NEXT_TRACK); if (hv == 41) { p->media.playing = !p->media.playing; p->dirty = true; } }
            else if (const wchar_t* page = hv == 12 ? L"ms-settings:nightlight" : hv == 13 ? L"ms-settings:network-mobilehotspot" : hv == 20 ? L"ms-settings:powersleep" : hv == 21 ? L"ms-settings:" : nullptr) { ShellExecuteW(nullptr, L"open", page, nullptr, nullptr, SW_SHOWNORMAL); p->done = true; }
            return 0;
        }
        case WM_MOUSEWHEEL: {   // wheel over a slider nudges it
            POINT c; GetCursorPos(&c); ScreenToClient(h, &c);
            float x = ((float)c.x - m) / p->dpi, y = ((float)c.y - m) / p->dpi; int d = GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1 : -1;
            if (p->page) { p->scrollTo = std::clamp(p->scrollTo - d * kRowH, 0.f, MaxScroll(*p)); p->hover = HitTest(*p, x, y); p->dirty = true; return 0; }
            for (int i = 0; i < 2; i++) if (In(Card(i), x, y)) {
                if (i == 0 && p->vol) { p->volume = std::clamp(p->volume + d * 0.04f, 0.f, 1.f); p->vol->SetMasterVolumeLevelScalar(p->volume, nullptr); }
                if (i == 1 && g_bright.load() >= 0) SetBrightness(std::clamp(g_bright.load() + d * 5, 0, 100));
                p->dirty = true;
            }
            return 0;
        }
        case WM_CAPTURECHANGED: if (p->drag) p->drag = 0; return 0;
        case WM_MOUSEACTIVATE: return p->typing ? MA_ACTIVATE : MA_NOACTIVATE;
        case WM_CHAR: {
            if (!p->typing) return 0;
            if (w >= 32) NetMsg(L"");   // the remark about the password has been read
            wchar_t c = (wchar_t)w;
            if (c == 8) { if (!p->pass.empty()) p->pass.pop_back(); }
            else if (c == 13) Connect(*p);
            else if (c == 22 && OpenClipboard(h)) {   // Ctrl+V
                if (HANDLE d = GetClipboardData(CF_UNICODETEXT)) if (auto* s = (const wchar_t*)GlobalLock(d)) { for (; *s && p->pass.size() < 63; s++) if (*s >= 32) p->pass += *s; GlobalUnlock(d); }
                CloseClipboard();
            }
            else if (c >= 32 && p->pass.size() < 63) p->pass += c;   // a Wi-Fi password is at most 63 characters
            p->dirty = true;
            return 0;
        }
        case WM_TIMER: {
            Pace().Ack();
            if (p->done) return 0;
            bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
            if (esc && !p->escDown) { if (p->typing) { p->typing = false; p->dirty = true; } else if (p->page) OpenPage(*p, 0); else p->done = true; }
            p->escDown = esc;
            bool down = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
            if (down && !p->btnDown) {   // a click anywhere outside the panel closes it
                POINT c; GetCursorPos(&c); RECT r; GetWindowRect(h, &r);
                if (c.x < r.left + m || c.x > r.left + m + kW * p->dpi || c.y < r.top + m || c.y > r.top + m + kH * p->dpi) p->done = true;
            }
            p->btnDown = down;
            ULONGLONG now = gfx::Ms();
            if (now - p->lastBat > 4000) {
                p->lastBat = now; SYSTEM_POWER_STATUS sp = {};
                if (GetSystemPowerStatus(&sp) && sp.BatteryLifePercent <= 100 && !(sp.BatteryFlag & 128)) { p->battery = sp.BatteryLifePercent; p->charging = sp.ACLineStatus == 1 && (sp.BatteryFlag & 8); }
                else p->battery = -1;
                g_dark = DarkMode() ? 1 : 0; p->dirty = true;
            }
            if (p->page == 1 && g_wifi == 1 && now - p->lastScan > 12000 && !g_netBusy) { p->lastScan = now; StartNet(new NetJob{ 0 }); }   // keeps looking while the list is open
            if (now - p->lastPoll > 300 && !p->drag) { p->lastPoll = now; float ov = p->volume; bool om = p->muted; ReadVolume(*p); if (ov != p->volume || om != p->muted) p->dirty = true; TakeMedia(*p); }
            if (!p->done && (now & 0xFF) < 40) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (!p->done && p->dirty) Draw(*p);
            return 0;
        }
    }
    return DefWindowProcW(h, msg, w, l);
}

}  // namespace cc

// anchor: screen point, the bottom centre of the panel (it floats a little above).
inline void ShowControlPanel(POINT anchor) {
    using namespace cc;
    if (!gfx::F().Init()) return;
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc = {}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"whlite_control"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc); reg = true;
    }
    Panel p;
    p.dpi = GetDpiForSystem() / 96.f;
    p.font = gfx::Font(L"Segoe UI Variable Text", 13.5f * p.dpi, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    p.small = gfx::Font(L"Segoe UI Variable Text", 12.f * p.dpi, DWRITE_FONT_WEIGHT_NORMAL);
    p.icons = gfx::Font(L"Segoe Fluent Icons", 16.f * p.dpi, DWRITE_FONT_WEIGHT_NORMAL);
    p.bigIcons = gfx::Font(L"Segoe Fluent Icons", 19.f * p.dpi, DWRITE_FONT_WEIGHT_NORMAL);
    if (!p.font || !p.small || !p.icons || !p.bigIcons) return;
    p.icons->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); p.icons->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    p.bigIcons->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); p.bigIcons->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    p.font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); p.small->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
    p.font->SetTrimming(&trim, nullptr); p.small->SetTrimming(&trim, nullptr);
    p.font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR); p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

    {   // default speakers
        IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
            if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) { dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&p.vol); dev->Release(); }
            en->Release();
        }
        ReadVolume(p);
    }

    float mg = kMargin * p.dpi, W = kW * p.dpi, H = kH * p.dpi;
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi);
    float bx = anchor.x - W / 2.f, by = anchor.y - H - (kGap + kFrame) * p.dpi, gap = 6 + kFrame * p.dpi;
    float shift = 0;
    if (bx + W > mi.rcWork.right - gap) { shift = mi.rcWork.right - gap - W - bx; bx += shift; }
    bx = std::max(bx, mi.rcWork.left + gap); by = std::max(by, mi.rcWork.top + gap);
    p.ox = mg + W / 2.f - shift; p.oy = mg + H;
    int ww = (int)(W + 2 * mg), wh = (int)(H + 2 * mg);
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"whlite_control", L"", WS_POPUP, (int)(bx - mg), (int)(by - mg), ww, wh, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!h || !p.surf.Create(h, ww, wh)) { if (h) DestroyWindow(h); if (p.vol) p.vol->Release(); return; }
    p.hwnd = h; g_notify = h;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&p);
    p.t0 = gfx::Ms();
    g_dark = DarkMode() ? 1 : 0;
    StartRadio(0, 0); StartBright();   // current state comes in a moment later
    if (g_startPage) OpenPage(p, g_startPage);
    TakeMedia(p); Draw(p);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    p.back.On(h, { 0, 0, ww, wh });   // after it is on screen: the glass gets its picture while it comes up
    Pace().Start(h, 1);
    MSG m;
    while (!p.done && GetMessageW(&m, nullptr, 0, 0)) {
        if (m.message == WM_QUIT) { PostQuitMessage((int)m.wParam); break; }
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    g_notify = nullptr; g_closeTick = gfx::Ms(); BtStop(); WipePass(p);
    if (p.before && GetForegroundWindow() == h) SetForegroundWindow(p.before);   // the keyboard goes back to where it was
    Pace().Stop(); KillTimer(h, 1);
    if (GetCapture() == h) ReleaseCapture();
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    DestroyWindow(h);
    if (p.vol) p.vol->Release();
    gfx::Release(p.cover); p.font->Release(); p.small->Release(); p.icons->Release(); p.bigIcons->Release();
    if (p.after == 3) LockWorkStation();
    else if (p.after) {   // Win+P / Win+Shift+S
        Sleep(120);
        keybd_event(VK_LWIN, 0, 0, 0);
        if (p.after == 2) keybd_event(VK_SHIFT, 0, 0, 0);
        keybd_event(p.after == 1 ? 'P' : 'S', 0, 0, 0); keybd_event(p.after == 1 ? 'P' : 'S', 0, KEYEVENTF_KEYUP, 0);
        if (p.after == 2) keybd_event(VK_SHIFT, 0, KEYEVENTF_KEYUP, 0);
        keybd_event(VK_LWIN, 0, KEYEVENTF_KEYUP, 0);
    }
}

}  // namespace wh
