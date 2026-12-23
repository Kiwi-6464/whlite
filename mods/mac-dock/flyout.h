// ---- a tile folded out -------------------------------------------------------------------------------------------------------
// A click on an information tile opens a panel above the Dock with the details: calendar, busiest programs, battery, forecast, music.
// Not modal: it lives next to the Dock's own message loop. Its window and drawing surface exist only while it is open.
// Part of main.cpp (same namespace); kept apart because it is a thing of its own.
struct Proc { std::wstring name; double mb = 0, cpu = 0; int n = 0; };
struct Fly {
    HWND h = nullptr; std::unique_ptr<gfx::Surface> surf; std::unique_ptr<wh::Glass> back; TileKind kind = T_CLOCK;
    float w = 0, hgt = 0, ox = 0;              // size in dip; ox = where it grows from (window px)
    ULONGLONG t0 = 0; bool closing = false, dirty = true; int hover = 0, month = 0;
    struct Btn { D2D1_RECT_F r; int id; }; std::vector<Btn> btns;   // window px, noted while drawing
    std::vector<Proc> procs;
} g_fly;
gfx::Pacer g_flyPace;
constexpr float kFlyM = 30.f;                  // room for the shadow, dip
constexpr UINT_PTR kFlyAnim = 1, kFlyWatch = 2;
enum { FB_MORE = 1, FB_PREV = 10, FB_PLAY, FB_NEXT, FB_MPREV = 20, FB_MNEXT, FB_TODAY };
bool FlyOpen() { return g_fly.h && !g_fly.closing; }

// Programs by memory (what Task Manager shows), added up per name, with their processor share since the previous call.
std::vector<Proc> TopProcs() {
    typedef LONG(NTAPI * Q)(int, PVOID, ULONG, PULONG);
    static Q q = (Q)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    static std::map<ULONGLONG, ULONGLONG> last; static ULONGLONG lastAt; static const double cores = [] { SYSTEM_INFO s; GetSystemInfo(&s); return (double)s.dwNumberOfProcessors; }();
    std::vector<Proc> out; if (!q) return out;
    std::vector<BYTE> b; ULONG need = 0; LONG st = -1;
    for (int k = 0; k < 4; k++) { b.resize(need ? need + 65536 : 700000); st = q(5, b.data(), (ULONG)b.size(), &need); if (st >= 0) break; }
    if (st < 0) return out;
    std::map<std::wstring, Proc> by; std::map<ULONGLONG, ULONGLONG> now; ULONGLONG at = gfx::Ms(); double span = lastAt && at - lastAt < 10000 ? (at - lastAt) * 10000.0 * cores : 0;
    for (size_t o = 0;;) {   // SYSTEM_PROCESS_INFORMATION on x64
        const BYTE* p = b.data() + o; ULONG next = *(ULONG*)p; ULONGLONG pid = *(ULONGLONG*)(p + 80), t = *(ULONGLONG*)(p + 40) + *(ULONGLONG*)(p + 48);
        USHORT len = *(USHORT*)(p + 56); const wchar_t* nm = *(const wchar_t**)(p + 64);
        if (pid && nm && len) {
            std::wstring n(nm, len / 2); if (n.size() > 4 && Lower(n.substr(n.size() - 4)) == L".exe") n.resize(n.size() - 4);
            std::wstring k = Lower(n); auto& e = by[k]; if (e.name.empty()) { e.name = n; e.name[0] = towupper(e.name[0]); }
            ULONGLONG id = pid ^ (*(ULONGLONG*)(p + 32) << 20);   // with its start time: numbers are used again
            e.mb += *(ULONGLONG*)(p + 8) / 1048576.0; e.n++; now[id] = t;
            auto f = last.find(id); if (span > 0 && f != last.end() && t >= f->second) e.cpu += (t - f->second) / span * 100.0;
        }
        if (!next) break; o += next;
    }
    last = std::move(now); lastAt = at;
    for (auto& [k, e] : by) out.push_back(std::move(e));
    size_t n = std::min<size_t>(5, out.size());
    std::partial_sort(out.begin(), out.begin() + n, out.end(), [](const Proc& a, const Proc& c) { return a.mb > c.mb; }); out.resize(n);
    return out;
}

void Glyph(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, const wchar_t* g, const D2D1_RECT_F& r, float dip, D2D1_COLOR_F c) {
    static std::map<int, IDWriteTextFormat*> fonts; auto& f = fonts[(int)std::lround(Px(dip) * 4)];
    if (!f) { f = gfx::Font(L"Segoe Fluent Icons", Px(dip)); if (!f) return; f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); }
    b->SetColor(c); rt->DrawTextW(g, (UINT32)wcslen(g), f, r, b);
}

int DaysIn(int y, int m) { static const int d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return d[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)); }

void FlySize() {
    Fly& f = g_fly; f.w = f.kind == T_MEDIA ? 340.f : 316.f;
    f.hgt = f.kind == T_CLOCK ? 392.f : f.kind == T_SYSTEM ? 372.f : f.kind == T_BATTERY ? 234.f : f.kind == T_WEATHER ? (g_info.nDays > 1 ? 262.f + 26.f * (g_info.nDays - 1) : 236.f) : 132.f;
}

void DrawFly(ID2D1DeviceContext* rt) {
    Fly& f = g_fly; f.btns.clear();
    D2D1_COLOR_F blue = D2D1::ColorF(0.04f, 0.50f, 1.f, 1.f), violet = D2D1::ColorF(0.70f, 0.42f, 1.f, 1.f);
    float t = std::min(1.f, (gfx::Ms() - f.t0) / (f.closing ? 120.f : 190.f)), e = 1.f - (1.f - t) * (1.f - t) * (1.f - t); if (f.closing) e = 1.f - e;
    float m = Px(kFlyM), W = Px(f.w), H = Px(f.hgt), sc = 0.92f + 0.08f * e;
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(f.ox, m + H)));
    wh::SkinBody(rt, D2D1::RectF(m, m, m + W, m + H), Px(18.f), Px(1.f), e);   // it decides which text fits on it
    bool light = wh::SkinLight(); D2D1_COLOR_F ink = wh::SkinInk(1.f), muted = wh::SkinInk(0.62f); auto shade = [&](float a) { return wh::SkinInk(a); };
    if (e < 1.f) rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), e), nullptr);
    ID2D1SolidColorBrush* b = nullptr; rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &b);
    if (b) {
        float L = m + Px(18.f), R = m + W - Px(18.f);
        auto R4 = [&](float l, float y, float r, float h) { return D2D1::RectF(l, m + Px(y), r, m + Px(y + h)); };
        auto T = DWRITE_TEXT_ALIGNMENT_TRAILING; auto C = DWRITE_TEXT_ALIGNMENT_CENTER;
        auto btn = [&](D2D1_RECT_F r, int id, float rest = 0.f) { f.btns.push_back({ r, id }); float a = f.hover == id ? 0.17f : rest, q = std::min(Px(9.f), (r.bottom - r.top) / 2); if (a > 0) { b->SetColor(shade(a)); rt->FillRoundedRectangle({ r, q, q }, b); } };
        auto more = [&](const wchar_t* s) { D2D1_RECT_F r = R4(m + Px(12.f), f.hgt - 44.f, m + W - Px(12.f), 32.f); btn(r, FB_MORE, 0.08f); Text(rt, b, s, r, 12.5f, true, ink, C); };
        auto bar = [&](float l, float y, float r, float v, D2D1_COLOR_F c) { float h = Px(3.f), cy = m + Px(y); b->SetColor(shade(0.14f)); rt->FillRoundedRectangle({ D2D1::RectF(l, cy - h, r, cy + h), h, h }, b); b->SetColor(c); rt->FillRoundedRectangle({ D2D1::RectF(l, cy - h, l + std::max(2 * h, (r - l) * std::clamp(v, 0.f, 1.f)), cy + h), h, h }, b); };
        wchar_t s[160];
        switch (f.kind) {
            case T_CLOCK: {
                SYSTEMTIME now; GetLocalTime(&now);
                swprintf(s, 160, L"%02d:%02d", now.wHour, now.wMinute); Text(rt, b, s, R4(L, 12, R, 42), 32.f, true, ink);
                swprintf(s, 160, L"%02d", now.wSecond); Text(rt, b, s, R4(L, 12, R, 42), 15.f, true, muted, T);
                Text(rt, b, g_info.longDate, R4(L, 50, R, 20), 12.5f, false, muted);
                b->SetColor(shade(0.10f)); rt->FillRectangle(R4(L, 80, R, 1), b);
                int k = now.wYear * 12 + now.wMonth - 1 + f.month, y = k / 12, mo = k % 12 + 1;
                SYSTEMTIME first = {}; first.wYear = (WORD)y; first.wMonth = (WORD)mo; first.wDay = 1; FILETIME ft; SystemTimeToFileTime(&first, &ft); FileTimeToSystemTime(&ft, &first);
                wchar_t mn[64] = L""; GetDateFormatEx(wh::Loc(), 0, &first, L"MMMM yyyy", mn, 64, nullptr); mn[0] = towupper(mn[0]);
                D2D1_RECT_F title = R4(L - Px(8.f), 90, R - Px(70.f), 28); if (f.month) btn(title, FB_TODAY); title.left += Px(8.f); Text(rt, b, mn, title, 14.f, true, ink);
                D2D1_RECT_F p = R4(R - Px(60.f), 90, R - Px(32.f), 28), q = R4(R - Px(28.f), 90, R, 28);
                btn(p, FB_MPREV, 0.06f); btn(q, FB_MNEXT, 0.06f); Glyph(rt, b, L"\uE76B", p, 10.f, ink); Glyph(rt, b, L"\uE76C", q, 10.f, ink);
                static const wchar_t* dn[7] = { wh::Tr(L"ma"), wh::Tr(L"di"), wh::Tr(L"wo"), wh::Tr(L"do"), wh::Tr(L"vr"), wh::Tr(L"za"), wh::Tr(L"zo") };
                float cw = (R - L) / 7.f; int off = (first.wDayOfWeek + 6) % 7, days = DaysIn(y, mo);
                for (int i = 0; i < 7; i++) Text(rt, b, dn[i], R4(L + i * cw, 124, L + (i + 1) * cw, 22), 11.f, true, muted, C);
                for (int d = 1; d <= days; d++) {
                    int i = off + d - 1; float x = L + i % 7 * cw; D2D1_RECT_F r = R4(x, 148.f + i / 7 * 32.f, x + cw, 30);
                    bool today = !f.month && d == now.wDay; D2D1_COLOR_F c = ink; if (i % 7 >= 5) c.a = 0.62f;
                    if (today) { b->SetColor(blue); rt->FillEllipse({ { (r.left + r.right) / 2, (r.top + r.bottom) / 2 }, Px(14.f), Px(14.f) }, b); c = D2D1::ColorF(1, 1, 1, 1); }
                    Text(rt, b, std::to_wstring(d), r, 12.5f, today, c, C);
                }
                more(wh::Tr(L"Meldingen van Windows"));
                break;
            }
            case T_SYSTEM: {
                for (int k = 0; k < 2; k++) {
                    float x = k ? (L + R) / 2 + Px(6.f) : L, xe = k ? R : (L + R) / 2 - Px(6.f); int v = k ? g_info.ram : g_info.cpu; D2D1_COLOR_F c = k ? violet : blue;
                    Text(rt, b, k ? wh::Tr(L"Geheugen") : L"Processor", R4(x, 14, xe, 18), 11.5f, true, muted);
                    Text(rt, b, std::to_wstring(v) + L"%", R4(x, 32, xe, 30), 22.f, true, ink);
                    if (k) { swprintf(s, 160, L"%.1f / %.0f GB", g_info.ramUsed, g_info.ramAll); Text(rt, b, s, R4(x, 34, xe, 30), 10.5f, false, muted, T); }
                    float gy = m + Px(110.f), gh = Px(42.f); const float* hs = k ? g_ramHist : g_cpuHist;   // the last minute or two
                    b->SetColor(shade(0.12f)); rt->FillRectangle(D2D1::RectF(x, gy, xe, gy + 1.f), b);
                    b->SetColor(c); for (int i = 1; i < 60; i++) if (hs[i - 1] >= 0) rt->DrawLine({ x + (xe - x) * (i - 1) / 59.f, gy - gh * hs[i - 1] / 100.f }, { x + (xe - x) * i / 59.f, gy - gh * hs[i] / 100.f }, b, Px(1.6f));
                }
                Text(rt, b, wh::Tr(L"Meeste geheugen"), R4(L, 124, R, 24), 11.5f, true, muted); Text(rt, b, L"CPU", R4(L, 124, R - Px(74.f), 24), 11.f, true, muted, T); Text(rt, b, L"RAM", R4(L, 124, R, 24), 11.f, true, muted, T);
                double mx = f.procs.empty() ? 1 : std::max(1.0, f.procs[0].mb); float y = 150;
                for (auto& p : f.procs) {
                    Text(rt, b, p.n > 1 ? p.name + L"  \u00D7" + std::to_wstring(p.n) : p.name, R4(L, y, R - Px(118.f), 22), 12.5f, false, ink);
                    swprintf(s, 160, L"%.0f%%", p.cpu); Text(rt, b, s, R4(L, y, R - Px(74.f), 22), 12.f, false, muted, T);
                    if (p.mb >= 1024) swprintf(s, 160, L"%.1f GB", p.mb / 1024); else swprintf(s, 160, L"%.0f MB", p.mb); Text(rt, b, s, R4(L, y, R, 22), 12.f, true, ink, T);
                    float x = L, w = (float)(p.mb / mx) * (R - L); b->SetColor(shade(0.10f)); rt->FillRectangle(R4(x, y + 25, R, 1.5f), b); b->SetColor(violet); rt->FillRectangle(R4(x, y + 25, x + w, 1.5f), b);
                    y += 34;
                }
                more(wh::Tr(L"Taakbeheer openen"));
                break;
            }
            case T_BATTERY: {
                SYSTEM_BATTERY_STATE bs = {}; bool ok = CallNtPowerInformation(SystemBatteryState, nullptr, 0, &bs, sizeof(bs)) == 0 && bs.BatteryPresent;
                D2D1_COLOR_F c = g_info.ac ? D2D1::ColorF(0.20f, 0.78f, 0.35f, 1.f) : g_info.batt <= 20 ? D2D1::ColorF(1.f, 0.27f, 0.23f, 1.f) : blue;
                Text(rt, b, wh::Tr(L"Batterij"), R4(L, 14, R, 18), 11.5f, true, muted); Text(rt, b, std::to_wstring(g_info.batt) + L"%", R4(L, 32, R, 40), 32.f, true, ink);
                const wchar_t* w = g_info.ac ? (g_info.batt >= 100 ? L"Vol" : ok && !bs.Charging ? wh::Tr(L"Op netstroom") : wh::Tr(L"Laadt op")) : wh::Tr(L"Op batterij"); Text(rt, b, w, R4(L, 38, R, 34), 13.f, true, c, T);
                bar(L, 86, R, g_info.batt / 100.f, c);
                float y = 100; auto row = [&](const wchar_t* n, const std::wstring& v) { Text(rt, b, n, R4(L, y, R, 26), 12.5f, false, muted); Text(rt, b, v, R4(L, y, R, 26), 12.5f, true, ink, T); y += 27; };
                if (!g_info.ac && g_info.battLeft != (DWORD)-1) { swprintf(s, 160, wh::Tr(L"%lu u %02lu min"), g_info.battLeft / 3600, g_info.battLeft / 60 % 60); row(wh::Tr(L"Nog te gebruiken"), s); } else row(wh::Tr(L"Nog te gebruiken"), g_info.ac ? wh::Tr(L"aan de lader") : wh::Tr(L"wordt berekend"));
                LONG rate = (LONG)bs.Rate; if (ok && rate && bs.Rate != 0x80000000) swprintf(s, 160, L"%.1f W", std::abs(rate) / 1000.0); else wcscpy(s, L"\u2013"); row(g_info.ac ? wh::Tr(L"Laadt met") : wh::Tr(L"Verbruik nu"), s);
                if (ok && bs.MaxCapacity) { swprintf(s, 160, wh::Tr(L"%.0f van %.0f Wh"), bs.RemainingCapacity / 1000.0, bs.MaxCapacity / 1000.0); row(wh::Tr(L"Lading"), s); }
                more(wh::Tr(L"Energie-instellingen"));
                break;
            }
            case T_WEATHER: {
                std::wstring pl = g_info.place; if (!pl.empty()) pl[0] = towupper(pl[0]); Text(rt, b, pl, R4(L, 14, R, 18), 11.5f, true, muted);
                Text(rt, b, std::to_wstring(g_info.temp) + L"\u00B0", R4(L, 32, R, 46), 38.f, true, ink); DrawWeatherSign(rt, b, R - Px(56.f), m + Px(48.f), Px(56.f), g_info.code, g_info.day, light);
                Text(rt, b, WeatherName(g_info.code), R4(L, 80, R, 20), 13.f, true, ink);
                swprintf(s, 160, wh::Tr(L"Voelt als %d\u00B0   \u00B7   vandaag %d\u00B0 tot %d\u00B0"), g_info.feels, g_info.lo, g_info.hi); Text(rt, b, s, R4(L, 100, R, 20), 12.f, false, muted);
                for (int k = 0; k < 3; k++) {
                    float w = (R - L - Px(16.f)) / 3.f, x = L + k * (w + Px(8.f)); D2D1_RECT_F r = R4(x, 130, x + w, 48); b->SetColor(shade(0.07f)); rt->FillRoundedRectangle({ r, Px(10.f), Px(10.f) }, b);
                    if (k == 0) swprintf(s, 160, L"%d km/u", g_info.wind); else swprintf(s, 160, L"%d%%", k == 1 ? g_info.humid : g_info.rain);
                    Text(rt, b, s, R4(x, 134, x + w, 22), 13.f, true, ink, C); Text(rt, b, k == 0 ? L"Wind" : k == 1 ? wh::Tr(L"Vochtigheid") : wh::Tr(L"Kans op regen"), R4(x, 154, x + w, 18), 10.f, false, muted, C);
                }
                float lo = 99, hi = -99; for (int i = 1; i < g_info.nDays; i++) { lo = std::min(lo, (float)g_info.days[i].lo); hi = std::max(hi, (float)g_info.days[i].hi); }
                static const wchar_t* dn[7] = { wh::Tr(L"Zondag"), wh::Tr(L"Maandag"), wh::Tr(L"Dinsdag"), wh::Tr(L"Woensdag"), wh::Tr(L"Donderdag"), wh::Tr(L"Vrijdag"), wh::Tr(L"Zaterdag") }; SYSTEMTIME now; GetLocalTime(&now);
                for (int i = 1; i < g_info.nDays; i++) {
                    auto& d = g_info.days[i]; float y = 190.f + (i - 1) * 26.f, x0 = L + Px(158.f), x1 = R - Px(34.f), sp = std::max(1.f, hi - lo), h = Px(2.5f), cy = m + Px(y + 13);
                    Text(rt, b, dn[(now.wDayOfWeek + i) % 7], R4(L, y, L + Px(84.f), 26), 12.5f, false, ink); DrawWeatherSign(rt, b, L + Px(88.f), cy, Px(20.f), d.code, true, light);
                    Text(rt, b, std::to_wstring(d.lo) + L"\u00B0", R4(L, y, x0 - Px(8.f), 26), 12.f, false, muted, T); Text(rt, b, std::to_wstring(d.hi) + L"\u00B0", R4(L, y, R, 26), 12.f, true, ink, T);
                    b->SetColor(shade(0.12f)); rt->FillRoundedRectangle({ D2D1::RectF(x0, cy - h, x1, cy + h), h, h }, b);
                    float a = x0 + (x1 - x0) * (d.lo - lo) / sp, z = std::max(a + 2 * h, x0 + (x1 - x0) * (d.hi - lo) / sp); b->SetColor(D2D1::ColorF(1.f, 0.68f, 0.22f, 1.f)); rt->FillRoundedRectangle({ D2D1::RectF(a, cy - h, z, cy + h), h, h }, b);
                }
                more(wh::Tr(L"Vernieuwen"));
                break;
            }
            case T_MEDIA: {
                float cs = Px(96.f); DrawMediaIcon(rt, D2D1::RectF(L, m + Px(18.f), L + cs, m + Px(18.f) + cs), false, false);
                float x = L + cs + Px(16.f); Text(rt, b, g_media.title, R4(x, 16, R, 24), 14.5f, true, ink); Text(rt, b, g_media.artist, R4(x, 38, R, 22), 12.5f, false, muted);
                float w = Px(46.f), gap = Px(8.f), x0 = x + (R - x - 3 * w - 2 * gap) / 2.f; const wchar_t* g[3] = { L"\uF8AC", g_media.playing ? L"\uF8AE" : L"\uF5B0", L"\uF8AD" };
                for (int k = 0; k < 3; k++) { D2D1_RECT_F r = R4(x0 + k * (w + gap), 72, x0 + k * (w + gap) + w, 40); btn(r, FB_PREV + k, k == 1 ? 0.12f : 0.05f); Glyph(rt, b, g[k], r, k == 1 ? 19.f : 15.f, ink); }
                break;
            }
        }
        b->Release();
    }
    if (e < 1.f) rt->PopLayer();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
}

void DestroyFly() {
    g_flyPace.Stop(); HWND h = g_fly.h; g_fly.h = nullptr; g_fly.surf.reset(); g_fly.back.reset(); g_fly.procs = {}; g_fly.closing = false; g_fly.hover = 0;
    if (h) DestroyWindow(h);
}
void CloseFly() {   // the Dock may move and hide again at once, the panel fades
    if (!FlyOpen()) return;
    g_fly.closing = true; g_fly.t0 = gfx::Ms(); g_fly.dirty = true; g_menuOpen = false; KillTimer(g_fly.h, kFlyWatch); g_flyPace.Start(g_fly.h, kFlyAnim); Kick();
}

void FlyAction(int id) {
    switch (id) {
        case FB_PREV: MediaKey(VK_MEDIA_PREV_TRACK); break; case FB_PLAY: MediaKey(VK_MEDIA_PLAY_PAUSE); break; case FB_NEXT: MediaKey(VK_MEDIA_NEXT_TRACK); break;
        case FB_MPREV: g_fly.month--; break; case FB_MNEXT: g_fly.month++; break; case FB_TODAY: g_fly.month = 0; break;
        case FB_MORE: {
            TileKind k = g_fly.kind; if (k == T_WEATHER) { g_weatherAt = 0; AskWeather(g_win); break; }
            CloseFly();
            if (k == T_SYSTEM) wh::Open(L"taskmgr.exe"); else if (k == T_BATTERY) wh::Open(L"ms-settings:batterysaver");
            else if (k == T_CLOCK) {   // Windows' notifications (Win+N)
                INPUT in[4] = {}; const WORD v[4] = { VK_LWIN, 'N', 'N', VK_LWIN };
                for (int i = 0; i < 4; i++) { in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = v[i]; if (i > 1) in[i].ki.dwFlags = KEYEVENTF_KEYUP; }
                SendInput(4, in, sizeof(INPUT));
            }
            break;
        }
    }
    g_fly.dirty = true;
}

void PaintFly() {
    g_fly.back->Take(); g_fly.dirty = false;
    if (auto* rt = g_fly.surf->Begin()) { wh::g_back = g_fly.back.get(); DrawFly(rt); wh::g_back = nullptr; g_fly.surf->End(); }
    if (g_fly.back->Fading()) g_fly.dirty = true;
}

LRESULT CALLBACK FlyProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (h != g_fly.h) return DefWindowProcW(h, m, w, l);
    auto hit = [&] { float x = (float)GET_X_LPARAM(l), y = (float)GET_Y_LPARAM(l); for (auto& b : g_fly.btns) if (x >= b.r.left && x < b.r.right && y >= b.r.top && y < b.r.bottom) return b.id; return 0; };
    auto paint = [&] { PaintFly(); };
    switch (m) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case wh::WM_BEHIND: if (!g_flyPace.Running()) paint(); return 0;   // what lies behind the glass changed
        case WM_MOUSEMOVE: { int v = hit(); if (v != g_fly.hover) { g_fly.hover = v; paint(); } if (v) { TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); } return 0; }
        case WM_MOUSELEAVE: if (g_fly.hover) { g_fly.hover = 0; g_fly.dirty = true; } return 0;
        case WM_LBUTTONUP: if (!g_fly.closing) if (int v = hit()) { FlyAction(v); if (g_fly.h) paint(); } return 0;
        case WM_MOUSEWHEEL: if (g_fly.kind == T_CLOCK && !g_fly.closing) { g_fly.month += GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1; paint(); } return 0;
        case WM_TIMER:
            if (w == kFlyAnim) {
                g_flyPace.Ack(); if (g_fly.closing && gfx::Ms() - g_fly.t0 > 120) { DestroyFly(); return 0; }
                if (!g_fly.closing && gfx::Ms() - g_fly.t0 > 190) g_flyPace.Stop();
                paint();
            } else if (w == kFlyWatch) {   // a click elsewhere or Esc closes it (the Dock's own clicks are handled by the Dock)
                bool gone = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0 || g_fullscreenHidden || std::none_of(g_tiles.begin(), g_tiles.end(), [](const Tile& t) { return t.kind == g_fly.kind; });
                bool press = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8001) != 0;
                if (press) {
                    POINT p = Pointer(); HWND on = WindowFromPoint(p); RECT r; GetWindowRect(h, &r); InflateRect(&r, -(int)Px(kFlyM), -(int)Px(kFlyM));
                    if (on != g_win && !PtInRect(&r, p)) gone = true;
                }
                if (gone) CloseFly();
                else if (g_fly.kind == T_CLOCK) { static WORD sec = 99; SYSTEMTIME t; GetLocalTime(&t); if (t.wSecond != sec) { sec = t.wSecond; g_fly.dirty = true; } }
                if (g_fly.dirty && !g_flyPace.Running()) paint();
            }
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void OpenFly(const Tile& t) {
    bool same = FlyOpen() && g_fly.kind == t.kind;
    if (same) { CloseFly(); return; }   // a second click folds it in
    DestroyFly();
    static bool reg = false;
    if (!reg) { WNDCLASSW wc = {}; wc.lpfnWndProc = FlyProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"whlite_dock_flyout"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); RegisterClassW(&wc); reg = true; }
    g_fly.kind = t.kind; g_fly.month = 0; FlySize();
    if (t.kind == T_SYSTEM) { TopProcs(); g_fly.procs = TopProcs(); }
    float m = Px(kFlyM), W = Px(g_fly.w), H = Px(g_fly.hgt), k = t.w / Px(TileWidth(t.kind));
    float cx = t.x + t.w / 2.f, x = std::clamp(cx - W / 2.f, Px(8.f), std::max(Px(8.f), (float)(g_mon.right - g_mon.left) - W - Px(8.f)));
    POINT a = Anchor(0, std::max(Base(), Px(32.f)) * k + Px(14.f));   // just above the tile as it stands now, magnified
    int ww = (int)(W + 2 * m), hh = (int)(H + 2 * m), left = (int)(g_mon.left + x - m), top = (int)(a.y - H - m);
    HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"whlite_dock_flyout", L"", WS_POPUP, left, top, ww, hh, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!h) return;
    g_fly.surf = std::make_unique<gfx::Surface>(); g_fly.back = std::make_unique<wh::Glass>();
    if (!g_fly.surf->Create(h, ww, hh)) { g_fly.surf.reset(); g_fly.back.reset(); DestroyWindow(h); return; }
    g_fly.h = h; g_fly.ox = cx - x + m; g_fly.t0 = gfx::Ms(); g_fly.dirty = true;
    SetWindowRgn(h, CreateRectRgn((int)(m * 0.3f), (int)(m * 0.3f), ww - (int)(m * 0.3f), (int)(m + H + Px(10.f))), FALSE);   // the shadow below must not cover the tiles
    GetAsyncKeyState(VK_LBUTTON); GetAsyncKeyState(VK_RBUTTON);   // forget the click that opened it
    g_menuOpen = true; g_hideTarget = 0.f; Kick(); InfoTick();
    PaintFly(); ShowWindow(h, SW_SHOWNOACTIVATE); g_fly.back->On(h, { 0, 0, ww, hh });
    g_flyPace.Start(h, kFlyAnim); SetTimer(h, kFlyWatch, 30, nullptr);
}

