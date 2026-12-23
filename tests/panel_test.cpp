// The quick settings: no click is lost, the open row stays the same network, and pictures of the pages. Nothing is connected, switched
// or paired: the workers that would do so are replaced; at the end the real lists are only read.
#include "../sdk/control.h"
#include "../sdk/popup.h"
#include "shot.h"
#include <cstdio>
using namespace wh::cc;
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static std::vector<std::wstring> log_; static SRWLOCK ll = SRWLOCK_INIT;
static void Log(const std::wstring& s) { AcquireSRWLockExclusive(&ll); log_.push_back(s); ReleaseSRWLockExclusive(&ll); }
static void FakeNet(NetJob& j) { if (j.kind == 0) { Pause(4000); Log(L"list"); } else { Sleep(150); Log((j.kind == 1 ? L"connect " : L"disconnect ") + j.net.ssid + L" " + j.pass); } }
static void FakeRadio(RadioJob j) { Sleep(150); if (j.kind) Log(L"radio " + std::to_wstring(j.kind) + (j.on ? L" on" : L" off")); }
static bool Seen(const wchar_t* s) { AcquireSRWLockShared(&ll); bool f = std::find(log_.begin(), log_.end(), s) != log_.end(); ReleaseSRWLockShared(&ll); return f; }
static Net N(const wchar_t* s, int sig, bool known = false, bool conn = false, bool sec = true) { Net n; n.ssid = s; n.profile = known ? s : L""; n.signal = sig; n.known = known; n.connected = conn; n.secured = sec; n.auth = sec ? 7 : 1; n.cipher = sec ? 4 : 0; return n; }
static void Nets(std::vector<Net> v) { AcquireSRWLockExclusive(&g_lock); g_nets = v; ReleaseSRWLockExclusive(&g_lock); }

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); gfx::F().Init(); gfx::G().Init();
    g_netRun = FakeNet; g_radRun = FakeRadio; g_notify = GetDesktopWindow() ? CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr) : nullptr;
    Panel p; p.dpi = 1.25f; p.font = gfx::Font(L"Segoe UI Variable Text", 13.5f * p.dpi, DWRITE_FONT_WEIGHT_SEMI_BOLD); p.small = gfx::Font(L"Segoe UI Variable Text", 12.f * p.dpi); p.icons = gfx::Font(L"Segoe Fluent Icons", 16.f * p.dpi); p.bigIcons = gfx::Font(L"Segoe Fluent Icons", 19.f * p.dpi);
    for (auto* f : { p.icons, p.bigIcons }) { f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    p.font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); p.small->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); p.font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR); p.small->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    { DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; p.font->SetTrimming(&tr, nullptr); p.small->SetTrimming(&tr, nullptr); }
    g_wifi = 1; g_bt = 1; g_bright = 70; p.volume = 0.4f; p.battery = 80; wcscpy(g_ssid, L"Thuis"); p.ox = p.oy = 0; p.media = { 0, 1, 1, 1, 0.85f, 0.35f, 0.45f, L"Een liedje met een lange titel", L"Artiest" };
    auto shot = [&](const wchar_t* f) { CHECK(SUCCEEDED(ShotTo(f, (UINT)((kW + 2 * kMargin) * p.dpi), (UINT)((kH + 2 * kMargin) * p.dpi), D2D1::ColorF(0.35f, 0.42f, 0.50f), [&](ID2D1DeviceContext* rt) { Paint(p, rt); })), "drawing %ls", f); };
    shot(L"panel0.png");

    D2D1_RECT_F t = Tile(0); CHECK(HitTest(p, t.left + 20, t.top + 30) == 0 && HitTest(p, t.left + 80, t.top + 30) == 2 && HitTest(p, t.right - 5, t.top + 30) == 2, "only the round icon switches Wi-Fi, the rest unfolds the list");
    Nets({ N(L"Thuis", 90, true, true), N(L"Buren", 70), N(L"Cafe", 50, false, false, false), N(L"School", 60, true) });
    OpenPage(p, 1); CHECK(g_netBusy && p.nets.size() == 4, "the list opens and searches");
    ListClick(p, 101); CHECK(p.selKey == L"Buren" && p.typing, "a new secured network asks for its password"); p.open = 0.5f; p.pageT0 = 0; shot(L"panel1.png"); p.open = 1.f;
    // a new search result arrives in another order while the row is open
    Nets({ N(L"Thuis", 90, true, true), N(L"School", 95, true), N(L"Nieuw", 80), N(L"Buren", 20) }); TakeLists(p);
    CHECK(p.sel == 1 && p.nets[1].ssid == L"Buren" && p.nets.back().ssid == L"Nieuw" && p.typing, "the open row keeps its place and its network");
    Nets({ N(L"Thuis", 90, true, true) }); TakeLists(p); CHECK(p.sel >= 0 && p.nets[p.sel].ssid == L"Buren", "a weak network does not vanish under the user's hands");
    p.pass = L"kort"; Connect(p); CHECK(p.pass == L"kort" && g_netMsg[0], "too short: says so and keeps what was typed");
    p.pass = L"geheim1234"; shot(L"panel2.png"); ULONGLONG t0 = GetTickCount64(); Connect(p);   // while it is still searching
    while (!Seen(L"connect Buren geheim1234") && GetTickCount64() - t0 < 3000) Sleep(5);
    printf("click on connect during a search: done after %d ms\n", (int)(GetTickCount64() - t0)); CHECK(GetTickCount64() - t0 < 700, "connecting does not wait for the search");
    CHECK(p.pass.empty(), "the password is wiped"); for (int i = 0; i < 100 && g_netBusy; i++) Sleep(20); CHECK(!g_netBusy && !g_netHurry, "worker done");
    Net bad = N(L"School", 60, true); CHECK(!NeedsPass(bad), "a saved network needs no password"); bad.retry = true; CHECK(NeedsPass(bad), "unless the saved one is wrong");
    // switch clicked twice quickly
    StartRadio(1, 0); StartRadio(1, 1); for (int i = 0; i < 100 && g_radBusy; i++) Sleep(20); CHECK(Seen(L"radio 1 off") && Seen(L"radio 1 on") && log_.back() == L"radio 1 on", "the last click on a switch counts");

    OpenPage(p, 0); BtStop(); p.page = 2; p.pageT0 = 0; p.nets.clear();
    auto B = [](const wchar_t* n, ULONG cod, bool paired, bool conn) { Bt b; b.id = b.name = n; b.cod = cod; b.paired = paired; b.connected = conn; b.canPair = !paired; return b; };
    AcquireSRWLockExclusive(&g_lock); g_bts = { B(L"Koptelefoon", 4 << 8, true, true), B(L"Speaker", 4 << 8, true, false), B(L"Muis", 5 << 8 | 0x80, true, false), B(L"Toetsenbord", 5 << 8 | 0x40, false, false), B(L"Oordopjes van iemand met een lange naam", 4 << 8, false, false) }; ReleaseSRWLockExclusive(&g_lock);
    g_btScan = true; TakeLists(p); CHECK(p.bts.size() == 5, "devices"); ListClick(p, 104); p.open = 1.f; p.scroll = p.scrollTo; shot(L"panel3.png");
    g_btScan = false; ListClick(p, 101); p.open = 1.f; p.prev = -1; g_btWork = L"Speaker"; shot(L"panel4.png"); g_btWork.clear();

    // every look, over a white and a dark window
    {
        using namespace wh::menu_impl; using MI = wh::MenuItem; State s; s.dpi = 1.25f; s.w = 250; s.hover = 3; s.hasIcon = true;
        s.items = { MI::Header(L"Verkenner"), MI::Sep(), MI::Make(1, L"Nieuw venster", L"\uE8A7"), MI::Make(2, L"Losmaken van Dock", L"\uE77A"), MI::Make(3, L"Sluiten", L"\uE8BB", true) };
        s.font = p.small; s.head = p.small; s.fl = p.icons; float y = kPad; for (auto& it : s.items) { s.top.push_back(y); y += it.sep ? kSepH : kItemH; } s.h = y + kPad;
        g_netMsg[0] = 0; g_btScan = false; p.volume = 0.4f; p.prev = -1; p.scroll = p.scrollTo = 0; p.open = 1.f; p.pageT0 = 0;
        for (int k = 2; k < 3; k++) for (int back = 0; back < 3; back++) for (int i = 0; i < 3; i++) {
            UINT W = (UINT)((wh::cc::kW + 2 * wh::cc::kMargin) * 1.25f), H = (UINT)((wh::cc::kH + 2 * wh::cc::kMargin) * 1.25f);
            wchar_t f[40]; swprintf(f, 40, L"skin%d%d%d.png", k, back, i); p.page = i; p.sel = -1; p.selKey.clear(); p.typing = false;
            if (i == 1) { p.nets = { N(L"Thuis", 90, true, true), N(L"Buren", 70), N(L"Cafe", 50, false, false, false) }; p.sel = 1; p.selKey = L"Buren"; p.typing = true; }
            CHECK(SUCCEEDED(ShotGlass(f, W, H, back, [&](ID2D1DeviceContext* rt) { if (i < 2) Paint(p, rt); else Paint(s, rt); })), "look %d", k);
        }
        s.font = s.head = s.fl = nullptr;
    }


    // the real lists, read only
    g_netRun = RunNet; g_radRun = RunRadio; StartRadio(0, 0); for (int i = 0; i < 200 && g_radBusy; i++) Sleep(20); printf("real: Wi-Fi %d, Bluetooth %d (1 on, 2 off)\n", g_wifi.load(), g_bt.load());
    Nets({}); StartNet(new NetJob{ 0 }); for (int i = 0; i < 300 && g_netBusy; i++) Sleep(20); printf("real: %zu networks\n", g_nets.size()); CHECK(g_wifi != 1 || !g_nets.empty(), "networks are found");
    for (int k = 0; k < 3; k++) { BtStart(); Sleep(k == 2 ? 5000 : 150); AcquireSRWLockShared(&g_lock); size_t n = g_bts.size(), pd = 0; for (auto& b : g_bts) pd += b.paired; ReleaseSRWLockShared(&g_lock); if (k == 2) printf("real: %zu Bluetooth devices, %zu paired, still looking %d\n", n, pd, g_btScan.load()); }   // opened and closed quickly too
    BtDo(1, L"bestaat niet"); Sleep(200); BtStop(); Sleep(600);
    printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); return fails;
}
