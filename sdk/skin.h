// What everything of whlite is made of: the Dock, the Dynamic Island, menus, quick settings and the Dock's fold-outs. There is one look: clear glass.
#pragma once
#include "glass.h"

namespace wh {

enum Part { PART_PANEL, PART_PIECE, PART_DOCK, PART_ISLAND };   // a sheet with text; a loose button or bar; the Dock; the Island
inline Glass* g_back = nullptr;   // the glass of the window being drawn
inline float g_ink = 0;           // the slab drawn last wants white (0) or dark (1) text: the glass has no colour of its own, so the text follows what lies behind it
inline bool SkinLight() { return g_ink > 0.5f; }

// Text, signs and soft fills on the glass. On blue or red stay with plain white.
inline D2D1_COLOR_F SkinInk(float a) {
    if (a > 0.3f) a = std::min(a * 1.3f, std::max(a, 0.96f));   // clear glass: grey text needs more body
    return D2D1::ColorF(1 - 0.95f * g_ink, 1 - 0.95f * g_ink, 1 - 0.93f * g_ink, a);
}

inline D2D1_COLOR_F SkinInkOut(float a) { return D2D1::ColorF(0.09f + 0.91f * g_ink, 0.09f + 0.91f * g_ink, 0.11f + 0.89f * g_ink, a); }   // a sign on something that is filled with SkinInk

// A slab of glass with its shadow; e fades it in. mix: a colour that shines through (the cover of the music). open: how far the Island is folded out (then it holds as much text as a sheet).
// Call it before a layer is pushed: it draws straight into the picture.
inline void SkinBody(ID2D1DeviceContext* rt, D2D1_RECT_F r, float rad, float dpi, float e, Part part = PART_PANEL, const D2D1_COLOR_F* mix = nullptr, float open = 0) {
    GlassLook k; float small = std::min(r.right - r.left, r.bottom - r.top) / dpi;
    if (part == PART_PANEL) { k.blur = 14; k.edge = 14; k.bend = 18; k.shade = 0.30f; k.hold = 0.46f; }   // lines of text lie on it: what is behind it is softer
    if (part == PART_PIECE) { k.blur = 3; k.edge = std::min(15.f, small * 0.42f); k.bend = 22; k.shade = 0.24f; }
    if (part == PART_DOCK) { k.blur = 3; k.edge = 15; k.bend = 22; k.shade = 0.28f; k.spread = 14; }   // its window is cut off close around it, so clicks beside it go to what lies there
    if (part == PART_ISLAND) { k.blur = 6 + 8 * open; k.edge = 11 + 3 * open; k.bend = 14 + 4 * open; k.shade = 0.22f + 0.08f * open; k.spread = 7 + 13 * open; k.hold = 0.48f; }
    if (mix) k.tint = { mix->r, mix->g, mix->b, 0.16f };
    if (!BlurOn()) { k.tint = { 0.11f, 0.11f, 0.13f, 1.f }; k.plain = 0.94f; }   // transparency is switched off in Windows
    g_ink = Glass::Slab(BlurOn() ? g_back : nullptr, rt, r, rad, dpi, e, k);
}

}  // namespace wh
