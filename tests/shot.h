// Draws into a PNG file, off-screen.
#pragma once
template <class Fn> static HRESULT ShotTo(const wchar_t* file, UINT w, UINT h, D2D1_COLOR_F back, Fn draw) {
    ID2D1DeviceContext* cx = nullptr; gfx::G().dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &cx); ID2D1Bitmap1 *b = nullptr, *cpu = nullptr;
    auto fm = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    cx->CreateBitmap({ w, h }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, fm, 96, 96), &b);
    cx->CreateBitmap({ w, h }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, fm, 96, 96), &cpu);
    cx->SetTarget(b); cx->BeginDraw(); cx->Clear(back); draw(cx); HRESULT hr = cx->EndDraw();
    cpu->CopyFromBitmap(nullptr, b, nullptr); D2D1_MAPPED_RECT m; cpu->Map(D2D1_MAP_OPTIONS_READ, &m);
    IWICStream* st; gfx::F().wic->CreateStream(&st); st->InitializeFromFilename(file, GENERIC_WRITE);
    IWICBitmapEncoder* e; gfx::F().wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e); e->Initialize(st, WICBitmapEncoderNoCache);
    IWICBitmapFrameEncode* fr; e->CreateNewFrame(&fr, nullptr); fr->Initialize(nullptr); fr->SetSize(w, h); GUID pf = GUID_WICPixelFormat32bppBGRA; fr->SetPixelFormat(&pf);
    fr->WritePixels(h, m.pitch, m.pitch * h, m.bits); fr->Commit(); e->Commit(); fr->Release(); e->Release(); st->Release(); cpu->Unmap(); cpu->Release(); b->Release(); cx->Release();
    return hr;
}

// A panel as it looks on screen: a bright and a dark window with text and colours behind it, blurred where the panel asked for blur (sdk/blur.h).
template <class Fn> static HRESULT ShotGlass(const wchar_t* file, UINT w, UINT h, int back, Fn draw, float ox = 0) {
    auto fm = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED); ID2D1DeviceContext* cx = nullptr; gfx::G().dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &cx);
    ID2D1Bitmap1 *own = nullptr, *scene = nullptr, *cpu = nullptr; for (auto** b : { &own, &scene }) cx->CreateBitmap({ w, h }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, fm, 96, 96), b);
    cx->CreateBitmap({ w, h }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, fm, 96, 96), &cpu);
    cx->SetTransform(D2D1::Matrix3x2F::Identity()); cx->SetTarget(scene); cx->BeginDraw(); cx->Clear(back == 1 ? D2D1::ColorF(0.10f, 0.11f, 0.13f) : D2D1::ColorF(0.98f, 0.98f, 0.99f));
    ID2D1SolidColorBrush* br; cx->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &br); auto* fo = gfx::Font(L"Segoe UI", 17.f);
    if (back == 2) { D2D1_COLOR_F c[] = { D2D1::ColorF(0x2a6df4), D2D1::ColorF(0xf4632a), D2D1::ColorF(0x18a558), D2D1::ColorF(0x7a2cc9), D2D1::ColorF(0xf2c230) }; for (int i = 0; i * 130 < (int)w; i++) { br->SetColor(c[i % 5]); cx->FillRectangle(D2D1::RectF(i * 130.f, 0, i * 130.f + 130.f, (float)h), br); } }
    br->SetColor(back == 0 ? D2D1::ColorF(0.1f, 0.1f, 0.1f) : D2D1::ColorF(0.95f, 0.95f, 0.95f)); for (UINT y = 6; y < h; y += 28) cx->DrawText(L"Tekst van het venster erachter, die niet door het glas heen leesbaar mag zijn. Nog wat tekst, en nog meer tekst tot aan de rand van het venster, en verder.", 148, fo, D2D1::RectF(4.f, (float)y, 3000.f, y + 26.f), br);
    cx->EndDraw(); fo->Release(); br->Release(); cpu->CopyFromBitmap(nullptr, scene, nullptr);
    D2D1_MAPPED_RECT m; cpu->Map(D2D1_MAP_OPTIONS_READ, &m); const int k = wh::kBehindScale, off = (int)ox, sw = (w - 2 * off) / k, sh = (h - 2 * off) / k; std::vector<DWORD> px(sw * sh);
    for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) { int c[3] = {}; for (int j = 0; j < k * k; j++) { BYTE* p = m.bits + (off + y * k + j / k) * m.pitch + (off + x * k + j % k) * 4; for (int q = 0; q < 3; q++) c[q] += p[q]; } px[y * sw + x] = c[0] / (k * k) | c[1] / (k * k) << 8 | c[2] / (k * k) << 16; }
    cpu->Unmap(); wh::Behind bh; bh.Put(px.data(), sw, sh); wh::g_back = &bh; wh::g_backX = wh::g_backY = (float)off;
    cx->SetTarget(own); cx->BeginDraw(); cx->Clear(D2D1::ColorF(0, 0, 0, 0)); draw(cx); HRESULT hr = cx->EndDraw(); wh::g_back = nullptr;
    HRESULT h2 = ShotTo(file, w, h, D2D1::ColorF(0, 0, 0), [&](ID2D1DeviceContext* rt) { rt->DrawBitmap(scene); rt->DrawBitmap(own); });
    own->Release(); scene->Release(); cpu->Release(); cx->Release(); return FAILED(hr) ? hr : h2;
}
