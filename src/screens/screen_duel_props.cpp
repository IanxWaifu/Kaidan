// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_props.cpp — the solid things on the duel screen: the chain stack's
// cards, the coin and the dice, and the counters that sit on cards.
//
// They are real shapes, turned in space and projected with a perspective divide,
// not pictures of shapes. Each is lit where it stands: smooth parts per vertex, and
// carved parts (the coin's relief, the pips) through the masks
// tools/art/bake_toss.py writes, one for each side a light can come from, so the
// carving glints as the piece turns.
// ─────────────────────────────────────────────────────────────────────────────
#include "screens/all_screens.hpp"
#include "screen_duel_internal.hpp"
#include "screen_duel_zonefx.hpp"
#include "audio/sfx.hpp"
#include "duel_engine.hpp"
#include "duel_state.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "ui/fonts.hpp"
#include "ui/theme.hpp"
#include "ui/textures.hpp"
#include "ui/settings_overlay.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace kaidan {

using theme::S;

namespace {

constexpr float kPi = 3.14159265f;
struct V3 { float x, y, z; };
inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 operator*(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Norm(V3 a) { const float l = std::sqrt(Dot(a, a)); return l > 1e-6f ? a * (1.0f / l) : a; }
struct M3 { V3 r[3]; };                                      // rows
inline V3 operator*(const M3& m, V3 v) { return { Dot(m.r[0], v), Dot(m.r[1], v), Dot(m.r[2], v) }; }
inline M3 operator*(const M3& a, const M3& b) {
    const V3 c0{ b.r[0].x, b.r[1].x, b.r[2].x }, c1{ b.r[0].y, b.r[1].y, b.r[2].y }, c2{ b.r[0].z, b.r[1].z, b.r[2].z };
    M3 o;
    for (int i = 0; i < 3; ++i) o.r[i] = { Dot(a.r[i], c0), Dot(a.r[i], c1), Dot(a.r[i], c2) };
    return o;
}
M3 Turn(V3 k, float a) {                                     // about the unit axis k
    const float c = std::cos(a), s = std::sin(a), t = 1.0f - c;
    return { { { t * k.x * k.x + c,       t * k.x * k.y - s * k.z, t * k.x * k.z + s * k.y },
               { t * k.x * k.y + s * k.z, t * k.y * k.y + c,       t * k.y * k.z - s * k.x },
               { t * k.x * k.z - s * k.y, t * k.y * k.z + s * k.x, t * k.z * k.z + c } } };
}
inline float Clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
inline float Ease(float a, float b, float x) { x = Clamp01((x - a) / (b - a)); return x * x * (3.0f - 2.0f * x); }
inline float Mix(float a, float b, float k) { return a + (b - a) * k; }
inline float Rand(uint32_t s, int i) {
    uint32_t h = s * 2654435761u + (uint32_t)i * 2246822519u;
    h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    return (float)(h & 0xFFFFu) / 65535.0f;
}
inline ImU32 Col(float r, float g, float b, float a) {
    auto c = [](float x) { return (int)(x < 0.0f ? 0.0f : (x > 255.0f ? 255.0f : x)); };
    return IM_COL32(c(r), c(g), c(b), c(a * 255.0f));
}

// Light or shade with no edge to it, round or squashed.
void Soft(ImDrawList* dl, ImVec2 c, float rx, float ry, ImU32 col) {
    const int a0 = (int)(col >> IM_COL32_A_SHIFT);
    if (a0 < 1 || rx < 1.0f || ry < 0.5f) return;
    const int N = 40, K = 8;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * 3 + N * 6 * (K - 1), 1 + N * K);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, col);
    for (int k = 0; k < K; ++k) {
        const float d = (float)(k + 1) / K, f = std::exp(-d * d * 3.0f) * (1.0f - d * d);
        const ImU32 kc = (col & ~IM_COL32_A_MASK) | ((ImU32)(int)(a0 * f) << IM_COL32_A_SHIFT);
        for (int i = 0; i < N; ++i) {
            const float an = 2.0f * kPi * (float)i / N;
            dl->PrimWriteVtx(ImVec2(c.x + std::cos(an) * rx * d, c.y + std::sin(an) * ry * d), uv, kc);
        }
    }
    for (int i = 0; i < N; ++i) {
        const int n = (i + 1) % N;
        dl->PrimWriteIdx((ImDrawIdx)v0); dl->PrimWriteIdx((ImDrawIdx)(v0 + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(v0 + 1 + n));
        for (int k = 0; k + 1 < K; ++k) {
            const unsigned int a = v0 + 1 + (unsigned)(k * N + i), b = v0 + 1 + (unsigned)(k * N + n);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + N)); dl->PrimWriteIdx((ImDrawIdx)(b + N));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + N)); dl->PrimWriteIdx((ImDrawIdx)b);
        }
    }
}

// The outline of a cloud of points, filled with a smooth edge. Laid under a mesh (which
// has none of its own), it is what keeps a turning solid's silhouette clean.
void Silhouette(ImDrawList* dl, std::vector<ImVec2>& p, ImU32 col) {
    if (p.size() < 3) return;
    std::sort(p.begin(), p.end(), [](const ImVec2& a, const ImVec2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    static std::vector<ImVec2> h;
    h.assign(p.size() * 2 + 2, ImVec2());
    size_t k = 0;
    auto cross = [](const ImVec2& o, const ImVec2& a, const ImVec2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    for (size_t i = 0; i < p.size(); ++i) { while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0.02f) --k; h[k++] = p[i]; }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) { while (k >= t && cross(h[k - 2], h[k - 1], p[i]) <= 0.02f) --k; h[k++] = p[i]; }
    if (k > 3) dl->AddConvexPolyFilled(h.data(), (int)k - 1, col);
}

// The same outline again over the finished mesh: a pixel past its border that fades out, in
// the colour the mesh has there. Without it the border goes down the screen in steps.
struct RimPt { ImVec2 p; ImU32 c; };
void SoftRim(ImDrawList* dl, std::vector<RimPt>& p) {
    if (p.size() < 3) return;
    std::sort(p.begin(), p.end(), [](const RimPt& a, const RimPt& b) { return a.p.x < b.p.x || (a.p.x == b.p.x && a.p.y < b.p.y); });
    static std::vector<RimPt> h;
    h.assign(p.size() * 2 + 2, RimPt());
    size_t k = 0;
    auto cross = [](const ImVec2& o, const ImVec2& a, const ImVec2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    for (size_t i = 0; i < p.size(); ++i) { while (k >= 2 && cross(h[k - 2].p, h[k - 1].p, p[i].p) <= 0.02f) --k; h[k++] = p[i]; }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) { while (k >= t && cross(h[k - 2].p, h[k - 1].p, p[i].p) <= 0.02f) --k; h[k++] = p[i]; }
    if (k < 4) return;
    const int n = (int)k - 1;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    auto out = [](const ImVec2& a, const ImVec2& b) {          // the way out of the side from a to b
        const float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
        return l > 1e-4f ? ImVec2(dy / l, -dx / l) : ImVec2(0, 0);
    };
    dl->PrimReserve(n * 6, n * 2);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const ImVec2 e = out(h[(i + n - 1) % n].p, h[i].p), f = out(h[i].p, h[(i + 1) % n].p);
        ImVec2 m((e.x + f.x) * 0.5f, (e.y + f.y) * 0.5f);
        const float g = 1.2f / std::max(0.35f, m.x * m.x + m.y * m.y);
        dl->PrimWriteVtx(h[i].p, uv, h[i].c);
        dl->PrimWriteVtx(ImVec2(h[i].p.x + m.x * g, h[i].p.y + m.y * g), uv, h[i].c & ~IM_COL32_A_MASK);
    }
    for (int i = 0; i < n; ++i) {
        const unsigned int a = v0 + (unsigned)i * 2, b = v0 + (unsigned)((i + 1) % n) * 2;
        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)(a + 1));
    }
}

// Outlined words centred on c. ImGui snaps text to whole pixels and re-bakes it at every
// size, so words that grow or drift would shake: these are laid out once, on the pixel
// grid at `size`, and the letters themselves are then scaled and moved.
void Lettering(ImDrawList* dl, ImFont* f, float size, ImVec2 c, float r, float g, float b, float a, const char* s, float scale = 1.0f) {
    size = std::max(6.0f, std::floor(size + 0.5f));
    if (a <= 0.004f) return;
    const ImVec2 t = f->CalcTextSizeA(size, FLT_MAX, 0.0f, s), p(std::floor(c.x - t.x * 0.5f), std::floor(c.y - t.y * 0.5f));
    const ImVec2 m(p.x + t.x * 0.5f, p.y + t.y * 0.5f);
    const float o = std::max(1.0f, size * 0.055f);
    auto put = [&](ImU32 col, float dx, float dy) {
        const int v0 = dl->VtxBuffer.Size;
        dl->AddText(f, size, p, col, s);
        for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
            ImVec2& q = dl->VtxBuffer[i].pos;
            q = ImVec2(c.x + (q.x - m.x + dx) * scale, c.y + (q.y - m.y + dy) * scale);
        }
    };
    const ImU32 dark = Col(10, 3, 6, 0.55f * a);
    for (int i = 0; i < 8; ++i) put(dark, std::cos(i * kPi / 4) * o, std::sin(i * kPi / 4) * o + o * 0.4f);
    put(Col(r, g, b, a), 0.0f, 0.0f);
}

// ── A card standing in space ────────────────────────────────────────────────
// The menu's ace card, small enough to stack: the face is a mesh with the perspective
// worked out at every point, on a slab with a little thickness to it.
struct Card3D {
    ImVec2 c; float hw, hh; M3 r; float dist;
    ImVec2 At(float lx, float ly, float lz = 0.0f) const {
        const V3 p = r * V3{ lx, ly, lz };
        const float k = dist / (dist + p.z);
        return ImVec2(c.x + p.x * k, c.y + p.y * k);
    }
};

// A soft border of colour round the card's outline, `reach` px wide, in its own plane.
void CardHalo(ImDrawList* dl, const Card3D& k, float reach, float inset, ImVec2 off, ImU32 col) {
    const int a0 = (int)(col >> IM_COL32_A_SHIFT);
    if (a0 < 1) return;
    const int E = 8, N = 8 + 4 * E, R = 7;                   // round the four corners, out through R rings
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * (R - 1) * 6 + (N - 2) * 3, N * R);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    const float x = k.hw - inset, y = k.hh - inset;
    for (int g = 0; g < R; ++g) {
        const float d = reach * (float)g / (R - 1), f = 1.0f - (float)g / (R - 1);
        const ImU32 cc = (col & ~IM_COL32_A_MASK) | ((ImU32)(int)(a0 * f * f * (3.0f - 2.0f * f)) << IM_COL32_A_SHIFT);
        for (int q = 0; q < 4; ++q) {
            const float sx = (q == 0 || q == 3) ? 1.0f : -1.0f, sy = q < 2 ? 1.0f : -1.0f;
            for (int e = 0; e < E + 2; ++e) {
                const float an = kPi * 0.5f * (q + (float)e / (E + 1));
                const ImVec2 p = k.At(sx * x + std::cos(an) * d, sy * y + std::sin(an) * d);
                dl->PrimWriteVtx(ImVec2(p.x + off.x, p.y + off.y), uv, cc);
            }
        }
    }
    for (int i = 1; i + 1 < N; ++i) { dl->PrimWriteIdx((ImDrawIdx)v0); dl->PrimWriteIdx((ImDrawIdx)(v0 + i)); dl->PrimWriteIdx((ImDrawIdx)(v0 + i + 1)); }
    for (int g = 0; g + 1 < R; ++g)
        for (int i = 0; i < N; ++i) {
            const unsigned int a = v0 + (unsigned)(g * N + i), b = v0 + (unsigned)(g * N + (i + 1) % N);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + N));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + N)); dl->PrimWriteIdx((ImDrawIdx)(a + N));
        }
}

// Light on the sides of a card (q = its face, o = how far off its far face lies), as it is laid
// on the face itself. It thins away where the side ends, so its outline stays smooth.
void SideLight(ImDrawList* dl, const ImVec2 q[4], const ImVec2 o[4], ImU32 col) {
    const ImVec2 mid((q[0].x + q[2].x) * 0.5f, (q[0].y + q[2].y) * 0.5f), uv = ImGui::GetFontTexUvWhitePixel();
    const ImU32 clear = col & ~IM_COL32_A_MASK;
    zonefx::Additive(dl, true);
    for (int i = 0; i < 4; ++i) {
        const int n = (i + 1) & 3;
        float nx = q[n].y - q[i].y, ny = q[i].x - q[n].x;
        const float len = std::sqrt(nx * nx + ny * ny);
        if (len < 0.5f) continue;
        const float s = (nx * (q[i].x - mid.x) + ny * (q[i].y - mid.y) < 0.0f ? -1.0f : 1.0f) / len;
        nx *= s; ny *= s;
        const float out = (nx * (o[i].x + o[n].x) + ny * (o[i].y + o[n].y)) * 0.5f;
        if (out < 0.05f) continue;                             // this side is hidden behind the face
        dl->PrimReserve(12, 6);
        const unsigned int v = dl->_VtxCurrentIdx;
        for (int c : { i, n }) {
            const ImVec2 f(q[c].x + o[c].x, q[c].y + o[c].y);
            dl->PrimWriteVtx(ImVec2(q[c].x - nx * 1.6f, q[c].y - ny * 1.6f), uv, col);   // from under the face, whose own outline is soft
            dl->PrimWriteVtx(f, uv, col);
            dl->PrimWriteVtx(ImVec2(f.x + nx * 0.9f, f.y + ny * 0.9f), uv, clear);   // as far as the side's own (ui::CardEdge)
        }
        for (unsigned int e : { 0u, 1u, 4u, 0u, 4u, 3u, 1u, 2u, 5u, 1u, 5u, 4u }) dl->PrimWriteIdx((ImDrawIdx)(v + e));
    }
    zonefx::Additive(dl, false);
}

void CardFace(ImDrawList* dl, const Card3D& k, ImTextureID tex, bool mirror, ImU32 col) {
    constexpr int NX = 12, NY = 12;
    dl->PushTexture(tex);
    dl->PrimReserve(NX * NY * 6 + (NX + NY) * 2 * 6, (NX + 1) * (NY + 1) + (NX + NY) * 2 * 2);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    ImVec2 rim[(NX + NY) * 2], ruv[(NX + NY) * 2];
    for (int j = 0; j <= NY; ++j)
        for (int i = 0; i <= NX; ++i) {
            const float u = (float)i / NX, v = (float)j / NY;
            const ImVec2 p = k.At((u * 2 - 1) * k.hw, (v * 2 - 1) * k.hh), t(mirror ? 1.0f - u : u, v);
            dl->PrimWriteVtx(p, t, col);
            const int w = j == 0 ? i : (i == NX ? NX + j : (j == NY ? 2 * NX + NY - i : (i == 0 ? 2 * (NX + NY) - j : -1)));
            if (w >= 0) { rim[w] = p; ruv[w] = t; }
        }
    for (int j = 0; j < NY; ++j)
        for (int i = 0; i < NX; ++i) {
            const unsigned int a = v0 + (unsigned)(j * (NX + 1) + i), b = a + NX + 1;
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)b);
        }
    // The last pixel: its own edge colour fading to nothing, since a textured mesh has
    // no smoothing.
    const int M = (NX + NY) * 2;
    const unsigned int r0 = dl->_VtxCurrentIdx;
    for (int i = 0; i < M; ++i) {
        const float dx = rim[i].x - k.c.x, dy = rim[i].y - k.c.y, l = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
        const ImVec2 &a = rim[(i + M - 1) % M], &b = rim[(i + 1) % M];
        float nx = b.y - a.y, ny = a.x - b.x;
        const float nl = std::max(0.01f, std::sqrt(nx * nx + ny * ny)), s = (nx * dx + ny * dy) / l < 0.0f ? -1.0f : 1.0f;
        dl->PrimWriteVtx(rim[i], ruv[i], col);
        dl->PrimWriteVtx(ImVec2(rim[i].x + nx / nl * s * 1.2f, rim[i].y + ny / nl * s * 1.2f), ruv[i], col & ~IM_COL32_A_MASK);
    }
    for (int i = 0; i < M; ++i) {
        const unsigned int a = r0 + (unsigned)i * 2, b = r0 + (unsigned)((i + 1) % M) * 2;
        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)(a + 1));
    }
    dl->PopTexture();
}

// `rest` = its size when still: one picture serves the whole pop, so it cannot shimmer.
void Numeral(ImDrawList* dl, ImVec2 c, float d, int n, float a, float lit, float rest = 0.0f) {
    ImTextureID nums = textures::GetUICrisp("chain_numerals", (rest > 0.0f ? rest : d) * 4.0f);
    const int v = (int)(255 * lit);
    if (nums && n >= 1 && n <= 16) {
        const float u = (float)((n - 1) % 4) * 0.25f, w = (float)((n - 1) / 4) * 0.25f;
        dl->AddImage(nums, ImVec2(c.x - d * 0.5f, c.y - d * 0.5f), ImVec2(c.x + d * 0.5f, c.y + d * 0.5f),
                     ImVec2(u, w), ImVec2(u + 0.25f, w + 0.25f), IM_COL32(v, v, v, (int)(a * 255.0f)));
        return;
    }
    char s[12]; std::snprintf(s, sizeof(s), "%d", n);
    Lettering(dl, fonts::Numeral ? fonts::Numeral : ImGui::GetFont(), d * (n > 99 ? 0.40f : 0.52f), c, 250 * lit, 226 * lit, 160 * lit, a, s);
}

// A round breath of light, brightest in the middle and gone at `r`.
void SoftDisc(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    const int a0 = (int)(col >> IM_COL32_A_SHIFT);
    if (a0 < 1 || r < 1.0f) return;
    const int N = 32, R = 8;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * 3 + N * (R - 1) * 6, 1 + N * R);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, col);
    for (int g = 1; g <= R; ++g) {
        const float u = (float)g / R, f = (1.0f - u * u) * (1.0f - u * u);
        const ImU32 cc = (col & ~IM_COL32_A_MASK) | ((ImU32)(int)(a0 * f) << IM_COL32_A_SHIFT);
        for (int i = 0; i < N; ++i) {
            const float an = 2.0f * kPi * i / N;
            dl->PrimWriteVtx(ImVec2(c.x + std::cos(an) * r * u, c.y + std::sin(an) * r * u), uv, cc);
        }
    }
    for (int i = 0; i < N; ++i) {
        const unsigned int j = (unsigned)((i + 1) % N);
        dl->PrimWriteIdx((ImDrawIdx)v0); dl->PrimWriteIdx((ImDrawIdx)(v0 + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(v0 + 1 + j));
        for (int g = 0; g + 1 < R; ++g) {
            const unsigned int a = v0 + 1 + (unsigned)(g * N + i), b = v0 + 1 + (unsigned)(g * N) + j;
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + N));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + N)); dl->PrimWriteIdx((ImDrawIdx)(a + N));
        }
    }
}

// ── The chain stack ─────────────────────────────────────────────────────────
struct Link {
    int no; uint32_t code; uint8_t con; bool neg = false;
    uint32_t uid = 0;                                        // which activation it is: the numbers start over with every chain
    bool forced = false;                                     // activated by the link under it: no number of its own
    bool gone = false;                                       // off the chain, though it may still be showing
    bool rang = false;                                       // its resolving has been heard
    bool slam = false;                                       // a Counter Trap: it comes straight down on the one before it
    float struck = -1.0f;                                    // since one came down on this
    float t = 0.0f;                                          // since it arrived (held below 0 while it waits its turn)
    float out = -1.0f;                                       // since it resolved
    float depth = 0.0f, face = 0.0f, grey = 0.0f;            // eased: how far down the pile, turned to you, negated
};
std::vector<Link> g_links;
float g_jolt = 1.0f;                                         // since something landed on the pile
constexpr float kLinkIn = 0.56f, kLinkOut = 0.46f, kLinkFall = 0.62f;
constexpr float kLinkStay = 1.05f;                           // the least a card is up before it may leave

int   g_struck = 0;                                          // the link a Counter Trap has just come down on (dfx::CounterStruck)
float g_blow = 0.0f;                                         // how hard that was
bool  g_adopt = false;                                       // take the chain as it stands: no arrivals
constexpr float kLinkWait = 0.34f;                           // the ring lands on the card first, then this one sets off
constexpr float kLinkHit = kLinkIn * 0.70f;                  // when it strikes the pile (see ChainCardHold)
// How heavily a link lands: the first simply arrives, the fourth and after hit hardest.
inline float LinkWeight(int no) { return no <= 1 ? 0.0f : no == 2 ? 0.40f : no == 3 ? 0.70f : 1.0f; }

// ── The word RESOLVE ────────────────────────────────────────────────────────
float    g_call_t = -1.0f;                                   // since it was called; < 0 = not up
uint32_t g_call_seen = 0;
bool     g_call_adopt = true;                                // take the count as it stands
constexpr float kCallMeet = 0.32f, kCallHold = 0.80f, kCallEnd = 1.10f;   // see NoteSolving's hold
constexpr float kCallStep = 0.98f;                           // from here the resolving card may step out

// A band of light following the card's outline, `at` px out from it and soft to both sides.
void CardRing(ImDrawList* dl, const Card3D& k, float at, float half, ImU32 col) {
    const int a0 = (int)(col >> IM_COL32_A_SHIFT);
    if (a0 < 1) return;
    const int E = 8, N = 4 * (E + 2), R = 7;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * (R - 1) * 6, N * R);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int g = 0; g < R; ++g) {
        const float s = 2.0f * (float)g / (R - 1) - 1.0f, d = std::max(0.0f, at + half * s), f = 1.0f - s * s;
        const ImU32 cc = (col & ~IM_COL32_A_MASK) | ((ImU32)(int)(a0 * f * f) << IM_COL32_A_SHIFT);
        for (int q = 0; q < 4; ++q) {
            const float sx = (q == 0 || q == 3) ? 1.0f : -1.0f, sy = q < 2 ? 1.0f : -1.0f;
            for (int e = 0; e < E + 2; ++e) {
                const float an = kPi * 0.5f * (q + (float)e / (E + 1));
                dl->PrimWriteVtx(k.At(sx * k.hw + std::cos(an) * d, sy * k.hh + std::sin(an) * d), uv, cc);
            }
        }
    }
    for (int g = 0; g + 1 < R; ++g)
        for (int i = 0; i < N; ++i) {
            const unsigned int a = v0 + (unsigned)(g * N + i), b = v0 + (unsigned)(g * N + (i + 1) % N);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + N));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + N)); dl->PrimWriteIdx((ImDrawIdx)(a + N));
        }
}

} // namespace

namespace dfx {

int  CounterStruck() { const int n = g_struck; g_struck = 0; return n; }
void ChainStackClear() { g_struck = 0; g_links.clear(); g_jolt = 1.0f; g_blow = 0.0f; g_adopt = true; g_call_t = -1.0f; g_call_adopt = true; }

uint32_t ChainStack(ImDrawList* dl, float sw, float sh, float dt, bool hover) {
    static std::vector<engine::ChainLink> live;
    live = engine::ChainLinks();
    live.insert(live.end(), engine::ForcedActivations().begin(), engine::ForcedActivations().end());
    const bool shown = settings::CardAnimOn(settings::CardAnim::ChainStack);
    engine::SetChainCardPace(shown);
    // From the first link on: an effect with nothing chained to it is shown too.
    if (shown)
        for (const auto& cl : live) {
            Link* have = nullptr;
            for (Link& k : g_links) if (k.uid == cl.uid) { have = &k; break; }
            if (!have) {
                // Anything still lingering from the chain before makes way.
                for (Link& k : g_links) if (k.gone && k.out < 0.0f) k.out = 0.0f;
                float wait = -kLinkWait;
                for (const Link& k : g_links) if (k.out < 0.0f && k.t < 0.0f) wait = std::min(wait, k.t - 0.16f);
                Link n{ cl.link + (cl.forced ? 1 : 0), cl.code, cl.controller };
                n.uid = cl.uid; n.forced = cl.forced;
                n.t = g_adopt ? kLinkStay : wait;
                if (const Card* cd = cl.forced ? nullptr : card_db::Find(cl.code))
                    n.slam = (cd->type_raw & (TYPE_TRAP | TYPE_COUNTER)) == (TYPE_TRAP | TYPE_COUNTER) && settings::CardAnimOn(settings::CardAnim::CounterTrap);
                g_links.push_back(n);
                have = &g_links.back();
            }
            have->code = cl.code; have->con = cl.controller; have->neg = cl.negated;
        }
    g_adopt = false;
    if (g_links.empty()) return 0;
    // Nothing steps out to resolve until the word has been read.
    const int solving = g_call_t >= 0.0f && g_call_t < kCallStep ? 0 : engine::ChainSolvingLink(), me = engine::LocalSeat();
    for (Link& k : g_links) {
        if (k.out >= 0.0f) { k.out += dt; continue; }
        bool on = false;
        for (const auto& cl : live) if (cl.uid == k.uid) { on = true; break; }
        if (!on) k.gone = true;
        // One that came and went in a moment still stays long enough to be seen.
        // One that activated another lets that go first.
        bool after = false;
        for (const Link& o : g_links) after |= o.forced && o.uid > k.uid && o.out < 0.14f;
        if (k.gone && k.t >= kLinkStay && !after) k.out = 0.0f;
    }
    g_links.erase(std::remove_if(g_links.begin(), g_links.end(),
                  [](const Link& k) { return k.t < 0.0f ? k.out >= 0.0f : k.out > (k.neg ? kLinkFall : kLinkOut); }), g_links.end());
    std::sort(g_links.begin(), g_links.end(), [](const Link& a, const Link& b) { return a.uid < b.uid; });

    // The newest stands in front at the foot of the pile; each one before it a step up
    // and back, so its name and the top of its art stay in sight.
    const float w = sh * 0.112f, h = w * (1185.0f / 813.0f);
    const float fx = sw - sh * 0.071f, fy = sh * 0.330f, now = (float)ImGui::GetTime();
    const float follow = 1.0f - std::exp(-dt * 9.0f);
    g_jolt += dt;
    const float knock = (1.0f + 2.4f * g_blow) * std::exp(-g_jolt * 9.0f) * std::sin(std::min(g_jolt * 24.0f, 12.0f));
    uint32_t over = 0;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    for (size_t i = 0; i < g_links.size(); ++i) {            // oldest first: the back of the pile
        Link& k = g_links[i];
        int d = 0;
        bool made = false;                                   // it has a card out that it activated: that one is up, not this
        for (const Link& o : g_links) if (o.uid > k.uid && o.out < 0.0f && o.t > 0.0f) { ++d; made |= o.forced; }
        const bool fresh = k.t <= 0.0f;
        const float was = k.t;
        k.t += dt;
        if (k.t <= 0.0f) { textures::GetScaled(k.code, (int)h, nullptr, nullptr); continue; }
        if (fresh) k.depth = 0.0f;
        k.depth += ((float)d - k.depth) * follow;
        const bool up = k.out < 0.0f && (k.forced ? k.t > kLinkIn + 0.12f : k.no == solving && !made);
        k.face += ((up || k.out >= 0.0f ? 1.0f : 0.0f) - k.face) * follow;
        k.grey += ((k.neg ? 1.0f : 0.0f) - k.grey) * follow;
        const float wt = k.slam ? 1.0f : LinkWeight(k.no), since = k.t - kLinkHit;
        const bool hit = was < kLinkHit && k.t >= kLinkHit;
        if (hit) {
            g_jolt = 0.0f; g_blow = k.slam ? 2.6f : wt; sfx::PlayChainCardCue(k.slam ? std::max(k.no, 4) : k.no);
            if (k.slam) { g_struck = k.no - 1; for (Link& o : g_links) if (!o.forced && o.no == k.no - 1 && o.out < 0.0f) o.struck = 0.0f; }
        }

        // The first settles into place; the heavier ones gather speed all the way down.
        const float in = Clamp01(k.t / kLinkIn), drop = Clamp01(k.t / kLinkHit);
        const float e = k.slam ? 0.10f * Ease(0.0f, 0.55f, drop) + 0.90f * std::pow(drop, 5.0f) : Mix(1.0f - (1.0f - in) * (1.0f - in) * (1.0f - in), std::pow(drop, 2.1f), std::min(1.0f, wt * 1.4f));
        const float shrink = std::pow(0.905f, k.depth);
        const float rise = sh * 0.051f * (1.0f - std::pow(0.79f, k.depth)) / 0.21f;
        float x = fx, y = fy - rise, sc = shrink, a = Clamp01(k.t / 0.12f) * Clamp01(9.5f - k.depth);
        // The odd links lean one way and sit a touch to the left; the even ones are their
        // mirror image, a touch to the right.
        const float side = (k.no & 1) ? 1.0f : -1.0f;
        x -= sh * 0.0078f * side * shrink;
        // All of them lean their heads towards you, their feet a little away.
        float yaw = -0.292f * side + 0.035f * std::sin(now * 0.7f + k.no * 0.9f), pitch = 0.115f, roll = 0.025f * side;
        // Arriving: thrown in from above, turning over once, and it lands on the pile.
        const float back = 1.0f - e;
        if (k.slam) {                                        // a Counter Trap is held up over it, face on, and brought down
            yaw *= 1.0f - 0.8f * back; pitch += back * -0.42f; roll += back * 0.10f * side;
            sc *= 1.0f + 0.95f * back; y -= back * sh * 0.135f; x -= back * sh * 0.052f;
        } else {
            yaw += back * kPi * side; pitch += back * 0.30f; roll += back * 0.24f * side;
            sc *= 1.0f + (0.42f + 0.38f * wt) * back; y -= back * sh * (0.085f + 0.035f * wt); x -= back * sh * (0.050f + 0.030f * wt);
        }
        // Struck by one: driven down and tipped back, and slow to come up again.
        const float hurt = k.struck < 0.0f ? 0.0f : Ease(0.0f, 0.035f, k.struck) * (1.0f - Ease(0.12f, 0.80f, k.struck));
        if (k.struck >= 0.0f) { k.struck += dt; y += sh * 0.016f * hurt; sc *= 1.0f - 0.070f * hurt; roll -= 0.085f * hurt * side; pitch += 0.20f * hurt; }
        // ...where the later links give under the blow, then spring up at you and settle.
        if (wt > 0.0f && since > 0.0f && since < 0.70f)
            sc *= 1.0f + wt * (0.20f * std::exp(-since * 6.0f) * std::sin(std::min(since * 13.0f, kPi)) - 0.07f * std::exp(-since * 30.0f));
        // Something landing on the pile knocks the rest back a touch.
        if (k.depth > 0.05f) { y += knock * sh * 0.0045f; pitch += knock * 0.05f; }
        // Its turn to resolve: it steps out of the pile and faces you.
        yaw = Mix(yaw, -0.108f * side, k.face * 0.9f); pitch = Mix(pitch, 0.0f, k.face * 0.8f);
        sc *= 1.0f + 0.10f * k.face; x -= sh * 0.012f * k.face;
        float gold = k.face * (0.55f + 0.20f * std::sin(now * 5.0f)), burn = 0.0f;
        gold *= 1.0f - k.grey;
        if (k.out >= 0.0f && !k.neg) {
            // Resolved: it goes to light, turns edge-on, and is gone.
            if (!k.rang) { k.rang = true; sfx::PlayLinkDoneCue(k.no == 1); }
            const float u = Clamp01(k.out / kLinkOut), q = u * u * (3.0f - 2.0f * u);
            yaw -= q * (kPi * 0.5f - 0.10f) * side; y -= sh * 0.040f * q; sc *= 1.0f + 0.05f * q;
            burn = Ease(0.0f, 0.45f, u); gold = 1.0f; a *= 1.0f - Ease(0.70f, 1.0f, u);
            if (k.out - dt <= 0.0f) dfx::ChainEmbers(x, y, w * 0.5f, 12, true);
        } else if (k.out >= 0.0f) {
            // Negated: nothing comes of it, and it drops out of the pile.
            const float u = Clamp01(k.out / kLinkFall);
            y += sh * (0.20f * u * u - 0.012f * std::sin(u * kPi)); roll += 0.42f * u * u * side; pitch += 0.55f * u; a *= 1.0f - Ease(0.45f, 1.0f, u); gold = 0.0f;
        }
        Card3D c;
        c.c = ImVec2(x, y); c.hw = w * 0.5f * sc; c.hh = h * 0.5f * sc; c.dist = w * 3.2f;
        c.r = Turn({ 0, 0, 1 }, roll) * (Turn({ 1, 0, 0 }, pitch) * Turn({ 0, 1, 0 }, yaw));
        const float cy = c.r.r[2].z;                         // 1 = square on, under 0 = its back
        // Shade under it, then whose it is: a border of light, blue for you, red for them.
        CardHalo(dl, c, sh * 0.020f, sh * 0.006f, ImVec2(-sh * 0.003f, sh * 0.007f), Col(0, 0, 0, 0.62f * a));
        const bool mine = (int)(k.con & 1) == (me & 1);
        zonefx::Additive(dl, true);
        const float own = a * (1.0f - k.grey) * (0.24f + 0.40f * std::exp(-std::max(0.0f, k.t - kLinkIn * 0.7f) * 4.0f)) * (1.0f - 0.7f * gold);
        CardHalo(dl, c, sh * 0.010f, 0.0f, ImVec2(0, 0), mine ? Col(66, 132, 255, own) : Col(255, 44, 52, own));
        if (gold > 0.01f) CardHalo(dl, c, sh * 0.028f, 0.0f, ImVec2(0, 0), Col(255, 186, 84, 0.60f * gold * a));
        zonefx::Additive(dl, false);
        // The blow goes out from its rim as a soft pulse of the same light, wider with every
        // link, and an aura hangs round the card and thins away behind it. Light only.
        const float beat = 0.46f + 0.18f * wt, linger = 0.85f + 0.35f * wt;
        if (wt > 0.0f && since > 0.0f && since < linger && k.out < 0.0f) {
            const auto light = [&](float s) { if (k.slam) s *= 0.28f; return mine ? Col(48, 112, 255, s) : Col(255, 34, 38, s); };
            const float u = Clamp01(since / beat), run = 1.0f - (1.0f - u) * (1.0f - u), fade = (1.0f - u) * (1.0f - u) * a;
            const float v = since / linger, hang = Ease(0.0f, 0.10f, v) * (1.0f - v) * (1.0f - v) * a;
            zonefx::Additive(dl, true);
            CardHalo(dl, c, sh * (0.030f + 0.044f * wt) * (0.70f + 0.30f * run), 0.0f, ImVec2(0, 0), light((0.30f + 0.26f * wt) * hang));
            CardHalo(dl, c, sh * (0.012f + 0.022f * wt), 0.0f, ImVec2(0, 0), light((0.42f + 0.32f * wt) * fade));
            CardRing(dl, c, sh * (0.004f + (0.016f + 0.028f * wt) * run), sh * (0.010f + 0.016f * wt) * (0.6f + 0.4f * run), light((0.24f + 0.24f * wt) * fade));
            zonefx::Additive(dl, false);
        }
        // A Counter Trap lands in its own light, thrown out over the whole pile.
        if (k.slam && since > 0.0f && since < 1.25f && k.out < 0.0f) {
            const float u = Clamp01(since / 0.62f), run = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), fade = (1.0f - u) * (1.0f - u) * a, hang = std::pow(1.0f - Clamp01(since / 1.25f), 2.0f) * a, flash = std::exp(-since * 13.0f) * a;
            zonefx::Additive(dl, true);
            SoftDisc(dl, c.c, sh * (0.150f + 0.060f * run), Col(150, 16, 96, 0.80f * hang));
            SoftDisc(dl, c.c, sh * 0.135f, Col(255, 96, 188, 0.40f * flash));
            CardHalo(dl, c, sh * 0.046f, 0.0f, ImVec2(0, 0), Col(214, 34, 140, 0.62f * hang));
            CardRing(dl, c, sh * (0.006f + 0.085f * run), sh * (0.016f + 0.022f * run), Col(236, 48, 156, 0.56f * fade));
            CardRing(dl, c, sh * (0.002f + 0.044f * run), sh * 0.012f, Col(255, 150, 214, 0.26f * fade));
            zonefx::Additive(dl, false);
        }
        // The slab: its far side first, so a sliver of edge shows down the side turned away.
        const float thick = w * 0.040f;
        const float ink = 0.60f + 0.40f * std::fabs(cy);
        int tw = 0, th = 0;
        ImTextureID tex = cy >= 0.0f ? textures::GetScaled(k.code, (int)h, &tw, &th) : 0;
        bool sleeve = false;
        if (!tex) { tex = ui::NoteBack(textures::GetUICrisp(settings::CardBackTexture(), h, &tw, &th)); sleeve = true; }
        // Older links sit a little in the dark of the pile.
        const float lit = (0.66f + 0.34f * std::max(0.0f, std::fabs(cy) * 1.06f - 0.06f)) * (1.0f - 0.075f * std::min(4.0f, k.depth)) * (1.0f - 0.52f * k.grey) * (1.0f - 0.45f * hurt);
        if (tex) {
            const float m = cy < 0.0f ? 1.0f : 0.0f;
            const ImVec2 q[4] = { c.At(-c.hw, -c.hh), c.At(c.hw, -c.hh), c.At(c.hw, c.hh), c.At(-c.hw, c.hh) }, uv[4] = { ImVec2(m, 0), ImVec2(1 - m, 0), ImVec2(1 - m, 1), ImVec2(m, 1) };
            ImVec2 o[4] = { c.At(-c.hw, -c.hh, thick), c.At(c.hw, -c.hh, thick), c.At(c.hw, c.hh, thick), c.At(-c.hw, c.hh, thick) };
            for (int j = 0; j < 4; ++j) o[j] = ImVec2(o[j].x - q[j].x, o[j].y - q[j].y);
            ui::CardEdge(dl, tex, uv, q, o, Col(255 * ink * lit, 255 * ink * lit, 255 * ink * lit, a));
            if (!sleeve && burn > 0.0f) SideLight(dl, q, o, Col(255, 206, 122, 0.85f * burn * a));   // its sides go to light with its face
        }
        if (tex) CardFace(dl, c, tex, cy < 0.0f, Col(255 * lit, 255 * lit, 255 * Mix(lit, std::min(1.0f, lit * 1.12f), k.grey), a));
        if (!sleeve && burn > 0.0f) {
            zonefx::Additive(dl, true);
            ImVec2 f[4] = { c.At(-c.hw, -c.hh), c.At(c.hw, -c.hh), c.At(c.hw, c.hh), c.At(-c.hw, c.hh) };
            dl->AddConvexPolyFilled(f, 4, Col(255, 206, 122, 0.85f * burn * a));
            zonefx::Additive(dl, false);
        }
        {   // a hairline of the same colour, where the light meets the card
            const ImVec2 f[4] = { c.At(-c.hw, -c.hh), c.At(c.hw, -c.hh), c.At(c.hw, c.hh), c.At(-c.hw, c.hh) };
            const float g = std::max(0.0f, gold);
            const float lr = mine ? 116.0f : 255.0f, lg = mine ? 172.0f : 92.0f, lb = mine ? 255.0f : 92.0f;
            dl->AddPolyline(f, 4, Col(Mix(lr, 255, g), Mix(lg, 214, g), Mix(lb, 138, g), a * (0.62f - 0.45f * k.grey)), ImDrawFlags_Closed, std::max(1.0f, S(1.1f)));
        }
        // The blow runs through the one it answers as light in its cracks, and is gone.
        if (hurt > 0.01f && cy > 0.3f)
            if (const ImTextureID cr = textures::GetUIScaled("fx/fracture", (int)(h * 1.6f))) {
                const ImVec2 f[4] = { c.At(-c.hw, -c.hh), c.At(c.hw, -c.hh), c.At(c.hw, c.hh), c.At(-c.hw, c.hh) };
                const ImVec2 t0(0.75f - 0.115f, 0.5f - 0.33f), t1(0.75f + 0.115f, 0.5f + 0.33f);
                zonefx::Additive(dl, true);
                dl->AddImageQuad(cr, f[0], f[1], f[2], f[3], t0, ImVec2(t1.x, t0.y), t1, ImVec2(t0.x, t1.y), Col(255, 96, 190, std::min(1.0f, 1.3f * hurt) * a));
                zonefx::Additive(dl, false);
            }
        if (k.grey > 0.02f && cy > 0.3f)
            if (ImTextureID no = textures::GetUICrisp("status_negated", w * 0.62f)) {
                const float r = c.hw * 0.62f;
                dl->AddImageQuad(no, c.At(-r, -r), c.At(r, -r), c.At(r, r), c.At(-r, r), ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), Col(255, 255, 255, a * k.grey));
            }
        // Its number, on a corner that always shows: the left of the odd links, the right of
        // the even ones. Two figures sit further in, clear of the edge of the screen.
        // It bursts out on the same beat as the card lands, with a pulse of its own gold light
        // that grows along with the card's.
        const float nu = Clamp01(since / (0.28f + 0.14f * wt));
        if (since > 0.0f && k.out < 0.0f && !k.forced) {
            const float pop = 1.0f + (0.50f + 0.45f * wt) * std::sin(std::sqrt(nu) * kPi) * (1.0f - nu * 0.5f);
            const float rest = c.hw * 1.06f, big = rest * pop, na = a * Ease(0.0f, 0.07f, nu);
            ImVec2 at = c.At(c.hw * (side > 0.0f ? -0.78f : k.no > 9 ? 0.66f : 0.78f), -c.hh * 0.80f);
            at.x = std::min(at.x, sw - big * 0.34f);           // never over the edge of the screen
            const float pu = Clamp01(since / (0.46f + 0.18f * wt)), glow = (k.slam ? 0.55f : wt) * (1.0f - pu) * (1.0f - pu) * a;
            if (glow > 0.004f) {
                const float run = 1.0f - (1.0f - pu) * (1.0f - pu);
                zonefx::Additive(dl, true);
                SoftDisc(dl, at, rest * (0.55f + (0.35f + 0.45f * wt) * run), Col(255, 164, 56, std::min(1.0f, (1.05f - 0.10f * wt) * glow)));
                Numeral(dl, at, big * (1.0f + (0.30f + 0.35f * wt) * run), k.no, std::min(1.0f, (1.30f - 0.40f * wt) * glow), 1.0f, rest);
                zonefx::Additive(dl, false);
            }
            Numeral(dl, at, big, k.no, na, 1.0f - 0.05f * std::min(4.0f, k.depth), rest);
        }
        if (hover && k.out < 0.0f && cy > 0.0f) {
            const ImVec2 l = c.At(-c.hw, -c.hh), r = c.At(c.hw, c.hh);
            if (mouse.x >= l.x && mouse.x <= r.x && mouse.y >= l.y && mouse.y <= r.y) over = k.code;
        }
    }
    return over;
}

void ResolveCall(ImDrawList* dl, float cx, float cy, float w, float dt) {
    const bool shown = settings::CardAnimOn(settings::CardAnim::ResolveCall);
    engine::SetResolveCallPace(shown);
    if (g_call_adopt) { g_call_adopt = false; g_call_seen = engine::ResolveCallSerial(); }
    if (g_call_seen != engine::ResolveCallSerial()) {
        g_call_seen = engine::ResolveCallSerial();
        if (shown) { g_call_t = 0.0f; sfx::PlayResolveCue(engine::ResolveCallLinks()); }
    } else if (g_call_t >= 0.0f) g_call_t += dt;
    if (g_call_t > kCallEnd) g_call_t = -1.0f;
    // Letters from tools/art/bake_resolve.py: six across (R E S O L V), by face, outline, glow.
    static const int   kCol[7] = { 0, 1, 2, 3, 4, 5, 1 };
    static const float kInk[6] = { 0.4833f, 0.3927f, 0.3490f, 0.5542f, 0.3833f, 0.4969f };
    constexpr float gap = 0.125f, cap = 0.46f;
    float run = 6.0f * gap;
    for (int c : kCol) run += kInk[c];
    const float cell = w / run;                              // one letter's square on screen
    const ImTextureID tex = textures::GetUIScaled("fx/resolve_letters", (int)(cell * 3.0f));   // asked for early, so it is there
    if (!tex || g_call_t < 0.0f) return;
    const float t = g_call_t;
    // Met: a breath of light, and the word eases very slightly apart until it goes.
    const float meet = std::max(0.0f, t - kCallMeet), flash = t < kCallMeet ? 0.0f : std::exp(-meet * 7.0f);
    const float away = Ease(kCallHold, kCallEnd, t), wide = 1.0f + 0.030f * Clamp01(meet / 0.8f) + 0.05f * away;
    const float punch = 1.0f + 0.055f * std::exp(-meet * 11.0f) * (t < kCallMeet ? 0.0f : 1.0f);
    struct Glyph { ImVec2 c; float a, fill; int col; } g[7];
    float x = -0.5f * run;
    for (int i = 0; i < 7; ++i) {
        const float ink = kInk[kCol[i]];
        const float u = Clamp01(t / kCallMeet), e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - 0.4f * u);
        // R S L E wait below the line and E O V above it; they pass into each other's row.
        const float off = (i & 1 ? -1.0f : 1.0f) * cap * 0.78f * (1.0f - e);
        g[i].c = ImVec2(cx + (x + ink * 0.5f) * cell * wide, cy + off * cell);
        g[i].col = kCol[i];
        g[i].a = Ease(0.0f, 0.10f, t) * (1.0f - away);
        // Each is only an outline at first and fills with light, not all at the same moment.
        const float lag = 0.06f + 0.026f * (float)((i * 3 + 1) % 7);
        g[i].fill = Ease(lag, lag + 0.09f, t);
        x += ink + gap;
    }
    const auto put = [&](const Glyph& k, int row, float s, ImU32 col) {
        const float h = cell * 0.5f * s, u = k.col / 6.0f, v = row / 3.0f;
        dl->AddImage(tex, ImVec2(k.c.x - h, k.c.y - h), ImVec2(k.c.x + h, k.c.y + h), ImVec2(u, v), ImVec2(u + 1.0f / 6.0f, v + 1.0f / 3.0f), col);
    };
    for (const Glyph& k : g) put(k, 2, 1.16f, Col(8, 2, 4, k.a * (0.35f + 0.55f * k.fill)));   // a soft dark behind it
    zonefx::Additive(dl, true);
    for (const Glyph& k : g) {                               // the aura: deep red, and gold close in
        put(k, 2, 1.10f * punch, Col(210, 26, 32, k.a * (0.42f + 0.30f * k.fill + 0.28f * flash)));
        put(k, 2, 0.98f * punch, Col(255, 176, 84, k.a * k.fill * (0.34f + 0.60f * flash)));
    }
    zonefx::Additive(dl, false);
    for (const Glyph& k : g) put(k, 0, punch, Col(255, 255, 255, k.a * k.fill));
    zonefx::Additive(dl, true);
    for (const Glyph& k : g) {
        if (k.fill < 1.0f) put(k, 1, punch, Col(255, 214, 150, k.a * (1.0f - k.fill)));
        if (flash > 0.01f) put(k, 0, punch, Col(255, 226, 176, k.a * flash * 0.55f));
    }
    zonefx::Additive(dl, false);
}

} // namespace dfx

namespace {

// ── The table the coin and the dice land on ──────────────────────────────────
// x to the right, y toward you, z up off the mat; one unit is half a die. The eye
// looks down at it from in front, steeply, so the side that is up is the one you read.
struct Table { ImVec2 c; float u; };
constexpr float kEyeA = 1.17f;                               // 67 degrees up
constexpr float kEyeS = 0.921f, kEyeC = 0.390f, kEyeD = 21.0f;
const V3 kToEye{ 0.0f, kEyeC, kEyeS };
const V3 kKey = Norm({ -0.52f, -0.30f, 0.80f }), kRim = Norm({ 0.74f, -0.62f, 0.26f });
inline ImVec2 Put(const Table& t, V3 p) {
    const float k = kEyeD / (kEyeD - Dot(p, kToEye));
    return ImVec2(t.c.x + p.x * t.u * k, t.c.y + (p.y * kEyeS - p.z * kEyeC) * t.u * k);
}
inline V3 EyeFrom(V3 p) { return Norm(kToEye * kEyeD - p); }
inline bool Faces(const ImVec2& a, const ImVec2& b, const ImVec2& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) > 0.0f; }
// What polished metal sees when it looks that way: a big soft light over your shoulder,
// a strip of light behind the table, and the dark red room.
inline float Room(V3 d) {
    const float key = std::exp(-(1.0f - Dot(d, kKey)) * 7.0f), s = (d.z - 0.42f) / 0.13f;
    return 0.10f + 1.15f * key + 0.46f * std::exp(-s * s) * (d.y < 0.0f ? 1.0f : 0.35f) + 0.16f * std::max(0.0f, d.z);
}

struct Piece { float x, y, spin, tilt; int value; uint32_t seed; };
struct Throw { bool dice = false, mine = true; float t = -1.0f, held = 0.0f; std::vector<Piece> p; float dir = 0.0f; };
Throw g_throw;

// A mesh on one face, laid with one texture cell. Every layer of a face is the same
// points in another colour.
struct Sheet {
    int nx = 0, ny = 0;
    std::vector<ImVec2> p, uv;
    std::vector<uint8_t> on;                                 // the cell faces the eye
    template <class C> void Lay(ImDrawList* dl, ImTextureID tex, const ImVec2& o, const ImVec2& s, C col) const {
        int live = 0;
        for (uint8_t v : on) live += v;
        if (!live) return;
        if (tex) dl->PushTexture(tex);
        const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
        dl->PrimReserve(live * 6, nx * ny);
        const unsigned int v0 = dl->_VtxCurrentIdx;
        for (int i = 0; i < nx * ny; ++i) dl->PrimWriteVtx(p[i], tex ? ImVec2(o.x + uv[i].x * s.x, o.y + uv[i].y * s.y) : white, col(i));
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) {
                if (!on[j * (nx - 1) + i]) continue;
                const unsigned int a = v0 + (unsigned)(j * nx + i), b = a + nx;
                dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
                dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)b);
            }
        if (tex) dl->PopTexture();
    }
};
// The carving on a face, for a light at (lx, ly) in the face's own terms: the slopes
// turned to it catch it, the ones turned away go dark.
template <class C> void Carve(ImDrawList* dl, const Sheet& m, ImTextureID tex, C cell, const ImVec2& s, float lx, float ly, const float glow[3], float a) {
    const float w[4] = { lx, -lx, ly, -ly };
    for (int d = 0; d < 4; ++d)
        if (w[d] < -0.04f) { const ImU32 c = Col(12, 3, 6, std::min(1.0f, -w[d] * 0.85f) * a); m.Lay(dl, tex, cell(d), s, [&](int) { return c; }); }
    zonefx::Additive(dl, true);
    for (int d = 0; d < 4; ++d)
        if (w[d] > 0.04f) { const ImU32 c = Col(glow[0], glow[1], glow[2], std::min(1.0f, w[d]) * a); m.Lay(dl, tex, cell(d), s, [&](int) { return c; }); }
    zonefx::Additive(dl, false);
}

// ── A die ───────────────────────────────────────────────────────────────────
// Deep crimson resin with rounded edges, its pips cut in and filled with gold.
constexpr float kRound = 0.30f;
void Die(ImDrawList* dl, const Table& t, V3 at, const M3& r, float a, float glow, uint32_t seed) {
    ImTextureID pips = textures::GetUIScaled("fx/toss_dice", (int)(t.u * 2.6f * 5.0f)), resin = textures::GetUI("fx/toss_resin");
    constexpr int B = 5, F = 4, N = 2 * B + F + 1;
    static float g[N]; static bool made = false;
    if (!made) {
        made = true;
        for (int i = 0; i <= B; ++i) { const float e = (1.0f - kRound) + kRound * std::tan(kPi * 0.25f * (float)i / B); g[N - 1 - B + i] = e; g[B - i] = -e; }
        for (int i = 1; i < F; ++i) g[B + i] = -(1.0f - kRound) + 2.0f * (1.0f - kRound) * (float)i / F;
    }
    // Which way each face looks, and the way its picture lies. Opposite sides make seven.
    static const V3 out[6] = { { 0, 0, 1 }, { 0, 1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } };
    static const V3 tu[6]  = { { 1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { -1, 0, 0 }, { -1, 0, 0 } };
    static const V3 tv[6]  = { { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 }, { 0, 0, -1 }, { 0, 1, 0 } };
    static Sheet m[6]; static std::vector<V3> n[6], w[6];
    static std::vector<ImVec2> hull;
    hull.clear();
    for (int f = 0; f < 6; ++f) {
        Sheet& s = m[f];
        s.nx = s.ny = N; s.p.resize(N * N); s.uv.resize(N * N); s.on.assign((N - 1) * (N - 1), 0);
        n[f].resize(N * N); w[f].resize(N * N);
        for (int j = 0; j < N; ++j)
            for (int i = 0; i < N; ++i) {
                const V3 c = tu[f] * g[i] + tv[f] * g[j] + out[f];
                const float in = 1.0f - kRound;
                const V3 core{ std::clamp(c.x, -in, in), std::clamp(c.y, -in, in), std::clamp(c.z, -in, in) };
                const V3 nn = Norm(c - core), p = at + r * (core + nn * kRound);
                const int k = j * N + i;
                n[f][k] = r * nn; w[f][k] = p; s.p[k] = Put(t, p);
                s.uv[k] = ImVec2(g[i] * 0.494f + 0.5f, g[j] * 0.494f + 0.5f);      // short of the next face's picture
                hull.push_back(s.p[k]);
            }
        for (int j = 0; j + 1 < N; ++j)
            for (int i = 0; i + 1 < N; ++i) {
                const int k = j * N + i;
                s.on[j * (N - 1) + i] = Faces(s.p[k], s.p[k + 1], s.p[k + N + 1]) || Faces(s.p[k], s.p[k + N + 1], s.p[k + N]);
            }
    }
    Silhouette(dl, hull, Col(52, 5, 13, a));
    static std::vector<ImU32> body, sheen;
    static std::vector<RimPt> rim;
    rim.clear();
    for (int f = 0; f < 6; ++f) {
        const V3 fn = r * out[f];
        body.resize(N * N); sheen.resize(N * N);
        for (int k = 0; k < N * N; ++k) {
            const V3 nn = n[f][k], v = EyeFrom(w[f][k]);
            const float dif = std::max(0.0f, Dot(nn, kKey)), nv = std::max(0.0f, Dot(nn, v)), fr = (1.0f - nv) * (1.0f - nv) * (1.0f - nv);
            // Light that went in one side comes out glowing at the other.
            const float thru = std::pow(std::max(0.0f, Dot(nn, Norm({ 0.45f, 0.62f, -0.35f }))), 2.0f);
            const float b = 0.30f + 0.80f * dif;
            body[k] = Col(124 * b + 96 * thru, 11 * b + 10 * thru, 21 * b + 13 * thru, a);
            const V3 h = Norm(kKey + v), h2 = Norm(kRim + v);
            const float turn = Ease(0.0f, 0.16f, nv);              // nothing glints where it is almost edge-on: a sliver there is only dots
            const float hot = turn * std::pow(std::max(0.0f, Dot(nn, h)), 70.0f), wide = std::pow(std::max(0.0f, Dot(nn, h)), 9.0f), edge = turn * std::pow(std::max(0.0f, Dot(nn, h2)), 26.0f);
            sheen[k] = Col(255 * hot + 96 * wide * 0.30f + 210 * edge * 0.62f + 150 * fr * 0.5f,
                           246 * hot + 60 * wide * 0.30f + 128 * edge * 0.62f + 54 * fr * 0.5f,
                           232 * hot + 58 * wide * 0.30f + 106 * edge * 0.62f + 58 * fr * 0.5f, a);
            const auto sum = [&](int at) { return std::min(255.0f, 0.78f * (float)((body[k] >> at) & 255) + (float)((sheen[k] >> at) & 255)); };
            rim.push_back({ m[f].p[k], Col(sum(IM_COL32_R_SHIFT), sum(IM_COL32_G_SHIFT), sum(IM_COL32_B_SHIFT), a) });
        }
        const float ru = Rand(seed, 40 + f) * 0.4f, rv = Rand(seed, 50 + f) * 0.4f;
        m[f].Lay(dl, resin, ImVec2(ru, rv), ImVec2(0.55f, 0.55f), [&](int k) { return body[k]; });
        // A side seen almost edge-on shows no pips: a sliver of them is only dots.
        const float seen = Ease(0.015f, 0.075f, Dot(fn, EyeFrom(at + fn)));
        if (pips && seen > 0.0f) {
            const ImVec2 cs(1.0f / 6.0f, 0.2f);
            const float b = 0.60f + 0.42f * std::max(0.0f, Dot(fn, kKey)) + 0.35f * glow * Clamp01(fn.z);
            const ImU32 pc = Col(255 * b, 246 * b, 226 * b, a * seen);
            m[f].Lay(dl, pips, ImVec2(f * cs.x, 0.0f), cs, [&](int) { return pc; });
            static const float warm[3] = { 255, 224, 160 };
            Carve(dl, m[f], pips, [&](int d) { return ImVec2(f * cs.x, (d + 1) * cs.y); }, cs, Dot(kKey, r * tu[f]) * 1.1f, Dot(kKey, r * tv[f]) * 1.1f, warm, a * seen);
        }
        zonefx::Additive(dl, true);
        m[f].Lay(dl, 0, ImVec2(0, 0), ImVec2(0, 0), [&](int k) { return sheen[k]; });
        zonefx::Additive(dl, false);
    }
    SoftRim(dl, rim);
}

// ── A coin ──────────────────────────────────────────────────────────────────
// Struck on both sides, gold and crimson for heads, silver and black for tails, with a
// milled edge.
constexpr float kCoinR = 1.62f, kCoinT = 0.105f;             // radius, half its thickness
void Coin(ImDrawList* dl, const Table& t, V3 at, const M3& r, float a) {
    ImTextureID art = textures::GetUIScaled("fx/toss_coin", (int)(t.u * kCoinR * 2.0f * 1.35f * 2.0f));
    constexpr int A = 144, Q = 9;
    const V3 up = r * V3{ 0, 0, 1 };
    const bool heads = Dot(up, EyeFrom(at)) >= 0.0f;
    const float side = heads ? 1.0f : -1.0f;
    static std::vector<ImVec2> hull;
    hull.clear();
    static std::vector<RimPt> rim;
    rim.clear();
    // The milled edge: a hundred and twenty rounded reeds between two narrow bevels, each
    // reed shaded across its curve. Only the half turned to you is laid.
    {
        constexpr int kReed = 120, kStep = 6, M = kReed * kStep;
        static const float z[4] = { 1.0f, 0.80f, -0.80f, -1.0f }, tilt[4] = { 0.85f, 0.0f, 0.0f, -0.85f };
        static ImU32 col[(M + 1) * 4]; static ImVec2 pt[(M + 1) * 4]; static uint8_t vis[M + 1];
        const V3 v = EyeFrom(at);
        for (int i = 0; i <= M; ++i) {
            const float an = 2.0f * kPi * (float)i / M;
            const V3 l{ std::cos(an), std::sin(an), 0.0f }, n = r * l;
            const float face = Dot(n, v);
            for (int j = 0; j < 4; ++j) pt[i * 4 + j] = Put(t, at + r * (l * kCoinR + V3{ 0, 0, kCoinT * z[j] }));
            hull.push_back(pt[i * 4]); hull.push_back(pt[i * 4 + 3]);
            vis[i] = face > -0.03f;
            if (!vis[i]) continue;
            // Reeds turned away crowd together until they are finer than a pixel; there they are smoothed out.
            const float wide = 2.0f * kPi * kCoinR * t.u / kReed * std::max(0.0f, face), cut = Ease(1.4f, 4.0f, wide), ph = 2.0f * kPi * (float)(i % kStep) / kStep;
            const V3 along = r * V3{ -l.y, l.x, 0.0f }, ax = r * V3{ 0, 0, 1 };
            for (int j = 0; j < 4; ++j) {
                const float reed = tilt[j] == 0.0f ? cut : cut * 0.35f;
                const V3 m = Norm(n + along * (0.75f * reed * std::sin(ph)) + ax * tilt[j]), ref = m * (2.0f * Dot(m, v)) - v;
                const float groove = 1.0f - reed * 0.42f * (0.5f - 0.5f * std::cos(ph));
                const float b = groove * (0.30f + 0.42f * std::max(0.0f, Dot(m, kKey)) + 0.75f * Room(ref)) * (tilt[j] == 0.0f ? 0.92f : 1.12f), over = std::max(0.0f, b - 1.0f);
                col[i * 4 + j] = Col(236 * b + 40 * over, 180 * b + 60 * over, 94 * b + 90 * over, a);
            }
            rim.push_back({ pt[i * 4], col[i * 4] }); rim.push_back({ pt[i * 4 + 3], col[i * 4 + 3] });
        }
        Silhouette(dl, hull, heads ? Col(150, 100, 40, a) : Col(110, 100, 92, a));
        int cells = 0;
        for (int i = 0; i < M; ++i) cells += vis[i] && vis[i + 1];
        if (cells) {
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            dl->PrimReserve(cells * 18, cells * 8);
            for (int i = 0; i < M; ++i) {
                if (!vis[i] || !vis[i + 1]) continue;
                const unsigned int k = dl->_VtxCurrentIdx;
                for (int j = 0; j < 8; ++j) dl->PrimWriteVtx(pt[i * 4 + j], uv, col[i * 4 + j]);
                for (unsigned int j = 0; j < 3; ++j)
                    for (const unsigned int q : { j, j + 4, j + 5, j, j + 5, j + 1 }) dl->PrimWriteIdx((ImDrawIdx)(k + q));
            }
        }
    }
    if (!art) return;
    // The face: rings of points, very slightly domed so the room slides across it.
    static Sheet m; static std::vector<ImU32> base, sheen;
    m.nx = A + 1; m.ny = Q + 1;
    m.p.resize(m.nx * m.ny); m.uv.resize(m.nx * m.ny); m.on.assign(A * Q, 1);
    base.resize(m.p.size()); sheen.resize(m.p.size());
    const float br = heads ? 255.0f : 236.0f, bg = heads ? 244.0f : 242.0f, bb = heads ? 226.0f : 255.0f;
    for (int j = 0; j <= Q; ++j)
        for (int i = 0; i <= A; ++i) {
            const float q = (float)j / Q, an = 2.0f * kPi * (float)i / A, cx = std::cos(an) * q, sy = std::sin(an) * q;
            const int k = j * m.nx + i;
            const V3 p = at + r * V3{ cx * kCoinR, sy * kCoinR, side * kCoinT };
            const V3 n = Norm(r * V3{ cx * 0.17f, sy * 0.17f, side }), v = EyeFrom(p), ref = n * (2.0f * Dot(n, v)) - v;
            m.p[k] = Put(t, p);
            m.uv[k] = ImVec2(cx * 0.497f + 0.5f, sy * side * 0.497f + 0.5f);
            const float room = Room(ref), b = std::min(1.0f, 0.34f + 0.40f * std::max(0.0f, Dot(n, kKey)) + 0.42f * room), s = std::max(0.0f, room - 0.42f) * 0.42f;
            base[k] = Col(br * b, bg * b, bb * b, a);
            sheen[k] = Col(255 * s, (heads ? 222 : 236) * s, (heads ? 164 : 255) * s, a);
            // Its border is only the outline on the side the milled edge is hidden behind it.
            if (j == Q && Dot(r * V3{ std::cos(an), std::sin(an), 0.0f }, v) <= 0.0f)
                rim.push_back({ m.p[k], Col(br * b * (heads ? 0.86f : 0.75f) + 255 * s, bg * b * (heads ? 0.68f : 0.77f) + 222 * s, bb * b * (heads ? 0.38f : 0.81f) + 164 * s, a) });
        }
    const ImVec2 cs(0.2f, 0.5f);
    const float row = heads ? 0.0f : 0.5f;
    m.Lay(dl, art, ImVec2(0.0f, row), cs, [&](int k) { return base[k]; });
    static const float gold[3] = { 255, 222, 150 }, silver[3] = { 226, 236, 255 };
    // The light the relief answers to is the one it mirrors to you, so it flares as it turns.
    const V3 v = EyeFrom(at), h = Norm(kKey + v);
    const float flare = 1.5f + 1.3f * std::pow(std::max(0.0f, Dot(up * side, h)), 12.0f);
    Carve(dl, m, art, [&](int d) { return ImVec2((d + 1) * cs.x, row); }, cs, Dot(kKey, r * V3{ 1, 0, 0 }) * flare, Dot(kKey, r * V3{ 0, side, 0 }) * flare, heads ? gold : silver, a);
    zonefx::Additive(dl, true);
    m.Lay(dl, 0, ImVec2(0, 0), ImVec2(0, 0), [&](int k) { return sheen[k]; });
    zonefx::Additive(dl, false);
    SoftRim(dl, rim);
}

M3 FaceUp(int v) {
    switch (v) {
        case 2:  return Turn({ 1, 0, 0 },  kPi * 0.5f);
        case 5:  return Turn({ 1, 0, 0 }, -kPi * 0.5f);
        case 3:  return Turn({ 0, 1, 0 }, -kPi * 0.5f);
        case 4:  return Turn({ 0, 1, 0 },  kPi * 0.5f);
        case 6:  return Turn({ 1, 0, 0 },  kPi);
        default: return Turn({ 1, 0, 0 },  0.0f);
    }
}
// The bounces are timed to the hits in the sounds: the coin's at 0.78, 1.46 and 1.66 s,
// the dice's at 0.34, 0.55 and 0.74 s. The dice's result swells for a third of a second.
constexpr float kDieSwell = 0.34f;
constexpr float kDieRoll = 1.12f, kCoinAir = 0.78f, kCoinHop = 0.68f, kTossStep = 0.07f, kTossShow = 1.35f, kTossFade = 0.30f;

} // namespace

namespace dfx {

void TossClear() { g_throw.t = -1.0f; }
bool TossUp() { return g_throw.t >= 0.0f; }

void TossPreload() { for (const char* s : { "fx/toss_coin", "fx/toss_dice", "fx/toss_resin" }) textures::PreloadUIAsync(s); }

void Toss(bool dice, const std::vector<int>& values, bool mine) {
    static uint32_t salt = 77u;
    salt = salt * 1664525u + 1013904223u;
    g_throw = Throw{};
    g_throw.dice = dice; g_throw.mine = mine; g_throw.t = 0.0f;
    g_throw.dir = (Rand(salt, 0) - 0.5f) * 0.9f;
    const int n = std::min<int>((int)values.size(), 10), rows = n > 5 ? 2 : 1, per = (n + rows - 1) / rows;
    for (int i = 0; i < n; ++i) {
        const int row = i / per, in_row = std::min(per, n - row * per), c = i - row * per;
        Piece p;
        p.seed = salt + (uint32_t)i * 7919u; p.value = values[i];
        const float gap = dice ? 3.35f : 3.75f, j = dice && n > 1 ? 0.42f : 0.0f;
        p.x = ((float)c - (float)(in_row - 1) * 0.5f) * gap + (Rand(p.seed, 1) - 0.5f) * j;
        p.y = ((float)row - (float)(rows - 1) * 0.5f) * (dice ? 3.5f : 4.1f) + (Rand(p.seed, 2) - 0.5f) * j * 1.6f;
        p.spin = (Rand(p.seed, 3) - 0.5f) * (dice ? 0.95f : 0.30f);
        p.tilt = (Rand(p.seed, 4) - 0.5f) * 0.36f;
        g_throw.p.push_back(p);
    }
}

void DrawToss(ImDrawList* dl, float cx, float cy, float sh, float dt) {
    Throw& w = g_throw;
    if (w.t < 0.0f) return;
    if (w.t == 0.0f && w.held < 0.6f) {                      // not decoded ahead (TossPreload): a moment for it, not a blank throw
        if (w.held == 0.0f) for (const char* s : { "fx/toss_coin", "fx/toss_dice", "fx/toss_resin" })
            if (w.dice != (s[8] == 'c')) textures::PreloadUIAsync(s, true);
        w.held += std::max(dt, 0.001f);
        if (!(w.dice ? textures::GetUI("fx/toss_dice") && textures::GetUI("fx/toss_resin") : textures::GetUI("fx/toss_coin") != (ImTextureID)0)) return;
        w.held = 1.0f;
    }
    const float was = w.t;
    w.t += dt;
    const int n = (int)w.p.size();
    const float land = (w.dice ? kDieRoll : kCoinAir + kCoinHop + 0.42f) + kTossStep * (float)(n - 1), over = land + kTossShow;
    if (n == 0 || w.t > over + kTossFade) { w.t = -1.0f; return; }
    // Its sounds: the throw, then the result as it is shown. Coins that came up both ways
    // sound both, heads first.
    auto cue = [&](float at, sfx::TossCue c) { if (was <= at && w.t > at) sfx::PlayTossCue(c); };
    cue(0.0f, w.dice ? sfx::TossCue::DiceThrow : sfx::TossCue::CoinThrow);
    if (w.dice) cue(land - kDieSwell, sfx::TossCue::DiceResult);
    else {
        int up = 0;
        for (const Piece& p : w.p) up += p.value != 0;
        if (up > 0) cue(land, sfx::TossCue::CoinHeads);
        if (up < n) cue(land + (up > 0 ? 0.35f : 0.0f), sfx::TossCue::CoinTails);
    }
    const float a = 1.0f - Ease(over, over + kTossFade, w.t);
    const Table t{ ImVec2(cx, cy), sh * (n > 5 ? 0.030f : 0.044f) };
    const float from = w.mine ? 1.0f : -1.0f;                // thrown from its player's side of the table
    const int per = (n + (n > 5)) / (n > 5 ? 2 : 1);
    // The board falls back into the dark behind it.
    const float dark = Ease(0.0f, 0.30f, w.t) * a, wide = (float)per * 2.1f + 5.5f;
    Soft(dl, ImVec2(cx, cy + t.u * 0.6f), wide * t.u, (n > 5 ? 9.5f : 7.0f) * t.u, Col(6, 2, 4, 0.86f * dark));

    std::vector<int> order(n);
    for (int i = 0; i < n; ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](int i, int j) { return w.p[i].y < w.p[j].y; });
    struct Pose { V3 at; M3 r; bool on; };
    std::vector<Pose> pose(n);
    for (int i = 0; i < n; ++i) {
        const Piece& p = w.p[i];
        const float u0 = w.t - kTossStep * (float)i;
        Pose& o = pose[i];
        o.on = u0 > 0.0f;
        if (!o.on) continue;
        if (w.dice) {
            const float u = Clamp01(u0 / kDieRoll), left = 1.0f - u;
            const float an = w.dir + (Rand(p.seed, 5) - 0.5f) * 0.30f;
            const V3 dir{ std::sin(an), -std::cos(an) * from, 0.0f };
            const float dist = 11.0f * std::pow(left, 1.75f);
            // Three bounces, each lower; then it only rolls.
            auto hop = [&](float b0, float b1, float hi) { const float k = (u - b0) / (b1 - b0); return k > 0.0f && k < 1.0f ? hi * 4.0f * k * (1.0f - k) : 0.0f; };
            const float air = (u < 0.30f ? 3.4f * (1.0f - (u / 0.30f) * (u / 0.30f)) : 0.0f) + hop(0.30f, 0.49f, 1.4f) + hop(0.49f, 0.66f, 0.50f) + hop(0.66f, 0.76f, 0.15f);
            // It turns over along its path. The last of it runs out quicker than the
            // sliding does, so it tips flat instead of balancing on an edge.
            const float roll = (kPi * 0.5f) * (7.0f + std::floor(Rand(p.seed, 6) * 2.99f)) * std::pow(left, 1.28f);
            const V3 axis{ -dir.y, dir.x, 0.0f };
            const float rock = u0 > kDieRoll ? 0.055f * std::exp(-(u0 - kDieRoll) * 17.0f) * std::sin((u0 - kDieRoll) * 46.0f) : 0.0f;
            o.r = Turn({ 0, 0, 1 }, p.spin + 2.6f * left * left * (Rand(p.seed, 7) - 0.5f) * 2.0f) * (Turn(axis, -roll + rock) * FaceUp(p.value));
            const V3 z = o.r.r[2];
            const float foot = (1.0f - kRound) * (std::fabs(z.x) + std::fabs(z.y) + std::fabs(z.z)) + kRound;   // its lowest corner touches the table
            o.at = V3{ p.x, p.y, 0.0f } - dir * dist + V3{ 0, 0, foot + air };
        } else {
            const float u = Clamp01(u0 / kCoinAir), v = Clamp01((u0 - kCoinAir) / kCoinHop), after = std::max(0.0f, u0 - kCoinAir - kCoinHop);
            const bool heads = p.value != 0;
            const V3 axis = Norm({ 1.0f, p.tilt * (1.0f - u), 0.0f });
            // It comes down on its other side, bounces, and turns over once more: a turn and
            // a half.
            const float turn = (heads ? 0.0f : kPi) - ((1.0f - v) * 3.0f + (1.0f - u) * (heads ? 7.0f : 8.0f)) * kPi * from;
            const float z = 6.6f * 4.0f * u * (1.0f - u) + (u < 1.0f ? 0.9f * (1.0f - u) : 0.0f) + 3.0f * 4.0f * v * (1.0f - v);
            // One small hop, then it rattles round its rim and lies still.
            const float hop = after > 0.0f && after < 0.20f ? 0.42f * 4.0f * (after / 0.20f) * (1.0f - after / 0.20f) : 0.0f;
            const float wob = after > 0.0f ? 0.24f * std::exp(-after * 8.5f) : 0.0f, wa = after * 30.0f + after * after * 60.0f;
            // Then it is lifted to face you.
            const float show = Ease(0.40f, 0.72f, after);
            M3 r = Turn(axis, turn);
            if (wob > 0.001f) r = Turn({ std::cos(wa), std::sin(wa), 0.0f }, wob) * r;
            r = Turn({ 0, 0, 1 }, p.spin * (1.0f - show)) * r;
            r = Turn({ 1, 0, 0 }, -(kPi * 0.5f - kEyeA) * show * 0.92f + 0.05f * show * std::sin(w.t * 1.9f + i)) * r;
            r = Turn({ 0, 1, 0 }, show * 0.13f * std::sin(w.t * 1.5f + i * 0.8f)) * r;
            o.r = r;
            o.at = { p.x, p.y + from * (3.9f * (1.0f - u) + 1.3f * (1.0f - v)), kCoinT + z + hop + kCoinR * std::sin(wob) + 1.15f * show };
        }
    }
    // Shade first, all of it on the table.
    for (int i : order) {
        const Pose& o = pose[i];
        if (!o.on) continue;
        const float r = w.dice ? 1.62f : kCoinR * 1.18f, lift = std::max(0.0f, o.at.z - (w.dice ? 1.0f : kCoinT));
        const V3 g{ o.at.x - kKey.x / kKey.z * o.at.z * 0.55f, o.at.y - kKey.y / kKey.z * o.at.z * 0.55f, 0.0f };
        const ImVec2 q = Put(t, g);
        const float grow = 1.0f + lift * 0.16f, k = a / (1.0f + lift * 0.55f);
        Soft(dl, q, r * 1.42f * grow * t.u, r * 1.42f * grow * t.u * kEyeS, Col(0, 0, 0, 0.90f * k));
        if (lift < 0.6f) Soft(dl, Put(t, { o.at.x, o.at.y, 0 }), r * 1.02f * t.u, r * 1.02f * t.u * kEyeS, Col(0, 0, 0, 0.75f * (1.0f - lift / 0.6f) * a));
    }
    const float told = Ease(land, land + 0.26f, w.t);
    for (int i : order) {
        const Pose& o = pose[i];
        if (!o.on) continue;
        const float in = Clamp01((w.t - kTossStep * (float)i) / 0.07f) * a;
        if (w.dice) Die(dl, t, o.at, o.r, in, told, w.p[i].seed);
        else        Coin(dl, t, o.at, o.r, in);
    }
    // What it came to.
    if (told > 0.0f) {
        char s[64]; int sum = 0, heads = 0;
        for (const Piece& p : w.p) { sum += p.value; heads += p.value != 0; }
        if (w.dice)      std::snprintf(s, sizeof(s), n > 1 ? "TOTAL  %d" : "ROLLED  %d", sum);
        else if (n == 1) std::snprintf(s, sizeof(s), "%s", heads ? "HEADS" : "TAILS");
        else             std::snprintf(s, sizeof(s), "%d HEADS   %d TAILS", heads, n - heads);
        const float yy = cy + t.u * ((n > 5 ? 5.4f : 3.35f) - 0.5f * (1.0f - told));
        Lettering(dl, fonts::Label ? fonts::Label : ImGui::GetFont(), S(27.0f), ImVec2(cx, yy), 250, 220, 150, told * a, s);
    }
}

// ── Counters ────────────────────────────────────────────────────────────────
// A gold token on the card for each kind of counter it holds, the count on it.
namespace {
struct Mark {
    int con, loc, seq; uint32_t card; uint16_t kind; int n; float x, y, r, born, seen;
    float hit;                                               // since when its count is what it is
    int   was = 0;                                           // the count rolling out of the token, 0 = none
    int   delta = 0; float told = -9.0f, more = -9.0f;       // the "+n" beside it: how many, since when, last added to
};
// Up and back down again in one soft swell, 1 at its height at t = at.
inline float Swell(float t, float at) { return t <= 0.0f ? 0.0f : t / at * std::exp(1.0f - t / at); }
std::vector<Mark> g_marks;
struct Enamel { float r, g, b; int cell; };
Enamel EnamelOf(uint16_t kind) {
    switch (kind & 0xFFF) {
        case 0x015: return {  74, 160, 236, 2 };             // Ice
        case 0x515: return { 236,  92,  28, 3 };             // Blaze
        case 0x001: return {  40, 142, 112, 4 };             // Spell
        default:    return { 158,  26,  42, 4 };
    }
}
} // namespace

void CountersClear() { g_marks.clear(); }

void Counter(int con, int loc, int seq, uint32_t card, uint16_t kind, int n, float x, float y, float r) {
    const float now = (float)ImGui::GetTime();
    for (Mark& m : g_marks)
        if (m.con == con && m.loc == loc && m.seq == seq && m.kind == kind && m.card == card && m.n > 0) {
            if (n != m.n) {
                // Counters often come one at a time in quick succession: they add up in the
                // one "+n", and the token rolls on instead of starting over.
                const int by = n - m.n;
                if (now - m.more < 0.70f && (by > 0) == (m.delta > 0)) m.delta += by;
                else { m.delta = by; m.told = now; }
                m.more = now;
                if (now - m.hit > 0.16f) { m.was = m.n; m.hit = now; }
                m.n = n;
            }
            m.x = x; m.y = y; m.r = r; m.seen = now;
            return;
        }
    Mark m{ con, loc, seq, card, kind, n, x, y, r, now, now, now };
    if (n > 1) { m.delta = n; m.told = m.more = now + 0.20f; }
    g_marks.push_back(m);
}

void DrawCounters(ImDrawList* dl) {
    const float now = (float)ImGui::GetTime();
    for (size_t i = 0; i < g_marks.size();) {
        Mark& m = g_marks[i];
        float a = 1.0f, sc = 1.0f;
        const float gone = now - m.seen;
        if (gone > 0.001f && m.n > 0) {
            // Not drawn this frame: the last one came off, the card left with them, or it
            // is only out of its zone for a moment (an attack), and they wait for it.
            const duel::CardInst* c = duel::FieldCard(m.con, m.loc, m.seq);
            const bool same = c && c->id == m.card;
            bool held = false;
            if (same) for (const auto& k : c->counters) held = held || k.first == m.kind;
            if (held) { ++i; continue; }
            m.n = 0; m.hit = now;
        }
        if (m.n == 0) {
            const float u = (now - m.hit) / 0.30f;
            if (u >= 1.0f) { g_marks.erase(g_marks.begin() + (long)i); continue; }
            a = 1.0f - u; sc = 1.0f + 0.35f * u;
        }
        const float in = now - m.born, h = now - m.hit;
        float drop = 0.0f;
        if (in < 0.42f) {                                     // set down on the card
            const float u = in / 0.42f, e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
            sc *= 1.0f + 0.45f * (1.0f - e); a *= Ease(0.0f, 0.5f, u); drop = -(1.0f - e) * m.r * 0.9f;
        }
        const float flash = m.n > 0 ? (m.was > 0 ? Swell(h, 0.10f) : std::exp(-std::max(0.0f, in - 0.1f) * 5.0f) * a) : 0.0f;
        if (m.n > 0 && m.was > 0) sc *= 1.0f + 0.15f * Swell(h, 0.11f);
        const float r = m.r * sc, x = m.x, y = m.y + drop;
        // How many came or went: it slides out from behind the token, stays to be read, and
        // fades where it stands.
        const float since = now - m.told, last = now - m.more;
        if (m.delta != 0 && m.n > 0 && since > 0.0f && last < 1.25f) {
            char s[12]; std::snprintf(s, sizeof(s), "%+d", m.delta);
            ImFont* f = fonts::Label ? fonts::Label : ImGui::GetFont();
            const float size = std::max(S(12.0f), m.r * 1.12f), wide = f->CalcTextSizeA(size, FLT_MAX, 0.0f, s).x;
            const float u = Clamp01(since / 0.34f), e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
            const bool up = m.delta > 0;
            Lettering(dl, f, size, ImVec2(m.x + (m.r * 1.24f + wide * 0.5f) * e, m.y), 255.0f, up ? 222.0f : 140.0f, up ? 146.0f : 122.0f,
                      Ease(0.15f, 0.75f, u) * (1.0f - Ease(0.80f, 1.25f, last)), s);
        }
        const Enamel en = EnamelOf(m.kind);
        ImTextureID art = textures::GetUIScaled("fx/counter_token", (int)(m.r * 3.0f));   // one size of it, however it swells
        Soft(dl, ImVec2(x, y + r * 0.22f), r * 1.55f, r * 1.55f, Col(0, 0, 0, 0.80f * a));
        if (flash > 0.02f) {
            zonefx::Additive(dl, true);
            Soft(dl, ImVec2(x, y), m.r * 2.9f, m.r * 2.9f, Col(en.r, en.g, en.b, 0.60f * flash * a));
            zonefx::Additive(dl, false);
        }
        if (art) {
            auto cell = [&](int c, float k, ImU32 col) {
                dl->AddImage(art, ImVec2(x - r * k, y - r * k), ImVec2(x + r * k, y + r * k), ImVec2(c * 0.2f + 0.001f, 0.0f), ImVec2((c + 1) * 0.2f - 0.001f, 1.0f), col);
            };
            cell(1, 1.0f, Col(en.r, en.g, en.b, a));
            cell(en.cell, 1.0f, Col(255, 255, 255, 0.34f * a));
            cell(0, 1.0f, Col(255, 255, 255, a));
            if (flash > 0.02f) { zonefx::Additive(dl, true); cell(0, 1.0f, Col(255, 236, 190, 0.45f * flash * a)); zonefx::Additive(dl, false); }
        }
        if (m.n > 0) {
            // The count turns over like a wheel: the old number out one side, the new one in
            // at the other.
            ImFont* f = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
            const float u = m.was > 0 ? Ease(0.0f, 1.0f, h / 0.26f) : 1.0f, way = m.n > m.was ? 1.0f : -1.0f;
            auto count = [&](int n, float off, float k) {
                char s[12]; std::snprintf(s, sizeof(s), "%d", n);
                Lettering(dl, f, m.r * (n > 99 ? 0.80f : (n > 9 ? 1.02f : 1.24f)), ImVec2(x, y + off * r), 255, 244, 214, a * k, s, sc * (1.0f - 0.35f * std::fabs(off)));
            };
            if (u < 1.0f) count(m.was, -way * 0.74f * u, 1.0f - Ease(0.12f, 0.80f, u));
            count(m.n, way * 0.74f * (1.0f - u), u < 1.0f ? Ease(0.20f, 0.88f, u) : 1.0f);
        }
        ++i;
    }
}

// ── The battle log's light ──────────────────────────────────────────────────
// Whatever a line of the log is about, lit where it is now.
namespace {
struct Lit { ImVec2 q[4]; float k, hit; };
std::vector<Lit> g_lit;

// Light standing off a quad's four sides, round at the corners: `out` px wide outside,
// `in` px inside.
void QuadGlow(ImDrawList* dl, const ImVec2 q[4], float in, float out, ImU32 col) {
    const int a0 = (int)(col >> IM_COL32_A_SHIFT);
    if (a0 < 1) return;
    float area = 0.0f;
    ImVec2 nm[4];
    for (int i = 0; i < 4; ++i) { const ImVec2 &a = q[i], &b = q[(i + 1) & 3]; area += a.x * b.y - b.x * a.y; }
    for (int i = 0; i < 4; ++i) {
        const ImVec2 d(q[(i + 1) & 3].x - q[i].x, q[(i + 1) & 3].y - q[i].y);
        const float l = std::max(0.01f, std::sqrt(d.x * d.x + d.y * d.y)) * (area < 0.0f ? -1.0f : 1.0f);
        nm[i] = ImVec2(d.y / l, -d.x / l);
    }
    const int E = 8, N = 4 * E, R = 10;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * (R - 1) * 6, N * R);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int g = 0; g < R; ++g) {
        const float t = (float)(g - 1) / (R - 2), f = g == 0 ? 0.0f : (1.0f - t) * (1.0f - t);
        const ImU32 cc = (col & ~IM_COL32_A_MASK) | ((ImU32)(int)(a0 * f) << IM_COL32_A_SHIFT);
        for (int i = 0; i < 4; ++i) {
            const ImVec2 &a = nm[(i + 3) & 3], &b = nm[i];
            for (int e = 0; e < E; ++e) {
                const float m = (float)e / (E - 1);
                ImVec2 n(a.x + (b.x - a.x) * m, a.y + (b.y - a.y) * m);
                const float l = std::max(0.01f, std::sqrt(n.x * n.x + n.y * n.y));
                const ImVec2 p = g == 0 ? ImVec2(q[i].x - (a.x + b.x) * in, q[i].y - (a.y + b.y) * in)
                                        : ImVec2(q[i].x + n.x / l * out * t, q[i].y + n.y / l * out * t);
                dl->PrimWriteVtx(p, uv, cc);
            }
        }
    }
    for (int g = 0; g + 1 < R; ++g)
        for (int i = 0; i < N; ++i) {
            const unsigned int a = v0 + (unsigned)(g * N + i), b = v0 + (unsigned)(g * N + (i + 1) % N);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + N));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + N)); dl->PrimWriteIdx((ImDrawIdx)(a + N));
        }
}
} // namespace

void LogLight(const ImVec2 q[4], float k, float hit) {
    Lit l; for (int i = 0; i < 4; ++i) l.q[i] = q[i];
    l.k = k; l.hit = hit;
    g_lit.push_back(l);
}

void DrawLogLights(ImDrawList* dl) {
    const float now = (float)ImGui::GetTime();
    for (const Lit& l : g_lit) {
        const ImVec2* q = l.q;
        const float dx = q[1].x - q[0].x, dy = q[1].y - q[0].y, ex = q[3].x - q[0].x, ey = q[3].y - q[0].y;
        const float w = std::min(std::sqrt(dx * dx + dy * dy), std::sqrt(ex * ex + ey * ey));
        const float k = l.k * (0.93f + 0.07f * std::sin(now * 3.2f)), hit = Swell(l.hit, 0.09f);
        zonefx::Additive(dl, true);
        dl->AddConvexPolyFilled(q, 4, Col(255, 178, 84, (0.09f + 0.24f * hit) * k));
        QuadGlow(dl, q, w * 0.10f, w * (0.40f + 0.12f * hit), Col(255, 150, 44, 0.62f * k));
        QuadGlow(dl, q, w * 0.03f, w * 0.13f, Col(255, 206, 120, 0.80f * k));
        zonefx::Additive(dl, false);
        dl->AddPolyline(q, 4, Col(255, 230, 168, 0.95f * k), ImDrawFlags_Closed, std::max(1.5f, S(1.8f)));
    }
    g_lit.clear();
}

} // namespace dfx
} // namespace kaidan
