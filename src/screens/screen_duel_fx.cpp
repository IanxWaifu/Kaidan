// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_fx.cpp — the summon flourish: the ember burst and its particle
// update, the card activation glow, and the summon bloom.
//
// Split out of screen_duel.cpp. Unlike the cut-ins next door, this group DOES
// draw through the shared perspective helpers — the glow and bloom hug a card's
// tilted quad in 3D view — so it takes them from screen_duel_internal.hpp,
// which is exactly the state that had to be named before any of this could move.
//
// Every method here is already declared on ScreenDuel in screens/all_screens.hpp,
// so no public header changed.
// ─────────────────────────────────────────────────────────────────────────────
#include "screens/all_screens.hpp"
#include "screen_duel_internal.hpp"
#include "screen_duel_zonefx.hpp"
#include "ui/theme.hpp"
#include "ui/textures.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "audio/sfx.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <vector>

namespace kaidan {

using theme::S;

// Dev aid switch for the effects preview at the foot of UpdateSummonParticles.
// Defined in app.cpp.
extern bool g_dev_fx_demo;

// White → target tint sweep (parallel to SummonFlashColor but for an arbitrary
// colour). p=0 is white-hot; p=1 settles to (tr,tg,tb).
static ImU32 SweepColor(float tr, float tg, float tb, float p, int alpha) {
    p = p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
    int R = (int)(255 + (tr - 255) * p);
    int G = (int)(255 + (tg - 255) * p);
    int B = (int)(255 + (tb - 255) * p);
    if (alpha < 0)   alpha = 0;
    if (alpha > 255) alpha = 255;
    return IM_COL32(R, G, B, alpha);
}

// Tiny deterministic RNG for particle spread (no global state / includes needed).
static float SummonRand01() {
    static uint32_t s = 0x9E3779B9u;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return (s & 0xFFFFFF) / (float)0x1000000;
}

// ── The duel's particle pool ─────────────────────────────────────────────────
// Every spark, ember, mote, puff of dust and shard on the duel screen lives in
// this one fixed array: no allocation after start-up, dead particles are culled
// by swapping the last live one into their slot, and a spawn that finds the
// pool full is simply dropped (an effect a little thinner for a moment is
// better than a hitch).
//
// A particle is drawn as a soft dot when it is slow and as a short streak along
// its velocity when it is fast. ImDrawList has no additive blending, so the
// glow is faked the cheap way round: instead of stacking translucent circles,
// each dot is ONE small triangle fan whose centre carries the colour and whose
// rim carries the same colour at zero alpha — a real radial falloff for nine
// vertices. A wide faint fan under a small bright one reads as a glowing core.
enum : uint8_t {
    kFxStreak = 1,   // always drawn as a streak (a thrown spark)
    kFxShard  = 2,   // a tumbling hard-edged chip (card debris)
    kFxPull   = 4,   // sprung toward (ax,ay) until pull_t, then released
    kFxSoft   = 16,  // smoke and dust: no core, just a falloff
    kFxHome   = 8    // carried from (vx,vy) to (ax,ay) over its life, bowed by (rvx,rvy)
};
struct FxP {
    float x = 0, y = 0, vx = 0, vy = 0;
    float age = 0, life = 1;        // age < 0 = still waiting to launch
    float drag = 0, grav = 0;       // per second; px/s² (positive = down)
    float r0 = 1, r1 = 1;           // radius at birth → at death
    float turb = 0, phase = 0;      // wander strength (px/s²) and its phase
    float ax = 0, ay = 0, pull_t = 0, rvx = 0, rvy = 0;   // kFxPull only
    float alpha = 1;
    ImU32 c0 = IM_COL32_WHITE, c1 = IM_COL32_WHITE, c2 = IM_COL32_WHITE;  // colour over life
    uint8_t flags = 0;
};
static const int kFxCap = 1600;
static FxP g_fxp[kFxCap];
static int g_fxn = 0;

// The summon's ground ring: one thin ellipse running out across the mat.
// In 3D view it carries the zone's projected quad and is drawn as a circle ON
// that quad (onq); in Top Down it is the plain screen-space ellipse.
struct FxRing { float x, y, rx, ry, t, dur; ImU32 col; bool onq; ImVec2 q[4]; };
static const int kFxRingCap = 16;
static FxRing g_fxr[kFxRingCap];
static int    g_fxrn = 0;

static inline float FxR(float a, float b) { return a + (b - a) * SummonRand01(); }

// ── Laying effects on the 3D board ───────────────────────────────────────────
// A point given in a zone's own (u,v) — (0,0) its top-left corner, (1,1) its
// bottom-right — placed on the zone's projected quad (TL,TR,BR,BL) by bilinear
// interpolation: the same map PvMapUV applies to the cards. Values a little
// outside 0..1 run on along the quad's own edges, so something just off the
// card still lies on the mat's plane.
static inline ImVec2 FxQuadUV(const ImVec2 q[4], float u, float v) {
    const ImVec2 top(q[0].x + (q[1].x - q[0].x) * u, q[0].y + (q[1].y - q[0].y) * u);
    const ImVec2 bot(q[3].x + (q[2].x - q[3].x) * u, q[3].y + (q[2].y - q[3].y) * u);
    return ImVec2(top.x + (bot.x - top.x) * v, top.y + (bot.y - top.y) * v);
}
// How far a card reaches from the zone's centre, in the zone's (u,v). An upright
// card fills its zone (0.5, 0.5). A sideways one is that card turned a quarter
// turn: its height runs across the zone and overhangs it, its width runs up the
// zone's depth — the same figures DrawCardFitRotated lays a defense monster out
// with, so an effect on a sideways card covers the card and not the slot.
static void FxCardReachUV(const ImVec2 q[4], bool side, float& hu, float& hv) {
    hu = 0.5f; hv = 0.5f;
    if (!side) return;
    const float qw = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f;
    const float qh = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
    if (qw < 1.0f || qh < 1.0f) return;
    hu = qh * 0.5f / qw;
    hv = (560.0f / 816.0f) * 0.5f;
}
// A random point on the border of a card lying on the quad, and the direction
// away from the card's centre there — both ON the projected quad, so dust and
// light leave a tilted card along the table rather than along the screen.
// `s` returns where across the card it is, -1 (left edge) .. 1 (right edge).
static void FxEdgePointQ(const ImVec2 q[4], float hu, float hv,
                         float& ex, float& ey, float& nx, float& ny, float& s) {
    float t;
    const float e = SummonRand01();
    if (e < 0.42f) { s = FxR(-1.0f, 1.0f); t = (SummonRand01() < 0.5f) ? 1.0f : -1.0f; }   // top / bottom
    else           { t = FxR(-1.0f, 1.0f); s = (e < 0.71f) ? -1.0f : 1.0f; }               // left / right
    const ImVec2 p = FxQuadUV(q, 0.5f + s * hu, 0.5f + t * hv);
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    ex = p.x; ey = p.y;
    const float dx = p.x - c.x, dy = p.y - c.y;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d > 0.001f) { nx = dx / d; ny = dy / d; } else { nx = 0.0f; ny = -1.0f; }
}
// Point the shared projection (g_pv_*) at a quad for as long as this lives, the
// way the zone cell does for the card it is drawing, then put it back. Used by
// the effects preview so the bloom, glow and glint — which draw through PvRect /
// PvMap — land on a real zone there too. `ok` is false when there is no quad.
struct FxPvAim {
    bool ok = false, was_on = false;
    ImVec2 q[4], mn, mx;        // what was there before
    ImVec2 bb_mn, bb_mx;        // the quad's bounding box: the rect to hand the effect
    explicit FxPvAim(const ImVec2* nq) {
        if (!nq) return;
        ok = true; was_on = g_pv_on; mn = g_pv_min; mx = g_pv_max;
        for (int i = 0; i < 4; ++i) { q[i] = g_pv_q[i]; g_pv_q[i] = nq[i]; }
        bb_mn = bb_mx = nq[0];
        for (int i = 1; i < 4; ++i) {
            if (nq[i].x < bb_mn.x) bb_mn.x = nq[i].x;
            if (nq[i].y < bb_mn.y) bb_mn.y = nq[i].y;
            if (nq[i].x > bb_mx.x) bb_mx.x = nq[i].x;
            if (nq[i].y > bb_mx.y) bb_mx.y = nq[i].y;
        }
        g_pv_min = bb_mn; g_pv_max = bb_mx; g_pv_on = true;
    }
    ~FxPvAim() {
        if (!ok) return;
        g_pv_on = was_on; g_pv_min = mn; g_pv_max = mx;
        for (int i = 0; i < 4; ++i) g_pv_q[i] = q[i];
    }
};

static FxP* FxNew() {
    if (g_fxn >= kFxCap) return nullptr;
    FxP* p = &g_fxp[g_fxn++];
    *p = FxP{};
    p->phase = SummonRand01() * 6.2831853f;
    return p;
}

static inline ImU32 FxMix(ImU32 a, ImU32 b, float t) {
    const int ar = (int)((a >> IM_COL32_R_SHIFT) & 0xFF), br = (int)((b >> IM_COL32_R_SHIFT) & 0xFF);
    const int ag = (int)((a >> IM_COL32_G_SHIFT) & 0xFF), bg = (int)((b >> IM_COL32_G_SHIFT) & 0xFF);
    const int ab = (int)((a >> IM_COL32_B_SHIFT) & 0xFF), bb = (int)((b >> IM_COL32_B_SHIFT) & 0xFF);
    return IM_COL32(ar + (int)((br - ar) * t), ag + (int)((bg - ag) * t),
                    ab + (int)((bb - ab) * t), 255);
}
static inline ImU32 FxAlpha(ImU32 c, float a) {
    int al = (int)(a * 255.0f);
    if (al < 0) al = 0;
    if (al > 255) al = 255;
    return (c & ~IM_COL32_A_MASK) | ((ImU32)al << IM_COL32_A_SHIFT);
}

// A soft round dot: full colour at the centre, the same colour at zero alpha
// on the rim. Un-antialiased on purpose — its edge is already transparent.
static void FxDot(ImDrawList* dl, const ImVec2& uv, float x, float y, float rad, ImU32 col) {
    // Seen on screen the first sizes were specks: a soft dot loses most of its
    // apparent size to its own falloff, so the halo is drawn at twice the
    // nominal radius and a small solid core is laid in its middle. The core is
    // what the eye reads as the ember; the halo is its glow.
    rad *= 2.1f;
    dl->AddCircleFilled(ImVec2(x, y), rad * 0.20f, col, 8);
    static const float kc[8] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f };
    static const float ks[8] = { 0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f };
    const ImU32 rim = col & ~IM_COL32_A_MASK;
    dl->PrimReserve(24, 9);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(ImVec2(x, y), uv, col);
    for (int i = 0; i < 8; ++i)
        dl->PrimWriteVtx(ImVec2(x + kc[i] * rad, y + ks[i] * rad), uv, rim);
    for (int i = 0; i < 8; ++i) {
        dl->PrimWriteIdx((ImDrawIdx)b);
        dl->PrimWriteIdx((ImDrawIdx)(b + 1 + i));
        dl->PrimWriteIdx((ImDrawIdx)(b + 1 + ((i + 1) & 7)));
    }
}

// Smoke, dust, a glow: nothing but falloff, with a second ring so it is round
// in the middle rather than a cone.
static void FxSoft(ImDrawList* dl, float x, float y, float rad, ImU32 col) {
    static float kc[12], ks[12];
    static bool made = false;
    if (!made) { made = true; for (int i = 0; i < 12; ++i) { kc[i] = std::cos(i * 0.52359878f); ks[i] = std::sin(i * 0.52359878f); } }
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float al = (float)((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    if (al < 0.004f) return;
    const ImU32 mid = FxAlpha(col, al * 0.46f), rim = col & ~IM_COL32_A_MASK;
    dl->PrimReserve(12 * 9, 25);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(ImVec2(x, y), uv, col);
    for (int i = 0; i < 12; ++i) {
        dl->PrimWriteVtx(ImVec2(x + kc[i] * rad * 0.48f, y + ks[i] * rad * 0.48f), uv, mid);
        dl->PrimWriteVtx(ImVec2(x + kc[i] * rad, y + ks[i] * rad), uv, rim);
    }
    for (int i = 0; i < 12; ++i) {
        const unsigned int u = b + 1 + (unsigned)i * 2, v = b + 1 + (unsigned)((i + 1) % 12) * 2;
        const unsigned int t[9] = { b, u, v, u, u + 1, v + 1, u, v + 1, v };
        for (unsigned int k : t) dl->PrimWriteIdx((ImDrawIdx)k);
    }
}

// A streak: bright at the head (x,y), fading to nothing down a tail of `len`
// behind it along the unit direction (dx,dy), and to nothing at either side.
static void FxStreak(ImDrawList* dl, const ImVec2& uv, float x, float y,
                     float dx, float dy, float len, float wid, ImU32 col) {
    len *= 1.7f; wid *= 1.8f;      // same reason as FxDot: readable at board scale
    const ImU32 rim = col & ~IM_COL32_A_MASK;
    const float px = -dy * wid, py = dx * wid;
    dl->PrimReserve(12, 5);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(ImVec2(x - dx * len, y - dy * len), uv, rim);              // 0 tail
    dl->PrimWriteVtx(ImVec2(x, y), uv, col);                                    // 1 head
    dl->PrimWriteVtx(ImVec2(x + px, y + py), uv, rim);                          // 2 side
    dl->PrimWriteVtx(ImVec2(x - px, y - py), uv, rim);                          // 3 side
    dl->PrimWriteVtx(ImVec2(x + dx * wid * 1.6f, y + dy * wid * 1.6f), uv, rim); // 4 nose
    static const int ix[12] = { 0,2,1,  0,1,3,  2,4,1,  1,4,3 };
    for (int i = 0; i < 12; ++i) dl->PrimWriteIdx((ImDrawIdx)(b + ix[i]));
}

// Advance and paint the whole pool. `dt` arrives already frozen (0) while the
// entry curtain is up; it is clamped here so a hitch cannot fling everything
// off the screen in one step.
static void FxTick(ImDrawList* dl, float dt) {
    if (g_fxn == 0 && g_fxrn == 0) return;
    if (dt < 0.0f)  dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImVec2 scr = ImGui::GetIO().DisplaySize;
    const float fast = S(130.0f);          // px/s above which a dot becomes a streak
    const float max_len = S(26.0f);

    // Ground rings first, so the embers rise over them.
    for (int i = 0; i < g_fxrn; ) {
        FxRing& rg = g_fxr[i];
        rg.t += dt;
        if (rg.t >= rg.dur) { g_fxr[i] = g_fxr[--g_fxrn]; continue; }
        const float u  = rg.t / rg.dur;
        const float eo = 1.0f - (1.0f - u) * (1.0f - u);
        const float gr = 0.70f + 0.85f * eo;
        const float fd = (1.0f - u) * (1.0f - u);
        if (rg.onq) {
            // A circle on the mat, walked round in the zone's own (u,v) and put
            // through the quad: it foreshortens and leans exactly as the zone
            // does. rx is its radius in zone widths; v is scaled by the card's
            // aspect so equal steps in u and v are equal distances on the table.
            ImVec2 pts[36];
            const float ru = rg.rx * gr, rv = ru * (560.0f / 816.0f);
            for (int k = 0; k < 36; ++k) {
                const float an = (float)k * (6.2831853f / 36.0f);
                pts[k] = FxQuadUV(rg.q, 0.5f + std::cos(an) * ru, 0.5f + std::sin(an) * rv);
            }
            dl->AddPolyline(pts, 36, FxAlpha(rg.col, 0.16f * fd), ImDrawFlags_Closed, S(5.0f));
            dl->AddPolyline(pts, 36, FxAlpha(rg.col, 0.62f * fd), ImDrawFlags_Closed,
                            S(0.8f) + S(1.6f) * (1.0f - u));
            ++i;
            continue;
        }
        const ImVec2 c(rg.x, rg.y), rad(rg.rx * gr, rg.ry * gr);
        dl->AddEllipse(c, rad, FxAlpha(rg.col, 0.16f * fd), 0.0f, 36, S(5.0f));
        dl->AddEllipse(c, rad, FxAlpha(rg.col, 0.62f * fd), 0.0f, 36, S(0.8f) + S(1.6f) * (1.0f - u));
        ++i;
    }

    for (int i = 0; i < g_fxn; ) {
        FxP& p = g_fxp[i];
        p.age += dt;
        if (p.age >= p.life) { g_fxp[i] = g_fxp[--g_fxn]; continue; }   // cull in place
        ++i;
        if (p.age < 0.0f) continue;                                     // not launched yet

        float mvx = 0.0f, mvy = 0.0f;                                   // how it is moving, for the streaks
        if (p.flags & kFxHome) {
            const float ox = p.x, oy = p.y;
            // A path, not a push: it has to arrive at the pile when its life
            // ends. It lifts away slowly and is drawn in faster.
            const float u = p.age / p.life;
            const float e = u * u * (2.2f - 1.2f * u);
            const float b = std::sin(u * 3.14159265f);
            p.x = p.vx + (p.ax - p.vx) * e + p.rvx * b + std::sin(p.phase + p.age * 8.0f) * p.turb * b;
            p.y = p.vy + (p.ay - p.vy) * e + p.rvy * b + std::cos(p.phase * 1.7f + p.age * 6.0f) * p.turb * 0.6f * b;
            if (dt > 0.0f) { mvx = (p.x - ox) / dt; mvy = (p.y - oy) / dt; }
        } else {
        if (p.flags & kFxPull) {
            if (p.age < p.pull_t) {
                p.vx += (p.ax - p.x) * 120.0f * dt;
                p.vy += (p.ay - p.y) * 120.0f * dt;
            } else {
                p.flags = (uint8_t)(p.flags & ~kFxPull);
                p.vx = p.rvx; p.vy = p.rvy;
            }
        }
        p.vy += p.grav * dt;
        if (p.turb != 0.0f) {
            p.vx += std::sin(p.phase + p.age * 9.0f) * p.turb * dt;
            p.vy += std::cos(p.phase * 1.7f + p.age * 7.0f) * p.turb * 0.5f * dt;
        }
        const float damp = 1.0f / (1.0f + p.drag * dt);
        p.vx *= damp; p.vy *= damp;
        p.x += p.vx * dt; p.y += p.vy * dt;
        mvx = p.vx; mvy = p.vy;
        }

        if (p.x < -max_len || p.y < -max_len || p.x > scr.x + max_len || p.y > scr.y + max_len)
            continue;
        const float u = p.age / p.life;
        const float k = 1.0f - u;
        // Quick fade in, then a fall-off that holds its brightness a while
        // before letting go — an ember, not a linear dissolve.
        float a = p.alpha * k * (2.0f - k);
        if (u < 0.10f) a *= u / 0.10f;
        if (a < 0.02f) continue;                                        // nothing to see
        const ImU32 col = (u < 0.35f) ? FxMix(p.c0, p.c1, u / 0.35f)
                                      : FxMix(p.c1, p.c2, (u - 0.35f) / 0.65f);
        const float rad = p.r0 + (p.r1 - p.r0) * u;

        if (p.flags & kFxShard) {
            const float ang = p.phase + p.age * ((p.flags & kFxHome) ? 5.0f : 6.0f + p.turb);
            const float cs = std::cos(ang) * rad, sn = std::sin(ang) * rad;
            dl->AddTriangleFilled(ImVec2(p.x + cs, p.y + sn),
                                  ImVec2(p.x - sn * 0.7f, p.y + cs * 0.7f),
                                  ImVec2(p.x - cs * 0.6f + sn * 0.5f, p.y - sn * 0.6f - cs * 0.5f),
                                  FxAlpha(col, a));
            continue;
        }
        if (p.flags & kFxSoft) { FxSoft(dl, p.x, p.y, rad, FxAlpha(col, a)); continue; }
        const float sp2 = mvx * mvx + mvy * mvy;
        if ((p.flags & kFxStreak) || sp2 > fast * fast) {
            const float sp = std::sqrt(sp2);
            if (sp > 1.0f) {
                float len = sp * ((p.flags & kFxStreak) ? 0.070f : ((p.flags & kFxHome) ? 0.026f : 0.045f));
                if (len < rad * 2.5f) len = rad * 2.5f;
                if (len > max_len)    len = max_len;
                const float dx = mvx / sp, dy = mvy / sp;
                FxStreak(dl, uv, p.x, p.y, dx, dy, len,        rad * 2.6f, FxAlpha(col, a * 0.40f));
                FxStreak(dl, uv, p.x, p.y, dx, dy, len * 0.7f, rad * 1.1f, FxAlpha(p.c0, a));
                continue;
            }
        }
        FxDot(dl, uv, p.x, p.y, rad * 3.6f, FxAlpha(col, a * 0.42f));   // glow
        FxDot(dl, uv, p.x, p.y, rad * 1.5f, FxAlpha(FxMix(col, p.c0, 0.5f), a));   // core
    }
}

// A point on the border of the box (cx,cy,hw,hh), and the outward direction
// there — the place light, dust and motes leave or meet a card.
static void FxEdgePoint(float cx, float cy, float hw, float hh,
                        float& ex, float& ey, float& nx, float& ny) {
    const float e = SummonRand01();
    if (e < 0.42f) {                                   // top / bottom
        ex = cx + FxR(-hw, hw);
        const bool bot = SummonRand01() < 0.5f;
        ey = bot ? cy + hh : cy - hh;
    } else {                                           // left / right
        ey = cy + FxR(-hh, hh);
        ex = (e < 0.71f) ? cx - hw : cx + hw;
    }
    float dx = ex - cx, dy = ey - cy;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d > 0.001f) { nx = dx / d; ny = dy / d; } else { nx = 0.0f; ny = -1.0f; }
}

// ── Spawners used by screen_duel.cpp (declared in screen_duel_internal.hpp) ──
// ── Cards coming apart ───────────────────────────────────────────────────────
// The card is drawn as a fine grid, and every grid point carries a number (its
// "field") saying when it goes. A front runs up through those numbers: points it
// has passed are gone, points just ahead of it are charred, and a second pass
// lights a narrow band along it. No shader, so it is the same on every renderer.
static float XHash(int x, int y, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}
static float XNoise(float x, float y, uint32_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = (int)fx, iy = (int)fy;
    float u = x - fx, v = y - fy;
    u = u * u * (3.0f - 2.0f * u); v = v * v * (3.0f - 2.0f * v);
    const float a = XHash(ix, iy, seed), b = XHash(ix + 1, iy, seed);
    const float c = XHash(ix, iy + 1, seed), d = XHash(ix + 1, iy + 1, seed);
    return (a + (b - a) * u) * (1.0f - v) + (c + (d - c) * u) * v;
}
static float XSmooth(float a, float b, float x) {
    x = (x - a) / (b - a);
    x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
    return x * x * (3.0f - 2.0f * x);
}
// 0 on the card's border, 1 at its middle, in the card's own proportions.
static float XEdge(float u, float v) {
    const float a = 0.686f;
    float d = u * a;
    if ((1.0f - u) * a < d) d = (1.0f - u) * a;
    if (v < d)        d = v;
    if (1.0f - v < d) d = 1.0f - v;
    return d / (a * 0.5f);
}
enum class XMode : uint8_t { Fire, Banish, Form };
static float XField(XMode m, float u, float v, uint32_t seed, float bu, float bv) {
    const float n = 0.62f * XNoise(u * 6.0f, v * 8.7f, seed) + 0.38f * XNoise(u * 15.0f, v * 22.0f, seed + 7u);
    if (m == XMode::Banish) {
        // The side nearest the tear goes first, in ragged pieces.
        const float along = 0.5f - ((u - 0.5f) * bu + (v - 0.5f) * bv) * 0.72f;
        return 0.52f * n + 0.48f * along;
    }
    return 0.58f * XEdge(u, v) + 0.42f * n;
}
static inline ImU32 XCol(float r, float g, float b, float a) {
    auto c = [](float x) { return (int)(x < 0.0f ? 0.0f : (x > 255.0f ? 255.0f : x)); };
    return IM_COL32(c(r), c(g), c(b), c(a * 255.0f));
}
static const int kXU = 34, kXV = 48, kXN = (kXU + 1) * (kXV + 1);
// The grid's numbers never change while a card goes, so they are worked out once.
static void XFieldGrid(XMode m, uint32_t seed, float bu, float bv, float* f) {
    for (int j = 0; j <= kXV; ++j)
        for (int i = 0; i <= kXU; ++i)
            f[j * (kXU + 1) + i] = XField(m, (float)i / kXU, (float)j / kXV, seed, bu, bv);
}
// Draws the grid cells that have something in them, and only those.
static void XEmit(ImDrawList* dl, const ImVec2* P, const ImU32* col, bool textured, bool flip) {
    static uint16_t id[kXN];
    static uint8_t  cell[kXU * kXV], used[kXN];
    std::memset(used, 0, sizeof(used));
    int nc = 0, nv = 0;
    for (int j = 0; j < kXV; ++j)
        for (int i = 0; i < kXU; ++i) {
            const int a = j * (kXU + 1) + i, d = a + kXU + 1;
            const bool on = ((col[a] | col[a + 1] | col[d] | col[d + 1]) & IM_COL32_A_MASK) != 0;
            cell[j * kXU + i] = on;
            if (on) { ++nc; used[a] = used[a + 1] = used[d] = used[d + 1] = 1; }
        }
    if (!nc) return;
    for (int k = 0; k < kXN; ++k) if (used[k]) id[k] = (uint16_t)nv++;
    dl->PrimReserve(nc * 6, nv);
    const unsigned int base = dl->_VtxCurrentIdx;
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    for (int k = 0; k < kXN; ++k) {
        if (!used[k]) continue;
        float u = (float)(k % (kXU + 1)) / kXU, v = (float)(k / (kXU + 1)) / kXV;
        if (flip) { u = 1.0f - u; v = 1.0f - v; }
        dl->PrimWriteVtx(P[k], textured ? ImVec2(u, v) : white, col[k]);
    }
    for (int j = 0; j < kXV; ++j)
        for (int i = 0; i < kXU; ++i) {
            if (!cell[j * kXU + i]) continue;
            const int k = j * (kXU + 1) + i;
            const unsigned int a = base + id[k], b = base + id[k + 1], d = base + id[k + kXU + 1], e = base + id[k + kXU + 2];
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)e);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)e); dl->PrimWriteIdx((ImDrawIdx)d);
        }
}
// P = where each grid point is on screen. gone / glow (both optional) are a
// further fade and a cold light per point, for a card being pulled out of shape.
static void XMesh(ImDrawList* dl, ImTextureID tex, const ImVec2* P, bool flip, XMode m, float front,
                  const float* f, uint32_t seed, float chill, float alpha,
                  const float* gone = nullptr, const float* glow = nullptr) {
    static ImU32 col[kXN];
    if (tex) {
        for (int k = 0; k < kXN; ++k) {
            const float x = f[k] - front;
            if (x <= 0.0f) { col[k] = 0; continue; }
            const float a = XSmooth(0.0f, 0.045f, x) * alpha * (gone ? 1.0f - gone[k] : 1.0f);
            if (m == XMode::Form) {
                // Smoke first, colour behind it.
                const float s = XSmooth(0.0f, 0.34f, x);
                col[k] = XCol(92.0f + 163.0f * s, 86.0f + 169.0f * s, 112.0f + 143.0f * s, a);
            } else if (m == XMode::Banish) {
                const float s = XSmooth(0.0f, 0.20f, x);
                col[k] = XCol((255.0f - 158.0f * chill) * (0.35f + 0.65f * s),
                              (255.0f - 160.0f * chill) * (0.36f + 0.64f * s),
                              (255.0f -  92.0f * chill) * (0.50f + 0.50f * s), a);
            } else {
                // Paper browning, then black, as the edge reaches it.
                const float s = XSmooth(0.01f, 0.26f, x);
                col[k] = XCol(22.0f + 233.0f * s, 12.0f + 243.0f * s * s, 9.0f + 246.0f * s * s * s, a);
            }
        }
        dl->PushTexture(tex);
        XEmit(dl, P, col, true, flip);
        dl->PopTexture();
    }
    // The light: hottest right on the front, with a wide low warmth thrown back
    // over the paper that has not caught yet.
    const float w = (m == XMode::Fire) ? 0.088f : 0.060f;
    for (int k = 0; k < kXN; ++k) {
        const float x = f[k] - front, d = (x - 0.018f) / w;
        const float keep = gone ? 1.0f - gone[k] : 1.0f;
        float g = (x < -0.05f || d > 2.2f) ? 0.0f : std::exp(-d * d * 2.6f) * alpha;
        if (g > 0.004f) {
            const int i = k % (kXU + 1), j = k / (kXU + 1);
            g *= 0.40f + 0.90f * XNoise((float)i * 0.42f, (float)j * 0.42f + front * 9.0f, seed + 31u);
        }
        if (m == XMode::Banish) {
            const float e = (g * 0.70f + (glow && x > 0.0f ? glow[k] : 0.0f)) * keep;
            col[k] = e < 0.004f ? 0 : XCol(112.0f + 60.0f * e, 116.0f + 70.0f * e, 236.0f, e);
        } else if (m == XMode::Form) {
            col[k] = g < 0.004f ? 0 : XCol(168.0f, 156.0f, 206.0f, g * 0.46f);
        } else {
            const bool hot = (m == XMode::Fire);
            const float back = x > 0.0f ? (hot ? 0.24f : 0.15f) * std::exp(-x * 7.0f) * alpha : 0.0f;
            const float e = g * (hot ? 1.0f : 0.92f) + back;
            // Deep red out at the rim of the glow, orange, then near white at its heart.
            col[k] = e < 0.004f ? 0 : XCol(200.0f + 55.0f * g, 34.0f + 176.0f * g * g, 14.0f + 120.0f * g * g * g * g, e);
        }
    }
    zonefx::Additive(dl, true);
    XEmit(dl, P, col, false, false);
    zonefx::Additive(dl, false);
}

// ── A skirt of light or dust around a card ───────────────────────────────────
// Rings that follow the card's border outward, with round corners. `sub` extra
// points go along each side for anything that varies along it.
struct SkirtPt { ImVec2 p, n; };
static const int kSkirtMax = 4 * (6 + 7);
static int SkirtPath(const ImVec2 q[4], int sub, SkirtPt* o) {
    static float cs[24], sn[24];
    static bool made = false;
    if (!made) {
        made = true;
        for (int i = 0; i < 24; ++i) {               // corner by corner: TL, TR, BR, BL
            const float a = 3.14159265f + 1.5707963f * ((float)(i / 6) + (float)(i % 6) / 5.0f);
            cs[i] = std::cos(a); sn[i] = std::sin(a) * 0.80f;
        }
    }
    const float cx = (q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f, cy = (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f;
    int n = 0;
    for (int e = 0; e < 4; ++e) {
        const ImVec2 &a = q[e], &b = q[(e + 1) & 3];
        for (int i = 0; i < 6; ++i)
            o[n++] = SkirtPt{ ImVec2(a.x + (cx - a.x) * 0.03f, a.y + (cy - a.y) * 0.03f), ImVec2(cs[e * 6 + i], sn[e * 6 + i]) };
        for (int i = 1; i <= sub; ++i) {
            const float t = (float)i / (sub + 1);
            const ImVec2 p(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
            o[n++] = SkirtPt{ ImVec2(p.x + (cx - p.x) * 0.03f, p.y + (cy - p.y) * 0.03f), ImVec2(cs[e * 6 + 5], sn[e * 6 + 5]) };
        }
    }
    return n;
}
// r[] = how far out each ring lies, a[] = its strength; mod(i, n) varies it round
// the border.
template <class F>
static void Skirt(ImDrawList* dl, const ImVec2 q[4], int sub, const float* r, const float* a, int rings, ImU32 c, F mod) {
    SkirtPt pt[kSkirtMax];
    const int n = SkirtPath(q, sub, pt);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(n * (rings - 1) * 6, n * rings);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const float k = mod(i, n);
        for (int j = 0; j < rings; ++j)
            dl->PrimWriteVtx(ImVec2(pt[i].p.x + pt[i].n.x * r[j], pt[i].p.y + pt[i].n.y * r[j]), white, FxAlpha(c, a[j] * k));
    }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j + 1 < rings; ++j) {
            const unsigned int k = b + (unsigned)(i * rings + j), m = b + (unsigned)(((i + 1) % n) * rings + j);
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}

struct XGhost {
    dfx::Exit kind; uint32_t code; bool face_up, flip; ImVec2 q[4];
    float t, dur, tx, ty, dx, dy, bu, bv, owed; uint32_t seed;
    std::vector<float> f;      // the grid's numbers (XFieldGrid)
};
static std::vector<XGhost> g_exits;
struct XTear { float x, y, t, hold; uint32_t seed; float half; };   // half: half a card's height
static std::vector<XTear> g_tears;
static float g_jolt_t = -1.0f, g_jolt_amp = 0.0f, g_jolt_dx = 0.0f, g_jolt_dy = 1.0f;

static float XDur(dfx::Exit k) {
    const float base = (k == dfx::Exit::Fire) ? 0.50f : 0.58f;
    return base / settings::CardSpeedScale();
}
static float XCarry() { return 0.42f / settings::CardSpeedScale(); }

static constexpr float kTearShut = 0.16f, kTearWait = 0.05f;

// The rift over the banished pile: two torn lips with somewhere else between
// them. It snaps open past its size and settles, and shuts sideways first, down
// to a line of light.
static void DrawTear(ImDrawList* dl, const XTear& tr) {
    ImVec2 q[4];
    if (!DuelZoneQuadNear(tr.x, tr.y, q, nullptr, nullptr)) {
        const float h = tr.half, w = h * 0.686f;       // Top Down: a card is as big as its zone
        q[0] = ImVec2(tr.x - w, tr.y - h); q[1] = ImVec2(tr.x + w, tr.y - h);
        q[2] = ImVec2(tr.x + w, tr.y + h); q[3] = ImVec2(tr.x - w, tr.y + h);
    }
    const float wait = kTearWait / settings::CardSpeedScale();
    const float iu  = std::min(1.0f, std::max(0.0f, (tr.t - wait) / 0.16f));
    const float in  = XSmooth(0.0f, 0.75f, iu) * (1.0f + 0.30f * std::sin(iu * 3.14159265f));
    const float out = 1.0f - XSmooth(tr.hold, tr.hold + kTearShut, tr.t);
    if (in <= 0.01f || out <= 0.0f) return;
    const float wide = in * out * out, tall = (0.40f + 0.60f * std::min(1.0f, in)) * (0.45f + 0.55f * out);
    const int N = 24, R = 4;
    float lo[N + 1], hi[N + 1], vv[N + 1], en[N + 1];
    for (int i = 0; i <= N; ++i) {
        const float t = (float)i / N;
        en[i] = std::pow(std::sin(t * 3.14159265f), 0.75f);
        vv[i] = 0.5f + (t - 0.5f) * 0.66f * tall;
        const float c = 0.5f + (t - 0.5f) * 0.07f + 0.035f * std::sin(t * 7.0f + (float)(tr.seed & 7u));
        // Each lip is torn on its own, big bites with small teeth over them.
        auto lip = [&](int s) {
            const float n = 0.55f + 0.65f * XNoise(t * 5.0f, (float)s * 9.0f + tr.t * 1.6f, tr.seed) + 0.34f * (XHash(i, s, tr.seed) - 0.5f);
            return 0.118f * n * en[i] * wide;
        };
        lo[i] = c - lip(3); hi[i] = c + lip(9);
    }
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    // Inside: near black, with cold light turning slowly in the depth of it.
    dl->PrimReserve(N * R * 6, (N + 1) * (R + 1));
    unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i <= N; ++i)
        for (int j = 0; j <= R; ++j) {
            const float x = (float)j / R, e = std::fabs(x - 0.5f) * 2.0f;
            float n = XNoise(vv[i] * 9.0f + tr.t * 2.0f, x * 2.4f - tr.t * 2.6f, tr.seed + 5u);
            n = n * n * (1.0f - 0.5f * e);
            dl->PrimWriteVtx(FxQuadUV(q, lo[i] + (hi[i] - lo[i]) * x, vv[i]), white,
                             XCol(5.0f + 92.0f * n, 4.0f + 62.0f * n, 16.0f + 190.0f * n, 0.98f));
        }
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < R; ++j) {
            const unsigned int k = b + (unsigned)(i * (R + 1) + j), m = k + R + 1;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
    // Its lips: a hard thin edge, light falling off both ways from it, and a few
    // threads that reach out and snap back.
    zonefx::Additive(dl, true);
    const float lit = std::min(1.0f, in) * (0.35f + 0.65f * out);
    static const float kr[4] = { -0.050f, 0.0f, 0.020f, 0.105f };
    static const float ka[4] = { 0.0f, 0.95f, 0.42f, 0.0f };
    dl->PrimReserve(2 * N * 3 * 6, 2 * (N + 1) * 4);
    b = dl->_VtxCurrentIdx;
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i <= N; ++i) {
            const float f = 0.62f + 0.55f * XNoise((float)i * 0.8f + tr.t * 11.0f, (float)s * 5.0f, tr.seed + 9u);
            for (int j = 0; j < 4; ++j) {
                const float u = s ? hi[i] + kr[j] * en[i] : lo[i] - kr[j] * en[i];
                const float hot = j == 1 ? 1.0f : 0.0f;
                dl->PrimWriteVtx(FxQuadUV(q, u, vv[i]), white, XCol(96.0f + 96.0f * hot, 98.0f + 104.0f * hot, 232.0f + 20.0f * hot, ka[j] * f * lit * (0.25f + 0.75f * en[i])));
            }
        }
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i < N; ++i)
            for (int j = 0; j < 3; ++j) {
                const unsigned int k = b + (unsigned)(s * (N + 1) * 4 + i * 4 + j), m = k + 4;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    const int beat = (int)(tr.t * 20.0f);
    for (int k = 0; k < 3; ++k) {
        const uint32_t hs = tr.seed + (uint32_t)(beat + k * 7) * 131u;
        if (XHash(k, 1, hs) < 0.45f) continue;
        const int   i0 = 4 + (int)(XHash(k, 2, hs) * (float)(N - 8));
        const float dir = XHash(k, 3, hs) < 0.5f ? -1.0f : 1.0f;
        ImVec2 p[5];
        float u = dir > 0.0f ? hi[i0] : lo[i0], v = vv[i0];
        for (int s = 0; s < 5; ++s) {
            p[s] = FxQuadUV(q, std::min(0.95f, std::max(0.05f, u)), std::min(0.93f, std::max(0.07f, v)));
            u += dir * (0.030f + 0.045f * XHash(k, 10 + s, hs));
            v += (XHash(k, 20 + s, hs) - 0.5f) * 0.10f;
        }
        for (int s = 0; s < 4; ++s)
            dl->AddLine(p[s], p[s + 1], XCol(168.0f, 172.0f, 250.0f, 0.70f * lit * (1.0f - 0.22f * (float)s)), S(1.0f));
    }
    // Shut: what is left is a line of light, gone a moment later.
    const float seam = 4.0f * out * (1.0f - out);
    if (seam > 0.02f)
        dl->AddLine(FxQuadUV(q, 0.5f - 0.02f, vv[1]), FxQuadUV(q, 0.5f + 0.02f, vv[N - 1]), XCol(206.0f, 208.0f, 255.0f, seam), S(1.6f));
    zonefx::Additive(dl, false);
}

// ── The ribbon behind a card on its way home ─────────────────────────────────
struct XTrail { uint32_t key; int n; float w; int stamp; bool dusk; ImVec2 p[26]; float age[26]; };
static std::vector<XTrail> g_trails;
static constexpr float kTrailLife = 0.30f;
static void DrawTrail(ImDrawList* dl, const XTrail& t) {
    if (t.n < 2) return;
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    zonefx::Additive(dl, true);
    for (int L = 0; L < 2; ++L) {                    // a wide faint sheet, a narrow bright spine
        dl->PrimReserve((t.n - 1) * 12, t.n * 3);
        const unsigned int b = dl->_VtxCurrentIdx;
        for (int i = 0; i < t.n; ++i) {
            const ImVec2 &a = t.p[std::max(0, i - 1)], &c = t.p[std::min(t.n - 1, i + 1)];
            float dx = c.x - a.x, dy = c.y - a.y;
            const float l = std::sqrt(dx * dx + dy * dy);
            if (l > 0.01f) { dx /= l; dy /= l; }
            const float k = std::max(0.0f, 1.0f - t.age[i] / kTrailLife);
            const float hw = t.w * (L ? 0.10f : 0.44f) * (0.25f + 0.75f * k), al = (L ? 0.34f : 0.34f) * k * k;
            const ImU32 c0 = t.dusk ? (L ? XCol(214, 150, 104, al * 0.55f) : XCol(142, 44, 46, al * 0.80f))
                                    : (L ? XCol(255, 226, 160, al) : XCol(226, 150, 62, al)), c1 = c0 & ~IM_COL32_A_MASK;
            dl->PrimWriteVtx(ImVec2(t.p[i].x - dy * hw, t.p[i].y + dx * hw), white, c1);
            dl->PrimWriteVtx(t.p[i], white, c0);
            dl->PrimWriteVtx(ImVec2(t.p[i].x + dy * hw, t.p[i].y - dx * hw), white, c1);
        }
        for (int i = 0; i + 1 < t.n; ++i)
            for (int s = 0; s < 2; ++s) {
                const unsigned int k = b + (unsigned)(i * 3 + s), m = k + 3;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    }
    zonefx::Additive(dl, false);
}
static void AgeTrail(XTrail& t, float dt) {
    int drop = 0;
    for (int i = 0; i < t.n; ++i) { t.age[i] += dt; if (t.age[i] >= kTrailLife) drop = i + 1; }
    if (drop) { t.n -= drop; for (int i = 0; i < t.n; ++i) { t.p[i] = t.p[i + drop]; t.age[i] = t.age[i + drop]; } }
}

// The dust a landing pushes out along the table: one ragged wave off the card's
// border, thinning as it goes.
struct XWave { ImVec2 q[4]; float t, dur, reach, a; uint32_t seed; };
static std::vector<XWave> g_waves;
static void DrawWave(ImDrawList* dl, const XWave& w) {
    const float u = w.t / w.dur, eo = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
    const float far_ = w.reach * (0.22f + 0.78f * eo), fd = (1.0f - u) * (1.0f - u) * w.a;
    const float r[5] = { far_ * 0.10f * eo, far_ * 0.42f, far_ * 0.70f, far_ * 0.88f, far_ };
    const float a[5] = { 0.04f * fd, 0.34f * fd, 0.80f * fd, 0.34f * fd, 0.0f };
    Skirt(dl, w.q, 6, r, a, 5, IM_COL32(214, 184, 142, 255), [&](int i, int n) {
        const float t = 6.2831853f * (float)i / n;     // round the border, so the noise meets itself
        const float k = XNoise(4.0f + 3.4f * std::cos(t), 4.0f + 3.4f * std::sin(t) + u * 1.6f, w.seed);
        return 0.06f + 1.70f * k * k * k;
    });
}

// ── Material: a card that melts into light ───────────────────────────────────
struct XOrb {
    uint32_t code, seed; bool face_up, flip; ImVec2 q[4], c;
    float side, tx, ty, nx, ny, bow, lift, t, owed; bool in;
    dfx::Orb kind;
    std::vector<float> f;      // a Ritual's card frays along this (XFieldGrid)
};
static std::vector<XOrb> g_orbs;
// What each Summon's light is made of: haze, body, inner light, heart, and what the
// card turns to as it goes.
struct OrbLook { float out[3], mid[3], in[3], core[3], tint[3]; };
static const OrbLook kOrbLook[] = {
    { { 186,  92,  38 }, { 240, 164,  74 }, { 255, 212, 134 }, { 255, 244, 218 }, { 249, 197, 127 } },   // Tribute: gold
    { {  26,  70, 196 }, {  62, 134, 250 }, { 140, 200, 255 }, { 226, 243, 255 }, { 140, 190, 255 } },   // Link: blue
    { { 112, 122, 152 }, { 178, 188, 212 }, { 222, 229, 244 }, { 255, 255, 255 }, { 226, 232, 246 } },   // Synchro: silver
    { { 122, 132, 190 }, { 178, 186, 226 }, { 226, 231, 252 }, { 255, 255, 255 }, {  46,  38,  84 } },   // Xyz: night, pale at its edge
    { {  82,  26, 164 }, { 148,  66, 238 }, { 204, 146, 255 }, { 246, 228, 255 }, { 196, 142, 255 } },   // Fusion: purple
    { {  30,  72, 108 }, { 106, 152, 184 }, { 190, 216, 234 }, { 246, 252, 255 }, { 160, 186, 206 } },   // Ritual: the pale of a spirit
};
struct XSpent { ImVec2 q[4]; float t; };
static std::vector<XSpent> g_spent;
static constexpr float kOrbForm = 0.36f, kOrbFly = 0.46f, kOrbOut = 0.50f;

// Light with no edge to it: a round falloff drawn in enough rings to be smooth at
// any size. Call it with additive on.
static void Bloom(ImDrawList* dl, float x, float y, float rad, float r, float g, float b, float al, float tall = 1.0f) {
    if (al < 0.004f || rad < 1.0f) return;
    const int N = 32, K = 7;
    static float cs[N], sn[N], fall[K];
    static bool made = false;
    if (!made) {
        made = true;
        for (int i = 0; i < N; ++i) { cs[i] = std::cos(i * 6.2831853f / N); sn[i] = std::sin(i * 6.2831853f / N); }
        for (int k = 0; k < K; ++k) { const float d = (float)(k + 1) / K; fall[k] = std::exp(-d * d * 4.2f) * (1.0f - d * d); }
    }
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * 3 + N * 6 * (K - 1), 1 + N * K);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(ImVec2(x, y), uv, XCol(r, g, b, al));
    for (int k = 0; k < K; ++k) {
        const float d = rad * (float)(k + 1) / K;
        const ImU32 c = XCol(r, g, b, al * fall[k]);
        for (int i = 0; i < N; ++i) dl->PrimWriteVtx(ImVec2(x + cs[i] * d, y + sn[i] * d * tall), uv, c);
    }
    for (int i = 0; i < N; ++i) {
        const int n = (i + 1) % N;
        dl->PrimWriteIdx((ImDrawIdx)v0); dl->PrimWriteIdx((ImDrawIdx)(v0 + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(v0 + 1 + n));
        for (int k = 0; k + 1 < K; ++k) {
            const unsigned int a = v0 + 1 + (unsigned)(k * N + i), b2 = v0 + 1 + (unsigned)(k * N + n);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + N)); dl->PrimWriteIdx((ImDrawIdx)(b2 + N));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b2 + N)); dl->PrimWriteIdx((ImDrawIdx)b2);
        }
    }
}

// A veil of light along p[0] (its faded end) .. p[n-1], soft to both sides.
static void Veil(ImDrawList* dl, const ImVec2* p, int n, float half, float r, float g, float b, float al) {
    if (al < 0.004f || n < 2) return;
    static const float across[7] = { -1.0f, -0.62f, -0.28f, 0.0f, 0.28f, 0.62f, 1.0f };
    static const float lit[7]    = { 0.0f, 0.20f, 0.70f, 1.0f, 0.70f, 0.20f, 0.0f };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((n - 1) * 36, n * 7);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const ImVec2 &a = p[std::max(0, i - 1)], &c = p[std::min(n - 1, i + 1)];
        float dx = c.x - a.x, dy = c.y - a.y;
        const float l = std::sqrt(dx * dx + dy * dy);
        if (l > 0.01f) { dx /= l; dy /= l; }
        const float w = (float)i / (n - 1), hw = half * (0.18f + 0.82f * w), k = al * w * w * (3.0f - 2.0f * w);
        for (int j = 0; j < 7; ++j)
            dl->PrimWriteVtx(ImVec2(p[i].x - dy * hw * across[j], p[i].y + dx * hw * across[j]), uv, XCol(r, g, b, k * lit[j]));
    }
    for (int i = 0; i + 1 < n; ++i)
        for (int j = 0; j < 6; ++j) {
            const unsigned int k = v0 + (unsigned)(i * 7 + j), m = k + 7;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}

static inline void Bloom(ImDrawList* dl, float x, float y, float rad, const float c[3], float al, float tall = 1.0f) {
    Bloom(dl, x, y, rad, c[0], c[1], c[2], al, tall);
}

// A round body, or the bright band round one: ra[k] = how far out each ring lies,
// al[k] = its strength; mod(angle) varies it on the way round.
template <class M>
static void Rings(ImDrawList* dl, float x, float y, const float* ra, const float* al, int n, float r, float g, float b, M mod, float tall = 1.0f) {
    const int N = 40;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * (n - 1) * 6, N * n);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int i = 0; i < N; ++i) {
        const float a = i * 6.2831853f / N, cs = std::cos(a), sn = std::sin(a), m = mod(a);
        for (int k = 0; k < n; ++k) dl->PrimWriteVtx(ImVec2(x + cs * ra[k], y + sn * ra[k] * tall), uv, XCol(r, g, b, al[k] * m));
    }
    for (int i = 0; i < N; ++i)
        for (int k = 0; k + 1 < n; ++k) {
            const unsigned int a = v0 + (unsigned)(i * n + k), b2 = v0 + (unsigned)(((i + 1) % N) * n + k);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b2 + 1));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b2 + 1)); dl->PrimWriteIdx((ImDrawIdx)b2);
        }
}

// One star: a point of light, and the bright ones throw a thin cross.
static void Star(ImDrawList* dl, float x, float y, float r, float al, bool cross) {
    Bloom(dl, x, y, r * 2.6f, 214.0f, 222.0f, 255.0f, 0.75f * al);
    Bloom(dl, x, y, r * 1.1f, 255.0f, 255.0f, 255.0f, al);
    if (!cross) return;
    const float l = r * 4.6f * al;
    dl->AddLine(ImVec2(x - l, y), ImVec2(x + l, y), XCol(226.0f, 232.0f, 255.0f, 0.55f * al), S(0.7f));
    dl->AddLine(ImVec2(x, y - l), ImVec2(x, y + l), XCol(226.0f, 232.0f, 255.0f, 0.55f * al), S(0.7f));
}

// An Xyz material: a ball of night sky. Black, with a galaxy turning in it and a
// pale, uneven light round its edge.
static void NightBall(ImDrawList* dl, float x, float y, float r, float a, float t, uint32_t seed) {
    const OrbLook& k = kOrbLook[(int)dfx::Orb::Xyz];
    const float rot = t * 2.4f + (float)(seed & 63u) * 0.1f;
    zonefx::Additive(dl, true);
    Bloom(dl, x, y, r * 4.0f, k.out, 0.24f * a);
    Bloom(dl, x, y, r * 2.2f, k.mid, 0.34f * a);
    zonefx::Additive(dl, false);
    const float br[4] = { 0.0f, r * 0.84f, r * 1.00f, r * 1.14f }, ba[4] = { 0.98f * a, 0.98f * a, 0.80f * a, 0.0f };
    Rings(dl, x, y, br, ba, 4, 5.0f, 3.0f, 13.0f, [](float) { return 1.0f; });
    zonefx::Additive(dl, true);
    for (int arm = 0; arm < 2; ++arm)
        for (int i = 0; i < 7; ++i) {
            const float an = rot + (float)arm * 3.14159265f + (float)i * 0.50f, d = r * (0.10f + 0.105f * (float)i), w = 1.0f - (float)i * 0.11f;
            Bloom(dl, x + std::cos(an) * d, y + std::sin(an) * d, r * 0.36f, i < 3 ? 128.0f : 74.0f, i < 3 ? 96.0f : 88.0f, 214.0f, 0.34f * w * a);
        }
    Bloom(dl, x, y, r * 0.34f, 214.0f, 202.0f, 255.0f, 0.60f * a);
    for (int i = 0; i < 18; ++i) {
        const float d = r * 0.90f * std::sqrt(XHash(i, 1, seed)), an = XHash(i, 2, seed) * 6.2831853f + rot * (1.15f - 0.55f * d / r);
        const float tw = 0.40f + 0.60f * std::fabs(std::sin(t * (3.0f + 4.0f * XHash(i, 3, seed)) + (float)i));
        Star(dl, x + std::cos(an) * d, y + std::sin(an) * d, S(0.55f) + S(0.65f) * XHash(i, 4, seed), tw * a, i < 3);
    }
    const float er[4] = { r * 0.80f, r * 0.99f, r * 1.06f, r * 1.42f }, ea[4] = { 0.0f, 0.90f * a, 0.66f * a, 0.0f };
    Rings(dl, x, y, er, ea, 4, 228.0f, 233.0f, 255.0f, [&](float an) {
        return 0.34f + 0.66f * XNoise(3.0f + 1.8f * std::cos(an - rot * 0.6f), 3.0f + 1.8f * std::sin(an - rot * 0.6f), seed); });
    zonefx::Additive(dl, false);
}

// A Ritual's sacrifice: a pale face with nothing in it, coming apart as it goes.
// `sink` 0..1 = being drawn down into the pile.
static void SpiritHead(ImDrawList* dl, float x, float y, float h, float a, float t, uint32_t seed, float sink) {
    const OrbLook& k = kOrbLook[(int)dfx::Orb::Ritual];
    const float moan = 0.5f + 0.5f * std::sin(t * 7.0f + (float)(seed & 7u)), sway = h * 0.05f * std::sin(t * 5.0f);
    const float tall = 1.18f + 0.90f * sink;
    x += sway;
    zonefx::Additive(dl, true);
    Bloom(dl, x, y, h * 3.6f, k.out, 0.36f * a);
    Bloom(dl, x, y + h * 0.10f, h * 2.0f, k.mid, 0.40f * a, tall);
    Bloom(dl, x, y - h * 0.16f, h * 1.24f, k.in, 0.82f * a, tall * 0.94f);           // brow
    Bloom(dl, x, y + h * 0.52f, h * 0.80f, k.in, 0.58f * a, tall * 1.16f);           // jaw
    Bloom(dl, x, y - h * 0.44f, h * 0.60f, k.core, 0.42f * a, 0.80f);
    zonefx::Additive(dl, false);
    // Hollows rather than holes: they waver, and one is always deeper than the other.
    const float dark = (0.70f + 0.10f * std::sin(t * 6.0f + (float)(seed & 15u))) * a * (1.0f - 0.6f * sink);
    for (int s = -1; s <= 1; s += 2) {
        const float ex = x + (float)s * h * 0.36f, ey = y - h * 0.10f + (float)s * h * 0.03f;
        const float deep = s * ((seed & 16u) ? 1 : -1) > 0 ? 1.0f : 0.76f;
        Bloom(dl, ex, ey, h * 0.42f, 10.0f, 16.0f, 30.0f, dark * deep, 1.12f);
        Bloom(dl, ex + (float)s * h * 0.03f, ey + h * 0.07f, h * 0.22f, 4.0f, 7.0f, 15.0f, dark * deep, 1.50f);
    }
    Bloom(dl, x, y + h * (0.56f + 0.06f * moan), h * 0.30f, 10.0f, 16.0f, 30.0f, dark * 0.85f, 1.60f + 0.80f * moan);
}

// ── A picked material's light ────────────────────────────────────────────────
// The same light its orb is made of (kOrbLook), standing on the card: an aura round
// its border, a pool on its face, a column with silk winding up it, and a ring of
// light that climbs it now and then. An Xyz material's is night with stars in it, a
// Ritual's the mist of a spirit already stirring. It wells up when the card is
// picked and dies away when it is not (or as the orb takes over).
struct XPick { SelectBeam b; double born, seen; int frame; };
static std::vector<XPick> g_picks;
static const double kPickOut = 0.22;

static void PickLight(ImDrawList* dl, const SelectBeam& b, float age, float k) {
    const OrbLook& lk = kOrbLook[(int)b.kind];
    const bool night = b.kind == dfx::Orb::Xyz, ghost = b.kind == dfx::Orb::Ritual;
    const float t = (float)ImGui::GetTime() + (float)(b.key % 97u) * 0.37f;       // no two in step
    const float p = 0.5f + 0.5f * std::sin(t * 2.4f), up = XSmooth(0.0f, 0.46f, age), lit = k * XSmooth(0.0f, 0.22f, age);
    const float ulen = std::sqrt(b.up.x * b.up.x + b.up.y * b.up.y);
    if (ulen < 1.0f || lit < 0.004f) return;
    const ImVec2 n(-b.up.y / ulen, b.up.x / ulen), dn(-b.up.x / ulen, -b.up.y / ulen);
    const float squash = (b.prx > 0.0f) ? std::min(1.0f, std::max(0.2f, b.pry / b.prx)) : 1.0f;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    static const float ink[3] = { 5.0f, 3.0f, 14.0f };
    // It drifts a few pixels sideways near its top, on two waves that never line up.
    auto sway = [&](float h) { return b.w * h * (0.055f * std::sin(t * 1.30f + h * 4.0f) + 0.025f * std::sin(t * 2.30f + h * 9.0f + 1.3f)); };
    auto at = [&](float h, float side) {
        const float s = side + sway(h);
        return ImVec2(b.base.x + b.up.x * h + n.x * s, b.base.y + b.up.y * h + n.y * s);
    };
    // One soft column: bright down its middle, clear at both sides and at the top,
    // its foot curved round the pool it stands in.
    auto column = [&](float w0, float w1, float reach, const float c[3], float a0) {
        constexpr int kA = 7, kFoot = 4, kRows = 21;
        static const float u_at[kA] = { -1.0f, -0.66f, -0.32f, 0.0f, 0.32f, 0.66f, 1.0f };
        static const float x_a[kA]  = {  0.0f,  0.22f,  0.70f, 1.0f, 0.70f, 0.22f, 0.0f };
        dl->PrimReserve((kRows - 1) * (kA - 1) * 6, kRows * kA);
        const unsigned int i0 = dl->_VtxCurrentIdx;
        for (int r = 0; r < kRows; ++r) {
            const bool foot = r <= kFoot;
            const float f = foot ? (float)r / kFoot : (float)(r - kFoot) / (kRows - 1 - kFoot);
            const float h = foot ? f * 0.06f : 0.06f + f * 0.94f, dip = foot ? 1.0f - f : 0.0f, fa = foot ? f * f * (3.0f - 2.0f * f) : 1.0f;
            const float wr = w0 + (w1 - w0) * h, 
                        ar = a0 * fa * (0.42f + 0.58f * XSmooth(0.04f, 0.42f, h)) * (1.0f - h * h) * (1.0f - 0.30f * h);   // strongest just clear of the card
            const ImVec2 m = at(h * reach, 0.0f);
            for (int j = 0; j < kA; ++j) {
                const float e = dip * w0 * squash * std::sqrt(std::max(0.0f, 1.0f - u_at[j] * u_at[j]));
                dl->PrimWriteVtx(ImVec2(m.x + n.x * u_at[j] * wr + dn.x * e, m.y + n.y * u_at[j] * wr + dn.y * e), uv, XCol(c[0], c[1], c[2], ar * x_a[j]));
            }
        }
        for (int r = 0; r + 1 < kRows; ++r)
            for (int j = 0; j + 1 < kA; ++j) {
                const unsigned int q = i0 + (unsigned)(r * kA + j), m = q + kA;
                dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    };
    // Silk (or a spirit's rags) winding up it. `off(h)` = how far to one side at h.
    auto silk = [&](float reach, float half, const float c[3], float al, auto off) {
        const int N = 22;
        ImVec2 s[N];
        for (int i = 0; i < N; ++i) { const float h = (1.0f - (float)i / (N - 1)) * reach; s[i] = at(h, off(h)); }
        Veil(dl, s, N, half, c[0], c[1], c[2], al);
    };
    auto ring = [&](const ImVec2& c, float r, float th, float tall, const float col[3], float al) {
        const float ra[5] = { r - th * 2.4f, r - th * 0.7f, r, r + th * 0.7f, r + th * 3.0f }, a[5] = { 0.0f, 0.45f * al, al, 0.45f * al, 0.0f };
        Rings(dl, c.x, c.y, ra, a, 5, col[0], col[1], col[2], [&](float an) { return 0.62f + 0.38f * std::sin(an * 2.0f + t * 1.7f); }, tall);
    };

    zonefx::Additive(dl, true);
    // Round the border: a slow, uneven breath of it.
    {
        const float r[5] = { 0.0f, b.w * 0.07f, b.w * 0.17f, b.w * 0.32f, b.w * 0.54f };
        const float s = (0.70f + 0.22f * p) * lit, a[5] = { 0.62f * s, 0.38f * s, 0.17f * s, 0.05f * s, 0.0f };
        Skirt(dl, b.q, 6, r, a, 5, XCol(lk.mid[0], lk.mid[1], lk.mid[2], 1.0f), [&](int i, int m) {
            const float an = 6.2831853f * (float)i / (float)m;
            return 0.45f + 0.75f * XNoise(4.0f + 1.7f * std::cos(an), 4.0f + 1.7f * std::sin(an) - t * 0.9f, b.key); });
    }
    // The pool on its face.
    Bloom(dl, b.base.x, b.base.y, b.w * 1.45f, lk.out, 0.50f * lit, squash);
    Bloom(dl, b.base.x, b.base.y, b.prx * (1.30f + 0.10f * p), lk.mid, (night ? 0.22f : 0.26f) * lit, squash);
    // The column.
    if (night) {
        column(b.w * 1.05f, b.w * 1.30f, up, lk.out, 0.26f * lit);
        zonefx::Additive(dl, false);
        Bloom(dl, b.base.x, b.base.y, b.prx * 1.25f, ink, 0.86f * lit, squash);
        column(b.w * 0.62f, b.w * 0.50f, up, ink, 1.15f * lit);
        zonefx::Additive(dl, true);
        for (int s = -1; s <= 1; s += 2)
            silk(up * 0.98f, b.w * 0.14f, lk.in, 0.72f * lit, [&](float h) { return (float)s * b.w * (0.40f - 0.12f * h + 0.03f * std::sin(h * 8.0f - t * 1.9f)); });
        const float rot = t * 0.9f;                                               // a galaxy turning at its foot
        for (int arm = 0; arm < 2; ++arm)
            for (int i = 0; i < 6; ++i) {
                const float an = rot + (float)arm * 3.14159265f + (float)i * 0.55f, d = b.prx * (0.12f + 0.15f * (float)i);
                Bloom(dl, b.base.x + std::cos(an) * d, b.base.y + std::sin(an) * d * squash, b.prx * 0.34f, 120.0f, 98.0f, 214.0f, (0.36f - 0.045f * (float)i) * lit, squash);
            }
        Bloom(dl, b.base.x, b.base.y, b.prx * 0.36f, lk.in, 0.62f * lit, squash);
    } else {
        const float c = ghost ? 0.62f : 1.0f;
        column(b.w * 1.05f, b.w * 1.35f, up,         lk.out, (0.52f + 0.10f * p) * lit);
        column(b.w * 0.54f, b.w * 0.62f, up,         lk.mid, (0.50f + 0.12f * p) * c * lit);
        column(b.w * 0.20f, b.w * 0.12f, up * 0.95f, lk.in, (0.56f + 0.12f * p) * c * c * lit);
        Bloom(dl, b.base.x, b.base.y, b.prx * 0.46f, lk.in, (0.30f + 0.10f * p) * c * lit, squash);
    }
    // Silk winding up round it; a spirit's hangs looser and flaps.
    if (!night) {
        const int L = ghost ? 4 : 3;
        for (int i = 0; i < L; ++i) {
            const float ph = (float)i * 6.2831853f / (float)L;
            silk(up * (0.82f + 0.08f * (float)(i % 3)), b.w * (ghost ? 0.17f : 0.10f), i & 1 ? lk.in : lk.mid, (ghost ? 0.40f : 0.52f) * lit, [&](float h) {
                return b.w * (ghost ? (0.20f + 0.42f * h) * std::sin(h * 5.5f - t * 2.3f + ph) + 0.05f * std::sin(h * 13.0f + t * 3.1f)
                                    : (0.42f - 0.12f * h) * std::sin(h * 7.5f - t * 1.9f + ph)); });
        }
    }
    // A ring of it lets go of the card and climbs, two on their way at a time.
    for (int i = 0; i < 2; ++i) {
        float f = t * 0.40f + 0.5f * (float)i; f -= std::floor(f);
        const float h = f * 0.86f * up, a = std::sin(f * 3.14159265f);
        ring(at(h, 0.0f), b.w * (0.78f - 0.30f * f), b.w * 0.030f, std::min(squash, 0.36f), lk.in, (ghost ? 0.30f : 0.55f) * a * a * lit);
    }
    // Dust in it, each on its own slow turn; stars for an Xyz, mist for a Ritual.
    for (int i = 0; i < (night ? 14 : 9); ++i) {
        float f = t * (0.20f + 0.16f * XHash(i, 31, b.key)) + XHash(i, 32, b.key); f -= std::floor(f);
        const float side = b.w * (0.14f + 0.46f * XHash(i, 33, b.key)) * std::sin(f * 5.0f + (float)i * 2.17f);
        const ImVec2 m = at(f * 0.98f * up, side);
        const float a = std::sin(f * 3.14159265f) * lit, r = b.w * (0.035f + 0.045f * XHash(i, 34, b.key));
        if (night)      Star(dl, m.x, m.y, r * 0.42f, a * (0.45f + 0.55f * std::fabs(std::sin(t * 2.6f + (float)i * 1.9f))), i < 3);
        else if (ghost) Bloom(dl, m.x, m.y, r * 4.6f, lk.mid, 0.26f * a);
        else          { Bloom(dl, m.x, m.y, r * 2.4f, lk.mid, 0.50f * a); Bloom(dl, m.x, m.y, r, lk.core, 0.90f * a); }
    }
    // Picked: it wells up out of the card.
    if (age < 0.60f) {
        const float f = age / 0.60f, a = (1.0f - f) * (1.0f - f) * k;
        Bloom(dl, b.base.x, b.base.y, b.w * (0.90f + 1.30f * (1.0f - (1.0f - f) * (1.0f - f))), lk.mid, 0.70f * a, squash);
        ring(b.base, b.w * (0.30f + 1.15f * (1.0f - (1.0f - f) * (1.0f - f))), b.w * 0.05f, squash, lk.in, 0.80f * a);
    }
    zonefx::Additive(dl, false);
    // The spirit in it, rising out and sinking back into nothing.
    if (ghost && age > 0.30f) {
        float f = (age - 0.30f) * 0.34f; f -= std::floor(f);
        const float a = std::sin(f * 3.14159265f);
        const ImVec2 m = at(0.16f + 0.56f * f, b.w * 0.10f * std::sin(t * 1.4f));
        SpiritHead(dl, m.x, m.y, b.w * 0.27f, 0.62f * a * k, t * 0.45f, b.key * 2654435761u >> 8, 0.25f);
    }
}

void DrawSelectBeam(ImDrawList* dl, const SelectBeam& b) {
    const double now = ImGui::GetTime();
    XPick* p = nullptr;
    for (XPick& x : g_picks) if (x.b.key == b.key && x.b.kind == b.kind) { p = &x; break; }
    if (!p) { g_picks.push_back({ b, now, now, 0 }); p = &g_picks.back(); }
    p->b = b; p->seen = now; p->frame = ImGui::GetFrameCount();
    PickLight(dl, b, (float)(now - p->born), 1.0f);
}

void DrawSelectFades(ImDrawList* dl) {
    const double now = ImGui::GetTime();
    const int frame = ImGui::GetFrameCount();
    for (size_t i = 0; i < g_picks.size(); ) {
        XPick& p = g_picks[i];
        if (p.frame != frame) {
            const float k = 1.0f - (float)((now - p.seen) / kPickOut);
            if (k <= 0.0f) { g_picks.erase(g_picks.begin() + (long)i); continue; }
            PickLight(dl, p.b, (float)(now - p.born), k * k);
        }
        ++i;
    }
}

static void DrawOrb(ImDrawList* dl, XOrb& o, float dt) {
    const float sp = settings::CardSpeedScale(), t = o.t * sp;
    const OrbLook& lk = kOrbLook[(int)o.kind];
    const bool night = o.kind == dfx::Orb::Xyz, ghost = o.kind == dfx::Orb::Ritual;
    const float R = o.side * 0.17f, rise = ghost ? o.side * 0.30f : 0.0f;
    auto rgb = [](const float c[3]) { return XCol(c[0], c[1], c[2], 1.0f); };
    // Dust in the light: slow, soft, and gone without a spark. A spirit sheds mist,
    // the night sheds stars.
    auto mote = [&](const ImVec2& at, float vx, float vy, float life) {
        FxP* p = FxNew(); if (!p) return;
        p->x = at.x; p->y = at.y; p->vx = vx; p->vy = vy;
        p->drag = 1.6f; p->grav = -S(16.0f); p->turb = S(34.0f); p->life = life; p->flags = kFxSoft;
        p->r0 = FxR(S(1.8f), S(4.2f)); p->r1 = p->r0 * 0.5f; p->alpha = 0.60f;
        if (ghost) { p->r0 = FxR(S(4.0f), S(9.0f)); p->r1 = p->r0 * 2.2f; p->alpha = 0.20f; p->grav = -S(34.0f); p->turb = S(70.0f); }
        if (night) { p->flags = 0; p->r0 = FxR(S(0.45f), S(0.95f)); p->r1 = p->r0 * 0.4f; p->alpha = 0.95f; p->turb = S(12.0f); p->grav = 0.0f; }
        p->c0 = rgb(lk.core); p->c1 = rgb(ghost ? lk.mid : lk.in); p->c2 = rgb(lk.out);
    };
    auto ball = [&](float x, float y, float r, float a, float sink) {
        if (a < 0.01f) return;
        if (night) { NightBall(dl, x, y, r * 1.50f, a, o.t, o.seed); return; }
        if (ghost) { SpiritHead(dl, x, y, r * 1.55f, a, o.t, o.seed, sink); return; }
        const float br = 1.0f + 0.07f * std::sin(o.t * 9.0f + (float)(o.seed & 7u));      // it breathes
        zonefx::Additive(dl, true);
        Bloom(dl, x, y, r * 8.5f * br, lk.out, 0.26f * a);
        Bloom(dl, x, y, r * 4.4f * br, lk.mid, 0.46f * a);
        Bloom(dl, x, y, r * 2.2f, lk.in, 0.80f * a);
        Bloom(dl, x, y, r * 1.15f, lk.core, 0.95f * a);
        zonefx::Additive(dl, false);
    };
    const float form = std::min(1.0f, std::max(0.0f, t / kOrbForm));
    if (form < 1.0f) {
        // ── The card fills with light and draws in to a ball ────────────────
        // (a spirit's does not: it goes grey, frays, and is left behind)
        const float u = form, e = u * u * u * (u * (6.0f * u - 15.0f) + 10.0f), heat = XSmooth(0.0f, 0.62f, u);
        const float ph = o.side * 1.457f;
        int tw = 0, th = 0;
        ImTextureID tex = o.face_up ? textures::GetScaled(o.code, (int)ph, &tw, &th) : CardBack(ph, &tw, &th);
        if (!tex) tex = CardBack(ph, &tw, &th);
        static ImVec2 P[kXN]; static ImU32 col[kXN], hot[kXN];
        const float body = ghost ? 1.0f : 1.0f - XSmooth(night ? 0.50f : 0.34f, night ? 0.88f : 0.72f, u);
        const float front = -0.06f + 1.10f * XSmooth(0.12f, 1.0f, u);
        for (int j = 0; j <= kXV; ++j)
            for (int i = 0; i <= kXU; ++i) {
                const int k = j * (kXU + 1) + i;
                const float a = (float)i / kXU * 2.0f - 1.0f, b = (float)j / kXV * 2.0f - 1.0f;
                const float rr = std::max(std::fabs(a), std::fabs(b)), l = std::max(0.001f, std::sqrt(a * a + b * b));
                const ImVec2 at = FxQuadUV(o.q, (a + 1.0f) * 0.5f, (b + 1.0f) * 0.5f);
                const float tr = 255.0f - (255.0f - lk.tint[0]) * heat, tg = 255.0f - (255.0f - lk.tint[1]) * heat, tb = 255.0f - (255.0f - lk.tint[2]) * heat;
                if (ghost) {
                    const float x = o.f[(size_t)k] - front, up = u * u * (1.0f - 0.35f * (b + 1.0f) * 0.5f);
                    P[k] = ImVec2(at.x + o.side * 0.055f * u * std::sin(b * 5.0f + o.t * 11.0f), at.y - o.side * 0.20f * up);
                    const float al = XSmooth(0.0f, 0.16f, x), lit = std::exp(-(x - 0.04f) * (x - 0.04f) * 150.0f) * XSmooth(0.0f, 0.15f, u);
                    col[k] = XCol(tr, tg, tb, al);
                    hot[k] = XCol(lk.mid[0], lk.mid[1], lk.mid[2], 0.62f * lit);
                    continue;
                }
                const ImVec2 to(o.c.x + a / l * rr * R * 1.6f, o.c.y + b / l * rr * R * 1.6f);
                P[k] = ImVec2(at.x + (to.x - at.x) * e, at.y + (to.y - at.y) * e);
                const float rim = 1.0f - XSmooth(0.02f, 0.34f, e) * XSmooth(0.25f, 1.0f, std::min(1.0f, l * 0.92f));
                col[k] = XCol(tr, tg, tb, body * rim);
                const float g = heat * (0.55f + 0.45f * (1.0f - rr)) * rim * (1.0f - XSmooth(0.70f, 1.0f, u));
                hot[k] = XCol(lk.mid[0], lk.mid[1], lk.mid[2], (night ? 0.0f : 0.50f) * g);
            }
        // An aura off its border first, so it glows before it gives; once it has
        // started to draw in, the light is round and over all of it.
        const float edge = XSmooth(0.0f, 0.26f, u) * (1.0f - XSmooth(0.28f, 0.54f, u));
        const float au   = XSmooth(0.0f, 0.45f, u) * (1.0f - XSmooth(0.55f, 1.0f, u));
        dl->PushTexture(tex);
        XEmit(dl, P, col, true, o.flip);
        dl->PopTexture();
        if (u > 0.0f) {
            zonefx::Additive(dl, true);
            XEmit(dl, P, hot, false, false);
            const ImVec2 cq[4] = { P[0], P[kXU], P[kXN - 1], P[kXN - 1 - kXU] };
            const float r[5] = { 0.0f, o.side * 0.05f, o.side * 0.12f, o.side * 0.22f, o.side * 0.36f };
            const float a[5] = { 0.50f * edge, 0.30f * edge, 0.13f * edge, 0.04f * edge, 0.0f };
            Skirt(dl, cq, 6, r, a, 5, rgb(lk.mid), [](int, int) { return 1.0f; });
            if (night)                                        // the stars come out on the card first
                for (int i = 0; i < 12; ++i) {
                    const ImVec2 q = P[(int)(XHash(i, 11, o.seed) * 0.999f * (float)kXN)];
                    Star(dl, q.x, q.y, S(0.7f) + S(0.6f) * XHash(i, 12, o.seed), XSmooth(0.10f + 0.03f * (float)i, 0.42f + 0.03f * (float)i, u) * (1.0f - XSmooth(0.70f, 1.0f, u)), i < 3);
                }
            else
                Bloom(dl, o.c.x, o.c.y - rise * e, o.side * (1.35f - 0.35f * e), lk.out, (ghost ? 0.34f : 0.46f) * au);
            zonefx::Additive(dl, false);
            ball(o.c.x, o.c.y - rise * e, R * (0.70f + 0.30f * e), ghost ? XSmooth(0.38f, 1.0f, u) : XSmooth(0.22f, 0.92f, u), 0.0f);
            o.owed += (ghost ? 40.0f : 26.0f) * dt * sp;
            for (; o.owed >= 1.0f; o.owed -= 1.0f)
                mote(P[(int)(SummonRand01() * 0.9999f * (float)kXN)], FxR(-S(14.0f), S(14.0f)), -FxR(S(4.0f), S(26.0f)), FxR(0.45f, 0.90f));
        }
        return;
    }
    // ── It drifts over, light drawn out behind it like silk ─────────────────
    auto path = [&](float w) {
        const float e = w * w * (3.0f - 2.0f * w), b = std::sin(w * 3.14159265f);
        const float weave = o.bow * b + (ghost ? R * 1.3f * b * std::sin(w * 10.0f + (float)(o.seed & 7u)) : 0.0f);   // a spirit wanders
        return ImVec2(o.c.x + (o.tx - o.c.x) * e + o.nx * weave, o.c.y + (o.ty - o.c.y) * e + o.ny * weave - o.lift * b - rise * (1.0f - e));
    };
    const float run = (t - kOrbForm) / kOrbFly, v = std::min(1.0f, run);
    const float gone = std::max(0.0f, (t - kOrbForm - kOrbFly) / kOrbOut);        // since it got there, 0..1
    const float tail = std::max(0.0f, run - (ghost ? 0.62f : 0.50f));
    if (tail < v - 0.004f) {
        const int N = 26;
        ImVec2 mid[N], nrm[N], p[N];
        for (int i = 0; i < N; ++i) {
            const float w = tail + (v - tail) * (float)i / (N - 1);
            const ImVec2 n2 = path(std::min(1.0f, w + 0.01f)), n1 = path(std::max(0.0f, w - 0.01f));
            float dx = n2.x - n1.x, dy = n2.y - n1.y;
            const float l = std::sqrt(dx * dx + dy * dy);
            if (l > 0.001f) { dx /= l; dy /= l; }
            mid[i] = path(w); nrm[i] = ImVec2(-dy, dx);
        }
        // `off` = how far to one side of the path a strand lies at each point.
        auto strand = [&](auto off, float half, const float c[3], float al) {
            for (int i = 0; i < N; ++i) { const float s = off(i, (float)i / (N - 1)); p[i] = ImVec2(mid[i].x + nrm[i].x * s, mid[i].y + nrm[i].y * s); }
            Veil(dl, p, N, half, c[0], c[1], c[2], al);
        };
        const float keep = 1.0f - XSmooth(0.0f, 0.70f, gone);
        auto on = [](int, float) { return 0.0f; };
        if (night) {
            // A strip of the same sky, pale down both sides.
            static const float ink[3] = { 5.0f, 3.0f, 14.0f }, dusk[3] = { 70.0f, 58.0f, 150.0f };
            zonefx::Additive(dl, true);
            strand(on, R * 3.0f, dusk, 0.34f * keep);
            zonefx::Additive(dl, false);
            strand(on, R * 1.9f, ink, 0.95f * keep);
            zonefx::Additive(dl, true);
            for (int s = -1; s <= 1; s += 2)
                strand([&](int i, float w) { return (float)s * R * 1.24f * (0.18f + 0.82f * w) + R * 0.10f * std::sin((float)i * 0.7f - o.t * 9.0f); }, R * 0.34f, lk.in, 0.62f * keep);
            for (int k = 0; k < 16; ++k) {
                const int i = 3 + (int)(XHash(k, 21, o.seed) * (float)(N - 5));
                const float w = (float)i / (N - 1), s = (XHash(k, 22, o.seed) - 0.5f) * 2.0f * R * (0.18f + 0.82f * w);
                const float tw = 0.35f + 0.65f * std::fabs(std::sin(o.t * 6.0f + (float)k * 1.7f));
                Star(dl, mid[i].x + nrm[i].x * s, mid[i].y + nrm[i].y * s, S(0.5f) + S(0.5f) * XHash(k, 23, o.seed), tw * w * keep, k < 2);
            }
            zonefx::Additive(dl, false);
        } else {
            zonefx::Additive(dl, true);
            const int L = ghost ? 5 : 3;                 // a wide haze, its spine, and strands wound round it
            strand(on, R * (ghost ? 3.0f : 2.6f), lk.out, (ghost ? 0.40f : 0.32f) * keep);
            if (!ghost) strand(on, R * 0.95f, lk.in, 0.50f * keep);
            for (int k = 0; k < L; ++k) {
                const float ph = (float)(o.seed & 15u) + (float)k * 6.2831853f / (float)L;
                const float wind = R * (ghost ? 1.05f + 0.35f * (float)(k & 1) : 0.95f), fr = ghost ? 0.62f + 0.09f * (float)k : 0.0f;
                strand([&](int i, float w) {
                    // Rags of it flap widest at the loose end; silk is widest halfway.
                    if (ghost) return wind * (0.35f + 0.90f * (1.0f - w)) * std::sin((float)i * fr * 0.55f + ph - o.t * 7.0f);
                    return wind * std::sin((tail + (v - tail) * w) * 9.0f + ph - o.t * 3.0f) * std::sin(w * 3.14159265f); },
                    R * (ghost ? 0.62f : 0.42f), ghost ? (k & 1 ? lk.in : lk.mid) : lk.in, (ghost ? 0.36f : 0.42f) * keep);
            }
            zonefx::Additive(dl, false);
        }
    }
    if (gone <= 0.0f) {
        const ImVec2 at = path(v);
        ball(at.x, at.y, R, 1.0f, 0.0f);
        o.owed += 44.0f * dt * sp;
        for (; o.owed >= 1.0f; o.owed -= 1.0f)
            mote(ImVec2(at.x + FxR(-R, R), at.y + FxR(-R, R)), FxR(-S(18.0f), S(18.0f)), FxR(-S(18.0f), S(10.0f)), FxR(0.40f, 0.95f));
        return;
    }
    // ── It settles into the pile: one slow bloom, and it is out ─────────────
    const float left = (1.0f - gone) * (1.0f - gone), open = 1.0f - left;
    if (night) ball(o.tx, o.ty, R * (1.0f - 0.75f * open), std::min(1.0f, left * 1.6f), 0.0f);       // it closes on itself
    else       ball(o.tx, o.ty + (ghost ? o.side * 0.22f * open : 0.0f), R * (1.0f + (ghost ? 0.10f : 0.55f) * open), left, open);
    zonefx::Additive(dl, true);
    Bloom(dl, o.tx, o.ty, o.side * (0.75f + 0.75f * open), ghost ? lk.out : lk.mid, (night ? 0.34f : 0.46f) * left);
    if (night) {
        const float r0 = o.side * (0.24f + 0.62f * open);
        const float er[4] = { r0 * 0.80f, r0 * 0.97f, r0 * 1.03f, r0 * 1.25f }, ea[4] = { 0.0f, 0.60f * left, 0.60f * left, 0.0f };
        Rings(dl, o.tx, o.ty, er, ea, 4, 224.0f, 230.0f, 255.0f, [&](float an) { return 0.25f + 0.75f * XNoise(3.0f + 1.6f * std::cos(an), 3.0f + 1.6f * std::sin(an) + o.t, o.seed); });
    }
    zonefx::Additive(dl, false);
    if (!o.in) {
        o.in = true;
        for (int i = 0; i < 14; ++i)
            mote(ImVec2(o.tx + FxR(-o.side, o.side) * 0.40f, o.ty + FxR(-o.side, o.side) * 0.50f),
                 FxR(-S(20.0f), S(20.0f)), -FxR(S(10.0f), S(48.0f)), FxR(0.50f, 1.05f));
    }
}

namespace dfx {

Orb OrbFor(uint32_t reason) {
    if (reason & 0x200000u)   return Orb::Xyz;
    if (reason & 0x10000000u) return Orb::Link;
    if (reason & 0x80000u)    return Orb::Synchro;
    if (reason & 0x40000u)    return Orb::Fusion;
    if (reason & 0x100000u)   return Orb::Ritual;
    return Orb::Tribute;
}

float OrbsTime(int n) { return (kOrbForm + kOrbFly + 0.07f * (float)std::min(std::max(0, n - 1), 6)) / settings::CardSpeedScale(); }

float MaterialOrb(Orb kind, uint32_t code, bool face_up, bool flip180, const ImVec2 q[4], float tx, float ty) {
    const float sp = settings::CardSpeedScale();
    int ahead = 0;
    for (const XOrb& b : g_orbs) if (b.t <= 0.0f) ++ahead;            // waiting, or added this same moment
    const float wait = 0.07f / sp * (float)std::min(ahead, 6);
    if (g_orbs.size() >= 16) g_orbs.erase(g_orbs.begin());
    XOrb o{};
    o.kind = kind; o.code = code; o.face_up = face_up; o.flip = flip180;
    for (int i = 0; i < 4; ++i) o.q[i] = q[i];
    o.c = FxQuadUV(q, 0.5f, 0.5f);
    const float wx = q[1].x - q[0].x, wy = q[1].y - q[0].y;
    o.side = std::sqrt(wx * wx + wy * wy);
    o.tx = tx; o.ty = ty; o.t = -wait;
    const float dx = tx - o.c.x, dy = ty - o.c.y, d = std::sqrt(dx * dx + dy * dy);
    o.seed = (uint32_t)(SummonRand01() * 1.0e6f) + code * 31u;
    if (d > 1.0f) { o.nx = -dy / d; o.ny = dx / d; }
    o.bow = ((ahead & 1) ? -1.0f : 1.0f) * d * FxR(0.05f, 0.13f);
    o.lift = std::min(S(46.0f), d * 0.14f);
    if (kind == Orb::Ritual) { o.f.resize(kXN); XFieldGrid(XMode::Form, o.seed, 0.0f, 1.0f, o.f.data()); }
    g_orbs.push_back(std::move(o));
    return wait + (kOrbForm + kOrbFly) / sp;
}

ImU32 OrbRim(Orb kind) {
    const OrbLook& k = kOrbLook[(int)kind];
    return XCol((k.mid[0] + k.in[0]) * 0.5f, (k.mid[1] + k.in[1]) * 0.5f, (k.mid[2] + k.in[2]) * 0.5f, 1.0f);
}

float OrbsLeft() {
    float left = 0.0f;
    for (const XOrb& o : g_orbs) left = std::max(left, (kOrbForm + kOrbFly) / settings::CardSpeedScale() - o.t);
    return left;
}

float CardExitHold(Exit kind) { return kind == Exit::Banish ? XDur(kind) * 1.02f : XDur(kind) * 0.80f + XCarry(); }

void CardExit(Exit kind, uint32_t code, bool face_up, bool flip180, const ImVec2 q[4],
              float tx, float ty, float dx, float dy) {
    if (g_exits.size() >= 24) g_exits.erase(g_exits.begin());
    XGhost g;
    g.kind = kind; g.code = code; g.face_up = face_up; g.flip = flip180;
    for (int i = 0; i < 4; ++i) g.q[i] = q[i];
    g.t = 0.0f; g.dur = XDur(kind);
    g.tx = tx; g.ty = ty; g.dx = dx; g.dy = dy; g.owed = 0.0f;
    g.seed = (uint32_t)(SummonRand01() * 1.0e6f) + code * 31u;
    // Which way the tear lies, in the card's own (u,v).
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    const ImVec2 ux(q[1].x - q[0].x, q[1].y - q[0].y), vx(q[3].x - q[0].x, q[3].y - q[0].y);
    const float wx = tx - c.x, wy = ty - c.y;
    float bu = wx * ux.x + wy * ux.y, bv = wx * vx.x + wy * vx.y;
    const float bl = std::sqrt(bu * bu + bv * bv);
    if (bl > 0.001f) { bu /= bl; bv /= bl; } else { bu = 0.0f; bv = 1.0f; }
    g.bu = bu; g.bv = bv;
    g.f.resize(kXN);
    XFieldGrid(kind == Exit::Fire ? XMode::Fire : XMode::Banish, g.seed, bu, bv, g.f.data());
    g_exits.push_back(std::move(g));
    if (kind == Exit::Banish) {
        const float hold = XDur(kind) * 0.94f;
        for (XTear& tr : g_tears)
            if (std::fabs(tr.x - tx) < 4.0f && std::fabs(tr.y - ty) < 4.0f && tr.t < tr.hold) {
                if (tr.t + hold > tr.hold) tr.hold = tr.t + hold;      // already open: keep it open
                return;
            }
        g_tears.push_back(XTear{ tx, ty, 0.0f, hold, code * 31u + (uint32_t)tx, 0.5f * std::sqrt(vx.x * vx.x + vx.y * vx.y) });
    }
}

void DrawExits(ImDrawList* dl, float dt) {
    for (size_t i = 0; i < g_waves.size(); ) {
        g_waves[i].t += dt;
        if (g_waves[i].t >= g_waves[i].dur) { g_waves.erase(g_waves.begin() + (long)i); continue; }
        DrawWave(dl, g_waves[i++]);
    }
    const int frame = ImGui::GetFrameCount();
    for (size_t i = 0; i < g_trails.size(); ) {          // cards that have landed: let the ribbon catch up
        XTrail& t = g_trails[i];
        if (t.stamp != frame) {
            AgeTrail(t, dt);
            if (t.n < 2) { g_trails.erase(g_trails.begin() + (long)i); continue; }
            DrawTrail(dl, t);
        }
        ++i;
    }
    for (size_t i = 0; i < g_tears.size(); ) {
        XTear& tr = g_tears[i];
        tr.t += dt;
        if (tr.t >= tr.hold + kTearShut) { g_tears.erase(g_tears.begin() + (long)i); continue; }
        DrawTear(dl, tr);
        ++i;
    }
    for (size_t i = 0; i < g_orbs.size(); ) {
        XOrb& o = g_orbs[i];
        o.t += dt;
        if (o.t * settings::CardSpeedScale() >= kOrbForm + kOrbFly + kOrbOut) { g_orbs.erase(g_orbs.begin() + (long)i); continue; }
        DrawOrb(dl, o, dt);
        ++i;
    }
    for (size_t gi = 0; gi < g_exits.size(); ) {
        XGhost& g = g_exits[gi];
        g.t += dt;
        const float u = g.t / g.dur;
        if (u >= 1.0f) { g_exits.erase(g_exits.begin() + (long)gi); continue; }
        ++gi;
        const XMode m = (g.kind == Exit::Fire) ? XMode::Fire : XMode::Banish;
        const bool ban = g.kind == Exit::Banish;
        // Banished, it only frays: the rift takes the card itself.
        const float front = ban ? -0.10f + 0.62f * XSmooth(0.05f, 1.0f, u) : -0.10f + 1.12f * (u * (0.70f + 0.30f * u));
        const float eo = 1.0f - (1.0f - u) * (1.0f - u);
        ImVec2 q[4];
        for (int i = 0; i < 4; ++i) q[i] = ImVec2(g.q[i].x + g.dx * eo, g.q[i].y + g.dy * eo);
        const float side = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y));
        const float ph = side * 1.457f;
        int tw = 0, th = 0;
        ImTextureID tex = g.face_up ? textures::GetScaled(g.code, (int)ph, &tw, &th) : CardBack(ph, &tw, &th);
        if (!tex) tex = CardBack(ph, &tw, &th);
        static ImVec2 P[kXN]; static float gone[kXN], glow[kXN];
        if (ban) {
            // Dragged out of shape: the side nearest the rift goes first and is
            // most of the way there before the far side has left the zone, so
            // the card runs in as one long ribbon and is squeezed through.
            ImVec2 tq[4];
            const bool on3 = DuelZoneQuadNear(g.tx, g.ty, tq, nullptr, nullptr);
            const float slit = on3 ? std::fabs(tq[3].y - tq[0].y) * 0.24f : ph * 0.24f;
            const ImVec2 mid = FxQuadUV(q, 0.5f, 0.5f);
            const float dx = g.tx - mid.x, dy = g.ty - mid.y;
            const float bow = ((g.seed & 1u) ? 0.09f : -0.09f);
            const float len = std::max(1.0f, std::sqrt(dx * dx + dy * dy)), ux = dx / len, uy = dy / len;
            const float shiver = side * 0.010f * XSmooth(0.0f, 0.10f, u) * (1.0f - XSmooth(0.16f, 0.30f, u));
            const float jx = shiver * std::sin(g.t * 95.0f), jy = shiver * std::cos(g.t * 81.0f);
            for (int j = 0; j <= kXV; ++j)
                for (int i = 0; i <= kXU; ++i) {
                    const int k = j * (kXU + 1) + i;
                    const float cu = (float)i / kXU, cv = (float)j / kXV;
                    const float far_ = std::min(1.0f, std::max(0.0f, 0.5f - ((cu - 0.5f) * g.bu + (cv - 0.5f) * g.bv) * 0.95f));
                    float s = (u - 0.12f) / 0.88f * 1.55f - far_ * 0.55f;
                    s = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
                    const float e = s * s * (1.8f - 0.8f * s), b = std::sin(s * 3.14159265f) * std::min(1.0f, s * 2.5f);
                    const ImVec2 o = FxQuadUV(q, cu, cv);
                    // Along the pull and across it: across, it draws in early, so what
                    // travels is a narrow band and not the whole card.
                    const float al = (o.x - mid.x) * ux + (o.y - mid.y) * uy, ac = (o.y - mid.y) * ux - (o.x - mid.x) * uy;
                    const float in = ac * (1.0f - 0.80f * XSmooth(0.0f, 0.62f, s));
                    const float z = XSmooth(0.70f, 1.0f, s);            // squeezed to the slit's own line at the end
                    P[k] = ImVec2(mid.x + jx + dx * e + (ux * al - uy * in * (1.0f - z)) * (1.0f - e) - uy * in * e * (1.0f - z) - dy * bow * b,
                                  mid.y + jy + dy * e + (uy * al + ux * in * (1.0f - z)) * (1.0f - e) + ux * in * e * (1.0f - z) + (cv - 0.5f) * slit * z + dx * bow * b);
                    gone[k] = XSmooth(0.90f, 1.0f, s);
                    glow[k] = 0.42f * XSmooth(0.45f, 0.98f, s);
                }
        } else {
            for (int j = 0; j <= kXV; ++j)
                for (int i = 0; i <= kXU; ++i) {
                    const int k = j * (kXU + 1) + i;
                    P[k] = FxQuadUV(q, (float)i / kXU, (float)j / kXV);
                    // Paper curls up and away as the fire comes to it.
                    const float x = g.f[(size_t)k] - front;
                    if (x < 0.16f && x > -0.06f) {
                        const float c = 1.0f - std::max(0.0f, x) / 0.16f;
                        P[k].y -= side * 0.055f * c * c;
                        P[k].x += side * 0.022f * c * c * std::sin(g.t * 17.0f + (float)j * 0.5f);
                    }
                }
        }
        XMesh(dl, tex, P, g.flip, m, front, g.f.data(), g.seed, XSmooth(0.0f, 0.35f, u), 1.0f, ban ? gone : nullptr, ban ? glow : nullptr);
        // An effect's destruction starts with a flash of heat over the card.
        if (g.kind == Exit::Fire && u < 0.22f) {
            const float k = 1.0f - u / 0.22f;
            zonefx::Additive(dl, true);
            dl->AddQuadFilled(q[0], q[1], q[2], q[3], IM_COL32(255, 120, 60, (int)(120.0f * k * k)));
            zonefx::Additive(dl, false);
        }
        // Motes leave from wherever the front is now. Points are thrown at the
        // card at random and kept when the front has just reached them, so the
        // spray follows the burn line without having to trace it.
        const float rate = ban ? 120.0f : 130.0f;
        g.owed += rate * dt * settings::CardSpeedScale();
        int want = (int)g.owed; g.owed -= (float)want;
        const float left = g.dur - g.t;
        for (int tries = 0; want > 0 && tries < 260; ++tries) {
            const int pk = (int)(SummonRand01() * 0.9999f * (float)kXN);
            const float x = g.f[(size_t)pk] - front;
            if (x > 0.03f || x < -0.09f || (ban && gone[pk] > 0.0f)) continue;
            FxP* p = FxNew(); if (!p) break;
            --want;
            const ImVec2 o = P[pk];
            const float ddx = g.tx - o.x, ddy = g.ty - o.y;
            const float dl2 = std::sqrt(ddx * ddx + ddy * ddy);
            const float nx = dl2 > 1.0f ? -ddy / dl2 : 0.0f, ny = dl2 > 1.0f ? ddx / dl2 : 0.0f;
            p->x = o.x; p->y = o.y;
            if (!ban && SummonRand01() < 0.16f) {
                // Smoke, slow and thin.
                p->vx = FxR(-S(16.0f), S(16.0f)); p->vy = -FxR(S(24.0f), S(70.0f));
                p->drag = 0.8f; p->turb = S(60.0f); p->life = FxR(0.45f, 0.90f); p->flags = kFxSoft;
                p->r0 = side * FxR(0.05f, 0.10f); p->r1 = p->r0 * 3.2f; p->alpha = 0.13f;
                p->c0 = IM_COL32(96, 66, 54, 255); p->c1 = IM_COL32(62, 52, 54, 255); p->c2 = IM_COL32(34, 30, 36, 255);
                continue;
            }
            if (!ban && SummonRand01() < 0.42f) {
                // Flame: straight up and gone.
                p->vx = FxR(-S(26.0f), S(26.0f)); p->vy = -FxR(S(60.0f), S(170.0f));
                p->drag = 1.4f; p->grav = -S(60.0f); p->turb = S(150.0f);
                p->life = FxR(0.22f, 0.46f);
                p->r0 = FxR(S(1.6f), S(3.0f)); p->r1 = p->r0 * 0.25f;
                p->alpha = 0.85f;
                p->c0 = IM_COL32(255, 226, 150, 255); p->c1 = IM_COL32(255, 112, 40, 255);
                p->c2 = IM_COL32(150, 22, 24, 255);
                continue;
            }
            p->vx = o.x; p->vy = o.y; p->ax = g.tx + FxR(-side, side) * 0.16f; p->ay = g.ty + FxR(-side, side) * 0.20f;
            p->flags = kFxHome;
            p->life = left * FxR(0.35f, 0.75f) + XCarry() * FxR(0.95f, 1.15f);
            if (g.kind == Exit::Banish) {
                // Into the slit itself, and all in before it shuts.
                p->ax = g.tx + FxR(-side, side) * 0.05f; p->ay = g.ty + FxR(-side, side) * 0.16f;
                p->life = std::max(0.12f, left * FxR(0.70f, 1.00f));
                const float bow = FxR(-0.22f, 0.22f) * dl2;
                p->rvx = nx * bow; p->rvy = ny * bow;
                p->turb = S(5.0f);
                p->r0 = FxR(S(0.9f), S(2.0f)); p->r1 = p->r0 * 0.5f;
                p->alpha = 0.90f;
                const bool pale = SummonRand01() < 0.30f;
                p->c0 = pale ? IM_COL32(226, 232, 255, 255) : IM_COL32(136, 142, 214, 255);
                p->c1 = pale ? IM_COL32(158, 168, 236, 255) : IM_COL32(82, 84, 168, 255);
                p->c2 = IM_COL32(52, 48, 118, 255);
            } else {
                const float bow = FxR(-0.10f, 0.10f) * dl2;
                p->rvx = nx * bow; p->rvy = ny * bow - FxR(S(10.0f), S(38.0f));   // heat carries it up first
                p->turb = S(7.0f);
                if (SummonRand01() < 0.62f) {      // flake of ash, still warm at first
                    p->flags |= kFxShard;
                    p->r0 = FxR(S(1.3f), S(2.7f)); p->r1 = p->r0 * 0.7f;
                    p->alpha = 0.80f;
                    p->c0 = IM_COL32(236, 128, 70, 255); p->c1 = IM_COL32(150, 134, 126, 255);
                    p->c2 = IM_COL32(104, 96, 96, 255);
                } else {
                    p->r0 = FxR(S(0.8f), S(1.5f)); p->r1 = p->r0 * 0.4f;
                    p->alpha = 0.90f;
                    p->c0 = IM_COL32(255, 222, 160, 255); p->c1 = IM_COL32(238, 88, 40, 255);
                    p->c2 = IM_COL32(120, 22, 26, 255);
                }
            }
        }
    }
}

void Spent(const ImVec2 q[4]) {
    if (g_spent.size() >= 24) g_spent.erase(g_spent.begin());
    XSpent s; s.t = 0.0f;
    for (int i = 0; i < 4; ++i) s.q[i] = q[i];
    g_spent.push_back(s);
}
void DrawSpent(ImDrawList* dl, float dt) {
    const float dur = 0.62f / settings::CardSpeedScale();
    for (size_t i = 0; i < g_spent.size(); ) {
        XSpent& s = g_spent[i];
        s.t += dt;
        const float u = s.t / dur;
        if (u >= 1.0f) { g_spent.erase(g_spent.begin() + (long)i); continue; }
        ++i;
        dl->AddQuadFilled(s.q[0], s.q[1], s.q[2], s.q[3], XCol(6.0f, 3.0f, 6.0f, 0.52f * (1.0f - XSmooth(0.35f, 1.0f, u))));
        // The light runs in from the border and is out before the shape is.
        const float in = 0.17f * XSmooth(0.0f, 0.85f, u), lit = XSmooth(0.0f, 0.10f, u) * (1.0f - XSmooth(0.16f, 0.80f, u));
        if (lit <= 0.01f) continue;
        zonefx::Additive(dl, true);
        for (int L = 0; L < 3; ++L) {
            const float k = in + 0.024f * (float)L, kv = k * 0.686f;
            const ImVec2 p[4] = { FxQuadUV(s.q, k, kv), FxQuadUV(s.q, 1.0f - k, kv), FxQuadUV(s.q, 1.0f - k, 1.0f - kv), FxQuadUV(s.q, k, 1.0f - kv) };
            dl->AddPolyline(p, 4, L ? XCol(158.0f, 54.0f, 44.0f, lit * (L == 1 ? 0.42f : 0.18f)) : XCol(226.0f, 168.0f, 96.0f, lit * 0.80f), ImDrawFlags_Closed, S(L ? 2.6f : 1.3f));
        }
        zonefx::Additive(dl, false);
    }
}

void ShardsTo(const ImVec2 q[4], float tx, float ty) {
    for (int i = 0; i < 46; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const ImVec2 o = FxQuadUV(q, SummonRand01(), SummonRand01());
        const float dx = tx - o.x, dy = ty - o.y, d = std::sqrt(dx * dx + dy * dy);
        const float bow = FxR(-0.18f, 0.18f) * d;
        p->x = p->vx = o.x; p->y = p->vy = o.y;
        p->ax = tx + FxR(-S(14.0f), S(14.0f)); p->ay = ty + FxR(-S(18.0f), S(18.0f));
        if (d > 1.0f) { p->rvx = -dy / d * bow; p->rvy = dx / d * bow - FxR(0.0f, S(26.0f)); }
        p->turb = S(3.0f); p->flags = kFxHome | kFxShard;
        p->life = XCarry() * FxR(0.80f, 1.12f);
        p->r0 = FxR(S(1.8f), S(4.4f)); p->r1 = p->r0 * 0.55f; p->alpha = 0.92f;
        const bool red = SummonRand01() < 0.25f;
        p->c0 = red ? IM_COL32(204, 52, 48, 255) : IM_COL32(214, 206, 198, 255);
        p->c1 = red ? IM_COL32(140, 28, 34, 255) : IM_COL32(150, 142, 142, 255);
        p->c2 = IM_COL32(74, 66, 72, 255);
    }
}

void SmokeForm(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float t, float dt) {
    (void)dt;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    static float f[kXN]; static bool made = false;
    if (!made) { made = true; XFieldGrid(XMode::Form, 77u, 0.0f, 1.0f, f); }
    const float side = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y));
    // Smoke winds in from around the zone and settles where the card will be:
    // half of it behind the picture, half in front, so it has a depth.
    auto smoke = [&](int half) {
        for (int i = half; i < 34; i += 2) {
            const float h1 = XHash(i, 1, 5u), h2 = XHash(i, 2, 5u), h3 = XHash(i, 3, 5u), h4 = XHash(i, 4, 5u);
            const float k = t * 1.30f - h3 * 0.30f;
            if (k <= 0.0f || k >= 1.0f) continue;
            const float in = 1.0f - (1.0f - k) * (1.0f - k), an = h4 * 6.2831853f + 2.6f * in;
            const ImVec2 to = FxQuadUV(q, 0.08f + 0.84f * h1, 0.06f + 0.88f * h2);
            const float R = side * (0.62f + 0.30f * h3) * (1.0f - in);
            const float a = std::sin(k * 3.14159265f) * (0.25f + 0.13f * h2);
            FxSoft(dl, to.x + std::cos(an) * R, to.y + std::sin(an) * R * 0.85f, side * (0.17f + 0.15f * h4) * (1.15f - 0.35f * k),
                   FxAlpha(h1 < 0.5f ? IM_COL32(150, 140, 178, 255) : IM_COL32(84, 74, 110, 255), a));
        }
    };
    smoke(0);
    // The outline, drawn in light rather than in dots, and let go as it fills.
    const float line = XSmooth(0.04f, 0.22f, t) * (1.0f - XSmooth(0.62f, 1.0f, t));
    if (line > 0.01f) {
        const float r[4] = { -side * 0.030f, 0.0f, side * 0.022f, side * 0.120f }, a[4] = { 0.0f, 0.62f * line, 0.22f * line, 0.0f };
        const float now = t * 5.0f;
        zonefx::Additive(dl, true);
        Skirt(dl, q, 6, r, a, 4, IM_COL32(150, 138, 196, 255), [&](int i, int n) {
            const float w = 6.2831853f * (float)i / n;
            return 0.15f + 1.20f * XNoise(5.0f + 2.8f * std::cos(w) + now, 5.0f + 2.8f * std::sin(w), 21u);
        });
        zonefx::Additive(dl, false);
    }
    // Filled from the border inward. XMesh shows what lies ABOVE the front, so
    // run it from "nothing" down.
    static ImVec2 P[kXN];
    for (int j = 0; j <= kXV; ++j)
        for (int i = 0; i <= kXU; ++i) P[j * (kXU + 1) + i] = FxQuadUV(q, (float)i / kXU, (float)j / kXV);
    const float e = XSmooth(0.10f, 0.94f, t);
    XMesh(dl, tex, P, flip180, XMode::Form, 1.08f - 1.20f * e, f, 77u, 0.0f, 0.30f + 0.70f * e);
    smoke(1);
}

void ReturnTrail(ImDrawList* dl, uint32_t key, float cx, float cy, float w, float dt, bool dusk) {
    const int now = ImGui::GetFrameCount();
    XTrail* t = nullptr;
    for (XTrail& e : g_trails) if (e.key == key && now - e.stamp < 3) t = &e;
    if (!t) {
        if (g_trails.size() >= 16) g_trails.erase(g_trails.begin());
        g_trails.push_back(XTrail{});
        t = &g_trails.back(); t->key = key; t->n = 0;
    }
    t->w = w; t->stamp = now; t->dusk = dusk;
    AgeTrail(*t, dt);
    const float step = S(4.0f);
    const bool moved = t->n == 0 || std::fabs(cx - t->p[t->n - 1].x) + std::fabs(cy - t->p[t->n - 1].y) > step;
    if (moved) {
        if (t->n == 26) { for (int i = 1; i < 26; ++i) { t->p[i - 1] = t->p[i]; t->age[i - 1] = t->age[i]; } --t->n; }
        t->p[t->n] = ImVec2(cx, cy); t->age[t->n++] = 0.0f;
    }
    DrawTrail(dl, *t);
}

// ── Turn glow ────────────────────────────────────────────────────────────────
// Light lying on one player's Spell/Trap row: a fine line along its back edge and
// a slow wash rolling forward off it. o = the back edge, i = the edge facing the
// middle, each left to right on screen.
//   w         0..1, how lit the side is. The light opens out from the middle of
//             the row as it rises and draws back in as it falls.
//   strength  the player's setting, 0..1
void TurnGlow(ImDrawList* dl, const ImVec2 o[2], const ImVec2 i[2], bool mine, float w, float strength) {
    if (w * strength <= 0.006f) return;
    const float now = (float)ImGui::GetTime();
    const float breath = (0.86f + 0.14f * (0.5f + 0.5f * std::sin(now * 2.1f))) * strength;   // in step with the LP bars
    auto At = [&](float u, float v) {
        const float ax = o[0].x + (o[1].x - o[0].x) * u, ay = o[0].y + (o[1].y - o[0].y) * u;
        const float bx = i[0].x + (i[1].x - i[0].x) * u, by = i[0].y + (i[1].y - i[0].y) * u;
        return ImVec2(ax + (bx - ax) * v, ay + (by - ay) * v);
    };
    // Both ends run out over a long stretch: it starts just inside the end zones,
    // is still well lit at their outer corners, and is gone before the piles.
    static const float kOver = 0.075f, kInside = 0.055f;
    auto ends = [&](float u) {
        const float d = (kOver + (u < 0.5f ? u : 1.0f - u)) / (kOver + kInside);
        return std::pow(XSmooth(0.0f, 1.0f, d), 1.5f);
    };
    auto open = [&](float u) { return w * XSmooth(0.0f, 0.45f, w * 1.65f - std::fabs(u - 0.5f) * 2.0f); };
    const float c0[3] = { mine ? 58.0f : 255.0f, mine ? 134.0f : 44.0f, mine ? 255.0f : 58.0f };
    const float c1[3] = { mine ? 176.0f : 255.0f, mine ? 220.0f : 150.0f, mine ? 255.0f : 160.0f };
    const uint32_t seed = mine ? 71u : 93u;
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    auto cells = [&](unsigned int b, int nu, int nv) {
        for (int y = 0; y < nv; ++y)
            for (int x = 0; x < nu; ++x) {
                const unsigned int k = b + (unsigned)(y * (nu + 1) + x), m = k + (unsigned)nu + 1;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    };
    zonefx::Additive(dl, true);
    // The wash: uneven, like light through moving water, and always moving forward.
    {
        const int NU = 30, NV = 12;
        dl->PrimReserve(NU * NV * 6, (NU + 1) * (NV + 1));
        const unsigned int b = dl->_VtxCurrentIdx;
        float eu[NU + 1];
        for (int x = 0; x <= NU; ++x) {
            const float u = -kOver + (1.0f + 2.0f * kOver) * (float)x / NU;
            eu[x] = ends(u) * open(u) * breath;
        }
        for (int y = 0; y <= NV; ++y) {
            const float v = -0.20f + 1.14f * (float)y / NV;
            const float t = std::max(0.0f, v) / 0.94f;
            const float fall = v < 0.0f ? 0.70f * XSmooth(-0.20f, 0.0f, v) : (1.0f - t) * (1.0f - t) * (1.0f + 0.9f * t);
            const float hot = 0.55f * std::max(0.0f, 1.0f - std::fabs(v) / 0.22f);
            for (int x = 0; x <= NU; ++x) {
                const float u = -kOver + (1.0f + 2.0f * kOver) * (float)x / NU;
                const float n = 0.65f * XNoise(u * 7.0f + 3.0f, v * 2.6f - now * 0.42f + 400.0f, seed) +
                                0.35f * XNoise(u * 16.0f + 9.0f, v * 5.0f - now * 0.70f + 700.0f, seed + 5u);
                const float a = 0.27f * fall * eu[x] * (0.45f + 1.10f * n);
                dl->PrimWriteVtx(At(u, v), white, XCol(c0[0] + (c1[0] - c0[0]) * hot, c0[1] + (c1[1] - c0[1]) * hot, c0[2] + (c1[2] - c0[2]) * hot, a));
            }
        }
        cells(b, NU, NV);
    }
    // The line: one strip whose colour falls away on both sides, so it has no
    // edge of its own, and which narrows as it fades at the ends.
    {
        static const float kd[7] = { -9.0f, -2.8f, -0.9f, 0.0f, 0.9f, 4.0f, 15.0f };
        static const float ka[7] = { 0.0f, 0.13f, 0.44f, 0.92f, 0.44f, 0.15f, 0.0f };
        const int NU = 64;
        const float dx = i[0].x - o[0].x, dy = i[0].y - o[0].y;
        const float px = S(1.15f) / std::max(1.0f, std::sqrt(dx * dx + dy * dy));
        dl->PrimReserve(NU * 6 * 6, (NU + 1) * 7);
        const unsigned int b = dl->_VtxCurrentIdx;
        float eu[NU + 1], el[NU + 1];
        for (int x = 0; x <= NU; ++x) {
            const float u = -kOver + (1.0f + 2.0f * kOver) * (float)x / NU;
            el[x] = ends(u);
            eu[x] = el[x] * open(u) * breath * (0.74f + 0.42f * XNoise(u * 9.0f + now * 0.35f, now * 0.55f, seed + 11u));
        }
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x <= NU; ++x) {
                const float u = -kOver + (1.0f + 2.0f * kOver) * (float)x / NU;
                const float k = y == 3 ? 0.55f : 0.0f;       // white-hot only at its heart
                dl->PrimWriteVtx(At(u, kd[y] * px * (0.30f + 0.70f * el[x])), white,
                                 XCol(c1[0] + (255.0f - c1[0]) * k, c1[1] + (255.0f - c1[1]) * k, c1[2] + (255.0f - c1[2]) * k, ka[y] * eu[x]));
            }
        cells(b, NU, 6);
    }
    // Motes lifting off the line and carried forward. Each is a pure function of
    // its number and the time: nothing to store and nothing to reset.
    for (int k = 0; k < 18; ++k) {
        const float life = 1.7f + 1.7f * XHash(k, 1, seed);
        float ph = now / life + XHash(k, 2, seed);
        const int turn = (int)ph; ph -= (float)turn;        // a new place every time round
        const float u = -0.02f + 1.04f * XHash(k, 3 + turn * 7, seed) + 0.012f * std::sin(now * 1.3f + (float)k * 2.1f);
        const float v = -0.04f + ph * (0.34f + 0.46f * XHash(k, 4, seed));
        const float a = XSmooth(0.0f, 0.16f, ph) * (1.0f - ph) * (0.40f + 0.60f * XHash(k, 5, seed)) * ends(u) * open(u) * strength;
        if (a < 0.02f) continue;
        const ImVec2 p = At(u, v);
        const float r = S(0.9f) * (0.7f + 0.9f * XHash(k, 6, seed));
        FxSoft(dl, p.x, p.y, r * 4.2f, XCol(c0[0], c0[1], c0[2], 0.55f * a));
        FxSoft(dl, p.x, p.y, r * 1.5f, XCol(c1[0], c1[1], c1[2], 0.95f * a));
    }
    zonefx::Additive(dl, false);
}

void PoolGlow(ImDrawList* dl, const ImVec2 q[4], uint32_t attr, float seed) {
    ImU32 c;
    switch (attr & (~attr + 1u)) {             // lowest bit: one light for a card with several
        case 0x01: c = IM_COL32(176, 124, 66, 255);  break;   // EARTH
        case 0x02: c = IM_COL32(64, 128, 226, 255);  break;   // WATER
        case 0x04: c = IM_COL32(232, 70, 40, 255);   break;   // FIRE
        case 0x08: c = IM_COL32(74, 178, 104, 255);  break;   // WIND
        case 0x10: c = IM_COL32(240, 218, 150, 255); break;   // LIGHT
        case 0x20: c = IM_COL32(142, 78, 208, 255);  break;   // DARK
        case 0x40: c = IM_COL32(236, 180, 64, 255);  break;   // DIVINE
        default: return;
    }
    const float breath = 0.88f + 0.12f * std::sin((float)ImGui::GetTime() * 1.3f + seed);
    const float hx = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.25f, reach = hx * 0.36f;
    const float r[4] = { 0.0f, reach * 0.34f, reach * 0.66f, reach };
    const float a[4] = { 0.55f * breath, 0.162f * breath, 0.041f * breath, 0.0f };
    zonefx::Additive(dl, true);
    Skirt(dl, q, 0, r, a, 4, c, [](int, int) { return 1.0f; });
    zonefx::Additive(dl, false);
}

static const float kJoltDur = 0.34f;
void Jolt(float amp, float dx, float dy) {
    const float l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.001f || amp <= 0.0f) return;
    if (g_jolt_t >= 0.0f && g_jolt_amp * (1.0f - g_jolt_t / kJoltDur) > amp) return;
    g_jolt_t = 0.0f; g_jolt_amp = amp; g_jolt_dx = dx / l; g_jolt_dy = dy / l;
}
ImVec2 JoltOffset(float dt) {
    if (g_jolt_t < 0.0f) return ImVec2(0, 0);
    const float u = g_jolt_t / kJoltDur;
    g_jolt_t += dt;
    if (u >= 1.0f) { g_jolt_t = -1.0f; return ImVec2(0, 0); }
    // One knock and its rebounds, with a little sideways in it.
    const float env = (1.0f - u) * (1.0f - u);
    const float k = std::cos(u * 21.0f) * env * g_jolt_amp, s = std::sin(u * 29.0f) * env * g_jolt_amp * 0.35f;
    return ImVec2(std::floor(g_jolt_dx * k - g_jolt_dy * s + 0.5f), std::floor(g_jolt_dy * k + g_jolt_dx * s + 0.5f));
}

} // namespace dfx

namespace dfx {

void LandPuff(float cx, float cy, float w, float h, bool side, int kind, float power) {
    if (kind < 1) return;
    const float hw = w * 0.5f;
    const float hh = (side ? (w * w / (h > 1.0f ? h : 1.0f)) : h) * 0.5f;   // same box LandFx rings use
    const bool heavy = (kind == 2);
    // 3D view: the card landed on a tilted zone, so the puff leaves the edges
    // of that zone's projected quad (resolved from the landing point, the way
    // the landing rim finds it) rather than a flat box of the flight's size.
    ImVec2 zq[4];
    const bool onq = DuelZoneQuadNear(cx, cy, zq, nullptr, nullptr);
    float hu = 0.5f, hv = 0.5f, es = 0.0f;
    if (onq) FxCardReachUV(zq, side, hu, hv);
    // Dust: pale, slow, swelling as it thins — kicked out along the table.
    power = power < 0.0f ? 0.0f : (power > 1.0f ? 1.0f : power);
    const float push = heavy ? 0.80f + 0.75f * power : 1.0f;
    // The wave itself, and a few slow puffs left hanging behind it.
    {
        XWave wv;
        if (onq) {
            wv.q[0] = FxQuadUV(zq, 0.5f - hu, 0.5f - hv); wv.q[1] = FxQuadUV(zq, 0.5f + hu, 0.5f - hv);
            wv.q[2] = FxQuadUV(zq, 0.5f + hu, 0.5f + hv); wv.q[3] = FxQuadUV(zq, 0.5f - hu, 0.5f + hv);
        } else {
            wv.q[0] = ImVec2(cx - hw, cy - hh); wv.q[1] = ImVec2(cx + hw, cy - hh);
            wv.q[2] = ImVec2(cx + hw, cy + hh); wv.q[3] = ImVec2(cx - hw, cy + hh);
        }
        const float zs = std::fabs(wv.q[1].x - wv.q[0].x) * (side ? 0.686f : 1.0f);
        wv.t = 0.0f; wv.seed = (uint32_t)(SummonRand01() * 1.0e6f);
        wv.dur = heavy ? 0.30f + 0.26f * power : 0.26f;
        wv.reach = zs * (heavy ? 0.26f + 0.66f * power : 0.18f);
        wv.a = heavy ? 0.60f + 0.55f * power : 0.34f;
        if (g_waves.size() < 12) g_waves.push_back(wv);
        const int puffs = heavy ? 3 + (int)(9.0f * power) : 0;
        for (int i = 0; i < puffs; ++i) {
            FxP* p = FxNew(); if (!p) return;
            float nx, ny;
            if (onq) FxEdgePointQ(zq, hu, hv, p->x, p->y, nx, ny, es);
            else     FxEdgePoint(cx, cy, hw, hh, p->x, p->y, nx, ny);
            const float sp = push * FxR(S(50.0f), S(120.0f));
            p->vx = nx * sp; p->vy = ny * sp * 0.75f;
            p->drag = 4.5f; p->grav = -S(10.0f); p->turb = S(30.0f); p->flags = kFxSoft;
            p->life = push * FxR(0.34f, 0.62f);
            p->r0 = zs * FxR(0.06f, 0.11f); p->r1 = p->r0 * 2.6f; p->alpha = 0.22f;
            p->c0 = IM_COL32(214, 190, 156, 255); p->c1 = IM_COL32(150, 128, 108, 255); p->c2 = IM_COL32(74, 64, 62, 255);
        }
    }
    if (!heavy) return;
    // Sparks: a monster hits the table hard enough to throw a few.
    for (int i = 0; i < 3 + (int)(13.0f * power); ++i) {
        FxP* p = FxNew(); if (!p) return;
        float nx, ny;
        if (onq) FxEdgePointQ(zq, hu, hv, p->x, p->y, nx, ny, es);
        else     FxEdgePoint(cx, cy, hw, hh, p->x, p->y, nx, ny);
        const float sp = FxR(S(170.0f), S(300.0f));
        p->vx = nx * sp; p->vy = ny * sp - S(40.0f);
        p->drag = 4.5f; p->grav = S(260.0f);
        p->life = FxR(0.16f, 0.30f);
        p->r0 = FxR(S(0.8f), S(1.2f)); p->r1 = p->r0 * 0.4f;
        p->alpha = 0.90f; p->flags = kFxStreak;
        p->c0 = IM_COL32(255, 252, 236, 255); p->c1 = IM_COL32(255, 214, 130, 255);
        p->c2 = IM_COL32(214, 104, 40, 255);
    }
}

// ── A card broken in battle ──────────────────────────────────────────────────
// The card is cut once into irregular plates around the point of the blow, and
// from the first frame it is drawn as those plates. A fracture is not a line
// painted on top: it is the gap that opens where two plates part, dark at the
// bottom, with each plate tipped a little so it takes the light differently.
//
// `crack` (0..1): the blow, then the fracture running out in three jumps with a
// held breath between them. `part` (0..1): the plates let go, tumble and fade.
struct BreakCut {
    static const int kPlates = 40, kPts = 32;
    struct Plate { ImVec2 g, p[kPts]; float d[kPts], dg; int n; };
    uint32_t seed = 0; int used = 0, n = 0;
    ImVec2 c; float reach = 1.0f;
    Plate plate[kPlates];
};
static const float kCardAsp = 1.457f;                    // a card's height over its width
static const float kBreakAt[3] = { 0.00f, 0.34f, 0.68f };    // when each jump starts, in `crack`

static float BreakRnd(uint32_t seed, int i) {
    uint32_t h = (seed + (uint32_t)i * 2654435761u) ^ 0x9E3779B9u;
    h ^= h >> 15; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return (float)(h & 0xFFFF) / 65535.0f;
}

// Cuts the card for this seed, or hands back the cut made on an earlier frame.
static const BreakCut& BreakCutFor(uint32_t seed) {
    static BreakCut cache[4];
    static int clock = 0;
    BreakCut* o = &cache[0];
    for (BreakCut& e : cache) {
        if (e.used && e.seed == seed) { e.used = ++clock; return e; }
        if (e.used < o->used) o = &e;
    }
    BreakCut& k = *o;
    k.seed = seed; k.used = ++clock; k.n = 0;
    auto rnd = [&](int i) { return BreakRnd(seed, i); };
    const float tau = 6.2831853f, A = kCardAsp;
    // Working space: u across, v * A down, so a distance is the same both ways.
    const ImVec2 c(0.40f + 0.20f * rnd(900), (0.36f + 0.18f * rnd(901)) * A);
    // Seeds on loose rings, close together at the blow and wide at the corners.
    static const int   kIn[5] = { 5, 7, 9, 10, 9 };
    static const float kR[5]  = { 0.085f, 0.225f, 0.43f, 0.70f, 1.00f };
    ImVec2 s[BreakCut::kPlates]; int ns = 0, id = 0;
    for (int r = 0; r < 5; ++r) {
        const float turn = rnd(910 + r) * tau;
        for (int i = 0; i < kIn[r]; ++i, ++id) {
            const float a = turn + tau * ((float)i + 0.75f * (rnd(id) - 0.5f)) / kIn[r];
            const float d = kR[r] * (0.72f + 0.56f * rnd(100 + id));
            const ImVec2 q(c.x + std::cos(a) * d, c.y + std::sin(a) * d);
            if (q.x > -0.02f && q.x < 1.02f && q.y > -0.02f && q.y < A + 0.02f && ns < BreakCut::kPlates) s[ns++] = q;
        }
    }
    // How soon the fracture reaches a point: it runs further along some
    // directions than others, so its front is never a circle.
    const float ph1 = rnd(920) * tau, ph2 = rnd(921) * tau;
    auto reachAt = [&](const ImVec2& p) {
        const float dx = p.x - c.x, dy = p.y - c.y, a = std::atan2(dy, dx);
        return std::sqrt(dx * dx + dy * dy) * (1.0f + 0.22f * std::sin(a * 3.0f + ph1) + 0.14f * std::sin(a * 5.0f + ph2));
    };
    k.reach = 0.0f;
    for (int i = 0; i < ns && k.n < BreakCut::kPlates; ++i) {
        // Everything nearer to this seed than to any other.
        ImVec2 p[24] = { {0, 0}, {1, 0}, {1, A}, {0, A} }; int tag[24] = { -1, -1, -1, -1 }, n = 4;
        for (int j = 0; j < ns && n >= 3; ++j) {
            if (j == i) continue;
            const float nx = s[j].x - s[i].x, ny = s[j].y - s[i].y;
            const float m = (s[i].x + s[j].x) * 0.5f * nx + (s[i].y + s[j].y) * 0.5f * ny;
            ImVec2 o2[24]; int t2[24], m2 = 0;
            for (int e = 0; e < n && m2 < 22; ++e) {
                const ImVec2 &a = p[e], &b = p[(e + 1) % n];
                const float da = a.x * nx + a.y * ny - m, db = b.x * nx + b.y * ny - m;
                if (da <= 0.0f) { o2[m2] = a; t2[m2++] = tag[e]; }
                if ((da <= 0.0f) != (db <= 0.0f)) {
                    const float f = da / (da - db);
                    o2[m2] = ImVec2(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f);
                    t2[m2++] = (da <= 0.0f) ? j : tag[e];
                }
            }
            n = m2;
            for (int e = 0; e < n; ++e) { p[e] = o2[e]; tag[e] = t2[e]; }
        }
        if (n < 3) continue;
        BreakCut::Plate& pl = k.plate[k.n];
        pl.n = 0; pl.g = ImVec2(0, 0);
        auto put = [&](const ImVec2& w) {
            if (pl.n >= BreakCut::kPts) return;
            pl.d[pl.n] = reachAt(w); k.reach = std::max(k.reach, pl.d[pl.n]);
            pl.p[pl.n++] = ImVec2(w.x, w.y / A);
        };
        for (int e = 0; e < n; ++e) {
            const ImVec2 &a = p[e], &b = p[(e + 1) % n];
            const float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
            if (l < 0.004f) continue;
            put(a);
            if (tag[e] < 0 || l < 0.05f) continue;
            // Paper and board do not break straight. The kinks belong to the pair
            // of plates, so both sides of a fracture fit each other.
            const int lo = std::min(i, tag[e]), hi = std::max(i, tag[e]), h = 2000 + lo * 97 + hi * 4;
            const bool rev = i != lo;
            const int  kinks = l > 0.17f ? 2 : 1;
            for (int z = 0; z < kinks; ++z) {
                const int   zz = rev ? kinks - 1 - z : z;
                const float at = (zz + 1.0f + 0.5f * (rnd(h + zz) - 0.5f)) / (kinks + 1);
                const float by = (rnd(h + 2 + zz) - 0.5f) * 0.26f * std::min(l, 0.22f);
                const float f = rev ? 1.0f - at : at, side = rev ? -by : by;
                put(ImVec2(a.x + dx * f - dy / l * side, a.y + dy * f + dx / l * side));
            }
        }
        if (pl.n < 3) continue;
        for (int e = 0; e < pl.n; ++e) { pl.g.x += pl.p[e].x / pl.n; pl.g.y += pl.p[e].y / pl.n; }
        pl.dg = reachAt(ImVec2(pl.g.x, pl.g.y * A));
        ++k.n;
    }
    // Far plates first: what flies at the viewer from the middle lands on top.
    std::sort(k.plate, k.plate + k.n, [](const BreakCut::Plate& a, const BreakCut::Plate& b) { return a.dg > b.dg; });
    k.c = ImVec2(c.x, c.y / A);
    return k;
}

// How far the fracture has run, as a share of the way to the furthest corner.
static float BreakFront(float crack) {
    return 0.30f * XSmooth(kBreakAt[0], kBreakAt[0] + 0.07f, crack) + 0.30f * XSmooth(kBreakAt[1], kBreakAt[1] + 0.08f, crack)
         + 0.55f * XSmooth(kBreakAt[2], kBreakAt[2] + 0.11f, crack);
}

void BreakCard(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180,
               float crack, float part, uint32_t seed) {
    const BreakCut& k = BreakCutFor(seed);
    auto rnd = [&](int i) { return BreakRnd(seed, i); };
    const float tau = 6.2831853f;
    const float side = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y));
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel(), cs0 = FxQuadUV(q, k.c.x, k.c.y), mid = FxQuadUV(q, 0.5f, 0.5f);
    const float front = BreakFront(crack) * k.reach;

    // Each jump knocks the whole card, the last one hardest.
    float jx = 0.0f, jy = 0.0f, knock = 0.0f;
    if (part <= 0.0f)
        for (int j = 0; j < 3; ++j) {
            const float u = (crack - kBreakAt[j]) / 0.24f;
            if (u < 0.0f || u >= 1.0f) continue;
            const float e = (1.0f - u) * (1.0f - u) * (j == 2 ? 1.0f : 0.65f), a = rnd(940 + j) * tau;
            jx += std::cos(a) * std::cos(u * 17.0f) * e * side * 0.026f;
            jy += std::sin(a) * std::cos(u * 17.0f) * e * side * 0.026f;
            knock = std::max(knock, e);
        }
    const float shrink = 1.0f - 0.022f * knock;
    auto place = [&](const ImVec2& p) { return ImVec2(mid.x + (p.x - mid.x) * shrink + jx, mid.y + (p.y - mid.y) * shrink + jy); };
    const ImVec2 cs = place(cs0);

    const float open = 0.55f + 0.30f * XSmooth(kBreakAt[1], kBreakAt[1] + 0.10f, crack) + 0.75f * XSmooth(kBreakAt[2], 1.0f, crack);
    const float fly  = 1.0f - (1.0f - part) * (1.0f - part);
    const float fade = 1.0f - XSmooth(0.45f, 1.0f, part);
    // Heat under the card, building through the last jump and let out as it goes.
    const float heat = XSmooth(kBreakAt[2], 1.0f, crack) * (1.0f - XSmooth(0.0f, 0.45f, part));

    // ── Where every plate is this frame ──────────────────────────────────────
    static ImVec2 S0[BreakCut::kPlates][BreakCut::kPts], S1[BreakCut::kPlates][BreakCut::kPts];   // rim, and a fringe one pixel out
    static float  L[BreakCut::kPlates][BreakCut::kPts];                                            // -1 away from the light .. 1 toward it
    static ImVec2 G[BreakCut::kPlates];
    static float  H[BreakCut::kPlates], T[BreakCut::kPlates];                                      // how loose, how lit
    int nv = 0;
    for (int i = 0; i < k.n; ++i) {
        const BreakCut::Plate& pl = k.plate[i];
        nv += pl.n;
        const float r1 = rnd(200 + i), r2 = rnd(300 + i), r3 = rnd(400 + i);
        const float loose = XSmooth(pl.dg - 0.02f, pl.dg + 0.12f, front);
        const float near_ = 1.0f - std::min(1.0f, pl.dg / (0.75f * k.reach));
        H[i] = loose;
        const ImVec2 g = place(FxQuadUV(q, pl.g.x, pl.g.y));
        // A hair apart while it still holds; then thrown, the middle hardest.
        const float push = loose * 0.014f * open + fly * (0.22f + 0.42f * r1 + 0.40f * near_);
        const ImVec2 off((g.x - cs.x) * push + side * 0.12f * (r3 - 0.5f) * fly,
                         (g.y - cs.y) * push - side * (0.08f + 0.18f * r3) * fly + side * (0.42f + 0.60f * r2) * part * part);
        const float a  = (r2 - 0.5f) * (0.055f * loose * open + 2.3f * fly), ca = std::cos(a), sa = std::sin(a);
        const float ta = r3 * tau, tx = std::cos(ta), ty = std::sin(ta);       // the axis it tumbles about
        const float sq = std::cos(fly * (0.5f + 1.2f * r1));                   // foreshortening as it turns
        const float sc = 1.0f + (near_ * 0.34f + (r1 - 0.5f) * 0.16f) * fly;   // nearer the viewer, so larger
        G[i] = ImVec2(g.x + off.x, g.y + off.y);
        T[i] = 1.0f + (r2 - 0.62f) * (0.30f * loose + 0.34f * fly);
        for (int e = 0; e < pl.n; ++e) {
            const ImVec2 o = place(FxQuadUV(q, pl.p[e].x, pl.p[e].y));
            float x = (o.x - g.x) * sc, y = (o.y - g.y) * sc;
            const float al = (x * tx + y * ty) * (1.0f - sq);
            x -= tx * al; y -= ty * al;
            S0[i][e] = ImVec2(G[i].x + x * ca - y * sa, G[i].y + x * sa + y * ca);
        }
        // Pull the rim in where the fracture has passed: the gap itself.
        ImVec2 nrm[BreakCut::kPts];
        for (int e = 0; e < pl.n; ++e) {
            const ImVec2 &a0 = S0[i][(e + pl.n - 1) % pl.n], &b0 = S0[i][(e + 1) % pl.n];
            float nx = b0.y - a0.y, ny = a0.x - b0.x;
            const float l = std::sqrt(nx * nx + ny * ny);
            if (l > 0.01f) { nx /= l; ny /= l; }
            if (nx * (S0[i][e].x - G[i].x) + ny * (S0[i][e].y - G[i].y) < 0.0f) { nx = -nx; ny = -ny; }
            nrm[e] = ImVec2(nx, ny);
        }
        for (int e = 0; e < pl.n; ++e) {
            const float o  = XSmooth(pl.d[e] - 0.01f, pl.d[e] + 0.10f, front);
            const float nr = 1.0f - std::min(1.0f, pl.d[e] / (0.60f * k.reach));
            const float gap = part > 0.0f ? 0.0f : side * (0.0045f + 0.0110f * nr * nr) * open * o;
            S0[i][e].x -= nrm[e].x * gap; S0[i][e].y -= nrm[e].y * gap;
            S1[i][e] = ImVec2(S0[i][e].x + nrm[e].x * 0.9f, S0[i][e].y + nrm[e].y * 0.9f);
            L[i][e]  = (nrm[e].x * -0.55f + nrm[e].y * -0.83f) * o;
        }
    }

    // ── Under the plates: the dark of the break, or their shadows on the mat ─
    if (part < 0.30f) {
        const float d = 1.0f - part / 0.30f;
        dl->PrimReserve(12, 5);
        const unsigned int b = dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(cs, white, XCol(10.0f + 168.0f * heat, 5.0f + 34.0f * heat, 8.0f + 16.0f * heat, 0.96f * d));
        for (int e = 0; e < 4; ++e) {
            const ImVec2 w = place(q[e]);
            dl->PrimWriteVtx(ImVec2(w.x + (cs.x - w.x) * 0.015f, w.y + (cs.y - w.y) * 0.015f), white,
                             XCol(10.0f + 46.0f * heat, 5.0f + 5.0f * heat, 8.0f + 6.0f * heat, 0.96f * d));
        }
        for (int e = 0; e < 4; ++e) {
            dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + e)); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + (e + 1) % 4));
        }
    }
    if (part > 0.0f) {
        const float dx = side * 0.030f * fly, dy = side * 0.055f * fly;
        dl->PrimReserve(nv * 3, nv + k.n);
        for (int i = 0; i < k.n; ++i) {
            const int n = k.plate[i].n;
            const unsigned int b = dl->_VtxCurrentIdx;
            dl->PrimWriteVtx(ImVec2(G[i].x + dx, G[i].y + dy), white, XCol(0, 0, 0, 0.42f * fade * fly));
            for (int e = 0; e < n; ++e) dl->PrimWriteVtx(ImVec2(S1[i][e].x + dx, S1[i][e].y + dy), white, XCol(0, 0, 0, 0.10f * fade * fly));
            for (int e = 0; e < n; ++e) {
                dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + e)); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + (e + 1) % n));
            }
        }
    }

    // ── The plates, all in one draw ──────────────────────────────────────────
    // Middle, a ring just inside the rim, the rim (lit or shaded by the way it
    // faces, which is what gives a plate its thickness), and a one-pixel fringe.
    if (tex) dl->PushTexture(tex);
    dl->PrimReserve(nv * 15, nv * 3 + k.n);
    for (int i = 0; i < k.n; ++i) {
        const BreakCut::Plate& pl = k.plate[i];
        const int n = pl.n;
        const float base = (1.0f - 0.17f * H[i]) * T[i];
        auto uv = [&](const ImVec2& p) { return !tex ? white : (flip180 ? ImVec2(1.0f - p.x, 1.0f - p.y) : p); };
        auto col = [&](float l, float a) { return tex ? XCol(255 * l, 255 * l, 255 * l, a) : XCol(44 * l, 30 * l, 56 * l, a); };
        const unsigned int b = dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(G[i], uv(pl.g), col(base, fade));
        for (int e = 0; e < n; ++e) {
            const ImVec2 &w = S0[i][e], &p = pl.p[e];
            const float ex = G[i].x - w.x, ey = G[i].y - w.y, l = std::sqrt(ex * ex + ey * ey);
            const float in = std::min(0.40f, side * 0.022f / std::max(l, 0.5f));
            const float rim = L[i][e] > 0.0f ? base + (1.12f - base) * L[i][e] : base * (1.0f + 0.62f * L[i][e]);
            dl->PrimWriteVtx(ImVec2(w.x + ex * in, w.y + ey * in), uv(ImVec2(p.x + (pl.g.x - p.x) * in, p.y + (pl.g.y - p.y) * in)), col(base, fade));
            dl->PrimWriteVtx(w, uv(p), col(rim, fade));
            dl->PrimWriteVtx(S1[i][e], uv(p), col(rim, 0.0f));
        }
        for (int e = 0; e < n; ++e) {
            const unsigned int u = b + 1 + (unsigned)e * 3, v = b + 1 + (unsigned)((e + 1) % n) * 3;
            const unsigned int t[15] = { b, u, v,  u, u + 1, v + 1,  u, v + 1, v,  u + 1, u + 2, v + 2,  u + 1, v + 2, v + 1 };
            for (unsigned int x : t) dl->PrimWriteIdx((ImDrawIdx)x);
        }
    }
    if (tex) dl->PopTexture();

    // ── The blow, and the instant it lets go: a few hot frames each ──────────
    const float f1 = crack < 0.16f ? 1.0f - crack / 0.16f : 0.0f;
    const float f2 = part > 0.0f && part < 0.30f ? 1.0f - part / 0.30f : 0.0f;
    const float fl = std::max(0.90f * f1 * f1, 0.60f * f2 * f2);
    if (fl <= 0.01f) return;
    const float R0 = side * (f1 > 0.0f ? 0.20f + 0.26f * (1.0f - f1) : 0.45f + 0.35f * (1.0f - f2));
    const int M = 20;
    zonefx::Additive(dl, true);
    dl->PrimReserve(M * 3, M + 1);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(cs, white, XCol(255, 214, 172, fl));
    for (int i = 0; i < M; ++i) {
        const float r = R0 * (0.80f + 0.40f * rnd(960 + i)), a = tau * i / M;       // uneven, never a disc
        dl->PrimWriteVtx(ImVec2(cs.x + std::cos(a) * r, cs.y + std::sin(a) * r), white, IM_COL32(190, 50, 34, 0));
    }
    for (int i = 0; i < M; ++i) {
        dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + (i + 1) % M));
    }
    zonefx::Additive(dl, false);
}

// Splinters off the fracture each time it jumps. c0..c1 is the span of `crack`
// this frame covered.
void BreakChips(const ImVec2 q[4], float c0, float c1, uint32_t seed) {
    const float side = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y));
    for (int j = 0; j < 3; ++j) {
        const float at = kBreakAt[j] + 0.03f;
        if (c0 >= at || c1 < at) continue;
        const BreakCut& k = BreakCutFor(seed);
        const float to = BreakFront(kBreakAt[j] + 0.12f) * k.reach;
        const ImVec2 cs = FxQuadUV(q, k.c.x, k.c.y);
        int want = 7 + 4 * j;
        for (int tries = 0; want > 0 && tries < 120; ++tries) {
            const BreakCut::Plate& pl = k.plate[(int)(SummonRand01() * 0.999f * k.n)];
            const int e = (int)(SummonRand01() * 0.999f * pl.n);
            if (pl.d[e] > to) continue;
            FxP* p = FxNew(); if (!p) return;
            --want;
            const ImVec2 o = FxQuadUV(q, pl.p[e].x, pl.p[e].y);
            const float dx = (o.x - cs.x) / side, dy = (o.y - cs.y) / side;
            p->x = o.x; p->y = o.y;
            p->vx = dx * FxR(S(90.0f), S(210.0f)) + FxR(-S(26.0f), S(26.0f));
            p->vy = dy * FxR(S(60.0f), S(150.0f)) - FxR(S(30.0f), S(120.0f));
            p->drag = 1.6f; p->grav = S(520.0f); p->turb = FxR(-6.0f, 6.0f);
            p->life = FxR(0.20f, 0.42f); p->flags = kFxShard;
            p->r0 = FxR(S(0.9f), S(2.1f)); p->r1 = p->r0 * 0.6f; p->alpha = 0.90f;
            p->c0 = IM_COL32(236, 224, 208, 255); p->c1 = IM_COL32(168, 152, 144, 255); p->c2 = IM_COL32(84, 70, 72, 255);
        }
    }
}

void CrackShards(float cx, float cy, float w, float h) {
    const float hw = w * 0.5f, hh = h * 0.5f;
    // 3D view: the debris starts from the card's own footprint on the zone's
    // projected quad (a card passed wider than tall was lying sideways), not
    // from a flat box. Once loose it falls in screen space, as debris should.
    ImVec2 zq[4];
    const bool onq = DuelZoneQuadNear(cx, cy, zq, nullptr, nullptr);
    float hu = 0.5f, hv = 0.5f;
    if (onq) FxCardReachUV(zq, w > h, hu, hv);
    // Chips of the card itself: grey, hard-edged, tumbling as they drop.
    for (int i = 0; i < 8; ++i) {
        FxP* p = FxNew(); if (!p) return;
        if (onq) {
            const float s = FxR(-1.0f, 1.0f) * 0.85f, t = FxR(-1.0f, 1.0f) * 0.85f;
            const ImVec2 o = FxQuadUV(zq, 0.5f + s * hu, 0.5f + t * hv);
            p->x = o.x; p->y = o.y;
            p->vx = s * FxR(S(40.0f), S(110.0f));
        } else {
        p->x = cx + FxR(-hw, hw) * 0.85f; p->y = cy + FxR(-hh, hh) * 0.85f;
        p->vx = (p->x - cx) / (hw > 1.0f ? hw : 1.0f) * FxR(S(40.0f), S(110.0f));
        }
        p->vy = -FxR(S(20.0f), S(120.0f));
        p->drag = 0.8f; p->grav = S(620.0f);
        p->life = FxR(0.34f, 0.58f);
        p->r0 = FxR(S(2.0f), S(3.8f)); p->r1 = p->r0 * 0.6f;
        p->turb = FxR(-6.0f, 6.0f);              // doubles as the spin rate for a shard
        p->alpha = 0.85f; p->flags = kFxShard;
        p->c0 = IM_COL32(238, 230, 222, 255); p->c1 = IM_COL32(156, 146, 146, 255);
        p->c2 = IM_COL32(72, 62, 68, 255);
    }
    // ...and the embers it leaves, dying from gold through crimson.
    for (int i = 0; i < 8; ++i) {
        FxP* p = FxNew(); if (!p) return;
        if (onq) {
            const ImVec2 o = FxQuadUV(zq, 0.5f + FxR(-hu, hu), 0.5f + FxR(-hv, hv));
            p->x = o.x; p->y = o.y;
        } else {
        p->x = cx + FxR(-hw, hw); p->y = cy + FxR(-hh, hh);
        }
        p->vx = FxR(-S(55.0f), S(55.0f)); p->vy = -FxR(S(15.0f), S(75.0f));
        p->drag = 1.4f; p->grav = S(170.0f); p->turb = S(90.0f);
        p->life = FxR(0.38f, 0.66f);
        p->r0 = FxR(S(0.9f), S(1.6f)); p->r1 = p->r0 * 0.4f;
        p->alpha = 0.90f;
        p->c0 = IM_COL32(255, 238, 204, 255); p->c1 = IM_COL32(240, 98, 48, 255);
        p->c2 = IM_COL32(150, 20, 32, 255);
    }
}

void HitSparks(float cx, float cy, float size, float ux, float uy) {
    const bool aimed = (ux != 0.0f || uy != 0.0f);
    const float base = aimed ? std::atan2(uy, ux) : 0.0f;
    for (int i = 0; i < 18; ++i) {
        FxP* p = FxNew(); if (!p) return;
        // Aimed: a cone carried on through the target, thickest down its axis.
        // Unaimed: all the way round.
        const float ang = aimed ? base + (SummonRand01() + SummonRand01() - 1.0f) * 1.05f
                                : SummonRand01() * 6.2831853f;
        const float ca = std::cos(ang), sa = std::sin(ang);
        const bool ember = (i >= 14);            // the last few hang back and glow
        const float sp = size * (ember ? FxR(0.8f, 1.8f) : FxR(2.6f, 5.6f));
        p->x = cx + ca * size * 0.18f; p->y = cy + sa * size * 0.18f;
        p->vx = ca * sp; p->vy = sa * sp;
        p->drag = ember ? 2.2f : 3.8f; p->grav = S(140.0f);
        p->life = ember ? FxR(0.30f, 0.44f) : FxR(0.18f, 0.40f);
        p->r0 = ember ? FxR(S(1.0f), S(1.7f)) : FxR(S(0.8f), S(1.4f)); p->r1 = p->r0 * 0.35f;
        p->alpha = 0.92f;
        if (ember) {
            p->turb = S(70.0f);
            p->c0 = IM_COL32(255, 244, 214, 255); p->c1 = IM_COL32(255, 196, 96, 255);
            p->c2 = IM_COL32(190, 40, 36, 255);
        } else {
            p->flags = kFxStreak;
            p->c0 = IM_COL32(255, 250, 244, 255); p->c1 = IM_COL32(255, 92, 72, 255);
            p->c2 = IM_COL32(150, 16, 30, 255);
        }
    }
}

void LpShed(float cx, float cy, float w, bool heal) {
    const int n = heal ? 10 : 12;
    for (int i = 0; i < n; ++i) {
        FxP* p = FxNew(); if (!p) return;
        if (heal) {
            // Drawn upward toward the bar, alongside the "+N".
            p->x = cx + FxR(-w, w) * 0.28f; p->y = cy + FxR(S(8.0f), S(34.0f));
            p->vx = FxR(-S(14.0f), S(14.0f)); p->vy = -FxR(S(30.0f), S(85.0f));
            p->drag = 1.6f; p->grav = -S(40.0f); p->turb = S(70.0f);
            p->life = FxR(0.50f, 0.90f);
            p->age  = -FxR(0.0f, 0.18f);         // staggered, so it reads as a stream
            p->r0 = FxR(S(1.0f), S(1.7f)); p->r1 = p->r0 * 0.5f;
            p->alpha = 0.85f;
            p->c0 = IM_COL32(250, 255, 224, 255); p->c1 = IM_COL32(200, 230, 120, 255);
            p->c2 = IM_COL32(232, 192, 92, 255);
        } else {
            // Knocked off the bar and falling.
            p->x = cx + FxR(-w, w) * 0.40f; p->y = cy + FxR(-S(4.0f), S(4.0f));
            p->vx = FxR(-S(70.0f), S(70.0f)); p->vy = FxR(-S(60.0f), S(50.0f));
            p->drag = 1.3f; p->grav = S(280.0f); p->turb = S(40.0f);
            p->life = FxR(0.36f, 0.70f);
            p->r0 = FxR(S(1.0f), S(1.8f)); p->r1 = p->r0 * 0.4f;
            p->alpha = 0.90f;
            p->c0 = IM_COL32(255, 226, 206, 255); p->c1 = IM_COL32(255, 80, 70, 255);
            p->c2 = IM_COL32(130, 14, 26, 255);
        }
    }
}

void ChainSparks(float cx, float cy, float r, bool resolve) {
    const int n = resolve ? 12 : 8;
    for (int i = 0; i < n; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const float ang = ((float)i + SummonRand01()) * (6.2831853f / (float)n);
        const float ca = std::cos(ang), sa = std::sin(ang);
        const float sp = r * (resolve ? FxR(3.0f, 6.0f) : FxR(1.8f, 3.6f));
        p->x = cx + ca * r * 0.85f; p->y = cy + sa * r * 0.85f;
        p->vx = ca * sp; p->vy = sa * sp;
        p->drag = 5.0f; p->grav = S(60.0f);
        p->life = resolve ? FxR(0.20f, 0.36f) : FxR(0.16f, 0.28f);
        p->r0 = FxR(S(0.8f), S(1.3f)); p->r1 = p->r0 * 0.4f;
        p->alpha = 0.90f;
        if (resolve || (i & 1)) p->flags = kFxStreak;
        // White-hot to gold to a dim amber: the seal's own ramp, never red,
        // so the sparks stand off the crimson board instead of sinking into it.
        p->c0 = IM_COL32(255, 252, 238, 255); p->c1 = IM_COL32(255, 220, 140, 255);
        p->c2 = IM_COL32(176, 118, 46, 255);
    }
}

// The chain link's arrival, in the activation's language: gold motes drawn in
// from around the link onto the ring's line (kFxPull, like the activation's
// motes onto a card's border), held there until the ring lands, then let go
// outward and up.
void ChainGather(float cx, float cy, float r, float pull_t) {
    const int N = 44;   // many, and fine: a dust of gold, not beads
    for (int i = 0; i < N; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const float ang = ((float)i + FxR(0.0f, 0.6f)) * (6.2831853f / (float)N);
        const float ca = std::cos(ang), sa = std::sin(ang);
        // They come in on a slight curl, not straight down the radius.
        // Close in, so the spring brings them as short gold flecks rather
        // than long spikes.
        const float a0 = ang + 0.35f, out = r * FxR(1.30f, 1.65f);
        p->x  = cx + std::cos(a0) * out; p->y = cy + std::sin(a0) * out;
        p->ax = cx + ca * r * 0.92f;     p->ay = cy + sa * r * 0.92f;
        p->pull_t = pull_t * FxR(0.85f, 1.0f);
        const float rs = FxR(S(60.0f), S(130.0f));
        p->rvx = ca * rs; p->rvy = sa * rs - S(50.0f);
        p->drag = 6.0f; p->turb = S(40.0f);
        p->phase = FxR(0.0f, 6.2831853f);
        p->life = pull_t + FxR(0.25f, 0.45f);
        p->r0 = FxR(S(0.40f), S(0.70f)); p->r1 = p->r0 * 0.4f;
        p->alpha = 0.85f; p->flags = kFxPull;
        p->c0 = IM_COL32(255, 236, 176, 255); p->c1 = IM_COL32(244, 200, 104, 255);
        p->c2 = IM_COL32(190, 124, 48, 255);
    }
}

// The link landing (and resolving), in the summon's language: warm embers off
// the ring rising and fanning out, and a few long streaks thrown up and out
// ahead of them — SpawnSummonBurstAt's recipe and colours, round a circle
// instead of a card's border.
void ChainBurst(float cx, float cy, float r, bool resolve) {
    float k = r / S(46.0f);
    if (k < 0.6f) k = 0.6f;
    if (k > 1.3f) k = 1.3f;
    const ImU32 c0 = IM_COL32(255, 252, 235, 255), c1 = IM_COL32(255, 205, 80, 255),
                c2 = IM_COL32(214, 96, 36, 255);
    const int N = resolve ? 56 : 44;   // more of them, much finer
    for (int i = 0; i < N; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const float ang = ((float)i + SummonRand01()) * (6.2831853f / (float)N);
        const float ca = std::cos(ang), sa = std::sin(ang);
        p->x = cx + ca * r * 0.95f + FxR(-S(1.2f), S(1.2f));
        p->y = cy + sa * r * 0.95f + FxR(-S(1.2f), S(1.2f));
        p->vx = (ca * S(38.0f) + FxR(-S(9.0f), S(9.0f))) * k;
        p->vy = (sa * S(14.0f) - (S(46.0f) + SummonRand01() * S(74.0f))) * k;
        p->drag = 1.1f; p->grav = S(30.0f) * k; p->turb = S(110.0f) * k;
        p->phase = FxR(0.0f, 6.2831853f);
        p->life = FxR(0.32f, 0.62f);
        p->r0 = FxR(S(0.35f), S(0.75f)) * (0.70f + 0.30f * k); p->r1 = p->r0 * 0.35f;
        p->alpha = 0.88f;
        p->c0 = c0; p->c1 = c1; p->c2 = c2;
    }
    const int NS = resolve ? 10 : 8;
    for (int i = 0; i < NS; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const float ang = FxR(0.0f, 6.2831853f);
        const float ca = std::cos(ang), sa = std::sin(ang);
        p->x = cx + ca * r * 0.95f; p->y = cy + sa * r * 0.95f;
        const float sp = FxR(S(170.0f), S(280.0f)) * k;
        p->vx = ca * sp * 0.7f; p->vy = sa * sp * 0.35f - sp * 0.75f;
        p->drag = 3.0f; p->grav = S(40.0f) * k;
        p->life = FxR(0.20f, 0.34f);
        p->r0 = FxR(S(0.40f), S(0.60f)); p->r1 = p->r0 * 0.4f;
        p->alpha = 0.95f; p->flags = kFxStreak;
        p->c0 = c0; p->c1 = c1; p->c2 = c2;
    }
}

void ChainEmbers(float cx, float cy, float r, int n, bool burst) {
    for (int i = 0; i < n; ++i) {
        FxP* p = FxNew(); if (!p) return;
        // Shed off the lower rim and drifting up past the seal, wandering a
        // little; a burst throws them up and out harder and all at once.
        // A burst comes off the lower rim; the slow drift rises up the ring's
        // two sides, outside it, so it never crosses the number.
        const bool  left = SummonRand01() < 0.5f;
        const float side = FxR(-0.35f, 0.55f);
        const float ang = burst ? 3.14159265f * (0.10f + 0.80f * SummonRand01())
                                : (left ? 3.14159265f - side : side);
        const float rr  = burst ? r * FxR(0.80f, 1.05f) : r * FxR(1.02f, 1.16f);
        p->x = cx + std::cos(ang) * rr * (burst ? 0.6f : 1.0f);
        p->y = cy + std::sin(ang) * rr * (burst ? 0.4f : 0.9f);
        if (burst) {
            const float a2 = -3.14159265f * (0.15f + 0.70f * SummonRand01());   // upward fan
            const float sp = r * FxR(2.2f, 4.6f);
            p->vx = std::cos(a2) * sp; p->vy = std::sin(a2) * sp;
            p->drag = 2.4f; p->grav = -S(30.0f); p->turb = S(90.0f);
            p->life = FxR(0.55f, 1.00f);
        } else {
            p->vx = (left ? -1.0f : 1.0f) * FxR(S(0.0f), S(8.0f)); p->vy = -FxR(S(22.0f), S(52.0f));
            p->drag = 1.2f; p->grav = -S(26.0f); p->turb = S(55.0f);
            p->life = FxR(0.70f, 1.25f);
        }
        p->phase = FxR(0.0f, 6.2831853f);
        p->r0 = FxR(S(0.40f), S(0.75f)); p->r1 = p->r0 * 0.35f;
        p->alpha = burst ? 0.95f : 0.80f;
        p->c0 = IM_COL32(255, 250, 232, 255); p->c1 = IM_COL32(255, 212, 128, 255);
        p->c2 = IM_COL32(150, 96, 36, 255);
    }
}

void FlipGlint(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float u, bool side) {
    if (u <= 0.5f || u >= 1.0f) return;          // only while the face is opening
    const float w = mx.x - mn.x, h = mx.y - mn.y;
    if (w < 3.0f || h < 3.0f) return;
    const float g  = (u - 0.5f) * 2.0f;          // 0 → 1 across the sweep
    const float a  = std::sin(g * 3.14159265f) * 0.58f;
    if (a < 0.02f) return;
    const float bw = w * 0.17f;                  // half-width of the band
    const float sl = h * 0.22f;                  // lean: the top leads the bottom
    const float xc = mn.x - bw - sl + (w + 2.0f * (bw + sl)) * g;
    const ImU32 mid = IM_COL32(255, 248, 226, (int)(a * 255.0f));
    const ImU32 rim = IM_COL32(255, 248, 226, 0);
    // The band is worked out across the rect it was handed, then each corner is
    // placed on the CARD. Upright, the card is that rect (through the zone's
    // projection in 3D). Sideways, the card is the rect turned a quarter turn
    // about its centre and overhanging it, so the corner's position across the
    // rect (-1..1 each way) is re-read against the turned card's own reach —
    // the same layout DrawCardFitRotated draws the card with, in both views.
    const float ar = 560.0f / 816.0f;            // card width : height
    const float rcx = (mn.x + mx.x) * 0.5f, rcy = (mn.y + mx.y) * 0.5f;
    float pcu = 0.5f, pcv = 0.5f, phu = 0.5f, phv = 0.5f;    // 3D sideways: centre + reach in (u,v)
    float fhw = w * 0.5f, fhh = h * 0.5f;                    // Top Down sideways: reach in pixels
    if (side) {
        if (g_pv_on) {
            float qw = 0.0f, qh = 0.0f;
            PvQuadSize(qw, qh);
            const float aw = g_pv_max.x - g_pv_min.x, ah = g_pv_max.y - g_pv_min.y;
            if (qw > 0.0f && qh > 0.0f && aw > 0.0f && ah > 0.0f) {
                pcu = (rcx - g_pv_min.x) / aw; pcv = (rcy - g_pv_min.y) / ah;
                phu = qh * (h / ah) * 0.5f / qw;
                phv = ar * (w / aw) * 0.5f;
            } else side = false;
        } else {
            const float ch = (h < w / ar) ? h : w / ar;      // the upright card's height in this rect
            fhw = ch * 0.5f; fhh = ch * ar * 0.5f;
        }
    }
    auto pt = [&](float x, float y) {
        if (x < mn.x) x = mn.x;                  // keep the light on the card
        if (x > mx.x) x = mx.x;
        if (side) {
            const float s = (x - rcx) / (w * 0.5f), t = (y - rcy) / (h * 0.5f);
            return g_pv_on ? PvMapUV(pcu + s * phu, pcv + t * phv)
                           : ImVec2(rcx + s * fhw, rcy + t * fhh);
        }
        const ImVec2 q(x, y);
        return g_pv_on ? PvMap(q) : q;
    };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(12, 6);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(pt(xc - bw + sl, mn.y), uv, rim);   // 0 top, trailing edge
    dl->PrimWriteVtx(pt(xc + sl,      mn.y), uv, mid);   // 1 top, centre
    dl->PrimWriteVtx(pt(xc + bw + sl, mn.y), uv, rim);   // 2 top, leading edge
    dl->PrimWriteVtx(pt(xc - bw - sl, mx.y), uv, rim);   // 3 bottom
    dl->PrimWriteVtx(pt(xc - sl,      mx.y), uv, mid);   // 4
    dl->PrimWriteVtx(pt(xc + bw - sl, mx.y), uv, rim);   // 5
    static const int ix[12] = { 0,1,4,  0,4,3,  1,2,5,  1,5,4 };
    for (int i = 0; i < 12; ++i) dl->PrimWriteIdx((ImDrawIdx)(b + ix[i]));
}

} // namespace dfx

// The pop-up's burst is in mid-air at the centre of the screen, so it gets the
// embers but not the ring that a summon leaves on the mat.
static bool g_fx_burst_ring = true;

// Spawn the summon burst hugging a card's border (where the summon light leaves
// the card): embers that rise and wander, a few fast streaks, and a ring running
// out across the mat under the card. The burst auto-scales to the card size
// (k = 1 at the centre-pop-up size, smaller on a zone card) so the same effect
// reads correctly on the little mat cards too. Signature and call sites are
// unchanged; the particles now live in the shared pool above instead of in
// summon_particles_.
void ScreenDuel::SpawnSummonBurstAt(float cx, float cy, float cwid, float chh,
                                   float tr, float tg, float tb, bool warm) {
    float k = (mat_h_ > 1.0f) ? (chh / (mat_h_ * 0.46f)) : 1.0f;   // 1.0 at pop-up size
    if (k < 0.34f) k = 0.34f;
    if (k > 1.25f) k = 1.25f;
    // White-hot → the summon's tint → a deeper shade of it as the ember dies.
    ImU32 c0, c1, c2;
    if (warm) {
        c0 = IM_COL32(255, 252, 235, 255); c1 = IM_COL32(255, 205, 80, 255);
        c2 = IM_COL32(214, 96, 36, 255);
    } else {
        c0 = IM_COL32(255, 255, 255, 255);
        c1 = IM_COL32((int)tr, (int)tg, (int)tb, 255);
        c2 = IM_COL32((int)(tr * 0.55f), (int)(tg * 0.55f), (int)(tb * 0.62f), 255);
    }
    const float hw = cwid * 0.5f, hh = chh * 0.5f;
    const float sz = 0.55f + 0.55f * k;                  // smaller on small cards

    // 3D view: a summon on the mat happens on a tilted zone. Resolve that zone's
    // projected quad from the centre we were given and leave the light from ITS
    // edges; the flat box passed in is only trusted in Top Down. (The pop-up
    // burst is in mid-air, not on a zone, so it never looks.)
    ImVec2 zq[4];
    const bool onq = g_fx_burst_ring && DuelZoneQuadNear(cx, cy, zq, nullptr, nullptr);
    float es = 0.0f;

    const int N = (int)(20 + 12 * k);            // ~24 on a zone card, 32 at pop-up size
    for (int i = 0; i < N; ++i) {
        FxP* p = FxNew(); if (!p) break;
        float ex, ey, nx, ny;
        if (onq) FxEdgePointQ(zq, 0.5f, 0.5f, ex, ey, nx, ny, es);
        else     FxEdgePoint(cx, cy, hw, hh, ex, ey, nx, ny);
        p->x = ex + (SummonRand01()-0.5f) * S(2.5f) * k;   // hug the border tightly
        p->y = ey + (SummonRand01()-0.5f) * S(2.5f) * k;
        float dxc = onq ? es : ((hw > 0.0f) ? (ex - cx) / hw : 0.0f);   // -1..1
        p->vx = (dxc * S(38.0f) + (SummonRand01()-0.5f) * S(18.0f)) * k;   // outward (3D fan)
        p->vy = -(S(46.0f) + SummonRand01() * S(74.0f)) * k;              // upward burst
        p->drag = 1.1f; p->grav = S(30.0f) * k; p->turb = S(110.0f) * k;
        p->life = FxR(0.32f, 0.62f);
        p->r0 = FxR(S(0.8f), S(1.7f)) * sz; p->r1 = p->r0 * 0.35f;
        p->alpha = 0.88f;
        p->c0 = c0; p->c1 = c1; p->c2 = c2;
    }
    // A few long streaks thrown up and out ahead of the embers.
    const int NS = (k > 0.8f) ? 7 : 5;
    for (int i = 0; i < NS; ++i) {
        FxP* p = FxNew(); if (!p) break;
        float nx, ny;
        if (onq) FxEdgePointQ(zq, 0.5f, 0.5f, p->x, p->y, nx, ny, es);
        else     FxEdgePoint(cx, cy, hw, hh, p->x, p->y, nx, ny);
        const float sp = FxR(S(170.0f), S(280.0f)) * k;
        p->vx = nx * sp * 0.7f; p->vy = ny * sp * 0.35f - sp * 0.75f;
        p->drag = 3.0f; p->grav = S(40.0f) * k;
        p->life = FxR(0.20f, 0.34f);
        p->r0 = FxR(S(0.8f), S(1.2f)) * sz; p->r1 = p->r0 * 0.4f;
        p->alpha = 0.95f; p->flags = kFxStreak;
        p->c0 = c0; p->c1 = c1; p->c2 = c2;
    }
    // The ground ring. In 3D view it keeps the zone's quad and is drawn as a
    // circle on that quad (see FxTick), so it lies on the mat with the zone's own
    // tilt and lean; rx is then its radius in zone widths. In Top Down it is the
    // plain round ring it always was.
    // In 3D with no zone found there is nothing to lay it on, and a flat
    // screen-space circle over a tilted board is exactly the stray shape that
    // must not appear: no ring at all in that case.
    if (g_fx_burst_ring && g_fxrn < kFxRingCap && (onq || !settings::Is3DPerspective())) {
        FxRing rg;
        rg.x = cx; rg.y = cy;
        rg.rx = cwid * 0.62f; rg.ry = rg.rx;
        rg.onq = onq;
        for (int qi = 0; qi < 4; ++qi) rg.q[qi] = onq ? zq[qi] : ImVec2(0.0f, 0.0f);
        if (onq) { rg.rx = 0.62f; rg.ry = 0.62f; }
        rg.t = 0.0f; rg.dur = 0.42f;
        rg.col = warm ? IM_COL32(255, 222, 140, 255) : c1;
        g_fxr[g_fxrn++] = rg;
    }
}

// The original centre-screen pop-up burst: the activation card's rect, warm gold.
void ScreenDuel::SpawnSummonBurst() {
    float chh = mat_h_ * 0.46f, cwid = chh * (560.0f / 816.0f);
    float cx = mat_x_ + mat_w_ * 0.5f, cy = mat_y_ + mat_h_ * 0.42f;
    g_fx_burst_ring = false;
    SpawnSummonBurstAt(cx, cy, cwid, chh, 255.0f, 205.0f, 80.0f, true);
    g_fx_burst_ring = true;
}

// Advance + draw the embers: rise, slow under mild gravity, fade. Soft (layered
// bloom, low core alpha) and yellow-tinted to match the end of the burst.
// ── Pendulum Summon: the beam between the scales ─────────────────────────────
// While a Pendulum Summon is under way the two scales light up — the summoner's
// LEFT scale blue, their RIGHT scale red, the colours of the gems printed in
// those zones — and each throws a streak of aura at the other. The two meet in
// the middle of the row and the joined beam keeps rippling until the last
// monster is down, then it collapses quickly.
//
// Everything is laid out in the row's own plane: `s` runs 0..1 from the blue
// scale's centre to the red one's, `w` is a signed distance across the beam in
// half zone-heights, measured along the zones' own depth edges. So in 3D view
// the beam lies on the tilted mat between the two projected zones, and in Top
// Down it is the same shape seen flat.
struct PendBeam {
    bool  on = false;
    int   con = 0;        // the summoner
    float t = 0.0f;       // seconds since it lit
    float out_t = -1.0f;  // >= 0: seconds into the collapse
};
static PendBeam g_pend_beam;
static const float kPendIn = 0.36f, kPendOut = 0.30f;

// The two streams in light, all of it additive: where blue and red cross they
// make their own violet, and where they pile up they go white.
//   0 .. kPendIn   each scale kindles and throws a stream; it gathers speed
//   kPendIn        they collide: a flash, a ring across the mat, a spray
//   after          both keep pouring into the knot at the middle
//   out            the tails let go of the scales and are swallowed by the knot
static void DrawPendulumBeam(ImDrawList* dl, const ImVec2 qb[4], const ImVec2 qr[4], float t, float out) {
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    auto ctr = [](const ImVec2 q[4]) {
        return ImVec2((q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f, (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f); };
    auto upv = [](const ImVec2 q[4]) {   // half the zone's depth, pointing down-screen
        return ImVec2(((q[3].x + q[2].x) - (q[0].x + q[1].x)) * 0.25f, ((q[3].y + q[2].y) - (q[0].y + q[1].y)) * 0.25f); };
    const ImVec2 cb = ctr(qb), cr = ctr(qr), ub = upv(qb), ur = upv(qr);
    const float dist = std::sqrt((cr.x - cb.x) * (cr.x - cb.x) + (cr.y - cb.y) * (cr.y - cb.y));
    if (dist < 4.0f) return;
    const float zw = std::sqrt((qb[1].x - qb[0].x) * (qb[1].x - qb[0].x) + (qb[1].y - qb[0].y) * (qb[1].y - qb[0].y));
    const float ds = 0.7285f * zw / dist;              // one step of w, measured along the row
    auto Pt = [&](float s, float w) {
        return ImVec2(cb.x + (cr.x - cb.x) * s + (ub.x + (ur.x - ub.x) * s) * w,
                      cb.y + (cr.y - cb.y) * s + (ub.y + (ur.y - ub.y) * s) * w); };

    const float p     = std::min(1.0f, t / kPendIn);
    const float reach = p * p * (1.35f - 0.35f * p);                    // slow off the scale, fast at the end
    const float after = t - kPendIn;                                    // since they met
    const float surge = after > 0.0f ? std::exp(-after * 6.5f) : 0.0f;
    const float gone  = XSmooth(0.0f, 1.0f, out);
    const float power = (0.90f + 0.20f * XNoise(t * 5.0f, 2.0f, 3u)) * (1.0f + 0.85f * surge) * (1.0f - 0.35f * gone);
    const float kindle = XSmooth(0.0f, 0.16f, t) * (1.0f - XSmooth(0.0f, 0.55f, out));

    static const float col[2][3] = { { 38.0f, 104.0f, 255.0f }, { 255.0f, 38.0f, 52.0f } };
    // d runs 1 at a scale to 0 at the knot. Lit between the tip and the tail.
    auto lit = [&](float d) {
        const float head = XSmooth(1.0f - reach - 0.02f, 1.0f - reach + 0.10f, d);
        const float tail = 1.0f - XSmooth(1.0f - gone - 0.12f, 1.0f - gone + 0.04f, d);
        const float root = 1.0f - XSmooth(0.80f, 0.98f, d);             // rises out of the gem, no cut edge
        return head * (gone > 0.0f ? tail : 1.0f) * root;
    };
    // The whole stream wanders, most at mid-run, pinned at the gem and the knot.
    auto axis = [&](int side, float d) {
        const float env = 4.0f * d * (1.0f - d);
        return env * (0.30f * (XNoise(d * 3.0f + t * 2.6f, (float)side * 7.0f, 11u) - 0.5f) + 0.10f * (XNoise(d * 9.0f + t * 5.0f, (float)side * 3.0f, 12u) - 0.5f));
    };

    zonefx::Additive(dl, true);
    // ── The scales ──────────────────────────────────────────────────────────
    for (int s = 0; s < 2; ++s) {
        const ImVec2* q = s ? qr : qb;
        const float g = kindle * (0.80f + 0.25f * XNoise(t * 6.0f, (float)s * 4.0f, 17u)) * (1.0f + 0.5f * surge);
        const ImU32 c = XCol(col[s][0], col[s][1], col[s][2], 1.0f);
        const float r[5] = { -zw * 0.05f, 0.0f, zw * 0.025f, zw * 0.12f, zw * 0.34f };
        const float a[5] = { 0.0f, 0.85f * g, 0.42f * g, 0.15f * g, 0.0f };
        Skirt(dl, q, 4, r, a, 5, c, [&](int i, int n) {
            const float w = 6.2831853f * (float)i / n;
            return 0.55f + 0.75f * XNoise(5.0f + 2.2f * std::cos(w), 5.0f + 2.2f * std::sin(w) + t * 2.4f, 19u + (uint32_t)s);
        });
        // Light standing in the gem.
        const ImVec2 o = s ? cr : cb;
        const ImVec2 e = Pt((float)s, 1.0f);
        FxSoft(dl, o.x, o.y, std::fabs(e.y - o.y) * 1.05f, XCol(col[s][0], col[s][1], col[s][2], 0.42f * g));
    }

    // ── The streams ─────────────────────────────────────────────────────────
    const int N = 30, R = 7;                            // along each half, and across
    for (int s = 0; s < 2; ++s) {
        dl->PrimReserve(N * (R - 1) * 6 + N * 12, (N + 1) * (R + 3));
        const unsigned int b = dl->_VtxCurrentIdx;
        float ax[N + 1], li[N + 1];
        for (int i = 0; i <= N; ++i) {
            const float d = (float)i / N, sp = s ? 0.5f + 0.5f * d : 0.5f - 0.5f * d;
            ax[i] = axis(s, d); li[i] = lit(d) * power;
            // The body: thin, widening to the scale, with the light in it running
            // to the middle in uneven gouts.
            const float hw = (0.085f + 0.20f * d * d) * (0.80f + 0.50f * XNoise(d * 6.0f + t * 7.0f, (float)s * 5.0f, 23u)) * (1.0f + 0.6f * surge * (1.0f - d));
            for (int j = 0; j < R; ++j) {
                const float x = (float)j / (R - 1) * 2.0f - 1.0f, e = (1.0f - x * x);
                const float n = XNoise(d * 11.0f + t * 9.5f, x * 1.7f + (float)s * 9.0f, 29u);
                const float a = li[i] * e * e * (0.22f + 1.10f * n * n);
                const float w = std::min(1.0f, e * e * e * (0.25f + 0.85f * n) + 0.55f * (1.0f - d) * (1.0f - d) * e);   // how white
                dl->PrimWriteVtx(Pt(sp, ax[i] + x * hw), white,
                                 XCol(col[s][0] + (255.0f - col[s][0]) * w, col[s][1] + (232.0f - col[s][1]) * w, col[s][2] + (255.0f - col[s][2]) * w, a));
            }
        }
        for (int i = 0; i < N; ++i)
            for (int j = 0; j + 1 < R; ++j) {
                const unsigned int k = b + (unsigned)(i * R + j), m = k + R;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
        // Its light on the table, wide and low.
        const unsigned int g = b + (unsigned)((N + 1) * R);
        for (int i = 0; i <= N; ++i) {
            const float d = (float)i / N, sp = s ? 0.5f + 0.5f * d : 0.5f - 0.5f * d, hw = 0.62f + 0.30f * d;
            dl->PrimWriteVtx(Pt(sp, ax[i] - hw), white, XCol(col[s][0], col[s][1], col[s][2], 0.0f));
            dl->PrimWriteVtx(Pt(sp, ax[i]),      white, XCol(col[s][0], col[s][1], col[s][2], 0.20f * li[i]));
            dl->PrimWriteVtx(Pt(sp, ax[i] + hw), white, XCol(col[s][0], col[s][1], col[s][2], 0.0f));
        }
        for (int i = 0; i < N; ++i)
            for (int j = 0; j < 2; ++j) {
                const unsigned int k = g + (unsigned)(i * 3 + j), m = k + 3;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
        // Three strands wound round it, drawing tight as they near the knot. The
        // half of each turn that passes behind the stream is dimmer.
        for (int k = 0; k < 3; ++k) {
            dl->PrimReserve(N * 12, (N + 1) * 3);
            const unsigned int h = dl->_VtxCurrentIdx;
            for (int i = 0; i <= N; ++i) {
                const float d = (float)i / N, sp = s ? 0.5f + 0.5f * d : 0.5f - 0.5f * d;
                const float ph = d * (8.5f + 1.5f * (float)k) + t * (9.0f + (float)k) * (s ? 1.0f : -1.0f) + (float)k * 2.0944f;
                const float am = (0.05f + 0.46f * d * (1.0f - 0.45f * d)) * (0.75f + 0.5f * XNoise(d * 4.0f + t * 3.0f, (float)k * 3.0f, 31u));
                const float w = ax[i] + am * std::sin(ph), fr = 0.30f + 0.70f * (0.5f + 0.5f * std::cos(ph));
                const float th = (0.020f + 0.030f * fr) * (0.7f + 0.6f * d), al = std::min(1.0f, li[i]) * fr * 0.85f;
                const ImU32 c0 = XCol(col[s][0] + (255.0f - col[s][0]) * 0.45f, col[s][1] + (240.0f - col[s][1]) * 0.45f, col[s][2] + (255.0f - col[s][2]) * 0.45f, al);
                dl->PrimWriteVtx(Pt(sp, w - th), white, c0 & ~IM_COL32_A_MASK);
                dl->PrimWriteVtx(Pt(sp, w),      white, c0);
                dl->PrimWriteVtx(Pt(sp, w + th), white, c0 & ~IM_COL32_A_MASK);
            }
            for (int i = 0; i < N; ++i)
                for (int j = 0; j < 2; ++j) {
                    const unsigned int c = h + (unsigned)(i * 3 + j), m = c + 3;
                    dl->PrimWriteIdx((ImDrawIdx)c); dl->PrimWriteIdx((ImDrawIdx)(c + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                    dl->PrimWriteIdx((ImDrawIdx)c); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
                }
        }
        // The tip on its way in.
        if (p < 1.0f && t > 0.05f) {
            const float d = std::max(0.0f, 1.0f - reach), sp = s ? 0.5f + 0.5f * d : 0.5f - 0.5f * d;
            const ImVec2 o = Pt(sp, axis(s, d));
            const float k = XSmooth(0.05f, 0.16f, t);
            FxSoft(dl, o.x, o.y, zw * 0.42f, XCol(col[s][0], col[s][1], col[s][2], 0.55f * k));
            FxSoft(dl, o.x, o.y, zw * 0.15f, XCol(255, 238, 250, 0.90f * k));
        }
    }

    // ── The knot, and the blow that made it ─────────────────────────────────
    if (after > 0.0f) {
        const float live = (1.0f - XSmooth(0.55f, 1.0f, out)) * (1.0f + 0.9f * 4.0f * gone * (1.0f - gone));
        const int M = 32;
        auto knot = [&](float r0, float a, const float c0[3], const float c1[3], float rough) {
            dl->PrimReserve(M * 9, M * 2 + 1);
            const unsigned int b = dl->_VtxCurrentIdx;
            dl->PrimWriteVtx(Pt(0.5f, 0.0f), white, XCol(c0[0], c0[1], c0[2], a));
            for (int i = 0; i < M; ++i) {
                const float w = 6.2831853f * (float)i / M, cw = std::cos(w), sw = std::sin(w);
                const float r = r0 * (1.0f - rough + 2.0f * rough * XNoise(6.0f + 2.6f * cw + t * 3.1f, 6.0f + 2.6f * sw - t * 2.3f, 37u));
                // The side facing each scale takes that scale's colour.
                const float k = 0.5f + 0.5f * cw;
                const float mr = c1[0] + (col[0][0] + (col[1][0] - col[0][0]) * k - c1[0]) * 0.55f, mg = c1[1] + (col[0][1] + (col[1][1] - col[0][1]) * k - c1[1]) * 0.55f,
                            mb = c1[2] + (col[0][2] + (col[1][2] - col[0][2]) * k - c1[2]) * 0.55f;
                dl->PrimWriteVtx(Pt(0.5f + cw * r * 0.42f * ds, sw * r * 0.42f), white, XCol(mr, mg, mb, a * 0.42f));
                dl->PrimWriteVtx(Pt(0.5f + cw * r * ds, sw * r), white, XCol(mr, mg, mb, 0.0f));
            }
            for (int i = 0; i < M; ++i) {
                const unsigned int u = b + 1 + (unsigned)i * 2, v = b + 1 + (unsigned)((i + 1) % M) * 2;
                const unsigned int x[9] = { b, u, v, u, u + 1, v + 1, u, v + 1, v };
                for (unsigned int y : x) dl->PrimWriteIdx((ImDrawIdx)y);
            }
        };
        static const float hot[3] = { 255.0f, 236.0f, 250.0f }, vio[3] = { 188.0f, 92.0f, 255.0f };
        const float beat = 0.86f + 0.28f * XNoise(t * 7.0f, 1.0f, 41u);
        knot((0.78f + 0.95f * surge) * beat, std::min(1.0f, 0.40f + 0.50f * surge) * live, vio, vio, 0.34f);
        knot((0.30f + 0.55f * surge) * beat, std::min(1.0f, 0.90f * live), hot, vio, 0.20f);
        // One ring, lying on the table, spent in a third of a second.
        const float ru = after / 0.42f;
        if (ru < 1.0f) {
            const float eo = 1.0f - (1.0f - ru) * (1.0f - ru), r0 = 0.25f + 2.0f * eo, th = 0.15f * (1.0f - 0.6f * ru), a = 0.62f * (1.0f - ru) * (1.0f - ru);
            const int K = 48;
            dl->PrimReserve(K * 12, K * 3);
            const unsigned int b = dl->_VtxCurrentIdx;
            for (int i = 0; i < K; ++i) {
                const float w = 6.2831853f * (float)i / K, cw = std::cos(w), sw = std::sin(w), k = 0.5f + 0.5f * cw;
                const ImU32 c = XCol(col[0][0] + (col[1][0] - col[0][0]) * k + 60.0f, col[0][1] + (col[1][1] - col[0][1]) * k + 60.0f, col[0][2] + (col[1][2] - col[0][2]) * k + 60.0f, a);
                for (int j = -1; j <= 1; ++j) {
                    const float r = r0 + th * (float)j * (j < 0 ? 1.0f : 0.35f);       // a sharp outer edge, a soft wake
                    dl->PrimWriteVtx(Pt(0.5f + cw * r * ds, sw * r), white, j ? (c & ~IM_COL32_A_MASK) : c);
                }
            }
            for (int i = 0; i < K; ++i)
                for (int j = 0; j < 2; ++j) {
                    const unsigned int c = b + (unsigned)(i * 3 + j), m = b + (unsigned)(((i + 1) % K) * 3 + j);
                    dl->PrimWriteIdx((ImDrawIdx)c); dl->PrimWriteIdx((ImDrawIdx)(c + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                    dl->PrimWriteIdx((ImDrawIdx)c); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
                }
        }
    }
    zonefx::Additive(dl, false);
}

// Sparks for it: a spray as the streams collide, then a thin supply carried in
// from both scales while they run. t0..t1 is the span of its clock this frame.
static void PendulumSparks(const ImVec2 qb[4], const ImVec2 qr[4], float t0, float t1, bool running) {
    const ImVec2 a = FxQuadUV(qb, 0.5f, 0.5f), b = FxQuadUV(qr, 0.5f, 0.5f), c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const float zh = std::fabs(qb[3].y - qb[0].y);
    auto tint = [](FxP* p, bool red) {
        p->c0 = IM_COL32(255, 240, 250, 255);
        p->c1 = red ? IM_COL32(255, 86, 92, 255) : IM_COL32(96, 160, 255, 255);
        p->c2 = red ? IM_COL32(150, 18, 34, 255) : IM_COL32(24, 60, 168, 255);
    };
    if (t0 < kPendIn && t1 >= kPendIn)
        for (int i = 0; i < 44; ++i) {
            FxP* p = FxNew(); if (!p) return;
            const bool red = (i & 1) != 0;
            // Thrown mostly across the row: along it is where the streams are.
            const float up = SummonRand01() < 0.62f ? -1.0f : 1.0f, sp = FxR(S(120.0f), S(430.0f));
            const float an = up * FxR(0.75f, 1.57f);
            p->x = c.x; p->y = c.y;
            p->vx = std::cos(an) * sp * (red ? 1.0f : -1.0f); p->vy = std::sin(an) * sp * 0.85f;
            p->drag = 3.4f; p->grav = S(120.0f); p->life = FxR(0.28f, 0.70f); p->flags = kFxStreak;
            p->r0 = FxR(S(0.8f), S(1.7f)); p->r1 = p->r0 * 0.3f; p->alpha = 0.95f;
            tint(p, red);
        }
    static float owed = 0.0f;
    if (!running || t1 < 0.10f) { owed = 0.0f; return; }
    owed += (t1 - t0) * 58.0f;
    while (owed >= 1.0f) {
        owed -= 1.0f;
        FxP* p = FxNew(); if (!p) { owed = 0.0f; return; }
        const bool red = SummonRand01() < 0.5f;
        const ImVec2& o = red ? b : a;
        const float f = FxR(0.0f, 0.55f);
        p->x = p->vx = o.x + (c.x - o.x) * f; p->y = p->vy = o.y + (c.y - o.y) * f + FxR(-0.5f, 0.5f) * zh * 0.8f;
        p->ax = c.x; p->ay = c.y + FxR(-0.06f, 0.06f) * zh;
        p->rvy = FxR(-0.30f, 0.30f) * zh;
        p->flags = kFxHome; p->life = FxR(0.34f, 0.62f);
        p->r0 = FxR(S(0.7f), S(1.3f)); p->r1 = p->r0 * 0.5f; p->alpha = 0.85f;
        tint(p, red);
    }
}

namespace dfx {
void ClearAll() {
    g_fxn = 0;
    g_fxrn = 0;
    g_exits.clear();
    g_tears.clear();
    g_trails.clear();
    g_waves.clear();
    g_spent.clear();
    g_orbs.clear();
    g_picks.clear();
    g_jolt_t = -1.0f;
    g_pend_beam = PendBeam{};
    ChainStackClear();
    TossClear();
    CountersClear();
}
void DevPendulum(int con) { g_pend_beam = PendBeam{ true, con & 1, 0.0f, -1.0f }; }
} // namespace dfx

void ScreenDuel::UpdateSummonParticles(ImDrawList* dl, float dt) {
    for (auto it = summon_particles_.begin(); it != summon_particles_.end(); ) {
        SummonParticle& p = *it;
        p.life -= dt;
        if (p.life <= 0.0f) { it = summon_particles_.erase(it); continue; }
        p.vy += S(55.0f) * dt;            // mild gravity → slight upward burst
        p.vx *= (1.0f - 0.9f * dt);       // outward drift eases off
        p.x  += p.vx * dt;
        p.y  += p.vy * dt;
        float life01 = p.life / p.maxlife;
        float af = life01;                                   // fade out
        float sweep = 0.6f + 0.4f * (1.0f - life01);         // white-hot → settled tint
        // Warm embers reuse SummonFlashColor (exact pop-up match); coloured embers
        // sweep white → their type tint. Soft: wide faint bloom → mid → core.
        auto col = [&](int al) {
            return p.warm ? SummonFlashColor(sweep, al)
                          : SweepColor(p.tr, p.tg, p.tb, sweep, al);
        };
        dl->AddCircleFilled(ImVec2(p.x, p.y), p.r * 3.4f, col((int)(af*22)),  14);
        dl->AddCircleFilled(ImVec2(p.x, p.y), p.r * 1.7f, col((int)(af*60)),  12);
        dl->AddCircleFilled(ImVec2(p.x, p.y), p.r,        col((int)(af*150)), 10);
        ++it;
    }

    // ── Pendulum Summon beam ─────────────────────────────────────────────────
    // Lit ONCE per Pendulum Summon, as it gets under way (engine::PendulumAuraId:
    // for your own, right after you confirm the monsters, before you place
    // them); held while the summon is still under way — placements to make,
    // flights in the air, a bloom pending or playing — then dropped fast. Seat
    // `con`'s scales sit at S/T 0 (their left, blue) and S/T 4 (their right,
    // red) — the opponent's are already mirrored on screen by the layout, so
    // reading the real zones puts each colour on the right side by itself.
    {
        static uint32_t seen = engine::PendulumAuraId();
        const uint32_t now = engine::PendulumAuraId();
        if (now != seen) {
            seen = now;
            g_pend_beam.on = settings::CardAnimOn(settings::CardAnim::Pendulum); g_pend_beam.t = 0.0f; g_pend_beam.out_t = -1.0f;
            g_pend_beam.con = engine::PendulumAuraController() & 1;
        }
        PendBeam& pb = g_pend_beam;
        if (pb.on && !settings::CardAnimOn(settings::CardAnim::Pendulum)) pb.on = false;   // switched off while it ran
        if (pb.on) {
            const float fdt = dt < 0.0f ? 0.0f : (dt > 0.05f ? 0.05f : dt);
            pb.t += fdt;
            if (pb.out_t < 0.0f) {
                const bool busy = !move_anims_.empty() || !draw_anims_.empty() ||
                                  summon_bloom_pending_ || summon_bloom_t_ >= 0.0f ||
                                  engine::PendulumSummonUnderway();
                if (pb.t > 30.0f || (pb.t > 1.25f && !busy)) pb.out_t = 0.0f;
            } else {
                pb.out_t += fdt;
                if (pb.out_t >= kPendOut) pb.on = false;
            }
            const float bx = spell_cx_[pb.con][0], by = spell_cy_[pb.con][0];
            const float rx = spell_cx_[pb.con][4], ry = spell_cy_[pb.con][4];
            if (pb.on && (bx != 0.0f || by != 0.0f) && (rx != 0.0f || ry != 0.0f)) {
                ImVec2 qb[4], qr[4];
                bool okb = DuelZoneQuadNear(bx, by, qb, nullptr, nullptr);
                bool okr = DuelZoneQuadNear(rx, ry, qr, nullptr, nullptr);
                const bool flat = !settings::Is3DPerspective();
                if (flat) {
                    const float zh = mat_h_ * 0.15f * 0.5f, zw = zh * (560.0f / 816.0f);
                    qb[0] = ImVec2(bx - zw, by - zh); qb[1] = ImVec2(bx + zw, by - zh);
                    qb[2] = ImVec2(bx + zw, by + zh); qb[3] = ImVec2(bx - zw, by + zh);
                    qr[0] = ImVec2(rx - zw, ry - zh); qr[1] = ImVec2(rx + zw, ry - zh);
                    qr[2] = ImVec2(rx + zw, ry + zh); qr[3] = ImVec2(rx - zw, ry + zh);
                    okb = okr = true;
                }
                if (okb && okr) {       // in 3D with no zone found: draw nothing
                    DrawPendulumBeam(dl, qb, qr, pb.t, pb.out_t < 0.0f ? 0.0f : pb.out_t / kPendOut);
                    PendulumSparks(qb, qr, pb.t - fdt, pb.t, pb.out_t < 0.0f);
                    if (pb.t - fdt < kPendIn && pb.t >= kPendIn) dfx::Jolt(S(2.2f), 0.2f, 1.0f);
                }
            }
        }
    }

    // The shared pool (every duel effect's particles), drawn here for the same
    // reason the embers always were: last, so they sit on top of the board.
    FxTick(dl, dt);

    // ── DEV AID: effects preview ─────────────────────────────────────────────
    // While g_dev_fx_demo is set (defined in app.cpp, never on in a release
    // run) fire each effect in turn at a fixed spot, one every 0.7 s, so the
    // whole set can be checked without playing a duel. Spawns and draws only —
    // it reads where the zones are and touches no game state.
    if (g_dev_fx_demo) {
        static float demo_t = 0.0f, bloom_t = -1.0f, act_t = -1.0f, glint_t = -1.0f;
        static int   demo_step = -1, bloom_kind = 0, bloom_zone = 0;
        const int me = engine::LocalSeat() & 1;
        // Real geometry: the true centres of the local player's five monster
        // zones, and in 3D each zone's own projected quad and size. (Top Down
        // logs no quads, so the size there is an estimate off the mat.)
        float zh = mat_h_ * 0.15f, zw = zh * (560.0f / 816.0f);
        ImVec2 dq[4];
        bool   dq_ok = false;
        auto zone = [&](int i, float& zx, float& zy) {
            zx = mon_cx_[me][i]; zy = mon_cy_[me][i];
            if (zx == 0.0f && zy == 0.0f) {          // zones not laid out yet
                zx = mat_x_ + mat_w_ * (0.30f + 0.10f * (float)i);
                zy = mat_y_ + mat_h_ * 0.62f;
            }
            ImVec2 dqs;
            dq_ok = DuelZoneQuadNear(zx, zy, dq, nullptr, &dqs);
            if (dq_ok) { zw = dqs.x; zh = dqs.y; }
        };
        // Where the local LP bar really is; a spot above the mat until it is drawn.
        float lp_cx = mat_x_ + mat_w_ * 0.30f, lp_bot = mat_y_ + S(44.0f);
        DuelLpBarAnchor(true, &lp_cx, &lp_bot);
        float ddt = dt < 0.0f ? 0.0f : (dt > 0.05f ? 0.05f : dt);
        demo_t += ddt;
        if (demo_step < 0 || demo_t >= 0.7f) {
            demo_t = 0.0f;
            demo_step = (demo_step + 1) % 20;
            float zx, zy;
            if (demo_step < 6) {                     // one summon of each kind
                bloom_kind = demo_step; bloom_zone = demo_step % 5; bloom_t = 0.0f;
                zone(bloom_zone, zx, zy);
                SummonStyle dst = StyleForKind((uint8_t)bloom_kind);
                SpawnSummonBurstAt(zx, zy, zw, zh, dst.pr, dst.pg, dst.pb, dst.warm);
            } else switch (demo_step) {
                // The landing puffs come with the real landing rim, which finds
                // the same zone quad from the same point.
                case 6:  zone(0, zx, zy); DuelDevLandRim(zx, zy, zw, zh, 2);
                         dfx::LandPuff(zx, zy, zw, zh, false, 2); break;
                case 7:  zone(1, zx, zy); DuelDevLandRim(zx, zy, zw, zh, 1);
                         dfx::LandPuff(zx, zy, zw, zh, false, 1); break;
                case 8:  act_t = 0.0f; break;
                case 9:  zone(3, zx, zy); dfx::CrackShards(zx, zy, zw, zh); break;
                case 10: zone(4, zx, zy); dfx::HitSparks(zx, zy, zh * 0.70f, 0.0f, -1.0f); break;
                case 11: dfx::LpShed(lp_cx, lp_bot - S(14.0f), S(220.0f), false); break;
                case 12: dfx::LpShed(lp_cx, lp_bot, S(220.0f), true);  break;
                case 13: zone(1, zx, zy); dfx::ChainSparks(zx, zy, zw * 0.42f, false); break;
                case 14: zone(1, zx, zy); dfx::ChainSparks(zx, zy, zw * 0.42f, true);  break;
                case 15: glint_t = 0.0f; break;      // the flip glint
                case 16: g_pend_beam = PendBeam{ true, me,     0.0f, -1.0f }; break;
                case 18: g_pend_beam = PendBeam{ true, 1 - me, 0.0f, -1.0f }; break;
                default: break;                      // 17, 19: let the beam play out
            }
        }
        // The three drawn (not spawned) effects go through PvRect / PvMap, which
        // in a duel the zone cell has aimed at the card. Here the preview aims
        // the projection at the zone's quad itself for the length of each call,
        // and hands over the quad's bounding box, exactly as a cell would.
        float zx, zy;
        if (bloom_t >= 0.0f) {
            zone(bloom_zone, zx, zy);
            FxPvAim aim(dq_ok ? dq : nullptr);
            const ImVec2 bmn = aim.ok ? aim.bb_mn : ImVec2(zx - zw*0.5f, zy - zh*0.5f);
            const ImVec2 bmx = aim.ok ? aim.bb_mx : ImVec2(zx + zw*0.5f, zy + zh*0.5f);
            DrawSummonBloom(dl, bmn, bmx, bloom_t, (uint8_t)bloom_kind);
            bloom_t += ddt; if (bloom_t > 0.64f) bloom_t = -1.0f;
        }
        if (act_t >= 0.0f) {
            zone(2, zx, zy);
            FxPvAim aim(dq_ok ? dq : nullptr);
            const ImVec2 bmn = aim.ok ? aim.bb_mn : ImVec2(zx - zw*0.5f, zy - zh*0.5f);
            const ImVec2 bmx = aim.ok ? aim.bb_mx : ImVec2(zx + zw*0.5f, zy + zh*0.5f);
            DrawCardActivationGlow(dl, bmn, bmx, act_t);
            act_t += ddt; if (act_t > 0.5f) act_t = -1.0f;
        }
        if (glint_t >= 0.0f) {
            zone(0, zx, zy);
            FxPvAim aim(dq_ok ? dq : nullptr);
            const ImVec2 bmn = aim.ok ? aim.bb_mn : ImVec2(zx - zw*0.5f, zy - zh*0.5f);
            const ImVec2 bmx = aim.ok ? aim.bb_mx : ImVec2(zx + zw*0.5f, zy + zh*0.5f);
            dfx::FlipGlint(dl, bmn, bmx, 0.5f + 0.5f * (glint_t / 0.30f), false);
            glint_t += ddt; if (glint_t > 0.30f) glint_t = -1.0f;
        }
    }
}

// ── Activation highlight ──────────────────────────────────────────────────────
// Cyan glowing outline on a field card whose effect just activated — Kaidan's take
// on EdoPro's is_highlighting (DUELFIELD_HIGHLIGHTING = cyan). Quick ramp in, a
// gentle pulse during the ~0.5s hold, then ramp out.
void ScreenDuel::DrawCardActivationGlow(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t) {
    const float DUR = 0.5f;
    if (t < 0.0f || t > DUR) return;
    // A clock that has gone backwards is a new activation: gather a few motes
    // from around the card onto its border, then let them go. (The highlight has
    // one clock, so one remembered value is enough to see it restart.)
    static float s_last_t = 1e9f;
    if (t < s_last_t) {
        const float cx = (mn.x + mx.x) * 0.5f, cy = (mn.y + mx.y) * 0.5f;
        const float hw = (mx.x - mn.x) * 0.5f, hh = (mx.y - mn.y) * 0.5f;
        for (int i = 0; i < 10; ++i) {
            FxP* p = FxNew(); if (!p) break;
            float ex, ey, nx, ny;
            FxEdgePoint(cx, cy, hw, hh, ex, ey, nx, ny);
            const float out = FxR(S(14.0f), S(30.0f));
            ImVec2 from(ex + nx * out, ey + ny * out), to(ex, ey);
            if (g_pv_on) {
                // Onto the tilted card (the cell has the projection aimed at it),
                // and "outward" re-read there too, so the motes are let go along
                // the card's projected sides rather than the flat box's.
                from = PvMap(from); to = PvMap(to);
                const float odx = from.x - to.x, ody = from.y - to.y;
                const float od = std::sqrt(odx * odx + ody * ody);
                if (od > 0.001f) { nx = odx / od; ny = ody / od; }
            }
            p->x = from.x; p->y = from.y;
            p->ax = to.x;  p->ay = to.y;
            p->pull_t = FxR(0.16f, 0.24f);
            const float rs = FxR(S(120.0f), S(220.0f));
            p->rvx = nx * rs; p->rvy = ny * rs - S(40.0f);
            p->drag = 6.0f; p->turb = S(60.0f);
            p->life = DUR;
            p->r0 = FxR(S(0.9f), S(1.5f)); p->r1 = p->r0 * 0.4f;
            p->alpha = 0.90f; p->flags = kFxPull;
            p->c0 = IM_COL32(226, 251, 255, 255); p->c1 = IM_COL32(90, 230, 255, 255);
            p->c2 = IM_COL32(40, 140, 204, 255);
        }
    }
    s_last_t = t;
    float env = (t < 0.08f)        ? (t / 0.08f)
              : (t > DUR - 0.12f)  ? ((DUR - t) / 0.12f)
                                   : 1.0f;
    env = env < 0.0f ? 0.0f : (env > 1.0f ? 1.0f : env);
    float k = env * (0.78f + 0.22f * std::sin(t * 26.0f));   // gentle pulse
    auto cyan = [](int a){ return IM_COL32(90, 230, 255, a); };
    // Outer soft glow, fading outward. Routed through PvRect (not a raw AddRect) so
    // in 3D Duel View every ring hugs the card's tilted/depth-warped quad instead of
    // a flat axis-aligned box — matches every other field rim (hover/select/chain).
    // Five thin rings on a squared falloff (was three on a linear one): the same
    // light spread further, so the glow thins out instead of ending at an edge.
    for (int g = 5; g >= 1; --g) {
        float ex = S((float)g * 1.9f);
        float fo = 1.0f - (g - 1) / 5.0f;
        int   al = (int)(k * 44 * fo * fo);
        if (al <= 0) continue;
        PvRect(dl, ImVec2(mn.x-ex, mn.y-ex), ImVec2(mx.x+ex, mx.y+ex),
               cyan(al), S(4.0f), 0, S(2.0f));
    }
    // Bright inner outline + a near-white core for the energy pop.
    PvRect(dl, mn, mx, cyan((int)(k * 235)),                      S(3.0f), 0, S(2.6f));
    PvRect(dl, mn, mx, IM_COL32(220, 250, 255, (int)(k * 130)),   S(3.0f), 0, S(1.2f));
}

// ── Summon bloom ──────────────────────────────────────────────────────────────
// A bloom hugging the BORDER of a freshly-summoned card, colour-keyed to the
// summon method (Synchro white, Xyz black + white sparks, Ritual blue, Fusion
// purple, Link deep blue, everything else warm gold). The matching ember burst is
// spawned once when this starts; this draws the swelling border glow + rim flash.
// ~0.64s: quick swell, brief hold, soft fade.
void ScreenDuel::DrawSummonBloom(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx,
                                 float t, uint8_t kind) {
    const float FIN = 0.12f, HOLD = 0.22f, OUT = 0.30f, DUR = FIN + HOLD + OUT;
    if (t < 0.0f || t > DUR) return;
    float a = (t < FIN)        ? (t / FIN)
            : (t < FIN + HOLD) ? 1.0f
                               : 1.0f - (t - FIN - HOLD) / OUT;
    a = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    float p = (t < 0.24f) ? (t / 0.24f) : 1.0f;          // colour sweep white → tint
    SummonStyle st = StyleForKind(kind);

    if (st.dark) {
        // Xyz: a dark aura ring hugging the border (source-over, so it darkens the
        // mat around the card) + a crisp white rim. The white ember burst supplies
        // the sparkle — together they read as the black Xyz template. Routed through
        // PvRect (not a raw AddRect) so the ring and rim hug the card's tilted/
        // depth-warped quad in 3D Duel View instead of a flat axis-aligned box.
        for (int g = 6; g >= 1; --g) {
            float ex = S((float)g * 2.6f);
            int   al = (int)(a * 74 * (1.0f - (g - 1) / 6.0f));
            if (al <= 0) continue;
            PvRect(dl, ImVec2(mn.x-ex, mn.y-ex), ImVec2(mx.x+ex, mx.y+ex),
                   IM_COL32(6, 6, 10, al), S(4.0f) + ex*0.4f, 0, S(3.0f));
        }
        PvRect(dl, mn, mx, IM_COL32(255, 255, 255, (int)(a * 235)), S(3.0f), 0, S(3.2f));
        PvRect(dl, ImVec2(mn.x+S(1.5f), mn.y+S(1.5f)), ImVec2(mx.x-S(1.5f), mx.y-S(1.5f)),
               IM_COL32(220, 226, 240, (int)(a * 120)), S(3.0f), 0, S(1.3f));
        return;
    }

    // Warm (gold) or coloured (synchro/ritual/fusion/link): additive-looking bright
    // strokes show cleanly on the dark mat.
    auto col = [&](float pp, int al) {
        return st.warm ? SummonFlashColor(pp, al)
                       : SweepColor(st.gr, st.gg, st.gb, pp, al);
    };
    // Outer soft glow hugging the border, fading outward (outline strokes only, so
    // it never tints the card face). Routed through PvRect for 3D Duel View.
    for (int g = 5; g >= 1; --g) {
        float ex = S((float)g * 2.4f);
        int   al = (int)(a * 62 * (1.0f - (g - 1) / 5.0f));
        if (al <= 0) continue;
        PvRect(dl, ImVec2(mn.x-ex, mn.y-ex), ImVec2(mx.x+ex, mx.y+ex),
               col(p, al), S(4.0f) + ex*0.4f, 0, S(2.2f));
    }
    // Bright border rim (white-hot → tint) + a soft white inner line for depth.
    PvRect(dl, mn, mx, col(p, (int)(a * 240)), S(3.0f), 0, S(3.2f));
    PvRect(dl, ImVec2(mn.x+S(1.5f), mn.y+S(1.5f)), ImVec2(mx.x-S(1.5f), mx.y-S(1.5f)),
                IM_COL32(255, 250, 235, (int)(a * 120)), S(3.0f), 0, S(1.3f));
}

} // namespace kaidan
