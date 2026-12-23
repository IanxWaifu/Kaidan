#pragma once
// ── The edge of a card ───────────────────────────────────────────────────────
// A card is a sheet of stock with a front and a back, not a picture lying on the table.
// This draws the sliver of it that shows past its face: the sides of the card seen when
// its far face is `o` pixels away on the screen from the near one. Drawn before the face.
#include <cmath>
#include <algorithm>
#include "imgui.h"

namespace kaidan::ui {

// q = the face's corners in order round it, either way. tint = the face's own.
inline void CardEdge(ImDrawList* dl, const ImVec2 q[4], ImVec2 o, ImU32 tint = IM_COL32_WHITE) {
    const int al = (int)((tint >> IM_COL32_A_SHIFT) & 0xFF);
    if (al < 128 || o.x * o.x + o.y * o.y < 0.09f) return;
    float area = 0.0f;
    for (int i = 0; i < 4; ++i) { const ImVec2 &a = q[i], &b = q[(i + 1) & 3]; area += a.x * b.y - b.x * a.y; }
    if (std::fabs(area) < 2.0f) return;
    const float dir = area > 0.0f ? 1.0f : -1.0f;
    const float tr = (float)((tint >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, tg = (float)((tint >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f, tb = (float)((tint >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float ol = std::sqrt(o.x * o.x + o.y * o.y), sx = o.x / ol, sy = o.y / ol;
    for (int i = 0; i < 4; ++i) {
        const ImVec2 &a = q[i], &b = q[(i + 1) & 3];
        const float ex = b.x - a.x, ey = b.y - a.y, l = std::sqrt(ex * ex + ey * ey);
        if (l < 0.5f) continue;
        const float nx = dir * ey / l, ny = -dir * ex / l, face = nx * o.x + ny * o.y;
        if (face < 0.05f) continue;                            // this side is hidden behind the face
        // Paper: pale where it meets the face, darker toward the far side; a side turned down is in shade.
        const float k = 0.86f - 0.14f * ny + (nx < 0.0f ? 0.10f : 0.0f), soft = std::min(1.0f, face / 0.9f);
        auto col = [&](float r, float g, float bl, float m) { return IM_COL32((int)std::min(255.0f, r * k * tr), (int)std::min(255.0f, g * k * tg), (int)std::min(255.0f, bl * k * tb), (int)((float)al * m)); };
        const ImU32 near_ = col(172.0f, 160.0f, 146.0f, soft), far_ = col(74.0f, 66.0f, 62.0f, soft), out = col(40.0f, 35.0f, 34.0f, 0.0f);
        dl->PrimReserve(12, 6);
        const unsigned int v = dl->_VtxCurrentIdx;
        for (int j = 0; j < 2; ++j) {
            const ImVec2& p = j ? b : a;
            dl->PrimWriteVtx(ImVec2(p.x - sx * 1.6f, p.y - sy * 1.6f), uv, near_);        // from under the face, whose own outline is soft
            dl->PrimWriteVtx(ImVec2(p.x + o.x, p.y + o.y), uv, far_);
            dl->PrimWriteVtx(ImVec2(p.x + o.x + sx * 0.9f, p.y + o.y + sy * 0.9f), uv, out);        // smooth where it ends
        }
        const unsigned int t[12] = { v, v + 1, v + 4, v, v + 4, v + 3, v + 1, v + 2, v + 5, v + 1, v + 5, v + 4 };
        for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
    }
}
// How thick a card this long (pixels) is drawn: about a pixel and a half on the field at 1080p.
inline float CardThick(float length) { return std::min(5.0f, std::max(0.8f, length * 0.0138f)); }
// A card on the table or in a hand: we look down on it from in front, so its near side shows.
inline void CardEdge(ImDrawList* dl, const ImVec2 q[4], ImU32 tint = IM_COL32_WHITE) {
    const float a = std::fabs(q[1].x - q[0].x) + std::fabs(q[1].y - q[0].y), b = std::fabs(q[2].x - q[1].x) + std::fabs(q[2].y - q[1].y);
    CardEdge(dl, q, ImVec2(0.0f, CardThick(std::max(a, b))), tint);
}

// The outermost pixel of a card's picture is clear (textures.cpp, FadeEdgeAlpha), so against its
// edge or a pile's side a turned card would have a dotted gap round it. A pixel of its own border,
// taken from a little further in, closes that and fades out. uv = the picture's corners, in the order of q.
inline void CardRim(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], const ImVec2 uv[4], ImU32 tint = IM_COL32_WHITE) {
    bool square = true;                                        // straight up and down, it is sharp as it is
    float area = 0.0f;
    ImVec2 n[4];
    for (int i = 0; i < 4; ++i) { const ImVec2 &a = q[i], &b = q[(i + 1) & 3]; area += a.x * b.y - b.x * a.y; if (std::fabs(b.x - a.x) > 0.05f && std::fabs(b.y - a.y) > 0.05f) square = false; }
    if (square || std::fabs(area) < 2.0f) return;
    const float dir = area > 0.0f ? 1.0f : -1.0f;
    for (int i = 0; i < 4; ++i) { const ImVec2 &a = q[i], &b = q[(i + 1) & 3]; const float ex = b.x - a.x, ey = b.y - a.y, l = std::max(0.01f, std::sqrt(ex * ex + ey * ey)); n[i] = ImVec2(dir * ey / l, -dir * ex / l); }
    const ImU32 clear = tint & ~IM_COL32_A_MASK;
    dl->PushTexture(tex);
    dl->PrimReserve(24, 8);
    const unsigned int v = dl->_VtxCurrentIdx;
    for (int i = 0; i < 4; ++i) {
        float mx = (n[(i + 3) & 3].x + n[i].x) * 0.5f, my = (n[(i + 3) & 3].y + n[i].y) * 0.5f;
        const float k = std::min(3.0f, 1.0f / std::max(0.05f, mx * mx + my * my)) * 1.1f;
        const ImVec2 t(uv[i].x + (0.5f - uv[i].x) * 0.026f, uv[i].y + (0.5f - uv[i].y) * 0.018f);
        dl->PrimWriteVtx(ImVec2(q[i].x - mx * k * 0.8f, q[i].y - my * k * 0.8f), t, tint);
        dl->PrimWriteVtx(ImVec2(q[i].x + mx * k * 0.4f, q[i].y + my * k * 0.4f), t, clear);
    }
    for (int i = 0; i < 4; ++i) {
        const unsigned int a = v + (unsigned)i * 2, b = v + (unsigned)((i + 1) & 3) * 2;
        const unsigned int t[6] = { a, b, b + 1, a, b + 1, a + 1 };
        for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
    }
    dl->PopTexture();
}
// A card's face with its edge under it and a smooth outline.
inline void CardFace(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], const ImVec2 uv[4], ImU32 tint = IM_COL32_WHITE) {
    CardEdge(dl, q, tint);
    dl->AddImageQuad(tex, q[0], q[1], q[2], q[3], uv[0], uv[1], uv[2], uv[3], tint);
    CardRim(dl, tex, q, uv, tint);
}

}  // namespace kaidan::ui
