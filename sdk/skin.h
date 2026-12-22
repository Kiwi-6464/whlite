// The glass everything is made of: the Dock, the Dynamic Island, menus, quick settings and the Dock's fold-outs.
// There is one look: clear glass.
#pragma once
#include "gfx.h"
#include "blur.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace wh {

enum Part { PART_PANEL, PART_DOCK, PART_ISLAND };
inline bool g_glassLight = false;   // clear glass over something bright: dark text (panels only)
inline bool SkinLight() { return g_glassLight; }

// Just before a panel opens: takes the picture behind it. Clear glass has hardly any colour of its own, so its text follows what is there.
inline void SkinLook(Behind& b, int x, int y, int w, int h) { b.Grab({ x, y, x + w, y + h }); g_glassLight = b.Lum() > 0.58f; }

// Text, signs and soft fills on a panel. On blue or red stay with plain white.
inline D2D1_COLOR_F SkinInk(float a) {
    if (a > 0.3f) a = std::min(a * 1.3f, std::max(a, 0.96f));   // clear glass: grey text needs more body
    return SkinLight() ? D2D1::ColorF(0.05f, 0.05f, 0.07f, a) : D2D1::ColorF(1, 1, 1, a);
}

// Shadow, blurred background (g_back), tint, gloss and rim. e fades everything in. mix: a colour that shines through (the cover of the music).
inline void SkinBody(ID2D1DeviceContext* rt, D2D1_RECT_F r, float rad, float dpi, float e, Part part = PART_PANEL, const D2D1_COLOR_F* mix = nullptr) {
    bool light = part == PART_PANEL && SkinLight();
    ID2D1Bitmap* behind = g_back && BlurOn() ? g_back->Bitmap(rt) : nullptr; float lum = behind ? g_back->Lum() : 0.5f;
    // How much colour the glass has: hardly any. The Island carries small white text over anything, so it takes what the background needs.
    float a0 = !behind ? 0.66f : part == PART_DOCK ? 0.24f : part == PART_ISLAND ? std::clamp(lum > 0.26f ? (lum - 0.26f) / (lum - 0.08f) : 0.f, 0.42f, 0.84f) : 0.26f;
    float a1 = a0 + 0.08f, t = light ? 0.95f : 0.10f, u = light ? 0.95f : 0.06f;
    D2D1_COLOR_F top = D2D1::ColorF(t, t, t + 0.02f, a0 * e), bottom = D2D1::ColorF(u, u + 0.005f, u + 0.02f, a1 * e);
    if (mix) for (D2D1_COLOR_F* c : { &top, &bottom }) { const float k = 0.30f; c->r += (mix->r - c->r) * k; c->g += (mix->g - c->g) * k; c->b += (mix->b - c->b) * k; }

    ID2D1SolidColorBrush* br = nullptr; if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.016f * e), &br))) return;
    D2D1_ROUNDED_RECT body = { r, rad, rad };
    if (part != PART_ISLAND) for (int i = 9; i >= 1; i--) {
        float g = i * (part == PART_DOCK ? 1.5f : 2.0f) * dpi, d = (part == PART_DOCK ? 3.f : 6.f) * dpi;
        rt->FillRoundedRectangle({ D2D1::RectF(r.left - g, r.top - g + d, r.right + g, r.bottom + g + d), rad + g, rad + g }, br);
    }
    // stops along a line; the ends are fractions of the body
    auto grad = [&](std::initializer_list<D2D1_GRADIENT_STOP> st, D2D1_POINT_2F p, D2D1_POINT_2F q, auto draw) {
        ID2D1GradientStopCollection* gs = nullptr; ID2D1LinearGradientBrush* gb = nullptr; float w = r.right - r.left, h = r.bottom - r.top;
        rt->CreateGradientStopCollection(st.begin(), (UINT32)st.size(), &gs);
        if (gs) rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ r.left + p.x * w, r.top + p.y * h }, { r.left + q.x * w, r.top + q.y * h }), gs, &gb);
        if (gb) { draw(gb); gb->Release(); }
        if (gs) gs->Release();
    };
    auto W = [&](float a) { return D2D1::ColorF(1, 1, 1, a * e); };
    ID2D1BitmapBrush* bb = nullptr; const float k = (float)kBehindScale;
    if (behind) rt->CreateBitmapBrush(behind, D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR),
                                      D2D1::BrushProperties(e, D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(g_backX, g_backY)), &bb);
    rt->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);   // replaces the shadow under the body: it would make the glass dirty
    if (bb) { rt->FillRoundedRectangle(body, bb); bb->Release(); rt->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER); }
    grad({ { 0.f, top }, { 1.f, bottom } }, { 0, 0 }, { 0, 1 }, [&](ID2D1Brush* b) { rt->FillRoundedRectangle(body, b); });
    rt->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    if (part != PART_ISLAND) {   // gloss: light falls in at the top, a little comes back at the bottom
        float s = 0.07f;
        grad({ { 0.f, W(s) }, { 0.12f, W(s * 0.45f) }, { 0.45f, W(0.f) }, { 0.86f, W(0.f) }, { 1.f, W(s * 0.35f) } }, { 0, 0 }, { 0, 1 }, [&](ID2D1Brush* b) { rt->FillRoundedRectangle(body, b); });
    }
    if (part == PART_ISLAND) {   // one even hairline, stronger towards the bottom
        grad({ { 0.f, W(0.02f) }, { 1.f, W(0.20f) } }, { 0, 0 }, { 0, 1 },
             [&](ID2D1Brush* b) { rt->DrawRoundedRectangle({ D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), rad, rad }, b, 1.f); });
        br->Release(); return;
    }
    if (light) { br->SetColor(D2D1::ColorF(0, 0, 0, 0.10f * e)); rt->DrawRoundedRectangle({ D2D1::RectF(r.left - 0.5f, r.top - 0.5f, r.right + 0.5f, r.bottom + 0.5f), rad, rad }, br, 1.f); }   // keeps the edge on a white window
    float rim = 0.34f, q = std::max(1.f, dpi) * 0.5f;   // the cut edge catches the light in two opposite corners
    grad({ { 0.f, W(rim) }, { 0.35f, W(rim * 0.55f) }, { 0.65f, W(rim * 0.45f) }, { 1.f, W(rim * 0.80f) } }, { 0, 0 }, { 1, 1 },
         [&](ID2D1Brush* b) { rt->DrawRoundedRectangle({ D2D1::RectF(r.left + q, r.top + q, r.right - q, r.bottom - q), rad - q, rad - q }, b, 2 * q); });
    br->Release();
}

}  // namespace wh
