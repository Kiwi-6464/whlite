// Scene wallpapers: layers composed once at screen size (DrawScene) and the clock text objects that are redrawn every minute.
// Included by main.cpp (one translation unit); uses its globals (g_W, g_H, g_sc, g_ctx, g_msg, g_cfg).
#pragma once

bool PresentPx(const unsigned* px);

// ---- the clock of a scene: a text object whose script prints the time; drawn with DirectWrite and redrawn on the minute --------------------
struct ClockGeo {
    int bx, by, bw, bh, rx0, ry0, rx1, ry1;   // text box and the part of it that is on screen
    float em, pad, col[3], alpha; int halign, valign, blend; bool script, h24, secs, warp; float q[8];   // q: where the corners of the box end up (fractions of the box) when a perspective effect is on it
};
struct Clock : ClockGeo {
    std::wstring delim, fixed, font, pkg;
    std::vector<unsigned> over;    // what the layers drawn after the clock put on top of it (premultiplied BGRA, transparent where nothing)
    std::vector<unsigned> under;   // what is behind the text (premultiplied BGRA), so the old time can be taken away
};
std::vector<Clock> g_clocks;

void ClearClocks() { if (g_msg) KillTimer(g_msg, kClock); g_clocks.clear(); g_clocks.shrink_to_fit(); }

bool FontBytes(const std::wstring& pkgPath, const std::wstring& font, std::string& out) {
    std::string name; for (wchar_t c : font) name += (char)(c == L'\\' ? '/' : c);
    { Pkg pk; size_t sz; if (pk.Open(pkgPath)) if (const unsigned char* d = pk.Find(name, sz)) { out.assign((const char*)d, sz); return true; } }
    std::wstring cfg = g_engCfg.empty() ? FindEngineConfig() : g_engCfg;   // the fonts of Wallpaper Engine itself
    return !cfg.empty() && ReadText(DirOf(cfg) + L"\\assets\\" + Backslash(font), out);
}

std::wstring Two(int v) { return (v < 10 ? L"0" : L"") + std::to_wstring(v); }
std::wstring ClockText(const Clock& c) {
    if (!c.script) return c.fixed;
    SYSTEMTIME t; GetLocalTime(&t); int h = t.wHour; if (!c.h24) { h %= 12; if (!h) h = 12; }
    std::wstring s = Two(h) + c.delim + Two(t.wMinute); if (c.secs) s += c.delim + Two(t.wSecond);
    return s;
}

// the picture behind the clock with the current time on it
bool RenderClock(const Clock& c, std::vector<unsigned>& out) {
    out = c.under; int rw = c.rx1 - c.rx0, rh = c.ry1 - c.ry0;
    std::string fb; bool haveFont = FontBytes(c.pkg, c.font, fb);
    ID2D1Factory* d2d = nullptr; IDWriteFactory5* dw = nullptr; IWICImagingFactory* wic = nullptr; IWICBitmap* bm = nullptr; ID2D1RenderTarget* rt = nullptr;
    IDWriteInMemoryFontFileLoader* ld = nullptr; IDWriteFontFile* ff = nullptr; IDWriteFontSetBuilder1* sb = nullptr; IDWriteFontSet* fs = nullptr; IDWriteFontCollection1* coll = nullptr;
    IDWriteTextFormat* tf = nullptr; ID2D1SolidColorBrush* br = nullptr; bool ok = false; std::vector<unsigned> tbuf;
    do {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d)) || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), (IUnknown**)&dw))) break;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) break;
        std::wstring family = L"Segoe UI";
        if (haveFont && SUCCEEDED(dw->CreateInMemoryFontFileLoader(&ld)) && SUCCEEDED(dw->RegisterFontFileLoader(ld)) &&
            SUCCEEDED(ld->CreateInMemoryFontFileReference(dw, fb.data(), (UINT32)fb.size(), nullptr, &ff)) && SUCCEEDED(dw->CreateFontSetBuilder(&sb)) && SUCCEEDED(sb->AddFontFile(ff)) &&
            SUCCEEDED(sb->CreateFontSet(&fs)) && SUCCEEDED(dw->CreateFontCollectionFromFontSet(fs, &coll))) {
            IDWriteFontFamily1* fam = nullptr; IDWriteLocalizedStrings* nm = nullptr; wchar_t b[128] = {};
            if (SUCCEEDED(coll->GetFontFamily(0, &fam)) && SUCCEEDED(fam->GetFamilyNames(&nm)) && SUCCEEDED(nm->GetString(0, b, 128))) family = b; else Rel(coll);
            Rel(nm); Rel(fam);
        }
        if (FAILED(dw->CreateTextFormat(family.c_str(), coll, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, c.em, L"en-us", &tf))) break;
        tf->SetTextAlignment(c.halign == 0 ? DWRITE_TEXT_ALIGNMENT_LEADING : c.halign == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
        tf->SetParagraphAlignment(c.valign == 0 ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : c.valign == 1 ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_FAR);
        tf->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        tbuf.assign((size_t)c.bw * c.bh, 0u);   // the text alone, on a transparent box
        if (FAILED(wic->CreateBitmapFromMemory(c.bw, c.bh, GUID_WICPixelFormat32bppPBGRA, c.bw * 4, (UINT)(tbuf.size() * 4), (BYTE*)tbuf.data(), &bm))) break;
        D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        ID2D1RenderTarget* r = nullptr; if (FAILED(d2d->CreateWicBitmapRenderTarget(bm, rp, &r))) break; rt = r;
        if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(c.col[0], c.col[1], c.col[2], c.alpha), &br))) break;
        std::wstring txt = ClockText(c);
        rt->BeginDraw(); rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->DrawText(txt.c_str(), (UINT32)txt.size(), tf, D2D1::RectF(c.pad, c.pad, std::max(c.pad + 1.f, (float)c.bw - c.pad), std::max(c.pad + 1.f, (float)c.bh - c.pad)), br);
        if (FAILED(rt->EndDraw())) break;
        WICRect all = { 0, 0, c.bw, c.bh }; IWICBitmapLock* lk = nullptr;
        if (SUCCEEDED(bm->Lock(&all, WICBitmapLockRead, &lk))) {
            UINT st = 0, n = 0; BYTE* p = nullptr; lk->GetStride(&st); lk->GetDataPointer(&n, &p);
            if (p) { for (int y = 0; y < c.bh; y++) memcpy(&tbuf[(size_t)y * c.bw], p + (size_t)y * st, (size_t)c.bw * 4); ok = true; }
            lk->Release();
        }
    } while (0);
    Rel(br); Rel(rt); Rel(bm); Rel(tf); Rel(coll); Rel(fs); Rel(sb); Rel(ff);
    if (ld && dw) dw->UnregisterFontFileLoader(ld);
    Rel(ld); Rel(wic); Rel(dw); Rel(d2d);
    if (!ok) return false;
    // coverage of the text at a point of the screen: straight, or through the perspective of the effect
    double H[8] = {};   // unit square -> quad (Heckbert)
    if (c.warp) {
        double x[4], y[4]; for (int i = 0; i < 4; i++) { x[i] = c.bx + c.q[i * 2] * c.bw; y[i] = c.by + c.q[i * 2 + 1] * c.bh; }
        double sx = x[0] - x[1] + x[2] - x[3], sy = y[0] - y[1] + y[2] - y[3], dx1 = x[1] - x[2], dx2 = x[3] - x[2], dy1 = y[1] - y[2], dy2 = y[3] - y[2];
        double den = dx1 * dy2 - dx2 * dy1, g = 0, h = 0; if (std::fabs(den) > 1e-9) { g = (sx * dy2 - dx2 * sy) / den; h = (dx1 * sy - sx * dy1) / den; }
        H[0] = x[1] - x[0] + g * x[1]; H[1] = x[3] - x[0] + h * x[3]; H[2] = x[0]; H[3] = y[1] - y[0] + g * y[1]; H[4] = y[3] - y[0] + h * y[3]; H[5] = y[0]; H[6] = g; H[7] = h;
    }
    auto tex = [&](double fx, double fy) -> double {   // alpha of the text at box coordinates (bilinear)
        fx -= 0.5; fy -= 0.5; int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy); double ax = fx - x0, ay = fy - y0, s = 0;
        for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) { int xx = x0 + i, yy = y0 + j; if (xx < 0 || yy < 0 || xx >= c.bw || yy >= c.bh) continue; s += (tbuf[(size_t)yy * c.bw + xx] >> 24) * (i ? ax : 1 - ax) * (j ? ay : 1 - ay); }
        return s / 255.0;
    };
    for (int y = 0; y < rh; y++) for (int x = 0; x < rw; x++) {
        double px = c.rx0 + x + 0.5, py = c.ry0 + y + 0.5, a;
        if (c.warp) {
            double m11 = H[0] - H[6] * px, m12 = H[1] - H[7] * px, r1 = px - H[2], m21 = H[3] - H[6] * py, m22 = H[4] - H[7] * py, r2 = py - H[5], d = m11 * m22 - m12 * m21;
            if (std::fabs(d) < 1e-12) continue; double u = (r1 * m22 - m12 * r2) / d, v = (m11 * r2 - r1 * m21) / d; if (u < 0 || v < 0 || u > 1 || v > 1) continue;
            a = tex(u * c.bw, v * c.bh);
        } else a = tex(px - c.bx, py - c.by);
        if (a <= 0.003) continue;
        unsigned& d = out[(size_t)y * rw + x]; unsigned o = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            double b = ((d >> sh) & 255) / 255.0, s = c.col[sh == 16 ? 0 : sh == 8 ? 1 : 2];   // d is BGRA: shift 0 = blue
            double r = c.blend == 11 ? (1 - 2 * s) * b * b + 2 * s * b : s;   // 11: soft light, otherwise the text colour itself
            double v = b * (1 - a) + r * a; o |= (unsigned)std::lround(std::clamp(v, 0.0, 1.0) * 255) << sh;
        }
        d = 0xFF000000u | o;
    }
    if (!c.over.empty()) for (size_t i = 0; i < out.size(); i++) {   // the layers that lie over the clock (a car in front of it)
        unsigned o = c.over[i], oa = o >> 24; if (!oa) continue;
        unsigned d = out[i], inv = 255 - oa;
        out[i] = 0xFF000000u | std::min(255u, (o >> 16 & 255) + (d >> 16 & 255) * inv / 255) << 16 | std::min(255u, (o >> 8 & 255) + (d >> 8 & 255) * inv / 255) << 8 | std::min(255u, (o & 255) + (d & 255) * inv / 255);
    }
    return true;
}

void PresentRegion(int x, int y, int w, int h, const unsigned* px) {
    for (int i = 0; i < 2; i++) {
        ID3D11Texture2D* bb = nullptr;
        if (FAILED(g_sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return;
        D3D11_BOX box = { (UINT)x, (UINT)y, 0, (UINT)(x + w), (UINT)(y + h), 1 };
        g_ctx->UpdateSubresource(bb, 0, &box, px, w * 4, 0);
        bb->Release();
        g_sc->Present(0, 0);
    }
}

void ArmClock() {   // the next tick lands just after the minute (or second) changes
    if (g_clocks.empty()) return;
    bool secs = false; for (auto& c : g_clocks) secs |= c.secs;
    SYSTEMTIME t; GetLocalTime(&t);
    UINT ms = secs ? 1000 - t.wMilliseconds : (60 - t.wSecond) * 1000 - t.wMilliseconds;
    SetTimer(g_msg, kClock, ms + 40, nullptr);
}
void UpdateClocks() {
    for (auto& c : g_clocks) {
        std::vector<unsigned> px; if (!RenderClock(c, px)) continue;
        int w = c.rx1 - c.rx0, h = c.ry1 - c.ry0; PresentRegion(c.rx0, c.ry0, w, h, px.data());
        if (wh::S().Int(L"Wallpaper.Debug", 0)) {   // hidden: keep the clock part of the picture to look at
            BITMAPFILEHEADER bf = { 0x4D42, (DWORD)(54 + px.size() * 4), 0, 0, 54 }; BITMAPINFOHEADER bi = { sizeof(bi), w, -h, 1, 32, BI_RGB };
            HANDLE f = CreateFileW((wh::Root() + L"\\logs\\clock-last.bmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(f, &bf, sizeof(bf), &n, nullptr); WriteFile(f, &bi, sizeof(bi), &n, nullptr); WriteFile(f, px.data(), (DWORD)(px.size() * 4), &n, nullptr); CloseHandle(f); }
        }
    }
    ArmClock();
}

// ---- the composed picture on disk ---------------------------------------------------------------------------------------------------------
// Composing a scene means reading and decoding every layer, and on a cold start (everything else is starting too) that takes seconds. The result is
// kept in %LOCALAPPDATA%\whlite\cache\scene.bin: the next start reads it back in bands, so it needs neither the layers nor much memory.
// The clocks are redrawn from their saved background right after, so a time that was baked in is never shown.
constexpr unsigned kCacheMagic = 0x32435357;   // "WSC2"
std::wstring CachePath() { return wh::Root() + L"\\cache\\scene.bin"; }
std::wstring CacheKey(const std::wstring& pkg) {
    WIN32_FILE_ATTRIBUTE_DATA fa = {}; GetFileAttributesExW(pkg.c_str(), GetFileExInfoStandard, &fa);
    wchar_t b[128]; swprintf(b, 128, L"|%lu.%lu|%lu.%lu|%dx%d|%d", fa.nFileSizeHigh, fa.nFileSizeLow, fa.ftLastWriteTime.dwHighDateTime, fa.ftLastWriteTime.dwLowDateTime, g_W, g_H, g_cfg.fit);
    return Lower(pkg) + b;
}
struct CacheIo {
    HANDLE h; bool ok = true;
    void Put(const void* p, size_t n) { DWORD w = 0; if (ok && n && (!WriteFile(h, p, (DWORD)n, &w, nullptr) || w != n)) ok = false; }
    bool Get(void* p, size_t n) { DWORD r = 0; if (ok && n && (!ReadFile(h, p, (DWORD)n, &r, nullptr) || r != n)) ok = false; return ok; }
    void PutStr(const std::wstring& s) { unsigned n = (unsigned)s.size(); Put(&n, 4); Put(s.data(), (size_t)n * 2); }
    bool GetStr(std::wstring& s) { unsigned n = 0; if (!Get(&n, 4) || n > 4096) return ok = false; s.resize(n); return Get(&s[0], (size_t)n * 2); }
    void PutVec(const std::vector<unsigned>& v) { unsigned n = (unsigned)v.size(); Put(&n, 4); Put(v.data(), (size_t)n * 4); }
    bool GetVec(std::vector<unsigned>& v, size_t expect) { unsigned n = 0; if (!Get(&n, 4) || n != expect) return ok = false; v.resize(n); return Get(v.data(), (size_t)n * 4); }
};

void SaveCache(const std::wstring& pkg, const std::vector<unsigned>& canvas) {
    std::wstring path = CachePath(), tmp = path + L".tmp";
    CreateDirectoryW((wh::Root() + L"\\cache").c_str(), nullptr);
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    CacheIo io{ h };
    unsigned m = kCacheMagic, n = (unsigned)g_clocks.size();
    io.Put(&m, 4); io.PutStr(CacheKey(pkg)); io.Put(&g_W, 4); io.Put(&g_H, 4); io.Put(&n, 4);
    for (auto& c : g_clocks) { io.Put(static_cast<const ClockGeo*>(&c), sizeof(ClockGeo)); io.PutStr(c.delim); io.PutStr(c.fixed); io.PutStr(c.font); io.PutStr(c.pkg); io.PutVec(c.over); io.PutVec(c.under); }
    io.Put(canvas.data(), canvas.size() * 4);   // last: it is read back in bands
    CloseHandle(h);
    if (io.ok) MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); else DeleteFileW(tmp.c_str());
}

void ArmClock();
void UpdateClocks();

// true when the saved picture fits this scene and screen: it is on screen then (every band into both buffers of the flip chain)
double QMs() { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return c.QuadPart * 1000.0 / f.QuadPart; }
bool LoadCache(const std::wstring& pkg) {
    double q0 = QMs();
    HANDLE h = CreateFileW(CachePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CacheIo io{ h };
    unsigned m = 0, n = 0; int w = 0, hh = 0; std::wstring key;
    bool ok = io.Get(&m, 4) && m == kCacheMagic && io.GetStr(key) && key == CacheKey(pkg) && io.Get(&w, 4) && io.Get(&hh, 4) && w == g_W && hh == g_H && io.Get(&n, 4) && n <= 64;
    std::vector<Clock> cl;
    for (unsigned i = 0; ok && i < n; i++) {
        Clock c; ok = io.Get(static_cast<ClockGeo*>(&c), sizeof(ClockGeo)) && io.GetStr(c.delim) && io.GetStr(c.fixed) && io.GetStr(c.font) && io.GetStr(c.pkg);
        size_t px = ok && c.rx1 > c.rx0 && c.ry1 > c.ry0 && c.rx1 <= g_W && c.ry1 <= g_H ? (size_t)(c.rx1 - c.rx0) * (c.ry1 - c.ry0) : 0;
        ok = ok && px && io.GetVec(c.over, px) && io.GetVec(c.under, px);
        if (ok) cl.push_back(std::move(c));
    }
    LARGE_INTEGER pos = {}, size = {};
    ok = ok && SetFilePointerEx(h, pos, &pos, FILE_CURRENT) && GetFileSizeEx(h, &size) && (unsigned long long)(size.QuadPart - pos.QuadPart) == (unsigned long long)g_W * g_H * 4;
    if (ok) {
        wh::Backdrop soft; const int rows = 64; std::vector<unsigned> band((size_t)g_W * rows);
        for (int pass = 0; ok && pass < 2; pass++) {   // the flip chain has two buffers: the same picture goes into both
            LARGE_INTEGER at = pos; SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
            ID3D11Texture2D* bb = nullptr;
            if (FAILED(g_sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) { ok = false; break; }
            for (int y = 0; ok && y < g_H; y += rows) {
                int r = std::min(rows, g_H - y);
                ok = io.Get(band.data(), (size_t)g_W * r * 4);
                if (ok && !pass) soft.Rows(band.data(), g_W, g_H, y, r);
                if (ok) { D3D11_BOX box = { 0, (UINT)y, 0, (UINT)g_W, (UINT)(y + r), 1 }; g_ctx->UpdateSubresource(bb, 0, &box, band.data(), g_W * 4, 0); }
            }
            bb->Release();
            if (ok && FAILED(g_sc->Present(0, 0))) ok = false;
        }
        if (ok) { soft.Soften(); soft.Save(); }
    }
    CloseHandle(h);
    if (!ok) return false;
    g_clocks = std::move(cl);
    double q1 = QMs();
    UpdateClocks();   // the time on the saved picture is old: put the right one there before the window is shown
    if (wh::S().Int(L"Wallpaper.Debug", 0)) Log((L"cache: read " + std::to_wstring((int)(q1 - q0)) + L" ms, clocks " + std::to_wstring((int)(QMs() - q1)) + L" ms").c_str());
    return true;
}

bool DrawScene(const std::wstring& pkgPath) {
    if (!g_sc || g_W <= 0) return false;
    ClearClocks();
    if (LoadCache(pkgPath)) { Log(L"scene read back from the saved picture"); return true; }
    g_clocks.clear();
    Pkg pk; JV root; if (!pk.Open(pkgPath) || !pk.Json("scene.json", root)) return false;
    const JV* gen = JGet(&root, "general"); const JV* op = JGet(gen, "orthogonalprojection");
    double cw = JNum(JGet(op, "width"), 1920), ch = JNum(JGet(op, "height"), 1080); if (cw < 16 || ch < 16) return false;
    double k = g_cfg.fit == 0 ? std::max(g_W / cw, g_H / ch) : g_cfg.fit == 1 ? std::min(g_W / cw, g_H / ch) : 0;   // scene units -> pixels
    double kx = g_cfg.fit == 2 ? g_W / cw : k, ky = g_cfg.fit == 2 ? g_H / ch : k;
    double cc[3] = { 0, 0, 0 }; JVec(JGet(gen, "clearcolor"), cc, 3);
    unsigned clear = 0xFF000000u | (unsigned)(std::clamp(cc[0], 0., 1.) * 255) << 16 | (unsigned)(std::clamp(cc[1], 0., 1.) * 255) << 8 | (unsigned)(std::clamp(cc[2], 0., 1.) * 255);
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    std::vector<unsigned> canvas((size_t)g_W * g_H, clear);
    int drawn = 0;
    const JV* objs = JGet(&root, "objects");
    for (size_t oi = 0; objs && oi < objs->a.size(); oi++) {
        const JV& o = objs->a[oi];
        if (const JV* tx = JGet(&o, "text")) {   // a clock (or other text) object
            const JV* vis = JVal(JGet(&o, "visible")); if (vis && vis->t == 'b' && vis->n == 0) continue;
            Clock c = {}; double org[3] = { cw / 2, ch / 2, 0 }, scl[3] = { 1, 1, 1 }, siz[2] = { 400, 200 }, col[3] = { 1, 1, 1 };
            JVec(JGet(&o, "origin"), org, 3); JVec(JGet(&o, "scale"), scl, 3); JVec(JGet(&o, "size"), siz, 2); JVec(JGet(&o, "color"), col, 3);
            std::string ha = JStr(JGet(&o, "horizontalalign")), va = JStr(JGet(&o, "verticalalign"));
            c.halign = ha == "left" ? 0 : ha == "right" ? 2 : 1; c.valign = va == "top" ? 0 : va == "bottom" ? 2 : 1;
            double bw = siz[0] * std::fabs(scl[0]) * kx, bh = siz[1] * std::fabs(scl[1]) * ky, cx = (org[0] - cw / 2) * kx + g_W / 2.0, cy = (ch / 2 - org[1]) * ky + g_H / 2.0;
            double left = c.halign == 0 ? cx : c.halign == 1 ? cx - bw / 2 : cx - bw;   // the origin of a text is where its alignment points, not the middle of the box
            c.bx = (int)std::lround(left); c.by = (int)std::lround(cy - bh / 2); c.bw = std::max(1, (int)std::lround(bw)); c.bh = std::max(1, (int)std::lround(bh));
            c.blend = (int)JNum(JGet(&o, "colorBlendMode"), 0);
            double bx0 = c.bx, by0 = c.by, bx1 = c.bx + c.bw, by1 = c.by + c.bh;
            if (const JV* fx = JGet(&o, "effects")) for (auto& e : fx->a) {   // a perspective effect puts the box on a quad
                const JV* f = JGet(&e, "file"); if (!f || f->s.find("perspective") == std::string::npos) continue;
                const JV* ps = JGet(&e, "passes"); const JV* cs = ps && !ps->a.empty() ? JGet(&ps->a[0], "constantshadervalues") : nullptr; bool all = cs != nullptr;
                for (int i = 0; i < 4 && all; i++) { double v[2]; char key[16]; snprintf(key, sizeof(key), "point%d", i); if (JVec(JGet(cs, key), v, 2) == 2) { c.q[i * 2] = (float)v[0]; c.q[i * 2 + 1] = (float)v[1]; } else all = false; }
                if (all) { c.warp = true; bx0 = by0 = 1e9; bx1 = by1 = -1e9; for (int i = 0; i < 4; i++) { double px = c.bx + c.q[i * 2] * c.bw, py = c.by + c.q[i * 2 + 1] * c.bh; bx0 = std::min(bx0, px); bx1 = std::max(bx1, px); by0 = std::min(by0, py); by1 = std::max(by1, py); } }
            }
            c.rx0 = std::max(0, (int)std::floor(bx0)); c.ry0 = std::max(0, (int)std::floor(by0)); c.rx1 = std::min(g_W, (int)std::ceil(bx1)); c.ry1 = std::min(g_H, (int)std::ceil(by1));
            if (c.rx1 <= c.rx0 || c.ry1 <= c.ry0) continue;
            c.em = (float)(JNum(JGet(&o, "pointsize"), 32) * (ch / 540.0) * std::fabs(scl[1]) * ky);   // a point is a 540th of the canvas height in a scene
            c.pad = (float)(JNum(JGet(&o, "padding"), 0) * std::fabs(scl[0]) * kx);
            for (int i = 0; i < 3; i++) c.col[i] = (float)std::clamp(col[i], 0., 1.); c.alpha = (float)std::clamp(JNum(JGet(&o, "alpha"), 1.0), 0., 1.);
            std::string font = JStr(JGet(&o, "font")); c.font = Wide(font); c.pkg = pkgPath;
            const JV* script = tx->t == 'o' ? JVal(JGet(tx, "script")) : nullptr; const JV* sp = tx->t == 'o' ? JGet(tx, "scriptproperties") : nullptr;
            c.script = script && script->t == 's' && script->s.find("getHours") != std::string::npos;
            c.h24 = JNum(JGet(sp, "use24hFormat"), 1) != 0; c.secs = JNum(JGet(sp, "showSeconds"), 0) != 0;
            std::string dl = JStr(JGet(sp, "delimiter")); c.delim = dl.empty() ? L":" : Wide(dl);
            c.fixed = Wide(tx->t == 's' ? tx->s : JStr(JGet(tx, "value")));
            int rw = c.rx1 - c.rx0, rh = c.ry1 - c.ry0; c.under.resize((size_t)rw * rh);
            for (int y = 0; y < rh; y++) memcpy(&c.under[(size_t)y * rw], &canvas[(size_t)(c.ry0 + y) * g_W + c.rx0], (size_t)rw * 4);
            std::vector<unsigned> px;
            if (RenderClock(c, px)) { for (int y = 0; y < rh; y++) memcpy(&canvas[(size_t)(c.ry0 + y) * g_W + c.rx0], &px[(size_t)y * rw], (size_t)rw * 4); drawn++; }
            c.over.assign((size_t)rw * rh, 0u);
            g_clocks.push_back(std::move(c));
            continue;
        }
        std::string model = JStr(JGet(&o, "image")); if (model.empty() || !JGet(&o, "image") || !(JVal(JGet(&o, "visible")) ? (JVal(JGet(&o, "visible"))->t != 'b' || JVal(JGet(&o, "visible"))->n != 0) : true)) continue;
        JV mj, mat; if (!pk.Json(model, mj)) continue;
        std::string matName = JStr(JGet(&mj, "material")); if (matName.empty() || !pk.Json(matName, mat)) continue;
        const JV* pass = JGet(&mat, "passes"); pass = pass && !pass->a.empty() ? &pass->a[0] : nullptr;
        const JV* tx = JGet(pass, "textures"); std::string tex = tx && !tx->a.empty() ? JStr(&tx->a[0]) : std::string(); if (tex.empty()) continue;
        std::string blend = JStr(JGet(pass, "blending"));
        IWICBitmapSource* src = TexSource(wic, pk, "materials/" + tex + ".tex"); if (!src) continue;
        UINT iw = 0, ih = 0; src->GetSize(&iw, &ih);
        double org[3] = { cw / 2, ch / 2, 0 }, scl[3] = { 1, 1, 1 }, siz[2] = { (double)iw, (double)ih };
        JVec(JGet(&o, "origin"), org, 3); JVec(JGet(&o, "scale"), scl, 3); JVec(JGet(&o, "size"), siz, 2);
        double alpha = std::clamp(JNum(JGet(&o, "alpha"), 1.0), 0., 1.);
        double tint[3] = { 1, 1, 1 }; JVec(JGet(&o, "color"), tint, 3);   // a layer's colour multiplies its picture (the dark Porsche is a white fade tinted dark grey)
        for (double& v : tint) v = std::clamp(v, 0., 1.);
        bool tinted = tint[0] < 0.999 || tint[1] < 0.999 || tint[2] < 0.999;
        double dw = siz[0] * std::fabs(scl[0]) * kx, dh = siz[1] * std::fabs(scl[1]) * ky;
        double cx = (org[0] - cw / 2) * kx + g_W / 2.0, cy = (ch / 2 - org[1]) * ky + g_H / 2.0;
        int x0 = (int)std::lround(cx - dw / 2), y0 = (int)std::lround(cy - dh / 2), sw = std::max(1, (int)std::lround(dw)), sh = std::max(1, (int)std::lround(dh));
        int rx0 = std::max(0, x0), ry0 = std::max(0, y0), rx1 = std::min(g_W, x0 + sw), ry1 = std::min(g_H, y0 + sh);
        if (rx1 > rx0 && ry1 > ry0 && sw < 20000 && sh < 20000) {
            IWICBitmapScaler* sc = nullptr;
            if (SUCCEEDED(wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(src, sw, sh, (sw < (int)iw || sh < (int)ih) ? WICBitmapInterpolationModeFant : WICBitmapInterpolationModeCubic))) {
                int cwid = rx1 - rx0, chei = ry1 - ry0; std::vector<unsigned> tmp((size_t)cwid * chei); WICRect r = { rx0 - x0, ry0 - y0, cwid, chei };
                if (SUCCEEDED(sc->CopyPixels(&r, cwid * 4, (UINT)(tmp.size() * 4), (BYTE*)tmp.data()))) {
                    if (tinted) for (auto& s : tmp) {   // premultiplied BGRA: scaling the colour channels leaves the alpha alone
                        unsigned b = (unsigned)((s & 255) * tint[2]), g = (unsigned)((s >> 8 & 255) * tint[1]), rr = (unsigned)((s >> 16 & 255) * tint[0]);
                        s = (s & 0xFF000000u) | rr << 16 | g << 8 | b;
                    }
                    bool add = blend == "additive"; unsigned ia = (unsigned)std::lround(alpha * 256);
                    for (int y = 0; y < chei; y++) for (int x = 0; x < cwid; x++) {
                        unsigned s = tmp[(size_t)y * cwid + x], &d = canvas[(size_t)(ry0 + y) * g_W + rx0 + x]; unsigned sa = (s >> 24) * ia >> 8;
                        unsigned sb = (s & 255) * ia >> 8, sg = (s >> 8 & 255) * ia >> 8, sr = (s >> 16 & 255) * ia >> 8;
                        if (add) d = 0xFF000000u | std::min(255u, (d >> 16 & 255) + sr) << 16 | std::min(255u, (d >> 8 & 255) + sg) << 8 | std::min(255u, (d & 255) + sb);
                        else d = 0xFF000000u | std::min(255u, sr + (d >> 16 & 255) * (255 - sa) / 255) << 16 | std::min(255u, sg + (d >> 8 & 255) * (255 - sa) / 255) << 8 | std::min(255u, sb + (d & 255) * (255 - sa) / 255);
                    }
                    if (!add) for (auto& ck : g_clocks) {   // the same layer also goes into what lies over each clock drawn before it
                        int ix0 = std::max(rx0, ck.rx0), iy0 = std::max(ry0, ck.ry0), ix1 = std::min(rx1, ck.rx1), iy1 = std::min(ry1, ck.ry1), cw2 = ck.rx1 - ck.rx0;
                        for (int y = iy0; y < iy1; y++) for (int x = ix0; x < ix1; x++) {
                            unsigned s = tmp[(size_t)(y - ry0) * cwid + (x - rx0)], &d = ck.over[(size_t)(y - ck.ry0) * cw2 + (x - ck.rx0)]; unsigned sa = (s >> 24) * ia >> 8, inv = 255 - sa;
                            unsigned sb = (s & 255) * ia >> 8, sg = (s >> 8 & 255) * ia >> 8, sr = (s >> 16 & 255) * ia >> 8, da = d >> 24;
                            d = std::min(255u, sa + da * inv / 255) << 24 | std::min(255u, sr + (d >> 16 & 255) * inv / 255) << 16 | std::min(255u, sg + (d >> 8 & 255) * inv / 255) << 8 | std::min(255u, sb + (d & 255) * inv / 255);
                        }
                    }
                    drawn++;
                }
            }
            Rel(sc);
        }
        Rel(src);
    }
    Rel(wic);
    Log(L"scene layers drawn", (HRESULT)drawn);
    if (!drawn) return false;
    if (wh::S().Int(L"Wallpaper.Debug", 0)) {   // hidden: keep a copy of the composed picture to look at
        BITMAPFILEHEADER bf = { 0x4D42, (DWORD)(54 + canvas.size() * 4), 0, 0, 54 }; BITMAPINFOHEADER bi = { sizeof(bi), g_W, -g_H, 1, 32, BI_RGB };
        HANDLE h = CreateFileW((wh::Root() + L"\\logs\\scene-last.bmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(h, &bf, sizeof(bf), &n, nullptr); WriteFile(h, &bi, sizeof(bi), &n, nullptr); WriteFile(h, canvas.data(), (DWORD)(canvas.size() * 4), &n, nullptr); CloseHandle(h); }
    }
    bool shown = PresentPx(canvas.data());
    if (shown) { ArmClock(); SaveCache(pkgPath, canvas); }
    return shown;
}

