// What everything of whlite is made of: the Dock, the Dynamic Island, menus, quick settings and the Dock's fold-outs. There is one look: calm glass, that shows the colours behind it but no letters.
#pragma once
#include "glass.h"

namespace wh {

enum Part { PART_PANEL, PART_DOCK, PART_ISLAND };   // a sheet with text; the Dock; the Island
inline Glass* g_back = nullptr;   // the glass of the window being drawn
inline float g_ink = 0;           // the slab drawn last wants white (0) or dark (1) text: the glass has no colour of its own, so the text follows what lies behind it
inline bool SkinLight() { return g_ink > 0.5f; }

// Text, signs and soft fills on the glass. On blue or red stay with plain white.
inline D2D1_COLOR_F SkinInk(float a) {
    if (a > 0.3f) a = std::min(a * 1.3f, std::max(a, 0.96f));   // clear glass: grey text needs more body
    return D2D1::ColorF(1 - 0.95f * g_ink, 1 - 0.95f * g_ink, 1 - 0.93f * g_ink, a);
}

inline D2D1_COLOR_F SkinInkOut(float a) { return D2D1::ColorF(0.09f + 0.91f * g_ink, 0.09f + 0.91f * g_ink, 0.11f + 0.89f * g_ink, a); }   // a sign on something that is filled with SkinInk

// A slab of glass with its shadow; e fades it in. It has no colour but that of what lies behind it. open: how far the Island is folded out (then it holds as much text as a sheet).
// Call it before a layer is pushed: it draws straight into the picture.
inline void SkinBody(ID2D1DeviceContext* rt, D2D1_RECT_F r, float rad, float dpi, float e, Part part = PART_PANEL, float open = 0) {
    GlassLook k; k.gleam = 0.30f;
    if (part == PART_PANEL) { k.blur = 22; k.edge = 8; k.bend = 6; k.shade = 0.30f; k.hold = 0.46f; k.tint = { 0.02f, 0.02f, 0.03f, 0.28f }; }   // lines of text lie on it
    if (part == PART_DOCK) { k.blur = 20; k.edge = 8; k.bend = 6; k.shade = 0.22f; k.spread = 14; }   // its window is cut off close around it, so clicks beside it go to what lies there
    if (part == PART_ISLAND) { k.blur = 20; k.edge = 7; k.bend = 6; k.shade = 0.18f + 0.08f * open; k.spread = 7 + 13 * open; k.hold = 0.48f; k.gleam = 0; k.tint = { 0.02f, 0.02f, 0.03f, 0.34f }; }
    // the Island has no line around it: only its shadow and a darker tone set it apart
    if (!BlurOn()) { k.tint = { 0.11f, 0.11f, 0.13f, 1.f }; k.plain = 0.94f; }   // transparency is switched off in Windows
    g_ink = Glass::Slab(BlurOn() ? g_back : nullptr, rt, r, rad, dpi, e, k);
}

}  // namespace wh
