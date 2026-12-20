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
#include "ui/theme.hpp"
#include "ui/textures.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "audio/sfx.hpp"

#include <cmath>
#include <cstdint>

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
    kFxPull   = 4    // sprung toward (ax,ay) until pull_t, then released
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
static const int kFxCap = 600;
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
            const float ang = p.phase + p.age * (6.0f + p.turb);
            const float cs = std::cos(ang) * rad, sn = std::sin(ang) * rad;
            dl->AddTriangleFilled(ImVec2(p.x + cs, p.y + sn),
                                  ImVec2(p.x - sn * 0.7f, p.y + cs * 0.7f),
                                  ImVec2(p.x - cs * 0.6f + sn * 0.5f, p.y - sn * 0.6f - cs * 0.5f),
                                  FxAlpha(col, a));
            continue;
        }
        const float sp2 = p.vx * p.vx + p.vy * p.vy;
        if ((p.flags & kFxStreak) || sp2 > fast * fast) {
            const float sp = std::sqrt(sp2);
            if (sp > 1.0f) {
                float len = sp * ((p.flags & kFxStreak) ? 0.070f : 0.045f);
                if (len < rad * 2.5f) len = rad * 2.5f;
                if (len > max_len)    len = max_len;
                const float dx = p.vx / sp, dy = p.vy / sp;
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
namespace dfx {

void LandPuff(float cx, float cy, float w, float h, bool side, int kind) {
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
    const int dust = heavy ? 14 : 7;
    for (int i = 0; i < dust; ++i) {
        FxP* p = FxNew(); if (!p) return;
        float nx, ny;
        if (onq) FxEdgePointQ(zq, hu, hv, p->x, p->y, nx, ny, es);
        else     FxEdgePoint(cx, cy, hw, hh, p->x, p->y, nx, ny);
        const float sp = heavy ? FxR(S(60.0f), S(150.0f)) : FxR(S(35.0f), S(80.0f));
        p->vx = nx * sp; p->vy = ny * sp * 0.75f;
        p->drag = 6.0f; p->grav = -S(14.0f);
        p->life = heavy ? FxR(0.24f, 0.42f) : FxR(0.18f, 0.32f);
        p->r0 = FxR(S(1.3f), S(2.2f)); p->r1 = p->r0 * 2.4f;
        p->alpha = heavy ? 0.34f : 0.24f;
        p->c0 = IM_COL32(255, 242, 216, 255); p->c1 = IM_COL32(228, 198, 152, 255);
        p->c2 = IM_COL32(150, 118, 90, 255);
    }
    if (!heavy) return;
    // Sparks: a monster hits the table hard enough to throw a few.
    for (int i = 0; i < 6; ++i) {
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
static const float kPendIn = 0.34f, kPendOut = 0.24f;

static inline ImU32 PendCol(float r, float g, float b, float a) {
    if (a < 0.0f) a = 0.0f; if (a > 255.0f) a = 255.0f;
    return IM_COL32((int)r, (int)g, (int)b, (int)a);
}

static void DrawPendulumBeam(ImDrawList* dl, const ImVec2 qb[4], const ImVec2 qr[4],
                             float t, float reach, float alpha) {
    if (alpha <= 0.003f) return;
    const float tm = t;
    const ImVec2 uvw = dl->_Data->TexUvWhitePixel;
    auto ctr = [](const ImVec2 q[4]) {
        return ImVec2((q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f,
                      (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f); };
    auto upv = [](const ImVec2 q[4]) {   // half the zone's depth, pointing down-screen
        return ImVec2(((q[3].x + q[2].x) - (q[0].x + q[1].x)) * 0.25f,
                      ((q[3].y + q[2].y) - (q[0].y + q[1].y)) * 0.25f); };
    const ImVec2 cb = ctr(qb), cr = ctr(qr), ub = upv(qb), ur = upv(qr);
    const float dist = std::sqrt((cr.x - cb.x) * (cr.x - cb.x) + (cr.y - cb.y) * (cr.y - cb.y));
    if (dist < 4.0f) return;
    const float zw = std::sqrt((qb[1].x - qb[0].x) * (qb[1].x - qb[0].x) +
                               (qb[1].y - qb[0].y) * (qb[1].y - qb[0].y));
    // The beam rises out of the middle of each scale — out of its gem — and
    // fades up from nothing over the card's inner half, so it has no edge
    // where it starts. (It used to begin at full strength at the card's inner
    // edge, which drew a hard vertical cut there.)
    float s0 = (zw * 0.06f) / dist; if (s0 > 0.1f) s0 = 0.1f;
    auto Pt = [&](float sp, float w) {
        const ImVec2 c(cb.x + (cr.x - cb.x) * sp, cb.y + (cr.y - cb.y) * sp);
        const ImVec2 u(ub.x + (ur.x - ub.x) * sp, ub.y + (ur.y - ub.y) * sp);
        return ImVec2(c.x + u.x * w, c.y + u.y * w);
    };
    // Flared at the scales, drawn tight where the two streams meet.
    auto prof = [&](float sp) {
        const float d = std::fabs(sp - 0.5f) / (0.5f - s0);          // 0 centre .. 1 at a scale
        const float dd = d > 1.0f ? 1.0f : d;
        const float base = 0.17f + 0.46f * dd * (0.35f + 0.65f * dd);
        const float nar = (1.0f - dd) / 0.22f;                         // pinch over the last stretch into the gem
        return base * (nar >= 1.0f ? 1.0f : 0.35f + 0.65f * nar * (2.0f - nar));
    };
    // Colour along the beam: blue from the left scale, red from the right,
    // running through violet-pink to near white where they join.
    auto tint = [&](float sp, float& r, float& g, float& b) {
        const float d = std::fabs(sp - 0.5f) * 2.0f;                  // 0 centre .. 1 scale
        float k = 1.0f - d; k = k * k * (3.0f - 2.0f * k);            // 1 at centre
        const float er = sp < 0.5f ?  70.0f : 255.0f;
        const float eg = sp < 0.5f ? 150.0f :  70.0f;
        const float eb = sp < 0.5f ? 255.0f :  96.0f;
        r = er + (255.0f - er) * k; g = eg + (205.0f - eg) * k; b = eb + (245.0f - eb) * k;
    };
    // How much of each half is lit: the streams run in from the scales.
    const float rr = reach < 0.0f ? 0.0f : (reach > 1.0f ? 1.0f : reach);
    auto lit = [&](float sp) {
        const float d = (std::fabs(sp - 0.5f)) / (0.5f - s0);         // 1 at scale .. 0 centre
        const float head = 1.0f - rr;                                 // the stream's tip
        const float x = (d - head) / 0.16f;
        const float body = x <= 0.0f ? 0.0f : (x >= 1.0f ? 1.0f : x);
        float e = (1.0f - d) / 0.30f;                                 // 0 at the gem .. 1 well clear of the card
        e = e <= 0.0f ? 0.0f : (e >= 1.0f ? 1.0f : e);
        return body * e * e * (3.0f - 2.0f * e);
    };
    // The whole beam sways a little, most in the middle.
    auto sway = [&](float sp, float ph) {
        const float env = std::sin(3.14159265f * (sp - s0) / (1.0f - 2.0f * s0));
        return env * (0.085f * std::sin(sp * 8.5f - tm * 4.2f + ph) +
                      0.045f * std::sin(sp * 17.0f + tm * 6.3f + ph * 1.7f));
    };

    // ── The glow on each scale ──────────────────────────────────────────────
    const float pulse = 0.82f + 0.18f * std::sin(tm * 7.0f);
    for (int side = 0; side < 2; ++side) {
        const ImVec2* q = side == 0 ? qb : qr;
        const ImVec2 c = side == 0 ? cb : cr;
        const float R = side == 0 ?  70.0f : 255.0f, G = side == 0 ? 150.0f : 70.0f,
                    B = side == 0 ? 255.0f :  96.0f;
        const float ga = alpha * (rr < 0.35f ? rr / 0.35f : 1.0f) * pulse;
        auto grown = [&](float k, ImVec2 o[4]) {
            for (int i = 0; i < 4; ++i)
                o[i] = ImVec2(c.x + (q[i].x - c.x) * k, c.y + (q[i].y - c.y) * k);
        };
        ImVec2 o[4];
        grown(1.02f, o);
        dl->AddQuadFilled(o[0], o[1], o[2], o[3], PendCol(R, G, B, 46.0f * ga));
        for (int i = 6; i >= 0; --i) {
            const float f = 1.0f - (float)i / 7.0f;
            grown(1.03f + 0.045f * (float)i, o);
            dl->AddQuad(o[0], o[1], o[2], o[3], PendCol(R, G, B, 150.0f * ga * f * f),
                        S(2.2f) + S(1.2f) * (float)i * 0.5f);
        }
        grown(1.02f, o);
        dl->AddQuad(o[0], o[1], o[2], o[3],
                    PendCol(255.0f - (255.0f - R) * 0.35f, 255.0f - (255.0f - G) * 0.35f,
                            255.0f - (255.0f - B) * 0.35f, 235.0f * ga), S(1.8f));
    }

    // ── The ribbons: wide faint aura, body, white-hot core ──────────────────
    const int N = 56;
    struct Lay { float wk, a, white, ph; };
    static const Lay lays[4] = {
        { 2.10f,  60.0f, 0.00f, 0.0f },
        { 1.35f, 120.0f, 0.12f, 1.3f },
        { 0.74f, 165.0f, 0.28f, 2.1f },
        { 0.26f, 240.0f, 0.94f, 0.4f },
    };
    for (const Lay& L : lays) {
        dl->PrimReserve(12 * (N - 1), 3 * N);
        const unsigned int base = dl->_VtxCurrentIdx;
        for (int i = 0; i < N; ++i) {
            const float sp = s0 + (1.0f - 2.0f * s0) * (float)i / (float)(N - 1);
            float r, g, b; tint(sp, r, g, b);
            r += (255.0f - r) * L.white; g += (255.0f - g) * L.white; b += (255.0f - b) * L.white;
            const float flick = 0.86f + 0.14f * std::sin(sp * 23.0f - tm * 9.0f + L.ph);
            const float a = L.a * alpha * lit(sp) * flick;
            const float wc = sway(sp, L.ph);
            const float hw = prof(sp) * L.wk * (0.92f + 0.08f * std::sin(tm * 5.0f + sp * 6.0f + L.ph));
            const ImU32 cm = PendCol(r, g, b, a), ce = PendCol(r, g, b, 0.0f);
            dl->PrimWriteVtx(Pt(sp, wc - hw), uvw, ce);
            dl->PrimWriteVtx(Pt(sp, wc),      uvw, cm);
            dl->PrimWriteVtx(Pt(sp, wc + hw), uvw, ce);
        }
        for (int i = 0; i < N - 1; ++i) {
            const unsigned int v = base + (unsigned int)i * 3u;
            dl->PrimWriteIdx((ImDrawIdx)(v + 0)); dl->PrimWriteIdx((ImDrawIdx)(v + 3)); dl->PrimWriteIdx((ImDrawIdx)(v + 4));
            dl->PrimWriteIdx((ImDrawIdx)(v + 0)); dl->PrimWriteIdx((ImDrawIdx)(v + 4)); dl->PrimWriteIdx((ImDrawIdx)(v + 1));
            dl->PrimWriteIdx((ImDrawIdx)(v + 1)); dl->PrimWriteIdx((ImDrawIdx)(v + 4)); dl->PrimWriteIdx((ImDrawIdx)(v + 5));
            dl->PrimWriteIdx((ImDrawIdx)(v + 1)); dl->PrimWriteIdx((ImDrawIdx)(v + 5)); dl->PrimWriteIdx((ImDrawIdx)(v + 2));
        }
    }

    // ── Strands of colour winding through it ────────────────────────────────
    struct Str { float amp, freq, spd, ph, r, g, b; };
    static const Str strs[6] = {
        { 0.80f,  9.0f,  3.6f, 0.0f,  90, 170, 255 },
        { 0.62f, 13.0f, -4.4f, 1.9f, 255,  90, 120 },
        { 0.92f,  7.0f,  2.7f, 3.3f, 255, 150, 235 },
        { 0.50f, 16.0f,  5.2f, 4.6f, 255, 170,  90 },
        { 0.72f, 11.0f, -3.1f, 5.4f, 190, 140, 255 },
        { 0.40f, 19.0f,  6.0f, 0.9f, 255, 255, 255 },
    };
    for (const Str& st : strs) {
        ImVec2 prev;
        for (int i = 0; i < N; ++i) {
            const float sp = s0 + (1.0f - 2.0f * s0) * (float)i / (float)(N - 1);
            const float w = sway(sp, st.ph) +
                            prof(sp) * st.amp * std::sin(sp * st.freq + tm * st.spd + st.ph);
            const ImVec2 pt = Pt(sp, w);
            if (i > 0) {
                const float a = 150.0f * alpha * lit(sp);
                if (a > 1.0f) dl->AddLine(prev, pt, PendCol(st.r, st.g, st.b, a), S(1.3f));
            }
            prev = pt;
        }
    }

    // ── Motes carried from each scale toward the join ───────────────────────
    for (int k = 0; k < 34; ++k) {
        const float h1 = std::fmod(std::sin((float)k * 12.9898f) * 43758.547f, 1.0f);
        const float h2 = std::fmod(std::sin((float)k * 78.233f)  * 12543.123f, 1.0f);
        const float f1 = h1 < 0.0f ? h1 + 1.0f : h1, f2 = h2 < 0.0f ? h2 + 1.0f : h2;
        float u = std::fmod(tm * (0.55f + 0.9f * f1) + f2 * 7.0f, 1.0f);   // 0 scale → 1 centre
        const bool left = (k & 1) == 0;
        const float half = 0.5f - s0;
        const float sp = left ? s0 + half * u : 1.0f - s0 - half * u;
        const float la = lit(sp);
        if (la <= 0.02f) continue;
        const float w = sway(sp, 0.0f) + prof(sp) * (f2 * 2.0f - 1.0f) * 1.25f
                        + 0.05f * std::sin(tm * 6.0f + (float)k);
        const ImVec2 pt = Pt(sp, w);
        float r, g, b; tint(sp, r, g, b);
        const float fade = std::sin(3.14159265f * u);
        const float a = alpha * la * fade;
        const float rad = S(1.3f) + S(1.5f) * f1;
        dl->AddCircleFilled(pt, rad * 3.0f, PendCol(r, g, b, 40.0f * a), 12);
        dl->AddCircleFilled(pt, rad,        PendCol(255.0f - (255.0f - r) * 0.4f, 255.0f - (255.0f - g) * 0.4f,
                                                    255.0f - (255.0f - b) * 0.4f, 230.0f * a), 8);
    }

    // ── Where the two streams meet ──────────────────────────────────────────
    if (rr > 0.86f) {
        const float jk = (rr - 0.86f) / 0.14f;
        const float jp = 0.75f + 0.25f * std::sin(tm * 11.0f);
        // A soft radial flare: bright in the middle, nothing at the rim.
        for (int ring = 0; ring < 2; ++ring) {
            const float rs = ring == 0 ? 0.075f : 0.030f;            // along the row
            const float rw = ring == 0 ? 0.62f  : 0.26f;             // across it
            const float ca = (ring == 0 ? 120.0f : 235.0f) * alpha * jk * jp;
            const float wc = sway(0.5f, 0.4f);
            const int SEG = 20;
            dl->PrimReserve(3 * SEG, SEG + 1);
            const unsigned int base = dl->_VtxCurrentIdx;
            dl->PrimWriteVtx(Pt(0.5f, wc), uvw, PendCol(255, 238, 252, ca));
            for (int i = 0; i < SEG; ++i) {
                const float an = 6.2831853f * (float)i / (float)SEG;
                dl->PrimWriteVtx(Pt(0.5f + std::cos(an) * rs, wc + std::sin(an) * rw), uvw,
                                 PendCol(255, 200, 245, 0.0f));
            }
            for (int i = 0; i < SEG; ++i) {
                dl->PrimWriteIdx((ImDrawIdx)base);
                dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
                dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % SEG));
            }
        }
    }
}

namespace dfx {
void ClearAll() {
    g_fxn = 0;
    g_fxrn = 0;
    g_pend_beam = PendBeam{};
}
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
            g_pend_beam.on = true; g_pend_beam.t = 0.0f; g_pend_beam.out_t = -1.0f;
            g_pend_beam.con = engine::PendulumAuraController() & 1;
        }
        PendBeam& pb = g_pend_beam;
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
                    float e = pb.t / kPendIn; if (e > 1.0f) e = 1.0f;
                    const float reach = 1.0f - (1.0f - e) * (1.0f - e) * (1.0f - e);
                    float alpha = 1.0f;
                    if (pb.out_t >= 0.0f) { const float o = 1.0f - pb.out_t / kPendOut; alpha = o * o; }
                    DrawPendulumBeam(dl, qb, qr, pb.t, reach, alpha);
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
