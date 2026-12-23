// Direct2D drawing onto a per-pixel-alpha layered window, plus icon helpers.
#pragma once
#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <dwrite.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <wincodec.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>

namespace gfx {

template <class T> inline void Release(T*& p) { if (p) { p->Release(); p = nullptr; } }

// Milliseconds from the performance counter. GetTickCount64 only moves every 15.6 ms, so a frame time taken from it is 0, 16 or 31 ms and every animation stutters.
inline ULONGLONG Ms() {
    static const double k = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000.0 / (double)f.QuadPart; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c); return (ULONGLONG)((double)c.QuadPart * k);
}

// Frame clock tied to the display. A 16 ms SetTimer fires on the 15.6 ms system tick, so it really runs at 32 fps and drifts against the refresh; this posts
// one WM_TIMER(id) to the window per DWM refresh instead (60, 144 ... Hz). The handler calls Ack() first; until then no further frame is queued.
class Pacer {
   public:
    // true when it was not running before
    bool Start(HWND h, UINT_PTR id) {
        if (m_run) return false;
        m_h = h; m_id = id; m_pend = 0; m_run = true;
        unsigned g = ++m_gen;
        if (m_th) { WaitForSingleObject(m_th, 60); CloseHandle(m_th); m_th = nullptr; }
        m_th = CreateThread(nullptr, 0, Run, new Arg{ this, g }, 0, nullptr);
        if (m_th) SetThreadPriority(m_th, THREAD_PRIORITY_HIGHEST);
        return true;
    }
    void Stop() { m_run = false; ++m_gen; }
    void Ack() { m_pend = 0; }
    bool Running() const { return m_run; }
    ~Pacer() { Stop(); if (m_th) { WaitForSingleObject(m_th, 100); CloseHandle(m_th); } }

   private:
    struct Arg { Pacer* p; unsigned gen; };
    static DWORD WINAPI Run(LPVOID a) {
        Arg arg = *(Arg*)a; delete (Arg*)a; Pacer* p = arg.p;
        typedef HRESULT(WINAPI * Flush)();
        static Flush flush = [] { HMODULE m = LoadLibraryW(L"dwmapi.dll"); return m ? (Flush)GetProcAddress(m, "DwmFlush") : nullptr; }();
        while (p->m_run && p->m_gen == arg.gen) {
            if (!flush || FAILED(flush())) Sleep(8);   // composition off: a steady 125 Hz is still better than a busy loop
            if (!p->m_run || p->m_gen != arg.gen) break;
            if (InterlockedExchange(&p->m_pend, 1) == 0) PostMessageW(p->m_h, WM_TIMER, p->m_id, 0);
        }
        return 0;
    }
    HWND m_h = nullptr; UINT_PTR m_id = 0; HANDLE m_th = nullptr;
    volatile bool m_run = false; volatile unsigned m_gen = 0; volatile LONG m_pend = 0;
};

struct Factories {
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    IWICImagingFactory* wic = nullptr;
    bool Init() {
        if (d2d) return true;
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dw);
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
        return d2d && dw && wic;
    }
};
inline Factories& F() { static Factories f; return f; }

// A layered window surface. Draw with Begin()/End(); End() pushes the pixels to the screen.
class Layer {
   public:
    bool Create(HWND hwnd, int w, int h) {
        m_hwnd = hwnd;
        return Resize(w, h);
    }
    bool Resize(int w, int h) {
        Free();
        m_w = w; m_h = h;
        HDC screen = GetDC(nullptr);
        m_dc = CreateCompatibleDC(screen);
        BITMAPINFO bi = {};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
        m_dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!m_dib) return false;
        SelectObject(m_dc, m_dib);
        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));   // ends up in normal memory anyway: the graphics card would only cost 30 MB
        return SUCCEEDED(F().d2d->CreateDCRenderTarget(&p, &m_rt));
    }
    ID2D1DCRenderTarget* Begin() {
        RECT rc = { 0, 0, m_w, m_h };
        m_rt->BindDC(m_dc, &rc);
        m_rt->BeginDraw();
        m_rt->Clear(D2D1::ColorF(0, 0.f));
        return m_rt;
    }
    // x,y: top-left of the window on screen.
    void End(int x, int y) {
        m_rt->EndDraw();
        POINT dst = { x, y }, src = { 0, 0 };
        SIZE sz = { m_w, m_h };
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(m_hwnd, nullptr, &dst, &sz, m_dc, &src, 0, &bf, ULW_ALPHA);
    }
    int W() const { return m_w; }
    int H() const { return m_h; }
    ~Layer() { Free(); }

   private:
    void Free() {
        Release(m_rt);
        if (m_dib) { DeleteObject(m_dib); m_dib = nullptr; }
        if (m_dc) { DeleteDC(m_dc); m_dc = nullptr; }
    }
    HWND m_hwnd = nullptr;
    int m_w = 0, m_h = 0;
    HDC m_dc = nullptr;
    HBITMAP m_dib = nullptr;
    void* m_bits = nullptr;
    ID2D1DCRenderTarget* m_rt = nullptr;
};

// HBITMAP / HICON -> D2D bitmap (premultiplied BGRA).
inline ID2D1Bitmap* BitmapFromWic(ID2D1RenderTarget* rt, IWICBitmapSource* src) {
    IWICFormatConverter* conv = nullptr;
    ID2D1Bitmap* out = nullptr;
    if (SUCCEEDED(F().wic->CreateFormatConverter(&conv))) {
        if (SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            rt->CreateBitmapFromWicBitmap(conv, nullptr, &out);
        conv->Release();
    }
    return out;
}

inline ID2D1Bitmap* BitmapFromHIcon(ID2D1RenderTarget* rt, HICON icon) {
    IWICBitmap* bmp = nullptr;
    ID2D1Bitmap* out = nullptr;
    if (icon && SUCCEEDED(F().wic->CreateBitmapFromHICON(icon, &bmp))) { out = BitmapFromWic(rt, bmp); bmp->Release(); }
    return out;
}

// CPU-side copies (device independent, premultiplied BGRA); make a D2D bitmap per render target from them.
inline IWICBitmap* WicPremultiplied(IWICBitmapSource* src) {
    IWICFormatConverter* conv = nullptr;
    IWICBitmap* out = nullptr;
    if (SUCCEEDED(F().wic->CreateFormatConverter(&conv))) {
        if (SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            F().wic->CreateBitmapFromSource(conv, WICBitmapCacheOnLoad, &out);
        conv->Release();
    }
    return out;
}

// Icons that only come in a small size are handed out centred in a big transparent square: crop to what is drawn and scale it up to fill.
inline IWICBitmap* TrimIcon(IWICBitmap* src) {
    if (!src) return src;
    UINT w = 0, h = 0; src->GetSize(&w, &h); if (w < 16 || h < 16) return src;
    std::vector<BYTE> px((size_t)w * h * 4);
    if (FAILED(src->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) return src;
    UINT x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) if (px[((size_t)y * w + x) * 4 + 3] > 10) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
    if (x1 < x0 || y1 < y0) return src;
    UINT bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    if (bw * 100 > w * 82 && bh * 100 > h * 82) return src;   // already fills its canvas
    UINT side = std::max(bw, bh); side += side / 10 + 2; side = std::min(side, std::min(w, h));
    int sx = std::clamp((int)((x0 + x1) / 2) - (int)side / 2, 0, (int)(w - side)), sy = std::clamp((int)((y0 + y1) / 2) - (int)side / 2, 0, (int)(h - side));
    IWICBitmapClipper* clip = nullptr; IWICBitmapScaler* sc = nullptr; IWICBitmap* out = nullptr;
    if (SUCCEEDED(F().wic->CreateBitmapClipper(&clip))) {
        WICRect r = { sx, sy, (INT)side, (INT)side };
        if (SUCCEEDED(clip->Initialize(src, &r)) && SUCCEEDED(F().wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(clip, w, h, WICBitmapInterpolationModeCubic)))
            F().wic->CreateBitmapFromSource(sc, WICBitmapCacheOnLoad, &out);
    }
    if (sc) sc->Release(); if (clip) clip->Release();
    if (out) { src->Release(); return out; }
    return src;
}

// Every icon the same optical size in the middle of its square; full square pictures get the round corners of the others. Takes over src.
inline IWICBitmap* Neat(IWICBitmap* src) {
    UINT w = 0, h = 0; if (!src || FAILED(src->GetSize(&w, &h)) || w != h || w < 32 || w > 512) return src;
    std::vector<BYTE> px((size_t)w * h * 4); if (FAILED(src->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) return src;
    auto al = [&](UINT x, UINT y) { return (int)px[((size_t)y * w + x) * 4 + 3]; };
    UINT x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) if (al(x, y) > 40) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
    if (x1 <= x0 || y1 <= y0) return src;
    UINT bw = x1 - x0 + 1, bh = y1 - y0 + 1, big = std::max(bw, bh), in = std::max(1u, big / 40);
    bool square = std::min(bw, bh) * 100 > big * 92 && al(x0 + in, y0 + in) > 200 && al(x1 - in, y0 + in) > 200 && al(x0 + in, y1 - in) > 200 && al(x1 - in, y1 - in) > 200;
    float want = w * (square ? 0.90f : 0.96f), k = std::min(want / big, 2.f);
    UINT nw = std::max(1u, (UINT)(bw * k + 0.5f)), nh = std::max(1u, (UINT)(bh * k + 0.5f)); IWICBitmapClipper* clip = nullptr; IWICBitmapScaler* sc = nullptr; IWICBitmap* out = nullptr;
    WICRect r = { (INT)x0, (INT)y0, (INT)bw, (INT)bh }; std::vector<BYTE> im((size_t)nw * nh * 4);
    bool ok = SUCCEEDED(F().wic->CreateBitmapClipper(&clip)) && SUCCEEDED(clip->Initialize(src, &r)) && SUCCEEDED(F().wic->CreateBitmapScaler(&sc)) &&
              SUCCEEDED(sc->Initialize(clip, nw, nh, WICBitmapInterpolationModeFant)) && SUCCEEDED(sc->CopyPixels(nullptr, nw * 4, (UINT)im.size(), im.data()));
    if (sc) sc->Release(); if (clip) clip->Release(); if (!ok) return src;
    std::vector<BYTE> res(px.size(), 0); UINT ox = (w - nw) / 2, oy = (h - nh) / 2; float rad = nw * 0.225f;
    for (UINT y = 0; y < nh; y++) for (UINT x = 0; x < nw; x++) {
        float m = 1.f;
        if (square) { float dx = std::max({ rad - (x + .5f), (x + .5f) - (nw - rad), 0.f }), dy = std::max({ rad - (y + .5f), (y + .5f) - (nh - rad), 0.f }); m = std::clamp(rad + 0.5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f); }
        for (int c = 0; c < 4; c++) res[((size_t)(oy + y) * w + ox + x) * 4 + c] = (BYTE)(im[((size_t)y * nw + x) * 4 + c] * m + 0.5f);
    }
    if (FAILED(F().wic->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppPBGRA, w * 4, (UINT)res.size(), res.data(), &out)) || !out) return src;
    src->Release(); return out;
}

inline IWICBitmap* ShellIconWic(const std::wstring& path, int size) {
    IShellItem* item = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) return nullptr;
    IWICBitmap* out = nullptr;
    IShellItemImageFactory* f = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&f)))) {
        HBITMAP hb = nullptr;
        SIZE sz = { size, size };
        if (SUCCEEDED(f->GetImage(sz, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &hb)) && hb) {
            IWICBitmap* wb = nullptr;
            if (SUCCEEDED(F().wic->CreateBitmapFromHBITMAP(hb, nullptr, WICBitmapUseAlpha, &wb))) { out = WicPremultiplied(wb); wb->Release(); }
            DeleteObject(hb);
        }
        f->Release();
    }
    item->Release();
    return out;
}

// ---- icon cache on disk: shell icons are slow to extract right after logon, so the finished bitmaps are kept in <root>\cache\icons ----
namespace iconcache {
struct Hdr { unsigned magic, w, h; unsigned long long stamp, saved; };
inline unsigned long long Fnv(const std::wstring& s) { unsigned long long h = 1469598103934665603ull; for (wchar_t c : s) { h ^= (unsigned long long)towlower(c); h *= 1099511628211ull; } return h; }
inline unsigned long long Stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
    return 0;
}
inline unsigned long long Now() { FILETIME f; GetSystemTimeAsFileTime(&f); return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }
inline std::wstring Dir() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; s = s.substr(0, s.find_last_of(L'\\'));
    for (;;) {   // ...\mods\<id>\whlite.exe -> the folder that holds "mods"
        size_t k = s.find_last_of(L'\\'); if (k == std::wstring::npos) break;
        bool mods = _wcsicmp(s.c_str() + k + 1, L"mods") == 0; s = s.substr(0, k);
        if (mods) break;
    }
    return s + L"\\cache";
}
}  // namespace iconcache

inline IWICBitmap* CachedShellIconWic(const std::wstring& path, int size) {
    using namespace iconcache;
    if (path.rfind(L"shell:RecycleBin", 0) == 0) return ShellIconWic(path, size);   // changes with the bin's contents
    std::wstring dir = Dir();
    wchar_t nm[48]; swprintf(nm, 48, L"\\icons\\%016llx_%d.ic", Fnv(path), size);
    std::wstring file = dir + nm;
    unsigned long long stamp = Stamp(path), now = Now();
    const unsigned long long kMaxAge = 14ull * 24 * 3600 * 10000000ull;
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        Hdr hd; DWORD n = 0; IWICBitmap* out = nullptr;
        if (ReadFile(h, &hd, sizeof(hd), &n, nullptr) && n == sizeof(hd) && hd.magic == 0x43494858 && hd.w && hd.h && hd.w <= 512 && hd.h <= 512 &&
            now - hd.saved < kMaxAge && (!stamp || hd.stamp == stamp)) {
            std::string px((size_t)hd.w * hd.h * 4, 0);
            if (ReadFile(h, &px[0], (DWORD)px.size(), &n, nullptr) && n == px.size())
                F().wic->CreateBitmapFromMemory(hd.w, hd.h, GUID_WICPixelFormat32bppPBGRA, hd.w * 4, (UINT)px.size(), (BYTE*)px.data(), &out);
        }
        CloseHandle(h);
        if (out) return out;
    }
    IWICBitmap* bmp = TrimIcon(ShellIconWic(path, size));
    UINT w = 0, ht = 0;
    if (bmp && SUCCEEDED(bmp->GetSize(&w, &ht)) && w && ht && w <= 512 && ht <= 512) {
        std::string px((size_t)w * ht * 4, 0);
        if (SUCCEEDED(bmp->CopyPixels(nullptr, w * 4, (UINT)px.size(), (BYTE*)px.data()))) {
            CreateDirectoryW(dir.c_str(), nullptr); CreateDirectoryW((dir + L"\\icons").c_str(), nullptr);
            std::wstring tmp = file + L"." + std::to_wstring(GetCurrentProcessId());
            HANDLE o = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (o != INVALID_HANDLE_VALUE) {
                Hdr hd = { 0x43494858, w, ht, stamp, now }; DWORD n;
                bool ok = WriteFile(o, &hd, sizeof(hd), &n, nullptr) && WriteFile(o, px.data(), (DWORD)px.size(), &n, nullptr);
                CloseHandle(o);
                if (ok) MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING); else DeleteFileW(tmp.c_str());
            }
        }
    }
    return bmp;
}

inline IWICBitmap* HIconWic(HICON icon) {
    IWICBitmap* bmp = nullptr;
    IWICBitmap* out = nullptr;
    if (icon && SUCCEEDED(F().wic->CreateBitmapFromHICON(icon, &bmp))) { out = WicPremultiplied(bmp); bmp->Release(); }
    return out;
}

// Shell icon at the requested size for a file path or a "shell:" parsing name (AppsFolder\AUMID, Recycle Bin...).
inline ID2D1Bitmap* ShellIcon(ID2D1RenderTarget* rt, const std::wstring& path, int size) {
    IShellItem* item = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) return nullptr;
    ID2D1Bitmap* out = nullptr;
    IShellItemImageFactory* f = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&f)))) {
        HBITMAP hb = nullptr;
        SIZE sz = { size, size };
        if (SUCCEEDED(f->GetImage(sz, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &hb)) && hb) {
            IWICBitmap* wb = nullptr;
            if (SUCCEEDED(F().wic->CreateBitmapFromHBITMAP(hb, nullptr, WICBitmapUseAlpha, &wb))) { out = BitmapFromWic(rt, wb); wb->Release(); }
            DeleteObject(hb);
        }
        f->Release();
    }
    item->Release();
    return out;
}

inline IDWriteTextFormat* Font(const wchar_t* family, float size, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_NORMAL) {
    IDWriteTextFormat* tf = nullptr;
    F().dw->CreateTextFormat(family, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &tf);
    if (tf) { tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    return tf;
}

inline D2D1_COLOR_F Hex(const std::wstring& s, D2D1_COLOR_F def = { 0, 0, 0, 1 }) {
    // #RRGGBB or #RRGGBBAA
    if (s.size() < 7 || s[0] != L'#') return def;
    unsigned v = (unsigned)wcstoul(s.c_str() + 1, nullptr, 16);
    float r, g, b, a = 1.f;
    if (s.size() >= 9) { r = ((v >> 24) & 255) / 255.f; g = ((v >> 16) & 255) / 255.f; b = ((v >> 8) & 255) / 255.f; a = (v & 255) / 255.f; }
    else { r = ((v >> 16) & 255) / 255.f; g = ((v >> 8) & 255) / 255.f; b = (v & 255) / 255.f; }
    return { r, g, b, a };
}

// ---- GPU surface: Direct2D on a DXGI swap chain shown through DirectComposition --------------------------------
// Much lighter than the layered-window path above: no CPU rasterising and no per-frame copy of the whole window.
// The window must be created with WS_EX_NOREDIRECTIONBITMAP (and not WS_EX_LAYERED). Transparent areas still
// receive mouse input, so answer WM_NCHITTEST with HTTRANSPARENT outside the visible shapes.
struct Gpu {
    ID3D11Device* d3d = nullptr;
    IDXGIFactory2* fac = nullptr;
    ID2D1Factory1* d2d = nullptr;
    ID2D1Device* dev = nullptr;
    IDCompositionDevice* dcomp = nullptr;
    bool soft = false;   // set before the first drawing: draws with the processor. For tools that draw a small picture now and then: 27 MB and 60 ms less (measured)
    bool Init() {
        if (dev) return true;
        if (!F().Init()) return false;
        // No worker threads of the graphics driver: our pictures are small, and it saves 16 MB and 20 threads in every tool (measured).
        const UINT fl = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
        HRESULT hr = D3D11CreateDevice(nullptr, soft ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr, fl, nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
        if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, fl, nullptr, 0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
        if (FAILED(hr)) return false;
        IDXGIDevice* dx = nullptr; d3d->QueryInterface(IID_PPV_ARGS(&dx));
        IDXGIAdapter* ad = nullptr; dx->GetAdapter(&ad); ad->GetParent(IID_PPV_ARGS(&fac)); ad->Release();
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), nullptr, (void**)&d2d);
        d2d->CreateDevice(dx, &dev);
        DCompositionCreateDevice(dx, IID_PPV_ARGS(&dcomp));
        dx->Release();
        return dev && dcomp && fac;
    }
    void Free() {   // gives the graphics driver's memory back; every surface and bitmap must be gone. Init() starts it again
        if (d3d) { ID3D11DeviceContext* c = nullptr; d3d->GetImmediateContext(&c); if (c) { c->ClearState(); c->Flush(); c->Release(); } }
        Release(dcomp); Release(dev); Release(d2d); Release(fac); Release(d3d);
    }
};
inline Gpu& G() { static Gpu g; return g; }

class Surface {
   public:
    bool Create(HWND hwnd, int w, int h) {
        if (!G().Init()) return false;
        m_w = w; m_h = h;
        DXGI_SWAP_CHAIN_DESC1 sd = {};
        sd.Width = w; sd.Height = h; sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(G().fac->CreateSwapChainForComposition(G().d3d, &sd, nullptr, &m_sc))) return false;
        G().dcomp->CreateTargetForHwnd(hwnd, TRUE, &m_target);
        G().dcomp->CreateVisual(&m_visual);
        m_visual->SetContent(m_sc);
        m_target->SetRoot(m_visual);
        G().dcomp->Commit();
        return SUCCEEDED(G().dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_ctx));
    }
    void Resize(int w, int h) {
        if (!m_sc || (w == m_w && h == m_h)) return;
        m_w = w; m_h = h;
        m_ctx->SetTarget(nullptr);
        m_sc->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
    }
    // Returns a context that works in device pixels; the caller draws everything in physical pixels.
    ID2D1DeviceContext* Begin() {
        IDXGISurface* s = nullptr;
        if (FAILED(m_sc->GetBuffer(0, IID_PPV_ARGS(&s)))) return nullptr;
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
        ID2D1Bitmap1* bmp = nullptr;
        m_ctx->CreateBitmapFromDxgiSurface(s, &bp, &bmp);
        s->Release();
        m_ctx->SetTarget(bmp);
        if (bmp) bmp->Release();
        m_ctx->BeginDraw();
        m_ctx->Clear(D2D1::ColorF(0, 0.f));
        return m_ctx;
    }
    void End(UINT sync = 1) {
        HRESULT d = m_ctx->EndDraw();
        m_ctx->SetTarget(nullptr);
        HRESULT p = m_sc->Present(sync, 0);   // vsync by default: paces the animation to the display
        // The graphics device is gone (driver update or reset, sometimes after sleep): nothing would ever be drawn again.
        // Stop cleanly; whlite starts the tool again within seconds with a new device.
        if (d == D2DERR_RECREATE_TARGET || p == DXGI_ERROR_DEVICE_REMOVED || p == DXGI_ERROR_DEVICE_RESET) PostQuitMessage(0);
    }
    int W() const { return m_w; }
    int H() const { return m_h; }
    IDXGISwapChain1* Chain() const { return m_sc; }   // for drawing with Direct3D instead of Begin/End
    void Free() { Release(m_ctx); Release(m_visual); Release(m_target); Release(m_sc); m_w = m_h = 0; }
    ~Surface() { Free(); }

   private:
    int m_w = 0, m_h = 0;
    IDXGISwapChain1* m_sc = nullptr;
    IDCompositionTarget* m_target = nullptr;
    IDCompositionVisual* m_visual = nullptr;
    ID2D1DeviceContext* m_ctx = nullptr;
};

}  // namespace gfx
