// Bluetooth for the quick settings: paired devices and new ones nearby (classic and Low Energy), connecting and pairing.
// While the Bluetooth page is open a watcher of Windows keeps the list up to date; one worker thread does the clicks in order, so none
// is lost. Everything stops when the page closes. The WinRT interfaces that the compiler's headers lack are declared here.
#pragma once
#include "lang.h"
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.foundation.h>
#include <windows.devices.enumeration.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <propkey.h>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>

namespace wh {
namespace cc {
inline std::atomic<HWND> g_notify{ nullptr };
inline SRWLOCK g_lock = SRWLOCK_INIT;
inline void NetMsg(const std::wstring& s);
constexpr UINT WM_STATE = WM_APP + 41;

struct Bt {
    std::wstring id, name; ULONGLONG addr = 0; ULONG cod = 0; bool connected = false, paired = false, canPair = false;
    bool audio() const { return ((cod >> 8) & 0x1F) == 4; }
};
inline std::vector<Bt> g_bts;                 // under g_lock, as is g_btWork: the device something is being done with
inline std::wstring g_btWork;
inline std::atomic<bool> g_btScan{ false };   // still looking around
inline std::atomic<bool> g_btAsk{ false };    // a code waits for the user's yes
inline void Poke() { if (HWND w = g_notify.load()) PostMessageW(w, WM_STATE, 0, 0); }

namespace bt {
namespace DE = ABI::Windows::Devices::Enumeration;
template <class T> struct Ptr {   // releases itself
    T* p = nullptr; Ptr() = default; Ptr(const Ptr&) = delete; Ptr& operator=(const Ptr&) = delete; ~Ptr() { if (p) p->Release(); }
    T** operator&() { return &p; } T* operator->() const { return p; } explicit operator bool() const { return p != nullptr; }
};
struct Str {   // HSTRING
    HSTRING h = nullptr; Str() = default; explicit Str(const std::wstring& s) { WindowsCreateString(s.c_str(), (UINT32)s.size(), &h); } Str(const Str&) = delete; ~Str() { WindowsDeleteString(h); }
    std::wstring w() const { UINT32 n = 0; const wchar_t* s = WindowsGetStringRawBuffer(h, &n); return std::wstring(s, n); }
};
// from Windows' windows.devices.enumeration.idl
struct IPairing : IInspectable { virtual HRESULT STDMETHODCALLTYPE get_IsPaired(boolean*) = 0; virtual HRESULT STDMETHODCALLTYPE get_CanPair(boolean*) = 0; };
struct IInfo2 : IInspectable { virtual HRESULT STDMETHODCALLTYPE get_Kind(int*) = 0; virtual HRESULT STDMETHODCALLTYPE get_Pairing(IPairing**) = 0; };
struct IResult : IInspectable { virtual HRESULT STDMETHODCALLTYPE get_Status(int*) = 0; };
struct IPairOp : IInspectable { virtual HRESULT STDMETHODCALLTYPE put_Completed(void*) = 0; virtual HRESULT STDMETHODCALLTYPE get_Completed(void**) = 0; virtual HRESULT STDMETHODCALLTYPE GetResults(IResult**) = 0; };
struct ICustom : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE PairAsync(unsigned kinds, IPairOp**) = 0; virtual HRESULT STDMETHODCALLTYPE PairLevel(unsigned, int, IPairOp**) = 0; virtual HRESULT STDMETHODCALLTYPE PairSettings(unsigned, int, IInspectable*, IPairOp**) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_PairingRequested(IUnknown*, EventRegistrationToken*) = 0; virtual HRESULT STDMETHODCALLTYPE remove_PairingRequested(EventRegistrationToken) = 0;
};
struct IPairing2 : IInspectable { virtual HRESULT STDMETHODCALLTYPE get_Level(int*) = 0; virtual HRESULT STDMETHODCALLTYPE get_Custom(ICustom**) = 0; };
struct IAsk : IInspectable { virtual HRESULT STDMETHODCALLTYPE get_Device(IInspectable**) = 0; virtual HRESULT STDMETHODCALLTYPE get_PairingKind(unsigned*) = 0; virtual HRESULT STDMETHODCALLTYPE get_Pin(HSTRING*) = 0; virtual HRESULT STDMETHODCALLTYPE Accept() = 0; };
inline constexpr GUID kInfo2 = { 0xF156A638, 0x7997, 0x48D9, { 0xA1, 0x0C, 0x26, 0x9D, 0x46, 0x53, 0x3F, 0x48 } }, kPairing2 = { 0xF68612FD, 0x0AEE, 0x4328, { 0x85, 0xCC, 0x1C, 0x74, 0x2B, 0xB1, 0x79, 0x0D } },
    kAskEvent = { 0xfa65231f, 0x4178, 0x5de1, { 0xb2, 0xcc, 0x03, 0xe2, 0x2d, 0x77, 0x02, 0xb4 } }, kAgile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } },
    kAdded = { 0x03c5a07b, 0x990c, 0x5d09, { 0xb0, 0xb8, 0x57, 0x34, 0xea, 0xa3, 0x82, 0x22 } }, kUpdated = { 0x906f1254, 0x79ad, 0x54fc, { 0x93, 0xc4, 0xcd, 0xb9, 0x9b, 0x43, 0x78, 0x99 } }, kDone = { 0x9234630f, 0x1ff4, 0x54f6, { 0x9e, 0x3f, 0xac, 0x20, 0x36, 0x9b, 0x77, 0x25 } };

struct Handler final : IUnknown {   // any TypedEventHandler: they all look the same in memory
    GUID iid; std::function<void(IUnknown*)> f; LONG n = 1;
    Handler(const GUID& i, std::function<void(IUnknown*)> g) : iid(i), f(std::move(g)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override { if (r == IID_IUnknown || r == iid || r == kAgile) { *o = this; AddRef(); return S_OK; } *o = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&n); }
    ULONG STDMETHODCALLTYPE Release() override { LONG k = InterlockedDecrement(&n); if (!k) delete this; return k; }
    virtual HRESULT STDMETHODCALLTYPE Invoke(IUnknown*, IUnknown* arg) { f(arg); return S_OK; }
};

// The names of the facts we want with each device, as the list type WinRT asks for.
inline const wchar_t* const kProps[] = { L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.IsConnected", L"System.Devices.Aep.Bluetooth.Cod.Major", L"System.Devices.Aep.Bluetooth.Cod.Minor", L"System.Devices.Aep.Bluetooth.Le.Appearance" };
constexpr unsigned kPropN = sizeof(kProps) / sizeof(*kProps);
struct NameIter final : IInspectable {
    LONG n = 1; unsigned i = 0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override { static const GUID g = { 0x8c304ebb, 0x6615, 0x50a4, { 0x88, 0x29, 0x87, 0x9e, 0xcd, 0x44, 0x32, 0x36 } }; if (r == IID_IUnknown || r == __uuidof(IInspectable) || r == kAgile || r == g) { *o = this; AddRef(); return S_OK; } *o = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&n); } ULONG STDMETHODCALLTYPE Release() override { LONG k = InterlockedDecrement(&n); if (!k) delete this; return k; }
    HRESULT STDMETHODCALLTYPE GetIids(ULONG* c, IID** v) override { *c = 0; *v = nullptr; return S_OK; } HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING* s) override { *s = nullptr; return S_OK; } HRESULT STDMETHODCALLTYPE GetTrustLevel(TrustLevel* t) override { *t = BaseTrust; return S_OK; }
    virtual HRESULT STDMETHODCALLTYPE get_Current(HSTRING* s) { if (i >= kPropN) return E_BOUNDS; return WindowsCreateString(kProps[i], (UINT32)wcslen(kProps[i]), s); }
    virtual HRESULT STDMETHODCALLTYPE get_HasCurrent(boolean* b) { *b = i < kPropN; return S_OK; }
    virtual HRESULT STDMETHODCALLTYPE MoveNext(boolean* b) { if (i < kPropN) i++; *b = i < kPropN; return S_OK; }
    virtual HRESULT STDMETHODCALLTYPE GetMany(UINT32 cap, HSTRING* v, UINT32* got) { *got = 0; while (*got < cap && i < kPropN) { get_Current(&v[(*got)++]); i++; } return S_OK; }
};
struct Names final : IInspectable {
    LONG n = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override { static const GUID g = { 0xe2fcc7c1, 0x3bfc, 0x5a0b, { 0xb2, 0xb0, 0x72, 0xe7, 0x69, 0xd1, 0xcb, 0x7e } }; if (r == IID_IUnknown || r == __uuidof(IInspectable) || r == kAgile || r == g) { *o = this; AddRef(); return S_OK; } *o = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&n); } ULONG STDMETHODCALLTYPE Release() override { LONG k = InterlockedDecrement(&n); if (!k) delete this; return k; }
    HRESULT STDMETHODCALLTYPE GetIids(ULONG* c, IID** v) override { *c = 0; *v = nullptr; return S_OK; } HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING* s) override { *s = nullptr; return S_OK; } HRESULT STDMETHODCALLTYPE GetTrustLevel(TrustLevel* t) override { *t = BaseTrust; return S_OK; }
    virtual HRESULT STDMETHODCALLTYPE First(NameIter** o) { *o = new NameIter(); return S_OK; }
};

inline bool Prop(ABI::Windows::Foundation::Collections::IMapView<HSTRING, IInspectable*>* m, const wchar_t* key, std::wstring* s, ULONG* u) {
    Str k{ std::wstring(key) }; Ptr<IInspectable> v; Ptr<ABI::Windows::Foundation::IPropertyValue> pv;
    if (!m || FAILED(m->Lookup(k.h, &v)) || !v || FAILED(v->QueryInterface(__uuidof(ABI::Windows::Foundation::IPropertyValue), (void**)&pv.p))) return false;
    if (s) { Str t; if (FAILED(pv->GetString(&t.h))) return false; *s = t.w(); return true; }
    boolean b = 0; BYTE b8 = 0; UINT16 n16 = 0; UINT32 n32 = 0;
    if (SUCCEEDED(pv->GetBoolean(&b))) *u = b; else if (SUCCEEDED(pv->GetUInt16(&n16))) *u = n16; else if (SUCCEEDED(pv->GetUInt8(&b8))) *u = b8; else if (SUCCEEDED(pv->GetUInt32(&n32))) *u = n32; else return false;
    return true;
}

inline Bt Read(DE::IDeviceInformation* d) {
    Bt b; Str id, nm; if (SUCCEEDED(d->get_Id(&id.h))) b.id = id.w(); if (SUCCEEDED(d->get_Name(&nm.h))) b.name = nm.w();
    Ptr<IInfo2> i2; Ptr<IPairing> pr; boolean x = 0;
    if (SUCCEEDED(d->QueryInterface(kInfo2, (void**)&i2)) && i2 && SUCCEEDED(i2->get_Pairing(&pr)) && pr) { if (SUCCEEDED(pr->get_IsPaired(&x))) b.paired = x; if (SUCCEEDED(pr->get_CanPair(&x))) b.canPair = x; }
    Ptr<ABI::Windows::Foundation::Collections::IMapView<HSTRING, IInspectable*>> m; if (FAILED(d->get_Properties(&m)) || !m) return b;
    std::wstring a; ULONG u = 0;
    if (Prop(m.p, kProps[0], &a, nullptr)) { std::wstring h; for (wchar_t c : a) if (iswxdigit(c)) h += c; b.addr = _wcstoui64(h.c_str(), nullptr, 16); }
    if (Prop(m.p, kProps[1], nullptr, &u)) b.connected = u != 0;
    ULONG mj = 0, mn = 0; if (Prop(m.p, kProps[2], nullptr, &mj)) { Prop(m.p, kProps[3], nullptr, &mn); b.cod = mj << 8 | mn << 2; }
    else if (Prop(m.p, kProps[4], nullptr, &u)) { ULONG c = u >> 6; b.cod = c == 15 ? 5 << 8 | ((u & 63) == 1 ? 0x40 : 0x80) : c == 33 || c == 37 || c == 41 ? 4 << 8 : c == 1 ? 2 << 8 : 0; }   // Low Energy says what it is in another way
    return b;
}

// A paired headset or speaker is connected and disconnected the way the Windows panel does it: through its audio driver.
struct KsProp { GUID Set; ULONG Id; ULONG Flags; };
struct IKsCtl : public IUnknown { virtual HRESULT STDMETHODCALLTYPE KsProperty(KsProp* p, ULONG pl, void* d, ULONG dl, ULONG* ret) = 0; };
inline bool Audio(const Bt& b, bool connect) {
    static const GUID kBtAudio = { 0x7fa06c40, 0xb8f6, 0x4c7e, { 0x85, 0x56, 0xe8, 0xc3, 0x3a, 0x12, 0xe5, 0x4d } };   // KSPROPSETID_BtAudio
    static const GUID kIKs = { 0x28f54685, 0x06fd, 0x11d2, { 0xb2, 0x7a, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } };
    static const PROPERTYKEY kName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };   // friendly name
    wchar_t hex[16]; swprintf(hex, 16, L"%012llx", b.addr);
    Ptr<IMMDeviceEnumerator> en; Ptr<IMMDeviceCollection> col; bool any = false;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) return false;
    if (FAILED(en->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &col)) || !col) return false;
    UINT n = 0; col->GetCount(&n);
    for (UINT i = 0; i < n; i++) {
        Ptr<IMMDevice> d; Ptr<IDeviceTopology> topo, ft; Ptr<IConnector> c, to; Ptr<IPart> part; Ptr<IKsCtl> ks; LPWSTR id = nullptr;
        if (FAILED(col->Item(i, &d)) || FAILED(d->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, (void**)&topo)) || FAILED(topo->GetConnector(0, &c)) || FAILED(c->GetConnectedTo(&to)) || !to || FAILED(to->QueryInterface(__uuidof(IPart), (void**)&part))) continue;
        if (FAILED(part->GetTopologyObjects(&ft)   /* GetTopologyObject; this header spells it with an s */) || !ft || FAILED(ft->GetDeviceId(&id)) || !id) continue;
        std::wstring s = id; CoTaskMemFree(id); for (auto& ch : s) ch = towlower(ch);
        bool match = s.find(hex) != std::wstring::npos;   // the music driver's id carries the address of the device
        if (!match && s.find(L"bth") != std::wstring::npos && !b.name.empty()) {   // the telephone (headset) driver's does not: go by its name
            Ptr<IPropertyStore> ps; PROPVARIANT v; PropVariantInit(&v);
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && SUCCEEDED(ps->GetValue(kName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) match = wcsstr(v.pwszVal, b.name.c_str()) != nullptr;
            PropVariantClear(&v);
        }
        if (!match || FAILED(part->Activate(CLSCTX_INPROC_SERVER, kIKs, (void**)&ks)) || !ks) continue;
        KsProp kp = { kBtAudio, connect ? 0u : 1u, 1 /* KSPROPERTY_TYPE_GET */ }; ULONG r = 0;
        if (SUCCEEDED(ks->KsProperty(&kp, sizeof(kp), nullptr, 0, &r))) any = true;
    }
    return any;
}

struct Cmd { int kind; std::wstring id; };   // 1 connect, 2 disconnect, 3 pair
struct Session {
    SRWLOCK lock = SRWLOCK_INIT; std::deque<Cmd> q; std::map<std::wstring, std::pair<DE::IDeviceInformation*, Bt>> devs;   // under lock
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr), yes = CreateEventW(nullptr, FALSE, FALSE, nullptr), stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~Session() { for (auto& [k, v] : devs) v.first->Release(); CloseHandle(wake); CloseHandle(yes); CloseHandle(stop); }
    bool Stopped(DWORD wait = 0) { return WaitForSingleObject(stop, wait) == WAIT_OBJECT_0; }
};
inline std::shared_ptr<Session> g_session;   // only the panel's thread touches the pointer

inline void Publish(Session& s) {
    std::vector<Bt> out;
    AcquireSRWLockShared(&s.lock);
    for (auto& [k, v] : s.devs) {
        const Bt& b = v.second; if (b.name.empty() || (!b.paired && !b.canPair)) continue;
        bool twin = false;   // a device that speaks both kinds of Bluetooth is listed once
        for (auto& o : out) if ((o.addr && o.addr == b.addr) || (o.name == b.name && o.paired != b.paired)) { twin = true; if (b.paired && !o.paired) { bool c = o.connected; o = b; o.connected |= c; } else o.connected |= b.connected; }
        if (!twin) out.push_back(b);
    }
    ReleaseSRWLockShared(&s.lock);
    std::stable_sort(out.begin(), out.end(), [](const Bt& a, const Bt& b) { if (a.connected != b.connected) return a.connected; if (a.paired != b.paired) return a.paired; return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    if (s.Stopped()) return;
    AcquireSRWLockExclusive(&g_lock); g_bts.swap(out); ReleaseSRWLockExclusive(&g_lock); Poke();
}

inline Bt Find(Session& s, const std::wstring& id) { Bt b; AcquireSRWLockShared(&s.lock); auto f = s.devs.find(id); if (f != s.devs.end()) b = f->second.second; ReleaseSRWLockShared(&s.lock); return b; }
inline void Working(const std::wstring& id) { AcquireSRWLockExclusive(&g_lock); g_btWork = id; ReleaseSRWLockExclusive(&g_lock); Poke(); }

inline bool WaitConnected(Session& s, const std::wstring& id, bool on, int ms) { for (int t = 0; t < ms; t += 100) { if (Find(s, id).connected == on) return true; if (s.Stopped(100)) return false; } return false; }

inline void DoConnect(Session& s, const std::wstring& id, bool on) {
    Bt b = Find(s, id); if (b.id.empty()) return;
    bool sent = Audio(b, on), ok = sent && WaitConnected(s, id, on, 12000);
    if (ok) NetMsg(L""); else NetMsg(on ? (sent ? wh::Tr(L"Geen antwoord: staat ") + b.name + wh::Tr(L" aan en dichtbij?") : wh::Tr(L"Zet ") + b.name + wh::Tr(L" aan; het verbindt dan zelf")) : wh::Tr(L"Verbreken lukt niet voor ") + b.name);
}

inline void DoPair(const std::shared_ptr<Session>& sp, const std::wstring& id) {
    Session& s = *sp; Bt b = Find(s, id); DE::IDeviceInformation* d = nullptr;
    AcquireSRWLockShared(&s.lock); { auto f = s.devs.find(id); if (f != s.devs.end()) { d = f->second.first; d->AddRef(); } } ReleaseSRWLockShared(&s.lock);
    if (!d) { NetMsg(wh::Tr(L"Het apparaat is niet meer in de buurt")); return; }
    NetMsg(wh::Tr(L"Koppelen met ") + b.name + L"\u2026"); Poke();
    int status = 19 /* failed */; Ptr<IInfo2> i2; Ptr<IPairing> pr; Ptr<IPairing2> p2; Ptr<ICustom> cu;
    if (SUCCEEDED(d->QueryInterface(kInfo2, (void**)&i2)) && SUCCEEDED(i2->get_Pairing(&pr)) && pr && SUCCEEDED(pr->QueryInterface(kPairing2, (void**)&p2)) && SUCCEEDED(p2->get_Custom(&cu)) && cu) {
        auto* h = new Handler(kAskEvent, [sp, name = b.name](IUnknown* a) {
            auto* q = (IAsk*)a; unsigned kind = 0; Str pin; q->get_PairingKind(&kind); q->get_Pin(&pin.h);
            if (kind == 1) q->Accept();                                                            // headsets, mice: nothing to compare, the user just clicked it
            else if (kind == 2) { NetMsg(wh::Tr(L"Typ op ") + name + L": " + pin.w()); Poke(); q->Accept(); }   // a keyboard
            else if (kind == 8) {                                                                  // a phone: both show a code, the user decides
                ResetEvent(sp->yes); NetMsg(wh::Tr(L"Zelfde code op het apparaat? ") + pin.w() + wh::Tr(L"  \u00B7  klik = ja")); g_btAsk = true; Poke();
                HANDLE w[2] = { sp->yes, sp->stop }; bool ok = WaitForMultipleObjects(2, w, FALSE, 30000) == WAIT_OBJECT_0; g_btAsk = false;
                if (ok) { NetMsg(wh::Tr(L"Koppelen met ") + name + L"\u2026"); q->Accept(); } Poke();
            }
        });
        EventRegistrationToken tk = {}; Ptr<IPairOp> op;
        if (SUCCEEDED(cu->add_PairingRequested(h, &tk))) {
            if (SUCCEEDED(cu->PairAsync(1 | 2 | 8, &op)) && op) {
                Ptr<IAsyncInfo> ai; op->QueryInterface(__uuidof(IAsyncInfo), (void**)&ai); AsyncStatus st = AsyncStatus::Started;
                for (int t = 0; ai && t < 60000; t += 50) { ai->get_Status(&st); if (st != AsyncStatus::Started) break; if (s.Stopped(50)) { ai->Cancel(); break; } }
                Ptr<IResult> r; if (st == AsyncStatus::Completed && SUCCEEDED(op->GetResults(&r)) && r) r->get_Status(&status);
            }
            cu->remove_PairingRequested(tk);
        }
        h->Release();
    }
    d->Release(); g_btAsk = false;
    if (status == 0 || status == 3) {
        NetMsg(L"");
        AcquireSRWLockExclusive(&s.lock); { auto f = s.devs.find(id); if (f != s.devs.end()) f->second.second.paired = true; } ReleaseSRWLockExclusive(&s.lock); Publish(s);
        if (b.audio()) for (int k = 0; k < 8 && !WaitConnected(s, id, true, 1500) && !s.Stopped(); k++) Audio(b, true);   // Windows needs a moment to set up the sound; then make sure it plays there
    } else if (!s.Stopped()) NetMsg(status == 7 ? wh::Tr(L"Geen antwoord: staat ") + b.name + wh::Tr(L" in koppelstand?") : status == 16 || status == 4 || status == 17 ? wh::Tr(L"Koppelen geweigerd. Probeer het via Windows") : wh::Tr(L"Koppelen lukt niet: zet ") + b.name + wh::Tr(L" in koppelstand"));
}

inline DWORD WINAPI Thread(LPVOID a) {
    std::shared_ptr<Session> sp = *(std::shared_ptr<Session>*)a; delete (std::shared_ptr<Session>*)a; Session& s = *sp;
    RoInitialize(RO_INIT_MULTITHREADED);
    {
        Ptr<DE::IDeviceInformationStatics2> st; Ptr<DE::IDeviceWatcher> w; Str cls{ std::wstring(L"Windows.Devices.Enumeration.DeviceInformation") };
        Str aqs{ std::wstring(L"System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\" OR System.Devices.Aep.ProtocolId:=\"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}\"") };   // classic, Low Energy
        Names* names = new Names(); EventRegistrationToken t[4] = {};
        if (SUCCEEDED(RoGetActivationFactory(cls.h, __uuidof(DE::IDeviceInformationStatics2), (void**)&st)) && st)
            st->CreateWatcherWithKindAqsFilterAndAdditionalProperties(aqs.h, (ABI::Windows::Foundation::Collections::IIterable<HSTRING>*)(void*)names, (DE::DeviceInformationKind)5 /* AssociationEndpoint */, &w);
        names->Release();
        if (w) {
            Session* raw = &s;   // the watcher is stopped and let go below, before the session ends; its handlers are removed first
            auto* added = new Handler(kAdded, [raw](IUnknown* a) { auto* d = (DE::IDeviceInformation*)a; Bt b = Read(d); AcquireSRWLockExclusive(&raw->lock); auto& e = raw->devs[b.id]; if (e.first) e.first->Release(); d->AddRef(); e = { d, b }; ReleaseSRWLockExclusive(&raw->lock); Publish(*raw); });
            auto* upd = new Handler(kUpdated, [raw](IUnknown* a) { auto* u = (DE::IDeviceInformationUpdate*)a; Str id; u->get_Id(&id.h); bool ch = false; AcquireSRWLockExclusive(&raw->lock); auto f = raw->devs.find(id.w()); if (f != raw->devs.end()) { f->second.first->Update(u); Bt b = Read(f->second.first), &o = f->second.second; ch = b.name != o.name || b.connected != o.connected || b.paired != o.paired || b.canPair != o.canPair || b.cod != o.cod; o = b; } ReleaseSRWLockExclusive(&raw->lock); if (ch) Publish(*raw); });
            auto* rem = new Handler(kUpdated, [raw](IUnknown* a) { auto* u = (DE::IDeviceInformationUpdate*)a; Str id; u->get_Id(&id.h); AcquireSRWLockExclusive(&raw->lock); auto f = raw->devs.find(id.w()); if (f != raw->devs.end()) { f->second.first->Release(); raw->devs.erase(f); } ReleaseSRWLockExclusive(&raw->lock); Publish(*raw); });
            auto* done = new Handler(kDone, [raw](IUnknown*) { if (!raw->Stopped()) { g_btScan = false; Poke(); } });
            using namespace ABI::Windows::Foundation; using WA = ITypedEventHandler<DE::DeviceWatcher*, DE::DeviceInformation*>; using WU = ITypedEventHandler<DE::DeviceWatcher*, DE::DeviceInformationUpdate*>; using WD = ITypedEventHandler<DE::DeviceWatcher*, IInspectable*>;
            w->add_Added((WA*)(void*)added, &t[0]); w->add_Updated((WU*)(void*)upd, &t[1]); w->add_Removed((WU*)(void*)rem, &t[2]); w->add_EnumerationCompleted((WD*)(void*)done, &t[3]);
            added->Release(); upd->Release(); rem->Release(); done->Release();
            if (FAILED(w->Start())) g_btScan = false;
        } else g_btScan = false;
        HANDLE hs[2] = { s.stop, s.wake };
        while (WaitForMultipleObjects(2, hs, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) for (;;) {
            Cmd c{ 0 }; AcquireSRWLockExclusive(&s.lock); if (!s.q.empty()) { c = s.q.front(); s.q.pop_front(); } ReleaseSRWLockExclusive(&s.lock);
            if (!c.kind || s.Stopped()) break;
            Working(c.id); if (c.kind == 3) DoPair(sp, c.id); else DoConnect(s, c.id, c.kind == 1); Working(L"");
        }
        if (w) { w->remove_Added(t[0]); w->remove_Updated(t[1]); w->remove_Removed(t[2]); w->remove_EnumerationCompleted(t[3]); w->Stop(); }
    }
    Sleep(300);   // a handler that was just running can finish
    { AcquireSRWLockExclusive(&s.lock); for (auto& [k, v] : s.devs) v.first->Release(); s.devs.clear(); ReleaseSRWLockExclusive(&s.lock); }
    RoUninitialize();
    return 0;
}
}  // namespace bt

inline void BtStop() { if (bt::g_session) { SetEvent(bt::g_session->stop); bt::g_session.reset(); } g_btScan = false; g_btAsk = false; AcquireSRWLockExclusive(&g_lock); g_btWork.clear(); ReleaseSRWLockExclusive(&g_lock); }
inline void BtStart() {
    BtStop(); AcquireSRWLockExclusive(&g_lock); g_bts.clear(); ReleaseSRWLockExclusive(&g_lock); g_btScan = true;
    bt::g_session = std::make_shared<bt::Session>(); auto* a = new std::shared_ptr<bt::Session>(bt::g_session);
    HANDLE t = CreateThread(nullptr, 0, bt::Thread, a, 0, nullptr); if (t) CloseHandle(t); else { delete a; BtStop(); }
}
inline void BtDo(int kind, const std::wstring& id) { if (auto& s = bt::g_session) { AcquireSRWLockExclusive(&s->lock); s->q.push_back({ kind, id }); ReleaseSRWLockExclusive(&s->lock); SetEvent(s->wake); } }
inline void BtYes() { if (bt::g_session) SetEvent(bt::g_session->yes); }

}  // namespace cc
}  // namespace wh
