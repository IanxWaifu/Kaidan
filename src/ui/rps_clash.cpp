// ─────────────────────────────────────────────────────────────────────────────
// rps_clash.cpp  —  "The Clash", the rock-paper-scissors reveal (see the header)
// ─────────────────────────────────────────────────────────────────────────────
//
// Drawn entirely through the ImGui draw list — textured quads for the card art,
// vertex-coloured fans for light — so it renders the same on D3D11, Vulkan and
// OpenGL with no shader or asset of its own.
//
// ── The timeline (seconds from the reveal arriving) ──────────────────────────
//
//   0.00 - 0.26  approach   both cards slide in face-down from their own sides
//   0.20 - 0.46  flip       turn about the spine (the far edge shortens) and
//                           open on the throw; a metal sheen crosses each card
//                           and its rune ring flares
//   0.46 - 0.58  wind-up    both draw back and coil — the anticipation
//   0.58 - 0.66  strike     stretch and accelerate into each other, trailing an
//                           after-image; edges meet at 0.66
//   0.66 - 0.70  hit stop   40 ms frozen on the contact flash, both squashed
//   0.70 -       the branch:
//     win   the winner drives through, the loser is knocked aside and finished
//           (Shatter / Sever / Seal); the winner's gold border traces itself
//           in, catches at 1.26 as the verdict lands, and a foil glint crosses
//           it. End pose at 1.60.
//     tie   Deadlock: the two lock and grind, then repel each other back to
//           their slots, flipping face-down on the way. End pose at 1.50.
//
// The host holds Reveal for 1.8 s (rps.cpp), so a guest a few frames behind
// still finishes the whole animation before the winner's choice appears.
#include "ui/rps_clash.hpp"
#include "ui/rps.hpp"
#include "ui/theme.hpp"

#include <cmath>
#include <cstring>
#include <cfloat>

namespace kaidan::rps::clash {

using theme::S;

namespace {

constexpr float kPi = 3.14159265f;

// ── The timeline ─────────────────────────────────────────────────────────────
constexpr float kApp   = 0.26f;
constexpr float kFlip0 = 0.20f, kFlip1 = 0.46f;
constexpr float kWind0 = 0.46f, kWind1 = 0.58f;
constexpr float kHit   = 0.66f;
constexpr float kStop  = 0.04f;                 // the hit stop
constexpr float kGo    = kHit + kStop;          // motion resumes
constexpr float kWinEnd = kGo + 0.90f;          // 1.60
constexpr float kTieEnd = kGo + 0.80f;          // 1.50

// The rune circle behind each hand, as a fraction of the card (measured off the
// art: the ring sits just above centre).
constexpr float kRingU = 0.5f, kRingV = 0.40f;

// How strongly the flip foreshortens: at edge-on the far edge is drawn about
// 14% shorter and the near one 19% taller.
constexpr float kTilt = 0.16f;

// ── Easing ───────────────────────────────────────────────────────────────────
float Clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
float Seg(float t, float a, float b) { return Clamp01((t - a) / (b - a)); }
float Smooth(float x) { x = Clamp01(x); return x * x * (3.0f - 2.0f * x); }
float OutCubic(float x) { x = 1.0f - Clamp01(x); return 1.0f - x * x * x; }
float InCubic(float x) { x = Clamp01(x); return x * x * x; }
float InOutCubic(float x) {
    x = Clamp01(x);
    return x < 0.5f ? 4.0f * x * x * x : 1.0f - std::pow(-2.0f * x + 2.0f, 3.0f) * 0.5f;
}
float OutExpo(float x) { x = Clamp01(x); return x >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * x); }
// A damped spring from 0 to 1: overshoots once and settles — the momentum.
float Spring(float k, float w, float z) {
    if (k <= 0.0f) return 0.0f;
    return 1.0f - std::exp(-z * k) * std::cos(w * k);
}
float Lerp(float a, float b, float t) { return a + (b - a) * t; }

// ── Deterministic noise ──────────────────────────────────────────────────────
float Rand(uint32_t seed, uint32_t i) {
    uint32_t h = seed ^ (i * 0x9E3779B9u);
    h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / (float)0x1000000;
}

// ── Colour ───────────────────────────────────────────────────────────────────
ImU32 Col(int r, int g, int b, float a) {
    const int ai = (int)(Clamp01(a) * 255.0f + 0.5f);
    return IM_COL32(r, g, b, ai);
}
ImU32 GoldHi(float a) { return theme::U32(theme::HEX_DP_GOLD_HI, Clamp01(a)); }
ImU32 Gold(float a)   { return theme::U32(theme::HEX_DP_GOLD,    Clamp01(a)); }
ImU32 Fade(ImU32 c)   { return c & ~IM_COL32_A_MASK; }

ImVec2 Add(ImVec2 a, ImVec2 b) { return ImVec2(a.x + b.x, a.y + b.y); }
ImVec2 Sub(ImVec2 a, ImVec2 b) { return ImVec2(a.x - b.x, a.y - b.y); }
ImVec2 Mul(ImVec2 a, float s)  { return ImVec2(a.x * s, a.y * s); }
ImVec2 LerpV(ImVec2 a, ImVec2 b, float t) { return ImVec2(Lerp(a.x, b.x, t), Lerp(a.y, b.y, t)); }
float  Len(ImVec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
ImVec2 Norm(ImVec2 a) { const float l = Len(a); return l > 1e-5f ? Mul(a, 1.0f / l) : ImVec2(1, 0); }
ImVec2 Rot(ImVec2 a, float r) {
    const float c = std::cos(r), s = std::sin(r);
    return ImVec2(a.x * c - a.y * s, a.x * s + a.y * c);
}

// ── Primitives ───────────────────────────────────────────────────────────────
// A convex fan with a colour per vertex, through the font atlas's white pixel.
void ColFan(ImDrawList* dl, const ImVec2* p, const ImU32* col, int n) {
    if (n < 3) return;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((n - 2) * 3, n);
    const unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) dl->PrimWriteVtx(p[i], uv, col[i]);
    for (int i = 1; i < n - 1; ++i) {
        dl->PrimWriteIdx((ImDrawIdx)base);
        dl->PrimWriteIdx((ImDrawIdx)(base + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + i + 1));
    }
}

// A soft radial glow: `col` at the centre, nothing at the rim. A ring halfway
// out carries a third of the centre's strength, so it falls off like a curve —
// smoke and dust read as haze, with no cone-shaped core or visible edge.
void Glow(ImDrawList* dl, ImVec2 c, float rx, float ry, ImU32 col) {
    if (rx < 0.5f || ry < 0.5f || (col & IM_COL32_A_MASK) == 0) return;
    constexpr int N = 24;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImU32 mid = Fade(col) | ((ImU32)((float)((col >> IM_COL32_A_SHIFT) & 0xFF) * 0.34f) << IM_COL32_A_SHIFT);
    dl->PrimReserve(N * 9, 1 + N * 2);
    const unsigned base = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, col);
    for (int i = 0; i < N; ++i) {
        const float a = (float)i / N * 2.0f * kPi;
        const float cs = std::cos(a), sn = std::sin(a);
        dl->PrimWriteVtx(ImVec2(c.x + cs * rx * 0.5f, c.y + sn * ry * 0.5f), uv, mid);
        dl->PrimWriteVtx(ImVec2(c.x + cs * rx, c.y + sn * ry), uv, Fade(col));
    }
    for (int i = 0; i < N; ++i) {
        const unsigned m0 = base + 1 + i * 2, m1 = base + 1 + ((i + 1) % N) * 2;
        dl->PrimWriteIdx((ImDrawIdx)base); dl->PrimWriteIdx((ImDrawIdx)m0); dl->PrimWriteIdx((ImDrawIdx)m1);
        dl->PrimWriteIdx((ImDrawIdx)m0); dl->PrimWriteIdx((ImDrawIdx)(m0 + 1)); dl->PrimWriteIdx((ImDrawIdx)(m1 + 1));
        dl->PrimWriteIdx((ImDrawIdx)m0); dl->PrimWriteIdx((ImDrawIdx)(m1 + 1)); dl->PrimWriteIdx((ImDrawIdx)m1);
    }
}

// A line of light, `hw` to either side, fading to nothing at its edges. The
// colour can differ at each end, which is how a trail tapers.
void LineGlow(ImDrawList* dl, ImVec2 a, ImVec2 b, float hw, ImU32 ca, ImU32 cb) {
    const ImVec2 d = Norm(Sub(b, a));
    const ImVec2 n(-d.y * hw, d.x * hw);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(12, 6);
    const unsigned i0 = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(Add(a, n), uv, Fade(ca));
    dl->PrimWriteVtx(a, uv, ca);
    dl->PrimWriteVtx(Sub(a, n), uv, Fade(ca));
    dl->PrimWriteVtx(Add(b, n), uv, Fade(cb));
    dl->PrimWriteVtx(b, uv, cb);
    dl->PrimWriteVtx(Sub(b, n), uv, Fade(cb));
    const unsigned tri[12] = { 0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4 };
    for (unsigned t : tri) dl->PrimWriteIdx((ImDrawIdx)(i0 + t));
}
// The same, brightest in the middle and gone at both ends.
void Streak(ImDrawList* dl, ImVec2 a, ImVec2 b, float hw, ImU32 col) {
    const ImVec2 m = LerpV(a, b, 0.5f);
    LineGlow(dl, a, m, hw, Fade(col), col);
    LineGlow(dl, m, b, hw, col, Fade(col));
}

// Keep the part of a convex polygon where a*x + b*y + c >= 0.
int ClipHalf(const ImVec2* in, int n, float a, float b, float c, ImVec2* out) {
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const ImVec2 p = in[i], q = in[(i + 1) % n];
        const float dp = a * p.x + b * p.y + c, dq = a * q.x + b * q.y + c;
        if (dp >= 0.0f) out[m++] = p;
        if ((dp >= 0.0f) != (dq >= 0.0f)) {
            const float t = dp / (dp - dq);
            out[m++] = LerpV(p, q, t);
        }
    }
    return m;
}

// ── A card in motion ─────────────────────────────────────────────────────────
// A card is its centre, half size, a horizontal squash (the flip), a scale, a
// rotation, and for paper's flutter a sideways wave down its height. `tilt` is
// the flip's depth: the edge turning away is drawn smaller and the near one
// larger, a projective map, so straight lines on the art stay straight. Map
// takes a point on the art (u, v in 0..1) to the screen.
struct Card {
    ImVec2 c;
    float  hw = 0, hh = 0;
    float  sx = 1, s = 1, rot = 0;
    float  tilt = 0;
    float  flut = 0, flut_ph = 0;
    ImVec2 Local(float lx, float ly) const {
        return Add(c, Rot(ImVec2(lx, ly), rot));
    }
    ImVec2 Map(float u, float v) const {
        const float n = (u - 0.5f) * 2.0f;
        const float p = 1.0f / (1.0f + tilt * n);
        float lx = n * hw * sx * s * p;
        const float ly = (v - 0.5f) * 2.0f * hh * s * p;
        if (flut != 0.0f) lx += flut * std::sin(flut_ph + v * 3.6f) * (0.35f + 1.3f * std::fabs(v - 0.5f));
        return Local(lx, ly);
    }
    ImVec2 Map(ImVec2 uv) const { return Map(uv.x, uv.y); }
};

// The whole card, as a strip of rows so paper's flutter bends it — and of
// columns too while it is tilted, so the art foreshortens without a seam down
// the diagonal. Between `fade0` and `fade1` (in v) it thins away to nothing:
// the sealed card dissolving into the smoke it sinks in.
void DrawCard(ImDrawList* dl, ImTextureID tex, const Card& k, ImU32 tint,
              float fade0 = 2.0f, float fade1 = 3.0f) {
    if ((tint & IM_COL32_A_MASK) == 0) return;
    const int R = (fade0 < 1.0f) ? 12 : 6;
    const int C = (k.tilt != 0.0f) ? 6 : 1;
    if (!tex) {
        // Art still loading: a dark plate with a thin gold edge, never a hole.
        const ImVec2 q[4] = { k.Map(0, 0), k.Map(1, 0), k.Map(1, 1), k.Map(0, 1) };
        const float a = (float)((tint >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
        dl->AddQuadFilled(q[0], q[1], q[2], q[3], Col(14, 10, 12, a));
        dl->AddQuad(q[0], q[1], q[2], q[3], Gold(0.5f * a), S(1.0f));
        return;
    }
    const float ta = (float)((tint >> IM_COL32_A_SHIFT) & 0xFF);
    dl->PushTexture(ImTextureRef(tex));
    dl->PrimReserve(R * C * 6, (R + 1) * (C + 1));
    const unsigned base = dl->_VtxCurrentIdx;
    for (int r = 0; r <= R; ++r) {
        const float v = (float)r / R;
        const ImU32 col = (tint & ~IM_COL32_A_MASK)
                        | ((ImU32)(ta * (1.0f - Seg(v, fade0, fade1)) + 0.5f) << IM_COL32_A_SHIFT);
        for (int q = 0; q <= C; ++q) {
            const float u = (float)q / C;
            dl->PrimWriteVtx(k.Map(u, v), ImVec2(u, v), col);
        }
    }
    for (int r = 0; r < R; ++r) {
        for (int q = 0; q < C; ++q) {
            const unsigned a = base + r * (C + 1) + q, d = a + (C + 1);
            dl->PrimWriteIdx((ImDrawIdx)a);       dl->PrimWriteIdx((ImDrawIdx)(a + 1));
            dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)a);
            dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
    }
    dl->PopTexture();
}

// A piece of the card's art (a convex polygon in u,v), moved as a rigid body:
// turned by `rot` about its own centroid, then shifted by `off` on screen.
// `depth` drops a dark copy below it first, so a loose piece reads as a slab
// lying over whatever is behind it rather than a flat cut-out.
void DrawPiece(ImDrawList* dl, ImTextureID tex, const Card& k, const ImVec2* uv, int n,
               float rot, ImVec2 off, ImU32 tint, float edge_a, float depth = 0.0f) {
    if (n < 3) return;
    if (n > 16) n = 16;
    ImVec2 cu(0, 0);
    for (int i = 0; i < n; ++i) cu = Add(cu, uv[i]);
    cu = Mul(cu, 1.0f / n);
    const ImVec2 pc = k.Map(cu);
    ImVec2 pos[16];
    for (int i = 0; i < n; ++i)
        pos[i] = Add(Add(pc, Rot(Sub(k.Map(uv[i]), pc), rot)), off);
    if (depth > 0.0f) {
        ImVec2 sh[16];
        for (int i = 0; i < n; ++i) sh[i] = Add(pos[i], ImVec2(depth * 0.5f, depth));
        dl->AddConvexPolyFilled(sh, n, Col(4, 1, 2, 0.55f * edge_a));
    }
    if (tex) {
        dl->PushTexture(ImTextureRef(tex));
        dl->PrimReserve(n * 3, n + 1);
        const unsigned base = dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(Add(pc, off), cu, tint);
        for (int i = 0; i < n; ++i) dl->PrimWriteVtx(pos[i], uv[i], tint);
        for (int i = 0; i < n; ++i) {
            dl->PrimWriteIdx((ImDrawIdx)base);
            dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
            dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % n));
        }
        dl->PopTexture();
    }
    // A dark anti-aliased rim hides the stair-steps a raw triangle edge leaves.
    if (edge_a > 0.0f) dl->AddPolyline(pos, n, Col(10, 4, 6, edge_a), ImDrawFlags_Closed, S(1.0f));
}

// A band of light crossing a card diagonally, clipped to the card. `pos` runs
// from before the card to past it; the band is linear in u + 0.6v so the light
// falls across the art the way a reflection crosses a tilted plate.
void SheenOn(ImDrawList* dl, const Card& k, float pos, float width, ImU32 col) {
    if ((col & IM_COL32_A_MASK) == 0) return;
    const float in = 0.015f;
    const ImVec2 sq[4] = { {in, in}, {1 - in, in}, {1 - in, 1 - in}, {in, 1 - in} };
    const float a = (float)((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    for (int half = 0; half < 2; ++half) {
        const float lo = half ? pos : pos - width, hi = half ? pos + width : pos;
        ImVec2 t1[12], t2[12];
        int n = ClipHalf(sq, 4, 1.0f, 0.6f, -lo, t1);      // u + .6v >= lo
        n = ClipHalf(t1, n, -1.0f, -0.6f, hi, t2);          // u + .6v <= hi
        if (n < 3) continue;
        ImVec2 p[12]; ImU32 c[12];
        for (int i = 0; i < n; ++i) {
            const float kk = t2[i].x + 0.6f * t2[i].y;
            const float f = half ? (hi - kk) / width : (kk - lo) / width;
            p[i] = k.Map(t2[i]);
            c[i] = (Fade(col)) | ((ImU32)(Clamp01(f) * a * 255.0f) << IM_COL32_A_SHIFT);
        }
        ColFan(dl, p, c, n);
    }
}

// The flip's metal: a sheen crossing the card and, while it is edge-on, a
// bright glint down its spine.
void FlipLight(ImDrawList* dl, const Card& k, float u, float alpha) {
    if (u <= 0.0f || u >= 1.0f) return;
    SheenOn(dl, k, -0.35f + 2.3f * u, 0.28f, Col(244, 240, 236, 0.55f * std::sin(kPi * u) * alpha));
    if (k.sx < 0.35f) {
        const float g = (1.0f - k.sx / 0.35f) * alpha;
        Streak(dl, k.Map(0.5f, -0.04f), k.Map(0.5f, 1.04f), S(5.0f), Col(250, 246, 240, 0.75f * g));
    }
}

// A partial trace of a closed path from its first point, both ways at once:
// the gold border lighting itself in from the top centre.
void TraceBoth(ImDrawList* dl, const ImVec2* pts, int n, float p, ImU32 col, float th) {
    if (p <= 0.0f) return;
    float len[16]; len[0] = 0.0f;
    for (int i = 1; i < n; ++i) len[i] = len[i - 1] + Len(Sub(pts[i], pts[i - 1]));
    const float L = len[n - 1], half = Clamp01(p) * L * 0.5f;
    if (p >= 1.0f) { dl->AddPolyline(pts, n - 1, col, ImDrawFlags_Closed, th); return; }
    ImVec2 out[18];
    for (int dir = 0; dir < 2; ++dir) {
        int m = 0;
        if (dir == 0) {
            out[m++] = pts[0];
            for (int i = 1; i < n; ++i) {
                if (len[i] >= half) {
                    const float t = (half - len[i - 1]) / (len[i] - len[i - 1]);
                    out[m++] = LerpV(pts[i - 1], pts[i], t); break;
                }
                out[m++] = pts[i];
            }
        } else {
            out[m++] = pts[n - 1];
            for (int i = n - 2; i >= 0; --i) {
                const float from_end = L - len[i];
                if (from_end >= half) {
                    const float t = (half - (L - len[i + 1])) / (len[i + 1] - len[i]);
                    out[m++] = LerpV(pts[i + 1], pts[i], t); break;
                }
                out[m++] = pts[i];
            }
        }
        if (m >= 2) dl->AddPolyline(out, m, col, ImDrawFlags_None, th);
    }
}

// The winner's frame: a chamfered outline just outside the card, starting and
// ending at the top centre so TraceBoth can draw it in from there.
int BorderPath(const Card& k, ImVec2* out) {
    const float e = S(3.0f), ch = S(8.0f);
    const float W = k.hw * k.s + e, H = k.hh * k.s + e;
    const ImVec2 l[10] = {
        {0, -H}, {W - ch, -H}, {W, -H + ch}, {W, H - ch}, {W - ch, H},
        {-W + ch, H}, {-W, H - ch}, {-W, -H + ch}, {-W + ch, -H}, {0, -H} };
    for (int i = 0; i < 10; ++i) out[i] = k.Local(l[i].x, l[i].y);
    return 10;
}

// Small sparks: thrown from `o` (spread up and down `spread`), ballistic, brief.
void Sparks(ImDrawList* dl, ImVec2 o, float spread, float k, int n, uint32_t seed,
            float speed, bool crimson_mix, float alpha) {
    if (k < 0.0f) return;
    const float g = S(900.0f);
    for (int i = 0; i < n; ++i) {
        const float d = 0.05f * Rand(seed, i * 11 + 1);
        const float life = 0.28f + 0.30f * Rand(seed, i * 11 + 2);
        const float kk = k - d;
        if (kk < 0.0f || kk > life) continue;
        const float ang = -kPi * 0.5f + (Rand(seed, i * 11 + 3) - 0.5f) * 2.6f;
        const float v = speed * (0.45f + Rand(seed, i * 11 + 4));
        const ImVec2 p0(o.x, o.y + (Rand(seed, i * 11 + 5) - 0.5f) * 2.0f * spread);
        const ImVec2 p(p0.x + std::cos(ang) * v * kk, p0.y + std::sin(ang) * v * kk + 0.5f * g * kk * kk);
        const float f = (1.0f - kk / life) * alpha;
        const bool red = crimson_mix && Rand(seed, i * 11 + 6) < 0.45f;
        const float r = S(1.0f + 1.0f * Rand(seed, i * 11 + 7));
        Glow(dl, p, r * 3.5f, r * 3.5f, red ? Col(200, 24, 40, 0.30f * f) : Col(240, 236, 230, 0.22f * f));
        dl->AddCircleFilled(p, r, red ? Col(255, 90, 100, f) : Col(255, 252, 246, f), 8);
    }
}

// Soft drifting motes: stone dust, smoke. `col` sets the shade.
void Motes(ImDrawList* dl, ImVec2 o, float spread_x, float spread_y, float k, int n,
           uint32_t seed, float rise, float r0, float r1, float dur, int cr, int cg, int cb,
           float alpha, float stagger = 0.10f) {
    for (int i = 0; i < n; ++i) {
        const float d = stagger * Rand(seed, i * 13 + 1);
        const float u = Seg(k, d, d + dur * (0.7f + 0.3f * Rand(seed, i * 13 + 2)));
        if (u <= 0.0f || u >= 1.0f) continue;
        const float sx = (Rand(seed, i * 13 + 3) - 0.5f) * 2.0f;
        const float sy = (Rand(seed, i * 13 + 4) - 0.5f) * 2.0f;
        const float e = OutCubic(u);
        const ImVec2 p(o.x + sx * spread_x * (0.4f + 0.6f * e),
                       o.y + sy * spread_y - rise * e * (0.6f + 0.4f * Rand(seed, i * 13 + 5)));
        const float r = Lerp(r0, r1, e);
        Glow(dl, p, r, r * 0.85f, Col(cr, cg, cb, alpha * std::sin(kPi * u)));
    }
}

// Angular chips knocked loose at `o`: thrown up and towards `bias` (-1 left,
// +1 right, 0 either way), tumbling, and brought down by gravity. `stagger`
// spreads their release, for something being ground rather than struck.
void Chips(ImDrawList* dl, ImVec2 o, float spread, float k, int n, uint32_t seed,
           float bias, float speed, float stagger, float alpha) {
    const float g = S(1500.0f);
    for (int i = 0; i < n; ++i) {
        const float d = stagger * Rand(seed, i * 17 + 1);
        const float life = 0.30f + 0.26f * Rand(seed, i * 17 + 2);
        const float kk = k - d;
        if (kk < 0.0f || kk > life) continue;
        const float ang = -kPi * 0.5f + (Rand(seed, i * 17 + 3) - 0.5f) * 2.2f + bias * 0.8f;
        const float v = speed * (0.40f + Rand(seed, i * 17 + 4));
        const ImVec2 p0(o.x, o.y + (Rand(seed, i * 17 + 5) - 0.5f) * 2.0f * spread);
        const ImVec2 p(p0.x + std::cos(ang) * v * kk, p0.y + std::sin(ang) * v * kk + 0.5f * g * kk * kk);
        const float u = kk / life;
        const float f = (1.0f - u * u) * alpha;
        const float sz = S(1.6f + 2.4f * Rand(seed, i * 17 + 6));
        const float spin = Rand(seed, i * 17 + 7) * 6.28f + (Rand(seed, i * 17 + 8) - 0.5f) * 34.0f * kk;
        const ImVec2 a(p.x + std::cos(spin) * sz, p.y + std::sin(spin) * sz);
        const ImVec2 b(p.x + std::cos(spin + 2.2f) * sz * 0.8f, p.y + std::sin(spin + 2.2f) * sz * 0.8f);
        const ImVec2 c(p.x + std::cos(spin + 4.3f) * sz * 0.9f, p.y + std::sin(spin + 4.3f) * sz * 0.9f);
        const bool light = Rand(seed, i * 17 + 9) < 0.4f;
        dl->AddTriangleFilled(a, b, c, light ? Col(206, 198, 192, f) : Col(92, 80, 84, f));
    }
}

// The flare of a card's rune ring as its face lands.
void RuneFlare(ImDrawList* dl, const Card& k, float a) {
    if (a <= 0.0f) return;
    const ImVec2 c = k.Map(kRingU, kRingV);
    Glow(dl, c, k.hw * k.s * 0.85f * k.sx, k.hw * k.s * 0.85f, Col(205, 18, 36, 0.30f * a));
}

// ── Shatter ──────────────────────────────────────────────────────────────────
// Cracks fan out from the impact point on the struck edge. Each one runs to a
// kink — at its own distance, so the ring of cross breaks between the kinks is
// ragged, not a circle — and leaves it in a slightly different direction, the
// way a fracture wanders through stone. Inner pieces are the triangles between
// the blow and two kinks; outer pieces are the square clipped by the chord and
// the two outer cracks. All of it is half-plane clipping, so every piece is
// convex and together they tile the art exactly: no gaps, no slivers lost.
struct Shatter {
    ImVec2 o;                 // impact point, on the struck edge
    int    rays = 0;
    ImVec2 dir[7];            // from the blow; the first and last run along the edge
    ImVec2 kink[7];           // where each crack turns
    ImVec2 out[7];            // and the way it goes on from there
};
// Where a ray from a point inside the unit square leaves it.
float RayReach(ImVec2 o, ImVec2 d) {
    float t = 4.0f;
    if (d.x > 1e-5f)  t = std::fmin(t, (1.0f - o.x) / d.x);
    if (d.x < -1e-5f) t = std::fmin(t, (0.0f - o.x) / d.x);
    if (d.y > 1e-5f)  t = std::fmin(t, (1.0f - o.y) / d.y);
    if (d.y < -1e-5f) t = std::fmin(t, (0.0f - o.y) / d.y);
    return t;
}
Shatter MakeShatter(int loser, uint32_t seed) {
    Shatter s;
    const bool left = (loser == 0);                // struck on its right edge
    const float in = left ? -1.0f : 1.0f;          // x of "into the card"
    s.o = ImVec2(left ? 1.0f : 0.0f, 0.40f + 0.08f * Rand(seed, 91));
    // Angles off the inward normal: -90 degrees is up the edge, +90 down it.
    const float ang[5] = { -1.05f, -0.50f, 0.02f, 0.52f, 1.04f };
    s.rays = 7;
    for (int i = 0; i < 7; ++i) {
        const bool edge = (i == 0 || i == 6);
        const float a = (i == 0) ? -kPi * 0.5f : (i == 6) ? kPi * 0.5f
                      : ang[i - 1] + (Rand(seed, 100 + i) - 0.5f) * 0.18f;
        s.dir[i] = ImVec2(edge ? 0.0f : in * std::cos(a), std::sin(a));
        const float reach = RayReach(s.o, s.dir[i]);
        const float rad = std::fmin(reach * 0.70f, 0.17f + 0.25f * Rand(seed, 120 + i));
        s.kink[i] = Add(s.o, Mul(s.dir[i], rad));
        // Small enough that neighbouring cracks never cross on their way out.
        const float b = edge ? a : a + (Rand(seed, 130 + i) - 0.5f) * 0.26f;
        s.out[i] = ImVec2(edge ? 0.0f : in * std::cos(b), std::sin(b));
    }
    return s;
}
// Keep the side of the line through `p` along `d` that `q` is on.
int ClipSide(const ImVec2* in, int n, ImVec2 p, ImVec2 d, ImVec2 q, ImVec2* out) {
    ImVec2 nn(-d.y, d.x);
    if (nn.x * (q.x - p.x) + nn.y * (q.y - p.y) < 0.0f) nn = Mul(nn, -1.0f);
    return ClipHalf(in, n, nn.x, nn.y, -(nn.x * p.x + nn.y * p.y), out);
}
// A piece of wedge w: part 0 = the inner (near the blow), 1 = the outer.
int ShatterPiece(const Shatter& s, int w, int part, ImVec2* out) {
    const ImVec2 sq[4] = { {0, 0}, {1, 0}, {1, 1}, {0, 1} };
    const ImVec2 p1 = s.kink[w], p2 = s.kink[w + 1];
    const ImVec2 chord = Sub(p2, p1);
    ImVec2 a[16], b[16];
    int n;
    if (part == 0) {
        n = ClipSide(sq, 4, s.o, s.dir[w], p2, a);
        n = ClipSide(a, n, s.o, s.dir[w + 1], p1, b);
        return ClipSide(b, n, p1, chord, s.o, out);
    }
    n = ClipSide(sq, 4, p1, s.out[w], p2, a);
    n = ClipSide(a, n, p2, s.out[w + 1], p1, b);
    // The far side of the chord: mirror the blow through it.
    const ImVec2 beyond = Add(p1, Sub(p1, s.o));
    return ClipSide(b, n, p1, chord, beyond, out);
}

// ── Sever ────────────────────────────────────────────────────────────────────
// The slash runs from the winner's side, high, down across to the far side.
void SeverLine(int loser, ImVec2* a, ImVec2* b) {
    if (loser == 0) { *a = ImVec2(1.08f, 0.16f); *b = ImVec2(-0.08f, 0.84f); }
    else            { *a = ImVec2(-0.08f, 0.16f); *b = ImVec2(1.08f, 0.84f); }
}

} // namespace

// ── Public ───────────────────────────────────────────────────────────────────
float Total(int t0, int t1) {
    return (Beats(t0, t1) == 0) ? kTieEnd : kWinEnd;
}

Verdict VerdictAt(int t0, int t1, float t) {
    Verdict v;
    if (t0 < 0 || t1 < 0) return v;
    if (Beats(t0, t1) == 0) {
        const float t_in = kGo + 0.36f;              // as the two repel
        if (t < t_in) return v;
        v.show  = true;
        v.alpha = Seg(t, t_in, t_in + 0.06f);
        v.scale = 1.0f + 0.40f * (1.0f - OutCubic(Seg(t, t_in, t_in + 0.12f)));
        v.crack = OutCubic(Seg(t, t_in + 0.10f, t_in + 0.24f));
        v.sub   = Smooth(Seg(t, t_in + 0.18f, t_in + 0.36f));
        v.rule  = OutCubic(Seg(t, t_in + 0.08f, t_in + 0.32f));
    } else {
        // Lands as the winner's border closes and catches (kGo + 0.56).
        const float t_in = kGo + 0.48f;
        if (t < t_in) return v;
        v.show  = true;
        v.alpha = Smooth(Seg(t, t_in, t_in + 0.09f));
        v.scale = 1.0f + 0.34f * (1.0f - OutCubic(Seg(t, t_in, t_in + 0.16f)));
        v.rule  = OutCubic(Seg(t, t_in + 0.08f, t_in + 0.36f));
    }
    return v;
}

int Cues(int t0, int t1, Cue out[4]) {
    if (t0 < 0 || t0 > 2 || t1 < 0 || t1 > 2) return 0;
    int n = 0;
    out[n++] = { Sound::CardSlide, 0.0f };      // the approach
    out[n++] = { Sound::CardFlip, kFlip0 };     // both cards turn
    // One outcome sound, at contact. A tie goes by the shared throw, a win by
    // the winner's.
    const int r = Beats(t0, t1);
    const int h = (r == 0) ? t0 : (r > 0 ? t0 : t1);
    if (r == 0)
        out[n++] = { h == kRock ? Sound::RockTie : (h == kScissors ? Sound::ScissorsTie : Sound::PaperTie), kHit };
    else
        out[n++] = { h == kRock ? Sound::RockWin : (h == kScissors ? Sound::ScissorsWin : Sound::PaperWin), kHit };
    return n;
}

void Sheen(ImDrawList* dl, ImVec2 a, ImVec2 b, float pos, float alpha) {
    Card k;
    k.c = ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    k.hw = (b.x - a.x) * 0.5f; k.hh = (b.y - a.y) * 0.5f;
    SheenOn(dl, k, -0.35f + 2.3f * pos, 0.24f, Col(244, 240, 236, alpha));
}

void Draw(ImDrawList* dl, const Layout& L, int t0, int t1, uint32_t seed, float t,
          ImTextureID back, const ImTextureID face[3]) {
    if (t0 < 0 || t0 > 2 || t1 < 0 || t1 > 2) return;
    const int thr[2] = { t0, t1 };
    const int r = Beats(t0, t1);
    const bool tie = (r == 0);
    const int W  = tie ? -1 : (r > 0 ? 0 : 1);       // winner
    const int Lo = tie ? -1 : 1 - W;                  // loser
    const float hw = L.hw, hh = L.hh;
    const float cy = L.slot[0].y;
    const float k  = t - kGo;                          // time after the hit stop

    // ── Screen shake: only the cards and their light, never the panel ────────
    ImVec2 shake(0, 0);
    if (k >= 0.0f && k < 0.16f) {
        const float amp = S(tie ? 3.5f : 6.0f) * (1.0f - k / 0.16f);
        shake = ImVec2(amp * std::sin(k * 90.0f), amp * 0.6f * std::cos(k * 73.0f));
    }
    const ImVec2 contact(L.mid_x + shake.x, cy + shake.y);

    // ── Each card's pose up to the hit ───────────────────────────────────────
    Card card[2];
    bool face_up[2] = { false, false };
    float alpha[2] = { 1, 1 }, bright[2] = { 1, 1 };
    float flip_u[2] = { 0, 0 };
    float trail[2] = { 0, 0 };                          // the strike's after-image
    for (int c = 0; c < 2; ++c) {
        const float dir = (c == 0) ? 1.0f : -1.0f;         // towards the middle
        Card& K = card[c];
        K.hw = hw; K.hh = hh;
        float x = L.slot[c].x, y = cy, rot = 0.0f;
        // Approach, face-down, from its own side.
        const float e = OutCubic(Seg(t, 0.0f, kApp));
        x -= dir * (1.0f - e) * 0.60f * hw;
        y += (1.0f - e) * 0.05f * hh;
        rot = -dir * (1.0f - e) * 0.16f;
        alpha[c] = Smooth(Seg(t, 0.0f, 0.14f));
        // Flip: a turn about the card's own spine. The edge swinging away is
        // the outer one until the card is edge-on and the inner one after.
        const float fu = Seg(t, kFlip0, kFlip1);
        const float ang = kPi * InOutCubic(fu);
        K.sx = std::fabs(std::cos(ang));
        K.tilt = dir * kTilt * std::sin(ang) * (std::cos(ang) >= 0.0f ? -1.0f : 1.0f);
        face_up[c] = ang > kPi * 0.5f;
        K.s = 1.0f + 0.07f * std::sin(kPi * fu);
        flip_u[c] = fu;
        // Wind-up: draw back, lean away and tighten — and hang there a moment.
        const float wu = Smooth(Seg(t, kWind0, kWind1 - 0.015f));
        x -= dir * 0.17f * hw * wu;
        y -= 0.012f * hh * wu;
        rot -= dir * 0.055f * wu;
        K.s *= 1.0f - 0.035f * wu;
        // Strike: accelerating into contact, square on, stretched along the way.
        const float su = Seg(t, kWind1, kHit);
        const float se = InCubic(su);
        const float x_contact = L.mid_x - dir * hw;
        if (su > 0.0f && t < kHit) trail[c] = (x_contact - x) * 3.0f * su * su * 0.11f;
        x = Lerp(x, x_contact, se);
        y = Lerp(y, cy, se);
        rot = Lerp(rot, 0.0f, se);
        K.s = Lerp(K.s, 1.0f, se);
        K.sx *= 1.0f + 0.07f * std::sin(kPi * su) * su;
        K.c = ImVec2(x, y); K.rot = rot;
    }

    // ── The branch ───────────────────────────────────────────────────────────
    // Win: per-loser finisher state.
    float knock_bright = 1.0f;
    float seal_sink = 0.0f;                             // Seal: how far the loser has gone under
    if (!tie && k >= 0.0f) {
        const float dW = (W == 0) ? 1.0f : -1.0f;          // the way the winner drives
        const bool seal = (thr[W] == kPaper);
        // Winner: drives through, then springs back to a forward rest, larger.
        {
            Card& K = card[W];
            const float x_contact = L.mid_x - dW * hw;
            const float drive = (seal ? 0.42f : 0.22f) * hw;
            const float x_drive = x_contact + dW * drive * OutCubic(Seg(k, 0.0f, 0.14f));
            const float x_rest = L.slot[W].x + dW * 0.12f * hw;
            const float sp = Spring(k - 0.14f, 13.0f, 8.0f);
            K.c.x = (k < 0.14f) ? x_drive : Lerp(x_contact + dW * drive, x_rest, sp);
            // ...and swells once more as its border closes and catches.
            K.s = 1.0f + 0.05f * Spring(k - 0.10f, 12.0f, 8.0f)
                + 0.035f * std::sin(kPi * Seg(k, 0.54f, 0.80f));
            K.rot = 0.0f;
        }
        // Loser: knocked aside with a spin that overshoots and settles.
        {
            Card& K = card[Lo];
            const float x_contact = L.mid_x + dW * hw;
            const float x_rest = L.slot[Lo].x + dW * (seal ? 0.06f : 0.16f) * hw;
            K.c.x = Lerp(x_contact, x_rest, OutExpo(Seg(k, 0.0f, 0.42f)));
            K.c.y = cy + 0.025f * hh * OutCubic(Seg(k, 0.0f, 0.42f));
            K.rot = dW * (seal ? 0.05f : 0.15f) * Spring(k, 16.0f, 7.0f);
            K.s = 1.0f - 0.05f * OutCubic(Seg(k, 0.0f, 0.4f));
            // Dimmed, but the throw it lost with stays readable.
            knock_bright = 1.0f - 0.32f * Smooth(Seg(k, 0.15f, 0.60f));
            if (seal) {
                // Bound: the ring's lock pulls it upright and holds it rigid,
                // then it goes down into the smoke.
                K.rot *= 1.0f - Smooth(Seg(k, 0.22f, 0.36f));
                seal_sink = InOutCubic(Seg(k, 0.38f, 0.82f));
                K.c.y += 0.30f * hh * seal_sink;
                knock_bright = 1.0f - 0.34f * Smooth(Seg(k, 0.10f, 0.60f));
            }
            bright[Lo] = knock_bright;
        }
    } else if (tie && k >= 0.0f) {
        const int th = t0;                                   // both the same
        for (int c = 0; c < 2; ++c) {
            const float dir = (c == 0) ? 1.0f : -1.0f;
            Card& K = card[c];
            const float x_contact = L.mid_x - dir * hw;
            // Lock: pressed together and grinding (paper flutters instead).
            float jit = 0.0f;
            if (k < 0.36f) {
                const float fade = 1.0f - 0.4f * k / 0.36f;
                if (th == kRock)          jit = S(3.0f) * std::sin(k * 2.0f * kPi * 24.0f) * fade;
                else if (th == kScissors) jit = S(1.4f) * std::sin(k * 2.0f * kPi * 30.0f) * fade;
                K.rot = dir * 0.012f * std::sin(k * 2.0f * kPi * 17.0f) * fade;
                if (th == kPaper) {
                    // Two sheets pressed edge to edge: they ripple and sway.
                    K.flut = S(13.0f) * (1.0f - Seg(k, 0.16f, 0.40f));
                    K.flut_ph = k * 2.0f * kPi * 6.0f + c * 1.6f;
                    K.rot += dir * 0.05f * std::sin(k * 2.0f * kPi * 4.0f) * (1.0f - Seg(k, 0.16f, 0.40f));
                }
            }
            // Repel: back to the slot with momentum, flipping face-down.
            const float sp = Spring(k - 0.36f, 12.0f, 9.0f);
            K.c.x = Lerp(x_contact, L.slot[c].x, sp) + jit;
            K.c.y = cy;
            if (k >= 0.36f) K.rot = -dir * 0.08f * std::sin(kPi * Seg(k, 0.36f, 0.80f));
            const float fu = Seg(k, 0.40f, 0.66f);
            const float ang = kPi * InOutCubic(fu);
            K.sx = std::fabs(std::cos(ang));
            K.tilt = dir * kTilt * std::sin(ang) * (std::cos(ang) >= 0.0f ? 1.0f : -1.0f);
            face_up[c] = ang <= kPi * 0.5f;
            K.s = 1.0f + 0.05f * std::sin(kPi * fu);
            flip_u[c] = fu;
        }
    }
    // The blow lands: both cards squash against each other for the hit stop,
    // then ring off it. The meeting edge stays where it is.
    if (t >= kHit) {
        const float sq = 0.075f * (k > 0.0f ? std::exp(-k * 20.0f) * std::cos(k * 36.0f) : 1.0f);
        for (int c = 0; c < 2; ++c) {
            card[c].sx *= 1.0f - sq;
            card[c].c.x += ((c == 0) ? 1.0f : -1.0f) * hw * card[c].s * sq;
        }
    }
    for (int c = 0; c < 2; ++c) card[c].c = Add(card[c].c, shake);

    auto tint = [&](int c) {
        const int v = (int)(255.0f * Clamp01(bright[c]));
        return Col(v, v, v, alpha[c]);
    };
    auto tex_of = [&](int c) { return face_up[c] ? face[thr[c]] : back; };

    // ── The shockwave, behind the cards ──────────────────────────────────────
    if (k >= 0.0f && k < 0.34f) {
        const float u = OutCubic(Seg(k, 0.0f, 0.32f));
        const float rr = Lerp(0.25f, tie ? 1.1f : 1.7f, u) * hw;
        const float a = (tie ? 0.35f : 0.5f) * (1.0f - Seg(k, 0.05f, 0.32f));
        dl->AddCircle(contact, rr, Col(196, 22, 40, a), 48, S(3.0f) * (1.0f - u) + S(0.6f));
        dl->AddCircle(contact, rr * 0.92f, Col(230, 224, 220, a * 0.45f), 48, S(1.0f));
    }

    // ── Under the cards: a soft shadow each, and the winner's gold aura ──────
    for (int c = 0; c < 2; ++c) {
        const Card& K = card[c];
        const float lift = (c == W && k >= 0.0f) ? 1.0f + 0.5f * Smooth(Seg(k, 0.10f, 0.40f)) : 1.0f;
        const float sa = 0.50f * alpha[c] * (c == Lo ? 1.0f - 0.7f * seal_sink : 1.0f);
        Glow(dl, ImVec2(K.c.x, K.c.y + hh * 0.05f * lift), hw * K.s * (0.25f + 1.05f * K.sx) * (0.9f + 0.1f * lift),
             hh * K.s * 1.22f, Col(0, 0, 0, sa));
    }
    if (!tie && k >= 0.0f) {
        const Card& K = card[W];
        const float au = Smooth(Seg(k, 0.40f, 0.60f));
        const float ig = (k >= 0.56f) ? 1.0f - Seg(k, 0.56f, 0.88f) : 0.0f;
        Glow(dl, K.c, hw * K.s * 1.75f, hh * K.s * 1.45f, GoldHi(0.13f * au + 0.16f * ig));
    }

    // ── Cards ────────────────────────────────────────────────────────────────
    const int order[2] = { tie ? 0 : Lo, tie ? 1 : W };
    for (int oi = 0; oi < 2; ++oi) {
        const int c = (Lo < 0 && oi == 0) ? 0 : order[oi];
        const Card& K = card[c];
        const bool is_loser = (c == Lo && k >= 0.0f);
        const float ka = alpha[c];

        // The strike's after-image: two fading copies where the card just was.
        if (trail[c] != 0.0f) {
            for (int g = 2; g >= 1; --g) {
                Card G = K;
                G.c.x -= trail[c] * (float)g;
                const int v = 255;
                DrawCard(dl, tex_of(c), G, Col(v, v, v, (g == 1 ? 0.30f : 0.14f) * ka));
            }
        }

        if (is_loser && thr[W] == kRock) {
            // ── SHATTER ─────────────────────────────────────────────────────
            const Shatter sh = MakeShatter(Lo, seed);
            const float k_break = 0.16f;
            if (k < k_break) {
                DrawCard(dl, tex_of(c), K, tint(c));
                // A crack: dark, with a pale lip along one side where it chipped.
                auto crack = [&](ImVec2 a, ImVec2 b, float w) {
                    dl->AddLine(a, b, Col(14, 4, 6, 0.95f * ka), w);
                    dl->AddLine(Add(a, ImVec2(0, -S(1.0f))), Add(b, ImVec2(0, -S(1.0f))),
                                Col(236, 228, 222, 0.50f * ka), S(0.8f));
                };
                // Cracks racing out from the blow, turning at their kinks...
                const ImVec2 o = K.Map(sh.o);
                for (int i = 1; i < sh.rays - 1; ++i) {
                    const float d = 0.014f * Rand(seed, 140 + i);
                    const float p = OutCubic(Seg(k, d, d + 0.11f));
                    const ImVec2 end = Add(sh.kink[i], Mul(sh.out[i], RayReach(sh.kink[i], sh.out[i])));
                    const float l1 = Len(Sub(sh.kink[i], sh.o)), l2 = Len(Sub(end, sh.kink[i]));
                    const float run = p * (l1 + l2);
                    const ImVec2 m = K.Map(LerpV(sh.o, sh.kink[i], Clamp01(run / l1)));
                    LineGlow(dl, o, m, S(4.5f), Col(196, 20, 36, 0.50f * ka), Col(196, 20, 36, 0.0f));
                    crack(o, m, S(2.2f));
                    if (run > l1)
                        crack(m, K.Map(LerpV(sh.kink[i], end, Clamp01((run - l1) / l2))), S(1.5f));
                }
                // ...then the breaks across, kink to kink.
                const float cp = OutCubic(Seg(k, 0.06f, 0.15f));
                for (int w = 0; w + 1 < sh.rays && cp > 0.0f; ++w)
                    crack(K.Map(sh.kink[w]), K.Map(LerpV(sh.kink[w], sh.kink[w + 1], cp)), S(1.5f));
            } else {
                // The pieces burst apart along their own lines, fast, then drift
                // to rest as loose slabs. Outer ones first, so the small inner
                // ones — thrown furthest — lie on top.
                const float m = 0.78f * OutExpo(Seg(k, k_break, 0.52f)) + 0.22f * Smooth(Seg(k, k_break, 0.88f));
                const ImVec2 o = K.Map(sh.o);
                for (int part = 1; part >= 0; --part) {
                    for (int w = 0; w + 1 < sh.rays; ++w) {
                        ImVec2 poly[16];
                        const int n = ShatterPiece(sh, w, part, poly);
                        if (n < 3) continue;
                        ImVec2 cu(0, 0);
                        for (int i = 0; i < n; ++i) cu = Add(cu, poly[i]);
                        cu = Mul(cu, 1.0f / n);
                        const uint32_t id = 200 + w * 2 + part;
                        const ImVec2 away = Norm(Sub(K.Map(cu), o));
                        const float dist = (0.05f + 0.07f * Rand(seed, id)) * hw * (part == 0 ? 1.6f : 1.0f);
                        const ImVec2 off = Add(Mul(away, dist * m), ImVec2(0, 0.035f * hh * m));
                        const float rr = (Rand(seed, id + 50) - 0.5f) * (part == 0 ? 0.60f : 0.30f) * m;
                        DrawPiece(dl, tex_of(c), K, poly, n, rr, off, tint(c), 0.85f * ka, S(3.0f) * m);
                    }
                }
                const float fl = 1.0f - Seg(k, k_break, k_break + 0.16f);
                Glow(dl, o, hw * 0.7f, hw * 0.7f, Col(255, 246, 240, 0.45f * fl));
            }
        } else if (is_loser && thr[W] == kScissors) {
            // ── SEVER ───────────────────────────────────────────────────────
            ImVec2 A, B; SeverLine(Lo, &A, &B);
            const float k_split = 0.13f;
            const ImVec2 sa = K.Map(A), sb = K.Map(B);
            const ImVec2 T = Norm(Sub(sb, sa));
            const ImVec2 N(-T.y, T.x);
            const ImVec2 dU(B.x - A.x, B.y - A.y);
            const float ln_a = -dU.y, ln_b = dU.x, ln_c = -(ln_a * A.x + ln_b * A.y);
            if (k < k_split) {
                DrawCard(dl, tex_of(c), K, tint(c));
            } else {
                const float m = OutCubic(Seg(k, k_split, 0.55f));
                const ImVec2 sq[4] = { {0, 0}, {1, 0}, {1, 1}, {0, 1} };
                for (int h = 0; h < 2; ++h) {
                    ImVec2 poly[16];
                    const float sg = h ? -1.0f : 1.0f;
                    const int n = ClipHalf(sq, 4, sg * ln_a, sg * ln_b, sg * ln_c, poly);
                    // Which screen side is this half on? Push it that way.
                    ImVec2 cu(0, 0);
                    for (int i = 0; i < n; ++i) cu = Add(cu, poly[i]);
                    if (n) cu = Mul(cu, 1.0f / n);
                    const ImVec2 pc = K.Map(cu);
                    const float side = ((pc.x - sa.x) * N.x + (pc.y - sa.y) * N.y) >= 0 ? 1.0f : -1.0f;
                    const bool upper = (h == 0);
                    const ImVec2 off = Add(Mul(N, side * (upper ? 0.10f : 0.07f) * hw * m),
                                           Mul(T, (upper ? 0.14f : -0.04f) * hw * m));
                    const float rr = side * (upper ? 0.09f : 0.05f) * m;
                    DrawPiece(dl, tex_of(c), K, poly, n, rr, off, tint(c), 0.8f * ka, S(2.0f) * m);
                    // The cut edge, still hot.
                    const float hot = 0.6f * (1.0f - Seg(k, 0.15f, 0.60f)) * ka;
                    if (hot > 0.0f) {
                        ImVec2 e[2]; int m2 = 0;
                        for (int i = 0; i < n && m2 < 2; ++i) {
                            const float d = ln_a * poly[i].x + ln_b * poly[i].y + ln_c;
                            if (std::fabs(d) < 1e-4f) e[m2++] = poly[i];
                        }
                        if (m2 == 2) {
                            ImVec2 p0 = K.Map(e[0]), p1 = K.Map(e[1]);
                            p0 = Add(Add(pc, Rot(Sub(p0, pc), rr)), off);
                            p1 = Add(Add(pc, Rot(Sub(p1, pc), rr)), off);
                            LineGlow(dl, p0, p1, S(4.0f), Col(210, 26, 44, hot), Col(210, 26, 44, hot));
                            dl->AddLine(p0, p1, Col(255, 120, 120, hot), S(1.0f));
                        }
                    }
                }
            }
            // The slash itself: a silver streak with a crimson wake.
            const float head = OutCubic(Seg(k, 0.01f, 0.12f));
            const float tail = OutCubic(Seg(k, 0.05f, 0.20f));
            const float sa_ = 1.0f - Seg(k, 0.14f, 0.30f);
            if (head > 0.0f && sa_ > 0.0f && tail < head) {
                const ImVec2 ph = LerpV(sa, sb, head), pt = LerpV(sa, sb, tail);
                LineGlow(dl, pt, ph, S(8.0f), Col(200, 20, 38, 0.0f), Col(200, 20, 38, 0.5f * sa_));
                LineGlow(dl, pt, ph, S(2.4f), Col(240, 238, 234, 0.0f), Col(255, 254, 250, 0.95f * sa_));
                if (head < 1.0f) Glow(dl, ph, S(10.0f), S(10.0f), Col(255, 250, 244, 0.7f * sa_));
            }
        } else if (is_loser && thr[W] == kPaper) {
            // ── SEAL ────────────────────────────────────────────────────────
            // As it sinks the card thins away from the bottom up, so it goes
            // INTO the smoke rather than sliding behind a line.
            const float f1 = Lerp(1.04f, 0.83f, seal_sink);
            DrawCard(dl, tex_of(c), K, tint(c), f1 - Lerp(0.04f, 0.26f, seal_sink), f1);
            const ImVec2 rc = K.Map(kRingU, kRingV);
            const float close = InOutCubic(Seg(k, 0.0f, 0.30f));
            const float R = Lerp(1.0f, 0.44f, close) * hw * K.s;
            const float spin = 2.4f * OutCubic(Seg(k, 0.0f, 0.40f)) + K.rot;
            const float a_in = Smooth(Seg(k, 0.0f, 0.08f));
            const float a = a_in * Lerp(1.0f, 0.80f, Smooth(Seg(k, 0.45f, 0.80f))) * ka;
            // Shade under the ring so it reads against the art.
            Glow(dl, rc, R * 1.5f, R * 1.5f, Col(6, 2, 3, 0.45f * a * close));
            dl->AddCircle(rc, R, Col(200, 20, 38, 0.12f * a), 64, S(8.0f));
            dl->AddCircle(rc, R, Col(210, 26, 44, 0.28f * a), 64, S(3.5f));
            dl->AddCircle(rc, R, Col(236, 60, 72, 0.95f * a), 64, S(1.5f));
            dl->AddCircle(rc, R * 0.84f, Col(220, 40, 56, 0.6f * a), 64, S(1.0f));
            // The sigil: a triangle inscribed in the inner ring, turning with it.
            ImVec2 tri[3];
            for (int i = 0; i < 3; ++i) {
                const float an = spin + i * 2.0f * kPi / 3.0f - kPi * 0.5f;
                tri[i] = ImVec2(rc.x + std::cos(an) * R * 0.84f, rc.y + std::sin(an) * R * 0.84f);
            }
            dl->AddPolyline(tri, 3, Col(220, 40, 56, 0.55f * a), ImDrawFlags_Closed, S(1.0f));
            // Rune stones around the ring.
            for (int i = 0; i < 8; ++i) {
                const float an = spin + i * kPi * 0.25f;
                const ImVec2 p(rc.x + std::cos(an) * R, rc.y + std::sin(an) * R);
                const ImVec2 rd(std::cos(an), std::sin(an)), tg(-rd.y, rd.x);
                const float g = S(4.2f), gw = g * 0.6f;
                const ImVec2 q[4] = { Add(p, Mul(rd, g)), Add(p, Mul(tg, gw)), Sub(p, Mul(rd, g)), Sub(p, Mul(tg, gw)) };
                dl->AddQuadFilled(q[0], q[1], q[2], q[3], Col(44, 6, 10, a));
                const ImVec2 q2[4] = { Add(p, Mul(rd, g * 0.7f)), Add(p, Mul(tg, gw * 0.7f)), Sub(p, Mul(rd, g * 0.7f)), Sub(p, Mul(tg, gw * 0.7f)) };
                dl->AddQuadFilled(q2[0], q2[1], q2[2], q2[3], Col(232, 52, 66, a));
            }
            // It locks: the ring flashes hot, and a second one clamps down on it.
            if (k >= 0.30f) {
                const float lock = 1.0f - Seg(k, 0.30f, 0.52f);
                Glow(dl, rc, R * 1.9f, R * 1.9f, Col(214, 26, 44, 0.50f * lock));
                dl->AddCircle(rc, R, Col(255, 214, 210, 0.85f * lock * ka), 64, S(2.2f));
            }
            const float cl = Seg(k, 0.20f, 0.32f);
            if (cl > 0.0f && cl < 1.0f)
                dl->AddCircle(rc, R * Lerp(1.9f, 1.0f, InCubic(cl)), Col(236, 60, 72, 0.7f * cl * ka), 64, S(1.4f));
            // The smoke it goes down into: an ember glow under a dark mouth,
            // a bank of pale smoke over that, and wisps climbing off it.
            const float sm = Smooth(Seg(k, 0.26f, 0.52f)) * ka;
            if (sm > 0.0f) {
                const ImVec2 P(K.c.x, cy + shake.y + hh * 0.90f);
                Glow(dl, P, hw * 1.60f, hh * 0.46f, Col(190, 22, 40, 0.50f * sm));
                Glow(dl, ImVec2(P.x, P.y + hh * 0.06f), hw * 1.20f, hh * 0.30f, Col(8, 3, 5, 0.90f * sm));
                for (int i = 0; i < 9; ++i) {
                    const float fx = ((float)i / 8.0f - 0.5f) * 2.0f;
                    const float ph = Rand(seed, 300 + i) * 6.28f;
                    const float grow = 0.75f + 0.25f * Smooth(Seg(k, 0.26f, 0.90f));
                    const ImVec2 q(P.x + fx * hw * 1.02f + std::sin(ph + k * 3.0f) * hw * 0.07f,
                                   P.y + (Rand(seed, 310 + i) - 0.5f) * hh * 0.12f
                                       - hh * 0.16f * Smooth(Seg(k, 0.30f, 0.90f)) * Rand(seed, 320 + i));
                    const float rr = hw * (0.46f + 0.26f * Rand(seed, 330 + i)) * grow;
                    Glow(dl, q, rr, rr * 0.80f,
                         Col(146, 124, 134, (0.50f + 0.12f * std::sin(ph * 2.0f + k * 4.0f)) * sm));
                }
                Motes(dl, ImVec2(P.x, P.y - hh * 0.08f), hw * 0.80f, hh * 0.06f, k - 0.32f, 10, seed + 7,
                      hh * 0.70f, hw * 0.16f, hw * 0.44f, 0.60f, 164, 138, 146, 0.50f * ka, 0.24f);
            }
        } else {
            DrawCard(dl, tex_of(c), K, tint(c));
        }

        // The flip's metal, and the rune ring flaring as the face lands.
        FlipLight(dl, K, flip_u[c], ka);
        if (k < 0.0f) {
            const float fl = Smooth(Seg(t, kFlip0 + (kFlip1 - kFlip0) * 0.5f, kFlip0 + (kFlip1 - kFlip0) * 0.6f))
                           * (1.0f - Seg(t, 0.36f, 0.62f));
            if (face_up[c]) RuneFlare(dl, K, fl * ka);
        }

        // ── The winner: gold border traced in, then a foil glint ────────────
        if (c == W && k >= 0.0f) {
            const float p  = InOutCubic(Seg(k, 0.22f, 0.56f));
            const float gl = Smooth(Seg(k, 0.52f, 0.76f));
            ImVec2 path[10];
            const int n = BorderPath(K, path);
            // The two traces meet at the bottom and the whole frame catches.
            if (k >= 0.56f) {
                const float ig = 1.0f - Seg(k, 0.56f, 0.86f);
                dl->AddPolyline(path, n - 1, GoldHi(0.20f * ig), ImDrawFlags_Closed, S(16.0f));
                dl->AddPolyline(path, n - 1, Col(255, 246, 214, 0.55f * ig), ImDrawFlags_Closed, S(4.0f));
                const ImVec2 mt = LerpV(path[4], path[5], 0.5f);
                Glow(dl, mt, S(34.0f), S(20.0f), Col(255, 240, 200, 0.75f * ig));
            }
            TraceBoth(dl, path, n, p, GoldHi(0.10f + 0.10f * gl), S(9.0f));
            TraceBoth(dl, path, n, p, GoldHi(0.22f + 0.13f * gl), S(4.5f));
            TraceBoth(dl, path, n, p, GoldHi(1.0f), S(2.0f));
            // The lit point running ahead of each trace.
            if (p > 0.0f && p < 1.0f) {
                float len = 0.0f;
                for (int i = 1; i < n; ++i) len += Len(Sub(path[i], path[i - 1]));
                const float half = p * len * 0.5f;
                for (int dir = 0; dir < 2; ++dir) {
                    float acc = 0.0f;
                    for (int i = 1; i < n; ++i) {
                        const int i0 = dir ? n - i : i - 1, i1 = dir ? n - i - 1 : i;
                        const float sl = Len(Sub(path[i1], path[i0]));
                        if (acc + sl >= half) {
                            const ImVec2 pt = LerpV(path[i0], path[i1], (half - acc) / sl);
                            Glow(dl, pt, S(9.0f), S(9.0f), GoldHi(0.8f));
                            break;
                        }
                        acc += sl;
                    }
                }
            }
            const float fu = Seg(k, 0.54f, 0.88f);
            if (fu > 0.0f && fu < 1.0f)
                SheenOn(dl, K, -0.35f + 2.3f * fu, 0.22f, Col(255, 226, 160, 0.42f * std::sin(kPi * fu)));
        }
    }

    // ── Impact light, over everything ────────────────────────────────────────
    const float k0 = t - kHit;
    if (k0 >= 0.0f && k0 < 0.22f) {
        const float f = 1.0f - Seg(k0, 0.0f, 0.18f);
        const ImVec2 top(contact.x, contact.y - hh * 0.92f), bot(contact.x, contact.y + hh * 0.92f);
        Streak(dl, top, bot, S(26.0f), Col(196, 20, 38, 0.40f * f));
        Streak(dl, top, bot, S(8.0f), Col(255, 252, 248, 0.90f * f));
        // A short bar across it, so the flash is a star and not just a seam.
        const ImVec2 lf(contact.x - hw * 1.5f, contact.y), rt(contact.x + hw * 1.5f, contact.y);
        Streak(dl, lf, rt, S(14.0f), Col(196, 20, 38, 0.30f * f));
        Streak(dl, lf, rt, S(3.5f), Col(255, 252, 248, 0.80f * f));
        Glow(dl, contact, hw * 0.62f, hh * 0.50f, Col(255, 250, 244, 0.62f * f));
    }

    if (!tie) {
        Sparks(dl, contact, hh * 0.35f, k, 12, seed + 3, S(420.0f), true, 0.9f);
        // Rock's blow throws stone dust off the fist and chips off what it hit.
        if (thr[W] == kRock) {
            const float dW = (W == 0) ? 1.0f : -1.0f;
            Motes(dl, ImVec2(contact.x + dW * hw * 0.15f, contact.y), hw * 0.45f, hh * 0.40f, k, 12,
                  seed + 11, hh * 0.16f, hw * 0.18f, hw * 0.60f, 0.55f, 186, 176, 170, 0.46f);
            Chips(dl, ImVec2(contact.x + dW * hw * 0.05f, contact.y - hh * 0.10f), hh * 0.22f, k, 10,
                  seed + 12, dW, S(330.0f), 0.05f, 0.95f);
        }
    } else if (k >= 0.0f) {
        const int th = t0;
        if (th == kRock) {
            // Stone ground against stone: dust keeps coming for as long as
            // they are locked, and grit falls out of the seam.
            Motes(dl, contact, hw * 0.50f, hh * 0.55f, k, 18, seed + 21, hh * 0.22f,
                  hw * 0.18f, hw * 0.62f, 0.60f, 186, 176, 170, 0.46f, 0.30f);
            Chips(dl, contact, hh * 0.55f, k, 14, seed + 23, 0.0f, S(190.0f), 0.32f, 0.95f);
            Sparks(dl, contact, hh * 0.30f, k, 7, seed + 22, S(260.0f), false, 0.7f);
        } else if (th == kScissors) {
            // A ringing X of light across the meeting point.
            const float f = (1.0f - Seg(k, 0.0f, 0.50f)) * (0.65f + 0.35f * std::cos(k * 2.0f * kPi * 16.0f));
            const float arm = hh * 0.42f;
            for (int i = 0; i < 2; ++i) {
                const float an = (i ? 1.0f : -1.0f) * 0.85f;   // about 50 degrees off vertical
                const ImVec2 d(std::sin(an), -std::cos(an));
                const ImVec2 a = Sub(contact, Mul(d, arm)), b = Add(contact, Mul(d, arm));
                Streak(dl, a, b, S(9.0f), Col(196, 20, 38, 0.35f * f));
                Streak(dl, a, b, S(2.5f), Col(250, 248, 244, 0.95f * f));
            }
            Sparks(dl, contact, hh * 0.05f, k, 10, seed + 31, S(380.0f), true, 0.9f);
        } else {
            // Paper: the cards flutter; just a breath of air where they meet.
            const float u = Seg(k, 0.0f, 0.36f);
            if (u > 0.0f && u < 1.0f)
                dl->AddEllipse(contact, ImVec2(hw * Lerp(0.2f, 0.9f, u), hh * Lerp(0.3f, 0.7f, u)),
                               Col(236, 232, 228, 0.22f * (1.0f - u)), 0.0f, 40, S(1.2f));
        }
        // Repelled: one last pulse where they parted.
        const float rk = k - 0.36f;
        if (rk >= 0.0f && rk < 0.25f) {
            const float u = OutCubic(Seg(rk, 0.0f, 0.24f));
            dl->AddCircle(contact, Lerp(0.2f, 0.9f, u) * hw, Col(196, 22, 40, 0.45f * (1.0f - u)), 40, S(2.0f));
            Glow(dl, contact, hw * 0.35f, hh * 0.3f, Col(255, 244, 236, 0.35f * (1.0f - u)));
        }
    }
}

} // namespace kaidan::rps::clash
