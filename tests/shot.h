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

// As it looks on screen: over a white window, a dark one or bright colours, with text. picture: over a picture of that size instead (premultiplied BGRA).
template <class Fn> static HRESULT ShotGlass(const wchar_t* file, UINT w, UINT h, int back, Fn draw, const std::vector<BYTE>* picture = nullptr) {
    auto fm = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED); ID2D1DeviceContext* cx = nullptr; gfx::G().dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &cx);
    ID2D1Bitmap1 *own = nullptr, *scene = nullptr, *cpu = nullptr; for (auto** b : { &own, &scene }) cx->CreateBitmap({ w, h }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, fm, 96, 96), b);
    cx->CreateBitmap({ w, h }, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, fm, 96, 96), &cpu);
    if (picture) scene->CopyFromMemory(nullptr, picture->data(), w * 4); else {
        cx->SetTarget(scene); cx->BeginDraw(); cx->Clear(back == 1 ? D2D1::ColorF(0.10f, 0.11f, 0.13f) : D2D1::ColorF(0.98f, 0.98f, 0.99f));
        ID2D1SolidColorBrush* br; cx->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &br); auto* fo = gfx::Font(L"Segoe UI", 17.f);
        if (back == 2) { D2D1_COLOR_F c[] = { D2D1::ColorF(0x2a6df4), D2D1::ColorF(0xf4632a), D2D1::ColorF(0x18a558), D2D1::ColorF(0x7a2cc9), D2D1::ColorF(0xf2c230) }; for (int i = 0; i * 130 < (int)w; i++) { br->SetColor(c[i % 5]); cx->FillRectangle(D2D1::RectF(i * 130.f, 0, i * 130.f + 130.f, (float)h), br); } }
        br->SetColor(back == 0 ? D2D1::ColorF(0.1f, 0.1f, 0.1f) : D2D1::ColorF(0.95f, 0.95f, 0.95f)); for (UINT y = 6; y < h; y += 28) cx->DrawText(L"Tekst van het venster erachter: het glas toont ze zacht, en wat op het glas staat blijft goed leesbaar. Nog wat tekst, tot aan de rand van het venster en verder.", 157, fo, D2D1::RectF(4.f, (float)y, 3000.f, y + 26.f), br);
        cx->EndDraw(); fo->Release(); br->Release();
    }
    cpu->CopyFromBitmap(nullptr, scene, nullptr); D2D1_MAPPED_RECT m; cpu->Map(D2D1_MAP_OPTIONS_READ, &m); std::vector<BYTE> px(w * h * 4); for (UINT y = 0; y < h; y++) memcpy(&px[y * w * 4], m.bits + y * m.pitch, w * 4); cpu->Unmap();
    wh::Glass g; g.Put(px.data(), w, h); g.Take(); wh::g_back = &g; cx->SetTarget(own); cx->BeginDraw(); cx->Clear(D2D1::ColorF(0, 0, 0, 0)); draw(cx); HRESULT hr = cx->EndDraw(); wh::g_back = nullptr;
    HRESULT h2 = ShotTo(file, w, h, D2D1::ColorF(0, 0, 0), [&](ID2D1DeviceContext* rt) { rt->DrawBitmap(scene); rt->DrawBitmap(own); });
    own->Release(); scene->Release(); cpu->Release(); cx->Release(); return FAILED(hr) ? hr : h2;
}
