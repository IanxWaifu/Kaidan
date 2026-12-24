#pragma once
// ── The edge of a card ───────────────────────────────────────────────────────
// A card is a sheet of stock with a front and a back, not a picture lying on the table.
// This draws the sliver of it that shows past its face: the sides of the card seen when
// its far face is `o` pixels away on the screen from the near one. Drawn before the face.
#include <cmath>
#include <algorithm>
#include "imgui.h"

namespace kaidan::ui {

// The stock a real card is cut from: next to black. The sides of card backs and of the piles
// are that (settings::CardEdges), or else the colour of the band, as a face's are of its border.
inline bool g_stock_edges = true;
inline ImTextureID g_back_tex[16] = {};                       // the pictures card backs are drawn with this frame: a freed one's id can come back as a face
inline int g_back_frame = -1;
inline bool IsBack(ImTextureID t) {
    if (g_back_frame != ImGui::GetFrameCount()) return false;
    for (ImTextureID b : g_back_tex) if (b == t) return true;
    return false;
}
inline ImTextureID NoteBack(ImTextureID t) {
    static int at = 0;
    if (g_back_frame != ImGui::GetFrameCount()) { g_back_frame = ImGui::GetFrameCount(); at = 0; for (ImTextureID& b : g_back_tex) b = ImTextureID{}; }
    if (t && !IsBack(t)) { g_back_tex[at] = t; at = (at + 1) % 16; }
    return t;
}

// q = the face's corners in order round it, either way; far = where the far face's lie from
// them. tint = the face's own. The sides are the colour of the card's border: they are drawn
// from its own picture, just inside its outline (uv = the picture's corners, in the order of q).
inline void CardEdge(ImDrawList* dl, ImTextureID tex, const ImVec2 uv[4], const ImVec2 q[4], const ImVec2 far_at[4], ImU32 tint = IM_COL32_WHITE) {
    const int al = (int)((tint >> IM_COL32_A_SHIFT) & 0xFF);
    const ImVec2 o((far_at[0].x + far_at[1].x + far_at[2].x + far_at[3].x) * 0.25f, (far_at[0].y + far_at[1].y + far_at[2].y + far_at[3].y) * 0.25f);
    if (!tex || al < 128 || o.x * o.x + o.y * o.y < 0.09f) return;
    float area = 0.0f, len = 1.0f;
    for (int i = 0; i < 4; ++i) { const ImVec2 &a = q[i], &b = q[(i + 1) & 3]; area += a.x * b.y - b.x * a.y; len = std::max(len, std::fabs(b.x - a.x) + std::fabs(b.y - a.y)); }
    if (std::fabs(area) < 2.0f) return;
    // The picture's outermost pixel is clear (see CardRim): past it, however small the picture is.
    const float iu = std::max(0.009f, 1.35f / (len * 0.686f)), iv = std::max(0.006f, 1.35f / len);
    const float dir = area > 0.0f ? 1.0f : -1.0f;
    const float tr = (float)((tint >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, tg = (float)((tint >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f, tb = (float)((tint >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f;
    const bool stock = g_stock_edges && IsBack(tex);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    if (!stock) dl->PushTexture(tex);
    const float ol = std::sqrt(o.x * o.x + o.y * o.y), sx = o.x / ol, sy = o.y / ol;
    for (int i = 0; i < 4; ++i) {
        const ImVec2 &a = q[i], &b = q[(i + 1) & 3];
        const float ex = b.x - a.x, ey = b.y - a.y, l = std::sqrt(ex * ex + ey * ey);
        if (l < 0.5f) continue;
        const float nx = dir * ey / l, ny = -dir * ex / l, face = nx * o.x + ny * o.y;
        if (face < 0.05f) continue;                            // this side is hidden behind the face
        // Lit where it meets the face, darker toward the far side; a side turned down is in shade.
        const float k = std::min(1.0f, 0.98f - 0.10f * ny + (nx < 0.0f ? 0.08f : 0.0f)), soft = std::min(1.0f, face / 0.9f);
        auto col = [&](float r, float g, float b_, float m) { return IM_COL32((int)(r * k * tr), (int)(g * k * tg), (int)(b_ * k * tb), (int)((float)al * m)); };
        const ImU32 near_ = stock ? col(60.0f, 56.0f, 58.0f, soft) : col(255.0f, 255.0f, 255.0f, soft), far_ = stock ? col(22.0f, 19.0f, 20.0f, soft) : col(138.0f, 138.0f, 138.0f, soft),
                    out = stock ? col(16.0f, 14.0f, 15.0f, 0.0f) : col(96.0f, 96.0f, 96.0f, 0.0f);
        dl->PrimReserve(12, 6);
        const unsigned int v = dl->_VtxCurrentIdx;
        for (int j = 0; j < 2; ++j) {
            const int c = (i + j) & 3;
            const ImVec2 &p = q[c], &f = far_at[c];
            const ImVec2 t = stock ? white : ImVec2(uv[c].x + (uv[c].x < 0.5f ? iu : -iu), uv[c].y + (uv[c].y < 0.5f ? iv : -iv));
            dl->PrimWriteVtx(ImVec2(p.x - sx * 1.6f, p.y - sy * 1.6f), t, near_);        // from under the face, whose own outline is soft
            dl->PrimWriteVtx(ImVec2(p.x + f.x, p.y + f.y), t, far_);
            dl->PrimWriteVtx(ImVec2(p.x + f.x + sx * 0.9f, p.y + f.y + sy * 0.9f), t, out);        // smooth where it ends
        }
        const unsigned int t[12] = { v, v + 1, v + 4, v, v + 4, v + 3, v + 1, v + 2, v + 5, v + 1, v + 5, v + 4 };
        for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
    }
    if (!stock) dl->PopTexture();
}
inline void CardEdge(ImDrawList* dl, ImTextureID tex, const ImVec2 uv[4], const ImVec2 q[4], ImVec2 o, ImU32 tint = IM_COL32_WHITE) {
    const ImVec2 all[4] = { o, o, o, o };
    CardEdge(dl, tex, uv, q, all, tint);
}
// The sides of a pile, from its top card (q, as above) down to the mat, `o` away. One smooth surface
// with straight, soft outlines: a slab for every few cards stepped along the slanting sides like a
// staircase. The cards are faint lines on it, and only where there is room between them.
inline void PileSides(ImDrawList* dl, ImTextureID tex, const ImVec2 uv[4], const ImVec2 q[4], ImVec2 o, float cards) {
    const float ol = std::sqrt(o.x * o.x + o.y * o.y);
    if (!tex || ol < 0.3f) return;
    float area = 0.0f, len = 1.0f;
    for (int i = 0; i < 4; ++i) { const ImVec2 &a = q[i], &b = q[(i + 1) & 3]; area += a.x * b.y - b.x * a.y; len = std::max(len, std::fabs(b.x - a.x) + std::fabs(b.y - a.y)); }
    if (std::fabs(area) < 2.0f) return;
    const float dir = area > 0.0f ? 1.0f : -1.0f, sx = o.x / ol, sy = o.y / ol;
    const float iu = std::max(0.009f, 1.35f / (len * 0.686f)), iv = std::max(0.006f, 1.35f / len);
    const bool stock = g_stock_edges, back = IsBack(tex);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    ImVec2 n[4];
    float face[4], widest = 0.0f;
    for (int i = 0; i < 4; ++i) {
        const ImVec2 &a = q[i], &b = q[(i + 1) & 3];
        const float ex = b.x - a.x, ey = b.y - a.y, l = std::max(0.01f, std::sqrt(ex * ex + ey * ey));
        n[i] = ImVec2(dir * ey / l, -dir * ex / l);
        face[i] = n[i].x * o.x + n[i].y * o.y;                 // how much of this side shows
        widest = std::max(widest, face[i]);
    }
    auto shade = [&](int i, float top, float a) {
        const float k = (top * 1.0f + (1.0f - top) * (stock ? 0.40f : 0.46f)) * (n[i].x < 0.0f ? 1.0f : 0.94f);
        return stock ? IM_COL32((int)(50.0f * k), (int)(46.0f * k), (int)(48.0f * k), (int)(255.0f * a)) : IM_COL32((int)(222.0f * k), (int)(222.0f * k), (int)(222.0f * k), (int)(255.0f * a));
    };
    if (!stock) dl->PushTexture(tex);
    for (int i = 0; i < 4; ++i) {
        if (face[i] < 0.05f) continue;
        const int c0 = i, c1 = (i + 1) & 3, before = (i + 3) & 3;
        auto uv_of = [&](int c) {
            if (stock) return white;
            ImVec2 t(uv[c].x + (uv[c].x < 0.5f ? iu : -iu), uv[c].y + (uv[c].y < 0.5f ? iv : -iv));
            if (back) { const ImVec2& d = uv[c == c0 ? c1 : c0]; t = std::fabs(d.x - uv[c].x) > 0.5f ? ImVec2(0.5f, t.y) : ImVec2(t.x, 0.5f); }   // a band is one colour, not its grain drawn out
            return t;
        };
        const ImVec2 t0 = uv_of(c0), t1 = uv_of(c1);
        const float fade = std::min(1.0f, face[i] / 0.9f);
        const ImU32 hi = shade(i, 1.0f, fade), lo = shade(i, 0.0f, fade), hi0 = shade(i, 1.0f, 0.0f), lo0 = shade(i, 0.0f, 0.0f);
        const ImVec2 a(q[c0].x - sx * 1.6f, q[c0].y - sy * 1.6f), b(q[c1].x - sx * 1.6f, q[c1].y - sy * 1.6f);      // from under the top card, whose own outline is soft
        const ImVec2 a2(q[c0].x + o.x, q[c0].y + o.y), b2(q[c1].x + o.x, q[c1].y + o.y);
        // The outline fades over a pixel: along the mat, and up the corners with no side round them.
        const bool end0 = face[before] < 0.05f, end1 = face[c1] < 0.05f;
        const float g = 1.1f, ux = -sy, uy = sx, w0 = (ux * (a.x - b.x) + uy * (a.y - b.y)) > 0.0f ? g : -g;
        auto foot = [&](const ImVec2& p, int other, bool end, float w) {
            if (end) return ImVec2(p.x + n[i].x * g + ux * w, p.y + n[i].y * g + uy * w);
            const float mx = (n[i].x + n[other].x) * 0.5f, my = (n[i].y + n[other].y) * 0.5f, k = g / std::max(0.35f, mx * mx + my * my);
            return ImVec2(p.x + mx * k, p.y + my * k);
        };
        dl->PrimReserve(24, 12);
        const unsigned int v = dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(a, t0, hi);   dl->PrimWriteVtx(b, t1, hi);   dl->PrimWriteVtx(b2, t1, lo);  dl->PrimWriteVtx(a2, t0, lo);
        dl->PrimWriteVtx(foot(b2, c1, end1, -w0), t1, lo0);   dl->PrimWriteVtx(foot(a2, before, end0, w0), t0, lo0);
        dl->PrimWriteVtx(ImVec2(a.x + ux * w0, a.y + uy * w0), t0, hi0);     dl->PrimWriteVtx(ImVec2(b.x - ux * w0, b.y - uy * w0), t1, hi0);
        dl->PrimWriteVtx(a, t0, hi);   dl->PrimWriteVtx(a2, t0, lo);  dl->PrimWriteVtx(b, t1, hi);   dl->PrimWriteVtx(b2, t1, lo);
        auto quad = [&](unsigned int p0, unsigned int p1, unsigned int p2, unsigned int p3) {
            for (unsigned int e : { p0, p1, p2, p0, p2, p3 }) dl->PrimWriteIdx((ImDrawIdx)(v + e));
        };
        quad(0, 1, 2, 3);
        quad(3, 2, 4, 5);
        if (end0) quad(6, 8, 9, 5); else quad(0, 0, 0, 0);
        if (end1) quad(10, 7, 4, 11); else quad(0, 0, 0, 0);
    }
    if (!stock) dl->PopTexture();
    const int lines = std::min((int)(cards / 2.5f), (int)(widest / 2.6f));
    for (int i = 0; i < 4 && lines > 1; ++i) {
        const float room = std::min(1.0f, (face[i] / (float)lines - 1.6f) / 1.0f);
        if (room <= 0.0f) continue;
        const ImU32 c = stock ? IM_COL32(6, 5, 6, (int)(120.0f * room)) : IM_COL32(0, 0, 0, (int)(62.0f * room));
        for (int m = 1; m < lines; ++m) {
            const float t = (float)m / (float)lines;
            const ImVec2 &a = q[i], &b = q[(i + 1) & 3];
            dl->AddLine(ImVec2(a.x + o.x * t, a.y + o.y * t), ImVec2(b.x + o.x * t, b.y + o.y * t), c, 1.0f);
        }
    }
}
// How thick a card this long (pixels) is drawn: about a pixel and a half on the field at 1080p.
inline float CardThick(float length) { return std::min(5.0f, std::max(0.8f, length * 0.0138f)); }
// A card on the table or in a hand: we look down on it from in front, so its near side shows.
inline void CardEdge(ImDrawList* dl, ImTextureID tex, const ImVec2 uv[4], const ImVec2 q[4], ImU32 tint = IM_COL32_WHITE) {
    const float a = std::fabs(q[1].x - q[0].x) + std::fabs(q[1].y - q[0].y), b = std::fabs(q[2].x - q[1].x) + std::fabs(q[2].y - q[1].y);
    CardEdge(dl, tex, uv, q, ImVec2(0.0f, CardThick(std::max(a, b))), tint);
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
    CardEdge(dl, tex, uv, q, tint);
    dl->AddImageQuad(tex, q[0], q[1], q[2], q[3], uv[0], uv[1], uv[2], uv[3], tint);
    CardRim(dl, tex, q, uv, tint);
}

}  // namespace kaidan::ui
