// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_zonefx.cpp — zone effects drawn live: the column lightning strike,
// the lingering negation wash with its crackling arcs, and the sealed look of a
// zone the core has switched off.
//
// These replaced three sprite sheets (column_zap, zone_negated, zone_negated_
// filter: ~10.6MB of PNG and ~8MB of video memory even at the half size they were
// loaded at). Everything here is a handful of polylines and quads per frame, laid
// out in a zone's (u,v) space and mapped through the quad the caller hands in —
// so it lies on the mat in the 3D view and is plain rectangles top-down, with no
// view-specific code at all.
//
// Lightning is regenerated from a seed rather than replayed, so no two strikes
// are alike, and it flickers by reseeding a few times a second like the real
// thing instead of looping a fixed film.
// ─────────────────────────────────────────────────────────────────────────────

#include "screen_duel_internal.hpp"
#include "screen_duel_zonefx.hpp"

#include "imgui.h"
#include "imgui_internal.h"   // ImDrawListSharedData::TexUvWhitePixel
#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

namespace kaidan::zonefx {
namespace {

uint32_t Hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}
// Uniform 0..1 from a running state.
float Rnd(uint32_t& s) {
    s = Hash(s + 0x9E3779B9u);
    return (float)(s >> 8) * (1.0f / 16777216.0f);
}
float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// A point of the zone quad from (u,v): u across, v along. q is
// (u0,v0) (u1,v0) (u1,v1) (u0,v1).
ImVec2 Map(const ImVec2 q[4], float u, float v) {
    const ImVec2 a(q[0].x + (q[1].x - q[0].x) * u, q[0].y + (q[1].y - q[0].y) * u);
    const ImVec2 b(q[3].x + (q[2].x - q[3].x) * u, q[3].y + (q[2].y - q[3].y) * u);
    return ImVec2(a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v);
}
float Len(ImVec2 a, ImVec2 b) { return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)); }

ImU32 Col(int r, int g, int b, float a) {
    return IM_COL32(r, g, b, (int)(Clamp01(a) * 255.0f + 0.5f));
}

// A jagged strand from a to b in (u,v), by midpoint displacement: each pass
// splits every segment and kicks its midpoint sideways, by half as much as the
// pass before. `rough` is the first kick as a fraction of the strand's length.
void Strand(std::vector<ImVec2>& pts, ImVec2 a, ImVec2 b, float rough, int levels,
            uint32_t& s, float aspect) {
    pts.clear();
    pts.push_back(a); pts.push_back(b);
    // Non-recursive render-thread scratch pool. Swapping rotates the three
    // buffers without freeing the previous subdivision at each branch.
    static thread_local std::vector<ImVec2> next;
    float amp = rough;
    for (int l = 0; l < levels; ++l) {
        next.clear();
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const ImVec2 p0 = pts[i], p1 = pts[i + 1];
            // Perpendicular in true proportions: u and v are not the same length
            // on screen, and a kick measured in raw (u,v) would lean every bolt.
            float dx = (p1.x - p0.x) * aspect, dy = (p1.y - p0.y);
            const float l2 = std::sqrt(dx * dx + dy * dy);
            ImVec2 m((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
            if (l2 > 1e-6f) {
                const float k = (Rnd(s) - 0.5f) * 2.0f * amp * l2;
                m.x += (-dy / l2) * k / aspect;
                m.y += ( dx / l2) * k;
            }
            next.push_back(p0); next.push_back(m);
        }
        next.push_back(pts.back());
        pts.swap(next);
        amp *= 0.55f;
    }
}

// A filled quad with one colour per corner.
void QuadGrad(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d,
              ImU32 ca, ImU32 cb, ImU32 cc, ImU32 cd) {
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(6, 4);
    const ImDrawIdx i0 = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteIdx(i0); dl->PrimWriteIdx((ImDrawIdx)(i0 + 1)); dl->PrimWriteIdx((ImDrawIdx)(i0 + 2));
    dl->PrimWriteIdx(i0); dl->PrimWriteIdx((ImDrawIdx)(i0 + 2)); dl->PrimWriteIdx((ImDrawIdx)(i0 + 3));
    dl->PrimWriteVtx(a, uv, ca); dl->PrimWriteVtx(b, uv, cb);
    dl->PrimWriteVtx(c, uv, cc); dl->PrimWriteVtx(d, uv, cd);
}

float Smooth(float x) { x = Clamp01(x); return x * x * (3.0f - 2.0f * x); }

// A feathered line: a solid core of half-width `core` that falls off to nothing
// over `feather` on each side, drawn as one mesh with a colour per vertex. This
// is what keeps the light soft — ImGui's own polylines are hard-edged bands, and
// stacking three of them reads as three outlines rather than one glow. `taper`
// is the fraction of the line's length over which each END fades in, so a
// strand grows out of nothing instead of starting at full brightness.
void Ribbon(ImDrawList* dl, const ImVec2* p, int n, float core, float feather,
            int r, int g, int b, float a, float taper) {
    if (n < 2 || a <= 0.004f) return;
    float total = 0.0f;
    float cum[160];
    n = n < 160 ? n : 160;
    cum[0] = 0.0f;
    for (int i = 1; i < n; ++i) { total += Len(p[i - 1], p[i]); cum[i] = total; }
    if (total < 0.5f) return;
    const bool solid = core > 0.01f;
    const int per = solid ? 4 : 3;
    const ImVec2 wuv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve((n - 1) * (solid ? 18 : 12), n * per);
    const unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const ImVec2 pa = p[i > 0 ? i - 1 : 0], pb = p[i < n - 1 ? i + 1 : n - 1];
        float dx = pb.x - pa.x, dy = pb.y - pa.y;
        const float l = std::sqrt(dx * dx + dy * dy);
        if (l > 1e-4f) { dx /= l; dy /= l; } else { dx = 1.0f; dy = 0.0f; }
        const ImVec2 nrm(-dy, dx);
        float fade = 1.0f;
        if (taper > 0.0f) {
            const float t0 = cum[i] / total, t1 = 1.0f - t0;
            fade = Smooth(t0 / taper) * Smooth(t1 / taper);
        }
        const ImU32 c  = Col(r, g, b, a * fade);
        const ImU32 c0 = Col(r, g, b, 0.0f);
        const float w = core + feather;
        dl->PrimWriteVtx(ImVec2(p[i].x - nrm.x * w, p[i].y - nrm.y * w), wuv, c0);
        if (solid) {
            dl->PrimWriteVtx(ImVec2(p[i].x - nrm.x * core, p[i].y - nrm.y * core), wuv, c);
            dl->PrimWriteVtx(ImVec2(p[i].x + nrm.x * core, p[i].y + nrm.y * core), wuv, c);
        } else {
            dl->PrimWriteVtx(p[i], wuv, c);
        }
        dl->PrimWriteVtx(ImVec2(p[i].x + nrm.x * w, p[i].y + nrm.y * w), wuv, c0);
    }
    for (int i = 0; i + 1 < n; ++i) {
        const unsigned a0 = base + (unsigned)(i * per), b0 = a0 + (unsigned)per;
        for (int k = 0; k + 1 < per; ++k) {
            dl->PrimWriteIdx((ImDrawIdx)(a0 + k)); dl->PrimWriteIdx((ImDrawIdx)(b0 + k));
            dl->PrimWriteIdx((ImDrawIdx)(b0 + k + 1));
            dl->PrimWriteIdx((ImDrawIdx)(a0 + k)); dl->PrimWriteIdx((ImDrawIdx)(b0 + k + 1));
            dl->PrimWriteIdx((ImDrawIdx)(a0 + k + 1));
        }
    }
}

// One strand on screen: a broad soft halo, a glow, and a hot thin core, each a
// feathered ribbon so they melt into one another.
void DrawStrand(ImDrawList* dl, const ImVec2 q[4], const std::vector<ImVec2>& uv,
                float width, float bright, float taper) {
    if (bright <= 0.01f || uv.size() < 2) return;
    ImVec2 buf[160];
    const int n = (int)(uv.size() < 160 ? uv.size() : 160);
    for (int i = 0; i < n; ++i) buf[i] = Map(q, uv[i].x, uv[i].y);
    Ribbon(dl, buf, n, 0.0f,          width * 4.0f, 100, 160, 255, 0.20f * bright, taper);
    Ribbon(dl, buf, n, width * 0.30f, width * 1.30f, 150, 205, 255, 0.42f * bright, taper);
    Ribbon(dl, buf, n, width * 0.22f, width * 0.45f, 240, 248, 255, 0.95f * bright, taper);
}

// A soft pool of light lying in the quad's plane, centred on (u,v) with radii in
// (u,v). One mesh of concentric rings whose alpha follows a gaussian that
// reaches exactly zero at the rim — no stacked discs, so no visible steps and no
// edge to it at all.
void SoftGlow(ImDrawList* dl, const ImVec2 q[4], float u, float v, float ru, float rv,
              int r, int g, int b, float a) {
    if (a <= 0.004f) return;
    constexpr int kRings = 8, kSegs = 40;
    const float floor_e = std::exp(-4.0f);
    const ImVec2 wuv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(kSegs * 3 + (kRings - 1) * kSegs * 6, 1 + kRings * kSegs);
    const unsigned base = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(Map(q, u, v), wuv, Col(r, g, b, a));
    for (int k = 1; k <= kRings; ++k) {
        const float f = (float)k / (float)kRings;
        const float al = a * (std::exp(-4.0f * f * f) - floor_e) / (1.0f - floor_e);
        for (int i = 0; i < kSegs; ++i) {
            const float t = (float)i / (float)kSegs * 6.2831853f;
            dl->PrimWriteVtx(Map(q, u + std::cos(t) * ru * f, v + std::sin(t) * rv * f), wuv,
                             Col(r, g, b, al));
        }
    }
    for (int i = 0; i < kSegs; ++i) {
        dl->PrimWriteIdx((ImDrawIdx)base);
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % kSegs));
    }
    for (int k = 1; k < kRings; ++k) {
        const unsigned r0 = base + 1 + (unsigned)((k - 1) * kSegs), r1 = r0 + kSegs;
        for (int i = 0; i < kSegs; ++i) {
            const unsigned i1 = (unsigned)((i + 1) % kSegs);
            dl->PrimWriteIdx((ImDrawIdx)(r0 + i)); dl->PrimWriteIdx((ImDrawIdx)(r1 + i));
            dl->PrimWriteIdx((ImDrawIdx)(r1 + i1));
            dl->PrimWriteIdx((ImDrawIdx)(r0 + i)); dl->PrimWriteIdx((ImDrawIdx)(r1 + i1));
            dl->PrimWriteIdx((ImDrawIdx)(r0 + i1));
        }
    }
}

} // namespace

void BlendAdd(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (gfx::Native()) gpu::SetAdditive(list, cmd);
    else gfx::glBlendFunc(GL_SRC_ALPHA, GL_ONE);
}

void BlendMul(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (gfx::Native()) gpu::SetMultiply(list, cmd);
    else gfx::glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
}

void Multiply(ImDrawList* dl, bool on) {
    if (on) dl->AddCallback(BlendMul, nullptr);
    else    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
}

void Additive(ImDrawList* dl, bool on) {
    if (on) dl->AddCallback(BlendAdd, nullptr);
    else    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
}

// ── Column strike ────────────────────────────────────────────────────────────
// q runs (outer-left, outer-right, inner-right, inner-left): v = 0 is the back
// of the player's half, v = 1 the end that reaches into the centre band.
//
// Timing follows the old film: a beat of nothing, a flash that peaks about a
// tenth of a second in, then a long fade in which the bundle thins out strand by
// strand rather than just dimming.
void ColumnBolt(ImDrawList* dl, const ImVec2 q[4], float t, float len, uint32_t seed) {
    if (t < 0.0f || t >= len) return;
    const float e = t / len;
    float bright;
    if (e < 0.03f)       bright = 0.0f;
    else if (e < 0.07f)  bright = (e - 0.03f) / 0.04f;
    else if (e < 0.18f)  bright = 1.0f;
    else                 bright = std::pow(1.0f - (e - 0.18f) / 0.82f, 1.4f);
    if (bright <= 0.0f) return;

    // Reseed ~22 times a second: the strike crackles instead of sliding.
    const uint32_t frame = (uint32_t)(t * 22.0f);
    uint32_t fl = Hash(seed ^ (frame * 0x85EBCA6Bu));
    const float flicker = (e < 0.18f) ? 0.80f + 0.20f * Rnd(fl) : 0.70f + 0.30f * Rnd(fl);
    bright *= flicker;

    const float wpx = Len(q[3], q[2]);               // inner (widest) end, in px
    const float hpx = 0.5f * (Len(q[0], q[3]) + Len(q[1], q[2]));
    const float aspect = hpx > 1.0f ? wpx / hpx : 0.4f;
    const float width = wpx * 0.018f + 0.6f;
    // Everything is sized against the column's own proportions, so a strike
    // down one player's half and one down the whole mat look like the same
    // lightning at two lengths, not the same drawing stretched: the sideways
    // kick stays about a third of a zone wide, a long strike gets one more level
    // of detail and proportionally more forks, and the end glows stay round.
    const float span   = aspect > 0.01f ? 1.0f / aspect : 3.6f;      // length in zone widths
    float rough = 0.32f * aspect;
    rough = rough < 0.035f ? 0.035f : (rough > 0.12f ? 0.12f : rough);
    const int   levels = span > 5.0f ? 7 : 6;
    const float fork_k = span / 3.6f;
    const float glow_v = 0.18f * aspect;

    // Body glow down the whole column, brightest at the flash. Graded across
    // the column AND along it: it fades in from both ends, so the strike has no
    // hard edge where the glow begins or stops.
    {
        const float a = 0.16f * bright;
        const float vs[4] = { 0.0f, 0.16f, 0.84f, 1.0f };
        const float as[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
        for (int j = 0; j < 3; ++j) {
            const float v0 = vs[j], v1 = vs[j + 1];
            const ImVec2 l0 = Map(q, 0.06f, v0), m0 = Map(q, 0.5f, v0), r0 = Map(q, 0.94f, v0);
            const ImVec2 l1 = Map(q, 0.06f, v1), m1 = Map(q, 0.5f, v1), r1 = Map(q, 0.94f, v1);
            const ImU32 e0 = Col(90, 150, 255, 0.0f);
            const ImU32 c0 = Col(120, 180, 255, a * as[j]), c1 = Col(120, 180, 255, a * as[j + 1]);
            QuadGrad(dl, l0, m0, m1, l1, e0, c0, c1, e0);
            QuadGrad(dl, m0, r0, r1, m1, c0, e0, e0, c1);
        }
    }
    // Where the strike enters and grounds: a soft pool of light on the mat
    // rather than a disc. It swells and dies with the flash, ahead of the
    // strands' own fade.
    {
        const float flash = std::pow(bright, 1.6f);
        SoftGlow(dl, q, 0.5f, glow_v * 0.5f,        0.62f, glow_v * 1.9f, 140, 195, 255, 0.26f * flash);
        SoftGlow(dl, q, 0.5f, 1.0f - glow_v * 0.5f, 0.70f, glow_v * 2.1f, 165, 210, 255, 0.32f * flash);
    }

    // The bundle: up to five main strands, dropping out one by one as it fades.
    const int mains = 2 + (int)std::ceil(3.0f * bright);
    static thread_local std::vector<ImVec2> pts, br;
    for (int k = 0; k < mains; ++k) {
        uint32_t s = Hash(seed ^ (uint32_t)(k * 0x27D4EB2Du) ^ (frame * 0x165667B1u));
        // Spread across the column rather than pinched to its centre line: the
        // strands run side by side like a bundle, not a spindle.
        const float lane = ((float)k + 0.5f) / (float)mains;
        const float u0 = 0.18f + 0.64f * (0.6f * lane + 0.4f * Rnd(s));
        const float u1 = 0.18f + 0.64f * (0.6f * lane + 0.4f * Rnd(s));
        Strand(pts, ImVec2(u0, -0.02f), ImVec2(u1, 1.02f), rough, levels, s, aspect);
        const float sb = (k == 0 ? 1.0f : 0.55f + 0.35f * Rnd(s)) * bright;
        DrawStrand(dl, q, pts, k == 0 ? width * 1.3f : width, sb, 0.06f);
        // Forks: short offshoots that leave the strand heading down and outward.
        const int forks = (int)((2.0f + Rnd(s) * 3.0f) * fork_k);
        for (int f = 0; f < forks; ++f) {
            const size_t at = 4 + (size_t)(Rnd(s) * (float)(pts.size() - 8));
            const ImVec2 o = pts[at];
            const float du = (Rnd(s) - 0.5f) * 0.70f, dv = (0.06f + 0.16f * Rnd(s)) / fork_k;
            ImVec2 end(o.x + du, o.y + dv);
            end.x = end.x < -0.05f ? -0.05f : (end.x > 1.05f ? 1.05f : end.x);
            Strand(br, o, end, 0.22f, 4, s, aspect);
            DrawStrand(dl, q, br, width * 0.65f, sb * 0.6f, 0.35f);
        }
    }
}

// ── Lingering wash ───────────────────────────────────────────────────────────
// Lies under whatever stands in the zone. Bled a little past the zone's frame so
// it still reads around the edges of a card sitting on it.
void Wash(ImDrawList* dl, const ImVec2 q_in[4], float a, bool sealed) {
    if (a <= 0.01f) return;
    ImVec2 q[4];
    for (int i = 0; i < 4; ++i) {
        const ImVec2 c((q_in[0].x + q_in[2].x) * 0.5f, (q_in[0].y + q_in[2].y) * 0.5f);
        q[i] = ImVec2(c.x + (q_in[i].x - c.x) * 1.07f, c.y + (q_in[i].y - c.y) * 1.07f);
    }
    const ImVec2 c = Map(q, 0.5f, 0.5f);
    // Darker rim, lighter heart — the old filter's look, without its texture.
    const ImU32 rim  = sealed ? Col(10, 6, 10, 0.72f * a)  : Col(28, 30, 40, 0.70f * a);
    const ImU32 core = sealed ? Col(40, 14, 20, 0.50f * a) : Col(78, 80, 94, 0.50f * a);
    dl->AddQuadFilled(q[0], q[1], q[2], q[3], rim);
    // Heart: a softer inner quad.
    ImVec2 in[4];
    for (int i = 0; i < 4; ++i) in[i] = ImVec2(c.x + (q[i].x - c.x) * 0.55f, c.y + (q[i].y - c.y) * 0.55f);
    for (int i = 0; i < 4; ++i)
        QuadGrad(dl, q[i], q[(i + 1) & 3], in[(i + 1) & 3], in[i],
                 Col(0, 0, 0, 0.0f), Col(0, 0, 0, 0.0f), core, core);
    dl->AddQuadFilled(in[0], in[1], in[2], in[3], core);
    if (sealed) {
        // The zone is unusable: a crimson X laid in the zone's own plane.
        const ImVec2 x0 = Map(q, 0.16f, 0.14f), x1 = Map(q, 0.84f, 0.86f);
        const ImVec2 x2 = Map(q, 0.84f, 0.14f), x3 = Map(q, 0.16f, 0.86f);
        const float w = Len(q[0], q[1]) * 0.022f + 0.8f;
        dl->AddLine(x0, x1, Col(200, 40, 60, 0.75f * a), w);
        dl->AddLine(x2, x3, Col(200, 40, 60, 0.75f * a), w);
        dl->AddQuad(q_in[0], q_in[1], q_in[2], q_in[3], Col(210, 50, 70, 0.65f * a), w * 0.8f);
    } else {
        dl->AddQuad(q_in[0], q_in[1], q_in[2], q_in[3], Col(170, 175, 195, 0.45f * a),
                    Len(q[0], q[1]) * 0.012f + 0.6f);
    }
}

// ── Crackling arcs ───────────────────────────────────────────────────────────
// Small sparks that live a moment and reappear elsewhere in the zone. Four slots,
// each on its own staggered cycle; within a cycle the arc is lit for the first
// third and dark for the rest, so the zone fizzes rather than buzzes. Drawn over
// the card standing in the zone, faintly enough that its art still reads.
void Arcs(ImDrawList* dl, const ImVec2 q[4], float now, float a, uint32_t seed, bool sealed) {
    if (a <= 0.01f) return;
    const float wpx = Len(q[3], q[2]);
    const float hpx = 0.5f * (Len(q[0], q[3]) + Len(q[1], q[2]));
    const float aspect = hpx > 1.0f ? wpx / hpx : 0.7f;
    const float width = wpx * 0.010f + 0.5f;
    const int slots = sealed ? 2 : 4;
    const float period = sealed ? 0.95f : 0.62f;
    static thread_local std::vector<ImVec2> pts, br;
    for (int k = 0; k < slots; ++k) {
        const float off = (float)k / (float)slots + 0.13f * (float)(Hash(seed + k) & 7) / 7.0f;
        const float ph  = now / period + off;
        const uint32_t cyc = (uint32_t)std::floor(ph);
        const float in = ph - std::floor(ph);
        if (in > 0.34f) continue;
        uint32_t s = Hash(seed ^ (uint32_t)(k * 0x9E3779B1u) ^ (cyc * 0x85EBCA6Bu));
        const float life = in / 0.34f;
        float b = (life < 0.15f) ? life / 0.15f : 1.0f - (life - 0.15f) / 0.85f;
        uint32_t fl = Hash(s ^ (uint32_t)(now * 30.0f));
        b *= (0.65f + 0.35f * Rnd(fl)) * a;
        const float cu = 0.15f + 0.70f * Rnd(s), cv = 0.12f + 0.76f * Rnd(s);
        const float ang = Rnd(s) * 6.2831853f, l = 0.22f + 0.28f * Rnd(s);
        const ImVec2 p0(cu - std::cos(ang) * l * 0.5f, cv - std::sin(ang) * l * 0.5f * aspect);
        const ImVec2 p1(cu + std::cos(ang) * l * 0.5f, cv + std::sin(ang) * l * 0.5f * aspect);
        Strand(pts, p0, p1, 0.30f, 4, s, aspect);
        // Muted and grey, like the film: this is suppression, not a strike.
        ImVec2 buf[24];
        const int n = (int)pts.size() < 24 ? (int)pts.size() : 24;
        for (int i = 0; i < n; ++i) buf[i] = Map(q, pts[i].x, pts[i].y);
        if (sealed) {
            Ribbon(dl, buf, n, 0.0f,          width * 3.0f, 255, 70, 80,   0.22f * b, 0.25f);
            Ribbon(dl, buf, n, width * 0.30f, width * 0.6f, 255, 190, 190, 0.80f * b, 0.25f);
        } else {
            Ribbon(dl, buf, n, 0.0f,          width * 3.0f, 170, 190, 230, 0.22f * b, 0.25f);
            Ribbon(dl, buf, n, width * 0.30f, width * 0.6f, 225, 230, 245, 0.85f * b, 0.25f);
        }
        if (Rnd(s) < 0.6f) {
            const ImVec2 o = pts[2 + (size_t)(Rnd(s) * (float)(pts.size() - 4))];
            const float a2 = ang + (Rnd(s) - 0.5f) * 1.8f, l2 = l * (0.25f + 0.25f * Rnd(s));
            Strand(br, o, ImVec2(o.x + std::cos(a2) * l2, o.y + std::sin(a2) * l2 * aspect), 0.3f, 3, s, aspect);
            const int m = (int)br.size() < 24 ? (int)br.size() : 24;
            for (int i = 0; i < m; ++i) buf[i] = Map(q, br[i].x, br[i].y);
            if (sealed) Ribbon(dl, buf, m, width * 0.2f, width * 0.5f, 255, 170, 170, 0.55f * b, 0.4f);
            else        Ribbon(dl, buf, m, width * 0.2f, width * 0.5f, 210, 215, 235, 0.55f * b, 0.4f);
        }
    }
}

} // namespace kaidan::zonefx
