// Real glass: what lies behind one of our windows, live, bent by the edge and softened by the graphics card.
// On Windows build 26300 every blur Windows offers comes out black, so it is made here. A small helper window outside every screen shows Windows' own live thumbnails of
// the windows that lie behind ours, and Windows.Graphics.Capture hands that helper over as a texture. The screen itself is never copied, nothing leaves the graphics card but
// a handful of pixels for the brightness, and while nothing changes behind the glass nothing is drawn either.
#pragma once
#include "gfx.h"
#include "glass_shader.h"
#include <windows.graphics.capture.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <d3d11_4.h>
#include <dwmapi.h>
#include <array>
#include <atomic>
#include <memory>

extern "C" HRESULT __stdcall CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*, ::IInspectable**);
struct IWhTexture : ::IUnknown { virtual HRESULT __stdcall GetInterface(REFIID, void**) = 0; };   // IDirect3DDxgiInterfaceAccess, not in these headers
__CRT_UUID_DECL(IWhTexture, 0xA9B3D012, 0x3DF2, 0x4EE3, 0xB8, 0xD1, 0x86, 0x95, 0xF4, 0x57, 0xD3, 0xC1)

namespace wh {

constexpr UINT WM_BEHIND = WM_APP + 77;   // to the window: what lies behind it changed, draw again

inline bool BlurOn() {   // follows the transparency switch of Windows and high contrast
    static ULONGLONG next = 0; static bool on = true; ULONGLONG now = GetTickCount64();
    if (now < next) return on;
    next = now + 3000;
    DWORD v = 1, n = sizeof(v); RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &v, &n);
    HIGHCONTRASTW hc = { sizeof(hc) }; SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    return on = v && !(hc.dwFlags & HCF_HIGHCONTRASTON);
}

struct GlassLook { float edge = 14, bend = 18, blur = 3, shade = 0.22f, spread = 26, gleam = 0.62f, plain = 0.30f, hold = 0.34f; D2D1_COLOR_F tint = { 0, 0, 0, 0 }; };   // sizes in device independent pixels

// The shader and what goes with it, one per process.
struct GlassPipe {
    struct Const { float box[4], tint[4], target[2], pic[2], rad, edge, bend, blur, fade, ink, shade, px, gleam, plain, hold, have, flat, spread, quarter[2], org[2], unused[2]; };
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader *ps = nullptr, *middle = nullptr, *quart = nullptr; ID3D11Buffer* cb = nullptr; ID3D11SamplerState* lin = nullptr; ID3D11BlendState* over = nullptr; ID3D11RasterizerState* flat = nullptr; ID3D11DeviceContext* dc = nullptr;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice dev{ nullptr };
    bool Init() {
        if (dc) return true;
        ID3D11Device* d = gfx::G().d3d; if (!d) return false;
        D3D11_BUFFER_DESC b = { sizeof(Const), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        D3D11_SAMPLER_DESC s = {}; s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.MaxLOD = D3D11_FLOAT32_MAX;
        D3D11_BLEND_DESC o = {}; o.RenderTarget[0] = { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
        D3D11_RASTERIZER_DESC r = {}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = TRUE;
        if (FAILED(d->CreateVertexShader(kGlass_vs, sizeof(kGlass_vs), nullptr, &vs)) || FAILED(d->CreatePixelShader(kGlass_ps, sizeof(kGlass_ps), nullptr, &ps)) || FAILED(d->CreatePixelShader(kGlass_middle, sizeof(kGlass_middle), nullptr, &middle)) || FAILED(d->CreatePixelShader(kGlass_quart, sizeof(kGlass_quart), nullptr, &quart)) || FAILED(d->CreateBuffer(&b, nullptr, &cb)) ||
            FAILED(d->CreateSamplerState(&s, &lin)) || FAILED(d->CreateBlendState(&o, &over)) || FAILED(d->CreateRasterizerState(&r, &flat))) return false;
        IDXGIDevice* x = nullptr; if (SUCCEEDED(d->QueryInterface(&x))) { winrt::com_ptr<::IInspectable> i; if (SUCCEEDED(CreateDirect3D11DeviceFromDXGIDevice(x, i.put()))) dev = i.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>(); x->Release(); }
        d->GetImmediateContext(&dc); ID3D11Multithread* mt = nullptr; if (SUCCEEDED(dc->QueryInterface(__uuidof(ID3D11Multithread), (void**)&mt))) { mt->SetMultithreadProtected(TRUE); mt->Release(); }   // the capture uses the device from a thread of its own
        return true;
    }
    void Free() { gfx::Release(vs); gfx::Release(ps); gfx::Release(middle); gfx::Release(quart); gfx::Release(cb); gfx::Release(lin); gfx::Release(over); gfx::Release(flat); gfx::Release(dc); dev = nullptr; }   // before gfx::G().Free()
    void Run(ID3D11RenderTargetView* to, const Const& c, ID3D11ShaderResourceView** from, ID3D11PixelShader* with, UINT pieces) {
        D3D11_MAPPED_SUBRESOURCE m; if (FAILED(dc->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
        memcpy(m.pData, &c, sizeof(c)); dc->Unmap(cb, 0); D3D11_VIEWPORT vp = { 0, 0, c.target[0], c.target[1], 0, 1 }; const float one[4] = { 1, 1, 1, 1 };
        dc->OMSetRenderTargets(1, &to, nullptr); dc->OMSetBlendState(over, one, ~0u); dc->OMSetDepthStencilState(nullptr, 0); dc->RSSetState(flat); dc->RSSetViewports(1, &vp); dc->IASetInputLayout(nullptr); dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        dc->VSSetShader(vs, nullptr, 0); dc->GSSetShader(nullptr, nullptr, 0); dc->HSSetShader(nullptr, nullptr, 0); dc->DSSetShader(nullptr, nullptr, 0); dc->PSSetShader(with, nullptr, 0);
        dc->VSSetConstantBuffers(0, 1, &cb); dc->PSSetConstantBuffers(0, 1, &cb); dc->PSSetShaderResources(0, 2, from); dc->PSSetSamplers(0, 1, &lin); dc->DrawInstanced(4, pieces, 0, 0);
    }
};
inline GlassPipe& Pipe() { static GlassPipe p; return p; }

class Glass {
    using Item = winrt::Windows::Graphics::Capture::GraphicsCaptureItem; using Pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool; using Session = winrt::Windows::Graphics::Capture::GraphicsCaptureSession; using Frame = winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame;

   public:
    ~Glass() { Off(); if (m_help) DestroyWindow(m_help); Drop(); }

    // The window is on screen or about to be. need: the part of it (window pixels) where there is glass; everything outside it is not looked at. Costs nothing when called again with the same.
    void On(HWND win, RECT need) {
        if (!BlurOn()) { Off(); return; }
        m_win = win; bool grew = !EqualRect(&need, &m_need); m_need = need;
        if (!m_on) { if (GetTickCount64() >= m_retry && !Start()) m_retry = GetTickCount64() + 5000; } else if (grew) Check();
    }
    void Off() {
        if (!m_on) return;
        m_on = false; Opened(); auto& a = All(); a.erase(std::remove(a.begin(), a.end(), this), a.end()); if (a.empty()) Hook(false);
        Close(); for (auto& s : m_src) if (s.t) DwmUnregisterThumbnail(s.t); m_src.clear(); for (UINT_PTR t : { 1, 2, 3, 5 }) KillTimer(m_help, t); ShowWindow(m_help, SW_HIDE); Drop(); m_live = false; m_inks.clear(); m_n = 0;
    }
    bool Live() const { return m_live; }

    // Before drawing: takes the newest picture. For a test: Put() gives it one.
    void Take() {
        if (m_open && !Early()) try {
            *m_told = false; Frame f{ nullptr }; int n = 0; while (Frame q = m_pool.TryGetNextFrame()) { if (f) f.Close(); f = q; n++; }
            if (f) {
                m_tookAt = gfx::Ms();
                winrt::com_ptr<IWhTexture> a; ID3D11Texture2D* t = nullptr; reinterpret_cast<::IUnknown*>(winrt::get_abi(f.Surface()))->QueryInterface(__uuidof(IWhTexture), a.put_void());
                if (a && SUCCEEDED(a->GetInterface(__uuidof(ID3D11Texture2D), (void**)&t))) { D3D11_TEXTURE2D_DESC d; t->GetDesc(&d); RECT all = { 0, 0, (LONG)d.Width, (LONG)d.Height }, c; if (IntersectRect(&c, &m_need, &all) && Room(c.right - c.left, c.bottom - c.top)) { D3D11_BOX b = { (UINT)c.left, (UINT)c.top, 0, (UINT)c.right, (UINT)c.bottom, 1 }; Pipe().dc->CopySubresourceRegion(m_tex, 0, 0, 0, 0, t, 0, &b); m_org = { c.left, c.top }; Fresh(); } t->Release(); }
                f.Close(); if (n >= kFrames) Nudge();   // we were late: what changed while there was no room comes now
            }
        } catch (...) { Off(); m_retry = GetTickCount64() + 5000; }
        ULONGLONG now = gfx::Ms(); m_step = std::min(0.05f, (now - m_inkAt) / 1000.f) * 6.f; m_inkAt = now; m_n = 0;   // text changes colour in a sixth of a second
    }
    bool Fading() const { if (m_live && Have() < 1.f) return true; for (size_t i = 0; i < m_n; i++) if (m_inks[i].v != m_inks[i].to || Goal(m_inks[i]) != m_inks[i].to) return true; return false; }   // draw another one
    bool News() {   // after WM_BEHIND: is there something to draw? On the processor a picture that differs less than one can see is let go: a slow live wallpaper then costs next to nothing
        const unsigned was = m_count; std::vector<BYTE> drawn = m_drawn; Take(); if (m_count == was) return Fading();
        if (!gfx::G().soft) return true;
        Measure(); int far_ = m_px.size() == drawn.size() ? 0 : 255; for (size_t i = 0; far_ < 2 && i < m_px.size(); i++) far_ = std::max(far_, std::abs(m_px[i] - drawn[i]));
        m_drawn = far_ < 2 ? drawn : m_px; return far_ >= 2 || Fading();
    }
    void Put(const void* px, int w, int h) { Pipe().Init(); if (!Room(w, h)) return; m_org = {}; Pipe().dc->UpdateSubresource(m_tex, 0, nullptr, px, w * 4, 0); m_measured = 0; m_inks.clear(); m_n = 0; Fresh(); m_liveAt = 0; }

    // One slab of glass into what rt draws on; the rectangle is in rt's own coordinates. Returns which text fits on it: 0 = white .. 1 = dark. g: null = no picture, simply see-through.
    static float Slab(Glass* g, ID2D1DeviceContext* rt, D2D1_RECT_F r, float rad, float dpi, float e, const GlassLook& k) {
        if (!Pipe().Init()) return 0;
        rt->Flush(); D2D1_MATRIX_3X2_F m; rt->GetTransform(&m); float z = m._11; r = { r.left * z + m._31, r.top * z + m._32, r.right * z + m._31, r.bottom * z + m._32 };
        float ink = g ? g->InkOn({ (LONG)r.left, (LONG)r.top, (LONG)r.right, (LONG)r.bottom }) : 0.f;
        ID2D1Image* im = nullptr; ID2D1Bitmap1* bm = nullptr; IDXGISurface* sf = nullptr; ID3D11Texture2D* t = nullptr; ID3D11RenderTargetView* v = nullptr;
        rt->GetTarget(&im); if (im) im->QueryInterface(IID_PPV_ARGS(&bm)); if (bm) bm->GetSurface(&sf); if (sf) sf->QueryInterface(IID_PPV_ARGS(&t)); if (t) gfx::G().d3d->CreateRenderTargetView(t, nullptr, &v);
        if (v) {
            D3D11_TEXTURE2D_DESC d; t->GetDesc(&d); bool live = g && g->m_live;
            GlassPipe::Const c = { { r.left, r.top, r.right, r.bottom }, { k.tint.r, k.tint.g, k.tint.b, k.tint.a }, { (float)d.Width, (float)d.Height }, { live ? (float)g->m_tw : 1.f, live ? (float)g->m_th : 1.f },
                rad * z, std::max(1.f, k.edge * dpi * z), k.bend * dpi * z, k.blur * dpi, e, ink, k.shade, dpi * z, k.gleam, k.plain, k.hold, live ? g->Have() : 0.f, 0, k.spread * dpi * z, {}, { live ? (float)g->m_org.x : 0.f, live ? (float)g->m_org.y : 0.f }, {} };
            ID3D11ShaderResourceView* s[2] = { live ? g->m_view : nullptr, live && c.blur > 6 ? g->Softened(c) : nullptr };
            auto draw = [&] { for (int part = 0; part < 2; part++) { c.flat = (float)part; Pipe().Run(v, c, s, part ? Pipe().middle : Pipe().ps, part ? 1 : 4); } };   // the frame with the round edge, then the middle
            if (gfx::G().soft && g && g->m_n == 1) g->Kept(t, d, c, draw); else draw();
            ID3D11RenderTargetView* no = nullptr; ID3D11ShaderResourceView* none[2] = {}; Pipe().dc->OMSetRenderTargets(1, &no, nullptr); Pipe().dc->PSSetShaderResources(0, 2, none);
        }
        gfx::Release(v); gfx::Release(t); gfx::Release(sf); gfx::Release(bm); gfx::Release(im); return ink;
    }

    // Goes over the windows behind ours: called by the events below, and once a second to be sure.
    void Check() {
        if (!m_on) return;
        m_checked = gfx::Ms(); RECT my; if (!GetWindowRect(m_win, &my)) return;
        if (my.right - my.left != m_w || my.bottom - my.top != m_h) {
            if (m_opening || !Place(my)) return;   // being opened: a moment later
            try { m_pool.Recreate(Pipe().dev, kFormat, kFrames, { m_w, m_h }); *m_told = false; } catch (...) { Off(); return; }
        }
        struct Find { HWND me; RECT r; bool below; std::vector<Src> v; } f = { m_win, m_need, false, {} }; OffsetRect(&f.r, my.left, my.top);
        EnumWindows([](HWND h, LPARAM p) -> BOOL {   // from front to back
            Find& f = *(Find*)p; if (h == f.me) { f.below = true; return TRUE; }
            RECT w, x; DWORD hid = 0, aff = 0; if (!f.below || !IsWindowVisible(h) || IsIconic(h) || !GetWindowRect(h, &w) || !IntersectRect(&x, &w, &f.r)) return TRUE;
            if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &hid, sizeof(hid))) && hid) return TRUE;
            if (GetWindowDisplayAffinity(h, &aff) && aff) return TRUE;   // it may not be captured: look past it
            POINT o = { w.left, w.top }; DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &w, sizeof(w)); if (!IntersectRect(&x, &w, &f.r)) return TRUE;   // what one sees of it; the thumbnail counts from the border around that, which is there but cannot be seen
            f.v.insert(f.v.begin(), { h, w, nullptr, o }); if (!IsZoomed(h)) InflateRect(&w, -12, -12);   // round corners
            return (GetWindowLongW(h, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP)) || !UnionRect(&x, &w, &f.r) || !EqualRect(&x, &w);   // hides everything further back: done
        }, (LPARAM)&f);
        size_t same = 0; while (same < f.v.size() && same < m_src.size() && f.v[same].h == m_src[same].h) same++;
        for (size_t i = 0; i < f.v.size(); i++) {   // the last one registered lies on top, so what changed comes over the old ones before those go: no flicker
            Src& s = f.v[i]; if (i < same) { s.t = m_src[i].t; if (EqualRect(&s.at, &m_src[i].at) && s.from.x == m_src[i].from.x && s.from.y == m_src[i].from.y && EqualRect(&f.r, &m_seen)) continue; }
            else if (FAILED(DwmRegisterThumbnail(m_help, s.h, &s.t))) { s.t = nullptr; continue; }
            if (s.t) Aim(s, f.r, my, 255);
        }
        for (size_t i = same; i < m_src.size(); i++) if (m_src[i].t) DwmUnregisterThumbnail(m_src[i].t);
        m_src.swap(f.v); m_seen = f.r;
    }

    static std::vector<Glass*>& All() { static std::vector<Glass*> v; return v; }   // those that look

   private:
    struct Src { HWND h; RECT at; HTHUMBNAIL t; POINT from; };   // from: where on the screen its thumbnail begins
    static constexpr int kFrames = 2; static constexpr UINT kOpened = WM_APP + 1; static constexpr auto kFormat = winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized;
    static void Aim(Src& s, RECT need, RECT my, BYTE op) {
        RECT x; DWM_THUMBNAIL_PROPERTIES p = {}; p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY; p.fVisible = IntersectRect(&x, &s.at, &need); p.opacity = op;
        p.rcSource = x; OffsetRect(&p.rcSource, -s.from.x, -s.from.y); p.rcDestination = x; OffsetRect(&p.rcDestination, -my.left, -my.top); DwmUpdateThumbnailProperties(s.t, &p);
    }

    static void Hook(bool on) {
        static HWINEVENTHOOK h[4]; static const DWORD ev[4][2] = { { EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND }, { EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE }, { EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE }, { EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED } };
        for (int i = 0; i < 4; i++) if (on) { if (!h[i]) h[i] = SetWinEventHook(ev[i][0], ev[i][1], nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); } else if (h[i]) { UnhookWinEvent(h[i]); h[i] = nullptr; }
    }
    static void CALLBACK Event(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) {
        if (obj != OBJID_WINDOW || child || !h || (GetWindowLongW(h, GWL_STYLE) & WS_CHILD)) return;   // also the pointer reports its place this way
        for (Glass* g : All()) { if (gfx::Ms() - g->m_checked >= 6) g->Check(); else SetTimer(g->m_help, 1, 10, nullptr); if (ev != EVENT_OBJECT_LOCATIONCHANGE) SetTimer(g->m_help, 2, 160, nullptr); }   // and once more when Windows has finished its animation
    }
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        Glass* g = (Glass*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (g && m == kOpened) { g->Opened(); return 0; }
        if (g && m == WM_TIMER) { if (w != 3) KillTimer(h, w); if (w == 4) g->Measure(); else if (w == 5) PostMessageW(g->m_win, WM_BEHIND, 0, 0); else g->Check(); return 0; }
        if (g && m == WM_DISPLAYCHANGE) SetWindowPos(h, nullptr, Outside().x, Outside().y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return DefWindowProcW(h, m, w, l);
    }
    static POINT Outside() { return { GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 300, GetSystemMetrics(SM_YVIRTUALSCREEN) }; }

    bool Start() {
        if (!gfx::G().Init() || !Pipe().Init() || !Pipe().dev) return false;
        static bool reg = [] { WNDCLASSW c = {}; c.lpfnWndProc = Proc; c.hInstance = GetModuleHandleW(nullptr); c.lpszClassName = L"whlite_behind"; return RegisterClassW(&c) != 0; }(); (void)reg;
        if (!m_help) { m_help = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"whlite_behind", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr); if (!m_help) return false; SetWindowLongPtrW(m_help, GWLP_USERDATA, (LONG_PTR)this); }
        RECT r; if (!GetWindowRect(m_win, &r) || !Place(r)) return false;
        static bool mta = [] { CO_MTA_USAGE_COOKIE c; return SUCCEEDED(CoIncrementMTAUsage(&c)); }(); (void)mta;
        m_on = true; All().push_back(this); Hook(true); SetTimer(m_help, 3, 1000, nullptr); Check();
        m_opening = CreateThread(nullptr, 0, [](void* p) -> DWORD { ((Glass*)p)->Capture(); PostMessageW(((Glass*)p)->m_help, kOpened, 0, 0); return 0; }, this, 0, nullptr);   // takes 30 to 60 ms: our window must not stand still for it
        return true;
    }
    bool Place(RECT r) {   // the helper is as big as our window
        m_w = r.right - r.left; m_h = r.bottom - r.top; if (m_w < 8 || m_h < 8) return false;
        POINT o = Outside(); SetWindowPos(m_help, nullptr, o.x, o.y, m_w, m_h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW); SetRectEmpty(&m_seen); return true;
    }
    void Capture() {   // in the other thread
        try {
            auto in = winrt::get_activation_factory<Item, IGraphicsCaptureItemInterop>(); winrt::check_hresult(in->CreateForWindow(m_help, winrt::guid_of<Item>(), winrt::put_abi(m_item)));
            m_pool = Pool::CreateFreeThreaded(Pipe().dev, kFormat, kFrames, { m_w, m_h }); *m_told = false;
            m_pool.FrameArrived([told = m_told, w = m_win](auto&&, auto&&) { if (!told->exchange(true)) PostMessageW(w, WM_BEHIND, 0, 0); });
            m_ses = m_pool.CreateCaptureSession(m_item); try { m_ses.IsCursorCaptureEnabled(false); m_ses.IsBorderRequired(false); } catch (...) {}
            m_ses.StartCapture();
        } catch (...) { Close(); }
    }
    void Opened() {
        if (!m_opening) return;
        WaitForSingleObject(m_opening, INFINITE); CloseHandle(m_opening); m_opening = nullptr; m_open = m_ses != nullptr; if (!m_on) return;
        if (m_open) PostMessageW(m_win, WM_BEHIND, 0, 0); else { Off(); m_retry = GetTickCount64() + 5000; }
    }
    void Close() { try { if (m_ses) m_ses.Close(); if (m_pool) m_pool.Close(); } catch (...) {} m_ses = nullptr; m_pool = nullptr; m_item = nullptr; m_open = false; }
    bool Early() {   // on the processor a new picture costs 2 to 10 ms: at most thirty a second, the first one at once and the last one always
        const ULONGLONG t = gfx::Ms() - m_tookAt; if (!gfx::G().soft || t >= 30) return false;
        SetTimer(m_help, 5, (UINT)(31 - t), nullptr); return true;
    }
    void Nudge() { if (m_src.empty() || !m_src.back().t) return; RECT my; GetWindowRect(m_win, &my); m_odd = !m_odd; Aim(m_src.back(), m_seen, my, m_odd ? 254 : 255); }

    bool Room(int w, int h) {   // our own copy, with its smaller versions for the softness
        if (m_tex && m_tw == w && m_th == h) return true;
        Drop(); m_tw = w; m_th = h; D3D11_TEXTURE2D_DESC d = {}; d.Width = w; d.Height = h; d.MipLevels = kMips; d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        auto* g = gfx::G().d3d; if (FAILED(g->CreateTexture2D(&d, nullptr, &m_tex)) || FAILED(g->CreateShaderResourceView(m_tex, nullptr, &m_view))) { Drop(); return false; }
        d.Width = std::max(1, w >> (kMips - 1)); d.Height = std::max(1, h >> (kMips - 1)); d.MipLevels = 1; d.BindFlags = 0; d.MiscFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; g->CreateTexture2D(&d, nullptr, &m_small); return true;
    }
    ID3D11ShaderResourceView* Softened(GlassPipe::Const& c) {
        UINT w = (m_tw + 3) / 4, h = (m_th + 3) / 4; auto* g = gfx::G().d3d;
        if (!m_soft) { D3D11_TEXTURE2D_DESC d = {}; d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; if (FAILED(g->CreateTexture2D(&d, nullptr, &m_soft)) || FAILED(g->CreateRenderTargetView(m_soft, nullptr, &m_softTo)) || FAILED(g->CreateShaderResourceView(m_soft, nullptr, &m_softView))) return nullptr; m_softAt = {}; }
        const std::array<float, 9> at = { c.blur, c.ink, c.hold, c.have, c.gleam, c.tint[0], c.tint[1], c.tint[2], c.tint[3] };
        if (m_softAt != at) {
            m_softAt = at; GlassPipe::Const q = c; q.flat = 2; q.target[0] = (float)w; q.target[1] = (float)h; ID3D11ShaderResourceView* s[2] = { m_view, nullptr }; const float zero[4] = {};
            Pipe().dc->PSSetShaderResources(1, 1, &s[1]); Pipe().dc->ClearRenderTargetView(m_softTo, zero); Pipe().Run(m_softTo, q, s, Pipe().quart, 1);
        }
        c.quarter[0] = .25f / w; c.quarter[1] = .25f / h; return m_softView;
    }
    // The processor needs 5 to 10 ms for a big slab. While the same one is drawn again (scrolling through the pages, the music moving on) it comes from a copy.
    template <class Fn> void Kept(ID3D11Texture2D* to, const D3D11_TEXTURE2D_DESC& d, const GlassPipe::Const& c, Fn draw) {
        const GlassPipe::Const key = c; const bool shape = !memcmp(&key, &m_keptC, sizeof(key)), same = shape && m_count == m_keptAt; const float m = c.spread * 1.2f + 3; auto* dc = Pipe().dc;
        D3D11_BOX b = { (UINT)std::max(0.f, c.box[0] - m), (UINT)std::max(0.f, c.box[1] - m), 0, (UINT)std::clamp(c.box[2] + m, 1.f, (float)d.Width), (UINT)std::clamp(c.box[3] + m, 1.f, (float)d.Height), 1 };
        if (same && m_keptOk) { dc->CopySubresourceRegion(to, 0, b.left, b.top, 0, m_kept, 0, nullptr); return; }
        draw(); m_keptC = key; m_keptAt = m_count; m_keptOk = false; if (!shape) return;   // it is moving or growing: not worth a copy
        D3D11_TEXTURE2D_DESC k = {}; if (m_kept) m_kept->GetDesc(&k);
        if (k.Width != b.right - b.left || k.Height != b.bottom - b.top) {
            gfx::Release(m_kept); k = {}; k.Width = b.right - b.left; k.Height = b.bottom - b.top; k.MipLevels = k.ArraySize = 1; k.Format = d.Format; k.SampleDesc.Count = 1; k.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(gfx::G().d3d->CreateTexture2D(&k, nullptr, &m_kept))) return;
        }
        dc->CopySubresourceRegion(m_kept, 0, 0, 0, 0, to, 0, &b); m_keptOk = true;
    }
    void Drop() { gfx::Release(m_kept); m_keptOk = false; gfx::Release(m_softView); gfx::Release(m_softTo); gfx::Release(m_soft); gfx::Release(m_view); gfx::Release(m_tex); gfx::Release(m_small); }
    void Fresh() { Pipe().dc->GenerateMips(m_view); m_softAt = {}; m_count++; m_drawn.clear(); if (gfx::Ms() - m_measured >= 100) Measure(); else if (m_help) SetTimer(m_help, 4, 110, nullptr); if (!m_live) { m_live = true; m_liveAt = gfx::Ms(); } }
    void Measure() {   // how bright it is there, on a sixteenth of the size: it decides between white and dark text
        if (!m_small) return;
        m_measured = gfx::Ms(); auto* dc = Pipe().dc; dc->CopySubresourceRegion(m_small, 0, 0, 0, 0, m_tex, kMips - 1, nullptr); D3D11_MAPPED_SUBRESOURCE m; if (FAILED(dc->Map(m_small, 0, D3D11_MAP_READ, 0, &m))) return;
        D3D11_TEXTURE2D_DESC d; m_small->GetDesc(&d); m_lw = d.Width; m_lum.resize(d.Width * d.Height); m_px.resize(m_lum.size() * 4);
        for (UINT y = 0; y < d.Height; y++) for (UINT x = 0; x < d.Width; x++) { const BYTE* p = (const BYTE*)m.pData + y * m.RowPitch + x * 4; memcpy(&m_px[(y * d.Width + x) * 4], p, 4); m_lum[y * d.Width + x] = { (.11f * p[0] + .59f * p[1] + .30f * p[2]) / 255.f, p[3] / 255.f }; }
        dc->Unmap(m_small, 0); for (size_t i = 0; i < m_n; i++) if (Goal(m_inks[i]) != m_inks[i].to) { PostMessageW(m_win, WM_BEHIND, 0, 0); break; }
    }
    float Have() const { return std::min(1.f, (gfx::Ms() - m_liveAt) / 140.f); }   // the first picture comes a moment after the window: it fades in
    struct InkAt { RECT r; float v, to; bool set; };
    float Goal(const InkAt& q) const {
        const int k = 1 << (kMips - 1), h = m_lw ? (int)m_lum.size() / m_lw : 0; double sum = 0, n = 0;
        RECT r = q.r; OffsetRect(&r, -m_org.x, -m_org.y); for (int y = std::max(0, (int)r.top / k); y < h && y * k < r.bottom; y++) for (int x = std::max(0, (int)r.left / k); x < m_lw && x * k < r.right; x++) { sum += m_lum[y * m_lw + x].l; n += m_lum[y * m_lw + x].a; }
        return n < .5 ? q.to : sum / n > .62 ? 1.f : sum / n < .54 ? 0.f : q.to;
    }
    float InkOn(RECT r) {   // every slab has its own, in the order they are drawn
        if (m_n == m_inks.size()) m_inks.push_back({ r, 0, 0, false });
        InkAt& q = m_inks[m_n++]; q.r = r; q.to = Goal(q); if (!q.set) { q.v = q.to; q.set = m_live; } else q.v += std::clamp(q.to - q.v, -m_step, m_step);
        return q.v;
    }

    static constexpr int kMips = 5;
    HWND m_win = nullptr, m_help = nullptr; RECT m_need = {}, m_seen = {}; std::vector<Src> m_src; Item m_item{ nullptr }; Pool m_pool{ nullptr }; Session m_ses{ nullptr }; HANDLE m_opening = nullptr; bool m_on = false, m_open = false; std::shared_ptr<std::atomic<bool>> m_told = std::make_shared<std::atomic<bool>>(false);
    ID3D11Texture2D *m_tex = nullptr, *m_small = nullptr, *m_soft = nullptr, *m_kept = nullptr; GlassPipe::Const m_keptC = {}; unsigned m_count = 0, m_keptAt = 0; bool m_keptOk = false; ID3D11RenderTargetView* m_softTo = nullptr; ID3D11ShaderResourceView* m_softView = nullptr; std::array<float, 9> m_softAt = {}; ID3D11ShaderResourceView* m_view = nullptr; int m_w = 0, m_h = 0, m_tw = 0, m_th = 0; POINT m_org = {}; bool m_live = false, m_odd = false; struct Lum { float l, a; }; std::vector<Lum> m_lum; std::vector<BYTE> m_px, m_drawn; int m_lw = 0; std::vector<InkAt> m_inks; size_t m_n = 0; float m_step = 0; ULONGLONG m_checked = 0, m_measured = 0, m_inkAt = 0, m_retry = 0, m_liveAt = 0, m_tookAt = 0;
};

inline void GlassChanged() { for (Glass* g : Glass::All()) g->Check(); }   // one of our own windows moved behind another one: Windows tells us only about the others

}  // namespace wh
