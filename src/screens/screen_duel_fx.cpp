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
#include <array>
#include <utility>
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
    kFxDust   = 32,  // a fleck of ash: never a streak, no glow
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

// Every speck and thrown spark is one piece of a picture of light (assets/ui/fx/spark.png,
// tools/fx-plan/bake_spark.py): smooth at any size, and four corners each. (ax,ay) runs
// from its middle to its head, (px,py) from its middle to its side.
static void FxGlow(ImDrawList* dl, float x, float y, float ax, float ay, float px, float py, float u0, ImU32 col) {
    static const float v1 = 255.5f / 288.0f, v0 = 0.5f / 288.0f;
    const float ul = u0 + 0.5f / 512.0f, ur = u0 + 255.5f / 512.0f;
    dl->PrimReserve(6, 4);
    dl->PrimQuadUV(ImVec2(x - ax - px, y - ay - py), ImVec2(x + ax - px, y + ay - py), ImVec2(x + ax + px, y + ay + py), ImVec2(x - ax + px, y - ay + py),
                   ImVec2(ul, v0), ImVec2(ur, v0), ImVec2(ur, v1), ImVec2(ul, v1), col);
}
static inline void FxGlowDot(ImDrawList* dl, float x, float y, float r, ImU32 col) { FxGlow(dl, x, y, r, 0.0f, 0.0f, r, 0.0f, col); }
static inline void FxGlowStreak(ImDrawList* dl, float x, float y, float dx, float dy, float len, float wid, ImU32 col) {
    const float w = wid * 4.3f, half = std::max(len * 1.0625f, w * 2.0f), mx = x - dx * half * 0.6f, my = y - dy * half * 0.6f;     // its head lies 4/5 along the picture; never so short that the head is squashed flat
    FxGlow(dl, mx, my, dx * half, dy * half, -dy * w, dx * w, 0.5f, col);
}
// A flake of card: an uneven chip turning over in the air, so it is broad one moment and
// a sliver the next, and takes the light as it turns.
static void FxFlake(ImDrawList* dl, const ImVec2& uv, float x, float y, float r, float seed, float ang, ImU32 col, float a) {
    const int n = 4 + ((int)(seed * 7.0f) & 1);
    const float turn = std::cos(ang * 1.3f + seed * 3.0f), flat = 0.22f + 0.78f * std::fabs(turn), lit = 0.62f + 0.48f * std::fabs(turn);
    const float cs = std::cos(ang), sn = std::sin(ang);
    auto ch = [&](int s) { return (ImU32)std::min(255.0f, (float)((col >> s) & 0xFF) * lit); };
    const ImU32 c = IM_COL32(ch(IM_COL32_R_SHIFT), ch(IM_COL32_G_SHIFT), ch(IM_COL32_B_SHIFT), (int)(255.0f * a)), rim = c & ~IM_COL32_A_MASK;
    dl->PrimReserve(n * 9, 1 + n * 2);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(ImVec2(x, y), uv, c);
    for (int i = 0; i < n; ++i) {
        const float an = 6.2831853f * ((float)i + 0.35f * std::sin(seed * 5.0f + (float)i * 2.3f)) / (float)n, d = r * (0.78f + 0.30f * std::sin(seed * 9.0f + (float)i * 4.1f));
        const float lx = std::cos(an) * d, ly = std::sin(an) * d * flat, l = std::sqrt(lx * lx + ly * ly) + 0.01f, out = (l + 0.9f) / l;
        dl->PrimWriteVtx(ImVec2(x + lx * cs - ly * sn, y + lx * sn + ly * cs), uv, c);
        dl->PrimWriteVtx(ImVec2(x + (lx * cs - ly * sn) * out, y + (lx * sn + ly * cs) * out), uv, rim);
    }
    for (int i = 0; i < n; ++i) {
        const unsigned int u = b + 1 + (unsigned)i * 2, v = b + 1 + (unsigned)((i + 1) % n) * 2, t[9] = { b, u, v, u, u + 1, v + 1, u, v + 1, v };
        for (unsigned int k : t) dl->PrimWriteIdx((ImDrawIdx)k);
    }
}
// The summon's ground ring: a band of light running out over the mat, soft to both sides.
template <class At>
static void FxGroundRing(ImDrawList* dl, float r, float half, ImU32 col, float a, At at) {
    static const float x[7] = { -1.0f, -0.62f, -0.28f, 0.0f, 0.28f, 0.62f, 1.0f }, k[7] = { 0.0f, 0.20f, 0.70f, 1.0f, 0.70f, 0.20f, 0.0f };
    const int N = 72;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * 36, N * 7);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i < N; ++i) {
        const float an = (float)i * (6.2831853f / N), cs = std::cos(an), sn = std::sin(an);
        for (int j = 0; j < 7; ++j) dl->PrimWriteVtx(at(cs, sn, r + half * x[j]), uv, FxAlpha(col, a * k[j]));
    }
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < 6; ++j) {
            const unsigned int p = b + (unsigned)(i * 7 + j), m = b + (unsigned)(((i + 1) % N) * 7 + j), t[6] = { p, p + 1, m + 1, p, m + 1, m };
            for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
        }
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
        // On the mat it is walked round in the zone's own (u,v) and put through the quad, so it
        // foreshortens and leans as the zone does; rx is then in zone widths, and v is scaled by
        // the card's aspect so equal steps are equal distances on the table.
        const float a = fd * (u < 0.12f ? u / 0.12f : 1.0f), wide = rg.rx * (0.10f + 0.10f * eo);
        zonefx::Additive(dl, true);
        for (int L = 0; L < 2; ++L)
            FxGroundRing(dl, rg.rx * gr, wide * (L ? 0.38f : 1.0f), rg.col, a * (L ? 0.42f : 0.26f), [&](float cs, float sn, float r) {
                return rg.onq ? FxQuadUV(rg.q, 0.5f + cs * r, 0.5f + sn * r * (560.0f / 816.0f)) : ImVec2(rg.x + cs * r, rg.y + sn * r); });
        zonefx::Additive(dl, false);
        ++i;
    }

    // What is solid (flakes, dust, smoke) is laid down first, and what is light added over it.
    const ImTextureID pic = textures::GetUI("fx/spark");
    const ImVec2 puv = pic ? ImVec2(0.5f, 281.0f / 288.0f) : uv;
    struct Lit { float x, y, dx, dy, len, r; ImU32 glow, core; };
    static Lit lit[kFxCap];
    int lits = 0;
    if (pic) dl->PushTexture(pic);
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
            FxFlake(dl, puv, p.x, p.y, rad, p.phase, p.phase + p.age * ((p.flags & kFxHome) ? 5.0f : 6.0f + p.turb), col, std::min(1.0f, a));
            continue;
        }
        if (p.flags & (kFxDust | kFxSoft)) {
            const bool soft = (p.flags & kFxSoft) != 0;
            if (pic)       FxGlowDot(dl, p.x, p.y, rad * (soft ? 1.15f : 3.2f), FxAlpha(col, a));
            else if (soft) FxSoft(dl, p.x, p.y, rad, FxAlpha(col, a));
            else           FxDot(dl, uv, p.x, p.y, rad * 1.5f, FxAlpha(col, a));
            continue;
        }
        const float sp2 = mvx * mvx + mvy * mvy;
        if ((p.flags & kFxStreak) || sp2 > fast * fast) {
            const float sp = std::sqrt(sp2);
            if (sp > 1.0f) {
                float len = sp * ((p.flags & kFxStreak) ? 0.070f : ((p.flags & kFxHome) ? 0.026f : 0.045f));
                if (len < rad * 2.5f) len = rad * 2.5f;
                if (len > max_len)    len = max_len;
                const float dx = mvx / sp, dy = mvy / sp;
                lit[lits++] = Lit{ p.x, p.y, dx, dy, len, rad, FxAlpha(col, a * 0.46f), FxAlpha(p.c0, a) };
                continue;
            }
        }
        lit[lits++] = Lit{ p.x, p.y, 0.0f, 0.0f, 0.0f, rad, FxAlpha(col, a * 0.46f), FxAlpha(FxMix(col, p.c0, 0.5f), a) };
    }
    if (lits) {
        zonefx::Additive(dl, true);
        for (int i = 0; i < lits; ++i) {
            const Lit& l = lit[i];
            if (l.len > 0.0f && pic) {
                FxGlowStreak(dl, l.x, l.y, l.dx, l.dy, l.len * 1.7f,  l.r * 2.6f, l.glow);
                FxGlowStreak(dl, l.x, l.y, l.dx, l.dy, l.len * 1.35f, l.r * 0.95f, l.core);
            } else if (l.len > 0.0f) {
                FxStreak(dl, uv, l.x, l.y, l.dx, l.dy, l.len,        l.r * 2.6f, l.glow);
                FxStreak(dl, uv, l.x, l.y, l.dx, l.dy, l.len * 0.7f, l.r * 1.1f, l.core);
            } else if (pic) {
                FxGlowDot(dl, l.x, l.y, l.r * 8.4f, l.glow);
                FxGlowDot(dl, l.x, l.y, l.r * 3.0f, l.core);
            } else {
                FxDot(dl, uv, l.x, l.y, l.r * 3.6f, l.glow);
                FxDot(dl, uv, l.x, l.y, l.r * 1.5f, l.core);
            }
        }
        zonefx::Additive(dl, false);
    }
    if (pic) dl->PopTexture();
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
enum class XMode : uint8_t { Fire, Banish, Form, Ash, Cost, Mist, Astral };
static float XField(XMode m, float u, float v, uint32_t seed, float bu, float bv) {
    const float n = 0.62f * XNoise(u * 6.0f, v * 8.7f, seed) + 0.38f * XNoise(u * 15.0f, v * 22.0f, seed + 7u);
    if (m == XMode::Banish) {
        // The side nearest the tear goes first, in ragged pieces.
        const float along = 0.5f - ((u - 0.5f) * bu + (v - 0.5f) * bv) * 0.72f;
        return 0.52f * n + 0.48f * along;
    }
    if (m == XMode::Ash)                         // the side behind goes first
        return 0.10f * n + 0.20f * XNoise(u * 23.0f, v * 33.0f, seed + 3u) + 0.14f * XNoise(u * 11.0f, v * 16.0f, seed + 9u) + 0.56f * (0.5f + ((u - 0.5f) * bu + (v - 0.5f) * bv) * 0.78f);
    return 0.58f * XEdge(u, v) + 0.42f * n;
}
static inline ImU32 XCol(float r, float g, float b, float a) {
    auto c = [](float x) { return (int)(x < 0.0f ? 0.0f : (x > 255.0f ? 255.0f : x)); };
    return IM_COL32(c(r), c(g), c(b), c(a * 255.0f));
}
static const int kXU = 60, kXV = 86, kXN = (kXU + 1) * (kXV + 1);
static const int kFU = 72, kFV = 104, kFN = (kFU + 1) * (kFV + 1);      // for a card taking shape slowly, where a coarse one would show
// The grid's numbers never change while a card goes, so they are worked out once.
static void XFieldGrid(XMode m, uint32_t seed, float bu, float bv, float* f) {
    for (int j = 0; j <= kXV; ++j)
        for (int i = 0; i <= kXU; ++i)
            f[j * (kXU + 1) + i] = XField(m, (float)i / kXU, (float)j / kXV, seed, bu, bv);
}
// Draws the grid cells that have something in them, and only those.
template <int XU = kXU, int XV = kXV>
static void XEmit(ImDrawList* dl, const ImVec2* P, const ImU32* col, bool textured, bool flip) {
    constexpr int XN = (XU + 1) * (XV + 1);
    static uint16_t id[XN];
    static uint8_t  cell[XU * XV], used[XN];
    std::memset(used, 0, sizeof(used));
    int nc = 0, nv = 0;
    for (int j = 0; j < XV; ++j)
        for (int i = 0; i < XU; ++i) {
            const int a = j * (XU + 1) + i, d = a + XU + 1;
            const bool on = ((col[a] | col[a + 1] | col[d] | col[d + 1]) & IM_COL32_A_MASK) != 0;
            cell[j * XU + i] = on;
            if (on) { ++nc; used[a] = used[a + 1] = used[d] = used[d + 1] = 1; }
        }
    if (!nc) return;
    for (int k = 0; k < XN; ++k) if (used[k]) id[k] = (uint16_t)nv++;
    dl->PrimReserve(nc * 6, nv);
    const unsigned int base = dl->_VtxCurrentIdx;
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    for (int k = 0; k < XN; ++k) {
        if (!used[k]) continue;
        float u = (float)(k % (XU + 1)) / XU, v = (float)(k / (XU + 1)) / XV;
        if (flip) { u = 1.0f - u; v = 1.0f - v; }
        dl->PrimWriteVtx(P[k], textured ? ImVec2(u, v) : white, col[k]);
    }
    for (int j = 0; j < XV; ++j)
        for (int i = 0; i < XU; ++i) {
            if (!cell[j * XU + i]) continue;
            const int k = j * (XU + 1) + i;
            const unsigned int a = base + id[k], b = base + id[k + 1], d = base + id[k + XU + 1], e = base + id[k + XU + 2];
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)e);
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)e); dl->PrimWriteIdx((ImDrawIdx)d);
        }
    // Round what is left of the card's own border, a pixel that fades out: a bare mesh has a
    // stepped edge wherever it does not run straight along the screen.
    int ns = 0;
    auto side = [&](int s, int n, bool count) {                // n = which piece of that side; k,m on the border, ki,mi one row in
        const int W = XU + 1, c = s == 0 ? n : s == 1 ? (XV - 1) * XU + n : s == 2 ? n * XU : n * XU + XU - 1;
        if (!cell[c]) return;
        if (count) { ++ns; return; }
        const int k = s == 0 ? n : s == 1 ? XV * W + n : s == 2 ? n * W : n * W + XU, m = k + (s < 2 ? 1 : W), in = s == 0 ? W : s == 1 ? -W : s == 2 ? 1 : -1;
        const unsigned int b = dl->_VtxCurrentIdx;
        for (const int at : { k, m }) {
            float dx = P[at].x - P[at + in].x, dy = P[at].y - P[at + in].y; const float l = std::sqrt(dx * dx + dy * dy);
            if (l > 0.01f) { dx *= 1.15f / l; dy *= 1.15f / l; } else dx = dy = 0.0f;
            float u = (float)(at % W) / XU, v = (float)(at / W) / XV;
            if (flip) { u = 1.0f - u; v = 1.0f - v; }
            const ImVec2 uv = textured ? ImVec2(u, v) : white;
            dl->PrimWriteVtx(P[at], uv, col[at]);
            dl->PrimWriteVtx(ImVec2(P[at].x + dx, P[at].y + dy), uv, col[at] & ~IM_COL32_A_MASK);
        }
        dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 3));
        dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 3)); dl->PrimWriteIdx((ImDrawIdx)(b + 2));
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (int s = 0; s < 4; ++s) for (int n = 0; n < (s < 2 ? XU : XV); ++n) side(s, n, pass == 0);
        if (pass == 0) { if (!ns) return; dl->PrimReserve(ns * 6, ns * 4); }
    }
}
// P = where each grid point is on screen. gone / glow (both optional) are a
// further fade and a cold light per point, for a card being pulled out of shape.
template <int XU = kXU, int XV = kXV>
static void XMesh(ImDrawList* dl, ImTextureID tex, const ImVec2* P, bool flip, XMode m, float front,
                  const float* f, uint32_t seed, float chill, float alpha,
                  const float* gone = nullptr, const float* glow = nullptr) {
    constexpr int XN = (XU + 1) * (XV + 1);
    static ImU32 col[XN];
    if (tex) {
        for (int k = 0; k < XN; ++k) {
            const float x = f[k] - front;
            if (x <= 0.0f) { col[k] = 0; continue; }
            const float a = XSmooth(0.0f, m == XMode::Ash ? 0.11f : m == XMode::Mist ? 0.34f : m == XMode::Astral ? 0.24f : m == XMode::Form ? 0.17f : 0.062f, x) * alpha * (gone ? 1.0f - gone[k] : 1.0f);
            if (m == XMode::Form) {
                // Smoke first, colour behind it.
                const float s = XSmooth(0.0f, 0.34f, x);
                col[k] = XCol(92.0f + 163.0f * s, 86.0f + 169.0f * s, 112.0f + 143.0f * s, a);
            } else if (m == XMode::Mist) {
                // Pale mist, its own colours coming through behind.
                const float s = XSmooth(0.04f, 0.52f, x);
                col[k] = XCol(176.0f + 79.0f * s, 214.0f + 41.0f * s, 200.0f + 55.0f * s, a);
            } else if (m == XMode::Astral) {
                // Still the colour of the night it is coming out of.
                const float s = XSmooth(0.05f, 0.44f, x);
                col[k] = XCol(128.0f + 127.0f * s, 104.0f + 151.0f * s, 236.0f + 19.0f * s, a);
            } else if (m == XMode::Banish) {
                const float s = XSmooth(0.0f, 0.20f, x);
                col[k] = XCol((255.0f - 158.0f * chill) * (0.35f + 0.65f * s),
                              (255.0f - 160.0f * chill) * (0.36f + 0.64f * s),
                              (255.0f -  92.0f * chill) * (0.50f + 0.50f * s), a);
            } else if (m == XMode::Ash) {
                // Dry and grey well ahead of the edge, nearly black right on it.
                const float s = XSmooth(0.02f, 0.36f, x), g = 62.0f + 193.0f * s, d = 1.0f - 0.34f * chill;
                col[k] = XCol(g * d, g * (d - 0.02f * chill), g * (d - 0.01f * chill), a);
            } else if (m == XMode::Cost) {
                // Night comes up through the paper ahead of the edge.
                const float s = XSmooth(0.01f, 0.34f, x);
                col[k] = XCol(26.0f + 229.0f * s, 17.0f + 238.0f * s * s, 58.0f + 197.0f * s, a);
            } else {
                // Paper browning, then black, as the edge reaches it.
                const float s = XSmooth(0.01f, 0.26f, x);
                col[k] = XCol(22.0f + 233.0f * s, 12.0f + 243.0f * s * s, 9.0f + 246.0f * s * s * s, a);
            }
        }
        dl->PushTexture(tex);
        XEmit<XU, XV>(dl, P, col, true, flip);
        dl->PopTexture();
    }
    // The light: hottest right on the front, with a wide low warmth thrown back
    // over the paper that has not caught yet.
    const float w = (m == XMode::Fire) ? 0.088f : 0.060f;
    for (int k = 0; k < XN; ++k) {
        const float x = f[k] - front, d = (x - 0.018f) / w;
        const float keep = gone ? 1.0f - gone[k] : 1.0f;
        float g = (x < -0.05f || d > 2.2f) ? 0.0f : std::exp(-d * d * 2.6f) * alpha;
        if (g > 0.004f) {
            const int i = k % (XU + 1), j = k / (XU + 1);
            g *= 0.40f + 0.90f * XNoise((float)i * 14.28f / XU, (float)j * 20.16f / XV + front * 9.0f, seed + 31u);
        }
        if (m == XMode::Banish) {
            const float e = (g * 0.70f + (glow && x > 0.0f ? glow[k] : 0.0f)) * keep;
            col[k] = e < 0.004f ? 0 : XCol(112.0f + 60.0f * e, 116.0f + 70.0f * e, 236.0f, e);
        } else if (m == XMode::Astral) {
            col[k] = g < 0.004f ? 0 : XCol(120.0f + 90.0f * g, 92.0f + 112.0f * g, 255.0f, g * 0.50f);
        } else if (m == XMode::Mist) {
            col[k] = g < 0.004f ? 0 : XCol(128.0f, 196.0f, 178.0f, g * 0.16f);
        } else if (m == XMode::Form) {
            col[k] = g < 0.004f ? 0 : XCol(168.0f, 156.0f, 206.0f, g * 0.46f);
        } else if (m == XMode::Ash) {            // an ember that is all but out
            col[k] = g < 0.004f ? 0 : XCol(176.0f, 104.0f + 50.0f * g, 78.0f + 50.0f * g, g * 0.22f);
        } else if (m == XMode::Cost) {           // pale gold at its heart, violet round it
            const float e = (g + (x > 0.0f ? 0.20f * std::exp(-x * 6.0f) * alpha : 0.0f)) * keep;
            col[k] = e < 0.004f ? 0 : XCol(124.0f + 131.0f * g, 74.0f + 156.0f * g, 196.0f - 30.0f * g, e);
        } else {
            const bool hot = (m == XMode::Fire);
            const float back = x > 0.0f ? (hot ? 0.24f : 0.15f) * std::exp(-x * 7.0f) * alpha : 0.0f;
            const float e = g * (hot ? 1.0f : 0.92f) + back;
            // Deep red out at the rim of the glow, orange, then near white at its heart.
            col[k] = e < 0.004f ? 0 : XCol(200.0f + 55.0f * g, 34.0f + 176.0f * g * g, 14.0f + 120.0f * g * g * g * g, e);
        }
    }
    zonefx::Additive(dl, true);
    XEmit<XU, XV>(dl, P, col, false, false);
    zonefx::Additive(dl, false);
}

// ── A skirt of light or dust around a card ───────────────────────────────────
// Rings that follow the card's border outward, with round corners. `sub` extra
// points go along each side for anything that varies along it.
struct SkirtPt { ImVec2 p, n, in; };       // on the border, the way out of it there, and the way in
static const int kSkirtSub = 7, kSkirtMax = 4 * (6 + kSkirtSub);
static int SkirtPath(const ImVec2 q[4], int sub, SkirtPt* o) {
    sub = std::min(sub, kSkirtSub);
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
    // A card caught mid-turn: its ways out turn with it.
    float rc = 1.0f, rs = 0.0f;
    {
        const float dx = q[1].x - q[0].x, dy = q[1].y - q[0].y, l = std::sqrt(dx * dx + dy * dy);
        if (l > 0.01f && (dx < 0.0f || std::fabs(dy) > l * 0.03f)) { rc = dx / l; rs = dy / l; }
    }
    auto out = [&](int k) {
        const float y = sn[k] * 1.25f;
        return ImVec2(cs[k] * rc - y * rs, (cs[k] * rs + y * rc) * 0.80f); };
    int n = 0;
    for (int e = 0; e < 4; ++e) {
        const ImVec2 &a = q[e], &b = q[(e + 1) & 3];
        const int e2 = ((e + 1) & 3) * 6;
        const ImVec2 i0 = out(e * 6 + 2), i1 = out(e * 6 + 3), in((i0.x + i1.x) * 0.72f, (i0.y + i1.y) * 0.72f);
        const ImVec2 j0 = out(e2 + 2), j1 = out(e2 + 3), next((j0.x + j1.x) * 0.72f, (j0.y + j1.y) * 0.72f);
        for (int i = 0; i < 6; ++i)
            o[n++] = SkirtPt{ ImVec2(a.x + (cx - a.x) * 0.03f, a.y + (cy - a.y) * 0.03f), out(e * 6 + i), in };
        const ImVec2 side = out(e * 6 + 5);
        for (int i = 1; i <= sub; ++i) {
            const float t = (float)i / (sub + 1);
            const ImVec2 p(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
            // Inward it draws together from corner to corner: straight in, two sides would cross at each corner.
            o[n++] = SkirtPt{ ImVec2(p.x + (cx - p.x) * 0.03f, p.y + (cy - p.y) * 0.03f), side, ImVec2(in.x + (next.x - in.x) * t, in.y + (next.y - in.y) * t) };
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
        for (int j = 0; j < rings; ++j) {
            const ImVec2& d = r[j] < 0.0f ? pt[i].in : pt[i].n;          // inward, a corner has one way to go: a fan would fold over itself
            dl->PrimWriteVtx(ImVec2(pt[i].p.x + d.x * r[j], pt[i].p.y + d.y * r[j]), white, FxAlpha(c, a[j] * k));
        }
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
    bool back = false;         // run the other way: coming out of the rift
    uint32_t id = 0;
};
static std::vector<XGhost> g_exits;
struct XTear { float x, y, t, hold; uint32_t seed; float half; };   // half: half a card's height
static std::vector<XTear> g_tears;
static float g_jolt_t = -1.0f, g_jolt_amp = 0.0f, g_jolt_dx = 0.0f, g_jolt_dy = 1.0f;

static float XDur(dfx::Exit k) {
    const float base = (k == dfx::Exit::Fire) ? 0.50f : (k == dfx::Exit::Ash) ? 0.66f : 0.58f;
    return base / settings::CardSpeedScale();
}
static float XCarry() { return 0.42f / settings::CardSpeedScale(); }

static constexpr float kTearShut = 0.16f, kTearWait = 0.05f;

// The rift over the banished pile: two torn lips with somewhere else between
// them. It snaps open past its size and settles, and shuts sideways first, down
// to a line of light.
static void Band(ImDrawList* dl, const ImVec2* p, const float* hw, const float* al, int n, const float c[3]);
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
    const int N = 64, R = 8;
    float lo[N + 1], hi[N + 1], vv[N + 1], en[N + 1];
    for (int i = 0; i <= N; ++i) {
        const float t = (float)i / N;
        en[i] = std::pow(std::max(0.0f, std::sin(t * 3.14159265f)), 0.75f);      // at its far end the sine comes out a hair below nothing
        vv[i] = 0.5f + (t - 0.5f) * 0.66f * tall;
        const float c = 0.5f + (t - 0.5f) * 0.07f + 0.035f * std::sin(t * 7.0f + (float)(tr.seed & 7u));
        // Each lip is torn on its own, big bites with small teeth over them.
        auto lip = [&](int s) {
            const float n = 0.55f + 0.65f * XNoise(t * 5.0f, (float)s * 9.0f + tr.t * 1.6f, tr.seed) + 0.34f * (XNoise(t * 22.0f, (float)s * 3.0f, tr.seed + 2u) - 0.5f);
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
    static const int   G = 9;
    static const float kr[G] = { -0.055f, -0.026f, -0.010f, 0.0f, 0.010f, 0.026f, 0.054f, 0.098f, 0.165f };
    static const float ka[G] = { 0.0f, 0.10f, 0.42f, 0.95f, 0.60f, 0.32f, 0.13f, 0.035f, 0.0f };
    static const float kh[G] = { 0.0f, 0.1f, 0.6f, 1.0f, 0.6f, 0.2f, 0.0f, 0.0f, 0.0f };
    dl->PrimReserve(2 * N * (G - 1) * 6, 2 * (N + 1) * G);
    b = dl->_VtxCurrentIdx;
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i <= N; ++i) {
            const float f = 0.62f + 0.55f * XNoise((float)i * 19.2f / N + tr.t * 11.0f, (float)s * 5.0f, tr.seed + 9u);
            for (int j = 0; j < G; ++j) {
                const float u = s ? hi[i] + kr[j] * en[i] : lo[i] - kr[j] * en[i], hot = kh[j];
                dl->PrimWriteVtx(FxQuadUV(q, u, vv[i]), white, XCol(96.0f + 96.0f * hot, 98.0f + 104.0f * hot, 232.0f + 20.0f * hot, ka[j] * f * lit * (0.25f + 0.75f * en[i])));
            }
        }
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i < N; ++i)
            for (int j = 0; j + 1 < G; ++j) {
                const unsigned int k = b + (unsigned)(s * (N + 1) * G + i * G + j), m = k + G;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    const int beat = (int)(tr.t * 20.0f);
    for (int k = 0; k < 3; ++k) {
        const uint32_t hs = tr.seed + (uint32_t)(beat + k * 7) * 131u;
        if (XHash(k, 1, hs) < 0.45f) continue;
        const int   i0 = 10 + (int)(XHash(k, 2, hs) * (float)(N - 20));
        const float dir = XHash(k, 3, hs) < 0.5f ? -1.0f : 1.0f;
        ImVec2 p[5];
        float u = dir > 0.0f ? hi[i0] : lo[i0], v = vv[i0];
        for (int s = 0; s < 5; ++s) {
            p[s] = FxQuadUV(q, std::min(0.95f, std::max(0.05f, u)), std::min(0.93f, std::max(0.07f, v)));
            u += dir * (0.030f + 0.045f * XHash(k, 10 + s, hs));
            v += (XHash(k, 20 + s, hs) - 0.5f) * 0.10f;
        }
        const float cw = std::fabs(q[1].x - q[0].x), thw[5] = { cw * 0.020f, cw * 0.017f, cw * 0.013f, cw * 0.010f, cw * 0.007f }, tal[5] = { 0.80f * lit, 0.68f * lit, 0.48f * lit, 0.24f * lit, 0.0f };
        static const float pale[3] = { 178.0f, 180.0f, 252.0f };
        Band(dl, p, thw, tal, 5, pale);
    }
    // Shut: what is left is a line of light, gone a moment later.
    const float seam = 4.0f * out * (1.0f - out);
    if (seam > 0.02f) {
        ImVec2 p[7]; float hw[7], al[7];
        for (int i = 0; i < 7; ++i) {
            const float w = (float)i / 6.0f, m = std::sin(w * 3.14159265f);
            p[i] = FxQuadUV(q, 0.48f + 0.04f * w, vv[1] + (vv[N - 1] - vv[1]) * w); hw[i] = S(1.0f) + S(2.6f) * m; al[i] = seam * m;
        }
        static const float pale[3] = { 206.0f, 208.0f, 255.0f };
        Band(dl, p, hw, al, 7, pale);
    }
    zonefx::Additive(dl, false);
}

// ── The ribbon behind a card on its way home ─────────────────────────────────
struct XTrail { uint32_t key; int n; float w; int stamp; int look; ImVec2 p[26]; float age[26]; };
static std::vector<XTrail> g_trails;
static constexpr float kTrailLife = 0.30f;
static void DrawTrail(ImDrawList* dl, const XTrail& t) {
    if (t.n < 3) return;
    static const float kC[3][2][3] = { { { 226, 150, 62 }, { 255, 226, 160 } }, { { 142, 44, 46 }, { 214, 150, 104 } }, { { 120, 148, 182 }, { 226, 238, 250 } } };
    static const float kA[3][2] = { { 0.34f, 0.32f }, { 0.28f, 0.17f }, { 0.32f, 0.27f } };
    const int look = t.look < 0 || t.look > 2 ? 0 : t.look;
    float at[26], hw[26], al[26];
    at[0] = 0.0f;
    for (int i = 1; i < t.n; ++i) at[i] = at[i - 1] + std::sqrt((t.p[i].x - t.p[i - 1].x) * (t.p[i].x - t.p[i - 1].x) + (t.p[i].y - t.p[i - 1].y) * (t.p[i].y - t.p[i - 1].y));
    if (at[t.n - 1] < 1.0f) return;
    zonefx::Additive(dl, true);
    for (int L = 0; L < 2; ++L) {                    // a wide faint sheet, a narrow bright spine
        for (int i = 0; i < t.n; ++i) {
            // It thins out to nothing behind, however short a way it has come.
            const float k = std::max(0.0f, 1.0f - t.age[i] / kTrailLife), s = at[i] / at[t.n - 1], in = XSmooth(0.0f, 0.62f, s);
            hw[i] = t.w * (L ? 0.13f : 0.50f) * (0.20f + 0.80f * k) * (0.30f + 0.70f * in);
            al[i] = kA[look][L] * k * k * in * (1.0f - 0.7f * XSmooth(0.90f, 1.0f, s));
        }
        Band(dl, t.p, hw, al, t.n, kC[look][L]);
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
namespace dfx { static void SideSmoke(ImDrawList* dl, const ImVec2 q[4], float w, float t, float reach, float rise, float al, ImU32 c, uint32_t seed); }
static void DrawWave(ImDrawList* dl, const XWave& w) {
    const float u = w.t / w.dur, wd = std::max(1.0f, std::min(std::fabs(w.q[1].x - w.q[0].x), std::fabs(w.q[3].y - w.q[0].y))), far_ = w.reach / wd;
    dfx::SideSmoke(dl, w.q, wd, u, far_ * 1.25f, 0.10f + 0.16f * far_, 0.62f * w.a, IM_COL32(150, 132, 112, 255), w.seed);
    dfx::SideSmoke(dl, w.q, wd, std::min(1.0f, u * 1.2f), far_ * 0.75f, 0.08f + 0.10f * far_, 0.58f * w.a, IM_COL32(214, 192, 160, 255), w.seed + 19u);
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
struct XWell { ImVec2 q[4]; float t, climb, end; uint32_t seed; };        // light standing in a Graveyard
static std::vector<XWell> g_wells;
struct XLife { ImVec2 from, mn, mx; float t, k; uint32_t seed; };    // light on its way into an LP bar
static std::vector<XLife> g_life;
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

// A veil of light along p[0] (its faded end) .. p[n-1], soft to both sides, and over
// the last `tip` of its length too.
static void Veil(ImDrawList* dl, const ImVec2* p, int n, float half, float r, float g, float b, float al, float tip = 0.0f) {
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
        const float w = (float)i / (n - 1), hw = half * (0.18f + 0.82f * w), k = al * w * w * (3.0f - 2.0f * w) * (tip > 0.0f ? 1.0f - XSmooth(1.0f - tip, 1.0f, w) : 1.0f);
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

// A band of light along p, soft to both sides: hw = how far to each, al = how strong, at every point.
static void Band(ImDrawList* dl, const ImVec2* p, const float* hw, const float* al, int n, const float c[3]) {
    static const float across[9] = { -1.0f, -0.70f, -0.42f, -0.18f, 0.0f, 0.18f, 0.42f, 0.70f, 1.0f };
    static const float lit[9]    = { 0.0f, 0.12f, 0.45f, 0.87f, 1.0f, 0.87f, 0.45f, 0.12f, 0.0f };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((n - 1) * 48, n * 9);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const ImVec2 &a = p[std::max(0, i - 1)], &b = p[std::min(n - 1, i + 1)];
        float dx = b.x - a.x, dy = b.y - a.y;
        const float l = std::sqrt(dx * dx + dy * dy);
        if (l > 0.001f) { dx /= l; dy /= l; }
        for (int j = 0; j < 9; ++j) dl->PrimWriteVtx(ImVec2(p[i].x - dy * hw[i] * across[j], p[i].y + dx * hw[i] * across[j]), uv, XCol(c[0], c[1], c[2], std::min(1.0f, al[i]) * lit[j]));
    }
    for (int i = 0; i + 1 < n; ++i)
        for (int j = 0; j < 8; ++j) {
            const unsigned int k = v0 + (unsigned)(i * 9 + j), m = k + 9;
            const unsigned int t[6] = { k, k + 1, m + 1, k, m + 1, m };
            for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
        }
}

static inline void Bloom(ImDrawList* dl, float x, float y, float rad, const float c[3], float al, float tall = 1.0f) {
    Bloom(dl, x, y, rad, c[0], c[1], c[2], al, tall);
}

static inline void Veil(ImDrawList* dl, const ImVec2* p, int n, float half, const float c[3], float al, float tip = 0.0f) {
    Veil(dl, p, n, half, c[0], c[1], c[2], al, tip);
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
    // Its cross thins to nothing at each tip.
    const float l = r * 6.0f * al;
    const ImVec2 h[5] = { ImVec2(x - l, y), ImVec2(x - l * 0.4f, y), ImVec2(x, y), ImVec2(x + l * 0.4f, y), ImVec2(x + l, y) }, v[5] = { ImVec2(x, y - l), ImVec2(x, y - l * 0.4f), ImVec2(x, y), ImVec2(x, y + l * 0.4f), ImVec2(x, y + l) };
    const float hw[5] = { S(0.5f), S(0.8f), S(1.1f), S(0.8f), S(0.5f) }, a[5] = { 0.0f, 0.30f * al, 0.62f * al, 0.30f * al, 0.0f }, c[3] = { 226.0f, 232.0f, 255.0f };
    Band(dl, h, hw, a, 5, c);
    Band(dl, v, hw, a, 5, c);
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

namespace dfx {
// ── What happens to a card where it stands ───────────────────────────────────
// Negated, picked out by an effect, made stronger or weaker. One per kind on a card
// at a time. The zone cell says where the card is each frame (MomentQuad) and draws
// anything that belongs on its face; the light round it is drawn here, over the
// field and under the numbers.
struct XMoment { Moment kind; uint32_t key, seed; ImVec2 q[4]; float t, dur; int frame; bool mine; uint32_t code; int beat; };   // beat: what it has already set off
static std::vector<XMoment> g_moments;
static constexpr float kDrain = 0.40f;                         // the colour leaving a negated card
static constexpr float kLockIn = 0.27f, kLockOut = 0.95f;      // the ring closing on a target

// An Equip Spell giving itself to a monster. It waits until both are lying in their
// zones, so one played the same moment lands first.
struct XEquip { uint32_t from, to, seed; int kind; ImVec2 a[4], b[4]; int fa, fb; float t, wait; };
static std::vector<XEquip> g_equips_fx;
static constexpr float kEquipIn = 0.60f, kEquipDur = 1.56f;     // when it reaches the monster, and the whole of it

void StartEquip(uint32_t from, uint32_t to, int kind) {
    for (const XEquip& e : g_equips_fx) if (e.from == from && e.to == to) return;
    if (g_equips_fx.size() >= 8) g_equips_fx.erase(g_equips_fx.begin());
    XEquip e{};
    e.from = from; e.to = to; e.kind = kind; e.fa = e.fb = -9; e.seed = from * 2654435761u + to * 40503u;
    g_equips_fx.push_back(e);
}
static void EquipQuad(uint32_t key, const ImVec2 q[4]) {
    for (XEquip& e : g_equips_fx) {
        if (e.from == key) { for (int i = 0; i < 4; ++i) e.a[i] = q[i]; e.fa = ImGui::GetFrameCount(); }
        if (e.to == key)   { for (int i = 0; i < 4; ++i) e.b[i] = q[i]; e.fb = ImGui::GetFrameCount(); }
    }
}
static void EquipPose(uint32_t key, float& scale, float& drop) {
    for (const XEquip& e : g_equips_fx) {
        if (e.from == key) {                                   // it draws itself up, and gives
            const float k = XSmooth(0.0f, 0.24f, e.t) * (1.0f - XSmooth(0.26f, 0.62f, e.t));
            scale *= 1.0f + 0.045f * k; drop -= 0.020f * k;
        }
        if (e.to == key && e.t > kEquipIn) {                   // it takes the light in
            const float s = e.t - kEquipIn, k = XSmooth(0.0f, 0.10f, s) * (1.0f - XSmooth(0.55f, 0.95f, s));
            scale *= 1.0f + 0.030f * k; drop -= 0.014f * k;
        }
    }
}
bool EquipPending(uint32_t key) {
    for (const XEquip& e : g_equips_fx) if (e.to == key && e.t < kEquipIn + 0.52f) return true;
    return false;
}

void StartMoment(Moment kind, uint32_t key, float dur, bool mine, uint32_t code) {
    // Stronger and weaker are one light, and so are the two turns: the newest wins.
    auto group = [](Moment k) { return k >= Moment::CastMonster ? Moment::CastMonster : k == Moment::Weaker ? Moment::Stronger : k == Moment::Strike ? Moment::Defend : k; };
    auto same = [&](const XMoment& m) { return m.key == key && group(m.kind) == group(kind); };
    g_moments.erase(std::remove_if(g_moments.begin(), g_moments.end(), same), g_moments.end());
    if (g_moments.size() >= 24) g_moments.erase(g_moments.begin());
    XMoment m{};
    m.kind = kind; m.key = key; m.seed = key * 2654435761u + (uint32_t)kind * 97u + 11u; m.t = 0.0f; m.frame = -1; m.mine = mine; m.code = code;
    m.dur = kind == Moment::Negate ? 1.05f : kind == Moment::Target ? kLockOut : kind == Moment::Defend ? 0.95f : kind == Moment::Strike ? 0.62f
          : kind == Moment::Taken ? 0.80f : kind == Moment::Set ? 0.50f : kind == Moment::Ambush ? 0.95f : kind == Moment::Manifest ? 0.85f
          : kind == Moment::Astral || kind == Moment::AstralUnder ? 1.00f : kind >= Moment::CastMonster ? 0.98f : std::min(1.30f, std::max(0.80f, dur));
    if (kind == Moment::AstralUnder) m.t = -std::max(0.0f, dur);       // here dur is how long until it starts
    g_moments.push_back(m);
}
void MomentQuad(uint32_t key, const ImVec2 q[4]) {
    for (XMoment& m : g_moments) {
        if (m.key != key) continue;
        for (int i = 0; i < 4; ++i) m.q[i] = q[i];
        m.frame = ImGui::GetFrameCount();
    }
    EquipQuad(key, q);
}
bool ArrivalOn() {
    for (const XMoment& m : g_moments) if (m.kind == Moment::Ambush || m.kind == Moment::Manifest || m.kind == Moment::Astral) return true;
    return false;
}
bool MomentsOn() { return !g_moments.empty() || !g_equips_fx.empty(); }
float MomentAge(Moment kind, uint32_t key) {
    for (const XMoment& m : g_moments) if (m.key == key && m.kind == kind) return m.t;
    return -1.0f;
}
static void StandPose(uint32_t key, float& scale, float& drop);
static void LookPose(const XMoment& m, float& scale, float& drop);
void MomentPose(uint32_t key, float& scale, float& drop) {
    EquipPose(key, scale, drop);
    StandPose(key, scale, drop);
    for (const XMoment& m : g_moments) {
        if (m.key != key) continue;
        const float u = m.t / m.dur;
        if (m.kind == Moment::Weaker) {                        // it gives under the weight, and is slow to get up
            const float k = XSmooth(0.0f, 0.20f, u) * (1.0f - XSmooth(0.52f, 1.0f, u));
            scale *= 1.0f - 0.050f * k; drop += 0.028f * k;
        } else if (m.kind == Moment::Stronger) {
            const float k = XSmooth(0.0f, 0.26f, u) * (1.0f - XSmooth(0.42f, 0.95f, u));
            scale *= 1.0f + 0.040f * k; drop -= 0.018f * k;
        } else if (m.kind == Moment::Set) {                    // it settles, and gives a little under its own weight
            const float k = XSmooth(0.0f, 0.06f, m.t) * (1.0f - XSmooth(0.09f, 0.38f, m.t));
            scale *= 1.0f + 0.022f * (1.0f - XSmooth(0.0f, 0.045f, m.t)) - 0.020f * k; drop += 0.006f * k;
        } else if (m.kind == Moment::Target && m.t > kLockIn) {
            const float s = m.t - kLockIn;                     // the ring takes hold of it
            scale *= 1.0f - 0.045f * std::exp(-s * 11.0f) * XSmooth(0.0f, 0.03f, s);
        } else LookPose(m, scale, drop);
    }
}

// The grey of a negated card arriving: it creeps in off the border, darkest right at
// its front, and what is left of the light shrinks ahead of it. t = seconds since.
bool DrainWash(ImDrawList* dl, const ImVec2 q[4], float t, float fade, uint32_t seed) {
    if (t < 0.0f || t >= kDrain + 0.14f) return false;
    const int NU = 18, NV = 24, W = NU + 1;
    const float front = -0.06f + 1.40f * XSmooth(-0.10f, 1.0f, t / kDrain);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(NU * NV * 6, W * (NV + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int j = 0; j <= NV; ++j)
        for (int i = 0; i <= NU; ++i) {
            const float u = (float)i / NU, v = (float)j / NV;
            const float d = std::min(std::min(u, 1.0f - u), std::min(v, 1.0f - v) * 1.2f) * 2.0f;
            const float x = front - 0.82f * std::min(1.0f, d) - 0.18f * XNoise(u * 5.0f, v * 6.0f, seed);
            const float s = XSmooth(0.0f, 0.24f, x), e = (x - 0.10f) / 0.13f, dark = std::exp(-e * e) * (1.0f - XSmooth(kDrain, kDrain + 0.12f, t));
            dl->PrimWriteVtx(FxQuadUV(q, u, v), uv, XCol(36.0f * (1.0f - 0.8f * dark), 38.0f * (1.0f - 0.8f * dark), 46.0f * (1.0f - 0.7f * dark), (0.588f * s + 0.34f * dark) * fade));
        }
    for (int j = 0; j < NV; ++j)
        for (int i = 0; i < NU; ++i) {
            const unsigned int k = b + (unsigned)(j * W + i), m = k + W;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
    if (t >= kDrain) return true;
    // What light it has left is driven in ahead of the grey.
    zonefx::Additive(dl, true);
    dl->PrimReserve(NU * NV * 6, W * (NV + 1));
    const unsigned int g = dl->_VtxCurrentIdx;
    const float al = XSmooth(0.0f, 0.10f, t) * (1.0f - XSmooth(kDrain * 0.70f, kDrain, t)) * fade;
    for (int j = 0; j <= NV; ++j)
        for (int i = 0; i <= NU; ++i) {
            const float u = (float)i / NU, v = (float)j / NV;
            const float d = std::min(std::min(u, 1.0f - u), std::min(v, 1.0f - v) * 1.2f) * 2.0f;
            const float x = 0.82f * std::min(1.0f, d) + 0.18f * XNoise(u * 5.0f, v * 6.0f, seed) - front, e = (x - 0.05f) / (x < 0.05f ? 0.07f : 0.17f);
            dl->PrimWriteVtx(FxQuadUV(q, u, v), uv, XCol(255.0f, 212.0f, 156.0f, 0.46f * std::exp(-e * e) * al));
        }
    for (int j = 0; j < NV; ++j)
        for (int i = 0; i < NU; ++i) {
            const unsigned int k = g + (unsigned)(j * W + i), m = k + W;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
    zonefx::Additive(dl, false);
    return true;
}

// A soft band of light (or shade) across a card at height v, clipped to its face.
static void FaceBand(ImDrawList* dl, const ImVec2 q[4], float v, float half, const float c[3], float al) {
    if (al < 0.004f) return;
    const int N = 9;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((N - 1) * 6, N * 2);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i < N; ++i) {
        const float s = -1.0f + 2.0f * (float)i / (N - 1), y = std::min(1.0f, std::max(0.0f, v + s * half));
        const float in = (y - v) / half, a = al * std::max(0.0f, 1.0f - in * in) * std::max(0.0f, 1.0f - in * in);
        dl->PrimWriteVtx(FxQuadUV(q, 0.0f, y), uv, XCol(c[0], c[1], c[2], a));
        dl->PrimWriteVtx(FxQuadUV(q, 1.0f, y), uv, XCol(c[0], c[1], c[2], a));
    }
    for (int i = 0; i + 1 < N; ++i) {
        const unsigned int k = b + (unsigned)i * 2;
        dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(k + 3));
        dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 3)); dl->PrimWriteIdx((ImDrawIdx)(k + 2));
    }
}
// A soft-sided curtain off one edge of a card: up from its top edge, or down from its
// bottom one. It starts `in` inside the card and reaches `out` past the edge (screen
// pixels), wider there by `spread`. Uneven along its width, and always moving.
static void Curtain(ImDrawList* dl, const ImVec2 q[4], bool up, float in, float out, float spread, const float c[3], float al, float t, uint32_t seed) {
    if (al < 0.004f || in + out < 1.0f) return;
    const int NU = 20, NV = 14, W = NU + 1;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float edge = in / (in + out);
    dl->PrimReserve(NU * NV * 6, W * (NV + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i <= NU; ++i) {
        const float u = (float)i / NU, x = u * 2.0f - 1.0f, side = (1.0f - x * x * x * x) * (1.0f - x * x * 0.55f) * (1.0f - XSmooth(0.80f, 1.0f, std::fabs(x)));
        const float tall = 0.70f + 0.36f * XNoise(u * 3.2f, 2.0f - t * 1.7f, seed);
        for (int j = 0; j <= NV; ++j) {
            const float f = (float)j / NV, h = f < edge ? f * (in + out) - in : (f - edge) * (in + out) * tall;
            const ImVec2 p = FxQuadUV(q, 0.5f + (u - 0.5f) * (1.0f + spread * f * f), up ? 0.0f : 1.0f);
            const float a = al * side * XSmooth(0.0f, edge * 1.05f + 0.02f, f) * std::pow(1.0f - std::max(0.0f, f - edge) / (1.001f - edge), 1.7f)
                          * (0.72f + 0.46f * XNoise(u * 4.6f, f * 2.2f - t * 2.6f, seed + 5u));
            dl->PrimWriteVtx(ImVec2(p.x + 0.04f * (in + out) * f * std::sin(f * 4.0f - t * 4.0f + u * 5.0f), up ? p.y - h : p.y + h), uv, XCol(c[0], c[1], c[2], a));
        }
    }
    for (int i = 0; i < NU; ++i)
        for (int j = 0; j < NV; ++j) {
            const unsigned int k = b + (unsigned)(i * (NV + 1) + j), m = k + NV + 1;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}

static void DrawNegate(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h, bool here) {
    const float sq = std::min(1.0f, std::max(0.35f, h / (w * 1.46f)));
    // The last of its light, going out in the middle.
    if (here && m.t < kDrain + 0.06f) {
        const float u = m.t / (kDrain + 0.06f), a = XSmooth(0.0f, 0.12f, u) * (1.0f - u * u);
        zonefx::Additive(dl, true);
        Bloom(dl, c.x, c.y, w * (1.05f - 0.90f * u), 255.0f, 214.0f, 158.0f, 0.42f * a, sq);
        Bloom(dl, c.x, c.y, w * (0.50f - 0.42f * u), 255.0f, 244.0f, 224.0f, 0.60f * a, sq);
        zonefx::Additive(dl, false);
    }
    // And the dark rolling off it: two slow swells, each a soft trough with a dim cold
    // light riding on it, spreading and thinning.
    for (int k = 0; k < 2; ++k) {
        const float u = (m.t - 0.16f - 0.17f * (float)k) / 0.74f;
        if (u <= 0.0f || u >= 1.0f) continue;
        const float eo = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), at = w * (k ? 0.34f : 0.48f) * eo, th = w * (0.055f + 0.115f * eo);
        const float fd = XSmooth(0.0f, 0.14f, u) * (1.0f - u) * (k ? 0.62f : 1.0f);
        const int R = 11;
        float r[R], shade[R], cold[R];
        for (int n = 0; n < R; ++n) {
            const float x = -2.2f + 4.4f * (float)n / (R - 1), e = x - 0.35f, edge = 1.0f - XSmooth(1.6f, 2.2f, std::fabs(x));
            r[n] = std::max(0.0f, at + th * x);
            shade[n] = 0.72f * fd * std::exp(-(x + 0.6f) * (x + 0.6f) * 0.75f) * edge;
            cold[n]  = 0.40f * fd * std::exp(-e * e * 1.9f) * edge;
        }
        auto swell = [&](float lo, float hi) {
            return [=, &m](int i, int n) {
                const float an = 6.2831853f * (float)i / (float)n;
                return lo + hi * XNoise(6.0f + 0.9f * std::cos(an), 6.0f + 0.9f * std::sin(an) + u * 0.8f, m.seed + (uint32_t)k); }; };
        Skirt(dl, m.q, 7, r, shade, R, IM_COL32(6, 4, 13, 255), swell(0.80f, 0.30f));
        zonefx::Additive(dl, true);
        Skirt(dl, m.q, 7, r, cold, R, IM_COL32(120, 112, 178, 255), swell(0.55f, 0.75f));
        zonefx::Additive(dl, false);
    }
}

static void DrawTarget(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    static const float kIn[2][3]  = { { 255.0f, 206.0f, 196.0f }, { 214.0f, 236.0f, 255.0f } };
    static const float kOut[2][3] = { { 236.0f,  40.0f,  48.0f }, {  48.0f, 126.0f, 246.0f } };
    const float *lo = kOut[m.mine], *hi = kIn[m.mine];
    const float sq = std::min(1.0f, std::max(0.35f, h / (w * 1.46f)));
    const float in = std::min(1.0f, m.t / kLockIn), away = 1.0f - in * in * (1.9f - 0.9f * in), s = m.t - kLockIn;
    const float out = 1.0f - XSmooth(0.55f, kLockOut, m.t), lit = XSmooth(0.0f, 0.16f, m.t) * out;
    const float at = w * (0.030f + 0.50f * away), th = w * (0.020f + 0.040f * away);
    const float hit = s > 0.0f ? std::exp(-s * 8.0f) : 0.0f, k = lit * (0.30f + 0.70f * in);
    // Four lengths of it are brighter. They come round as it closes, and lock on the corners.
    auto grip = [&](float lo_, float hi_, float sharp) {
        return [=](int i, int n) {
            const float a = ((float)i - 2.5f) / (float)n * 4.0f + 0.62f * away, d = std::fabs(a - std::floor(a + 0.5f)) * 2.0f;
            return lo_ + hi_ * std::exp(-d * d * sharp); }; };
    zonefx::Additive(dl, true);
    {   // light drawn in from round about, then the ring itself and the fine bright line in it
        const float r[6] = { 0.0f, at * 0.55f, at, at + w * 0.07f, at + w * 0.17f, at + w * 0.34f };
        const float a[6] = { 0.16f * k, 0.13f * k, 0.40f * k, 0.18f * k, 0.055f * k, 0.0f };
        Skirt(dl, m.q, 6, r, a, 6, XCol(lo[0], lo[1], lo[2], 1.0f), grip(0.55f, 0.55f, 5.0f));
        const float r1[5] = { std::max(0.0f, at - th * 1.6f), std::max(0.0f, at - th * 0.5f), at, at + th * 0.6f, at + th * 2.0f }, a1[5] = { 0.0f, 0.42f * k, 0.80f * k, 0.42f * k, 0.0f };
        Skirt(dl, m.q, 6, r1, a1, 5, XCol(lo[0], lo[1], lo[2], 1.0f), grip(0.45f, 0.65f, 7.0f));
        const float r2[4] = { std::max(0.0f, at - th * 0.55f), at, at + th * 0.25f, at + th * 0.80f }, a2[4] = { 0.0f, 0.95f * k, 0.60f * k, 0.0f };
        Skirt(dl, m.q, 6, r2, a2, 4, XCol(hi[0], hi[1], hi[2], 1.0f), grip(0.16f, 0.90f, 9.0f));
    }
    if (s > 0.0f) {
        dl->AddQuadFilled(m.q[0], m.q[1], m.q[2], m.q[3], XCol(lo[0], lo[1], lo[2], 0.17f * hit * out));
        Bloom(dl, c.x, c.y, w * 1.35f, lo, 0.24f * hit * out, sq);
        const float u = s / 0.50f;                             // what the lock lets go of
        if (u < 1.0f) {
            const float eo = 1.0f - (1.0f - u) * (1.0f - u), d = w * 0.30f * eo, t2 = w * (0.05f + 0.06f * eo), f = (1.0f - u) * (1.0f - u);
            const float r[5] = { std::max(0.0f, d - t2 * 1.6f), std::max(0.0f, d - t2 * 0.6f), d, d + t2 * 0.8f, d + t2 * 2.2f }, a[5] = { 0.0f, 0.22f * f, 0.40f * f, 0.18f * f, 0.0f };
            Skirt(dl, m.q, 6, r, a, 5, XCol(lo[0], lo[1], lo[2], 1.0f), grip(0.60f, 0.50f, 4.0f));
        }
    }
    zonefx::Additive(dl, false);
}

static void DrawStronger(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    static const float deep[3] = { 208.0f, 122.0f, 34.0f }, warm[3] = { 255.0f, 192.0f, 92.0f }, pale[3] = { 255.0f, 234.0f, 186.0f };
    const float u = m.t / m.dur, lit = XSmooth(0.0f, 0.20f, u) * (1.0f - XSmooth(0.48f, 1.0f, u));
    const float up = h * (0.22f + 0.52f * XSmooth(0.0f, 0.55f, u)), sq = std::min(1.0f, std::max(0.35f, h / (w * 1.46f)));
    zonefx::Additive(dl, true);
    {   // round its border, reaching further where it is hotter
        const float r[6] = { 0.0f, w * 0.035f, w * 0.09f, w * 0.18f, w * 0.30f, w * 0.46f }, a[6] = { 0.62f * lit, 0.40f * lit, 0.22f * lit, 0.09f * lit, 0.03f * lit, 0.0f };
        Skirt(dl, m.q, 6, r, a, 6, XCol(warm[0], warm[1], warm[2], 1.0f), [&](int i, int n) {
            const float an = 6.2831853f * (float)i / (float)n;
            return 0.45f + 0.85f * XNoise(4.0f + 1.7f * std::cos(an), 4.0f + 1.7f * std::sin(an) + m.t * 2.2f, m.seed); });
    }
    Bloom(dl, c.x, c.y + h * 0.42f, w * 1.00f, deep, 0.30f * lit, 0.55f * sq);
    Bloom(dl, c.x, c.y - h * 0.46f, w * 1.25f, deep, 0.34f * lit, 0.80f);
    // It wells up through the card, twice, and goes on past the top of it.
    for (int k = 0; k < 2; ++k) {
        const float f = (u - 0.03f - 0.24f * (float)k) / 0.44f;
        if (f <= 0.0f || f >= 1.0f) continue;
        const float v = 1.25f - 1.55f * f, a = std::sin(f * 3.14159265f) * (k ? 0.65f : 1.0f);
        FaceBand(dl, m.q, v, 0.42f, deep, 0.30f * a);
        FaceBand(dl, m.q, v, 0.18f, warm, 0.10f * a);
    }
    Curtain(dl, m.q, true, h * 0.26f, up * 1.45f, 0.20f,  deep, 0.62f * lit, m.t, m.seed);
    Curtain(dl, m.q, true, h * 0.14f, up * 1.05f, 0.08f, warm, 0.34f * lit, m.t * 1.25f, m.seed + 3u);
    for (int i = 0; i < 5; ++i) {                              // silk drawn up in it
        const float x = 0.12f + 0.19f * (float)i, ph = XHash(i, 3, m.seed) * 6.28f, len = 0.80f + 0.55f * XHash(i, 5, m.seed);
        const float rise = XSmooth(0.03f * (float)i, 0.60f + 0.05f * (float)i, u);
        const int N = 14;
        ImVec2 s[N];
        const ImVec2 foot = FxQuadUV(m.q, x, 0.62f), top = FxQuadUV(m.q, x, 0.0f);
        for (int j = 0; j < N; ++j) {                          // from its faded tip down
            const float g = 1.0f - (float)j / (N - 1);
            s[j] = ImVec2(top.x + w * (0.03f + 0.07f * g) * std::sin(g * 3.6f - m.t * 3.8f + ph), foot.y - (foot.y - top.y + up * len * 1.1f) * g * rise);
        }
        const float* sc = i & 1 ? pale : warm;
        Veil(dl, s, N, w * 0.150f, sc[0], sc[1], sc[2], 0.17f * lit);
    }
    zonefx::Additive(dl, false);
}

static void DrawWeaker(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    static const float ink[3] = { 8.0f, 10.0f, 26.0f }, murk[3] = { 52.0f, 66.0f, 112.0f }, cold[3] = { 86.0f, 118.0f, 190.0f }, ice[3] = { 160.0f, 190.0f, 236.0f };
    const float u = m.t / m.dur, lit = XSmooth(0.0f, 0.18f, u) * (1.0f - XSmooth(0.52f, 1.0f, u));
    const float sq = std::min(1.0f, std::max(0.35f, h / (w * 1.46f))), down = h * (0.14f + 0.34f * XSmooth(0.05f, 0.70f, u));
    // The shade it is pressed into, and the dark laid on it from the top.
    const float r[6] = { 0.0f, w * 0.05f, w * 0.12f, w * 0.21f, w * 0.31f, w * 0.44f }, a[6] = { 0.74f * lit, 0.58f * lit, 0.36f * lit, 0.17f * lit, 0.06f * lit, 0.0f };
    auto uneven = [&](int i, int n) {
        const float an = 6.2831853f * (float)i / (float)n;
        return 0.50f + 0.75f * XNoise(4.0f + 1.7f * std::cos(an), 4.0f + 1.7f * std::sin(an) - m.t * 1.3f, m.seed); };
    Skirt(dl, m.q, 6, r, a, 6, XCol(ink[0], ink[1], ink[2], 1.0f), uneven);
    dl->AddQuadFilled(m.q[0], m.q[1], m.q[2], m.q[3], XCol(ink[0], ink[1], ink[2], 0.30f * lit));
    const float f = (u - 0.01f) / 0.60f;
    if (f > 0.0f && f < 1.0f) {
        const float v = -0.36f + 1.62f * f * (0.50f + 0.50f * f), k = std::sin(f * 3.14159265f);
        FaceBand(dl, m.q, v - 0.16f, 0.52f, ink, 0.62f * k);
        zonefx::Additive(dl, true);
        FaceBand(dl, m.q, v + 0.10f, 0.34f, cold, 0.34f * k);
        FaceBand(dl, m.q, v + 0.13f, 0.17f, ice, 0.13f * k);
        zonefx::Additive(dl, false);
    }
    // It hangs over the card, runs down it and pours off its lower edge.
    Curtain(dl, m.q, true,  h * 0.30f, h * 0.42f * (1.0f - 0.80f * XSmooth(0.05f, 0.65f, u)), 0.10f, murk, 0.66f * lit, -m.t * 0.6f, m.seed);
    Curtain(dl, m.q, false, h * 0.34f, down * 1.25f, 0.22f, ink,  0.80f * lit, m.t * 0.55f, m.seed + 2u);
    Curtain(dl, m.q, false, h * 0.24f, down * 1.20f, 0.16f, murk, 0.95f * lit, m.t * 0.70f, m.seed + 4u);
    zonefx::Additive(dl, true);
    {
        const float r2[5] = { 0.0f, w * 0.03f, w * 0.08f, w * 0.15f, w * 0.26f }, a2[5] = { 0.46f * lit, 0.30f * lit, 0.14f * lit, 0.04f * lit, 0.0f };
        Skirt(dl, m.q, 6, r2, a2, 5, XCol(cold[0], cold[1], cold[2], 1.0f), uneven);
    }
    Curtain(dl, m.q, false, h * 0.10f, down * 0.85f, 0.06f, cold, 0.58f * lit, m.t * 0.85f, m.seed + 6u);
    Bloom(dl, c.x, c.y + h * 0.50f, w * 0.95f, cold, 0.20f * lit, 0.40f * sq);
    for (int i = 0; i < 4; ++i) {                              // silk dragged down off it
        const float x = 0.15f + 0.23f * (float)i, ph = XHash(i, 7, m.seed) * 6.28f, len = 0.75f + 0.50f * XHash(i, 5, m.seed);
        const int N = 12;
        ImVec2 s[N];
        const ImVec2 foot = FxQuadUV(m.q, x, 1.0f), from = FxQuadUV(m.q, x, 0.82f);
        const float fall = XSmooth(0.04f * (float)i, 0.70f, u);
        for (int j = 0; j < N; ++j) {
            const float g = 1.0f - (float)j / (N - 1);
            s[j] = ImVec2(foot.x + (x - 0.5f) * w * 0.18f * g + w * 0.035f * std::sin(g * 4.0f - m.t * 2.4f + ph), from.y + (foot.y - from.y + down * len) * g * fall);
        }
        Veil(dl, s, N, w * 0.100f, cold[0], cold[1], cold[2], 0.27f * lit);
    }
    zonefx::Additive(dl, false);
}

// A shell bowed toward a blow travelling along (ux,uy) and wrapped back round what it
// guards. glow(s, d, body, rim): s across it, d how deep behind its face, body how
// solid it is there.
template <class G>
static void Shell(ImDrawList* dl, float x, float y, float ux, float uy, float r, const float deep[3], const float mid[3], bool thick, G glow) {
    const int NS = 56, ND = 11;
    // A bright skin with a faint body behind it, or (thick) a wall of light with soft faces.
    static const float kDep[2][ND + 1]  = { { -0.055f, -0.026f, -0.010f, 0.0f, 0.012f, 0.035f, 0.075f, 0.14f, 0.23f, 0.35f, 0.49f, 0.66f },
                                            { -0.150f, -0.100f, -0.050f, 0.0f, 0.050f, 0.110f, 0.180f, 0.27f, 0.38f, 0.52f, 0.70f, 0.92f } };
    static const float kBody[2][ND + 1] = { { 0.0f, 0.10f, 0.52f, 1.0f, 0.66f, 0.42f, 0.32f, 0.27f, 0.21f, 0.14f, 0.06f, 0.0f },
                                            { 0.0f, 0.17f, 0.56f, 0.88f, 0.82f, 0.64f, 0.50f, 0.39f, 0.29f, 0.18f, 0.07f, 0.0f } };
    const float *dep = kDep[thick], *body = kBody[thick];
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float px = -uy, py = ux;
    dl->PrimReserve(NS * ND * 6, (NS + 1) * (ND + 1));
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int n = 0; n <= NS; ++n) {
        const float s = -1.5f + 3.0f * (float)n / NS;
        for (int j = 0; j <= ND; ++j) {
            const float d = std::max(0.0f, dep[j]), b = dep[j] * (1.0f - 0.12f * s * s) + 0.34f * s * s, k = 1.0f - 0.16f * dep[j];
            const float g = glow(s, d, body[j], j == 0 || j == ND), hot = std::min(1.0f, g * 0.95f);
            dl->PrimWriteVtx(ImVec2(x + (px * s * k + ux * b) * r, y + (py * s * k + uy * b) * r), uv,
                             XCol(std::min(255.0f, deep[0] + (mid[0] - deep[0]) * hot + 90.0f * hot * hot), std::min(255.0f, deep[1] + (mid[1] - deep[1]) * hot + 50.0f * hot * hot),
                                  deep[2] + (mid[2] - deep[2]) * hot, std::min(0.95f, g)));
        }
    }
    for (int n = 0; n < NS; ++n)
        for (int j = 0; j < ND; ++j) {
            const unsigned int a = v0 + (unsigned)(n * (ND + 1) + j), b = a + ND + 1;
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)b);
        }
}
// One soft swell of light leaving a card's border: u = 0..1 of its life.
static void Swell(ImDrawList* dl, const ImVec2 q[4], float u, float reach, float thick, const float c[3], float al, uint32_t seed) {
    if (u <= 0.0f || u >= 1.0f) return;
    const float eo = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), at = reach * eo, th = thick * (0.90f + 1.70f * eo);
    const float fd = XSmooth(0.0f, 0.16f, u) * (1.0f - u) * (1.0f - u) * al * 0.72f;
    const int R = 11;
    float r[R], a[R];
    for (int n = 0; n < R; ++n) {
        const float x = -2.0f + 4.0f * (float)n / (R - 1);
        r[n] = std::max(0.0f, at + th * x);
        a[n] = fd * std::exp(-x * x * 1.1f) * (1.0f - XSmooth(1.4f, 2.0f, std::fabs(x)));
    }
    Skirt(dl, q, 6, r, a, R, XCol(c[0], c[1], c[2], 1.0f), [&](int i, int n) {
        const float an = 6.2831853f * (float)i / (float)n;
        const float k = XNoise(5.0f + 1.5f * std::cos(an), 5.0f + 1.5f * std::sin(an) + u * 0.9f, seed);
        return 0.22f + 1.35f * k * k; });
}
// An aura lying close on a card's border, uneven and always moving.
template <class M>
static void Aura(ImDrawList* dl, const ImVec2 q[4], float w, const float c[3], float al, float t, uint32_t seed, M mod) {
    if (al < 0.004f) return;
    const float r[7] = { w * -0.014f, w * 0.06f, w * 0.13f, w * 0.22f, w * 0.33f, w * 0.46f, w * 0.62f }, a[7] = { 0.44f * al, 0.35f * al, 0.25f * al, 0.155f * al, 0.080f * al, 0.028f * al, 0.0f };
    Skirt(dl, q, 7, r, a, 7, XCol(c[0], c[1], c[2], 1.0f), [&](int i, int n) {
        const float an = 6.2831853f * (float)i / (float)n;
        return mod(i, n) * (0.52f + 0.72f * XNoise(4.0f + 1.7f * std::cos(an), 4.0f + 1.7f * std::sin(an) + t * 2.0f, seed)); });
}
static float OneAll(int, int) { return 1.0f; }

// ── Changing battle position ─────────────────────────────────────────────────
TurnPose TurnAt(bool defend, float u) {
    TurnPose p{ 0.0f, 1.0f, 0.0f };
    if (defend) {                                              // picked up, turned, and set down hard
        const float r = XSmooth(0.02f, 0.56f, u), up = XSmooth(0.0f, 0.34f, u) * (1.0f - XSmooth(0.40f, kPlantAt, u));
        const float s = u - kPlantAt, give = s > 0.0f ? std::exp(-s * 9.0f) * XSmooth(0.0f, 0.05f, s) : 0.0f;
        p.turn = r + 0.045f * std::sin(XSmooth(0.36f, 0.62f, u) * 3.14159265f);
        p.scale = 1.0f + 0.115f * up - 0.055f * give;
        p.drop = -0.070f * up + 0.016f * give;
    } else {                                                   // it winds back a hair, then snaps up
        const float back = XSmooth(0.0f, 0.16f, u) * (1.0f - XSmooth(0.16f, 0.30f, u)), k = std::min(1.0f, std::max(0.0f, (u - 0.13f) / (kRiseAt - 0.13f)));
        const float s = u - kRiseAt;
        p.turn = 1.0f - k * k * (3.0f - 2.0f * k) + 0.060f * back;
        if (s > 0.0f) p.turn = -0.075f * std::exp(-s * 8.0f) * std::sin(s * 13.0f);
        const float up = XSmooth(0.08f, 0.42f, u) * (1.0f - XSmooth(0.46f, 0.95f, u));
        p.scale = 1.0f - 0.030f * back + 0.095f * up;
        p.drop = -0.045f * up;
    }
    return p;
}
// The middle of a soft shape whose edge is a Skirt: a Skirt starts 3% in from the border, so
// this ends exactly there, with no fringe of its own. Any overlap would show as a line.
static void SkirtFill(ImDrawList* dl, const ImVec2 q[4], ImU32 col) {
    const float cx = (q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f, cy = (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f;
    ImVec2 s[4];
    for (int i = 0; i < 4; ++i) s[i] = ImVec2(q[i].x + (cx - q[i].x) * 0.03f, q[i].y + (cy - q[i].y) * 0.03f);
    const ImDrawListFlags was = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    dl->AddQuadFilled(s[0], s[1], s[2], s[3], col);
    dl->Flags = was;
}
// The shadow of a card held off the table: `q` moved by (ox,oy), its edge `g` soft.
void DropShadow(ImDrawList* dl, const ImVec2 q[4], float ox, float oy, float g, float al) {
    if (al < 0.004f) return;
    g = std::max(g, 1.0f);
    const float cx = (q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f, cy = (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f;
    ImVec2 s[4];
    for (int i = 0; i < 4; ++i) {                              // drawn in by half the softness, so it is no bigger than the card
        const float dx = q[i].x - cx, dy = q[i].y - cy, l = std::max(1.0f, std::sqrt(dx * dx + dy * dy)), k = 1.0f - std::min(0.5f, g * 0.62f / l);
        s[i] = ImVec2(cx + dx * k + ox, cy + dy * k + oy);
    }
    const float r[6] = { 0.0f, g * 0.25f, g * 0.55f, g * 0.90f, g * 1.30f, g * 1.75f }, a[6] = { al, 0.80f * al, 0.48f * al, 0.20f * al, 0.05f * al, 0.0f };
    SkirtFill(dl, s, XCol(0.0f, 0.0f, 0.0f, al));
    Skirt(dl, s, 1, r, a, 6, IM_COL32(0, 0, 0, 255), OneAll);
}
void DropShadow(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float ox, float oy, float g, float al) {
    const ImVec2 q[4] = { mn, ImVec2(mx.x, mn.y), mx, ImVec2(mn.x, mx.y) };
    DropShadow(dl, q, ox, oy, g, al);
}
void LiftShadow(ImDrawList* dl, const ImVec2 q[4], float lift) {
    if (lift < 0.5f) return;
    ImVec2 s[4];
    for (int i = 0; i < 4; ++i) s[i] = ImVec2(q[i].x + lift * 0.18f, q[i].y + lift);
    const float g = lift * 0.95f, k = std::min(1.0f, lift / 7.0f);
    const float r[5] = { 0.0f, g * 0.30f, g * 0.62f, g, g * 1.5f }, a[5] = { 0.46f * k, 0.34f * k, 0.17f * k, 0.05f * k, 0.0f };
    SkirtFill(dl, s, XCol(0.0f, 0.0f, 0.0f, 0.46f * k));
    Skirt(dl, s, 1, r, a, 5, IM_COL32(0, 0, 0, 255), OneAll);
}

static void DrawDefend(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    static const float deep[3] = { 58.0f, 92.0f, 148.0f }, mid[3] = { 140.0f, 180.0f, 232.0f };
    const float u = m.t / m.dur, gone = 1.0f - XSmooth(0.50f, 1.0f, u), fl = std::exp(-m.t * 9.0f), sz = std::min(w, h * 1.46f);
    const float up = m.mine ? 1.0f : -1.0f;                    // the blow it waits for comes down the screen, or up it
    const ImVec2 f = FxQuadUV(m.q, 0.5f, m.mine ? 0.0f : 1.0f);
    zonefx::Additive(dl, true);
    // Set down: the knock of it goes out along the table.
    Swell(dl, m.q, m.t / 0.50f, sz * 0.20f, sz * 0.045f, mid, 0.50f, m.seed);
    Aura(dl, m.q, sz * 0.52f, deep, 0.95f * gone * XSmooth(0.0f, 0.05f, m.t), m.t * 0.6f, m.seed, OneAll);
    dl->AddQuadFilled(m.q[0], m.q[1], m.q[2], m.q[3], XCol(mid[0], mid[1], mid[2], 0.14f * fl));
    // The shield: it closes over the front from the middle out, and stands there a moment.
    const float shut = std::min(1.0f, m.t / 0.32f), reach = 0.40f + 1.22f * (1.0f - (1.0f - shut) * (1.0f - shut) * (1.0f - shut)), rise = XSmooth(0.0f, 0.10f, m.t);
    {
        const float r = w * 0.355f, off = sz * (0.135f - 0.05f * XSmooth(0.45f, 1.0f, u));      // no wider than the card, and close to it
        Bloom(dl, f.x, f.y + up * h * 0.16f, w * 0.48f, deep, 0.30f * gone, 0.46f);
        Shell(dl, f.x, f.y - up * off, 0.0f, up, r, deep, mid, true, [&](float s, float d, float body, bool rim) {
            const float as = std::fabs(s), open = 1.0f - XSmooth(reach - 0.36f, reach, as), side = 1.0f - XSmooth(0.70f, 1.46f, as);
            const float grain = 0.76f + 0.38f * XNoise(s * 2.6f + 9.0f, d * 6.0f - m.t * 1.1f, m.seed);
            const float run = (as - 1.7f * (m.t - 0.16f) / 0.34f) / 0.26f, edge = (as - reach + 0.30f) / 0.20f;    // light running out along it as it shuts
            return rim ? 0.0f : rise * body * side * gone * open * (0.80f * grain + 0.42f * std::exp(-edge * edge) * (1.0f - XSmooth(0.10f, 0.34f, m.t)) + 0.40f * std::exp(-run * run)); });
        Bloom(dl, f.x, f.y - up * off, w * 0.32f, mid, 0.24f * fl * rise, 0.45f);
    }
    zonefx::Additive(dl, false);
    (void)c;
}

static void DrawStrike(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    static const float deep[3] = { 196.0f, 44.0f, 30.0f }, warm[3] = { 255.0f, 132.0f, 62.0f }, pale[3] = { 255.0f, 220.0f, 176.0f };
    const float u = m.t / m.dur, lit = XSmooth(0.0f, 0.10f, u) * (1.0f - XSmooth(0.22f, 1.0f, u)), fl = std::exp(-m.t * 10.0f);
    const float ahead = h * (0.16f + 0.44f * (1.0f - (1.0f - u) * (1.0f - u)));
    zonefx::Additive(dl, true);
    dl->AddQuadFilled(m.q[0], m.q[1], m.q[2], m.q[3], XCol(warm[0], warm[1], warm[2], 0.11f * fl));
    Aura(dl, m.q, w * 0.86f, deep, 1.05f * lit, m.t, m.seed, OneAll);
    Aura(dl, m.q, w * 0.40f, warm, 0.85f * lit, m.t * 1.4f, m.seed + 3u, OneAll);
    Swell(dl, m.q, u * 1.15f, w * 0.30f, w * 0.055f, warm, 0.55f, m.seed);
    // And all of it presses forward, at whoever is across the table.
    Curtain(dl, m.q, m.mine, h * 0.22f, ahead * 1.25f, 0.16f, deep, 0.85f * lit, m.t * 1.4f, m.seed);
    Curtain(dl, m.q, m.mine, h * 0.12f, ahead * 0.80f, 0.06f, warm, 0.40f * lit, m.t * 1.8f, m.seed + 5u);
    const ImVec2 f = FxQuadUV(m.q, 0.5f, m.mine ? 0.0f : 1.0f);
    Bloom(dl, f.x, f.y, w * 0.80f, deep, 0.40f * lit, 0.50f);
    Bloom(dl, f.x, f.y, w * 0.40f, pale, 0.20f * fl, 0.40f);
    zonefx::Additive(dl, false);
    (void)c;
}

// ── Changing sides ───────────────────────────────────────────────────────────
static const float kOwnDeep[2][3] = { { 214.0f, 30.0f, 42.0f }, { 36.0f, 104.0f, 236.0f } };      // theirs, yours
static const float kOwnMid[2][3]  = { { 255.0f, 92.0f, 84.0f }, { 104.0f, 172.0f, 255.0f } };
static const float kOwnPale[2][3] = { { 255.0f, 214.0f, 202.0f }, { 216.0f, 236.0f, 255.0f } };
// How far the new owner's light has got at height v of the card: it enters by the side
// nearest them.
static float TakenAt(const TakeView& k, float v) {
    const float near_ = k.mine ? 1.0f - v : v, front = -0.30f + 1.60f * XSmooth(0.10f, 0.95f, k.hold);
    return XSmooth(-0.18f, 0.18f, front - near_);
}
void TakeUnder(ImDrawList* dl, const TakeView& k) {
    const float *deep = kOwnDeep[k.mine], *mid = kOwnMid[k.mine], *pale = kOwnPale[k.mine], *was = kOwnDeep[!k.mine];
    const ImVec2 c = FxQuadUV(k.q, 0.5f, 0.5f);
    const float dx = k.to.x - c.x, dy = k.to.y - c.y, far_ = std::sqrt(dx * dx + dy * dy) + 0.01f;
    const float seen = XSmooth(0.0f, 0.20f, k.hold), left = 1.0f - XSmooth(0.55f, 1.0f, k.go);
    LiftShadow(dl, k.q, k.lift);
    // The mat's own red would turn yours violet, so it is dimmed there first.
    static const float dusk[2][3] = { { 26.0f, 4.0f, 8.0f }, { 4.0f, 12.0f, 32.0f } };
    Bloom(dl, k.to.x, k.to.y, k.w * 1.15f, dusk[k.mine], 0.80f * seen * (1.0f - XSmooth(0.80f, 1.0f, k.go)), 0.90f);
    zonefx::Additive(dl, true);
    // Where it is going to stand is already lit.
    Bloom(dl, k.to.x, k.to.y, k.w * 1.25f, deep, 0.50f * seen, 0.74f);
    Bloom(dl, k.to.x, k.to.y, k.w * 0.55f, mid, 0.26f * seen * (0.6f + 0.4f * k.go), 0.74f);
    // Their light reaches out from there, takes hold of the card, and draws it in.
    if (left > 0.0f && far_ > k.w * 0.3f) {
        const float reach = XSmooth(0.0f, 0.62f, k.hold), nx = -dy / far_, ny = dx / far_;
        for (int i = 0; i < 4; ++i) {
            const int N = 22;
            ImVec2 p[N];
            const float ph = 2.1f * (float)i + 6.28f * XHash(i, 3, k.seed), wide = k.w * (i == 0 ? 0.0f : 0.13f + 0.04f * (float)i);
            for (int j = 0; j < N; ++j) {
                const float v = (float)j / (N - 1) * reach, sway = std::sin(v * 5.2f + ph - k.t * 5.0f) * std::sin(v * 3.14159265f) * wide * (1.0f - 0.45f * k.go);
                p[j] = ImVec2(k.to.x - dx * v + nx * sway, k.to.y - dy * v + ny * sway);
            }
            const float al = left * seen * (i == 0 ? 0.62f : 0.30f);
            Veil(dl, p, N, k.w * (i == 0 ? 0.62f : 0.25f), i == 0 ? deep : i == 2 ? pale : mid, al, 0.34f);
        }
    }
    // What it leaves behind on the way.
    if (k.go > 0.0f && k.go < 1.0f) {
        const float on = XSmooth(0.0f, 0.12f, k.go) * (1.0f - XSmooth(0.80f, 1.0f, k.go));
        Veil(dl, k.wake, 12, k.w * 0.62f, deep, 0.44f * on);
        Veil(dl, k.wake, 12, k.w * 0.26f, mid, 0.26f * on);
    }
    // Its aura: the old owner's, overrun by the new one's.
    const ImVec2 top = FxQuadUV(k.q, 0.5f, 0.0f), bot = FxQuadUV(k.q, 0.5f, 1.0f);
    const float ax = bot.x - top.x, ay = bot.y - top.y, al2 = std::max(1.0f, ax * ax + ay * ay);
    SkirtPt pt[kSkirtMax];
    const int np = SkirtPath(k.q, 7, pt);
    float on[kSkirtMax];
    for (int i = 0; i < np; ++i) on[i] = TakenAt(k, ((pt[i].p.x - top.x) * ax + (pt[i].p.y - top.y) * ay) / al2);
    Aura(dl, k.q, k.w * 0.95f, was, 1.00f * XSmooth(0.0f, 0.16f, k.hold), k.t * 0.7f, k.seed, [&](int i, int) { return 1.0f - on[i]; });
    Aura(dl, k.q, k.w * 1.20f, deep, 1.25f, k.t, k.seed + 7u, [&](int i, int) { return on[i]; });
    Aura(dl, k.q, k.w * 0.50f, mid, 0.95f, k.t * 1.5f, k.seed + 9u, [&](int i, int) { return on[i]; });
    zonefx::Additive(dl, false);
}
void TakeOver(ImDrawList* dl, const TakeView& k) {
    const float *deep = kOwnDeep[k.mine], *mid = kOwnMid[k.mine], *pale = kOwnPale[k.mine];
    const float f = -0.30f + 1.60f * XSmooth(0.10f, 0.95f, k.hold), v = k.mine ? 1.0f - f : f, in = 1.0f - XSmooth(0.88f, 1.0f, k.hold);
    zonefx::Additive(dl, true);
    // Its light sits on the face too, from the side it came in by.
    const int NV = 16;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(NV * 6, (NV + 1) * 2);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int j = 0; j <= NV; ++j) {
        const float y = (float)j / NV, on = TakenAt(k, y) * (0.23f - 0.07f * k.go);
        dl->PrimWriteVtx(FxQuadUV(k.q, 0.0f, y), uv, XCol(deep[0], deep[1], deep[2], on));
        dl->PrimWriteVtx(FxQuadUV(k.q, 1.0f, y), uv, XCol(deep[0], deep[1], deep[2], on));
    }
    for (int j = 0; j < NV; ++j) {
        const unsigned int a = b + (unsigned)j * 2;
        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(a + 3));
        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 3)); dl->PrimWriteIdx((ImDrawIdx)(a + 2));
    }
    FaceBand(dl, k.q, v, 0.36f, mid, 0.34f * in);
    FaceBand(dl, k.q, v, 0.14f, pale, 0.13f * in);
    zonefx::Additive(dl, false);
}
static void DrawTaken(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    const float *deep = kOwnDeep[m.mine], *mid = kOwnMid[m.mine];
    const float u = m.t / m.dur, lit = 1.0f - XSmooth(0.12f, 1.0f, u), fl = std::exp(-m.t * 8.0f), sq = std::min(1.0f, std::max(0.35f, h / (w * 1.46f)));
    zonefx::Additive(dl, true);
    dl->AddQuadFilled(m.q[0], m.q[1], m.q[2], m.q[3], XCol(deep[0], deep[1], deep[2], 0.11f * lit + 0.05f * fl));
    Bloom(dl, c.x, c.y, w * 1.45f, deep, 0.20f * lit * lit, sq);
    Aura(dl, m.q, w * (1.20f - 0.45f * u), deep, 1.30f * lit, m.t, m.seed, OneAll);
    Aura(dl, m.q, w * 0.50f, mid, 0.95f * lit, m.t * 1.5f, m.seed + 9u, OneAll);
    Swell(dl, m.q, m.t / 0.62f, w * 0.46f, w * 0.070f, mid, 0.72f, m.seed);
    zonefx::Additive(dl, false);
}

// ── Equipped ─────────────────────────────────────────────────────────────────
static bool InQuad(const ImVec2 q[4], const ImVec2& p, float& deep) {
    deep = 1.0e9f;
    for (int i = 0; i < 4; ++i) {
        const ImVec2 &a = q[i], &b = q[(i + 1) & 3];
        const float ex = b.x - a.x, ey = b.y - a.y;
        deep = std::min(deep, (ex * (p.y - a.y) - ey * (p.x - a.x)) / std::max(0.01f, std::sqrt(ex * ex + ey * ey)));
    }
    return deep > 0.0f;
}
static void DrawEquip(ImDrawList* dl, const XEquip& e) {
    static const float kDeep[3][3] = { { 22.0f, 150.0f, 128.0f }, { 160.0f, 44.0f, 132.0f }, { 206.0f, 112.0f, 34.0f } };
    static const float kMid[3][3]  = { { 86.0f, 222.0f, 190.0f }, { 230.0f, 112.0f, 204.0f }, { 255.0f, 184.0f, 92.0f } };
    static const float kPale[3][3] = { { 222.0f, 255.0f, 244.0f }, { 255.0f, 224.0f, 248.0f }, { 255.0f, 240.0f, 212.0f } };
    const float *deep = kDeep[e.kind], *mid = kMid[e.kind], *pale = kPale[e.kind], t = e.t;
    auto size = [](const ImVec2 q[4], float& w, float& h) {
        w = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f; h = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f; };
    float aw, ah, bw, bh;
    size(e.a, aw, ah); size(e.b, bw, bh);
    if (aw < 4.0f || ah < 4.0f || bw < 4.0f || bh < 4.0f) return;
    const ImVec2 ca = FxQuadUV(e.a, 0.5f, 0.5f), cb = FxQuadUV(e.b, 0.5f, 0.5f);
    const float bs = std::min(bw, bh * 1.05f), asq = std::min(1.0f, std::max(0.35f, ah / (aw * 1.46f)));
    zonefx::Additive(dl, true);
    // 1. It gathers in the card.
    const float g = XSmooth(0.0f, 0.24f, t) * (1.0f - XSmooth(0.28f, 0.66f, t));
    if (g > 0.0f && e.fa == ImGui::GetFrameCount()) {
        const float in = 1.0f - XSmooth(0.0f, 0.26f, t);
        dl->AddQuadFilled(e.a[0], e.a[1], e.a[2], e.a[3], XCol(deep[0], deep[1], deep[2], 0.24f * g));
        Aura(dl, e.a, aw * (0.85f + 0.9f * in), deep, 1.25f * g, t, e.seed, OneAll);
        Aura(dl, e.a, aw * 0.42f, mid, 0.95f * g, t * 1.5f, e.seed + 3u, OneAll);
        Bloom(dl, ca.x, ca.y, aw * (0.95f - 0.35f * g), mid, 0.42f * g, asq);
        Bloom(dl, ca.x, ca.y, aw * 0.36f, pale, 0.55f * g, asq);
    }
    // 2. It runs over: silk twisting round one stream, out of the middle of the one card
    // and into the middle of the other.
    const float dx = cb.x - ca.x, dy = cb.y - ca.y, far_ = std::sqrt(dx * dx + dy * dy) + 0.01f, nx = -dy / far_, ny = dx / far_;
    const float bow = std::max(far_ * 0.16f, bs * 0.20f) * (dx < 0.0f ? -1.0f : 1.0f);
    auto along = [&](float v) {
        const float k = 4.0f * v * (1.0f - v) * bow;
        return ImVec2(ca.x + dx * v + nx * k, ca.y + dy * v + ny * k); };
    const float head = XSmooth(0.18f, kEquipIn, t), tail = XSmooth(0.40f, kEquipIn + 0.30f, t);
    if (head > 0.0f && tail < 1.0f) {
        const float al = XSmooth(0.18f, 0.28f, t) * (1.0f - XSmooth(kEquipIn + 0.04f, kEquipIn + 0.30f, t));
        for (int i = 0; i < 5; ++i) {
            const int N = 24;
            ImVec2 p[N];
            const float ph = 1.257f * (float)i, off = i == 0 ? 0.0f : bs * 0.120f;
            for (int j = 0; j < N; ++j) {
                const float v = tail + (head - tail) * (float)j / (N - 1), sw = std::sin(v * 8.0f + ph - t * 6.0f) * std::sin(std::min(1.0f, v * 1.04f) * 3.14159265f) * off;
                p[j] = along(v); p[j].x += nx * sw; p[j].y += ny * sw;
            }
            Veil(dl, p, N, bs * (i == 0 ? 0.42f : 0.150f), i == 0 ? deep : i & 1 ? mid : pale, al * (i == 0 ? 0.78f : i & 1 ? 0.40f : 0.20f), 0.16f);
        }
        const ImVec2 hp = along(head);
        const float hot = al * (1.0f - XSmooth(0.72f, 0.98f, head));
        Bloom(dl, hp.x, hp.y, bs * 0.52f, deep, 0.62f * hot);
        Bloom(dl, hp.x, hp.y, bs * 0.24f, mid, 0.62f * hot);
        Bloom(dl, hp.x, hp.y, bs * 0.12f, pale, 0.60f * hot);
    }
    // 3. It goes round the monster once: a band that crosses in front of it, slips behind,
    // and climbs as it goes.
    const float s = t - kEquipIn;
    if (s > -0.06f) {
        // Taken in, it glows round the card and sinks.
        const float lit = XSmooth(-0.04f, 0.14f, s) * (1.0f - XSmooth(0.50f, kEquipDur - kEquipIn, s)), hit = std::exp(-std::max(0.0f, s) * 7.0f);
        const float bsq = std::min(1.0f, std::max(0.35f, bh / (bs * 1.46f)));
        dl->AddQuadFilled(e.b[0], e.b[1], e.b[2], e.b[3], XCol(deep[0], deep[1], deep[2], 0.09f * lit + 0.09f * hit));
        Bloom(dl, cb.x, cb.y, bs * 1.35f, deep, 0.20f * lit, bsq);
        Aura(dl, e.b, bs * (1.15f - 0.55f * XSmooth(0.45f, 1.0f, s)), deep, 1.05f * lit, t, e.seed + 5u, OneAll);
        Aura(dl, e.b, bs * 0.38f, mid, 0.70f * lit, t * 1.4f, e.seed + 8u, OneAll);
        Swell(dl, e.b, (s - 0.62f) / 0.40f, bs * 0.26f, bs * 0.05f, mid, 0.45f, e.seed);
        const float turn = 1.30f * (1.0f - std::pow(1.0f - std::min(1.0f, std::max(0.0f, (s + 0.06f) / 0.60f)), 1.8f)), follow = 1.30f * XSmooth(0.22f, 0.88f, s);
        const float al = 1.0f - XSmooth(0.52f, 0.86f, s), rx = bw * 0.5f + bs * 0.15f, ry = std::min(bh, bs * 1.2f) * 0.175f, half = std::min(bh, bs * 1.2f) * 0.125f;
        if (turn > follow + 0.005f && al > 0.0f) {
            const int N = 54, K = 7;
            static const float across[K] = { -1.0f, -0.58f, -0.24f, 0.0f, 0.24f, 0.58f, 1.0f }, soft[K] = { 0.0f, 0.24f, 0.74f, 1.0f, 0.74f, 0.24f, 0.0f };
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            // The band itself is laid over the art, not added to it, or a pale card would
            // swallow it; then its glow, and the bright middle of it.
            for (int L = 0; L < 3; ++L) {
                zonefx::Additive(dl, L != 0);
                dl->PrimReserve((N - 1) * (K - 1) * 6, N * K);
                const unsigned int v0 = dl->_VtxCurrentIdx;
                auto ring = [&](float a) {
                    const float an = 1.5707963f + 6.2831853f * a;                      // in at the front
                    return ImVec2(cb.x - rx * std::cos(an), cb.y + bh * (0.30f - 0.42f * a) + ry * std::sin(an)); };
                for (int i = 0; i < N; ++i) {
                    const float f = (float)i / (N - 1), a = follow + (turn - follow) * f, sn = std::sin(1.5707963f + 6.2831853f * a), front = 0.5f + 0.5f * sn;
                    // Across the way it runs, and narrower where it comes round the side:
                    // any wider than the bend is round and it would fold over itself.
                    const ImVec2 o = ring(a), o0 = ring(a - 0.004f), o1 = ring(a + 0.004f);
                    const float tx = o1.x - o0.x, ty = o1.y - o0.y, tl = std::max(0.001f, std::sqrt(tx * tx + ty * ty)), wx = -ty / tl, wy = tx / tl;
                    const float wd = half * (0.30f + 0.70f * XSmooth(0.10f, 0.85f, std::fabs(sn))) * (0.62f + 0.38f * front) * (L == 0 ? 1.0f : L == 1 ? 1.55f : 0.42f) * (0.35f + 0.65f * XSmooth(0.0f, 0.30f, f));
                    const float tip = XSmooth(0.0f, 0.42f, f) * (1.0f - XSmooth(0.80f, 1.0f, f)), gr = 0.80f + 0.34f * XNoise(a * 9.0f, t * 2.0f, e.seed);
                    for (int j = 0; j < K; ++j) {
                        const ImVec2 p(o.x + wx * wd * across[j], o.y + wy * wd * across[j]);
                        float in = 0.0f;
                        InQuad(e.b, p, in);
                        const float hid = XSmooth(-0.03f * bs, 0.03f * bs, in) * (1.0f - XSmooth(-0.16f, 0.16f, sn));    // behind the card
                        const float k = al * tip * gr * soft[j] * (0.46f + 0.54f * front) * (1.0f - hid);
                        const float* c = L == 0 ? mid : L == 1 ? deep : pale;
                        dl->PrimWriteVtx(p, uv, XCol(c[0], c[1], c[2], std::min(1.0f, k * (L == 0 ? 0.88f : L == 1 ? 0.40f : 0.46f))));
                    }
                }
                for (int i = 0; i + 1 < N; ++i)
                    for (int j = 0; j + 1 < K; ++j) {
                        const unsigned int a = v0 + (unsigned)(i * K + j), b = a + K;
                        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
                        dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)b);
                    }
            }
        }
    }
    zonefx::Additive(dl, false);
}

// ── The barrier over a card that cannot be destroyed ─────────────────────────
// A dome of glass plates standing on the card's border: a real one, with a height,
// seen at the table's own angle. The plates catch the light where the dome turns away
// from the eye, which leaves the card itself clear. They lock into place from the
// table up, and a blow drives them in and lights them, spreading out from where it
// landed. When the protection ends they come loose from the top down.
struct XWard {
    uint32_t key, code, seed; ImVec2 q[4]; int frame;
    float t, bt, ef;                 // age; how much of it is against battle, against effects
    int   want_b, want_e;
    float tilt;                      // how foreshortened the table is: 1 from straight above
    bool  lying;                     // the card is on its side: q[0] is its top right corner
    float hit; int kind; bool above; // the blow: seconds since, -1 = none
    float gone;                      // coming apart, 0..1
    float since, crack; int hold;    // seconds since it last took a blow; breaking after one, -1 = not; frames it must wait for one
    std::vector<ImVec2> pos; std::vector<ImU32> col;   // as last worked out: the shell, its light on the table, the plates
    std::vector<unsigned char> show;                   // which plates have anything to show
    float made; bool fine; ImVec2 seen[4];   // when, on which grid, and where the card was
    std::vector<ImVec2> bit; std::vector<ImU32> bitc; std::vector<uint16_t> biti;      // the pieces of a broken one
};
// The dome's shape on a unit scale, the same for every card, on two grids: a plain
// one at rest and a finer one while light runs over it.
struct XDome {
    int nu, nv;
    std::vector<float> x, y, z, nx, ny, foot, s2, c2;
    XDome(int u, int v) : nu(u), nv(v) {
        for (int j = 0; j <= v; ++j) {
            const float th = 1.5707963f * (float)j / v, rho = std::cos(th), h = std::sin(th);
            const float n = 2.0f + 2.4f * (1.0f - h) * (1.0f - h);      // squared off at the card, round at the top
            z.push_back(h);
            for (int i = 0; i <= u; ++i) {
                const float an = 6.2831853f * (float)i / u, c = std::cos(an), k = std::sin(an), ac = std::fabs(c), as = std::fabs(k);
                const float r = std::pow(std::pow(ac, n) + std::pow(as, n), -1.0f / n);
                x.push_back(c * r * rho); y.push_back(k * r * rho);
                nx.push_back(std::copysign(std::pow(ac * r, n - 1.0f), c) * rho); ny.push_back(std::copysign(std::pow(as * r, n - 1.0f), k) * rho);
            }
        }
        for (int i = 0; i <= u; ++i) {
            const float an = 6.2831853f * (float)i / u, c = std::cos(an), k = std::sin(an);
            foot.push_back(std::pow(std::pow(std::fabs(c), 4.4f) + std::pow(std::fabs(k), 4.4f), -1.0f / 4.4f));
            c2.push_back(c); s2.push_back(k);
        }
    }
};
// The plates: the cells of a ball divided up evenly, its upper half, laid on the
// dome's shape. Each is rings of points closing on its middle.
struct XPlates {
    static constexpr int kRings = 4;
    struct Pt { float x, y, z, nx, ny; };
    struct Plate { int first, n; float dx, dy, dz, own; };      // which way it faces from the middle of the ball
    std::vector<Pt> pt; std::vector<Plate> plate;
    struct V3 { float x, y, z; };
    static V3 Unit(V3 v) { const float k = 1.0f / std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); return { v.x * k, v.y * k, v.z * k }; }
    static V3 Mix(V3 a, V3 b, float t) { return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t }; }
    static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
    static Pt OnDome(V3 d) {                                    // the same squared-off dome as XDome
        const float h = std::min(1.0f, std::max(0.0f, d.z)), rho = std::sqrt(std::max(0.0f, 1.0f - h * h)), an = std::atan2(d.y, d.x);
        const float n = 2.0f + 2.4f * (1.0f - h) * (1.0f - h), c = std::cos(an), k = std::sin(an), ac = std::fabs(c), as = std::fabs(k);
        const float r = std::pow(std::pow(ac, n) + std::pow(as, n), -1.0f / n);
        return { c * r * rho, k * r * rho, h, std::copysign(std::pow(ac * r, n - 1.0f), c) * rho, std::copysign(std::pow(as * r, n - 1.0f), k) * rho };
    }
    XPlates() {
        const float g = 1.6180340f;
        const V3 V[12] = { { -1, g, 0 }, { 1, g, 0 }, { -1, -g, 0 }, { 1, -g, 0 }, { 0, -1, g }, { 0, 1, g }, { 0, -1, -g }, { 0, 1, -g }, { g, 0, -1 }, { g, 0, 1 }, { -g, 0, -1 }, { -g, 0, 1 } };
        static const int F[20][3] = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 },
                                      { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } };
        const int N = 3;
        std::vector<V3> P; std::vector<std::array<int, 3>> T;
        // Turned so that a six-sided one closes the top.
        const V3 up = Unit(Mix(V[11], V[5], 2.0f / 3.0f)), ax = Unit(Cross({ 0.0f, 1.0f, 0.01f }, up)), ay = Cross(up, ax);
        auto add = [&](V3 v) {
            v = Unit(v); v = { Dot(ax, v), Dot(ay, v), Dot(up, v) };
            for (size_t i = 0; i < P.size(); ++i) if (Dot(P[i], v) > 0.9999f) return (int)i;
            P.push_back(v); return (int)P.size() - 1;
        };
        for (const auto& f : F) {
            int id[N + 1][N + 1] = {};
            for (int i = 0; i <= N; ++i) for (int j = 0; i + j <= N; ++j) {
                const V3 a = V[f[0]], b = V[f[1]], c = V[f[2]]; const float u = (float)i / N, w = (float)j / N, o = 1.0f - u - w;
                id[i][j] = add({ a.x * o + b.x * u + c.x * w, a.y * o + b.y * u + c.y * w, a.z * o + b.z * u + c.z * w });
            }
            for (int i = 0; i < N; ++i) for (int j = 0; i + j < N; ++j) {
                T.push_back({ id[i][j], id[i + 1][j], id[i][j + 1] });
                if (i + j < N - 1) T.push_back({ id[i + 1][j], id[i + 1][j + 1], id[i][j + 1] });
            }
        }
        static const float at[kRings] = { 0.965f, 0.90f, 0.74f, 0.50f };
        for (size_t k = 0; k < P.size(); ++k) {
            const V3 p = P[k], u = Unit(Cross(p, { 0.3f, 0.9f, 0.1f })), v = Cross(p, u);
            std::vector<std::pair<float, V3>> c;                // its corners, in order round it
            for (const auto& t : T)
                if (t[0] == (int)k || t[1] == (int)k || t[2] == (int)k) {
                    const V3 a = P[t[0]], b = P[t[1]], d = P[t[2]], m = Unit({ a.x + b.x + d.x, a.y + b.y + d.y, a.z + b.z + d.z });
                    c.push_back({ std::atan2(Dot(m, v), Dot(m, u)), m });
                }
            std::sort(c.begin(), c.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            std::vector<V3> cut, rim;                           // cut off level with the table
            for (size_t i = 0; i < c.size(); ++i) {
                const V3 a = c[i].second, b = c[(i + 1) % c.size()].second;
                if (a.z >= 0.0f) cut.push_back(a);
                if ((a.z >= 0.0f) != (b.z >= 0.0f)) cut.push_back(Unit(Mix(a, b, a.z / (a.z - b.z))));
            }
            if (cut.size() < 3) continue;
            V3 mid{ 0, 0, 0 };
            for (size_t i = 0; i < cut.size(); ++i) {           // twice as many points as corners, to follow the curve
                rim.push_back(cut[i]); rim.push_back(Unit(Mix(cut[i], cut[(i + 1) % cut.size()], 0.5f)));
            }
            for (const V3& r : rim) { mid.x += r.x; mid.y += r.y; mid.z += r.z; }
            mid = Unit(mid);
            plate.push_back({ (int)pt.size(), (int)rim.size(), mid.x, mid.y, mid.z, XHash((int)k, 5, 911u) });
            for (float s : at) for (const V3& r : rim) pt.push_back(OnDome(Unit(Mix(mid, r, s))));
            pt.push_back(OnDome(mid));
        }
    }
};
static std::vector<XWard> g_wards;
static constexpr float kWardRise = 0.62f, kWardHit = 1.10f;

bool WardOn(uint32_t key) {
    for (const XWard& w : g_wards) if (w.key == key) return true;
    return false;
}
static float WardWant(int v) { return v == 2 ? 1.0f : v == 1 ? 0.66f : 0.0f; }
void WardSee(const Ward& s, const ImVec2 q[4]) {
    const int now = ImGui::GetFrameCount();
    XWard* w = nullptr;
    for (XWard& e : g_wards) if (e.key == s.key) { w = &e; break; }
    if (w && !w->code) w->code = s.code;                       // only a blow so far
    if (w && w->code != s.code) { g_wards.erase(g_wards.begin() + (w - g_wards.data())); w = nullptr; }
    if (!w) {
        if (!s.battle && !s.effects) return;
        XWard n{};
        n.key = s.key; n.code = s.code; n.seed = s.key * 2654435761u + 77u; n.hit = n.crack = -1.0f; n.since = 99.0f; n.tilt = 1.0f;
        n.t = s.quiet ? 9.0f : 0.0f; n.bt = WardWant(s.battle); n.ef = WardWant(s.effects);
        g_wards.push_back(n);
        w = &g_wards.back();
    }
    w->want_b = s.battle; w->want_e = s.effects; w->frame = now;
    for (int i = 0; i < 4; ++i) w->q[i] = q[i];
    w->lying = s.lying;
    if (s.flat) {
        const float qw = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f, qh = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
        if (qw > 4.0f) w->tilt = std::min(1.0f, std::max(0.35f, qh / qw * (s.lying ? 1.457f : 0.686f)));
    }
}
void WardSave(uint32_t key, int kind, bool from_above) {
    for (XWard& w : g_wards)
        if (w.key == key) { w.hit = w.since = w.gone = 0.0f; w.kind = kind; w.above = from_above; return; }
    XWard n{};                                                 // protection it was given only for this moment
    n.key = key; n.seed = key * 2654435761u + 77u; n.t = 9.0f; n.tilt = 1.0f; n.kind = kind; n.above = from_above; n.frame = -1; n.since = 99.0f; n.crack = -1.0f;
    g_wards.push_back(n);
}
void WardHold(uint32_t key) {                                  // its blow is still on the way
    for (XWard& w : g_wards) if (w.key == key) w.hold = 3;
}

static void DrawWard(ImDrawList* dl, XWard& w) {
    static const float gold[3][3]   = { { 206.0f, 116.0f, 22.0f }, { 255.0f, 188.0f, 84.0f }, { 255.0f, 236.0f, 194.0f } };
    static const float violet[3][3] = { { 98.0f, 44.0f, 214.0f }, { 160.0f, 108.0f, 255.0f }, { 226.0f, 210.0f, 255.0f } };
    const ImVec2* q = w.q;
    float qw = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f, qh = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
    // Turning, it stands askew on the table: measured along its own sides then, and lit by
    // the way its faces really look. The glass itself is fixed to the card, whichever way that lies.
    float tc = 1.0f, ts = 0.0f;
    if (const float ex = q[1].x - q[0].x, ey = (q[1].y - q[0].y) / w.tilt, el = std::sqrt(ex * ex + ey * ey); el > 1.0f && std::fabs(ey) > 0.01f * el) {
        const float dx = q[3].x - q[0].x, dy = (q[3].y - q[0].y) / w.tilt;
        tc = ex / el; ts = ey / el; qw = el; qh = std::sqrt(dx * dx + dy * dy) * w.tilt;
    }
    auto seated = [&](float& x, float& y) { if (w.lying) { const float t = x; x = y; y = -t; } };      // from the card's own sides to q's
    if (qw < 4.0f || qh < 4.0f) return;
    const float now = (float)ImGui::GetTime();
    bool moved = w.pos.empty();                                // never while it stands still
    for (int i = 0; i < 4; ++i) { moved |= std::fabs(w.seen[i].x - q[i].x) + std::fabs(w.seen[i].y - q[i].y) > 0.02f; }
    if (moved) for (int i = 0; i < 4; ++i) w.seen[i] = q[i];
    // In card widths, lying down as it does: half its size across and deep, and a height.
    const float side = std::min(qw, qh / w.tilt), pad = side * 0.120f;
    // It gives a little under the blow and swells back out.
    const float give = w.hit < 0.0f ? 0.0f : std::sin(std::min(1.0f, w.hit / 0.42f) * 6.2831853f) * std::exp(-w.hit * 5.0f) * side * 0.040f;
    const float A = qw * 0.5f + pad - give, B = qh / w.tilt * 0.5f + pad - give, H = side * 0.64f - give * 2.0f;
    const float sinE = w.tilt, cosE = std::sqrt(std::max(0.0f, 1.0f - sinE * sinE));
    const float blow = w.hit < 0.0f ? 0.0f : XSmooth(0.0f, 0.045f, w.hit) * std::exp(-std::max(0.0f, w.hit - 0.06f) * 3.6f) * (1.0f - XSmooth(kWardHit * 0.7f, kWardHit, w.hit));
    const float fresh = w.t < 3.0f ? XSmooth(0.0f, 0.12f, w.t) * (1.0f - XSmooth(kWardRise * 0.75f, kWardRise + 0.55f, w.t)) : 0.0f;
    const float amt = std::max(std::max(w.bt, w.ef), blow), stay = (1.0f - XSmooth(0.25f, 0.95f, w.gone)) * (w.crack < 0.0f ? 1.0f : 1.0f - XSmooth(0.16f, 0.62f, w.crack));
    if (amt < 0.01f || w.gone >= 1.0f) return;
    const float breath = 0.90f + 0.10f * std::sin(now * 1.35f + (float)(w.seed & 63u));
    // Which colour where: one of them, or both turning slowly into each other round it.
    const float both = std::min(w.bt, w.ef) / std::max(0.01f, std::max(w.bt, w.ef)), base = w.bt + w.ef > 0.01f ? w.ef / (w.bt + w.ef) : 0.5f;
    const float struck = w.kind == 2 ? 1.0f : 0.0f, turn = now * 0.22f;
    // The blow lands on the shell here (unit vector: across, down the table, up).
    float hx = 0.18f, hy = 0.0f, hz = 0.98f;
    if (w.kind == 1) { hx = 0.0f; hy = w.above ? -0.80f : 0.80f; hz = 0.60f; }
    { const float t = hx; hx = t * tc + hy * ts; hy = -t * ts + hy * tc; }
    const float ring = w.hit < 0.0f ? 9.0f : 0.06f + 1.02f * (1.0f - std::exp(-w.hit * 5.2f));

    const bool broken = w.crack >= 0.0f, busy = fresh > 0.0f || blow > 0.0f || w.gone > 0.0f || broken;
    static const XDome g(44, 11);
    static const XPlates pl;
    static float edge[257], skin[257];                         // the light by how far a face is turned to the eye
    if (skin[0] == 0.0f)
        for (int i = 0; i <= 256; ++i) {
            const float m = (float)i / 256.0f;
            edge[i] = (0.13f + 0.92f * std::pow(1.0f - m, 1.2f)) * 0.78f * XSmooth(0.0f, 0.20f, m);      // lets go over the last pixels of its outline, or that goes round in steps
            skin[i] = (0.24f * std::pow(1.0f - m, 2.2f) + 0.02f) * XSmooth(0.0f, 0.26f, m) + 1e-6f;
        }
    const int NU = g.nu, NV = g.nv, shell = (NU + 1) * (NV + 1), kFoot = 7, plates = shell + (NU + 1) * kFoot;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    auto place = [&](float x, float y, float z) {              // widths across, down the table, up off it
        ImVec2 p = FxQuadUV(q, 0.5f + x / qw, 0.5f + y * sinE / qh);
        p.y -= z * cosE;
        return p;
    };
    const float to_struck = std::min(1.0f, blow * 1.6f) * (w.bt + w.ef > 0.01f ? 0.88f : 1.0f);
    auto which = [&](float c, float s) {                       // 0 = gold, 1 = violet, on the side (c, s) of it
        if (w.lying) { const float t = c; c = -s; s = t; }
        float v = base;
        if (both > 0.0f) {
            const float more = turn + 1.6f * (XNoise(c * 1.4f + 7.0f, s * 1.4f + 3.0f + turn, w.seed) - 0.5f);
            const float an = 0.5f + 0.5f * (2.0f * s * c * std::cos(more) + (c * c - s * s) * std::sin(more));    // sin(2 * angle + more)
            v += (XSmooth(0.30f, 0.80f, an) - base) * both;
        }
        return v + (struck - v) * to_struck;
    };
    struct Rgb { float r, g, b; };
    const float weak = 1.0f - XSmooth(0.66f, 0.95f, amt);       // a faint one keeps to its deep colour, or it would only look grey
    auto tint = [&](float v, float heat, float hot) {
        heat *= 1.0f - 0.45f * weak; hot *= 1.0f - 0.9f * weak;
        float c[3];
        for (int k = 0; k < 3; ++k) {
            const float lo = gold[0][k] + (violet[0][k] - gold[0][k]) * v, md = gold[1][k] + (violet[1][k] - gold[1][k]) * v, hi = gold[2][k] + (violet[2][k] - gold[2][k]) * v;
            const float m = lo + (md - lo) * std::min(1.0f, heat);
            c[k] = m + (hi - m) * std::min(1.0f, hot);
        }
        return Rgb{ c[0], c[1], c[2] };
    };
    auto from_blow = [&](float x, float y, float z) {          // how far round the shell from where it was struck
        const float dot = (x * hx + y * hy + z * hz) / std::sqrt(x * x + y * y + z * z + 1e-6f);
        return std::acos(std::min(1.0f, std::max(-1.0f, dot))) / 2.2f;
    };
    auto facing = [&](float x, float y, float z, float& nx, float& ny, float& nz) {   // its outward direction, and how much of it is toward the eye
        nx = x / A; ny = y / B; nz = z / H;
        const float l = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz + 1e-12f);
        nx *= l; ny *= l; nz *= l;
        return std::min(1.0f, std::max(0.0f, (nx * ts + ny * tc) * cosE + nz * sinE));
    };
    auto sided = [&](float nx, float ny) { return 0.70f + 0.70f * std::max(0.0f, -0.42f * (nx * tc - ny * ts) - 0.66f * (nx * ts + ny * tc) + 0.18f); };   // lit from the far left: it has a round side
    // At rest it hardly stirs, so it is only worked out afresh thirty times a second.
    const float shade = (0.10f + 0.10f * fresh) * std::max(w.bt, w.ef) * stay + 0.46f * blow;
    static float D[45 * 12];
    const bool again = busy || w.fine || w.pos.empty() || moved || now - w.made > 0.033f || now < w.made;
    if (again) {
        w.made = now; w.fine = busy;
        w.pos.resize((size_t)plates + pl.pt.size()); w.col.resize(w.pos.size()); w.show.assign(pl.plate.size(), 0);
        ImVec2* P = w.pos.data(); ImU32* L = w.col.data();
        // The skin the plates are set in: faint, but it holds the outline together.
        for (int i = 0; i <= NU; ++i) {
            const float v = which(g.c2[i], g.s2[i]);
            for (int j = 0; j <= NV; ++j) {
                const int at = j * (NU + 1) + i;
                const float x = g.x[at], y = g.y[at], z = g.z[j];
                float nx, ny, nz;
                const float m = facing(g.nx[at], g.ny[at], z, nx, ny, nz), up = w.t < 3.0f ? XSmooth(0.0f, 0.30f, w.t / kWardRise * 1.30f - z) : 1.0f;
                float a = skin[(int)(m * 256.0f)] * sided(nx, ny) * amt * breath, k = 0.0f;
                if (blow > 0.0f) {
                    const float far = from_blow(x, y, z), e = (far - ring) / (far > ring ? 0.10f : 0.26f);
                    k = std::exp(-e * e) * blow;
                    a += 0.10f * k * XSmooth(0.0f, 0.26f, m);
                }
                a *= up * stay;
                P[at] = place(x * A, y * B, z * H);
                const Rgb c = tint(v, 0.4f + 0.6f * (1.0f - m) + k, 0.25f * (1.0f - m) * (1.0f - m));
                L[at] = a < 0.002f ? 0u : XCol(c.r, c.g, c.b, std::min(0.92f, a));
            }
        }
        // Where it stands on the table: a firm foot, and a little light round it.
        static const float off[kFoot] = { -0.130f, -0.055f, -0.016f, 0.016f, 0.055f, 0.140f, 0.290f };
        static const float sh[kFoot]  = { 0.0f, 0.26f, 0.92f, 0.88f, 0.38f, 0.12f, 0.0f };
        const float foot = ((0.26f * breath + 0.26f * fresh) * std::max(w.bt, w.ef) * stay + 0.50f * blow) * XSmooth(0.0f, 0.12f, w.t);
        const float grow = 1.0f + 0.55f * blow;
        for (int i = 0; i <= NU; ++i) {
            const float c = g.c2[i], s = g.s2[i], r = g.foot[i], v = which(c, s);
            for (int j = 0; j < kFoot; ++j) {
                const float o = off[j] * side * (off[j] > 0.0f ? grow : 1.0f);
                const Rgb t = tint(v, 0.30f + 0.60f * sh[j], 0.35f * sh[j] * sh[j]);
                P[shell + j * (NU + 1) + i] = place(c * r * A + c * o, s * r * B + s * o, 0.0f);
                L[shell + j * (NU + 1) + i] = XCol(t.r, t.g, t.b, std::min(0.92f, sh[j] * foot));
            }
        }
        // The plates.
        w.bit.clear(); w.bitc.clear(); w.biti.clear();
        static const float al[XPlates::kRings + 1] = { 0.0f, 1.0f, 0.50f, 0.20f, 0.10f };
        for (size_t n = 0; n < pl.plate.size(); ++n) {
            XPlates::Plate e = pl.plate[n];
            seated(e.dx, e.dy);
            float seat = 1.0f, out = 0.0f, lit = 0.0f, hit = 0.0f, here = 1.0f;
            if (w.t < 3.0f) {                                  // drawn in and locked, from the table up
                const float s = w.t - 0.36f * e.dz - 0.09f * e.own, u = s / 0.21f;
                if (u <= 0.0f) continue;
                seat = XSmooth(0.0f, 1.0f, u); out = 0.17f * (1.0f - seat);
                lit = XSmooth(0.4f, 1.0f, u) * std::exp(-std::max(0.0f, s - 0.17f) * 6.5f) * std::max(w.bt, w.ef);
            }
            if (w.gone > 0.0f) {                               // and let go, from the top down
                const float u = XSmooth(0.0f, 0.42f, w.gone - 0.40f * (1.0f - e.dz) - 0.16f * e.own);
                here = 1.0f - u; out += 0.20f * u; lit += 1.5f * u * (1.0f - u) * std::max(w.bt, w.ef);
                if (here <= 0.0f) continue;
            }
            if (blow > 0.0f) {                                 // driven in as the blow runs out past it
                const float far = from_blow(e.dx, e.dy, e.dz), k = (far - ring) / (far > ring ? 0.10f : 0.26f);
                hit = std::exp(-k * k) * blow + std::exp(-far * far * 9.0f) * blow * std::exp(-w.hit * 5.0f);
                out -= 0.055f * hit;
            }
            // Broken: the cracks run out from the blow, and then the pieces drop away.
            float split = 0.0f, flash = 0.0f, drop = 0.0f;
            if (broken) {
                const float far = from_blow(e.dx, e.dy, e.dz), s = w.crack - 0.27f * far - 0.05f * e.own;
                if (s > 0.0f) {
                    split = XSmooth(0.0f, 0.09f, s); flash = std::exp(-s * 7.0f);
                    drop = std::min(1.0f, std::max(0.0f, (w.crack - 0.40f - 0.20f * far - 0.26f * e.own) / 0.58f));
                    here = 1.0f - XSmooth(0.25f, 1.0f, drop); out += 0.035f * split + 0.10f * drop;
                    if (here <= 0.0f) continue;
                }
            }
            const float len = std::sqrt(e.dx * e.dx + e.dy * e.dy) + 1e-4f, v = which(e.dx / len, e.dy / len);
            // Each has a density of its own, and it drifts.
            const float glass = (0.46f + 0.56f * e.own + 0.62f * XNoise(e.own * 37.0f + now * 0.22f, (float)n * 0.37f, w.seed)) * amt * seat * here;
            Rgb c[XPlates::kRings + 1];
            for (int k = 0; k <= XPlates::kRings; ++k) c[k] = tint(v, 0.45f + 0.50f * al[k] + hit, 0.22f * al[k] * al[k] + (0.16f + 0.24f * al[k]) * hit + 0.30f * al[k] * lit);
            const int all = e.n * XPlates::kRings + 1;
            bool any = false;
            for (int k = 0; k < all; ++k) {
                XPlates::Pt p = pl.pt[(size_t)(e.first + k)];
                seated(p.x, p.y); seated(p.nx, p.ny);
                const int r = k / e.n;
                float nx, ny, nz;
                const float m = facing(p.nx, p.ny, p.z, nx, ny, nz), o = out * side;
                float a = al[r] * edge[(int)(m * 256.0f)] * sided(nx, ny) * glass;
                if (lit > 0.0f || hit > 0.0f) a += (al[r] * (0.62f * lit + 0.78f * hit) + (r ? 0.07f * lit + 0.12f * hit : 0.0f)) * here * XSmooth(0.0f, 0.20f, m);
                P[plates + e.first + k] = place(p.x * A + nx * o, p.y * B + ny * o, std::max(0.0f, p.z * H + nz * o));
                L[plates + e.first + k] = XCol(c[r].r, c[r].g, c[r].b, std::min(0.92f, a));
                any |= a > 0.004f;
            }
            if (split > 0.0f && any) {                         // three pieces of each plate, round a point off its middle
                any = false;
                const int R = XPlates::kRings, turn0 = (int)(e.own * 97.0f) % e.n;
                const ImVec2 *F = P + plates + e.first, mid = F[all - 1];
                const ImU32* Lc = L + plates + e.first;
                for (int s = 0; s < 3; ++s) {
                    const int i0 = turn0 + e.n * s / 3, m = turn0 + e.n * (s + 1) / 3 - i0;
                    if (m < 1) continue;
                    const float own = XHash((int)n, s, 401u);
                    ImVec2 ctr((mid.x + F[i0 % e.n].x + F[(i0 + m) % e.n].x) / 3.0f, (mid.y + F[i0 % e.n].y + F[(i0 + m) % e.n].y) / 3.0f);
                    float wx = ctr.x - mid.x, wy = ctr.y - mid.y; const float wl = std::sqrt(wx * wx + wy * wy) + 0.01f;
                    const float gap = side * (0.020f * split + 0.085f * drop), an = (own - 0.5f) * 2.2f * drop, cs = std::cos(an), sn = std::sin(an), sc = 1.0f - 0.35f * drop;
                    const float ox = wx / wl * gap, oy = wy / wl * gap + side * (0.46f + 0.30f * own) * drop * drop * (0.35f + 0.65f * cosE);
                    const size_t first = w.bit.size();
                    auto put = [&](const ImVec2& p, ImU32 base, bool edge) {
                        const float dx = (p.x - ctr.x) * sc, dy = (p.y - ctr.y) * sc;
                        w.bit.push_back(ImVec2(ctr.x + ox + dx * cs - dy * sn, ctr.y + oy + dx * sn + dy * cs));
                        const float a0 = (float)(base >> IM_COL32_A_SHIFT) / 255.0f, a = std::min(0.95f, (std::min(a0, 0.34f + 0.30f * flash) + (edge ? 0.34f * flash + 0.12f * amt : 0.15f * amt + 0.10f * flash) * (0.4f + 0.6f * split)) * here);
                        const Rgb t = tint(v, edge ? 1.0f : 0.8f, edge ? 0.25f + 0.65f * flash : 0.20f);
                        w.bitc.push_back(XCol(t.r, t.g, t.b, a));
                    };
                    for (int r = 0; r < R; ++r) for (int i = 0; i <= m; ++i) { const int k = r * e.n + (i0 + i) % e.n; put(F[k], Lc[k], i == 0 || i == m); }
                    put(mid, Lc[all - 1], true);
                    for (int r = 0; r < R; ++r) for (int i = 0; i < m; ++i) {
                        const uint16_t k = (uint16_t)(first + (size_t)(r * (m + 1) + i)), d = (uint16_t)(k + m + 1), z = (uint16_t)(first + (size_t)(R * (m + 1)));
                        if (r == R - 1) { const uint16_t t[3] = { k, (uint16_t)(k + 1), z }; w.biti.insert(w.biti.end(), t, t + 3); }
                        else            { const uint16_t t[6] = { k, (uint16_t)(k + 1), (uint16_t)(d + 1), k, (uint16_t)(d + 1), d }; w.biti.insert(w.biti.end(), t, t + 6); }
                    }
                }
            }
            w.show[n] = any;
        }
    }
    unsigned int b = 0;
    auto weave = [&](unsigned int v0, int rows) {
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < NU; ++i) {
                const unsigned int k = v0 + (unsigned)(j * (NU + 1) + i), m = k + NU + 1;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    };
    // First a little shade, so its colour holds over pale artwork, and then its light.
    if (shade > 0.01f) {
        for (int j = 0; j <= NV; ++j) for (int i = 0; i <= NU; ++i) {
            const int at = j * (NU + 1) + i;
            float nx, ny, nz;
            const float m = facing(g.nx[at], g.ny[at], g.z[j], nx, ny, nz), up = w.t < 3.0f ? XSmooth(0.0f, 0.30f, w.t / kWardRise * 1.30f - g.z[j]) : 1.0f;
            D[at] = shade * up * XSmooth(0.0f, 0.30f, m);
        }
        dl->PrimReserve(NU * NV * 6, shell);
        b = dl->_VtxCurrentIdx;
        for (int k = 0; k < shell; ++k) dl->PrimWriteVtx(w.pos[k], uv, XCol(10.0f, 6.0f, 20.0f, D[k]));
        weave(b, NV);
    }
    zonefx::Additive(dl, true);
    dl->PrimReserve(NU * NV * 6 + NU * (kFoot - 1) * 6, plates);
    b = dl->_VtxCurrentIdx;
    for (int k = 0; k < plates; ++k) dl->PrimWriteVtx(w.pos[k], uv, w.col[k]);
    weave(b, NV); weave(b + (unsigned)shell, kFoot - 1);
    for (size_t n = 0; n < pl.plate.size(); ++n) {
        if (!w.show[n]) continue;                              // turned away, or not there yet
        const XPlates::Plate& e = pl.plate[n];
        const int all = e.n * XPlates::kRings + 1, f = plates + e.first;
        dl->PrimReserve(e.n * (XPlates::kRings - 1) * 6 + e.n * 3, all);
        b = dl->_VtxCurrentIdx;
        for (int k = 0; k < all; ++k) dl->PrimWriteVtx(w.pos[f + k], uv, w.col[f + k]);
        for (int r = 0; r < XPlates::kRings; ++r)
            for (int i = 0; i < e.n; ++i) {
                const unsigned int k = b + (unsigned)(r * e.n + i), k1 = b + (unsigned)(r * e.n + (i + 1) % e.n);
                if (r == XPlates::kRings - 1) {
                    dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)k1); dl->PrimWriteIdx((ImDrawIdx)(b + (unsigned)all - 1));
                } else {
                    dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)k1); dl->PrimWriteIdx((ImDrawIdx)(k1 + e.n));
                    dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k1 + e.n)); dl->PrimWriteIdx((ImDrawIdx)(k + e.n));
                }
            }
    }
    if (broken && !w.bit.empty()) {
        dl->PrimReserve((int)w.biti.size(), (int)w.bit.size());
        b = dl->_VtxCurrentIdx;
        for (size_t k = 0; k < w.bit.size(); ++k) dl->PrimWriteVtx(w.bit[k], uv, w.bitc[k]);
        for (uint16_t k : w.biti) dl->PrimWriteIdx((ImDrawIdx)(b + k));
    }
    // The blow itself.
    if (blow > 0.0f) {
        const float k = blow * std::exp(-w.hit * 6.0f);
        const float (*c)[3] = w.kind == 2 ? violet : gold;
        const ImVec2 p = place(hx * A, hy * B, hz * H);
        const float over = w.kind == 2 ? 0.30f : 0.80f;                                // from above it would cover the artwork
        Bloom(dl, p.x, p.y, side * 0.62f, c[1], 0.36f * k * over);
        Bloom(dl, p.x, p.y, side * 0.24f, c[2], 0.42f * k * over);
    }
    zonefx::Additive(dl, false);
}
static void WardStep(float dt) {
    const int frame = ImGui::GetFrameCount();
    for (size_t i = 0; i < g_wards.size(); ) {
        XWard& w = g_wards[i];
        if (w.frame >= 0) w.t += dt;
        if (w.hit >= 0.0f) { w.hit += dt; if (w.hit >= kWardHit) w.hit = -1.0f; }
        w.since += dt;
        if (w.hold > 0) --w.hold;
        const bool lifted = !w.want_b && !w.want_e && w.code && !w.hold;
        auto ease = [&](float& v, int want) {                  // spent in the saving: it holds until the blow has passed
            const float to = WardWant(want);
            if (to < v && w.hit >= 0.0f && w.hit < 0.30f) return;
            v = to > v ? std::min(to, v + dt * 3.4f) : std::max(to, v - dt * 1.9f);
        };
        // Spent on that blow: it breaks. Lifted some other way: it keeps its colour while
        // the plates come away.
        if (w.crack >= 0.0f && !lifted) { w.crack = -1.0f; w.t = 0.0f; }          // given again
        if (lifted && w.crack < 0.0f && w.gone <= 0.0f && w.since > 0.13f && w.since < 2.5f) w.crack = 0.0f;
        if (w.crack >= 0.0f) { if ((w.crack += dt) >= 1.36f) w.gone = 1.0f; }
        else if (lifted && (w.hit < 0.0f || w.hit > 0.45f)) w.gone = std::min(1.0f, w.gone + dt / 0.80f);
        else if (w.want_b || w.want_e) w.gone = std::max(0.0f, w.gone - dt * 5.0f);
        if (w.gone >= 1.0f) w.bt = w.ef = 0.0f;
        else if (w.crack < 0.0f && (w.want_b || w.want_e)) { ease(w.bt, w.want_b); ease(w.ef, w.want_e); }
        const bool lost = w.frame >= 0 ? w.frame < frame - 2 : w.hit < 0.0f || w.hit > 0.25f;
        if (lost || (w.bt <= 0.0f && w.ef <= 0.0f && w.hit < 0.0f)) { g_wards.erase(g_wards.begin() + (long)i); continue; }
        ++i;
    }
}
void WardRide(ImDrawList* dl, uint32_t key, const ImVec2 q[4]) {
    for (XWard& w : g_wards) {
        if (w.key != key) continue;
        int tl = 0;                                            // the corner nearest the screen's top left comes first
        for (int i = 1; i < 4; ++i) if (q[i].x + q[i].y < q[tl].x + q[tl].y) tl = i;
        for (int i = 0; i < 4; ++i) w.q[i] = q[(tl + i) & 3];
        w.frame = ImGui::GetFrameCount();
        DrawWard(dl, w);
        return;
    }
}

// Light lying on the table under a card, with no edge of its own: full in the middle,
// gone `reach` pixels past the card. lean = more of it toward one side (-1..1 along u).
static void Pool(ImDrawList* dl, const ImVec2 q[4], float reach, const float c[3], float al, float lean = 0.0f) {
    if (al < 0.004f) return;
    const int N = 16, W = N + 1;
    const float wx = q[1].x - q[0].x, wy = q[1].y - q[0].y, hx = q[3].x - q[0].x, hy = q[3].y - q[0].y;
    const float ex = reach / std::max(1.0f, std::sqrt(wx * wx + wy * wy)), ey = reach / std::max(1.0f, std::sqrt(hx * hx + hy * hy)), in = 0.30f;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * N * 6, W * W);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int j = 0; j <= N; ++j)
        for (int i = 0; i <= N; ++i) {
            const float u = -ex + (1.0f + 2.0f * ex) * (float)i / N, v = -ey + (1.0f + 2.0f * ey) * (float)j / N;
            const float du = std::max(0.0f, (std::fabs(u - 0.5f) - 0.5f + in) / (ex + in)), dv = std::max(0.0f, (std::fabs(v - 0.5f) - 0.5f + in) / (ey + in));
            const float d2 = du * du + dv * dv, a = d2 >= 1.0f ? 0.0f : std::exp(-d2 * 2.6f) * (1.0f - d2) * std::max(0.0f, 1.0f + lean * (u - 0.5f) * 2.0f);
            dl->PrimWriteVtx(FxQuadUV(q, u, v), uv, XCol(c[0], c[1], c[2], std::min(1.0f, a * al)));
        }
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const unsigned int k = b + (unsigned)(j * W + i), m = k + W;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}

// ── Turned face-up ───────────────────────────────────────────────────────────
static const float kGoldDeep[3] = { 206.0f, 116.0f, 22.0f }, kGoldMid[3] = { 255.0f, 188.0f, 84.0f }, kGoldPale[3] = { 255.0f, 236.0f, 194.0f };
static constexpr float kFlipOff = 0.05f, kFlipFlat = 0.75f;     // leaves the table / is flat again above it
// How far round it is, 0..pi. An even turn: the edge-on moment must be seen, not skipped.
static float FlipTurn(const FlipView& v) {
    if (v.turn >= 0.0f) return std::min(1.0f, v.turn) * 3.14159265f;
    const float s = std::min(1.0f, std::max(0.0f, (v.u - kFlipOff) / (kFlipFlat - kFlipOff)));
    return (0.72f * s * s * (3.0f - 2.0f * s) + 0.28f * s * s * s * (s * (6.0f * s - 15.0f) + 10.0f)) * 3.14159265f;
}
float QuadTilt(const ImVec2 q[4]) {
    const float w = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f, h = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
    return w > 1.0f ? std::min(1.0f, std::max(0.45f, h / (w * 1.457f))) : 1.0f;
}
bool FlipUnder(ImDrawList* dl, const FlipView& v, ImVec2 out[4]) {
    const ImVec2* q = v.q;
    const bool quiet = v.turn >= 0.0f;
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    const ImVec2 W((q[1].x - q[0].x + q[2].x - q[3].x) * 0.5f, (q[1].y - q[0].y + q[2].y - q[3].y) * 0.5f);
    const float side = std::sqrt(W.x * W.x + W.y * W.y / (v.tilt * v.tilt)), up = std::sqrt(std::max(0.0f, 1.0f - v.tilt * v.tilt));
    const float turn = FlipTurn(v);
    const bool over = turn > 1.5707963f;                       // past upright; which face shows is another matter (below)
    const float cs = std::cos(turn), sn = std::sin(turn), stand = std::fabs(sn);
    // It swings up on one side and over: its low side stays near the table, and at the end it drops.
    const float set = XSmooth(kFlipFlat - 0.04f, kFlipLand, v.u);
    // A Flip Summon is hauled up high, hangs there a moment, and comes down with all its weight.
    const float fall = v.heavy ? std::pow(std::min(1.0f, std::max(0.0f, (v.u - 0.66f) / (kFlipLand - 0.66f))), 2.6f) : set * set;
    const float air = side * (quiet ? v.air : (v.heavy ? 0.40f * XSmooth(0.0f, 0.46f, v.u) : 0.12f * XSmooth(0.0f, 0.30f, v.u)) * (1.0f - fall));
    const float mid = air + side * 0.5f * stand;
    const float after = quiet ? 0.0f : v.u - kFlipLand, give = after > 0.0f ? (v.heavy ? -0.055f : -0.022f) * std::sin(std::min(1.0f, after / 0.16f) * 3.14159265f) : 0.0f;
    for (int k = 0; k < 4; ++k) {
        const float su = (k == 1 || k == 2) ? 1.0f : -1.0f;
        const float z = mid + su * sn * side * 0.5f, big = (1.0f + give) * (1.0f + (0.15f + 0.13f * v.tilt) * z / side);
        const ImVec2 m((q[k].x + q[k ^ 1].x) * 0.5f, (q[k].y + q[k ^ 1].y) * 0.5f);               // the middle of its own top or bottom edge
        const ImVec2 p(m.x + (q[k].x - m.x) * cs, m.y + (q[k].y - m.y) * cs);
        out[k] = ImVec2(c.x + (p.x - c.x) * big, c.y + (p.y - c.y) * big - z * up);
    }
    // Seen at a slant it is not edge-on when it stands upright: the face that shows is the
    // one turned to the viewer, which is the way round its corners run on the screen.
    auto way = [](const ImVec2* p) { return (p[2].x - p[0].x) * (p[3].y - p[1].y) - (p[2].y - p[0].y) * (p[3].x - p[1].x); };
    const bool front = way(out) * way(q) < 0.0f;
    if (front) { std::swap(out[0], out[1]); std::swap(out[3], out[2]); }
    if (quiet) { if (v.alpha > 0.5f) LiftShadow(dl, q, side * (0.55f * v.air + 0.09f * stand)); return front; }
    // Its shadow lies under it, thrown off to the side as it stands up.
    LiftShadow(dl, q, side * (0.06f * XSmooth(0.0f, 0.22f, v.u) * (1.0f - set) + 0.07f * stand));
    // The light it was lying on. It gets out wherever the card has come away from the
    // table, so it follows the raised side round.
    const float lit = XSmooth(kFlipOff, 0.32f, v.u) * (1.0f - XSmooth(kFlipFlat - 0.16f, 0.97f, v.u));
    if (lit > 0.004f) {
        const float open = over ? 1.0f - XSmooth(0.0f, 1.0f, 1.0f - stand) * 0.35f : 1.0f, t = (float)ImGui::GetTime();
        const float to = over ? -1.0f : 1.0f, lean = to * (0.35f + 0.65f * stand);
        const float sq = std::min(1.0f, std::max(0.35f, v.tilt));
        const ImVec2 o(c.x + W.x * 0.20f * lean, c.y + W.y * 0.20f * lean);
        zonefx::Additive(dl, true);
        Pool(dl, q, side * 0.85f, kGoldDeep, 0.46f * lit, 0.45f * lean);
        Pool(dl, q, side * 0.38f, kGoldMid, 0.17f * lit * open, 0.55f * lean);
        Bloom(dl, o.x, o.y, side * 1.30f, kGoldDeep, 0.28f * lit, sq);
        Bloom(dl, o.x, o.y, side * 0.80f, kGoldMid, 0.13f * lit, sq);
        Bloom(dl, o.x, o.y, side * 0.40f, kGoldPale, 0.13f * lit * stand, sq);
        // Broad soft shafts fanning out through the gap.
        const float wl = std::max(0.01f, std::sqrt(W.x * W.x + W.y * W.y)), ax = W.x / wl * to, ay = W.y / wl * to;
        const ImVec2 H((q[3].x - q[0].x) * 0.5f, (q[3].y - q[0].y) * 0.5f);
        for (int i = 0; i < 5; ++i) {
            const float f = (float)i / 4.0f * 2.0f - 1.0f, sway = 0.07f * std::sin(t * 1.7f + (float)i * 2.1f);
            const float len = side * (0.95f + 0.30f * XHash(i, 2, v.seed)) * (0.45f + 0.55f * stand);
            ImVec2 p[8];
            for (int j = 0; j < 8; ++j) {                      // bright end first at the card
                const float d = 1.0f - (float)j / 7.0f, fan = f * (0.62f + 0.75f * d) + sway * d;
                p[j] = ImVec2(c.x + ax * (side * 0.10f + len * d) + H.x * fan, c.y + ay * (side * 0.10f + len * d) + H.y * fan - side * 0.22f * up * d * stand);
            }
            Veil(dl, p, 8, side * 0.22f, i & 1 ? kGoldMid : kGoldPale, (i & 1 ? 0.21f : 0.13f) * lit * (0.25f + 0.75f * stand) * (0.7f + 0.3f * std::sin(t * 2.3f + (float)i)), 0.36f);
        }
        // And round the card itself, which stands dark against it.
        if (stand > 0.05f) Aura(dl, out, side * 0.42f, kGoldMid, 0.52f * lit * stand, t * 1.4f, v.seed + 9u, OneAll);
        zonefx::Additive(dl, false);
    }
    return front;
}
void FlipCard(ImDrawList* dl, ImTextureID tex, const FlipView& v, const ImVec2 out[4], bool front, bool flip180, ImTextureID under, float back_a) {
    static constexpr int NU = 14, NV = 20, NN = (NU + 1) * (NV + 1);          // flat: enough for the corners' perspective and the soft light
    static ImVec2 P[NN]; static ImU32 col[NN];
    static const ImVec2 up[4] = { ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1) }, down[4] = { ImVec2(1, 1), ImVec2(0, 1), ImVec2(0, 0), ImVec2(1, 0) };
    const bool quiet = v.turn >= 0.0f;
    const float turn = FlipTurn(v), stand = std::sin(turn);
    // Going up it turns away from the lamp and darkens; coming over it faces the light.
    const float dim = 1.0f - (front ? 0.34f : 0.46f) * stand, warmth = quiet ? 0.0f : 1.0f;
    const float warm = front && !quiet ? 1.0f - XSmooth(kFlipFlat - 0.10f, 0.98f, v.u) : 0.0f;
    const ImU32 face = XCol(255.0f * dim, 255.0f * (dim - 0.05f * stand * warmth), 255.0f * (dim - 0.10f * stand * warmth), v.alpha);
    for (int j = 0; j <= NV; ++j)
        for (int i = 0; i <= NU; ++i) P[j * (NU + 1) + i] = FxQuadUV(out, (float)i / NU, (float)j / NV);
    // Its own thickness. The far face lies straight behind the near one: under it while it
    // is flat, beside it as it stands, so edge-on it is a sheet of card and never a line.
    const ImVec2 W((v.q[1].x - v.q[0].x + v.q[2].x - v.q[3].x) * 0.5f, (v.q[1].y - v.q[0].y + v.q[2].y - v.q[3].y) * 0.5f);
    const ImVec2 H((v.q[3].x - v.q[0].x + v.q[2].x - v.q[1].x) * 0.5f, (v.q[3].y - v.q[0].y + v.q[2].y - v.q[1].y) * 0.5f);
    const float wl = std::max(1.0f, std::sqrt(W.x * W.x + W.y * W.y)), thick = ui::CardThick(std::max(wl, std::sqrt(H.x * H.x + H.y * H.y))) * (1.0f + 0.7f * stand);
    const float away = (front ? -1.0f : 1.0f) * thick;
    if (tex) ui::CardEdge(dl, tex, front && flip180 ? down : up, out, ImVec2(W.x / wl * stand * away, W.y / wl * stand * away + std::cos(turn) * away), face);
    const float solid = quiet ? XSmooth(0.0f, 0.45f, stand) : XSmooth(0.0f, 0.24f, v.u);
    if (!front && under && solid < 1.0f) {                     // your own Set card, seen through its back while it lies there
        const float a = back_a + (1.0f - back_a) * solid;
        for (ImU32& c : col) c = face;
        dl->PushTexture(under); XEmit<NU, NV>(dl, P, col, true, flip180); dl->PopTexture();
        for (ImU32& c : col) c = FxAlpha(face, a);
    }
    else for (ImU32& c : col) c = face;
    if (tex) {
        dl->PushTexture(tex); XEmit<NU, NV>(dl, P, col, true, front && flip180); dl->PopTexture();
        ui::CardRim(dl, tex, out, front && flip180 ? down : up, face);
    }
    else dl->AddQuadFilled(out[0], out[1], out[2], out[3], IM_COL32(26, 18, 38, 255));
    if (quiet || (warm <= 0.004f && stand <= 0.02f)) return;
    // What the light leaves on it: along the side nearest the table, and fading off its face.
    zonefx::Additive(dl, true);
    for (int j = 0; j <= NV; ++j)
        for (int i = 0; i <= NU; ++i) {
            const float x = (float)i / NU, low = front ? x : 1.0f - x;       // 1 = the side still down
            const float a = 0.22f * warm * (0.45f + 0.55f * (1.0f - low)) + 0.34f * stand * std::exp(-low * 5.0f) * (front ? 1.0f : 0.45f);
            col[j * (NU + 1) + i] = a < 0.004f ? 0 : XCol(255.0f, 204.0f, 118.0f, a);
        }
    XEmit<NU, NV>(dl, P, col, false, false);
    zonefx::Additive(dl, false);
}

// ── Out of the Graveyard ─────────────────────────────────────────────────────
// Bone white with a little blue in it. The light has its own clock: it wells up before
// the card shows and sinks back once it has gone.
static const float kSoulDeep[3] = { 84.0f, 100.0f, 126.0f }, kSoulMid[3] = { 178.0f, 192.0f, 210.0f }, kSoulPale[3] = { 244.0f, 246.0f, 250.0f };
void WellOpen(const ImVec2 q[4], float climb, float wait, uint32_t seed) {
    for (XWell& e : g_wells)
        if (std::fabs(e.q[0].x - q[0].x) + std::fabs(e.q[0].y - q[0].y) < 6.0f && e.t < e.end) { e.end = std::max(e.end, e.t + wait + climb); return; }
    if (g_wells.size() >= 8) g_wells.erase(g_wells.begin());
    XWell w;
    for (int i = 0; i < 4; ++i) w.q[i] = q[i];
    w.t = -wait; w.climb = climb; w.end = climb; w.seed = seed;
    g_wells.push_back(w);
}
// A round patch in rings: at(angle, r) is where a point of it lies, col(angle, r) its light.
template <class At, class Col>
static void Disc(ImDrawList* dl, int spokes, int rings, At at, Col col) {
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(spokes * rings * 6, spokes * (rings + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i < spokes; ++i) {
        const float a = 6.2831853f * (float)i / (float)spokes;
        for (int k = 0; k <= rings; ++k) { const float r = (float)k / (float)rings; dl->PrimWriteVtx(at(a, r), uv, col(a, r)); }
    }
    for (int i = 0; i < spokes; ++i)
        for (int k = 0; k < rings; ++k) {
            const unsigned int p = b + (unsigned)(i * (rings + 1) + k), n = b + (unsigned)(((i + 1) % spokes) * (rings + 1) + k);
            dl->PrimWriteIdx((ImDrawIdx)p); dl->PrimWriteIdx((ImDrawIdx)(p + 1)); dl->PrimWriteIdx((ImDrawIdx)(n + 1));
            dl->PrimWriteIdx((ImDrawIdx)p); dl->PrimWriteIdx((ImDrawIdx)(n + 1)); dl->PrimWriteIdx((ImDrawIdx)n);
        }
}
// Noise that meets itself on the way round.
static inline float Round(float a, float freq, float f, uint32_t seed) { return XNoise(7.0f + freq * std::cos(a) + f, 7.0f + freq * std::sin(a) + f * 0.6f, seed); }
// The mouth of the grave: a hole in the pile, lying on the table a little below its middle.
struct XMouth { ImVec2 c; float a, b; };
static XMouth MouthOf(const ImVec2 q[4], float open) {
    const float w = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f, h = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
    return { FxQuadUV(q, 0.5f, 0.60f), w * 0.70f * (0.35f + 0.65f * open), h * 0.235f * open };
}
static float MouthRim(const XMouth& m, float x) {              // how far down its near edge is at x
    const float k = (x - m.c.x) / std::max(1.0f, m.a);
    return m.c.y + m.b * std::sqrt(std::max(0.0f, 1.0f - k * k));
}
void DrawWells(ImDrawList* dl, float dt) {
    for (size_t i = 0; i < g_wells.size(); ) {
        XWell& e = g_wells[i];
        e.t += dt;
        const float end = e.end + 0.46f;
        if (e.t >= end) { g_wells.erase(g_wells.begin() + (long)i); continue; }
        ++i;
        if (e.t <= 0.0f) continue;
        const ImVec2* q = e.q;
        const float w = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f, h = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
        const float t = e.t, shut = XSmooth(e.end - e.climb * 0.12f, end, t), open = XSmooth(0.0f, e.climb * 0.30f, t) * (1.0f - shut);
        const float lit = XSmooth(0.0f, e.climb * 0.34f, t) * std::pow(1.0f - shut, 1.4f), up = XSmooth(e.climb * 0.10f, e.climb * 0.80f, t);
        const XMouth m = MouthOf(q, open);
        // The cold light of it on the table round about.
        zonefx::Additive(dl, true);
        Bloom(dl, m.c.x, m.c.y, w * 1.35f, kSoulDeep, 0.34f * lit, 0.52f);
        zonefx::Additive(dl, false);
        // The hole: its edge is worn, and it goes down into black.
        const float spin = t * 0.55f;
        auto edge = [&](float a) { return 0.90f + 0.20f * Round(a, 1.7f, spin * 0.3f, e.seed); };
        Disc(dl, 72, 12, [&](float a, float r) { const float k = r * 1.16f * edge(a); return ImVec2(m.c.x + std::cos(a) * m.a * k, m.c.y + std::sin(a) * m.b * k); },
             [&](float, float r) { const float d = 1.0f - XSmooth(0.70f, 1.0f, r); return XCol(3.0f + 12.0f * r, 4.0f + 14.0f * r, 8.0f + 20.0f * r, 0.99f * d * std::min(1.0f, open * 2.2f)); });
        // Light far down, and what turns slowly round its sides.
        zonefx::Additive(dl, true);
        Disc(dl, 72, 14, [&](float a, float r) { const float k = r * 1.30f * edge(a); return ImVec2(m.c.x + std::cos(a) * m.a * k, m.c.y + std::sin(a) * m.b * k); },
             [&](float a, float r) {
                const float n = Round(a + spin + r * 2.2f, 2.6f, t * 0.35f, e.seed + 5u), wall = (r - 0.66f) / 0.17f, in = std::exp(-r * r * 9.0f);
                const float g = lit * (std::exp(-wall * wall) * (0.16f + 0.95f * n * n) * 0.60f + 0.10f * in), pale = std::min(1.0f, n * n * 1.1f);
                return XCol(kSoulDeep[0] + (kSoulMid[0] - kSoulDeep[0]) * pale, kSoulDeep[1] + (kSoulMid[1] - kSoulDeep[1]) * pale, kSoulDeep[2] + (kSoulMid[2] - kSoulDeep[2]) * pale, std::min(1.0f, g) * (1.0f - XSmooth(0.86f, 1.0f, r))); });
        // It stands up out of the hole behind the card, broad and soft, thinning as it climbs.
        const ImVec2 slot[4] = { ImVec2(m.c.x - m.a * 0.86f, m.c.y), ImVec2(m.c.x + m.a * 0.86f, m.c.y), q[2], q[3] };
        Curtain(dl, slot, true, h * 0.14f, h * 1.60f * up, 0.10f, kSoulDeep, 0.40f * lit, t * 0.8f, e.seed);
        Curtain(dl, slot, true, h * 0.10f, h * 1.10f * up, -0.10f, kSoulMid, 0.13f * lit, t * 1.1f, e.seed + 7u);
        for (int s = 0; s < 4; ++s) {                          // and silk drawn up with it, winding
            ImVec2 p[18];
            const float reach = h * (1.00f + 0.62f * XHash(s, 1, e.seed)) * up, ph = 1.9f * (float)s + 0.7f, lane = 0.30f * ((float)s - 1.5f);
            for (int j = 0; j < 18; ++j) {                     // faded end at the top
                const float f = 1.0f - (float)j / 17.0f;
                p[j] = ImVec2(m.c.x + w * (lane + (0.08f + 0.12f * f) * std::sin(f * 3.4f - t * 2.6f + ph)), m.c.y - reach * f);
            }
            Veil(dl, p, 18, w * 0.18f, s & 1 ? kSoulPale : kSoulMid, (s & 1 ? 0.13f : 0.22f) * lit, 0.18f);
        }
        zonefx::Additive(dl, false);
        // Fog spills over the edge and rolls off across the pile.
        const float roll = XSmooth(0.0f, e.climb * 0.8f, t);
        Disc(dl, 72, 12, [&](float a, float r) { const float k = 0.62f + (0.30f + 0.62f * roll) * r * (0.75f + 0.5f * Round(a, 2.1f, -t * 0.4f, e.seed + 9u)); return ImVec2(m.c.x + std::cos(a) * w * 0.70f * k, m.c.y + std::sin(a) * std::max(m.b, h * 0.10f) * 1.05f * k); },
             [&](float a, float r) {
                const float n = 0.6f * Round(a - spin * 0.6f, 3.2f, r * 1.6f - t * 0.9f, e.seed + 11u) + 0.4f * Round(a, 8.0f, r * 3.6f - t * 1.4f, e.seed + 12u);
                return XCol(120.0f + 70.0f * n, 132.0f + 72.0f * n, 154.0f + 70.0f * n, 0.44f * lit * XSmooth(0.0f, 0.34f, r) * (1.0f - XSmooth(0.45f, 1.0f, r)) * XSmooth(0.30f, 0.72f, n) * (0.55f + 0.45f * roll)); });
    }
}
// The card itself comes up out of the hole on its feet: the near edge hides what is still down
// there, fog lies along that edge, and grave dirt runs off it. Clear of it, it tips over to lie
// as cards lie, and flies. q = where it lies on the pile, up = how far over that it ends.
void RiseUp(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float u, float up, uint32_t seed) {
    static ImVec2 P[kXN]; static ImU32 col[kXN], hot[kXN];
    const float s = std::min(1.0f, std::max(0.0f, u)), w = std::max(std::fabs(q[1].x - q[0].x), std::fabs(q[2].x - q[3].x));
    const float h = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
    if (s <= 0.14f) return;
    const XMouth m = MouthOf(q, 1.0f);
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    // Slow while it works itself free, then up in one pull, easing to a stop.
    const float x = (s - 0.14f) / 0.86f, e = 0.22f * XSmooth(0.0f, 0.42f, x) + 0.78f * XSmooth(0.26f, 1.0f, x);
    const float stand = std::min(1.30f, std::max(1.0f, w * 1.44f / std::max(1.0f, h))), tall = stand + (1.0f - stand) * XSmooth(0.62f, 1.0f, x);
    const float from = (m.c.y + m.b * 1.12f) - (c.y - h * 0.5f * stand), off = from - (from + up) * e;       // it starts wholly inside
    const float strain = w * 0.010f * std::sin(s * 70.0f) * (1.0f - XSmooth(0.20f, 0.46f, x)) * XSmooth(0.0f, 0.06f, x);
    const float cold = 1.0f - XSmooth(0.40f, 0.96f, x), free_ = XSmooth(0.80f, 0.93f, x);
    ImVec2 k4[4];
    for (int i = 0; i < 4; ++i) k4[i] = ImVec2(q[i].x + strain, c.y + (q[i].y - c.y) * tall + off);
    const float under = m.c.y + m.b * 0.9f, low = std::max(k4[2].y, k4[3].y);
    DropShadow(dl, q, w * 0.02f, w * 0.05f, w * 0.16f, 0.34f * free_ * (1.0f - XSmooth(0.94f, 1.0f, x)));
    if (low < under + h * 0.30f) {                             // enough of it out for light round its sides
        zonefx::Additive(dl, true);
        Aura(dl, k4, w * 0.34f, kSoulMid, 0.42f * XSmooth(under + h * 0.30f, under, low) * (1.0f - XSmooth(0.80f, 1.0f, x)), s * 1.6f, seed, OneAll);
        zonefx::Additive(dl, false);
    }
    for (int j = 0; j <= kXV; ++j)
        for (int i = 0; i <= kXU; ++i) {
            const int k = j * (kXU + 1) + i;
            const ImVec2 p = FxQuadUV(k4, (float)i / kXU, (float)j / kXV);
            const float d = (MouthRim(m, p.x) - p.y) / h + 0.035f * (XNoise((float)i * 0.22f, s * 6.0f, seed) - 0.5f), a = std::max(free_, XSmooth(0.0f, 0.10f, d));
            // Dark where it is still down in it, cold above that, and its own colours last.
            const float deep = 0.30f + 0.70f * std::max(free_, XSmooth(0.02f, 0.62f, d));
            P[k] = p;
            col[k] = a < 0.004f ? 0 : XCol((255.0f - 108.0f * cold) * deep, (255.0f - 84.0f * cold) * deep, (255.0f - 50.0f * cold) * deep, a);
            const float g = a * (std::exp(-std::max(0.0f, d) * 6.5f) * 0.34f * (1.0f - free_) + 0.09f * cold);
            hot[k] = g < 0.004f ? 0 : XCol(176.0f, 202.0f, 236.0f, g);
        }
    if (tex) { dl->PushTexture(tex); XEmit(dl, P, col, true, flip180); dl->PopTexture(); }
    zonefx::Additive(dl, true);
    XEmit(dl, P, hot, false, false);
    zonefx::Additive(dl, false);
    // The fog along the near edge, in front of it, parting as it leaves.
    const float fog = XSmooth(0.0f, 0.16f, x) * (1.0f - XSmooth(0.74f, 1.0f, x));
    if (fog > 0.01f) {
        const float t = (float)ImGui::GetTime();
        for (int i = 0; i < 15; ++i) {
            const float f = ((float)i + 0.5f) / 15.0f, n = XHash(i, 3, seed), a = 3.14159265f * f, sway = 0.10f * std::sin(t * (1.1f + n) + 5.0f * n);
            const ImVec2 at(m.c.x + std::cos(a) * m.a * (0.94f + 0.10f * n) + w * sway, m.c.y + std::sin(a) * m.b * (0.86f + 0.24f * n) + h * 0.02f);
            FxSoft(dl, at.x, at.y, w * (0.15f + 0.10f * n), FxAlpha(n < 0.5f ? IM_COL32(168, 182, 206, 255) : IM_COL32(112, 124, 150, 255), (0.17f + 0.13f * n) * fog));
        }
        zonefx::Additive(dl, true);
        ImVec2 lip[14]; float hw[14], al[14];
        for (int i = 0; i < 14; ++i) { const float a = 3.14159265f * (float)i / 13.0f; lip[i] = ImVec2(m.c.x + std::cos(a) * m.a, m.c.y + std::sin(a) * m.b); hw[i] = h * 0.055f; al[i] = 0.34f * fog * std::pow(std::max(0.0f, std::sin(a)), 0.7f); }
        Band(dl, lip, hw, al, 14, kSoulMid);
        zonefx::Additive(dl, false);
    }
    // Dirt off its edges, while it is breaking out.
    static float owed = 0.0f;
    if (x > 0.05f && x < 0.72f) owed += std::min(ImGui::GetIO().DeltaTime, 0.05f) * 46.0f; else owed = 0.0f;
    while (owed >= 1.0f) {
        owed -= 1.0f;
        FxP* p = FxNew(); if (!p) break;
        const float along = SummonRand01(), sx = k4[0].x + (k4[1].x - k4[0].x) * along, top = std::min(k4[0].y, k4[1].y), rim = MouthRim(m, sx);
        if (top > rim - h * 0.04f) { p->x = sx; p->y = rim; } else { p->x = SummonRand01() < 0.6f ? (along < 0.5f ? k4[0].x : k4[1].x) : sx; p->y = top + (rim - top) * FxR(0.35f, 1.0f); }
        p->vx = FxR(-S(26.0f), S(26.0f)); p->vy = -FxR(S(6.0f), S(46.0f));
        p->drag = 0.9f; p->grav = S(330.0f); p->turb = FxR(-6.0f, 6.0f); p->life = FxR(0.26f, 0.50f); p->flags = kFxShard;
        p->r0 = FxR(S(0.8f), S(2.0f)); p->r1 = p->r0 * 0.7f; p->alpha = 0.85f;
        p->c0 = IM_COL32(122, 116, 118, 255); p->c1 = IM_COL32(76, 72, 78, 255); p->c2 = IM_COL32(38, 36, 44, 255);
    }
}

// ── Life points gained ───────────────────────────────────────────────────────
static const float kLifeDeep[3] = { 112.0f, 104.0f, 30.0f }, kLifeMid[3] = { 218.0f, 210.0f, 112.0f }, kLifePale[3] = { 255.0f, 250.0f, 222.0f };
void LifeFlow(float x, float y, ImVec2 mn, ImVec2 mx, float amount) {
    if (g_life.size() >= 6) g_life.erase(g_life.begin());
    XLife l;
    l.from = ImVec2(x, y); l.mn = mn; l.mx = mx; l.t = 0.0f;
    l.k = std::min(1.0f, 0.55f + 0.45f * std::sqrt(std::max(0.0f, amount) / 4000.0f));
    l.seed = (uint32_t)(SummonRand01() * 1.0e6f);
    g_life.push_back(l);
}
void DrawLife(ImDrawList* dl, float dt) {
    for (size_t n = 0; n < g_life.size(); ) {
        XLife& l = g_life[n];
        l.t += dt;
        const float t = l.t, end = kLifeFly + 1.05f;
        if (t >= end) { g_life.erase(g_life.begin() + (long)n); continue; }
        ++n;
        const float bw = l.mx.x - l.mn.x, bh = l.mx.y - l.mn.y, sz = bh * (2.1f + 0.9f * l.k);
        const ImVec2 to((l.mn.x + l.mx.x) * 0.5f, l.mx.y - bh * 0.25f);
        const float dx = to.x - l.from.x, dy = to.y - l.from.y, bow = (l.seed & 1u) ? 0.16f : -0.16f;
        auto along = [&](float v) {
            const float b = 4.0f * v * (1.0f - v) * bow;
            return ImVec2(l.from.x + dx * v - dy * b, l.from.y + dy * v + dx * b); };
        zonefx::Additive(dl, true);
        // It gathers where it came from, and goes as a loose braid.
        const float well = XSmooth(0.0f, 0.12f, t) * (1.0f - XSmooth(0.16f, 0.52f, t));
        Bloom(dl, l.from.x, l.from.y, sz * 1.7f, kLifeDeep, 0.70f * well * l.k, 0.70f);
        Bloom(dl, l.from.x, l.from.y, sz * 0.7f, kLifeMid, 0.55f * well * l.k, 0.70f);
        const float head = std::pow(XSmooth(0.02f, kLifeFly, t), 1.15f), tail = XSmooth(0.20f, kLifeFly + 0.34f, t);
        if (head > tail + 0.005f) {
            const float al = XSmooth(0.02f, 0.14f, t) * (1.0f - XSmooth(kLifeFly + 0.10f, kLifeFly + 0.34f, t)) * l.k;
            for (int i = 0; i < 5; ++i) {
                const int N = 26;
                ImVec2 p[N];
                const float ph = 1.257f * (float)i, off = i == 0 ? 0.0f : sz * 0.34f, dl2 = std::max(1.0f, std::sqrt(dx * dx + dy * dy)), nx = -dy / dl2, ny = dx / dl2;
                for (int j = 0; j < N; ++j) {
                    const float v = tail + (head - tail) * (float)j / (N - 1), sw = std::sin(v * 7.0f + ph - t * 5.0f) * std::sin(std::min(1.0f, v * 1.02f) * 3.14159265f) * off;
                    p[j] = along(v); p[j].x += nx * sw; p[j].y += ny * sw;
                }
                Veil(dl, p, N, sz * (i == 0 ? 0.95f : 0.30f), i == 0 ? kLifeDeep : i & 1 ? kLifeMid : kLifePale, al * (i == 0 ? 0.80f : i & 1 ? 0.42f : 0.24f), 0.14f);
            }
            const ImVec2 hp = along(head);
            const float hot = al * (1.0f - XSmooth(0.86f, 1.0f, head));
            Bloom(dl, hp.x, hp.y, sz * 1.15f, kLifeDeep, 0.62f * hot);
            Bloom(dl, hp.x, hp.y, sz * 0.52f, kLifeMid, 0.40f * hot);
            Bloom(dl, hp.x, hp.y, sz * 0.26f, kLifePale, 0.34f * hot);
        }
        // Taken in: it runs out along the bar both ways, and the bar glows and settles.
        const float s = t - kLifeFly;
        if (s > -0.05f) {
            const float in = XSmooth(-0.05f, 0.08f, s), run = 1.18f * (1.0f - std::exp(-std::max(0.0f, s) * 5.0f)), gone = 1.0f - XSmooth(0.35f, end - kLifeFly, s);
            const int N = 44;
            static const float up_[7] = { -0.95f, -0.42f, 0.0f, 0.5f, 1.0f, 1.42f, 1.95f }, soft[7] = { 0.0f, 0.13f, 0.55f, 0.80f, 0.55f, 0.13f, 0.0f };
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            dl->PrimReserve(N * 6 * 6, (N + 1) * 7);
            const unsigned int v0 = dl->_VtxCurrentIdx;
            for (int i = 0; i <= N; ++i) {
                const float x = -1.0f + 2.0f * (float)i / N, ax = std::fabs(x), e = (ax - run) / (ax > run ? 0.10f : 0.30f);
                const float edge = 1.0f - XSmooth(0.86f, 1.0f, ax), crest = std::exp(-e * e) * std::exp(-std::max(0.0f, s) * 2.4f), body = (1.0f - XSmooth(run - 0.12f, run + 0.12f, ax)) * 0.34f;
                const float a = in * gone * edge * l.k * (0.62f * crest + body * (0.75f + 0.5f * XNoise(x * 5.0f + 9.0f, t * 1.8f, l.seed)));
                for (int j = 0; j < 7; ++j) {
                    const float hot = crest * soft[j];
                    dl->PrimWriteVtx(ImVec2(to.x + x * bw * 0.5f, l.mn.y + bh * up_[j]), uv,
                                     XCol(kLifeMid[0] + (kLifePale[0] - kLifeMid[0]) * hot, kLifeMid[1] + (kLifePale[1] - kLifeMid[1]) * hot, kLifeMid[2] + (kLifePale[2] - kLifeMid[2]) * hot, a * soft[j]));
                }
            }
            for (int i = 0; i < N; ++i)
                for (int j = 0; j < 6; ++j) {
                    const unsigned int a = v0 + (unsigned)(i * 7 + j), b = a + 7;
                    dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(b + 1));
                    dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(b + 1)); dl->PrimWriteIdx((ImDrawIdx)b);
                }
            Bloom(dl, to.x, to.y, bh * 3.4f, kLifeMid, 0.42f * in * std::exp(-std::max(0.0f, s) * 6.0f) * l.k, 0.55f);
        }
        zonefx::Additive(dl, false);
    }
}

// ── How a card stands: unaffected by effects, or held down ───────────────────
// Unaffected: nothing on the table reaches it. It hovers a little above its zone, over
// a pool of soft pale light.
// Held: a chain wound round it, over its face and away under its edges, red where it
// may not attack and violet where its effects may not be used.
struct XChain {
    float on, off;                   // seconds since it went on, and since it came off (-1 = still on)
    bool  broke;                     // it came off by breaking
    float cross;                     // 1 = the other lock is on too: one turn of each, crossing in the middle
};
struct XStand {
    uint32_t key, code, seed; ImVec2 q[4]; int frame; float tilt;
    int   want; float im, t, out;    // the hover: asked for, how much of it, its age, how far gone
    int   told;                      // the frame its zone last spoke for it
    XChain chain[2];                 // [0] attacks, [1] effects
    float turn, land;                // mid-turn between Attack and Defense: how far (kFlat = not), and how long since it came round
};
static std::vector<XStand> g_stands;
static constexpr float kFlat = -9.0f;                    // XStand::turn, when it is not turning
static constexpr float kChainRun = 0.36f, kChainOff = 0.62f, kHoverOut = 0.50f;
static constexpr float kStrain = 0.10f, kChainSnap = 1.20f;      // a chain that breaks: pulled to its limit, and the last of its links gone

// A card lying on the table, in widths across, down the table and up off it.
struct XTable {
    const ImVec2* q; float qw, qh, w, d, sinE, cosE;
    XTable(const ImVec2* c, float tilt) : q(c) {
        qw = (std::fabs(c[1].x - c[0].x) + std::fabs(c[2].x - c[3].x)) * 0.5f;
        qh = (std::fabs(c[3].y - c[0].y) + std::fabs(c[2].y - c[1].y)) * 0.5f;
        sinE = tilt; cosE = std::sqrt(std::max(0.0f, 1.0f - tilt * tilt)); w = qw; d = qh / tilt;
    }
    ImVec2 At(float x, float y, float z) const {
        ImVec2 p = FxQuadUV(q, 0.5f + x / qw, 0.5f + y * sinE / qh);
        p.y -= z * cosE;
        return p;
    }
};
static void Grid(ImDrawList* dl, const ImVec2* P, const ImU32* C, int across, int down) {   // (across + 1) x (down + 1) points
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(across * down * 6, (across + 1) * (down + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int k = 0; k < (across + 1) * (down + 1); ++k) dl->PrimWriteVtx(P[k], uv, C[k]);
    for (int j = 0; j < down; ++j)
        for (int i = 0; i < across; ++i) {
            const unsigned int k = b + (unsigned)(j * (across + 1) + i), m = k + (unsigned)across + 1;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}
bool StandOn(uint32_t key) {
    for (const XStand& s : g_stands) if (s.key == key) return true;
    return false;
}
void StandSee(const Stand& s, const ImVec2 q[4]) {
    XStand* w = nullptr;
    for (XStand& e : g_stands) if (e.key == s.key) { w = &e; break; }
    if (w && w->code != s.code) { g_stands.erase(g_stands.begin() + (w - g_stands.data())); w = nullptr; }
    if (!w) {
        if (!s.unaffected && !s.no_attack && !s.no_effects) return;
        XStand n{};
        n.key = s.key; n.code = s.code; n.seed = s.key * 2654435761u + 31u; n.tilt = 1.0f; n.turn = kFlat; n.land = 9.0f;
        for (XChain& c : n.chain) c.on = c.off = -9.0f;
        g_stands.push_back(std::move(n));
        w = &g_stands.back();
    }
    w->frame = w->told = ImGui::GetFrameCount();
    for (int i = 0; i < 4; ++i) w->q[i] = q[i];
    w->turn = s.turn;
    if (s.unaffected && !w->want && w->im <= 0.0f) { w->t = s.quiet ? 9.0f : 0.0f; w->out = 0.0f; }
    if (s.unaffected) w->im = std::max(w->im, 0.001f);
    w->want = s.unaffected;
    const bool held[2] = { s.no_attack, s.no_effects };
    bool other = false;
    for (int k = 0; k < 2; ++k) {
        XChain& c = w->chain[k];
        const bool is = c.on > -8.0f && c.off < 0.0f;
        if (held[k] && !is) { c.on = s.quiet ? 9.0f : other ? -0.14f : 0.0f; c.off = -1.0f; c.cross = held[0] && held[1] ? 1.0f : 0.0f; other = true; }
        else if (!held[k] && is) { c.off = 0.0f; c.broke = settings::CardAnimOn(settings::CardAnim::LockBreak) && c.on > kChainRun; }
    }
    if (s.flat) {
        const float qw = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.5f, qh = (std::fabs(q[3].y - q[0].y) + std::fabs(q[2].y - q[1].y)) * 0.5f;
        if (qw > 4.0f) w->tilt = std::min(1.0f, std::max(0.35f, qh / qw * (s.lying ? 1.457f : 0.686f)));
    }
}
// Turning between Attack and Defense, the card drags its chains round with it until they
// slip: 0 = they still lie across it one way, 1 = across it the other.
static float Slip(const XStand& w) { return w.turn <= kFlat ? 0.0f : XSmooth(0.24f, 0.80f, w.turn); }
static void StandStep(float dt) {
    const int frame = ImGui::GetFrameCount();
    for (size_t i = 0; i < g_stands.size(); ) {
        XStand& w = g_stands[i];
        w.t += dt;
        if (const float sl = Slip(w); w.turn > kFlat && sl > 0.02f && sl < 0.98f) w.land = 0.0f;
        else w.land += dt;
        if (w.im > 0.0f) {
            const float to = w.want == 2 ? 1.0f : 0.62f;
            if (w.want) { w.out = std::max(0.0f, w.out - dt * 4.0f); w.im = w.im < to ? std::min(to, w.im + dt * 4.0f) : std::max(to, w.im - dt * 1.6f); }
            else if ((w.out += dt / kHoverOut) >= 1.0f) w.im = w.out = 0.0f;
        }
        bool any = w.im > 0.0f;
        const bool both = w.chain[0].on > -8.0f && w.chain[0].off < 0.0f && w.chain[1].on > -8.0f && w.chain[1].off < 0.0f;
        for (XChain& c : w.chain) {
            if (c.off < 0.0f) c.cross = both ? std::min(1.0f, c.cross + dt * 3.6f) : std::max(0.0f, c.cross - dt * 3.6f);
            if (c.on > -8.0f) c.on += dt;
            if (c.off >= 0.0f && (c.off += dt) >= (c.broke ? kChainSnap : kChainOff)) { c.on = c.off = -9.0f; }
            any |= c.on > -8.0f;
        }
        if (w.frame < frame - 2 || !any) { g_stands.erase(g_stands.begin() + (long)i); continue; }
        ++i;
    }
}
// How far up it is, 0..1: it lifts off softly, breathes there, and settles back.
static float HoverAt(const XStand& w) {
    if (w.im <= 0.0f) return 0.0f;
    const float up = XSmooth(0.0f, 0.55f, w.t) + (w.t < 1.4f ? 0.16f * std::sin(XSmooth(0.30f, 1.40f, w.t) * 3.14159265f) : 0.0f);
    return w.im * up * (1.0f - XSmooth(0.0f, 1.0f, w.out)) * (1.0f + 0.13f * std::sin((float)ImGui::GetTime() * 1.35f + (float)(w.seed & 63u) * 0.1f));
}
void StandUnder(ImDrawList* dl, uint32_t key, const ImVec2 rest[4], const ImVec2 now[4], float lit) {
    for (const XStand& w : g_stands) {
        if (w.key != key) continue;
        const float up = HoverAt(w) * lit;
        if (up <= 0.004f || w.told < ImGui::GetFrameCount() - 1) return;
        auto len = [&](const ImVec2& a, const ImVec2& b) { const float x = b.x - a.x, y = (b.y - a.y) / w.tilt; return std::sqrt(x * x + y * y); };
        const float side = std::min(len(rest[0], rest[1]), len(rest[0], rest[3]));      // the card's width, whichever way it is turned
        const float t = (float)ImGui::GetTime(), rise = w.t < 1.6f ? 1.0f + 0.55f * std::sin(XSmooth(0.0f, 1.6f, w.t) * 3.14159265f) : 1.0f;
        // The light: brightest just outside where the card would lie, and gone well before
        // the next zone.
        static const float at[12] = { -0.150f, -0.100f, -0.055f, -0.015f, 0.020f, 0.055f, 0.100f, 0.155f, 0.225f, 0.310f, 0.410f, 0.540f };
        static float wide[12]; static float near_[12]; static bool made = false;
        if (!made) {
            made = true;
            for (int i = 0; i < 12; ++i) {
                const float o = at[i], e = XSmooth(-0.20f, 0.0f, o) * 0.7f + 0.3f;
                wide[i] = (0.27f * std::exp(-std::max(0.0f, o - 0.02f) * std::max(0.0f, o - 0.02f) / (0.19f * 0.19f)) + 0.10f * std::exp(-o * o / (0.30f * 0.30f))) * e * (1.0f - XSmooth(0.30f, 0.54f, o));
                near_[i] = 0.17f * std::exp(-(o - 0.01f) * (o - 0.01f) / (0.085f * 0.085f));
            }
        }
        float r[12], a[12], b[12];
        for (int i = 0; i < 12; ++i) { r[i] = at[i] * side; a[i] = wide[i] * up * rise; b[i] = near_[i] * up * rise; }
        auto drift = [&](int i, int n) {
            const float an = 6.2831853f * (float)i / (float)n;
            return 0.70f + 0.60f * XNoise(4.0f + 1.3f * std::cos(an + t * 0.22f), 4.0f + 1.3f * std::sin(an + t * 0.22f) + t * 0.10f, w.seed); };
        zonefx::Additive(dl, true);
        Skirt(dl, rest, 7, r, a, 12, IM_COL32(158, 184, 240, 255), drift);
        Skirt(dl, rest, 7, r, b, 9, IM_COL32(226, 236, 255, 255), drift);
        zonefx::Additive(dl, false);
        // Its own shadow, close under it.
        ImVec2 sh[4];
        for (int i = 0; i < 4; ++i) sh[i] = ImVec2(now[i].x, now[i].y + side * 0.030f * up);
        const float sr[5] = { 0.0f, side * 0.018f, side * 0.040f, side * 0.066f, side * 0.10f }, sa[5] = { 0.62f * up, 0.46f * up, 0.24f * up, 0.08f * up, 0.0f };
        SkirtFill(dl, sh, IM_COL32(3, 3, 8, (int)(255.0f * std::min(1.0f, 0.62f * up))));
        Skirt(dl, sh, 2, sr, sa, 5, IM_COL32(3, 3, 8, 255), OneAll);
        return;
    }
}
// How hard a chain is biting: nothing until it pulls tight, a little too much, then held;
// let go, the card springs back out.
static float Grip(const XChain& c) {
    const float s = c.on - kChainRun;
    if (c.on < 0.0f || s <= 0.0f) return 0.0f;
    const float held = 1.0f - std::exp(-s * 10.0f) * std::cos(s * 17.0f);
    if (c.off < 0.0f) return held;
    const float o = c.broke ? c.off - kStrain : c.off;
    if (o < 0.0f) return held * (1.0f + 0.45f * XSmooth(0.0f, kStrain, c.off));       // one last pull before it gives
    return held * std::exp(-o * 13.0f) * std::cos(o * 20.0f);
}
// The same for a card that is turning: they let go as they slip, and bite again as it lands.
static float Grip(const XStand& w, int k) {
    const float hold = w.turn <= kFlat ? 1.0f : 1.0f - XSmooth(0.04f, 0.24f, w.turn) * (1.0f - XSmooth(0.80f, 0.97f, w.turn));
    return Grip(w.chain[k]) * (hold + (w.land < 1.0f ? 0.34f * std::exp(-w.land * 9.0f) * std::sin(w.land * 20.0f) : 0.0f));
}
static constexpr float kChainAt[2] = { -0.23f, 0.21f }, kChainClimb = 0.155f, kPinch = 0.058f;
// Where a turn crosses the middle of the card, and how much of it there is. With both locks
// on, each chain's two turns draw together into one.
static float ChainAt(const XChain& c, int turn) { return kChainAt[turn] * (1.0f - XSmooth(0.0f, 1.0f, c.cross)); }
static float ChainHere(const XChain& c, int turn) { return turn ? 1.0f - XSmooth(0.55f, 1.0f, c.cross) : 1.0f; }
bool DrawPinched(ImDrawList* dl, uint32_t key, ImTextureID tex, const ImVec2 q[4], bool lying, bool flip180, ImU32 tint) {
    const XStand* w = nullptr;
    for (const XStand& e : g_stands) if (e.key == key) { w = &e; break; }
    if (!w || !tex) return false;
    const float grip[2] = { Grip(*w, 0), Grip(*w, 1) };
    if (std::fabs(grip[0]) + std::fabs(grip[1]) < 0.004f) return false;
    XTable tb(q, w->tilt);
    if (tb.qw < 4.0f || tb.qh < 4.0f) return false;
    if (w->turn > kFlat) { tb.w = lying ? 1.457f : 1.0f; tb.d = lying ? 1.0f : 1.457f; }       // askew: its corners say nothing of its shape
    const float wd = std::min(tb.w, tb.d), deep = kPinch * wd / tb.w, wide = 0.062f * wd / tb.d;
    // Where the links go over each side, and how hard they pull there.
    struct Bite { float v, k; } bite[2][4];
    for (int c = 0; c < 2; ++c)
        for (int t = 0; t < 2; ++t) {
            const float mid = 0.5f + ChainAt(w->chain[c], t), up = kChainClimb * (c ? -1.0f : 1.0f), k = grip[c] * ChainHere(w->chain[c], t);
            bite[0][c * 2 + t] = { mid + up, k };               // left
            bite[1][c * 2 + t] = { mid - up, k };               // right
        }
    const int NU = 16, NV = 44;
    static const ImVec2 corner[4] = { ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1) };
    ImVec2 uv[4];
    for (int i = 0; i < 4; ++i) { uv[i] = corner[lying ? (i + 1) & 3 : i]; if (flip180) uv[i] = ImVec2(1.0f - uv[i].x, 1.0f - uv[i].y); }
    float in[NV + 1][2], gather[NV + 1][2], dark[NV + 1][2];
    for (int j = 0; j <= NV; ++j) {
        const float v = (float)j / NV, edge = XSmooth(0.0f, 0.05f, v) * (1.0f - XSmooth(0.95f, 1.0f, v));
        for (int s = 0; s < 2; ++s) {
            in[j][s] = gather[j][s] = dark[j][s] = 0.0f;
            for (const Bite& b : bite[s]) {
                const float d = (v - b.v) / wide, g = std::exp(-d * d) * b.k, g2 = std::exp(-d * d * 0.22f) * b.k;
                in[j][s] = std::max(in[j][s], g + 0.22f * g2);
                gather[j][s] += (b.v - v) * 0.34f * g2;         // the picture is drawn in toward the link
                dark[j][s] += 0.46f * g + 0.20f * g2 * (0.5f - 0.5f * std::cos(d * 4.2f));       // and creases either side of it
            }
            in[j][s] *= edge; gather[j][s] *= edge; dark[j][s] = std::min(0.62f, std::max(0.0f, dark[j][s]));
        }
    }
    dl->PushTexture(tex);
    dl->PrimReserve(NU * NV * 6, (NU + 1) * (NV + 1));
    const unsigned int b0 = dl->_VtxCurrentIdx;
    const float tr = (float)((tint >> IM_COL32_R_SHIFT) & 0xFF), tg = (float)((tint >> IM_COL32_G_SHIFT) & 0xFF), tbl = (float)((tint >> IM_COL32_B_SHIFT) & 0xFF), ta = (float)((tint >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    for (int j = 0; j <= NV; ++j)
        for (int i = 0; i <= NU; ++i) {
            // Columns crowd toward the sides, where the folding is.
            const float t = (float)i / NU * 2.0f - 1.0f, e = std::fabs(t), x = 1.0f - (1.0f - e) * (1.0f - e) * 0.55f - (1.0f - e) * 0.45f;
            const int   s = t > 0.0f;
            const float u = 0.5f + (s ? 0.5f : -0.5f) * x, v = (float)j / NV, x3 = x * x * x, x2 = x * x;
            const float pu = u - (s ? 1.0f : -1.0f) * deep * in[j][s] * x3, pv = v + gather[j][s] * x3;
            const float sh = 1.0f - dark[j][s] * x2 * x3;
            const ImVec2 a(uv[0].x + (uv[1].x - uv[0].x) * u, uv[0].y + (uv[1].y - uv[0].y) * u), b(uv[3].x + (uv[2].x - uv[3].x) * u, uv[3].y + (uv[2].y - uv[3].y) * u);
            dl->PrimWriteVtx(FxQuadUV(q, pu, pv), ImVec2(a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v), XCol(tr * sh, tg * sh, tbl * sh, ta));
        }
    for (int j = 0; j < NV; ++j)
        for (int i = 0; i < NU; ++i) {
            const unsigned int k = b0 + (unsigned)(j * (NU + 1) + i), m = k + NU + 1;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
    dl->PopTexture();
    return true;
}
float HoverRise(uint32_t key) {
    for (const XStand& w : g_stands) if (w.key == key) return 0.062f * HoverAt(w);
    return 0.0f;
}
float HoverRest(uint32_t key) {
    for (const XStand& w : g_stands) if (w.key == key) return 0.062f * w.im * XSmooth(0.0f, 0.55f, w.t) * (1.0f - XSmooth(0.0f, 1.0f, w.out));
    return 0.0f;
}
// One lock's chain, turned round the card: drawn in from one side, then pulled tight.
// The links are a picture (tools/fx-plan/bake_lock_chain.py): real links laid over the
// card and down past both its sides, lit once, with the shadow they throw on it.
static void DrawChain(ImDrawList* dl, const XStand& w, const XChain& c, int which) {
    if (c.on < 0.0f) return;
    static const float hue[2][3] = { { 220.0f, 46.0f, 34.0f }, { 140.0f, 74.0f, 234.0f } };
    const float* h = hue[which];
    const XTable tb(w.q, w.tilt);
    if (tb.qw < 4.0f || tb.qh < 4.0f) return;
    const float dir = which ? -1.0f : 1.0f, now = (float)ImGui::GetTime(), wd = std::min(tb.w, tb.d);
    const float taut = c.on - kChainRun, snap = taut < 0.0f ? 0.0f : std::exp(-taut * 5.0f) * XSmooth(0.0f, 0.05f, taut) + (w.land < 1.0f ? 0.45f * std::exp(-w.land * 7.0f) * XSmooth(0.0f, 0.04f, w.land) : 0.0f);
    const bool  turning = w.turn > kFlat;                          // w.q is then the card as it would stand upright
    const float slip = Slip(w);
    const bool  broke = c.broke && c.off >= 0.0f;
    const float after = broke ? c.off - kStrain : -1.0f, strain = broke ? XSmooth(0.0f, kStrain, c.off) : 0.0f;       // since it gave
    const float leave = c.off < 0.0f || broke ? 0.0f : c.off / kChainOff, fall = leave * leave, keep = 1.0f - XSmooth(0.25f, 1.0f, leave);
    const float loose = (taut < 0.0f ? 1.0f : std::exp(-taut * 8.0f) * std::cos(taut * 19.0f)) + 1.5f * leave + 1.6f * slip * (1.0f - slip);
    const float come = XSmooth(0.0f, 1.0f, c.on / kChainRun);
    const float glow = (0.90f + 0.10f * std::sin(now * 1.5f + (float)which * 1.9f + (float)(w.seed & 15u))) * keep * (after > 0.0f ? std::exp(-after * 9.0f) : 1.0f + 0.9f * strain);
    // The picture's measures, in card widths (its short side).
    struct Shot { float x, y, w, h; };
    static const Shot links[2][2][2] = { { { { 0, 0, 296, 196 }, { 300, 0, 296, 196 } }, { { 0, 200, 412, 148 }, { 416, 200, 412, 148 } } },
                                         { { { 600, 0, 148, 98 }, { 752, 0, 148, 98 } }, { { 600, 100, 206, 74 }, { 810, 100, 206, 74 } } } };
    static const Shot shade[2][2] = { { { 832, 200, 148, 98 }, { 832, 300, 148, 98 } }, { { 0, 352, 206, 74 }, { 210, 352, 206, 74 } } };
    const float up_w = tb.w / wd * 0.5f, up_d = tb.d / wd * 0.5f;          // half the card, upright or as it lies
    // How it lies across the card: at rest just that. Turning, it leans with the card, and
    // reaches to wherever the card's sides have got to.
    const float across_x = turning ? up_w + (up_d - up_w) * slip : up_w, across_y = turning ? up_d + (up_w - up_d) * slip : up_d;
    const float slope = -dir * 2.0f * kChainClimb * across_y / (across_x - 0.071f);
    const float lean = turning ? (w.turn - slip) * 1.5707963f : 0.0f, lc = std::cos(lean), ls = std::sin(lean);
    float reach[2][2];                                             // [turn][left, right]: where it goes over the side
    for (int turn = 0; turn < 2; ++turn)
        for (int side = 0; side < 2; ++side) {
            float far = across_x;
            if (turning && slip > 0.0f && slip < 1.0f) {
                const float an = slip * 1.5707963f, ca = std::cos(an), sa = std::sin(an), y = ChainAt(c, turn) * 2.0f * across_y, sg = side ? 1.0f : -1.0f;
                // Its line as the card sees it, followed out until it leaves the card.
                const float ox = -y * sa, oy = y * ca, dx = sg * (ca - slope * sa), dy = sg * (sa + slope * ca);
                const float tx = std::fabs(dx) < 1e-4f ? 9.0f : ((dx > 0.0f ? up_w : -up_w) - ox) / dx, ty = std::fabs(dy) < 1e-4f ? 9.0f : ((dy > 0.0f ? up_d : -up_d) - oy) / dy;
                far = std::max(0.25f, std::min(tx, ty));
            }
            reach[turn][side] = far - 0.071f - (turning && taut >= 0.0f ? 0.050f * (1.0f - std::min(1.0f, std::max(0.0f, Grip(w, which)))) : 0.0f);
        }
    const int   lying = turning ? (reach[0][0] + reach[0][1] > 1.062f) : tb.w > tb.d, small = wd < 150.0f;          // small: the picture drawn down to half, so no link shimmers
    const float HX = links[0][lying][which].w / 512.0f, HY = links[0][lying][which].h / 512.0f, E = lying ? 0.6575f : 0.429f, drawn = -dir * (lying ? 0.155f / 0.6575f : 0.155f * 1.457f / 0.429f);
    int   now_turn = 0;
    // A point of the picture's plane, x along the card and y down it, to the screen.
    auto to = [&](float x, float y, float z) { return tb.At((x * lc + y * ls) * wd, (-x * ls + y * lc) * wd, z * wd); };
    auto along = [&](float x) { const float e = reach[now_turn][x > 0.0f]; return std::fabs(x) <= E ? x * e / E : (x > 0.0f ? x - E + e : x + E - e); };
    const ImTextureID tex = textures::GetUI("fx/lock_chain");
    const float shift = -(1.0f - come) * 2.2f * HX * dir, part = 0.62f * HX * fall, moving = XSmooth(0.0f, 0.12f, std::fabs(shift) + part);

    // One pass of the picture: a band along the chain, its texture running through it as it is pulled.
    auto band = [&](const Shot& s, float al, ImU32 tint, bool lifted, float at) {
        const int N = 24, A = 2;
        dl->PrimReserve(N * A * 6, (N + 1) * (A + 1));
        const unsigned int b = dl->_VtxCurrentIdx;
        const float gx = 1.0f + (lifted ? 0.055f * loose : 0.0f);
        for (int j = 0; j <= N; ++j) {
            const float x = HX * (2.0f * (float)j / N - 1.0f), ax = std::fabs(x);
            const float u = std::min(HX, std::max(-HX, x - shift - (x < 0.0f ? -part : part)));
            float a = al * (1.0f - moving * XSmooth(E - 0.02f, E + 0.08f, ax));
            if (part > 0.0f) a *= XSmooth(part - 0.04f, part + 0.06f, ax);
            const float lx = along(x);
            const float z = lifted ? (0.030f + 0.075f * std::max(0.0f, loose)) * (1.0f - XSmooth(E * 0.7f, HX, ax)) : 0.0f;
            const ImU32 col = (tint & 0x00FFFFFFu) | ((ImU32)(255.0f * std::min(1.0f, std::max(0.0f, a)) + 0.5f) << IM_COL32_A_SHIFT);
            for (int i = 0; i <= A; ++i) {
                const float v = std::min(HY, std::max(-HY, drawn * u + (-0.17f + 0.34f * (float)i / A)));
                dl->PrimWriteVtx(to(lx * gx, at + slope * lx + v - drawn * u, z),
                                 ImVec2((s.x + (u / HX * 0.5f + 0.5f) * s.w) / 1024.0f, (s.y + (v / HY * 0.5f + 0.5f) * s.h) / 456.0f), col);
            }
        }
        for (int j = 0; j < N; ++j)
            for (int i = 0; i < A; ++i) {
                const unsigned int k = b + (unsigned)(j * (A + 1) + i), m = k + A + 1;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    };

    for (int turn = 0; turn < 2; ++turn) {
        const float here = ChainHere(c, turn);
        if (here <= 0.004f) continue;
        const float y0 = (ChainAt(c, turn) + 0.04f * fall) * 2.0f * across_y;
        now_turn = turn;
        const float stands = after >= 0.0f ? std::exp(-after * 16.0f) : 1.0f;
        if (tex) { dl->PushTexture(tex); band(shade[lying][which], 0.72f * keep * here * stands, IM_COL32(255, 255, 255, 255), false, y0); dl->PopTexture(); }
        // Its light: laid on the card along the chain, and rounded off to nothing at both
        // ends as it is to either side.
        zonefx::Additive(dl, true);
        for (int pass = 0; pass < 2; ++pass) {
            const int N = 18, A = 10;
            const float R = pass ? 0.13f : 0.34f + 0.10f * snap, al = (pass ? 0.24f + 0.24f * snap : 0.22f + 0.32f * snap) * glow * here, end = E + (pass ? 0.04f : 0.0f);
            const float il = 1.0f / std::sqrt(1.0f + slope * slope), tx = il, ty = slope * il;
            ImVec2 P[(N + 1) * (A + 1)]; ImU32 C[(N + 1) * (A + 1)];
            for (int j = 0; j <= N; ++j) {
                const float past = j < 5 ? (float)(5 - j) / 5.0f : j > N - 5 ? (float)(j - N + 5) / 5.0f : 0.0f;
                const float x = j < 5 ? -end : j > N - 5 ? end : end * (2.0f * (float)(j - 5) / (N - 10) - 1.0f), o0 = (j < 5 ? -past : past) * R;
                const float lx = along(x), k = 0.5f + 0.5f * x / end, got = come >= 1.0f ? 1.0f : XSmooth(0.0f, 0.30f, come * 1.30f - (dir > 0.0f ? k : 1.0f - k));
                for (int i = 0; i <= A; ++i) {
                    const float o = (float)i / A * 2.0f - 1.0f, d2 = past * past + o * o, g = std::max(0.0f, (std::exp(-d2 * 3.4f) - 0.0334f) / 0.9666f);
                    P[j * (A + 1) + i] = to(lx + tx * o0 - ty * o * R, y0 + slope * lx + ty * o0 + tx * o * R, 0.0f);
                    C[j * (A + 1) + i] = XCol(h[0], h[1], h[2], al * g * got);
                }
            }
            Grid(dl, P, C, A, N);
        }
        zonefx::Additive(dl, false);
        if (!tex) continue;
        if (after >= 0.0f) {
            // It gave: from there outward its links come apart, are thrown up off the card,
            // and fall away to the sides.
            const uint32_t sd = w.seed + (uint32_t)(which * 64 + turn * 128);
            const float P = lying ? 0.1192f : 0.1217f, xb = (XHash(1, 1, sd) - 0.5f) * 0.5f * E, yb = y0 + slope * xb;
            const Shot& s = links[small][lying][which];
            const ImVec2 at = to(along(xb), yb, 0.03f);
            zonefx::Additive(dl, true);
            const float fl = std::exp(-after * 11.0f) * here;
            Bloom(dl, at.x, at.y, wd * 0.46f, h, 0.80f * fl);
            static const float hot[3] = { 255.0f, 226.0f, 206.0f };
            Bloom(dl, at.x, at.y, wd * 0.17f, hot, 0.95f * fl * fl);
            zonefx::Additive(dl, false);
            dl->PushTexture(tex);
            const int reach_k = (int)((E + 0.05f) / P);
            for (int pass = 0; pass < 2; ++pass)                // what they throw on the table, then the links
                for (int k = -reach_k; k <= reach_k; ++k) {
                    const float uc = P * (float)k, x0 = along(uc);
                    const float t = std::max(0.0f, after - 0.10f * std::fabs(uc - xb) / E);       // it runs along the chain
                    auto rnd = [&](int n) { return XHash(k + 40, n, sd); };
                    const float side = uc < xb ? -1.0f : 1.0f, slow = (1.0f - std::exp(-2.6f * t)) / 2.6f;
                    const float vx = side * (0.35f + 0.95f * rnd(2)) + (uc - xb) * 1.3f, vy = (rnd(3) - 0.42f) * 1.9f, vz = 1.15f + 1.25f * rnd(4);
                    const float G = 7.6f, land = (vz + std::sqrt(vz * vz + 2.0f * G * 0.03f)) / G;
                    float z = 0.03f + vz * t - 0.5f * G * t * t;
                    if (t > land) { const float b = t - land, v2 = vz * 0.26f; z = std::max(0.0f, v2 * b - 0.5f * G * b * b); }
                    const float spin = (rnd(5) - 0.5f) * 13.0f * (1.0f - std::exp(-3.0f * t)) / 3.0f, big = 1.0f + 0.42f * z;
                    const float al = here * (pass ? 0.92f : 0.34f * (1.0f - std::min(1.0f, z * 1.6f))) * (1.0f - XSmooth(0.48f, 0.95f, t)) * (1.0f - 0.85f * XSmooth(E * 0.94f, E + 0.05f, std::fabs(uc)) * (t > 0.0f ? 0.0f : 1.0f));
                    if (al < 0.01f) continue;
                    const float cx = x0 + vx * slow, cy = y0 + slope * x0 + vy * slow, cs = std::cos(spin), sn = std::sin(spin);
                    static const float us[4] = { -0.78f, -0.52f, 0.52f, 0.78f };
                    const float lit = pass ? 255.0f * (1.0f - 0.35f * XSmooth(0.0f, 0.6f, t)) : 0.0f;
                    dl->PrimReserve(18, 8);
                    const unsigned int b0 = dl->_VtxCurrentIdx;
                    for (int i = 0; i < 4; ++i)
                        for (int j = 0; j < 2; ++j) {
                            const float du = us[i] * P, dv = (j ? 0.088f : -0.088f) + drawn * du, u = std::min(HX, std::max(-HX, uc + du)), v = std::min(HY, std::max(-HY, drawn * uc + dv));
                            const float rx = (du * cs - dv * sn) * big, ry = (du * sn + dv * cs) * big;
                            dl->PrimWriteVtx(to(cx + rx + (pass ? 0.0f : 0.05f * z), cy + ry + (pass ? 0.0f : 0.08f * z), pass ? z : 0.0f), ImVec2((s.x + (u / HX * 0.5f + 0.5f) * s.w) / 1024.0f, (s.y + (v / HY * 0.5f + 0.5f) * s.h) / 456.0f),
                                             XCol(lit, lit, lit, i == 0 || i == 3 ? 0.0f : al));
                        }
                    for (int i = 0; i < 3; ++i) {
                        const unsigned int q0 = b0 + (unsigned)i * 2;
                        dl->PrimWriteIdx((ImDrawIdx)q0); dl->PrimWriteIdx((ImDrawIdx)(q0 + 1)); dl->PrimWriteIdx((ImDrawIdx)(q0 + 3));
                        dl->PrimWriteIdx((ImDrawIdx)q0); dl->PrimWriteIdx((ImDrawIdx)(q0 + 3)); dl->PrimWriteIdx((ImDrawIdx)(q0 + 2));
                    }
                }
            dl->PopTexture();
            continue;
        }
        dl->PushTexture(tex);
        band(links[small][lying][which], 0.80f * keep * here, IM_COL32(255, 255, 255, 255), true, y0);      // a little of the picture shows through it
        if (const float bright = std::max(snap, 1.3f * strain); bright > 0.03f) { zonefx::Additive(dl, true); band(links[small][lying][which], 0.60f * bright * keep * here, IM_COL32(255, 255, 255, 255), true, y0); zonefx::Additive(dl, false); }
        dl->PopTexture();
    }
}
static void StandPose(uint32_t key, float& scale, float& drop) {
    for (const XStand& w : g_stands)
        if (w.key == key) {
            const float up = HoverAt(w);
            scale *= 1.0f + 0.032f * up; drop -= 0.062f * up;
            for (const XChain& c : w.chain) {                   // the chain bites as it comes tight
                const float s = c.on - kChainRun;
                if (s > 0.0f && s < 0.8f && c.off < 0.0f) scale *= 1.0f - 0.040f * std::exp(-s * 10.0f) * XSmooth(0.0f, 0.03f, s);
            }
        }
}
void StandRide(ImDrawList* dl, uint32_t key, const ImVec2 q[4]) {
    for (XStand& w : g_stands) {
        if (w.key != key) continue;
        int tl = 0;
        for (int i = 1; i < 4; ++i) if (q[i].x + q[i].y < q[tl].x + q[tl].y) tl = i;
        for (int i = 0; i < 4; ++i) w.q[i] = q[(tl + i) & 3];
        w.frame = ImGui::GetFrameCount();
        for (int k = 1; k >= 0; --k) DrawChain(dl, w, w.chain[k], k);
        return;
    }
}

// Smoke off a card's border: out along the table, then up. t = 0..1 of its life.
static void SideSmoke(ImDrawList* dl, const ImVec2 q[4], float w, float t, float reach, float rise, float al, ImU32 c, uint32_t seed) {
    const float env = XSmooth(0.0f, 0.10f, t) * (1.0f - XSmooth(0.22f, 1.0f, t)) * al;
    if (env < 0.004f) return;
    const int R = 11;
    SkirtPt pt[kSkirtMax];
    const int n = SkirtPath(q, kSkirtSub, pt);
    const float eo = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(n * (R - 1) * 6, n * R);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const float an = 6.2831853f * (float)i / (float)n, nx = pt[i].n.x, ny = pt[i].n.y;
        // Most off its two sides, some from the front, next to none behind it.
        const float side = nx * nx, here = side + (1.0f - side) * (ny > 0.0f ? 0.40f : 0.10f);
        const float ca = 6.0f + 2.6f * std::cos(an), sa = 6.0f + 2.6f * std::sin(an);
        const float far_ = 0.55f + 0.75f * XNoise(ca, sa, seed);
        for (int j = 0; j < R; ++j) {
            const float f = (float)j / (R - 1), o = w * reach * (0.18f + 0.82f * eo) * f * far_, z = w * rise * eo * f * f * far_;
            const float sway = w * 0.030f * f * std::sin(f * 3.4f - t * 5.0f + an * 3.0f);
            const float k = XNoise(ca * 1.7f, sa * 1.7f + f * 2.1f - t * 2.2f, seed + 7u);
            const float body = XSmooth(0.0f, 0.16f, f) * std::pow(1.0f - f, 1.25f) * (0.20f + 1.45f * k * k);
            dl->PrimWriteVtx(ImVec2(pt[i].p.x + nx * o + sway, pt[i].p.y + ny * o - z), uv, FxAlpha(c, env * here * body));
        }
    }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j + 1 < R; ++j) {
            const unsigned int k = b + (unsigned)(i * R + j), m = b + (unsigned)(((i + 1) % n) * R + j);
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}

// ── The Attributes ───────────────────────────────────────────────────────────
// Deep, middle and pale of each one's light: EARTH, WATER, FIRE, WIND, LIGHT, DARK, DIVINE.
struct AttrLook { float deep[3], mid[3], pale[3]; };
static const AttrLook kAttr[7] = {
    { {  98,  56,  20 }, { 204, 138,  68 }, { 255, 226, 176 } },
    { {  14,  52, 152 }, {  62, 138, 240 }, { 208, 238, 255 } },
    { { 178,  22,   8 }, { 255, 116,  38 }, { 255, 232, 172 } },
    { {  14, 100,  62 }, {  86, 206, 136 }, { 222, 255, 236 } },
    { { 190, 138,  42 }, { 255, 220, 128 }, { 255, 250, 230 } },
    { {  52,  12, 104 }, { 142,  72, 226 }, { 226, 198, 255 } },
    { { 172,  96,   8 }, { 255, 190,  70 }, { 255, 244, 204 } },
};
static int AttrIx(uint32_t attr) {                             // the lowest one it has, -1 = none
    for (int i = 0; i < 7; ++i) if (attr & (1u << i)) return i;
    return -1;
}
static inline float QuadShort(const ImVec2 q[4]) {
    auto len = [&](int i, int k) { return std::sqrt((q[i].x - q[k].x) * (q[i].x - q[k].x) + (q[i].y - q[k].y) * (q[i].y - q[k].y)); };
    return std::min((len(0, 1) + len(3, 2)) * 0.5f, (len(0, 3) + len(1, 2)) * 0.55f);
}

// ── The strongest monster on the field ───────────────────────────────────────
// A slow, heavy aura in its Attribute's colour, lying on the table round it. It goes
// over to another monster when one outgrows it, and swells while its own attacks.
struct XBoss { uint32_t key, code; int attr; float k, swell; };
static std::vector<XBoss> g_bosses;                           // the present one, and any still fading
void BossSee(uint32_t key, uint32_t code, uint32_t attr, float dt) {
    const int ix = AttrIx(attr);
    bool found = false;
    for (size_t i = 0; i < g_bosses.size(); ) {
        XBoss& b = g_bosses[i];
        const bool on = code && b.key == key && b.code == code;
        if (on) { found = true; if (ix >= 0) b.attr = ix; }
        b.k = on ? std::min(1.0f, b.k + dt / 0.90f) : b.k - dt / 0.45f;
        b.swell = std::max(0.0f, b.swell - dt / 0.70f);
        if (b.k <= 0.0f && !on) { g_bosses.erase(g_bosses.begin() + (long)i); continue; }
        ++i;
    }
    if (!found && code && ix >= 0 && g_bosses.size() < 4) g_bosses.push_back({ key, code, ix, 0.0f, 0.0f });
}
static void DrawBoss(ImDrawList* dl, const XBoss& b, const ImVec2 q[4], float lit) {
    const float w = QuadShort(q), on = XSmooth(0.0f, 1.0f, b.k) * lit, now = (float)ImGui::GetTime(), sw = XSmooth(0.0f, 1.0f, b.swell);
    if (w < 6.0f || on < 0.01f) return;
    const AttrLook& c = kAttr[b.attr];
    const uint32_t seed = b.key * 2654435761u + 5u;
    const float beat = std::pow(0.5f + 0.5f * std::sin(now * 1.25f), 2.0f);
    // The dark of it first, so that it weighs on the table.
    const float dw = w * (0.46f + 0.16f * sw), dr[6] = { 0.0f, dw * 0.16f, dw * 0.36f, dw * 0.58f, dw * 0.80f, dw }, da[6] = { 0.62f * on, 0.50f * on, 0.29f * on, 0.12f * on, 0.03f * on, 0.0f };
    Skirt(dl, q, 4, dr, da, 6, XCol(c.deep[0] * 0.16f, c.deep[1] * 0.16f, c.deep[2] * 0.16f, 1.0f), OneAll);
    // Then the light, rolling slowly out of it and leaning up off the table.
    const int R = 13;
    SkirtPt pt[kSkirtMax];
    const int n = SkirtPath(q, kSkirtSub, pt);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float reach = w * (0.60f + 0.05f * beat + 0.30f * sw), power = on * (0.60f + 0.16f * beat + 0.70f * sw), roll = std::fmod(now / 3.8f, 1.0f);
    zonefx::Additive(dl, true);
    dl->PrimReserve(n * (R - 1) * 6, n * R);
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * (float)i / (float)n, up = std::max(0.0f, -pt[i].n.y);
        const float big = Round(a, 1.25f, now * 0.085f, seed), far_ = reach * (0.62f + 0.72f * big) * (1.0f + 0.42f * up);
        for (int j = 0; j < R; ++j) {
            const float f = (float)j / (R - 1);
            const float curl = Round(a, 2.5f, f * 1.7f - now * 0.30f, seed + 9u), e = (f - roll * 1.15f) / 0.17f, wave = std::exp(-e * e) * (1.0f - roll);
            const float al = power * std::pow(1.0f - f, 1.8f) * (0.08f + 1.45f * curl * curl + 0.38f * wave) * (0.55f + 0.45f * XSmooth(0.0f, 0.16f, f));
            const float hot = std::min(1.0f, (1.0f - f) * (1.0f - f) * (0.70f + 0.45f * sw)), px = w * 0.035f * f * std::sin(f * 3.6f - now * 1.3f + a * 2.0f);
            dl->PrimWriteVtx(ImVec2(pt[i].p.x + pt[i].n.x * far_ * f + px, pt[i].p.y + pt[i].n.y * far_ * f), uv,
                             XCol(c.deep[0] + (c.mid[0] - c.deep[0]) * hot, c.deep[1] + (c.mid[1] - c.deep[1]) * hot, c.deep[2] + (c.mid[2] - c.deep[2]) * hot, std::min(0.92f, al)));
        }
    }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j + 1 < R; ++j) {
            const unsigned int k = v0 + (unsigned)(i * R + j), m = v0 + (unsigned)(((i + 1) % n) * R + j);
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
    zonefx::Additive(dl, false);
}
void BossSwell(uint32_t key, float k) { for (XBoss& b : g_bosses) if (b.key == key) b.swell = std::max(b.swell, k); }

// ── A card held by someone who does not own it ───────────────────────────────
// A veil of its owner's light is drawn off it toward their side, wide where it leaves
// the card and gathered to a strand at its end. When the card goes home, or away, it
// lets go and is drawn back in.
struct XTether { uint32_t key, code, seed; ImVec2 q[4]; float up, k, off; bool mine; int frame; };
static std::vector<XTether> g_tethers;
void TetherSee(uint32_t key, uint32_t code, bool owner_mine, bool owner_up, bool quiet, const ImVec2 q[4]) {
    XTether* t = nullptr;
    for (XTether& e : g_tethers) if (e.key == key && e.code == code && e.off < 0.0f) t = &e;
    if (!t) {
        if (g_tethers.size() >= 14) return;
        g_tethers.push_back({ key, code, key * 40503u + code, {}, owner_up ? -1.0f : 1.0f, quiet ? 1.0f : 0.0f, -1.0f, owner_mine, 0 });
        t = &g_tethers.back();
    }
    t->frame = ImGui::GetFrameCount(); t->mine = owner_mine; t->up = owner_up ? -1.0f : 1.0f;
    for (int i = 0; i < 4; ++i) t->q[i] = q[i];
}
static void DrawTethers(ImDrawList* dl, float dt) {
    if (g_tethers.empty()) return;
    const int frame = ImGui::GetFrameCount();
    const float now = (float)ImGui::GetTime();
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    constexpr int NU = 18, NV = 22;
    zonefx::Additive(dl, true);
    for (size_t ti = 0; ti < g_tethers.size(); ) {
        XTether& t = g_tethers[ti];
        if (t.off < 0.0f && t.frame < frame - 1) t.off = 0.0f;      // drawn before the zones speak: last frame's word
        if (t.off >= 0.0f) t.off += dt / 0.45f; else t.k = std::min(1.0f, t.k + dt / 0.85f);
        if (t.off >= 1.0f) { g_tethers.erase(g_tethers.begin() + (long)ti); continue; }
        ++ti;
        const float w = QuadShort(t.q), on = XSmooth(0.0f, 1.0f, t.k), let = std::max(0.0f, t.off), gone = let * let;
        if (w < 6.0f) continue;
        const float *deep = kOwnDeep[t.mine], *mid = kOwnMid[t.mine];
        const float ey = t.up < 0.0f ? 0.05f : 0.95f, reach = w * 1.45f * on * (1.0f - 0.75f * gone), ph = (float)(t.seed & 63u) * 0.1f;
        const ImVec2 l = FxQuadUV(t.q, 0.0f, ey), r = FxQuadUV(t.q, 1.0f, ey);
        dl->PrimReserve(NU * NV * 6, (NU + 1) * (NV + 1));
        const unsigned int b = dl->_VtxCurrentIdx;
        for (int j = 0; j <= NV; ++j) {
            const float f = (float)j / NV, half = 0.56f - 0.40f * XSmooth(0.0f, 0.85f, f);                  // of the card's edge
            const float sway = 0.16f * f * std::sin(f * 2.6f - now * 0.70f + ph), far_ = XSmooth(0.0f, 0.10f, f) * std::pow(1.0f - f, 1.25f);
            const float run = std::fmod(now / 2.6f + ph, 1.0f), e = (f - run * 1.2f) / 0.20f, wave = std::exp(-e * e);   // light keeps going home along it
            for (int i = 0; i <= NU; ++i) {
                const float s = (float)i / NU * 2.0f - 1.0f, across = 0.5f + s * half + sway, side = std::pow(std::max(0.0f, 1.0f - s * s), 1.5f);
                // Long soft folds, drawn out the way it is pulled.
                const float n = 0.65f * XNoise(s * 1.9f + ph + 0.35f * std::sin(now * 0.4f + f * 2.0f), f * 1.5f - now * 0.42f, t.seed) + 0.35f * XNoise(s * 4.2f + ph, f * 2.4f - now * 0.75f, t.seed + 3u);
                const float a = on * (1.0f - gone) * side * far_ * (0.10f + 1.15f * n * n + 0.34f * wave * n), hot = std::min(1.0f, a * 1.5f);
                dl->PrimWriteVtx(ImVec2(l.x + (r.x - l.x) * across, l.y + (r.y - l.y) * across + t.up * reach * f), uv,
                                 XCol(deep[0] + (mid[0] - deep[0]) * hot, deep[1] + (mid[1] - deep[1]) * hot, deep[2] + (mid[2] - deep[2]) * hot, std::min(0.80f, a)));
            }
        }
        for (int j = 0; j < NV; ++j)
            for (int i = 0; i < NU; ++i) {
                const unsigned int k = b + (unsigned)(j * (NU + 1) + i), m = k + (unsigned)NU + 1;
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
    }
    zonefx::Additive(dl, false);
}

// ── Link arrows ──────────────────────────────────────────────────────────────
// Where each arrow is printed on a Link Monster (its three corners, the one pointing
// out first), and which way it points. The order is that of kLinkBits.
static const float kArrow[2][8][3][2] = {      // [design][arrow], its tip first (tools/fx-plan/bake_link_marks.py)
    { { { 0.0853f, 0.1590f }, { 0.0853f, 0.2121f }, { 0.1648f, 0.1590f } },
      { { 0.4992f, 0.1459f }, { 0.4119f, 0.1801f }, { 0.5865f, 0.1801f } },
      { { 0.9135f, 0.1590f }, { 0.9135f, 0.2121f }, { 0.8342f, 0.1590f } },
      { { 0.0660f, 0.4428f }, { 0.1162f, 0.5030f }, { 0.1162f, 0.3830f } },
      { { 0.9326f, 0.4427f }, { 0.8826f, 0.3833f }, { 0.8826f, 0.5028f } },
      { { 0.0853f, 0.7263f }, { 0.0853f, 0.6731f }, { 0.1628f, 0.7263f } },
      { { 0.4996f, 0.7395f }, { 0.5868f, 0.7051f }, { 0.4116f, 0.7051f } },
      { { 0.9135f, 0.7263f }, { 0.9135f, 0.6731f }, { 0.8360f, 0.7263f } } },
    { { { 0.0782f, 0.1575f }, { 0.0782f, 0.2167f }, { 0.1646f, 0.1575f } },
      { { 0.5003f, 0.1459f }, { 0.3965f, 0.1785f }, { 0.6029f, 0.1785f } },
      { { 0.9181f, 0.1583f }, { 0.9181f, 0.2186f }, { 0.8330f, 0.1583f } },
      { { 0.0595f, 0.4436f }, { 0.1100f, 0.5129f }, { 0.1100f, 0.3709f } },
      { { 0.9353f, 0.4413f }, { 0.8874f, 0.3683f }, { 0.8874f, 0.5152f } },
      { { 0.0784f, 0.7287f }, { 0.0784f, 0.6698f }, { 0.1712f, 0.7317f } },
      { { 0.5002f, 0.7402f }, { 0.3980f, 0.7083f }, { 0.6046f, 0.7074f } },
      { { 0.9182f, 0.7269f }, { 0.9182f, 0.6680f }, { 0.8341f, 0.7269f } } } };
static const float kLinkDeep[3] = { 30.0f, 84.0f, 214.0f }, kLinkMid[3] = { 84.0f, 158.0f, 255.0f }, kLinkPale[3] = { 214.0f, 236.0f, 255.0f };
struct XLink { LinkView v; ImVec2 q[4]; float t; int only; int frame; };     // only: the one arrow a monster has just come to, -1 = all of them
static std::vector<XLink> g_links;
static constexpr float kLinkAll = 1.90f, kLinkOne = 1.00f;
void LinkLit(const LinkView& v, int only, float wait) {
    if (only < 0) g_links.erase(std::remove_if(g_links.begin(), g_links.end(), [&](const XLink& l) { return l.v.key == v.key; }), g_links.end());
    if (g_links.size() >= 16) g_links.erase(g_links.begin());
    XLink l{}; l.v = v; l.t = -wait; l.only = only; l.frame = -1;
    g_links.push_back(l);
}
static void ArrowGlow(ImDrawList* dl, const ImVec2 q[4], int design, int ix, bool flip, float k, bool soft = false) {     // soft: a light round it, the arrow itself still seen
    if (k < 0.01f) return;
    ImVec2 c[3], m(0, 0);
    for (int i = 0; i < 3; ++i) {
        float u = kArrow[design][ix][i][0], v = kArrow[design][ix][i][1];
        if (flip) { u = 1.0f - u; v = 1.0f - v; }
        c[i] = FxQuadUV(q, u, v); m.x += c[i].x / 3.0f; m.y += c[i].y / 3.0f;
    }
    auto edge = [&](float a) {                                 // round the triangle by its share of the way
        const float s = a / 6.2831853f * 3.0f; const int i = std::min(2, (int)s); const float f = s - (float)i;
        return ImVec2(c[i].x + (c[(i + 1) % 3].x - c[i].x) * f - m.x, c[i].y + (c[(i + 1) % 3].y - c[i].y) * f - m.y); };
    const float w = QuadShort(q);
    for (int pass = 0; pass < (soft ? 1 : 2); ++pass)
        Disc(dl, 24, 7, [&](float a, float r) {
                ImVec2 e = edge(a);
                const float l = std::max(0.01f, std::sqrt(e.x * e.x + e.y * e.y)), o = r <= 0.43f ? l * r / 0.43f : l + (r - 0.43f) / 0.57f * w * (pass ? 0.055f : 0.150f);
                return ImVec2(m.x + e.x / l * o, m.y + e.y / l * o); },
            [&](float, float r) {
                const float f = r <= 0.43f ? (soft ? 0.45f : 1.0f) : std::pow(1.0f - (r - 0.43f) / 0.57f, 2.2f) * 0.75f;
                const float* h = pass ? kLinkPale : kLinkMid;
                return XCol(h[0], h[1], h[2], std::min(1.0f, k * f * (pass ? 0.62f : soft ? 1.6f : 0.55f))); });
}
// ── Co-linked ────────────────────────────────────────────────────────────────
// Two arrows that point at each other, and the current between them: two strands that
// wind round one another, and light running along them both ways.
struct XCo { CoEnd a, b; ImVec2 qa[4], qb[4]; int fa, fb, told; float k, t; };
static std::vector<XCo> g_co;
static constexpr float kCoWait = 0.34f, kCoMeet = 0.44f;       // it lets the arrows light first; how long the two halves take to meet
bool LinksOn() { return !g_links.empty() || !g_co.empty(); }
void CoLinkSee(const CoEnd& a, const CoEnd& b, bool quiet) {
    XCo* c = nullptr;
    for (XCo& e : g_co) if (e.a.key == a.key && e.b.key == b.key) c = &e;
    if (!c) {
        if (g_co.size() >= 24) return;
        g_co.push_back({}); c = &g_co.back();
        c->fa = c->fb = -9; c->t = -kCoWait;
    }
    c->a = a; c->b = b; c->told = ImGui::GetFrameCount();
    if (quiet) { c->k = 1.0f; c->t = 9.0f; }
}
static void DrawCo(ImDrawList* dl, float dt) {
    const int frame = ImGui::GetFrameCount();
    const float now = (float)ImGui::GetTime();
    for (size_t n = 0; n < g_co.size(); ) {
        XCo& c = g_co[n];
        const bool on = c.told == frame && c.fa == frame && c.fb == frame;
        if (on) { c.t += dt; if (c.t > 0.0f) c.k = std::min(1.0f, c.k + dt / 0.30f); }
        else if ((c.k -= dt / 0.32f) <= 0.0f) { c.k = 0.0f; c.t = -kCoWait; }
        if (c.k <= 0.0f && c.told != frame) { g_co.erase(g_co.begin() + (long)n); continue; }
        ++n;
        if (c.k <= 0.0f || c.t <= 0.0f || c.fa < 0 || c.fb < 0) continue;
        auto tip = [&](const CoEnd& e, const ImVec2 q[4]) {
            const float u = kArrow[e.design][e.arrow][0][0], v = kArrow[e.design][e.arrow][0][1];
            return e.flip ? FxQuadUV(q, 1.0f - u, 1.0f - v) : FxQuadUV(q, u, v); };
        const ImVec2 pa = tip(c.a, c.qa), pb = tip(c.b, c.qb), d(pb.x - pa.x, pb.y - pa.y);
        const float w = 0.5f * (QuadShort(c.qa) + QuadShort(c.qb)), len = std::sqrt(d.x * d.x + d.y * d.y);
        if (w < 6.0f || len < 2.0f) continue;
        const float lie = std::min(1.0f, std::max(0.35f, std::fabs(FxQuadUV(c.qa, 0.5f, 1.0f).y - FxQuadUV(c.qa, 0.5f, 0.0f).y) / (w * 1.457f)));
        const ImVec2 side(-d.y / len, d.x / len * lie);        // across it, on the table
        const float k = XSmooth(0.0f, 1.0f, c.k), form = XSmooth(0.0f, kCoMeet, c.t), reach = std::min(form, on ? 1.0f : k);
        const float meet = c.t < 1.6f ? std::exp(-(c.t - kCoMeet) * (c.t - kCoMeet) * (c.t < kCoMeet ? 90.0f : 14.0f)) : 0.0f;
        const float turns = std::min(1.5f, std::max(0.50f, len / (w * 0.95f))), breath = 0.90f + 0.10f * std::sin(now * 1.5f + (float)(c.a.key & 31));
        auto shown = [&](float s) { return XSmooth(0.0f, 0.12f, reach * 0.63f - std::min(s, 1.0f - s)); };       // the halves reach out to each other, and are drawn back
        auto open  = [&](float s) { return XSmooth(0.0f, 0.24f, s) * XSmooth(0.0f, 0.24f, 1.0f - s); };
        auto at = [&](float s, int j) {
            const float o = w * 0.052f * open(s) * std::sin(6.2831853f * (s * turns - now * 0.22f) + (j ? 3.14159265f : 0.0f));
            return ImVec2(pa.x + d.x * s + side.x * o, pa.y + d.y * s + side.y * o); };
        zonefx::Additive(dl, true);
        constexpr int N = 33;
        ImVec2 p[N]; float hw[N], al[N];
        for (int i = 0; i < N; ++i) {
            const float s = (float)i / (N - 1), o = open(s);
            p[i] = ImVec2(pa.x + d.x * s, pa.y + d.y * s); hw[i] = w * (0.085f + 0.075f * o); al[i] = (0.34f * breath + 0.40f * meet) * k * shown(s) * (0.15f + 0.85f * o);
        }
        Band(dl, p, hw, al, N, kLinkDeep);
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < N; ++i) {
                const float s = (float)i / (N - 1), o = open(s);
                p[i] = at(s, j); hw[i] = w * (0.026f + 0.020f * o); al[i] = (0.50f * breath + 0.45f * meet) * k * shown(s) * (0.35f + 0.65f * o);
            }
            Band(dl, p, hw, al, N, kLinkMid);
            // The light that runs along it, one way on each.
            const float go = now / 1.7f + (float)j * 0.5f + (float)(c.b.key & 7) * 0.13f, head = (go - std::floor(go)) * 1.44f;
            for (int i = 0; i < N; ++i) {
                float s = std::min(1.0f, std::max(0.0f, head - 0.44f * (1.0f - (float)i / (N - 1))));
                const float f = (float)i / (N - 1), dim = f * f * (1.0f - XSmooth(0.80f, 1.0f, f)) * 1.35f;
                if (j) s = 1.0f - s;
                p[i] = at(s, j); hw[i] = w * (0.020f + 0.028f * f); al[i] = 0.72f * k * shown(s) * dim * XSmooth(0.0f, 0.10f, s) * XSmooth(0.0f, 0.10f, 1.0f - s);
            }
            Band(dl, p, hw, al, N, kLinkPale);
        }
        if (meet > 0.02f && on) {                              // the two halves meeting
            const ImVec2 m(pa.x + d.x * 0.5f, pa.y + d.y * 0.5f);
            Bloom(dl, m.x, m.y, w * (0.30f + 0.22f * XSmooth(0.0f, 0.5f, c.t - kCoMeet)), kLinkMid, 0.55f * meet, lie);
            Bloom(dl, m.x, m.y, w * 0.15f, kLinkPale, 0.60f * meet, lie);
        }
        ArrowGlow(dl, c.qa, c.a.design, c.a.arrow, c.a.flip, (0.46f * breath + 0.55f * meet) * k, true);
        ArrowGlow(dl, c.qb, c.b.design, c.b.arrow, c.b.flip, (0.46f * breath + 0.55f * meet) * k, true);
        zonefx::Additive(dl, false);
    }
}

// The arrows a card has right now, drawn over the ones printed on it
// (tools/fx-plan/bake_link_marks.py): one that is off is covered by an unlit one, one it
// has gained is lit, and keeps a quiet light of its own for as long as it has it.
struct XMarks { LinkMarks v; float k[8], hit[8]; int frame; };   // k: how far an arrow has changed (below 0, still waiting); hit: the light of it changing
static std::vector<XMarks> g_marks;
static constexpr float kMarkTurn = 0.38f, kMarkWait = 0.55f;     // the new ones light once the old have gone out
static const float kMarkAt[8][2] = { { 0.0984f, 0.1873f }, { 0.5006f, 0.1654f }, { 0.9016f, 0.1873f }, { 0.1009f, 0.4439f }, { 0.8991f, 0.4439f }, { 0.0984f, 0.6970f }, { 0.5006f, 0.7215f }, { 0.9016f, 0.6970f } };
static void DrawMarks(ImDrawList* dl, const XMarks& m, const ImVec2 q[4]) {
    int tw = 0, th = 0;
    const ImTextureID tex = textures::GetUIScaled("fx/link_marks", (int)(QuadShort(q) * 208.0f / 48.0f * 184.0f / 813.0f * 1.15f), &tw, &th);     // made for the size it is drawn at
    if (!tex) return;
    static constexpr float hu = 92.0f / 813.0f, hv = 92.0f / 1185.0f;
    for (int i = 0; i < 8; ++i) {
        const float k = XSmooth(0.0f, 1.0f, m.k[i]);
        if (k < 0.01f) continue;
        const int row = m.v.design * 2 + ((m.v.printed & (1u << i)) ? 0 : 1);
        const float s0 = ((float)i * 52.0f + 2.0f) / 416.0f, s1 = s0 + 48.0f / 416.0f, t0 = ((float)row * 52.0f + 2.0f) / 208.0f, t1 = t0 + 48.0f / 208.0f;
        ImVec2 p[4];
        for (int c = 0; c < 4; ++c) {
            const float u = kMarkAt[i][0] + (c == 1 || c == 2 ? hu : -hu), v = kMarkAt[i][1] + (c >= 2 ? hv : -hv);
            p[c] = m.v.flip ? FxQuadUV(q, 1.0f - u, 1.0f - v) : FxQuadUV(q, u, v);
        }
        dl->AddImageQuad(tex, p[0], p[1], p[2], p[3], ImVec2(s0, t0), ImVec2(s1, t0), ImVec2(s1, t1), ImVec2(s0, t1), XCol(255.0f, 255.0f, 255.0f, k));
    }
    if (!settings::CardAnimOn(settings::CardAnim::LinkArrows)) return;
    const float now = (float)ImGui::GetTime();
    zonefx::Additive(dl, true);
    for (int i = 0; i < 8; ++i) {
        const bool gained = (m.v.live & ~m.v.printed & (1u << i)) != 0;
        ArrowGlow(dl, q, m.v.design, i, m.v.flip, (gained ? (0.72f + 0.20f * std::sin(now * 2.1f + (float)i * 0.4f)) * XSmooth(0.0f, 1.0f, m.k[i]) : 0.0f) + 0.85f * m.hit[i], gained && m.hit[i] < 0.02f);
    }
    zonefx::Additive(dl, false);
}
uint8_t MarksSee(ImDrawList* dl, const LinkMarks& v, const ImVec2 q[4]) {
    XMarks* m = nullptr;
    for (XMarks& e : g_marks) if (e.v.key == v.key) m = &e;
    if (v.design < 0 || (!m && v.live == v.printed)) return 0;
    const int frame = ImGui::GetFrameCount();
    uint8_t gained = 0;
    if (!m || m->v.code != v.code || m->frame < frame - 1) {   // new here: it starts as printed
        if (!m) { g_marks.push_back({}); m = &g_marks.back(); }
        *m = {}; m->v = v; m->v.live = v.printed;
    }
    if (m->v.live != v.live) {
        const uint8_t on = (uint8_t)(v.live & ~m->v.live), off = (uint8_t)(m->v.live & ~v.live);
        for (int i = 0; i < 8; ++i) {
            const unsigned bit = 1u << i;
            if (v.quiet) { m->k[i] = ((v.live ^ v.printed) & bit) ? 1.0f : 0.0f; continue; }
            if (off & bit) m->hit[i] = 0.55f;                   // it flares, and dies
            if ((on & bit) && !(v.printed & bit) && m->k[i] <= 0.0f) m->k[i] = off ? -kMarkWait / kMarkTurn : 0.0f;
        }
        if (!v.quiet) gained = on;
        for (const XLink& l : g_links) if (l.v.key == v.key && l.only < 0 && l.t < 0.30f) gained = 0;      // it has just landed, and is lighting them already
    }
    m->v = v; m->frame = frame;
    DrawMarks(dl, *m, q);
    return gained;
}
void MarksRide(ImDrawList* dl, uint32_t key, const ImVec2 q[4]) {
    for (XMarks& m : g_marks) if (m.v.key == key) {
        ImVec2 p[4];
        int tl = 0;                                            // the corner nearest the screen's top left comes first
        for (int i = 1; i < 4; ++i) if (q[i].x + q[i].y < q[tl].x + q[tl].y) tl = i;
        for (int i = 0; i < 4; ++i) p[i] = q[(tl + i) & 3];
        m.frame = ImGui::GetFrameCount();
        DrawMarks(dl, m, p);
        return;
    }
}
static void MarksStep(float dt) {
    const int frame = ImGui::GetFrameCount();
    for (size_t n = 0; n < g_marks.size(); ) {
        XMarks& m = g_marks[n];
        bool still = m.v.live == m.v.printed;
        for (int i = 0; i < 8; ++i) {
            const bool to = ((m.v.live ^ m.v.printed) & (1u << i)) != 0;
            m.k[i] = to ? std::min(1.0f, m.k[i] + dt / kMarkTurn) : std::max(0.0f, m.k[i] - dt / kMarkTurn);
            m.hit[i] *= std::exp(-dt * 5.5f);
            still &= m.k[i] <= 0.0f && m.hit[i] < 0.01f;
        }
        if (still || m.frame < frame - 1) { g_marks.erase(g_marks.begin() + (long)n); continue; }
        ++n;
    }
}
void LinkSee(uint32_t key, const ImVec2 q[4]) {
    for (XLink& l : g_links) if (l.v.key == key) { for (int i = 0; i < 4; ++i) l.q[i] = q[i]; l.frame = ImGui::GetFrameCount(); }
    for (XCo& c : g_co) {
        if (c.a.key == key) { for (int i = 0; i < 4; ++i) c.qa[i] = q[i]; c.fa = ImGui::GetFrameCount(); }
        if (c.b.key == key) { for (int i = 0; i < 4; ++i) c.qb[i] = q[i]; c.fb = ImGui::GetFrameCount(); }
    }
}
void DrawLinks(ImDrawList* dl, float dt) {
    MarksStep(dt);
    DrawCo(dl, dt);
    const int frame = ImGui::GetFrameCount();
    for (size_t li = 0; li < g_links.size(); ) {
        XLink& l = g_links[li];
        l.t += dt;
        const float all = l.only < 0 ? kLinkAll : kLinkOne;
        if (l.t >= all || (l.frame < 0 && l.t > 0.25f) || (l.frame >= 0 && l.frame != frame)) { g_links.erase(g_links.begin() + (long)li); continue; }
        ++li;
        if (l.frame < 0) continue;
        const float w = QuadShort(l.q);
        if (w < 6.0f) continue;
        zonefx::Additive(dl, true);
        for (int i = 0; i < 8; ++i) {
            if (!(l.v.marks & (1u << i)) || (l.only >= 0 && l.only != i)) continue;
            const float t = l.t - (l.only < 0 ? 0.045f * (float)i : 0.0f), u = t / (all - 0.32f);
            if (t <= 0.0f || u >= 1.0f) continue;
            const float in = XSmooth(0.0f, 0.13f, t), out = 1.0f - XSmooth(0.45f, 1.0f, u), flash = std::exp(-t * 7.0f) * in;
            ArrowGlow(dl, l.q, l.v.design, i, l.v.flip, (0.72f + 0.62f * flash) * in * out);
            if (!(l.v.there & (1u << i))) continue;
            // It runs out from the arrow into the zone, which takes the light.
            float tu = kArrow[l.v.design][i][0][0], tv = kArrow[l.v.design][i][0][1];
            if (l.v.flip) { tu = 1.0f - tu; tv = 1.0f - tv; }
            const ImVec2 from = FxQuadUV(l.q, tu, tv), to = FxQuadUV(l.v.z[i], 0.5f, 0.5f);
            const float run = XSmooth(0.04f, 0.34f, t), fade = 1.0f - XSmooth(0.30f, 0.62f, t), full = (l.v.full & (1u << i)) ? 1.0f : 0.0f;
            const float stop = 0.72f;                          // the zone's own edge, about
            if (fade > 0.0f && run > 0.02f) {
                ImVec2 p[10];
                for (int k = 0; k < 10; ++k) { const float f = std::max(0.0f, run - 0.60f * (1.0f - (float)k / 9.0f)) * stop; p[k] = ImVec2(from.x + (to.x - from.x) * f, from.y + (to.y - from.y) * f); }
                Veil(dl, p, 10, w * 0.115f, kLinkDeep, 0.80f * fade, 0.18f);
                Veil(dl, p, 10, w * 0.045f, kLinkMid, 0.95f * fade, 0.18f);
            }
            const float zi = XSmooth(0.18f, 0.50f, t) * out;
            if (!full) Pool(dl, l.v.z[i], w * 0.16f, kLinkDeep, 0.40f * zi);
            else if (l.only < 0) Aura(dl, l.v.z[i], w * 0.75f, kLinkDeep, 0.95f * zi, l.t, l.v.key + (uint32_t)i, OneAll);
            else { Swell(dl, l.v.z[i], (t - 0.20f) / 0.62f, w * 0.34f, w * 0.050f, kLinkMid, 0.95f, l.v.key + (uint32_t)i); Aura(dl, l.v.z[i], w * 0.75f, kLinkDeep, 1.10f * zi, l.t, l.v.key + (uint32_t)i, OneAll); }
        }
        zonefx::Additive(dl, false);
    }
}

static float QuakeFront(float s) { return s <= 0.0f ? 0.0f : 7.6f * (1.0f - std::exp(-s * 1.75f)); }      // how far the last blow's wave has gone, in card heights
// ── A blow in the attacker's Attribute ───────────────────────────────────────
// Over the cards, what it does to the target; on the table under them, the mark it leaves.
struct XBlow { float x, y, ux, uy, r, p, t, tilt; int a; uint32_t seed; bool mark; };
static std::vector<XBlow> g_blows;
static constexpr float kBlowDur = 0.95f, kMarkDur = 2.40f;
void AttrBlow(uint32_t attr, float x, float y, float ux, float uy, float card_h, float power, float tilt, bool mark) {
    const int ix = AttrIx(attr);
    if (ix < 0) return;
    if (g_blows.size() >= 4) g_blows.erase(g_blows.begin());
    const XBlow b{ x, y, ux, uy, card_h * (0.62f + 0.40f * power), power, 0.0f, tilt, ix, (uint32_t)(SummonRand01() * 1.0e6f), mark };
    g_blows.push_back(b);
    auto put = [&](float a, float sp, float at) { FxP* p = FxNew(); if (p) { p->x = x + std::cos(a) * at; p->y = y + std::sin(a) * at; p->vx = std::cos(a) * sp + ux * b.r * 0.8f; p->vy = std::sin(a) * sp + uy * b.r * 0.8f; } return p; };
    const AttrLook& c = kAttr[ix];
    const ImU32 pale = XCol(c.pale[0], c.pale[1], c.pale[2], 1.0f), mid = XCol(c.mid[0], c.mid[1], c.mid[2], 1.0f), deep = XCol(c.deep[0], c.deep[1], c.deep[2], 1.0f);
    const int n = ix == 0 ? 15 : ix == 1 ? 18 : ix == 2 ? 14 : 0;
    for (int i = 0; i < n; ++i) {
        const float an = FxR(0.0f, 6.2831853f);
        FxP* p = put(an, b.r * FxR(0.9f, 3.0f), b.r * FxR(0.05f, 0.25f)); if (!p) break;
        p->c0 = pale; p->c1 = mid; p->c2 = deep;
        if (ix == 0)      { p->flags = kFxShard; p->vy -= b.r * FxR(0.8f, 2.2f); p->grav = b.r * 9.0f; p->drag = 0.8f; p->life = FxR(0.40f, 0.70f); p->r0 = b.r * FxR(0.012f, 0.034f); p->r1 = p->r0 * 0.8f; p->alpha = 0.95f; p->c0 = IM_COL32(164, 132, 98, 255); p->c1 = IM_COL32(108, 82, 58, 255); p->c2 = IM_COL32(52, 40, 32, 255); }
        else if (ix == 1) { p->vy -= b.r * FxR(1.0f, 2.6f); p->grav = b.r * 9.5f; p->drag = 0.6f; p->life = FxR(0.34f, 0.62f); p->r0 = b.r * FxR(0.007f, 0.016f); p->r1 = p->r0 * 0.6f; p->alpha = 0.85f; }
        else              { p->vy -= b.r * FxR(0.4f, 1.6f); p->grav = -b.r * 1.6f; p->turb = b.r * 1.6f; p->drag = 1.7f; p->life = FxR(0.35f, 0.80f); p->r0 = b.r * FxR(0.006f, 0.014f); p->r1 = p->r0 * 0.3f; p->alpha = 0.95f; }
    }
    if (ix == 0 || ix == 2)                                    // dust, or smoke
        for (int i = 0; i < 7; ++i) {
            FxP* p = put(FxR(0.0f, 6.2831853f), b.r * FxR(0.5f, 1.5f), b.r * FxR(0.05f, 0.30f)); if (!p) break;
            p->flags = kFxSoft; p->drag = 3.2f; p->grav = -b.r * 0.6f; p->turb = b.r * 0.5f; p->life = FxR(0.55f, 1.05f); p->r0 = b.r * FxR(0.12f, 0.20f); p->r1 = p->r0 * 2.3f; p->alpha = ix ? 0.10f : 0.15f;
            p->c0 = ix ? IM_COL32(120, 70, 50, 255) : IM_COL32(176, 146, 112, 255); p->c1 = ix ? IM_COL32(64, 50, 50, 255) : IM_COL32(120, 98, 78, 255); p->c2 = IM_COL32(44, 38, 38, 255);
        }
}
// A crescent of light: round (x,y), `half` of a turn to each side of `dir`, thick in the middle.
static void Crescent(ImDrawList* dl, float x, float y, float dir, float half, float rad, float th, float squash, const float c[3], float al, float from, float to) {
    if (al < 0.004f) return;
    const int N = 30, A = 7;
    static const float across[A] = { -1.0f, -0.60f, -0.26f, 0.0f, 0.22f, 0.55f, 1.0f }, lit[A] = { 0.0f, 0.12f, 0.50f, 1.0f, 0.55f, 0.16f, 0.0f };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float ca = std::cos(dir), sa = std::sin(dir);
    dl->PrimReserve(N * (A - 1) * 6, (N + 1) * A);
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int i = 0; i <= N; ++i) {
        const float f = (float)i / N, s = (f * 2.0f - 1.0f) * half, body = std::sin(f * 3.14159265f), show = XSmooth(from - 0.22f, from, f) * (1.0f - XSmooth(to, to + 0.10f, f));
        for (int j = 0; j < A; ++j) {
            const float r = rad + th * body * across[j], lx = std::cos(s) * r - rad, ly = std::sin(s) * r * squash;
            dl->PrimWriteVtx(ImVec2(x + ca * lx - sa * ly, y + sa * lx + ca * ly), uv, XCol(c[0], c[1], c[2], al * lit[j] * std::pow(body, 0.6f) * show));
        }
    }
    for (int i = 0; i < N; ++i)
        for (int j = 0; j + 1 < A; ++j) {
            const unsigned int k = b + (unsigned)(i * A + j), m = k + A;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}
static void DrawBlow(ImDrawList* dl, const XBlow& b) {
    const float u = b.t / kBlowDur;
    if (u >= 1.0f) return;
    const AttrLook& c = kAttr[b.a];
    const float eo = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), fl = std::exp(-b.t * 13.0f), fd = (1.0f - u) * (1.0f - u);
    auto mix = [](const float* p, const float* q, float k, float al) { return XCol(p[0] + (q[0] - p[0]) * k, p[1] + (q[1] - p[1]) * k, p[2] + (q[2] - p[2]) * k, al); };
    if (b.a == 5) {                                            // DARK: it swallows the light round it, then lets go
        const float in = XSmooth(0.0f, 0.24f, b.t), out = XSmooth(0.24f, 0.62f, b.t), rad = b.r * (0.95f - 0.52f * in + 0.55f * out), al = XSmooth(0.0f, 0.05f, b.t) * (1.0f - XSmooth(0.26f, 0.72f, b.t));
        Disc(dl, 48, 10, [&](float a, float r) { const float k = rad * r * (0.86f + 0.28f * Round(a, 1.6f, b.t * 1.2f, b.seed)); return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k); },
             [&](float, float r) { return XCol(6.0f, 2.0f, 14.0f, 0.94f * al * (1.0f - XSmooth(0.35f, 1.0f, r))); });
        zonefx::Additive(dl, true);
        // Violet arms winding into it.
        Disc(dl, 72, 12, [&](float a, float r) { const float k = rad * (0.30f + 1.05f * r); return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k); },
             [&](float a, float r) {
                const float arm = 0.5f + 0.5f * std::sin(a * 3.0f + r * 5.5f + b.t * 15.0f), n = Round(a, 2.2f, r * 1.3f + b.t * 1.5f, b.seed + 3u);
                const float k = std::sin(r * 3.14159265f) * std::sin(std::min(1.0f, r * 1.6f) * 1.5707963f) * (arm * arm * 0.85f + 0.55f * n * n) * al;
                return mix(c.deep, c.mid, std::min(1.0f, k * 1.7f), std::min(0.95f, k * 1.35f)); });
        Bloom(dl, b.x, b.y, rad * 0.34f, c.pale, 0.55f * in * (1.0f - XSmooth(0.26f, 0.50f, b.t)));
        zonefx::Additive(dl, false);
        return;
    }
    zonefx::Additive(dl, true);
    if (b.a == 2) {                                            // FIRE: a ball of it, eaten away from inside as it climbs
        const float rad = b.r * (0.24f + 0.60f * eo);
        Bloom(dl, b.x, b.y, b.r * 1.25f, c.deep, 0.55f * fd + 0.35f * fl);
        for (int pass = 0; pass < 2; ++pass)
            Disc(dl, 56, 13, [&](float a, float r) {
                    const float n = Round(a, 1.7f, b.t * 1.5f + (float)pass, b.seed), k = rad * r * (0.68f + 0.66f * n) * (pass ? 0.72f : 1.0f), up = std::max(0.0f, -std::sin(a));
                    return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k * (0.92f + 0.34f * up) - b.r * 0.30f * u * r); },
                [&](float a, float r) {
                    const float n = Round(a, 2.9f, r * 2.3f - b.t * 2.3f, b.seed + 5u), hole = XSmooth(u * 1.30f - 0.24f, u * 1.30f + 0.12f, r + 0.40f * (n - 0.5f));
                    const float k = hole * (1.0f - XSmooth(0.62f, 1.0f, r)) * (1.0f - XSmooth(0.40f, 1.0f, u)) * (0.40f + 0.95f * n);
                    return pass ? mix(c.mid, c.pale, std::min(1.0f, k * k * (0.80f - u)), std::min(0.95f, 0.46f * k)) : mix(c.deep, c.mid, std::min(1.0f, 0.8f * k * k), std::min(0.95f, 0.80f * k)); });
        Bloom(dl, b.x, b.y, b.r * 0.40f, c.pale, 0.55f * fl);
    } else if (b.a == 1) {                                     // WATER: it breaks over the target, and is thrown outward
        const float rad = b.r * (0.22f + 0.80f * eo), rise = b.r * 0.24f * std::sin(std::min(1.0f, u * 1.15f) * 3.14159265f), sq = 0.45f + 0.55f * b.tilt;
        Bloom(dl, b.x, b.y, b.r * 1.10f, c.deep, 0.50f * fl + 0.26f * fd, b.tilt);
        for (int pass = 0; pass < 2; ++pass)
            Disc(dl, 72, 14, [&](float a, float r) {
                    const float n = Round(a, 2.3f, b.t * 0.7f + (float)pass * 0.6f, b.seed), k = rad * r * (0.80f + 0.42f * n) * (pass ? 0.90f : 1.0f), up = std::max(0.0f, -std::sin(a));
                    return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k * sq - rise * r * (0.55f + 0.75f * up)); },
                [&](float a, float r) {
                    // A sheet of it, streaming outward, thinning from the middle, with the foam along its edge.
                    const float str = Round(a, 5.0f, r * 1.1f - b.t * 1.9f, b.seed + 5u), n = Round(a, 2.6f, r * 2.0f - b.t * 1.2f, b.seed + 9u);
                    const float sheet = XSmooth(u * 1.45f - 0.30f, u * 1.45f + 0.16f, r + 0.22f * (n - 0.5f)) * (1.0f - XSmooth(0.74f, 1.0f, r)) * (0.16f + 0.90f * str * n);
                    const float e = (r - 0.76f) / 0.15f, foam = std::exp(-e * e) * (0.10f + 1.05f * str * str) * (1.0f - XSmooth(0.90f, 1.0f, r)), al = 1.0f - XSmooth(0.30f, 0.95f, u);
                    return pass ? mix(c.mid, c.pale, std::min(1.0f, foam * 1.2f), std::min(0.85f, (0.62f * foam + 0.14f * sheet) * al)) : mix(c.deep, c.mid, std::min(1.0f, 0.35f + 0.6f * sheet), std::min(0.90f, (0.95f * sheet + 0.45f * foam) * al)); });
        Bloom(dl, b.x, b.y, b.r * 0.40f, c.pale, 0.55f * fl, 0.5f + 0.5f * b.tilt);
    } else if (b.a == 3) {                                     // WIND: a gust goes through it, and two cuts ride on it
        const float base = std::atan2(b.uy, b.ux), rad0 = b.r * (0.40f + 0.78f * eo);
        Bloom(dl, b.x, b.y, b.r * 0.95f, c.deep, 0.42f * fl + 0.12f * fd);
        Disc(dl, 64, 11, [&](float a, float r) { const float k = rad0 * (0.18f + 0.92f * r) * (0.90f + 0.22f * Round(a, 1.8f, b.t, b.seed)); return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k * (0.45f + 0.55f * b.tilt)); },
             [&](float a, float r) { const float n = Round(a - r * 1.7f - b.t * 5.5f, 2.6f, r * 0.8f, b.seed + 4u), k = std::sin(r * 3.14159265f) * XSmooth(0.36f, 0.95f, n) * fd * XSmooth(0.0f, 0.08f, b.t); return mix(c.deep, c.mid, std::min(1.0f, k * 1.4f), std::min(0.70f, 0.95f * k)); });
        static const float off[2] = { -0.30f, 0.16f }, lean[2] = { 0.62f, 0.50f };
        for (int i = 0; i < 2; ++i) {
            const float s = (b.t - 0.085f * (float)i) / 0.50f;
            if (s <= 0.0f || s >= 1.0f) continue;
            const float d = base + lean[i], go = b.r * (off[i] + 0.46f * (1.0f - (1.0f - s) * (1.0f - s))), rad = b.r * 1.10f, a = 1.0f - XSmooth(0.30f, 1.0f, s), sweep = XSmooth(0.0f, 0.30f, s) * 1.25f, tail = XSmooth(0.30f, 1.0f, s) * 0.7f;
            const float cx = b.x + std::cos(d) * go, cy = b.y + std::sin(d) * go;
            Crescent(dl, cx - std::cos(d) * b.r * 0.09f, cy - std::sin(d) * b.r * 0.09f, d, 0.86f, rad, b.r * 0.34f, 1.0f, c.deep, 0.62f * a, tail, sweep);      // the air it drags along
            Crescent(dl, cx, cy, d, 0.86f, rad, b.r * 0.17f, 1.0f, c.mid, 0.66f * a, tail, sweep);
            Crescent(dl, cx, cy, d, 0.78f, rad, b.r * 0.070f, 1.0f, c.pale, 0.80f * a * a, tail, sweep);
        }
    } else if (b.a == 0) {                                     // EARTH: the weight of it, and the dust driven out
        const float rad = b.r * (0.30f + 0.85f * eo);
        Bloom(dl, b.x, b.y, b.r * 1.00f, c.deep, 0.60f * fl + 0.14f * fd, 0.5f + 0.5f * b.tilt);
        Disc(dl, 56, 9, [&](float a, float r) { const float k = rad * (0.30f + 0.70f * r) * (0.82f + 0.36f * Round(a, 2.0f, 0.0f, b.seed)); return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k * b.tilt); },
             [&](float a, float r) { const float n = Round(a, 3.0f, r * 1.2f - b.t, b.seed + 2u), k = std::sin(r * 3.14159265f) * (0.18f + 0.95f * n * n) * fd; return mix(c.deep, c.mid, r, std::min(0.9f, 0.80f * k)); });
        Bloom(dl, b.x, b.y, b.r * 0.38f, c.pale, 0.55f * fl);
        zonefx::Additive(dl, false);                           // and it stands up in a wall round the blow
        Disc(dl, 64, 11, [&](float a, float r) { const float up = std::max(0.0f, -std::sin(a)), k = rad * (0.42f + 0.78f * r) * (0.84f + 0.34f * Round(a, 2.2f, b.t * 0.4f, b.seed + 7u)); return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k * b.tilt - b.r * 0.20f * eo * r * (0.4f + up)); },
             [&](float a, float r) { const float n = 0.6f * Round(a, 2.8f, r * 1.6f - b.t * 0.9f, b.seed + 11u) + 0.4f * Round(a, 6.0f, r * 3.0f - b.t * 1.3f, b.seed + 12u), k = std::sin(std::pow(r, 0.8f) * 3.14159265f) * XSmooth(0.24f, 0.80f, n) * XSmooth(0.0f, 0.07f, b.t) * (1.0f - XSmooth(0.28f, 1.0f, u)); return XCol(74.0f + 84.0f * n, 58.0f + 68.0f * n, 42.0f + 50.0f * n, std::min(0.85f, 0.80f * k)); });
        return;
    } else {                                                   // LIGHT and DIVINE: a flare
        const float open = XSmooth(0.0f, 0.10f, b.t), hold = 1.0f - XSmooth(0.22f, 0.85f, u), big = b.a == 6 ? 1.22f : 1.0f;
        Bloom(dl, b.x, b.y, b.r * 1.55f * big, c.deep, 0.50f * open * hold);
        Disc(dl, 96, 10, [&](float a, float r) { const float k = b.r * big * (0.35f + 1.35f * eo) * r; return ImVec2(b.x + std::cos(a) * k, b.y + std::sin(a) * k); },
             [&](float a, float r) {
                const float n = Round(a, 3.6f, 0.10f * b.t, b.seed), ray = XSmooth(0.46f, 0.92f, n) + 0.45f * XSmooth(0.35f, 0.85f, Round(a, 7.5f, 0.2f * b.t, b.seed + 5u));
                const float k = ray * std::pow(1.0f - r, 1.35f) * XSmooth(0.0f, 0.12f, r) * open * hold;
                return mix(c.mid, c.pale, 0.8f * (1.0f - r), std::min(0.62f, 0.68f * k)); });
        Bloom(dl, b.x, b.y, b.r * 0.72f * big, c.mid, 0.30f * open * hold);
        Bloom(dl, b.x, b.y, b.r * 0.34f * big, c.pale, 0.22f * open * hold);
    }
    zonefx::Additive(dl, false);
}
// The table afterwards: scorched, wet, swept, cracked, lit or darkened.
static void DrawMark(ImDrawList* dl, const XBlow& b) {
    if (!b.mark) return;
    const float u = b.t / kMarkDur;
    const AttrLook& c = kAttr[b.a];
    const float in = XSmooth(0.0f, 0.10f, b.t), out = 1.0f - XSmooth(0.45f, 1.0f, u);
    auto lay = [&](float a, float r) { return ImVec2(b.x + std::cos(a) * r, b.y + std::sin(a) * r * b.tilt); };
    if (b.a == 0) {
        // Cracks running out from under it: dark, with the heat of the blow in them for a moment.
        const int M = 9, N = 9;
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        const float grow = XSmooth(0.0f, 0.16f, b.t), heat = std::exp(-b.t * 1.7f) * in;
        for (int pass = 0; pass < 3; ++pass) {                 // a soft shade, the crack, the light in it
            if (pass == 2) { if (heat < 0.02f) break; zonefx::Additive(dl, true); }
            for (int i = 0; i < M + 5; ++i) {
                const bool twig = i >= M;
                const int  of = twig ? (i - M) * 2 : i;
                const float a0 = 6.2831853f * ((float)of + 0.75f * XHash(of, 1, b.seed)) / (float)M, len = b.r * (0.80f + 0.62f * XHash(of, 2, b.seed)) * grow;
                float a = a0, x = 0.0f, y = 0.0f; ImVec2 p[N + 1];
                float r0 = b.r * 0.10f;
                for (int k = 0; k <= N; ++k) {
                    p[k] = ImVec2(std::cos(a0) * r0 + x, std::sin(a0) * r0 + y);
                    a = a0 + 1.05f * (XHash(of, 10 + k, b.seed) - 0.5f) * (k & 1 ? 1.0f : -1.0f) * 1.3f;
                    x += std::cos(a) * len / N; y += std::sin(a) * len / N;
                }
                if (twig) {                                    // off the side of one of them
                    const ImVec2 s = p[4]; const float ta = a0 + (XHash(of, 40, b.seed) < 0.5f ? -0.85f : 0.85f);
                    for (int k = 0; k <= N; ++k) { const float f = (float)k / N * len * 0.42f, j = b.r * 0.035f * (XHash(of, 50 + k, b.seed) - 0.5f) * (k ? 1.0f : 0.0f); p[k] = ImVec2(s.x + std::cos(ta) * f - std::sin(ta) * j, s.y + std::sin(ta) * f + std::cos(ta) * j); }
                }
                dl->PrimReserve(N * 12, (N + 1) * 3);
                const unsigned int v0 = dl->_VtxCurrentIdx;
                for (int k = 0; k <= N; ++k) {
                    const ImVec2 &q0 = p[std::max(0, k - 1)], &q1 = p[std::min(N, k + 1)];
                    float dx = q1.x - q0.x, dy = q1.y - q0.y; const float l = std::max(0.01f, std::sqrt(dx * dx + dy * dy)); dx /= l; dy /= l;
                    const float f = (float)k / N, taper = (1.0f - f) * (0.75f + 0.5f * XHash(of, 70 + k, b.seed)) * (twig ? 0.55f : 1.0f), hw = b.r * (pass == 0 ? 0.075f : pass == 1 ? 0.024f : 0.040f) * (0.12f + taper);
                    const ImU32 col = pass == 0 ? XCol(0, 0, 0, 0.34f * out * in * (1.0f - 0.6f * f)) : pass == 1 ? XCol(5.0f, 3.0f, 3.0f, 0.95f * out * in) : XCol(c.mid[0], c.mid[1] * 0.80f, c.mid[2] * 0.6f, 0.85f * heat * (1.0f - f));
                    const ImU32 rim = pass == 1 ? XCol(112.0f, 86.0f, 64.0f, 0.34f * out * in * (1.0f - 0.7f * f)) : (col & ~IM_COL32_A_MASK);
                    auto lp = [&](float o) { return ImVec2(b.x + p[k].x - dy * o, b.y + (p[k].y + dx * o) * b.tilt); };
                    dl->PrimWriteVtx(lp(-hw), uv, rim); dl->PrimWriteVtx(lp(0.0f), uv, col); dl->PrimWriteVtx(lp(hw), uv, rim);
                }
                for (int k = 0; k < N; ++k)
                    for (int s = 0; s < 2; ++s) {
                        const unsigned int g = v0 + (unsigned)(k * 3 + s), h = g + 3;
                        dl->PrimWriteIdx((ImDrawIdx)g); dl->PrimWriteIdx((ImDrawIdx)(g + 1)); dl->PrimWriteIdx((ImDrawIdx)(h + 1));
                        dl->PrimWriteIdx((ImDrawIdx)g); dl->PrimWriteIdx((ImDrawIdx)(h + 1)); dl->PrimWriteIdx((ImDrawIdx)h);
                    }
            }
            if (pass == 2) zonefx::Additive(dl, false);
        }
        return;
    }
    if (b.a == 2 || b.a == 5) {                                // scorched, or left in shadow
        const bool dark = b.a == 5;
        const float rad = b.r * 1.12f, spin = dark ? b.t * 1.1f : 0.0f;
        Disc(dl, 56, 11, [&](float a, float r) { return lay(a, rad * r * (0.72f + 0.50f * Round(a, 2.2f, 0.0f, b.seed))); },
             [&](float a, float r) { const float n = Round(a + r * (dark ? 2.2f : 0.0f) + spin, 3.0f, r * 1.7f, b.seed + 4u); return XCol(dark ? 8.0f : 12.0f, dark ? 3.0f : 5.0f, dark ? 18.0f : 3.0f, 0.88f * in * out * (1.0f - XSmooth(0.30f, 1.0f, r + 0.22f * (n - 0.5f)))); });
        const float heat = dark ? 0.55f * out * in : std::exp(-b.t * 1.5f) * in;
        zonefx::Additive(dl, true);
        Disc(dl, 72, 13, [&](float a, float r) { return lay(a, rad * r * (0.72f + 0.50f * Round(a, 2.2f, 0.0f, b.seed))); },
             [&](float a, float r) {
                const float n = Round(a + r * (dark ? 3.0f : 0.0f) + spin, 4.2f, r * 2.2f, b.seed + 4u), e = (r - 0.66f + 0.5f * (n - 0.5f)) / 0.15f;
                const float k = heat * std::exp(-e * e) * (0.30f + 0.85f * n) * (1.0f - XSmooth(0.86f, 1.0f, r));
                return XCol(c.deep[0] + (c.mid[0] - c.deep[0]) * k, c.deep[1] + (c.mid[1] - c.deep[1]) * k, c.deep[2] + (c.mid[2] - c.deep[2]) * k, std::min(0.9f, k)); });
        zonefx::Additive(dl, false);
        return;
    }
    zonefx::Additive(dl, true);
    if (b.a == 1 || b.a == 3)                                  // ripples; or the dust swept round
        for (int i = 0; i < 3; ++i) {
            const float s = (b.t - 0.16f * (float)i) / 1.25f;
            if (s <= 0.0f || s >= 1.0f) continue;
            const float at = b.r * (0.35f + 0.95f * (1.0f - (1.0f - s) * (1.0f - s))), th = b.r * (0.10f + 0.10f * s), k = XSmooth(0.0f, 0.12f, s) * (1.0f - s) * (1.0f - s) * (1.0f - 0.22f * (float)i);
            Disc(dl, 56, 8, [&](float a, float r) { return lay(a, at + th * (r * 2.0f - 1.0f)); },
                 [&](float a, float r) { const float e = r * 2.0f - 1.0f, n = Round(a + (b.a == 3 ? s * 3.0f : 0.0f), 2.0f, 0.4f * (float)i, b.seed), g = std::exp(-e * e * 3.2f) * (1.0f - e * e) * k * (b.a == 3 ? 0.10f + 1.30f * n * n : 0.55f + 0.55f * n); return XCol(c.deep[0] + (c.mid[0] - c.deep[0]) * g, c.deep[1] + (c.mid[1] - c.deep[1]) * g, c.deep[2] + (c.mid[2] - c.deep[2]) * g, std::min(0.9f, 0.90f * g)); });
        }
    else                                                       // light lying there a while
        Disc(dl, 40, 10, [&](float a, float r) { return lay(a, b.r * 1.35f * r); },
             [&](float a, float r) { const float g = std::exp(-r * r * 3.4f) * (1.0f - r * r) * in * (1.0f - XSmooth(0.05f, 0.75f, u)) * (0.80f + 0.35f * Round(a, 1.5f, r - b.t * 0.3f, b.seed)); return XCol(c.deep[0], c.deep[1], c.deep[2], std::min(0.8f, 0.62f * g)); });
    zonefx::Additive(dl, false);
}
void Dusk(ImDrawList* dl, float k, ImVec2 a, ImVec2 b, float r, float tilt, ImVec2 mn, ImVec2 mx, float soft_left, const ImVec4* lit, int nlit) {
    if (k < 0.004f || r < 1.0f) return;
    const int NX = nlit > 0 ? 96 : 56, NY = nlit > 0 ? 54 : 34;       // a spot is smaller than the pool round the blow
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float dx = b.x - a.x, dy = (b.y - a.y) / tilt, l2 = std::max(1.0f, dx * dx + dy * dy);
    dl->PrimReserve(NX * NY * 6, (NX + 1) * (NY + 1));
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int j = 0; j <= NY; ++j)
        for (int i = 0; i <= NX; ++i) {
            const ImVec2 p(mn.x + (mx.x - mn.x) * (float)i / NX, mn.y + (mx.y - mn.y) * (float)j / NY);
            const float px = p.x - a.x, py = (p.y - a.y) / tilt, s = std::min(1.0f, std::max(0.0f, (px * dx + py * dy) / l2));
            const float ex = px - dx * s, ey = py - dy * s, d = std::sqrt(ex * ex + ey * ey) / r;
            float dark = 0.80f * XSmooth(0.55f, 2.70f, d) * k * XSmooth(0.0f, soft_left, p.x - mn.x);
            for (int q = 0; q < nlit; ++q) {
                const float lx = p.x - lit[q].x, ly = p.y - lit[q].y, e = std::sqrt(lx * lx + ly * ly) / lit[q].z;
                if (e < 1.0f) dark *= 1.0f - 0.92f * lit[q].w * (1.0f - XSmooth(0.45f, 1.0f, e));
            }
            dl->PrimWriteVtx(p, uv, XCol(5.0f, 2.0f, 6.0f, dark));
        }
    for (int j = 0; j < NY; ++j)
        for (int i = 0; i < NX; ++i) {
            const unsigned int p = v0 + (unsigned)(j * (NX + 1) + i), m = p + NX + 1;
            const unsigned int t[6] = { p, p + 1, m + 1, p, m + 1, m };
            for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
        }
}
void DrawBlows(ImDrawList* dl, float dt) {
    for (size_t i = 0; i < g_blows.size(); ) {
        g_blows[i].t += dt;
        if (g_blows[i].t >= (g_blows[i].mark ? kMarkDur : kBlowDur)) { g_blows.erase(g_blows.begin() + (long)i); continue; }
        DrawBlow(dl, g_blows[i++]);
    }
}
// ── The Arrow attack style ───────────────────────────────────────────────────
// Its picture (assets/ui/fx/attack_spear.png, tools/fx-plan/bake_attack_spear.py): the
// stream over the head over the heat in the head.
void Spear(ImDrawList* dl, const SpearView& v) {
    const float dx = v.b.x - v.a.x, dy = v.b.y - v.a.y, dist = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    const float al = std::min(1.0f, std::max(0.0f, v.al)), hot = std::min(1.0f, std::max(0.0f, v.hot));
    if (al < 0.01f || v.tip <= v.tail + 0.002f) return;
    const float px = -dy / dist, py = dx / dist, stand = std::sqrt(std::max(0.0f, 1.0f - v.tilt * v.tilt)), rise = v.h * 0.30f * stand;
    auto at = [&](float u, bool ground) {                      // over the table, or its shadow on it
        const float c = std::min(1.0f, std::max(0.0f, u)), arc = 4.0f * c * (1.0f - c);
        ImVec2 p(v.a.x + dx * u + px * v.bow * arc, v.a.y + dy * u + py * v.bow * arc);
        if (!ground) p.y -= rise * arc + v.h * 0.05f * stand;
        return p; };
    const float grown = std::min(1.0f, (v.tip - v.tail) * dist / (v.h * 0.60f)), hl = v.h * 0.74f * (0.45f + 0.55f * grown);
    const ImVec2 tip = at(v.tip, false);
    // The head lies along the way it is going there.
    const float ub = v.tip - hl * 0.86f / dist;
    const ImVec2 q0 = at(ub, false);
    float hx = tip.x - q0.x, hy = tip.y - q0.y; const float ln = std::max(0.01f, std::sqrt(hx * hx + hy * hy)); hx /= ln; hy /= ln;
    // ── The stream ──
    const int N = 48;
    const float ue = v.tip - hl * 0.52f / dist;                // it runs in under the head
    ImVec2 P[N + 1], G[N + 1]; float S01[N + 1], HW[N + 1], AL[N + 1], wide[N + 1], soft[N + 1];
    float run = 0.0f;
    const bool body = ue > v.tail + 0.004f;
    const float hw = v.h * 0.108f;
    if (body) {
        for (int i = 0; i <= N; ++i) {
            const float f = (float)i / N, u = v.tail + (ue - v.tail) * f;
            P[i] = at(u, false); G[i] = at(u, true);
            if (i) { const float ex = P[i].x - P[i - 1].x, ey = P[i].y - P[i - 1].y; run += std::sqrt(ex * ex + ey * ey); }
            S01[i] = run;
            HW[i] = hw * (0.22f + 0.78f * XSmooth(0.0f, 0.62f, f)) * (1.0f - 0.30f * XSmooth(0.80f, 1.0f, f));
            AL[i] = al * XSmooth(0.0f, 0.20f, f); wide[i] = HW[i] * 2.3f; soft[i] = AL[i];
        }
        float dark[N + 1], dw[N + 1]; static const float black[3] = { 0.0f, 0.0f, 0.0f };
        for (int i = 0; i <= N; ++i) { dw[i] = HW[i] * 1.9f; dark[i] = 0.46f * AL[i]; G[i].y += v.h * 0.02f; }
        Band(dl, G, dw, dark, N + 1, black);
    }
    const ImVec2 hs = at(v.tip - hl * 0.45f / dist, true);
    Bloom(dl, hs.x, hs.y + v.h * 0.03f, hl * 0.62f, 0.0f, 0.0f, 0.0f, 0.55f * al * grown, 0.70f);
    static const float kDeep[3] = { 150.0f, 12.0f, 30.0f }, kMid[3] = { 236.0f, 52.0f, 48.0f }, kGold[3] = { 255.0f, 202.0f, 122.0f };
    if (body) {
        zonefx::Additive(dl, true);
        for (int i = 0; i <= N; ++i) soft[i] = AL[i] * (0.40f + 0.25f * hot);
        Band(dl, P, wide, soft, N + 1, kDeep);
        zonefx::Additive(dl, false);
    }
    const ImTextureID str = body ? textures::GetUIScaled("fx/attack_spear", (int)(hw * 2.0f * 4.0f)) : (ImTextureID)0;
    if (str) {
        // The picture repeats every so often along it, and streams toward the head.
        const float tile = v.h * 1.70f, now = (float)std::fmod(ImGui::GetTime() * (0.85 + 0.9 * hot), 1000.0);
        const int A = 6;
        for (int pass = 0; pass < 2; ++pass) {                 // what it is made of, then the light in it
            if (pass) zonefx::Additive(dl, true);
            dl->PushTexture(str);
            const float shift = pass ? now * 1.55f + 0.37f : now;
            auto row = [&](float s, float cell) {              // one line across it, s along it
                int i = 0; while (i < N - 1 && S01[i + 1] < s) ++i;
                const float f = std::min(1.0f, std::max(0.0f, (s - S01[i]) / std::max(0.001f, S01[i + 1] - S01[i])));
                const int i0 = std::max(0, i - 1), i1 = std::min(N, i + 2);
                float tx = P[i1].x - P[i0].x, ty = P[i1].y - P[i0].y; const float l = std::max(0.01f, std::sqrt(tx * tx + ty * ty)); tx /= l; ty /= l;
                const ImVec2 c(P[i].x + (P[i + 1].x - P[i].x) * f, P[i].y + (P[i + 1].y - P[i].y) * f);
                const float w = HW[i] + (HW[i + 1] - HW[i]) * f, a = AL[i] + (AL[i + 1] - AL[i]) * f, x = (32.0f + 960.0f * std::min(1.0f, std::max(0.0f, s / tile - shift - cell))) / 1024.0f;
                const float to = s / std::max(1.0f, run), beat = 0.5f + 0.5f * std::sin((to * 5.0f - now * 4.4f));      // it pulses toward the head
                for (int j = 0; j <= A; ++j) {
                    const float o = ((float)j / A) * 2.0f - 1.0f, mid = 1.0f - o * o;
                    const float heat = std::min(1.0f, (0.18f + 0.62f * to * to + 0.35f * hot) * mid + 0.22f * beat * mid);
                    const ImU32 col = pass ? XCol(kMid[0] + (kGold[0] - kMid[0]) * heat, kMid[1] + (kGold[1] - kMid[1]) * heat, kMid[2] + (kGold[2] - kMid[2]) * heat, std::min(1.0f, a * (0.62f + 0.40f * heat)))
                                           : XCol(150.0f + 40.0f * heat, 14.0f + 26.0f * heat, 26.0f + 10.0f * heat, a * 0.92f);
                    dl->PrimWriteVtx(ImVec2(c.x - ty * w * o, c.y + tx * w * o), ImVec2(x, 0.002f + 0.246f * ((float)j / A)), col);
                }
            };
            // Cut where the picture starts over, so that no piece of it spans the join.
            float s = 0.0f; const float step = std::max(3.0f, run / (float)N);
            for (int guard = 0; s < run - 0.01f && guard < 400; ++guard) {
                const float cell = std::floor((s + 0.02f) / tile - shift), next = (cell + 1.0f + shift) * tile, e = std::min(run, std::min(s + step, next));
                dl->PrimReserve(A * 6, (A + 1) * 2);
                const unsigned int b = dl->_VtxCurrentIdx;
                row(s, cell); row(e, cell);
                for (int j = 0; j < A; ++j) { const unsigned int k = b + (unsigned)j, m = k + A + 1; const unsigned int t[6] = { k, k + 1, m + 1, k, m + 1, m }; for (unsigned int x : t) dl->PrimWriteIdx((ImDrawIdx)x); }
                s = std::max(e, s + 0.02f);
            }
            dl->PopTexture();
            if (pass) zonefx::Additive(dl, false);
        }
    }
    // ── The head ──
    const ImVec2 hc(tip.x - hx * hl * 0.5f, tip.y - hy * hl * 0.5f);
    zonefx::Additive(dl, true);
    Bloom(dl, hc.x + hx * hl * 0.10f, hc.y + hy * hl * 0.10f, hl * 0.92f, kDeep, (0.62f + 0.38f * hot) * al * grown);
    zonefx::Additive(dl, false);
    const float side = (hx < 0.0f ? 1.0f : -1.0f) * hl * 0.25f;     // its lit face is the upper one
    const float sx = -hy * side * 1.0f, sy = hx * side;             // from its middle to the top of the picture
    const ImVec2 h[4] = { ImVec2(hc.x - hx * hl * 0.5f + sx, hc.y - hy * hl * 0.5f + sy), ImVec2(hc.x + hx * hl * 0.5f + sx, hc.y + hy * hl * 0.5f + sy),
                          ImVec2(hc.x + hx * hl * 0.5f - sx, hc.y + hy * hl * 0.5f - sy), ImVec2(hc.x - hx * hl * 0.5f - sx, hc.y - hy * hl * 0.5f - sy) };
    if (const ImTextureID pic = textures::GetUIScaled("fx/attack_spear", (int)(hl * 1.05f))) {
        auto part = [&](float v0, float v1, ImU32 c) { dl->AddImageQuad(pic, h[0], h[1], h[2], h[3], ImVec2(0.001f, v0), ImVec2(0.999f, v0), ImVec2(0.999f, v1), ImVec2(0.001f, v1), c); };
        part(0.2520f, 0.7480f, XCol(255.0f, 255.0f, 255.0f, al * std::min(1.0f, grown * 1.4f)));
        zonefx::Additive(dl, true);
        const float beat = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 4.4f - 5.0f);
        part(0.7520f, 0.9980f, XCol(255.0f, 118.0f + 80.0f * hot, 62.0f + 90.0f * hot, al * grown * std::min(1.0f, 0.22f + 0.22f * beat + 0.65f * hot)));
        zonefx::Additive(dl, false);
    } else dl->AddTriangleFilled(tip, h[0], h[3], XCol(170.0f, 20.0f, 36.0f, al));
}

// ── The blow that ends the duel ──────────────────────────────────────────────
// Where it lands the table breaks: a picture of it (assets/ui/fx/fracture.png, made by
// tools/fx-plan/bake_fracture.py) that splits outward in an instant, the attacker's light
// standing in the cracks. The view is drawn in on it, everything on the table is thrown by
// the wave that goes out from it (Quake), and dust rolls out after that.
struct XFinal { float x, y, r, tilt, t; int a; uint32_t seed; };
static XFinal g_final = { 0, 0, 0, 1, -1.0f, -1, 0 };
static float  g_lean = 0.0f;                                   // the view leaning in as it draws back
static ImVec2 g_lean_at;
static constexpr float kFinalDur = 4.2f;
static const float kBlowDeep[3] = { 150.0f, 26.0f, 20.0f }, kBlowMid[3] = { 255.0f, 132.0f, 70.0f }, kBlowPale[3] = { 255.0f, 236.0f, 206.0f };
void FinalLean(float k, float x, float y) { g_lean = k; if (k > 0.0f) g_lean_at = ImVec2(x, y); }
void FinalBlow(float x, float y, float card_h, float tilt, uint32_t attr) {
    g_final = XFinal{ x, y, card_h, tilt, 0.0f, AttrIx(attr), (uint32_t)(SummonRand01() * 1.0e6f) };
}
static void PushStop();
void FinalStop() { g_final.t = -1.0f; g_lean = 0.0f; PushStop(); }
float FinalAge() { return g_final.t; }
static void FinalLook(const float*& deep, const float*& mid, const float*& pale) {
    const bool own = g_final.a >= 0;
    deep = own ? kAttr[g_final.a].deep : kBlowDeep; mid = own ? kAttr[g_final.a].mid : kBlowMid; pale = own ? kAttr[g_final.a].pale : kBlowPale;
}
// On the table: the break, then the light in it.
static void DrawFinalMat(ImDrawList* dl) {
    const XFinal& f = g_final;
    if (f.t < 0.0f) return;
    const float R = f.r * 2.30f, out = 1.0f - XSmooth(kFinalDur - 0.9f, kFinalDur, f.t);
    const float front = 1.14f * (1.0f - std::exp(-(f.t + 0.022f) * 21.0f));       // out in one go, from the instant it lands
    const ImTextureID tex = textures::GetUIScaled("fx/fracture", (int)(R * 2.0f));
    if (!tex) return;
    const float *deep, *mid, *pale; FinalLook(deep, mid, pale);
    const int SP_ = 72, RN = 22;
    const float heat = 0.92f * std::exp(-f.t * 1.55f) + 0.20f * (0.85f + 0.15f * std::sin(f.t * 2.6f));
    for (int pass = 0; pass < 3; ++pass) {                     // the break, the light in it, and the white heart of that
        if (pass == 1) zonefx::Additive(dl, true);
        dl->PushTexture(tex);
        dl->PrimReserve(SP_ * RN * 6, SP_ * (RN + 1));
        const unsigned int b = dl->_VtxCurrentIdx;
        for (int i = 0; i < SP_; ++i) {
            const float a = 6.2831853f * (float)i / SP_, ca = std::cos(a), sa = std::sin(a);
            for (int k = 0; k <= RN; ++k) {
                const float r = (float)k / RN, seen = 1.0f - XSmooth(front - 0.10f, front + 0.01f, r);
                ImU32 c;
                if (pass == 0)      c = XCol(255.0f, 255.0f, 255.0f, out * seen);
                else if (pass == 1) { const float m = std::min(1.0f, heat); c = XCol(deep[0] + (mid[0] - deep[0]) * m, deep[1] + (mid[1] - deep[1]) * m, deep[2] + (mid[2] - deep[2]) * m, std::min(1.0f, 1.15f * heat) * out * seen); }
                else                c = XCol(pale[0], pale[1], pale[2], std::min(1.0f, 0.95f * std::exp(-f.t * 3.4f) * (1.0f - 0.8f * r)) * seen);
                // Slabs lifted by it: the nearer the middle, the further.
                const float up = f.r * 0.030f * std::exp(-r * 4.0f) * std::exp(-f.t * 5.0f);
                dl->PrimWriteVtx(ImVec2(f.x + ca * r * R, f.y + sa * r * R * f.tilt - up), ImVec2((0.5f + 0.4995f * ca * r) * 0.5f + (pass ? 0.5f : 0.0f), 0.5f + 0.4995f * sa * r), c);
            }
        }
        for (int i = 0; i < SP_; ++i)
            for (int k = 0; k < RN; ++k) {
                const unsigned int p = b + (unsigned)(i * (RN + 1) + k), n = b + (unsigned)(((i + 1) % SP_) * (RN + 1) + k);
                const unsigned int t[6] = { p, p + 1, n + 1, p, n + 1, n };
                for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
            }
        dl->PopTexture();
    }
    Bloom(dl, f.x, f.y, R * 0.62f, deep, 0.75f * std::min(1.0f, heat) * out, f.tilt);
    zonefx::Additive(dl, false);
}
// Over the cards: the flash of it, and the dust it drives out along the table.
void DrawFinal(ImDrawList* dl, float dt) {
    XFinal& f = g_final;
    if (f.t < 0.0f) return;
    f.t += dt;
    if (f.t >= kFinalDur) { f.t = -1.0f; return; }
    const float *deep, *mid, *pale; FinalLook(deep, mid, pale);
    const float s = f.t, u = s / 1.15f;
    if (u > 0.0f && u < 1.0f) {
        const float eo = 1.0f - std::pow(1.0f - u, 3.2f), sq = 0.35f + 0.65f * f.tilt;
        for (int layer = 0; layer < 2; ++layer) {
            const float rad = f.r * (0.45f + (layer ? 1.55f : 2.05f) * eo), al = XSmooth(0.0f, 0.05f, s) * std::pow(1.0f - u, 1.7f) * (layer ? 0.62f : 0.46f);
            const uint32_t sd = f.seed + 31u * (uint32_t)layer;
            Disc(dl, 112, 16, [&](float a, float r) {
                    const float k = rad * (0.10f + 0.90f * r) * (0.80f + 0.40f * Round(a, 2.4f, 0.25f * f.t, sd)), up = f.r * (layer ? 0.26f : 0.12f) * eo * std::sin(r * 3.14159265f) * (0.5f + 0.9f * Round(a, 3.1f, f.t * 0.5f, sd + 3u));
                    return ImVec2(f.x + std::cos(a) * k, f.y + std::sin(a) * k * sq - up); },
                 [&](float a, float r) {
                    const float n = 0.60f * Round(a, 4.2f, r * 2.1f - f.t * 1.3f, sd + 7u) + 0.40f * Round(a, 10.0f, r * 4.6f - f.t * 1.9f, sd + 8u);
                    const float body = XSmooth(0.05f + 0.55f * eo, 0.62f + 0.22f * eo, r) * (1.0f - XSmooth(0.74f, 1.0f, r)) * XSmooth(0.26f, 0.74f, n), lit = std::exp(-s * 5.0f) * 0.55f;
                    return XCol(92.0f + 70.0f * n + (mid[0] - 92.0f) * lit, 86.0f + 66.0f * n + (mid[1] - 86.0f) * lit, 88.0f + 66.0f * n + (mid[2] - 88.0f) * lit, std::min(0.9f, al * body * 1.7f)); });
        }
    }
    zonefx::Additive(dl, true);
    const float hit = std::exp(-f.t * 7.5f), grow = 1.0f - std::exp(-f.t * 14.0f);           // brightest as it lands, and only ever less after
    Bloom(dl, f.x, f.y, f.r * (2.6f + 1.4f * grow), deep, hit, 0.40f + 0.60f * f.tilt);
    Bloom(dl, f.x, f.y, f.r * (1.15f + 0.40f * grow), mid, 0.85f * hit, 0.55f + 0.45f * f.tilt);
    Bloom(dl, f.x, f.y, f.r * 0.46f, pale, 0.95f * hit * hit);
    // The crest of the wave: a soft swell of light going out over the table with it.
    const float w = QuakeFront(s), wl = s > 0.0f ? std::exp(-s * 5.5f) : 0.0f;
    if (wl > 0.02f)
        Disc(dl, 96, 12, [&](float a, float r) { const float k = std::max(0.0f, w * f.r + f.r * 0.80f * (r * 2.0f - 1.2f)); return ImVec2(f.x + std::cos(a) * k, f.y + std::sin(a) * k * f.tilt); },
             [&](float a, float r) { const float e = (r - 0.60f) / (r < 0.60f ? 0.36f : 0.22f), g = std::exp(-e * e * 1.6f) * XSmooth(0.0f, 0.12f, r) * (1.0f - XSmooth(0.70f, 1.0f, r)) * wl * (0.60f + 0.6f * Round(a, 2.0f, 0.0f, f.seed)); return XCol(0.5f * (deep[0] + mid[0]), 0.5f * (deep[1] + mid[1]), 0.5f * (deep[2] + mid[2]), 0.36f * std::min(1.0f, g)); });
    zonefx::Additive(dl, false);
}
// A direct attack: the view is drawn a little way in on the player it strikes.
static float  g_push = 0.0f;
static ImVec2 g_push_at;
static void PushStop() { g_push = 0.0f; }
void PushIn(float k, float x, float y) { g_push = k; if (k > 0.0f) g_push_at = ImVec2(x, y); }
bool QuakeOn() { return g_push >= 0.002f || g_lean >= 0.002f || (g_final.t >= 0.0f && g_final.t < 1.6f); }
void TableImage(ImDrawList* dl, ImTextureID tex, ImVec2 a, ImVec2 b) {
    const int NX = 64, NY = 40;
    dl->PushTexture(tex);
    dl->PrimReserve(NX * NY * 6, (NX + 1) * (NY + 1));
    const unsigned int v0 = dl->_VtxCurrentIdx;
    for (int j = 0; j <= NY; ++j)
        for (int i = 0; i <= NX; ++i) {
            const float u = (float)i / NX, v = (float)j / NY;
            dl->PrimWriteVtx(ImVec2(a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * v), ImVec2(u, v), IM_COL32_WHITE);
        }
    for (int j = 0; j < NY; ++j)
        for (int i = 0; i < NX; ++i) {
            const unsigned int p = v0 + (unsigned)(j * (NX + 1) + i), m = p + NX + 1;
            const unsigned int t[6] = { p, p + 1, m + 1, p, m + 1, m };
            for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
        }
    dl->PopTexture();
}
// Moves what has just been drawn: the view leaning in on the blow, and the wave under the
// table lifting everything it passes. Only the picture moves; clicks still go by the board.
// Left of `left` is not the board's own, so nothing moves there.
void Quake(ImVector<ImDrawVert>& v, int from, float left, float soft, int lock0, int lock1) {
    const XFinal& f = g_final;
    const bool on = f.t >= 0.0f && f.t < 1.6f;
    const bool lean = g_lean >= 0.002f;
    if (!on && !lean && g_push < 0.002f) return;
    const ImVec2 at = on ? ImVec2(f.x, f.y) : lean ? g_lean_at : g_push_at;
    const float s = f.t;
    // One punch in, straight from how far it had leaned, and one long way back out.
    const float zoom = on ? 0.075f * XSmooth(-0.03f, 0.022f, f.t) * std::exp(-s * 3.4f) : lean ? 0.032f * g_lean : 0.024f * g_push;
    const float w = QuakeFront(s) * f.r, amp = on && s > 0.0f ? f.r * 0.150f * std::exp(-s * 3.6f) : 0.0f, wide = f.r * 0.52f;
    for (int i = from; i < v.Size; ++i) {
        if (i >= lock0 && i < lock1) continue;                 // what struck stays exactly where it is
        ImVec2& p = v[i].pos;
        const float in = XSmooth(left, left + soft, p.x);
        if (in <= 0.0f) continue;
        const float dx = p.x - at.x, dy = p.y - at.y;
        float ox = dx * zoom, oy = dy * zoom;
        if (amp > 0.3f) {
            const float ty = dy / f.tilt, d = std::sqrt(dx * dx + ty * ty), e = (d - w) / wide;
            if (e > -3.0f && e < 3.0f) {
                const float g = std::exp(-e * e) * amp, l = std::max(1.0f, d);
                ox += dx / l * g * 0.75f * std::cos(e * 1.9f); oy += ty / l * f.tilt * g * 0.75f * std::cos(e * 1.9f) - g * 0.85f * std::cos(e * 2.3f);
            }
        }
        p.x += ox * in; p.y += oy * in;
    }
}

// ── Many destroyed at once ───────────────────────────────────────────────────
// One wave rolls out over the table, and each of them goes as it passes.
struct XRoll { float x, y, t, reach, tilt; uint32_t seed; };
static std::vector<XRoll> g_rolls;
static constexpr float kRollCross = 0.62f, kRollTail = 0.38f;       // to its far edge, and gone after that
static float RollAt(float s) { return s * (1.55f - 0.55f * s); }    // how far it has got: hard at first, then heavier
void WipeStart(float x, float y, float reach, float tilt) {
    if (g_rolls.size() >= 2) g_rolls.erase(g_rolls.begin());
    g_rolls.push_back({ x, y, 0.0f, reach, tilt, (uint32_t)(SummonRand01() * 1.0e6f) });
}
float WipeReach(float x, float y) {                            // when the newest wave gets to (x,y), in seconds
    if (g_rolls.empty()) return 0.0f;
    const XRoll& r = g_rolls.back();
    const float dx = x - r.x, dy = (y - r.y) / r.tilt, d = std::min(1.0f, std::sqrt(dx * dx + dy * dy) / std::max(1.0f, r.reach));
    float s = 0.0f;
    for (float step = 0.5f; step > 0.002f; step *= 0.5f) if (RollAt(s + step) < d) s += step;
    return (0.10f + s * kRollCross) / settings::CardSpeedScale();
}
static void DrawRolls(ImDrawList* dl, float dt) {
    static const float deep[3] = { 150.0f, 26.0f, 16.0f }, mid[3] = { 255.0f, 128.0f, 58.0f };
    for (size_t i = 0; i < g_rolls.size(); ) {
        XRoll& w = g_rolls[i];
        w.t += dt * settings::CardSpeedScale();
        if (w.t >= 0.10f + kRollCross + kRollTail) { g_rolls.erase(g_rolls.begin() + (long)i); continue; }
        ++i;
        const float s = (w.t - 0.10f) / kRollCross, keep = 1.0f - XSmooth(0.72f, 1.0f + kRollTail / kRollCross, s);
        zonefx::Additive(dl, true);
        Bloom(dl, w.x, w.y, w.reach * 0.30f, deep, 0.70f * XSmooth(0.0f, 0.09f, w.t) * std::exp(-std::max(0.0f, w.t - 0.09f) * 7.0f), w.tilt);
        zonefx::Additive(dl, false);
        if (s <= 0.0f) continue;
        const float at = w.reach * RollAt(std::min(s, 1.0f + kRollTail / kRollCross)), back = w.reach * (0.30f + 0.16f * std::min(s, 1.0f)), ahead = w.reach * 0.11f;
        const float grown = XSmooth(0.16f, 0.50f, at / w.reach), in = XSmooth(0.0f, 0.30f, at / w.reach);       // even, and faint, until it is wide enough to be uneven
        auto rough = [&](float n) { return 0.55f + (n - 0.55f) * grown; };
        auto lay = [&](float a, float r) { const float n = rough(Round(a, 2.0f, 0.0f, w.seed)), o = std::max(0.0f, at * (0.90f + 0.20f * n) - back + (back + ahead) * r); return ImVec2(w.x + std::cos(a) * o, w.y + std::sin(a) * o * w.tilt); };
        const float crest = back / (back + ahead);
        // The table sinks behind the crest, and the crest carries the light.
        Disc(dl, 72, 12, lay, [&](float a, float r) { const float e = (r - crest * 0.72f) / 0.24f, n = rough(Round(a, 3.0f, r - w.t * 1.2f, w.seed + 3u)); return XCol(5.0f, 1.0f, 3.0f, 0.60f * keep * in * std::exp(-e * e) * (1.0f - XSmooth(0.90f, 1.0f, r)) * XSmooth(0.0f, 0.20f, r) * (0.70f + 0.5f * n)); });
        zonefx::Additive(dl, true);
        Disc(dl, 96, 14, lay, [&](float a, float r) {
            const float e = (r - crest) / (r < crest ? 0.26f : 0.10f), n = rough(Round(a, 4.5f, r * 1.4f - w.t * 1.6f, w.seed + 5u));
            const float k = keep * in * (std::exp(-e * e) * (0.20f + 0.80f * n) + 0.22f * XSmooth(0.10f, crest, r) * n * n) * (1.0f - XSmooth(0.93f, 1.0f, r)) * XSmooth(0.0f, 0.16f, r), hot = std::min(1.0f, k * 1.2f);
            return XCol(deep[0] + (mid[0] - deep[0]) * hot, deep[1] + (mid[1] - deep[1]) * hot, deep[2] + (mid[2] - deep[2]) * hot, std::min(0.85f, 0.70f * k)); });
        zonefx::Additive(dl, false);
    }
}

//  A heavy card coming down
// Dust driven out from under it on all sides, rolling along the table and thinning.
struct XSlam { ImVec2 c; float w, h, tilt, t, power; uint32_t seed; };
static std::vector<XSlam> g_slams;
void Slam(const ImVec2 q[4], float power, float tilt) {
    if (g_slams.size() >= 4) g_slams.erase(g_slams.begin());
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    const float w = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y)), h = std::sqrt((q[3].x - q[0].x) * (q[3].x - q[0].x) + (q[3].y - q[0].y) * (q[3].y - q[0].y));
    const uint32_t seed = (uint32_t)(SummonRand01() * 1.0e6f);
    g_slams.push_back({ c, w, h, tilt, 0.0f, power, seed });
    for (int i = 0; i < 3 + (int)(8.0f * power); ++i) {        // grit thrown up with it
        FxP* p = FxNew(); if (!p) return;
        const float a = SummonRand01() * 6.2831853f, ca = std::cos(a), sa = std::sin(a), v = FxR(S(70.0f), S(230.0f)) * (0.6f + 0.6f * power);
        p->x = c.x + ca * w * 0.52f; p->y = c.y + sa * h * 0.52f; p->vx = ca * v; p->vy = sa * v * tilt - FxR(S(40.0f), S(130.0f));
        p->drag = 1.5f; p->grav = S(420.0f); p->turb = FxR(-6.0f, 6.0f); p->life = FxR(0.26f, 0.52f); p->flags = kFxShard;
        p->r0 = FxR(S(0.8f), S(2.0f)); p->r1 = p->r0 * 0.6f; p->alpha = 0.85f;
        p->c0 = IM_COL32(196, 178, 152, 255); p->c1 = IM_COL32(136, 120, 104, 255); p->c2 = IM_COL32(66, 58, 56, 255);
    }
    for (int i = 0; i < 2 + (int)(5.0f * power); ++i) {        // and a little that hangs in the air after
        FxP* p = FxNew(); if (!p) return;
        const float a = 6.2831853f * ((float)i + SummonRand01()) / 9.0f, ca = std::cos(a), sa = std::sin(a), v = w * FxR(0.9f, 1.8f);
        p->x = c.x + ca * w * 0.46f; p->y = c.y + sa * h * 0.46f; p->vx = ca * v; p->vy = sa * v * tilt - S(10.0f); p->drag = 3.4f; p->grav = -S(16.0f); p->turb = S(22.0f);
        p->flags = kFxSoft; p->life = FxR(0.55f, 1.05f); p->r0 = w * FxR(0.12f, 0.20f); p->r1 = p->r0 * 2.3f; p->alpha = 0.05f + 0.05f * power;
        p->c0 = IM_COL32(206, 188, 162, 255); p->c1 = IM_COL32(148, 132, 118, 255); p->c2 = IM_COL32(80, 72, 74, 255);
    }
}
// Air getting under a card and taking it up: a little dust drawn in toward it and lifted after it.
void Updraft(const ImVec2 q[4], float tilt, float toward) {
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    const float w = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y)), h = std::sqrt((q[3].x - q[0].x) * (q[3].x - q[0].x) + (q[3].y - q[0].y) * (q[3].y - q[0].y));
    for (int i = 0; i < 9; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const float a = 6.2831853f * ((float)i + SummonRand01()) / 9.0f, ca = std::cos(a), sa = std::sin(a), v = w * FxR(0.7f, 1.3f);
        p->x = c.x + ca * w * 0.50f; p->y = c.y + sa * h * 0.50f;
        p->vx = (-sa * 0.9f - ca * 0.25f) * v + toward * w * 0.5f; p->vy = (ca * 0.9f - sa * 0.25f) * v * tilt - w * FxR(0.25f, 0.7f);
        p->drag = 1.9f; p->grav = -w * FxR(0.6f, 1.4f); p->turb = S(18.0f); p->flags = kFxSoft; p->life = FxR(0.42f, 0.80f);
        p->r0 = w * FxR(0.08f, 0.14f); p->r1 = p->r0 * 2.4f; p->alpha = 0.085f;
        p->c0 = IM_COL32(214, 204, 188, 255); p->c1 = IM_COL32(160, 148, 138, 255); p->c2 = IM_COL32(84, 76, 80, 255);
    }
    for (int i = 0; i < 5; ++i) {
        FxP* p = FxNew(); if (!p) return;
        const float a = SummonRand01() * 6.2831853f;
        p->x = c.x + std::cos(a) * w * 0.48f; p->y = c.y + std::sin(a) * h * 0.48f; p->vx = -std::sin(a) * w * 0.8f + toward * w * 0.6f; p->vy = -w * FxR(0.8f, 1.7f);
        p->drag = 1.6f; p->grav = w * 1.2f; p->turb = FxR(-6.0f, 6.0f); p->life = FxR(0.34f, 0.62f); p->flags = kFxShard;
        p->r0 = FxR(S(0.8f), S(1.6f)); p->r1 = p->r0 * 0.6f; p->alpha = 0.70f;
        p->c0 = IM_COL32(196, 178, 152, 255); p->c1 = IM_COL32(136, 120, 104, 255); p->c2 = IM_COL32(66, 58, 56, 255);
    }
}
void SweepShadow(ImDrawList* dl, const ImVec2 q[4], float up) { LiftShadow(dl, q, up); }
void FoundLight(ImDrawList* dl, const ImVec2 q[4], float w, float k, uint32_t seed) {
    static const float warm[3] = { 226.0f, 178.0f, 96.0f };
    zonefx::Additive(dl, true);
    Aura(dl, q, w * 0.30f, warm, 0.62f * k, (float)std::fmod(ImGui::GetTime(), 4000.0), seed, OneAll);
    zonefx::Additive(dl, false);
}
void TuckShade(ImDrawList* dl, const ImVec2& a, const ImVec2& b, const ImVec2& c, const ImVec2& d, float k) {
    const ImU32 dark = IM_COL32(0, 0, 0, (int)(150.0f * k)), none = IM_COL32(0, 0, 0, 0);
    const ImVec2 uv = ImGui::GetDrawListSharedData()->TexUvWhitePixel;
    dl->PrimReserve(6, 4);
    const ImDrawIdx i = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteIdx(i); dl->PrimWriteIdx((ImDrawIdx)(i + 1)); dl->PrimWriteIdx((ImDrawIdx)(i + 2));
    dl->PrimWriteIdx(i); dl->PrimWriteIdx((ImDrawIdx)(i + 2)); dl->PrimWriteIdx((ImDrawIdx)(i + 3));
    dl->PrimWriteVtx(a, uv, dark); dl->PrimWriteVtx(b, uv, dark); dl->PrimWriteVtx(c, uv, none); dl->PrimWriteVtx(d, uv, none);
}
static void DrawSlams(ImDrawList* dl, float dt) {
    for (size_t i = 0; i < g_slams.size(); ) {
        XSlam& f = g_slams[i];
        f.t += dt;
        const float u = f.t / (0.55f + 0.30f * f.power);
        if (u >= 1.0f) { g_slams.erase(g_slams.begin() + (long)i); continue; }
        ++i;
        const float eo = 1.0f - std::pow(1.0f - u, 3.4f);
        // Two banks of it: a low one that runs far out, and a thicker one that heaps up close in.
        for (int layer = 0; layer < 2; ++layer) {
            const float out = f.w * (0.16f + (layer ? 0.26f : 0.46f) * f.power) * eo, al = XSmooth(0.0f, 0.04f, u) * std::pow(1.0f - u, 1.35f) * (layer ? 0.62f : 0.44f) * (0.34f + 0.66f * f.power);
            const uint32_t sd = f.seed + 31u * (uint32_t)layer;
            Disc(dl, 112, 16, [&](float a, float r) {
                    const float ca = std::cos(a), sa = std::sin(a), box = 1.0f / std::pow(std::pow(std::fabs(ca), 5.0f) + std::pow(std::fabs(sa), 5.0f), 0.2f);
                    const float k = out * r * (0.80f + 0.40f * Round(a, 1.7f, 0.2f * f.t, sd)), up = f.w * (layer ? 0.07f : 0.03f) * eo * std::sin(r * 3.14159265f);
                    return ImVec2(f.c.x + ca * (f.w * 0.42f * box + k), f.c.y + sa * (f.h * 0.42f * box + k * f.tilt) - up); },
                 [&](float a, float r) {
                    // Billows, as wide as they are long, carried outward and turning over as they go.
                    const float ca = std::cos(a), sa = std::sin(a), d = 0.62f + r * out / f.w - 0.55f * eo, x = 9.0f + ca * d * 5.2f, y = 9.0f + sa * d * 5.2f;
                    const float n = 0.62f * XNoise(x, y + f.t * 0.9f, sd + 7u) + 0.38f * XNoise(x * 2.3f + f.t, y * 2.3f, sd + 8u);
                    const float body = XSmooth(0.0f, 0.34f, r) * (1.0f - XSmooth(0.40f, 1.0f, r)) * XSmooth(0.22f - 0.16f * (1.0f - r), 0.74f, n);
                    return XCol(104.0f + 104.0f * n, 92.0f + 94.0f * n, 80.0f + 82.0f * n, std::min(0.80f, al * body * 1.9f)); });
        }
    }
}

//  The mood a Field Spell gives the table
// Its own colour, as light with no edge anywhere: low over the mat, a little of it along the
// table's rim, moving no faster than a cloud. c = the mat's corners; over = the part of it
// that lies on the cards too.
void TableMood(ImDrawList* dl, const ImVec2 c[4], const float rgb[3], float k, bool over) {
    if (k < 0.004f) return;
    const int NX = 20, NY = 14, W = NX + 1;
    const float t = (float)std::fmod(ImGui::GetTime(), 4000.0), breath = 0.90f + 0.10f * std::sin(t * 0.55f);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    zonefx::Additive(dl, true);
    dl->PrimReserve(NX * NY * 6, W * (NY + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int j = 0; j <= NY; ++j)
        for (int i = 0; i <= NX; ++i) {
            const float u = (float)i / NX, v = (float)j / NY, edge = std::min(std::min(u, 1.0f - u), std::min(v, 1.0f - v)) * 2.0f;
            const float in = XSmooth(0.0f, 0.16f, edge), rim = 1.0f - XSmooth(0.10f, 0.75f, edge);
            const float cloud = 0.60f * XNoise(u * 2.3f + t * 0.050f, v * 1.9f - t * 0.032f, 811u) + 0.40f * XNoise(u * 4.6f - t * 0.041f, v * 3.8f + t * 0.054f, 812u);
            const float a = over ? 0.014f * (0.45f + 0.55f * cloud) : 0.012f + 0.062f * rim + 0.038f * XSmooth(0.36f, 0.76f, cloud);
            dl->PrimWriteVtx(FxQuadUV(c, u, v), uv, XCol(rgb[0], rgb[1], rgb[2], a * in * k * breath));
        }
    for (int j = 0; j < NY; ++j)
        for (int i = 0; i < NX; ++i) {
            const unsigned int p = b + (unsigned)(j * W + i), n = p + W;
            const unsigned int e[6] = { p, p + 1, n + 1, p, n + 1, n };
            for (unsigned int x : e) dl->PrimWriteIdx((ImDrawIdx)x);
        }
    zonefx::Additive(dl, false);
}

//  A Counter Trap answers
// The blow it lands on the card it answers, where that lies on the field.
struct XPulse { float x, y, r, tilt, t; uint32_t seed; };
static std::vector<XPulse> g_pulses;
void CounterPulse(float x, float y, float r, float tilt) {
    if (g_pulses.size() >= 4) g_pulses.erase(g_pulses.begin());
    g_pulses.push_back({ x, y, r, tilt, 0.0f, (uint32_t)(SummonRand01() * 1.0e6f) });
}
static void DrawPulses(ImDrawList* dl, float dt) {
    static const float deep[3] = { 128.0f, 14.0f, 84.0f }, mid[3] = { 240.0f, 66.0f, 170.0f }, pale[3] = { 255.0f, 206.0f, 236.0f };
    for (size_t i = 0; i < g_pulses.size(); ) {
        XPulse& p = g_pulses[i];
        p.t += dt;
        const float u = p.t / 0.70f;
        if (u >= 1.0f) { g_pulses.erase(g_pulses.begin() + (long)i); continue; }
        ++i;
        const float eo = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), fd = (1.0f - u) * (1.0f - u), hit = std::exp(-p.t * 11.0f);
        zonefx::Additive(dl, true);
        Bloom(dl, p.x, p.y, p.r * 1.7f, deep, 0.85f * fd, p.tilt);
        Bloom(dl, p.x, p.y, p.r * 0.95f, mid, 0.70f * hit, p.tilt);
        Bloom(dl, p.x, p.y, p.r * 0.42f, pale, 0.70f * hit, p.tilt);
        Disc(dl, 72, 12, [&](float a, float r) { const float k = p.r * (0.55f + 1.25f * eo) * (0.55f + 0.55f * r); return ImVec2(p.x + std::cos(a) * k, p.y + std::sin(a) * k * p.tilt); },
             [&](float a, float r) { const float e = (r - 0.62f) / 0.24f; return XCol(mid[0], mid[1], mid[2], 0.52f * fd * std::exp(-e * e) * (1.0f - XSmooth(0.80f, 1.0f, r)) * XSmooth(0.0f, 0.12f, r) * (0.55f + 0.8f * Round(a, 2.6f, u * 1.4f, p.seed))); });
        zonefx::Additive(dl, false);
    }
}

// What lies on the table under every card.
void DrawMat(ImDrawList* dl, float dt) {
    DrawFinalMat(dl);
    DrawSlams(dl, dt);
    for (const XBlow& b : g_blows) DrawMark(dl, b);
    DrawTethers(dl, dt);
    DrawRolls(dl, dt);
}

// ── Ambush, Manifest and Astral ──────────────────────────────────────────────
// A wash over a card's face, col(u, v) at each point of it.
template <class Col>
static void FaceWash(ImDrawList* dl, const ImVec2 q[4], int nu, int nv, Col col) {
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(nu * nv * 6, (nu + 1) * (nv + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i) { const float u = (float)i / nu, v = (float)j / nv; dl->PrimWriteVtx(FxQuadUV(q, u, v), uv, col(u, v)); }
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const unsigned int k = b + (unsigned)(j * (nu + 1) + i), m = k + (unsigned)nu + 1;
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
            dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
        }
}
// The same with a picture on it: at(u, v, col) gives the place in the picture.
template <class At>
static void FacePicture(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], int nu, int nv, At at) {
    dl->PushTexture(tex);
    dl->PrimReserve(nu * nv * 6, (nu + 1) * (nv + 1));
    const unsigned int b = dl->_VtxCurrentIdx;
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i) { const float u = (float)i / nu, v = (float)j / nv; ImU32 c = 0; const ImVec2 uv = at(u, v, c); dl->PrimWriteVtx(FxQuadUV(q, u, v), uv, c); }
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const unsigned int k = b + (unsigned)(j * (nu + 1) + i), m = k + (unsigned)nu + 1;
            const unsigned int t[6] = { k, k + 1, m + 1, k, m + 1, m };
            for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
        }
    dl->PopTexture();
}
static constexpr float kAmbushOut = 0.17f, kAmbushHit = 0.40f;       // it springs, and it lands
static float AmbushSpring(float t) { return XSmooth(kAmbushOut, kAmbushOut + 0.10f, t) * (1.0f - XSmooth(kAmbushHit - 0.11f, kAmbushHit, t)); }
// Shadow lying round a card and reaching up off it.
static void ShadowRound(ImDrawList* dl, const ImVec2 q[4], float w, float t, float al, uint32_t seed) {
    if (al < 0.01f) return;
    const float r[7] = { 0.0f, w * 0.07f, w * 0.16f, w * 0.27f, w * 0.40f, w * 0.54f, w * 0.70f }, a[7] = { 0.96f * al, 0.90f * al, 0.70f * al, 0.44f * al, 0.21f * al, 0.06f * al, 0.0f };
    Skirt(dl, q, 7, r, a, 7, IM_COL32(4, 1, 5, 255), [&](int i, int n) { return 0.50f + 0.75f * Round(6.2831853f * (float)i / (float)n, 2.0f, t * 0.9f, seed); });
}
void AmbushDark(ImDrawList* dl, const ImVec2 q[4], float k, uint32_t seed) { ShadowRound(dl, q, QuadShort(q), (float)ImGui::GetTime(), k, seed); }
static void DrawAmbush(ImDrawList* dl, XMoment& m, const ImVec2& c, float w, float h) {
    const float t = m.t, tear = XSmooth(kAmbushOut - 0.03f, kAmbushOut + 0.26f, t);
    ShadowRound(dl, m.q, w, t, (1.0f - XSmooth(kAmbushOut, kAmbushHit + 0.10f, t)), m.seed);
    if (tear < 1.0f) {
        // The dark comes off its face from the front back, with a dull red light where it tears.
        const float front = -0.20f + 1.45f * tear, way = m.mine ? 0.0f : 1.0f;
        auto at = [&](float u, float v) { return 0.66f * std::fabs(v - way) + 0.34f * (0.6f * XNoise(u * 5.0f, v * 7.0f - t * 2.0f, m.seed) + 0.4f * XNoise(u * 13.0f, v * 17.0f, m.seed + 3u)) - front; };
        FaceWash(dl, m.q, 20, 26, [&](float u, float v) { return XCol(7.0f, 3.0f, 8.0f, 0.93f * XSmooth(-0.02f, 0.16f, at(u, v))); });
        zonefx::Additive(dl, true);
        FaceWash(dl, m.q, 20, 26, [&](float u, float v) { const float x = at(u, v), e = (x - 0.02f) / (x < 0.02f ? 0.13f : 0.06f), k = std::exp(-e * e) * XSmooth(kAmbushOut - 0.06f, kAmbushOut + 0.03f, t); return XCol(196.0f + 50.0f * k, 26.0f + 70.0f * k * k, 34.0f + 20.0f * k, 0.72f * k); });
        zonefx::Additive(dl, false);
    }
    // What is left of the shadow is thrown off as it lands.
    const float s = (t - kAmbushHit) / 0.50f;
    if (s > 0.0f && s < 1.0f) {
        SideSmoke(dl, m.q, w, s, 0.62f, 0.26f, 1.00f, IM_COL32(6, 2, 8, 255), m.seed + 5u);
        zonefx::Additive(dl, true);
        static const float red[3] = { 190.0f, 30.0f, 34.0f };
        Swell(dl, m.q, s, w * 0.42f, w * 0.055f, red, 0.85f, m.seed);
        zonefx::Additive(dl, false);
    }
    if (!m.beat && t >= kAmbushHit) {
        m.beat = 1;
        Jolt(S(2.6f), 0.0f, m.mine ? -1.0f : 1.0f);
        XWave wv; for (int i = 0; i < 4; ++i) wv.q[i] = m.q[i];
        wv.t = 0.0f; wv.dur = 0.42f; wv.reach = w * 0.60f; wv.a = 0.55f; wv.seed = m.seed;
        if (g_waves.size() < 12) g_waves.push_back(wv);
    }
    (void)c; (void)h;
}
static void CastPose(const XMoment& m, float& scale, float& drop);
static void LookPose(const XMoment& m, float& scale, float& drop) {
    const float t = m.t;
    if (m.kind == Moment::Ambush) {                            // it gathers itself, lunges, and lands
        const float crouch = XSmooth(0.0f, kAmbushOut * 0.7f, t) * (1.0f - XSmooth(kAmbushOut, kAmbushOut + 0.05f, t)), out = AmbushSpring(t);
        const float s = t - kAmbushHit, hit = s < 0.0f ? 0.0f : std::exp(-s * 13.0f) * std::cos(s * 21.0f) * XSmooth(0.0f, 0.02f, s);
        scale *= 1.0f - 0.045f * crouch + 0.13f * out - 0.045f * hit;
        drop  += (m.mine ? 1.0f : -1.0f) * (0.022f * crouch - 0.105f * out);
    } else if (m.kind >= Moment::CastMonster) CastPose(m, scale, drop);
    else if (m.kind == Moment::Manifest)
        scale *= 1.0f - 0.022f * XSmooth(0.0f, 0.05f, t) * (1.0f - XSmooth(0.08f, 0.36f, t));
    else if (m.kind == Moment::Astral)
        scale *= 1.0f - 0.026f * XSmooth(0.0f, 0.05f, t) * (1.0f - XSmooth(0.08f, 0.38f, t));
    else if (m.kind == Moment::AstralUnder) {                  // lifted a little to let the other in, then down on it
        const float k = XSmooth(0.0f, 0.22f, t) * (1.0f - XSmooth(0.34f, 0.60f, t));
        scale *= 1.0f + 0.030f * k; drop -= 0.030f * k;
    }
}
// ── A card's effect is activated ─────────────────────────────────────────────
struct CastTone { float deep[3], mid[3], pale[3]; };
static const CastTone kSpellTone = { { 8.0f, 92.0f, 82.0f }, { 44.0f, 190.0f, 158.0f }, { 208.0f, 255.0f, 240.0f } };
static const CastTone kTrapTone  = { { 96.0f, 8.0f, 66.0f }, { 214.0f, 50.0f, 140.0f }, { 255.0f, 212.0f, 234.0f } };
static const CastTone kGoldTone  = { { 146.0f, 84.0f, 16.0f }, { 232.0f, 168.0f, 72.0f }, { 255.0f, 238.0f, 204.0f } };
static const CastTone& ToneOf(Moment kind) { return kind == Moment::CastSpell ? kSpellTone : kind == Moment::CastTrap ? kTrapTone : kGoldTone; }
static constexpr float kBeat1 = 0.05f, kBeat2 = 0.31f;         // it beats twice
static float Beat(float t, float at, float len) { return t < at ? 0.0f : XSmooth(0.0f, 0.07f, t - at) * (1.0f - XSmooth(0.07f, len, t - at)); }
static void CastPose(const XMoment& m, float& scale, float& drop) {
    const float t = m.t;
    const float k = 0.034f * Beat(t, kBeat1, 0.24f) + 0.066f * Beat(t, kBeat2, 0.46f);
    scale *= 1.0f + k; drop -= 0.30f * k;
}
static void DrawCast(ImDrawList* dl, const XMoment& m, const ImVec2& c, float w, float h) {
    const CastTone& k = ToneOf(m.kind);
    const float t = m.t, sq = std::min(1.0f, std::max(0.35f, h / (w * 1.46f)));
    const float sw = std::min(w, h * 1.05f);
    const float b1 = Beat(t, kBeat1, 0.26f), b2 = Beat(t, kBeat2, 0.50f), out = 1.0f - XSmooth(m.dur - 0.40f, m.dur, t);
    const float lit = XSmooth(0.0f, 0.14f, t) * out, b = std::min(1.0f, 0.55f * b1 + b2);
    zonefx::Additive(dl, true);
    Pool(dl, m.q, sw * 0.72f, k.deep, (0.40f + 0.46f * b) * lit);
    Bloom(dl, c.x, c.y, sw * (0.95f + 0.40f * b), k.mid[0], k.mid[1], k.mid[2], 0.20f * b, sq);
    Aura(dl, m.q, sw * (0.62f + 0.62f * b), k.mid, (0.55f + 0.60f * b) * lit, t * 1.5f, m.seed, OneAll);
    Aura(dl, m.q, sw * (0.24f + 0.24f * b), k.pale, (0.16f + 0.52f * b) * lit, t * 1.9f, m.seed + 7u, OneAll);
    // From its heart outward, each time.
    for (int i = 0; i < 2; ++i) {
        const float s = t - (i ? kBeat2 : kBeat1), big = i ? 1.0f : 0.55f;
        if (s <= 0.0f) continue;
        const float f = XSmooth(0.0f, 0.06f, s) * std::exp(-s * 6.5f) * big, wide = 9.0f * std::exp(-s * 7.0f) + 1.6f;
        if (f > 0.006f) FaceWash(dl, m.q, 12, 18, [&](float x, float y) { const float u = x - 0.5f, v = (y - 0.42f) * 1.25f; return XCol(k.pale[0], k.pale[1], k.pale[2], 0.30f * f * std::exp(-(u * u + v * v) * wide)); });
        Swell(dl, m.q, s / (i ? 0.62f : 0.44f), sw * (i ? 0.66f : 0.34f), sw * (i ? 0.075f : 0.050f), k.mid, i ? 1.00f : 0.55f, m.seed + (uint32_t)i * 11u);
    }
    zonefx::Additive(dl, false);
}
static const float kMistMid[3] = { 128.0f, 196.0f, 178.0f }, kMistPale[3] = { 222.0f, 242.0f, 234.0f };
// A bank of mist lying over a place on the table: k = how much of it, open = how wide,
// hole = how far it has already left its middle. The mist is a picture of real smoke
// (tools/fx-plan/bake_astral_mist.py) that repeats downward; two of it climb at their own
// pace, bent a little by the air.
static void MistBank(ImDrawList* dl, const ImVec2 q[4], float k, float open, float t, uint32_t seed, float hole = 0.0f) {
    if (k < 0.01f) return;
    const int NU = 24, NV = 30;
    // As wide on every side of it, whichever way the card lies.
    auto len = [](const ImVec2& a, const ImVec2& b) { return std::max(1.0f, std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y))); };
    const float lw = len(q[0], q[1]), lh = len(q[0], q[3]), w = std::min(lw, lh), pad = 0.55f * w * open, ex = pad / lw, ey = pad / lh;
    const float px = 190.0f;                                   // how much of the picture a card's short side covers
    const ImTextureID tex = textures::GetUIScaled("fx/mist", (int)(1152.0f * w / px));
    if (!tex) return;
    const ImVec2 o[4] = { FxQuadUV(q, -ex, -ey), FxQuadUV(q, 1.0f + ex, -ey), FxQuadUV(q, 1.0f + ex, 1.0f + ey), FxQuadUV(q, -ex, 1.0f + ey) };
    const float hw = std::min(236.0f, 0.5f * px * (lw + 2.0f * pad) / w), hh = std::min(270.0f, 0.5f * px * (lh + 2.0f * pad) / w);
    const uint32_t s1 = seed * 2654435761u;
    for (int layer = 0; layer < 2; ++layer) {
        // Two parts of the picture that are never the same, the nearer one larger.
        const float at = (float)(s1 & 255u) / 255.0f + (layer ? 0.55f : 0.0f), cx = 270.0f + 484.0f * (at - std::floor(at)), big = layer ? 0.72f : 1.0f;
        float climb = t * (layer ? 74.0f : 46.0f) + (float)((s1 >> 16) & 511u) + (layer ? 211.0f : 0.0f);
        climb -= 512.0f * std::floor(climb / 512.0f);
        const float *c = layer ? kMistPale : kMistMid;
        FacePicture(dl, tex, o, NU, NV, [&](float u, float v, ImU32& col) {
            const float du = (u - 0.5f) * 2.0f, dv = (v - 0.5f) * 2.0f, d2 = du * du + dv * dv;
            const float wx = XNoise(du * 1.6f + 9.0f + t * 0.35f, dv * 1.7f, seed + 21u) - 0.5f, wy = XNoise(du * 1.6f - 4.0f, dv * 1.7f + t * 0.45f, seed + 23u) - 0.5f;
            if (d2 < 1.0f) {
                const float body = std::pow(std::max(0.0f, 1.0f - d2 * (1.0f + 0.9f * (0.5f + wx))), 1.05f) * XSmooth(1.0f, 0.80f, d2) * (hole > 0.0f ? XSmooth(hole * 0.3f, hole, d2) : 1.0f);
                col = XCol(c[0], c[1], c[2], std::min(1.0f, k * body * (layer ? 0.82f : 1.15f)));
            }
            const float x = cx + du * hw * big + 60.0f * wx, y = 320.0f + dv * hh * big + 60.0f * wy + climb;
            return ImVec2(x / 1024.0f, std::min(1150.0f, std::max(2.0f, y)) / 1152.0f); });
    }
}
// The spirit in it: a light that beats once in a while.
static void MistLight(ImDrawList* dl, const ImVec2 q[4], float k, float t) {
    if (k < 0.01f) return;
    zonefx::Additive(dl, true);
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    const float w = QuadShort(q), beat = 0.84f + 0.16f * std::sin(t * 6.0f);
    Bloom(dl, c.x, c.y, w * 0.95f, 60.0f, 158.0f, 134.0f, 0.40f * k * beat, 1.15f);
    Bloom(dl, c.x, c.y, w * 0.46f, 196.0f, 250.0f, 228.0f, 0.42f * k * beat, 1.15f);
    zonefx::Additive(dl, false);
}
// t = 0..1: mist wells up out of the zone, a light in it; something stands there; and the
// card rises through it, top first, the mist lying longest over its foot.
void MistForm(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], const ImVec2 bank[4], bool flip180, float t, uint32_t seed) {
    t = std::min(1.0f, std::max(0.0f, t));
    static float field[2][kFN]; static bool made[2] = {};
    float* f = field[flip180];
    if (!made[flip180]) {                                      // its own top, whichever way it faces
        made[flip180] = true;
        for (int j = 0; j <= kFV; ++j)
            for (int i = 0; i <= kFU; ++i) {
                const float u = (float)i / kFU, v = (float)j / kFV;
                f[j * (kFU + 1) + i] = 0.42f * (flip180 ? v : 1.0f - v) + 0.58f * (0.66f * XNoise(u * 2.9f, v * 4.1f, 91u) + 0.24f * XNoise(u * 7.0f, v * 9.5f, 92u) + 0.10f * XNoise(u * 17.0f, v * 23.0f, 93u));
            }
    }
    const float now = (float)ImGui::GetTime(), w = QuadShort(q);
    MistBank(dl, bank, XSmooth(0.0f, 0.22f, t) * (1.0f - 0.10f * XSmooth(0.74f, 1.0f, t)), 0.12f + 0.98f * XSmooth(0.0f, 0.42f, t) - 0.05f * XSmooth(0.60f, 1.0f, t), now, seed);
    // It comes up from further down than the table.
    const float up = XSmooth(0.22f, 0.94f, t), size = 0.84f + 0.16f * up, low = w * 0.075f * (1.0f - up);
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    ImVec2 p[4];
    for (int i = 0; i < 4; ++i) p[i] = ImVec2(c.x + (q[i].x - c.x) * size, c.y + (q[i].y - c.y) * size + low);
    const float shape = XSmooth(0.20f, 0.50f, t);
    FaceWash(dl, p, 18, 24, [&](float u, float v) {
        const float d = std::min(1.0f, XEdge(u, v)), n = 0.6f * XNoise(u * 3.4f, v * 4.8f + now * 0.5f, seed + 61u) + 0.4f * XNoise(u * 7.5f, v * 10.5f + now * 0.8f, seed + 62u);
        return XCol(5.0f, 22.0f, 22.0f, 0.84f * shape * (0.45f + 0.75f * n) * XSmooth(0.02f, 0.50f, d + 0.36f * (n - 0.45f))); });
    MistLight(dl, p, XSmooth(0.04f, 0.32f, t) * (1.0f - XSmooth(0.50f, 0.88f, t)), now);
    static ImVec2 P[kFN];
    const float loose = 1.0f - XSmooth(0.48f, 0.94f, t);
    for (int j = 0; j <= kFV; ++j)
        for (int i = 0; i <= kFU; ++i) {                       // not yet still: its lines waver, and settle
            const float u = (float)i / kFU, v = (float)j / kFV, wv = w * 0.045f * loose;
            const ImVec2 o = FxQuadUV(p, u, v);
            P[j * (kFU + 1) + i] = ImVec2(o.x + wv * std::sin(v * 7.0f + t * 12.0f), o.y + wv * 0.7f * std::sin(u * 6.0f - t * 11.0f));
        }
    XMesh<kFU, kFV>(dl, tex, P, flip180, XMode::Mist, 1.04f - 1.46f * XSmooth(0.34f, 0.95f, t), f, seed, 0.0f, 1.0f);
    // The last of the mist over it, thinner than the first.
    MistBank(dl, bank, 0.92f * XSmooth(0.24f, 0.46f, t) * (1.0f - XSmooth(0.58f, 0.97f, t)), 0.68f, now + 3.0f, seed + 31u);
}
static void DrawManifest(ImDrawList* dl, const XMoment& m, float w) {
    const float t = m.t;
    // It has weight now: its shadow closes in under it, and the mist is pushed out from there (UnderCard).
    const float in = XSmooth(0.0f, 0.05f, t) * (1.0f - XSmooth(0.14f, 0.55f, t)), off = w * (0.06f + 0.09f * (1.0f - XSmooth(0.0f, 0.10f, t)));
    const float hr[5] = { 0.0f, off * 0.25f, off * 0.52f, off * 0.78f, off }, ha[5] = { 0.66f * in, 0.44f * in, 0.20f * in, 0.06f * in, 0.0f };
    Skirt(dl, m.q, 2, hr, ha, 5, IM_COL32(2, 5, 5, 255), OneAll);
    zonefx::Additive(dl, true);
    const float k = std::exp(-t * 6.5f) * XSmooth(0.0f, 0.04f, t);
    FaceWash(dl, m.q, 10, 14, [&](float x, float y) { const float d = std::min(1.0f, XEdge(x, y)); return XCol(kMistMid[0], kMistMid[1], kMistMid[2], 0.55f * k * std::exp(-d * d * 5.0f)); });
    Swell(dl, m.q, t / 0.60f, w * 0.30f, w * 0.060f, kMistMid, 0.34f, m.seed);
    zonefx::Additive(dl, false);
}
static const float kAstralMid[3] = { 164.0f, 116.0f, 255.0f };
// The night itself is a picture (tools/fx-plan/bake_astral_mist.py): a galaxy that fills a
// disc, its brightness in its alpha. This is where in it a point lies, r from its middle
// (1 = the rim) at the angle a, once it has gone `turn` round.
static ImVec2 NightUV(float r, float a, float turn) { return ImVec2(0.5f + 0.498f * r * std::cos(a + turn), 0.5f + 0.498f * r * std::sin(a + turn)); }
// A star: a point of light, gone a little way from its middle.
static void Speck(ImDrawList* dl, const ImVec2& p, float r, float a) {
    if (a < 0.02f) return;
    const int N = 10;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * 9, 1 + N * 2);
    const unsigned int b = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(p, uv, XCol(240.0f, 236.0f, 255.0f, a));
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < N; ++i) { const float an = 6.2831853f * (float)i / N, d = k ? r : r * 0.38f; dl->PrimWriteVtx(ImVec2(p.x + std::cos(an) * d, p.y + std::sin(an) * d), uv, XCol(190.0f, 176.0f, 255.0f, k ? 0.0f : a * 0.34f)); }
    for (int i = 0; i < N; ++i) {
        const unsigned int m = b + 1 + (unsigned)i, n = b + 1 + (unsigned)((i + 1) % N);
        const unsigned int t[9] = { b, m, n, m, m + N, n + N, m, n + N, n };
        for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
    }
}
// That night open on the table under a card: k = how much of it, open = how wide.
static void AstralSky(ImDrawList* dl, const ImVec2 q[4], float k, float open, float turn, uint32_t seed) {
    turn += (float)(seed % 628u) * 0.01f;
    if (k < 0.01f || open < 0.02f) return;
    const int NR = 15, NA = 60;
    auto len = [](const ImVec2& a, const ImVec2& b) { return std::max(1.0f, std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y))); };
    const float lw = len(q[0], q[1]), lh = len(q[0], q[3]), w = std::min(lw, lh), ru = w * 1.30f * open / lw, rv = w * 1.30f * open / lh;
    auto at = [&](float r, float a) { return FxQuadUV(q, 0.5f + std::cos(a) * r * ru, 0.5f + std::sin(a) * r * rv); };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImTextureID tex = textures::GetUIScaled("fx/astral_sky", (int)(w * 2.60f * open));
    for (int pass = 0; pass < (tex ? 2 : 1); ++pass) {         // dark first, then the light in it
        if (pass) { zonefx::Additive(dl, true); dl->PushTexture(tex); }
        dl->PrimReserve(NR * NA * 6, (NR + 1) * (NA + 1));
        const unsigned int b = dl->_VtxCurrentIdx;
        for (int j = 0; j <= NR; ++j)
            for (int i = 0; i <= NA; ++i) {
                const float r = (float)j / NR, a = 6.2831853f * (float)(i % NA) / NA, f = std::pow(1.0f - r * r, 1.15f);
                // Its middle turns faster than its rim.
                dl->PrimWriteVtx(at(r, a), pass ? NightUV(r, a, turn * (1.0f + 0.22f * std::exp(-r * 3.0f))) : uv, pass ? XCol(255.0f, 255.0f, 255.0f, std::min(1.0f, 1.25f * k * f)) : XCol(6.0f, 3.0f, 22.0f, 0.80f * k * f));
            }
        for (int j = 0; j < NR; ++j)
            for (int i = 0; i < NA; ++i) {
                const unsigned int p = b + (unsigned)(j * (NA + 1) + i), m = p + NA + 1;
                const unsigned int t[6] = { p, p + 1, m + 1, p, m + 1, m };
                for (unsigned int e : t) dl->PrimWriteIdx((ImDrawIdx)e);
            }
        if (pass) dl->PopTexture();
    }
    zonefx::Additive(dl, true);
    for (int i = 0; i < 22; ++i) {
        const float r = 0.30f + 0.62f * XHash(i, 1, seed), a = 6.2831853f * XHash(i, 2, seed) - turn * (1.15f - 0.55f * r), tw = 0.55f + 0.45f * std::sin(turn * 5.0f + (float)i * 2.1f);
        Speck(dl, at(r, a), w * (0.018f + 0.020f * XHash(i, 3, seed)), k * tw * (1.0f - r * r));
    }
    zonefx::Additive(dl, false);
}
// A card that is only a window onto it.
static void AstralNight(ImDrawList* dl, const ImVec2 q[4], float al, float turn, uint32_t seed) {
    if (al < 0.01f) return;
    FaceWash(dl, q, 1, 1, [&](float, float) { return XCol(8.0f, 5.0f, 27.0f, al); });
    zonefx::Additive(dl, true);
    const float w = QuadShort(q);
    const float set = turn + (float)(seed % 628u) * 0.01f;
    if (const ImTextureID tex = textures::GetUIScaled("fx/astral_sky", (int)(w * 1.457f * 1.25f)))
        FacePicture(dl, tex, q, 6, 8, [&](float u, float v, ImU32& c) {
            const float x = (u - 0.5f) * 1.1f, y = (v - 0.5f) * 1.6f;
            c = XCol(255.0f, 255.0f, 255.0f, 0.88f * al);
            return NightUV(std::sqrt(x * x + y * y), std::atan2(y, x), set); });
    FaceWash(dl, q, 24, 34, [&](float u, float v) { return XCol(132.0f, 104.0f, 255.0f, 0.42f * al * std::exp(-std::min(1.0f, XEdge(u, v)) * 9.0f)); });
    for (int i = 0; i < 14; ++i) {
        const float tw = 0.5f + 0.5f * std::sin(turn * 4.0f + (float)i * 1.7f);
        Speck(dl, FxQuadUV(q, 0.10f + 0.80f * XHash(i, 5, seed), 0.08f + 0.84f * XHash(i, 6, seed)), w * (0.016f + 0.020f * XHash(i, 7, seed)), al * (0.25f + 0.75f * tw));
    }
    zonefx::Additive(dl, false);
}
static void AstralArt(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip, float al) {
    if (!tex || al < 0.01f) return;
    const ImVec2 a = flip ? ImVec2(1, 1) : ImVec2(0, 0), b = flip ? ImVec2(0, 1) : ImVec2(1, 0), d = flip ? ImVec2(0, 0) : ImVec2(1, 1), e = flip ? ImVec2(1, 0) : ImVec2(0, 1);
    dl->AddImageQuad(tex, q[0], q[1], q[2], q[3], a, b, d, e, XCol(255.0f, 255.0f, 255.0f, al));
}
// The same as a card on its own, with its edge.
static void XFace(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip) {
    static const ImVec2 up[4] = { ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1) }, down[4] = { ImVec2(1, 1), ImVec2(0, 1), ImVec2(0, 0), ImVec2(1, 0) };
    if (tex) ui::CardFace(dl, tex, q, flip ? down : up);
}
static float NightTurn() { return (float)std::fmod(ImGui::GetTime() * 0.9, 6.2831853 * 100.0); }
void AstralGo(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float u, float dx, float dy, uint32_t seed) {
    const float w = QuadShort(q), gone = XSmooth(0.0f, 0.42f, u), away = gone * std::pow(1.0f - std::min(1.0f, u), 0.7f);
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    zonefx::Additive(dl, true);
    for (int i = 11; i >= 0; --i) {                            // the light it draws after it, thinning out behind
        const float b = (float)i / 11.0f;
        Bloom(dl, c.x - dx * 0.34f * b * away, c.y - dy * 0.34f * b * away, w * (0.98f - 0.52f * b), 92.0f + 30.0f * (1.0f - b), 62.0f + 40.0f * (1.0f - b), 238.0f, gone * 0.135f * (1.0f - 0.75f * b), 1.15f);
    }
    zonefx::Additive(dl, false);
    AstralNight(dl, q, gone > 0.0f ? 1.0f : 0.0f, NightTurn(), seed);
    AstralArt(dl, tex, q, flip180, 1.0f - gone);
}
// The order in which a card comes out of the night, and goes back into it.
static const float* AstralField() {
    static float f[kFN]; static bool made = false;
    if (!made) {                                               // from its middle out, along the arms
        made = true;
        for (int j = 0; j <= kFV; ++j)
            for (int i = 0; i <= kFU; ++i) {
                const float x = ((float)i / kFU - 0.5f), y = ((float)j / kFV - 0.5f) * 1.457f, r = std::sqrt(x * x + y * y), a = std::atan2(y, x) + 2.3f * std::log(r + 0.16f);
                f[j * (kFU + 1) + i] = 0.70f * (1.0f - r / 0.884f) + 0.12f * XSmooth(0.0f, 0.16f, r) * (0.5f + 0.5f * std::cos(2.0f * a)) + 0.18f * XNoise(std::cos(a) * r * 9.0f + 20.0f, std::sin(a) * r * 9.0f + 20.0f, 77u);
            }
    }
    return f;
}
static void AstralFace(ImDrawList* dl, ImTextureID tex, const ImVec2 p[4], bool flip180, float front, uint32_t seed, float al = 1.0f) {
    static ImVec2 P[kFN];
    for (int j = 0; j <= kFV; ++j)
        for (int i = 0; i <= kFU; ++i) P[j * (kFU + 1) + i] = FxQuadUV(p, (float)i / kFU, (float)j / kFV);
    XMesh<kFU, kFV>(dl, tex, P, flip180, XMode::Astral, front, AstralField(), seed, 0.0f, al);
}
void AstralForm(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], const ImVec2 bed[4], bool flip180, float t, uint32_t seed) {
    t = std::min(1.0f, std::max(0.0f, t));
    const float w = QuadShort(q), up = XSmooth(0.0f, 0.26f, t) * (1.0f - XSmooth(0.80f, 1.0f, t));
    AstralSky(dl, bed, XSmooth(0.0f, 0.18f, t) * (1.0f - 0.45f * XSmooth(0.80f, 1.0f, t)), 0.30f + 0.75f * XSmooth(0.0f, 0.36f, t) - 0.45f * XSmooth(0.70f, 1.0f, t), 1.6f * t + 3.4f * t * t, seed);
    // It hangs over that a moment, and comes down as it is whole.
    const float off = w * (0.05f + 0.13f * up);
    const float hr[5] = { 0.0f, off * 0.25f, off * 0.52f, off * 0.78f, off }, ha[5] = { 0.50f, 0.34f, 0.16f, 0.05f, 0.0f };
    ImVec2 sh[4], p[4];
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
    for (int i = 0; i < 4; ++i) {
        sh[i] = ImVec2(q[i].x, q[i].y + w * 0.03f * up);
        p[i] = ImVec2(c.x + (q[i].x - c.x) * (1.0f + 0.070f * up), c.y + (q[i].y - c.y) * (1.0f + 0.070f * up) - w * 0.055f * up);
    }
    Skirt(dl, sh, 2, hr, ha, 5, IM_COL32(2, 1, 8, 255), OneAll);
    const float front = 1.04f - 1.42f * XSmooth(0.16f, 0.94f, t);
    if (t < 0.98f) AstralNight(dl, p, 1.0f, NightTurn() + 2.2f * t * t, seed);
    AstralFace(dl, tex, p, flip180, front, seed);
}
// Two that are connected change places. The night opens under them; the one on top goes
// back into it and sinks away as the one below comes up past it, and out of it.
void AstralSwap(ImDrawList* dl, ImTextureID was, ImTextureID now, const ImVec2 q[4], const ImVec2 bed[4], bool flip180, float t, uint32_t seed) {
    t = std::min(1.0f, std::max(0.0f, t));
    const float w = QuadShort(q), dir = flip180 ? -1.0f : 1.0f;
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f), c2 = FxQuadUV(bed, 0.5f, 0.5f), down((FxQuadUV(bed, 0.5f, 1.0f).x - c2.x) * dir, (FxQuadUV(bed, 0.5f, 1.0f).y - c2.y) * dir);
    // One of them: how large, how far toward its owner (in half cards), how high off the table, how far turned.
    auto place = [&](float size, float off, float high, float turn, ImVec2 p[4]) {
        const ImVec2 ex((q[1].x - q[0].x + q[2].x - q[3].x) * 0.25f, (q[1].y - q[0].y + q[2].y - q[3].y) * 0.25f), ey((q[3].x - q[0].x + q[2].x - q[1].x) * 0.25f, (q[3].y - q[0].y + q[2].y - q[1].y) * 0.25f);
        const float cs = std::cos(turn), sn = std::sin(turn);
        for (int i = 0; i < 4; ++i) {
            const float x = i == 1 || i == 2 ? 1.0f : -1.0f, y = i >= 2 ? 1.457f : -1.457f, rx = x * cs - y * sn, ry = (x * sn + y * cs) / 1.457f;
            // Lying straight, its own corners; turned, the nearest thing to them.
            const ImVec2 own(q[i].x - c.x - (ex.x * x + ey.x * y / 1.457f), q[i].y - c.y - (ex.y * x + ey.y * y / 1.457f));
            p[i] = ImVec2(c.x + (ex.x * rx + ey.x * ry + own.x) * size + down.x * off, c.y + (ex.y * rx + ey.y * ry + own.y) * size + down.y * off - w * high);
        }
    };
    const float sky = XSmooth(0.0f, 0.15f, t) * (1.0f - 0.45f * XSmooth(0.84f, 1.0f, t)), wide = 0.30f + 0.80f * XSmooth(0.0f, 0.34f, t) - 0.50f * XSmooth(0.74f, 1.0f, t), spin = 1.6f * t + 3.4f * t * t;
    AstralSky(dl, bed, sky, wide, spin, seed);
    const float hr[5] = { 0.0f, w * 0.030f, w * 0.062f, w * 0.094f, w * 0.120f }, ha[5] = { 0.50f, 0.34f, 0.16f, 0.05f, 0.0f };
    ImVec2 p[4];
    const float sink = XSmooth(0.16f, 0.62f, t), up = XSmooth(0.0f, 0.13f, t) * (1.0f - XSmooth(0.16f, 0.34f, t));
    if (t < 0.62f) {
        place(1.0f + 0.045f * up - 0.52f * sink, 0.50f * std::sin(sink * 2.2f), 0.045f * up, 0.42f * sink * sink * dir, p);
        const float al = 1.0f - XSmooth(0.44f, 0.62f, t);
        if (t < 0.24f) Skirt(dl, bed, 2, hr, ha, 5, IM_COL32(2, 1, 8, (int)(255.0f * (1.0f - XSmooth(0.10f, 0.24f, t)))), OneAll);
        if (t > 0.03f) AstralNight(dl, p, al, NightTurn() + 1.8f * sink, seed);
        const float front = -0.38f + 1.42f * XSmooth(0.03f, 0.40f, t);
        if (front < 1.02f) AstralFace(dl, was, p, flip180, front, seed, al);
        // The deeper it goes, the more of the night lies over it.
        AstralSky(dl, bed, 0.62f * sink * (1.0f - XSmooth(0.50f, 0.62f, t)), wide, spin + 0.5f, seed + 3u);
    }
    if (t <= 0.30f) return;
    const float rise = XSmooth(0.30f, 0.74f, t), land = XSmooth(0.82f, 1.0f, t), high = XSmooth(0.55f, 0.78f, t) * (1.0f - land * land);
    place(0.46f + 0.54f * rise + 0.070f * high, -0.50f * std::sin((1.0f - rise) * 2.2f), 0.055f * high, -0.42f * (1.0f - rise) * (1.0f - rise) * dir, p);
    zonefx::Additive(dl, true);                                // the light that comes up with it
    const float glow = XSmooth(0.30f, 0.50f, t) * (1.0f - XSmooth(0.62f, 0.90f, t));
    const ImVec2 m = FxQuadUV(p, 0.5f, 0.5f);
    Bloom(dl, m.x, m.y, w * 0.92f, 104.0f, 74.0f, 240.0f, 0.42f * glow, 1.25f);
    zonefx::Additive(dl, false);
    if (rise > 0.75f) Skirt(dl, bed, 2, hr, ha, 5, IM_COL32(2, 1, 8, (int)(255.0f * XSmooth(0.75f, 1.0f, rise))), OneAll);
    const float in = XSmooth(0.30f, 0.44f, t);
    if (t < 0.985f) AstralNight(dl, p, in, NightTurn() + 2.2f * t * t, seed + 7u);
    AstralFace(dl, now, p, flip180, 1.04f - 1.42f * XSmooth(0.48f, 0.93f, t), seed, in);
}
static void DrawAstral(ImDrawList* dl, const XMoment& m, float w) {
    if (m.t < 0.0f || m.kind != Moment::Astral) return;        // it is down: what was left of the night goes out from it
    const float u = m.t / m.dur, k = std::exp(-m.t * 6.0f) * XSmooth(0.0f, 0.04f, m.t);
    zonefx::Additive(dl, true);
    FaceWash(dl, m.q, 14, 20, [&](float x, float y) { const float a = x - 0.5f, b = (y - 0.5f) * 1.457f; return XCol(196.0f, 176.0f, 255.0f, 0.60f * k * std::exp(-(a * a + b * b) * 5.0f)); });
    Swell(dl, m.q, (u - 0.02f) / 0.60f, w * 0.30f, w * 0.060f, kAstralMid, 0.34f, m.seed);
    zonefx::Additive(dl, false);
}

// ── Rank-Up ──────────────────────────────────────────────────────────────────
// One Xyz Monster becoming another. It rises off the table with its materials standing
// under it in tiers; light climbs them one by one until the monster at the top is white
// hot; it cools from the bottom up and is the new one; and the whole pile comes down as one.
static const float kRankDeep[3] = { 196.0f, 104.0f, 26.0f }, kRankMid[3] = { 255.0f, 184.0f, 82.0f }, kRankPale[3] = { 255.0f, 240.0f, 208.0f };
static constexpr float kRankSwap = 0.455f, kRankLand = 0.820f;
void RankUp(ImDrawList* dl, const RankView& v) {
    const float u = std::min(1.0f, std::max(0.0f, v.u));
    const bool now = u >= kRankSwap;
    const ImVec2 mid = FxQuadUV(v.q, 0.5f, 0.5f);
    const float w = QuadShort(v.q), h = std::max(1.0f, std::fabs(FxQuadUV(v.q, 0.5f, 1.0f).y - mid.y) * 2.0f);
    const float stand = std::sqrt(std::max(0.0f, 1.0f - v.tilt * v.tilt)), nearer = 0.35f + 0.65f * v.tilt, flat = 1.0f - std::min(1.0f, stand / 0.55f);     // seen from above, height shows as size and as an offset
    // Which tier each lies on. The old one goes in under the new, the rest make room.
    const float in = XSmooth(kRankSwap - 0.02f, kRankSwap + 0.16f, u), tiers = std::max(1.0f, (float)(v.pages - 1) + in);
    const float gap = std::min(0.27f, 0.84f / tiers), base = 0.08f;
    const float f0 = std::max(0.0f, (u - 0.695f) / (kRankLand - 0.695f)), fall = f0 >= 1.0f ? 0.0f : 1.0f - f0 * f0;
    const float open = XSmooth(0.01f, 0.20f, u), top = (base + gap * tiers) * open * fall;
    const float peak = std::exp(-(u - kRankSwap) * (u - kRankSwap) * 900.0f);
    auto tier = [&](const ImVec2 q[4], float i, ImVec2 out[4]) {   // i = 0 the monster; the one coming down presses those below it together
        const float own = (base + gap * (tiers - i)) * XSmooth(0.01f + 0.012f * (tiers - i), 0.20f, u) + 0.010f * open * fall * std::sin(u * 9.0f + i * 1.7f), z = i <= 0.0f ? top : std::min(own, top);
        const float f = 1.0f + z * nearer / 4.6f * (1.0f + 0.9f * flat) + (i <= 0.0f ? 0.050f * peak : 0.0f), rest = 0.065f * i / tiers, apart = (0.012f + 0.070f * flat) * std::min(1.0f, 4.0f / tiers) * i * open * fall;
        for (int k = 0; k < 4; ++k) out[k] = ImVec2(mid.x + (q[k].x - mid.x) * f, mid.y + (q[k].y - mid.y) * f + h * (rest + apart) - z * w * stand);
    };
    ImVec2 head[4]; tier(v.turn_q ? v.turn_q : v.q, 0.0f, head);
    const ImVec2 hc = FxQuadUV(head, 0.5f, 0.5f);
    const float glow = XSmooth(0.16f, 0.42f, u) * (1.0f - XSmooth(0.50f, 0.80f, u));
    // The dark it draws round it, and its shadow.
    Bloom(dl, mid.x, mid.y, w * 1.25f, 6.0f, 3.0f, 10.0f, 0.62f * open * (1.0f - XSmooth(0.70f, 0.90f, u)), 0.55f + 0.60f * v.tilt);
    LiftShadow(dl, v.q, w * (0.42f * top + 0.05f * open * fall));
    zonefx::Additive(dl, true);
    Bloom(dl, hc.x, hc.y, w * (1.05f + 0.35f * peak), kRankDeep, 0.55f * glow + 0.30f * peak, 1.30f);
    zonefx::Additive(dl, false);
    // Where the light has climbed to: past the lowest at the start, at the monster by the swap.
    const float climb = tiers + 0.8f - (tiers + 1.0f) * XSmooth(0.13f, 0.42f, u);
    auto page = [&](ImTextureID tex, float i, float hot) {
        ImVec2 q[4]; tier(v.q, i, q);
        const float e = (climb - i) / 0.62f, lit = std::min(1.0f, (std::exp(-e * e) * XSmooth(0.10f, 0.18f, u) + (climb < i ? 0.22f : 0.0f) * (1.0f - XSmooth(0.55f, 0.78f, u))) * (now ? 0.7f : 1.0f) + hot);
        if (open * fall > 0.02f) DropShadow(dl, q, 0.0f, w * 0.030f * open, w * 0.10f, 0.55f * open);
        zonefx::Additive(dl, true);
        Aura(dl, q, w * (0.20f + 0.16f * lit), kRankMid, 0.85f * lit, u * 1.6f + i, v.seed + (uint32_t)(i * 3.0f), OneAll);
        zonefx::Additive(dl, false);
        XFace(dl, tex, q, v.flip180);
        zonefx::Additive(dl, true);
        if (lit > 0.02f) FaceWash(dl, q, 10, 14, [&](float x, float y) { const float ed = std::max(std::fabs(x - 0.5f), std::fabs(y - 0.5f)) * 2.0f; return XCol(255.0f, 176.0f, 78.0f, lit * (0.20f + 0.45f * ed * ed * ed)); });
        zonefx::Additive(dl, false);
        ImVec2 r[4]; for (int k = 0; k < 4; ++k) r[k] = q[k];
        dl->AddPolyline(r, 4, XCol(212.0f + 43.0f * lit, 175.0f + 50.0f * lit, 90.0f + 80.0f * lit, 0.75f), ImDrawFlags_Closed, S(1.3f));
    };
    int at = v.pages - 1;
    for (int k = v.pages - 1; k >= 0; --k) {
        if (k == v.old) continue;
        page(v.page[k], (float)at + in, 0.0f);
        --at;
    }
    if (now) page(v.was, in, 1.0f - XSmooth(kRankSwap, kRankSwap + 0.18f, u));
    // The monster itself.
    if (open * fall > 0.02f) DropShadow(dl, head, 0.0f, w * 0.035f * open, w * 0.11f, 0.60f * open);
    zonefx::Additive(dl, true);
    Aura(dl, head, w * (0.30f + 0.24f * glow), kRankDeep, 1.05f * std::max(glow, peak), u * 1.6f, v.seed, OneAll);
    zonefx::Additive(dl, false);
    XFace(dl, now ? v.now : v.was, head, v.flip180);
    const float a = now ? XSmooth(kRankSwap + 0.01f, 0.700f, u) : XSmooth(0.315f, kRankSwap - 0.012f, u);
    if ((a > 0.0f && a < 1.0f) || std::fabs(u - kRankSwap) < 0.03f) {
        // Molten from its foot to its head, its picture still standing in the gold; at the
        // brightest it is the new one's; then it sets the same way. past = how far the front is by.
        const float front = 1.44f * a - 0.22f;
        auto past = [&](float x, float y) { return front - ((1.0f - y) + 0.20f * (0.62f * XNoise(x * 6.0f, y * 8.7f - u * 3.0f, v.seed) + 0.38f * XNoise(x * 17.0f, y * 24.0f, v.seed + 3u)) - 0.10f); };
        auto molten = [&](float x, float y) { const float p = past(x, y); return now ? 1.0f - XSmooth(-0.04f, 0.16f, p) : XSmooth(-0.12f, 0.06f, p); };
        FaceWash(dl, head, 32, 46, [&](float x, float y) {     // the metal: deeper at its border, moving inside
            const float ed = std::max(std::fabs(x - 0.5f), std::fabs(y - 0.5f)) * 2.0f, n = XNoise(x * 4.0f + u * 2.0f, y * 5.8f - u * 5.0f, v.seed + 5u), g = std::min(1.0f, 0.55f + 0.45f * n - 0.35f * ed * ed * ed + 0.5f * peak);
            return XCol(150.0f + 84.0f * g, 62.0f + 78.0f * g, 14.0f + 32.0f * g, 0.80f * molten(x, y)); });
        zonefx::Additive(dl, true);
        FacePicture(dl, now ? v.now : v.was, head, 32, 46, [&](float x, float y, ImU32& c) { const float m = molten(x, y); c = XCol(255.0f, 214.0f, 140.0f, 0.62f * m); return v.flip180 ? ImVec2(1.0f - x, 1.0f - y) : ImVec2(x, y); });
        FaceWash(dl, head, 32, 46, [&](float x, float y) {
            const float p = past(x, y), e = (p - 0.05f) / (now ? (p > 0.05f ? 0.13f : 0.06f) : 0.08f), k = std::exp(-e * e) * XSmooth(0.0f, 0.06f, a) * (1.0f - XSmooth(0.90f, 1.0f, a)), f = 0.50f * peak * molten(x, y);
            return XCol(255.0f, 120.0f + 70.0f * k + 90.0f * peak, 40.0f + 50.0f * k + 120.0f * peak, std::min(1.0f, 0.80f * k + f)); });
        zonefx::Additive(dl, false);
    }
    zonefx::Additive(dl, true);
    Bloom(dl, hc.x, hc.y, w * 0.80f, kRankPale, 0.34f * peak, 1.45f);
    if (now) Swell(dl, head, (u - kRankSwap) / 0.24f, w * 0.44f, w * 0.070f, kRankMid, 0.55f, v.seed);
    // It is down.
    const float l = (u - kRankLand) / (1.0f - kRankLand);
    if (l >= 0.0f) {
        Bloom(dl, mid.x, mid.y, w * 1.10f, kRankDeep, 0.42f * (1.0f - l) * (1.0f - l), 0.55f + 0.60f * v.tilt);
        Swell(dl, head, 0.10f + 0.90f * l, w * 0.40f, w * 0.070f, kRankMid, 0.62f, v.seed + 9u);
    }
    zonefx::Additive(dl, false);
    if (l >= 0.0f) {
        SideSmoke(dl, head, w, l, 0.36f, 0.20f, 0.50f, IM_COL32(150, 126, 100, 255), v.seed);
        SideSmoke(dl, head, w, std::min(1.0f, l * 1.25f), 0.21f, 0.13f, 0.50f, IM_COL32(214, 188, 150, 255), v.seed + 19u);
    }
}

// What lies between a card and the table: the strongest one's aura, and an Astral
// Monster going in under another.
void UnderCard(ImDrawList* dl, uint32_t key, const ImVec2 q[4], float lit, bool flip180) {
    for (const XBoss& b : g_bosses) if (b.key == key) DrawBoss(dl, b, q, lit);
    for (const XMoment& m : g_moments) {
        if (m.key != key || m.t < 0.0f) continue;
        const float w = QuadShort(q), u = std::min(1.0f, m.t / m.dur);
        if (m.kind == Moment::Manifest)                        // the mist it came in as, rolling out from under it
            MistBank(dl, q, (0.90f + 0.35f * XSmooth(0.0f, 0.10f, u)) * (1.0f - XSmooth(0.22f, 1.0f, u)), 1.05f + 0.75f * XSmooth(0.0f, 0.90f, std::pow(u, 0.7f)), (float)ImGui::GetTime(), m.code, 0.50f * u);
        if (m.kind == Moment::Astral)
            AstralSky(dl, q, (0.55f + 0.45f * XSmooth(0.0f, 0.08f, u)) * (1.0f - XSmooth(0.14f, 0.95f, u)), 0.60f + 0.60f * XSmooth(0.0f, 0.90f, std::pow(u, 0.6f)), 5.0f + 1.6f * u, m.code);
        if (m.kind != Moment::AstralUnder) continue;
        // The night opens; the card slides in under the other and is part of it by the time it is there.
        const float k = std::min(1.0f, m.t / 0.60f), e = k * k * (3.0f - 2.0f * k), out = 1.0f - e, dir = flip180 ? -1.0f : 1.0f;
        AstralSky(dl, q, 0.85f * XSmooth(0.0f, 0.16f, m.t) * (1.0f - XSmooth(0.55f, 1.0f, u)), 0.55f + 0.45f * XSmooth(0.0f, 0.35f, u) - 0.40f * XSmooth(0.55f, 1.0f, u), 1.2f * u + 2.6f * u * u, m.seed);
        if (k >= 1.0f) continue;
        int tw = 0, th = 0;
        const ImTextureID tex = textures::GetScaled(m.code, (int)(w * 1.457f), &tw, &th);
        const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f);
        ImVec2 p[4];
        for (int i = 0; i < 4; ++i) p[i] = ImVec2(c.x + (q[i].x - c.x) * (1.0f - 0.10f * e), c.y + (q[i].y - c.y) * (1.0f - 0.10f * e) + dir * w * 0.62f * out);
        const float in = XSmooth(0.0f, 0.12f, m.t), dark = XSmooth(0.10f, 0.70f, k);
        AstralArt(dl, tex, p, flip180, in * (1.0f - dark));
        AstralNight(dl, p, in * dark, NightTurn(), m.seed);
    }
}

void DrawMoments(ImDrawList* dl, float dt) {
    const int frame = ImGui::GetFrameCount();
    WardStep(dt);
    StandStep(dt);
    for (XStand& w : g_stands) if (w.frame == frame) { DrawChain(dl, w, w.chain[1], 1); DrawChain(dl, w, w.chain[0], 0); }
    for (XWard& w : g_wards) if (w.frame == frame) DrawWard(dl, w);
    for (size_t i = 0; i < g_moments.size(); ) {
        XMoment& m = g_moments[i];
        const bool here = m.frame == frame;
        m.t += dt;
        // Never placed, over, or the card has gone (the dark it threw off still rolls on).
        if (m.t >= m.dur || (m.frame < 0 && m.t > 0.25f) || (!here && m.frame >= 0 && m.kind != Moment::Negate)) {
            g_moments.erase(g_moments.begin() + (long)i); continue; }
        ++i;
        if (m.frame < 0) continue;
        const ImVec2 c = FxQuadUV(m.q, 0.5f, 0.5f);
        const float w = (std::fabs(m.q[1].x - m.q[0].x) + std::fabs(m.q[2].x - m.q[3].x)) * 0.5f;
        const float h = (std::fabs(m.q[3].y - m.q[0].y) + std::fabs(m.q[2].y - m.q[1].y)) * 0.5f;
        if (w < 4.0f || h < 4.0f) continue;
        const float sw = std::min(w, h * 1.05f);               // a card on its side reaches no further
        switch (m.kind) {
            case Moment::Negate:   DrawNegate(dl, m, c, sw, h, here); break;
            case Moment::Target:   DrawTarget(dl, m, c, sw, h); break;
            case Moment::Stronger: DrawStronger(dl, m, c, w, h); break;
            case Moment::Weaker:   DrawWeaker(dl, m, c, w, h); break;
            case Moment::Defend:   DrawDefend(dl, m, c, w, h); break;
            case Moment::Strike:   DrawStrike(dl, m, c, w, h); break;
            case Moment::Taken:    DrawTaken(dl, m, c, sw, h); break;
            case Moment::Set:      break;                  // only how it lies: see Press
            case Moment::Ambush:   DrawAmbush(dl, m, c, w, h); break;
            case Moment::Manifest: DrawManifest(dl, m, QuadShort(m.q)); break;
            case Moment::CastMonster: case Moment::CastSpell: case Moment::CastTrap: DrawCast(dl, m, c, w, h); break;
            case Moment::Astral: case Moment::AstralUnder: DrawAstral(dl, m, QuadShort(m.q)); break;
        }
    }
    for (size_t i = 0; i < g_equips_fx.size(); ) {
        XEquip& e = g_equips_fx[i];
        const bool here = e.fa == frame && e.fb == frame;
        if (e.t <= 0.0f && !here) e.wait += dt; else e.t += dt;
        // Never both in place, over, or the monster has gone. The Spell may leave once it has given.
        if (e.wait > 1.6f || e.t >= kEquipDur || (e.t > 0.0f && (e.fb != frame || (e.fa != frame && e.t < 0.30f)))) {
            g_equips_fx.erase(g_equips_fx.begin() + (long)i); continue; }
        ++i;
        if (e.t > 0.0f) DrawEquip(dl, e);
    }
}

// ── A card is Set: its weight comes down on the table ───────────────────────
// Its shadow closes in under it, and a little of the dust it lands in is squeezed out
// from beneath and drifts up off its sides.
struct XPress { ImVec2 q[4]; float t; uint32_t seed; };
static std::vector<XPress> g_presses;
static constexpr float kPressDur = 1.05f;
void Press(const ImVec2 q[4]) {
    if (g_presses.size() >= 12) g_presses.erase(g_presses.begin());
    XPress p; p.t = 0.0f; p.seed = (uint32_t)(SummonRand01() * 1.0e6f);
    for (int i = 0; i < 4; ++i) p.q[i] = q[i];
    g_presses.push_back(p);
}
void DrawPresses(ImDrawList* dl, float dt) {
    for (size_t i = 0; i < g_presses.size(); ) {
        XPress& p = g_presses[i];
        p.t += dt;
        if (p.t >= kPressDur) { g_presses.erase(g_presses.begin() + (long)i); continue; }
        ++i;
        auto edge = [&](int a, int b) { return std::sqrt((p.q[a].x - p.q[b].x) * (p.q[a].x - p.q[b].x) + (p.q[a].y - p.q[b].y) * (p.q[a].y - p.q[b].y)); };
        const float w = std::min(edge(0, 1), edge(0, 3) * 1.1f);
        const float in = XSmooth(0.0f, 0.05f, p.t) * (1.0f - XSmooth(0.12f, 0.52f, p.t)), off = w * (0.055f + 0.085f * (1.0f - XSmooth(0.0f, 0.10f, p.t)));
        const float hr[5] = { 0.0f, off * 0.25f, off * 0.52f, off * 0.78f, off }, ha[5] = { 0.66f * in, 0.44f * in, 0.20f * in, 0.06f * in, 0.0f };
        Skirt(dl, p.q, 2, hr, ha, 5, IM_COL32(4, 2, 4, 255), OneAll);
        const float u = std::max(0.0f, (p.t - 0.02f) / (kPressDur - 0.02f));
        SideSmoke(dl, p.q, w, u, 0.32f, 0.22f, 0.46f, IM_COL32(126, 118, 118, 255), p.seed);
        SideSmoke(dl, p.q, w, std::min(1.0f, u * 1.25f), 0.19f, 0.14f, 0.48f, IM_COL32(196, 186, 178, 255), p.seed + 19u);
    }
}

// ── A battle's blow, as hard as the difference between the two ───────────────
struct XClash { float x, y, ux, uy, r, p, t; int won; uint32_t seed; int a; };      // a: whose Attribute lights it, -1 = plain gold
struct XKnock { uint32_t key; float dx, dy, t; };
static std::vector<XClash> g_clashes;
static std::vector<XKnock> g_knocks;
static constexpr float kKnockDur = 0.55f;
void Shove(uint32_t key, float dx, float dy) {
    g_knocks.erase(std::remove_if(g_knocks.begin(), g_knocks.end(), [&](const XKnock& k) { return k.key == key; }), g_knocks.end());
    g_knocks.push_back({ key, dx, dy, 0.0f });
}
void Clash(float x, float y, float ux, float uy, float card_h, float power, int won, uint32_t target, const ImVec2* q, uint32_t attr) {
    if (g_clashes.size() >= 4) g_clashes.erase(g_clashes.begin());
    g_clashes.push_back({ x, y, ux, uy, card_h, power, 0.0f, won, (uint32_t)(SummonRand01() * 1.0e6f), AttrIx(attr) });
    const float push = card_h * (won > 0 ? 0.050f + 0.170f * power : won == 0 ? 0.060f : 0.022f);
    g_knocks.erase(std::remove_if(g_knocks.begin(), g_knocks.end(), [&](const XKnock& k) { return k.key == target; }), g_knocks.end());
    g_knocks.push_back({ target, ux * push, uy * push, 0.0f });
    if (q && g_waves.size() < 12) {                            // what it kicks up off the table
        XWave wv;
        for (int i = 0; i < 4; ++i) wv.q[i] = q[i];
        wv.t = 0.0f; wv.dur = 0.30f + 0.28f * power; wv.reach = card_h * (0.22f + 0.62f * power); wv.a = 0.22f + 0.33f * power; wv.seed = g_clashes.back().seed;
        g_waves.push_back(wv);
    }
    const int puffs = (int)(7.0f * power);
    const float s = won < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < puffs; ++i) {                          // and what is carried on past it
        FxP* p = FxNew(); if (!p) return;
        const float a = FxR(-0.75f, 0.75f), c = std::cos(a), k = std::sin(a), v = card_h * FxR(1.4f, 3.4f) * (0.5f + 0.7f * power) * s;
        p->x = x + FxR(-0.25f, 0.25f) * card_h; p->y = y + FxR(-0.20f, 0.20f) * card_h;
        p->vx = (ux * c - uy * k) * v; p->vy = (uy * c + ux * k) * v; p->drag = 5.0f; p->grav = -S(14.0f); p->turb = S(26.0f);
        p->flags = kFxSoft; p->life = FxR(0.34f, 0.70f); p->r0 = card_h * FxR(0.09f, 0.15f); p->r1 = p->r0 * 2.6f; p->alpha = 0.085f;
        p->c0 = IM_COL32(226, 176, 130, 255); p->c1 = IM_COL32(140, 104, 92, 255); p->c2 = IM_COL32(66, 54, 58, 255);
    }
}
ImVec2 KnockAt(uint32_t key) {
    for (const XKnock& k : g_knocks) {
        if (k.key != key) continue;
        const float e = XSmooth(0.0f, 0.045f, k.t) * std::exp(-std::max(0.0f, k.t - 0.05f) * 8.0f) * (1.0f - XSmooth(kKnockDur * 0.7f, kKnockDur, k.t));
        return ImVec2(k.dx * e, k.dy * e);
    }
    return ImVec2(0.0f, 0.0f);
}
bool PosesOn() { return MomentsOn() || !g_knocks.empty() || !g_stands.empty(); }
static void DrawPulses(ImDrawList* dl, float dt);
void DrawClashes(ImDrawList* dl, float dt) {
    DrawPulses(dl, dt);
    static const AttrLook plain = { { 168.0f, 26.0f, 20.0f }, { 255.0f, 176.0f, 88.0f }, { 255.0f, 238.0f, 208.0f } };
    for (size_t i = 0; i < g_knocks.size(); ) {
        if ((g_knocks[i].t += dt) >= kKnockDur) g_knocks.erase(g_knocks.begin() + (long)i); else ++i;
    }
    for (size_t i = 0; i < g_clashes.size(); ) {
        XClash& c = g_clashes[i];
        c.t += dt;
        const AttrLook& look = c.a < 0 ? plain : kAttr[c.a];
        const float *hot = look.pale, *gold = look.mid, *deep = look.deep;
        const float dur = 0.42f + 0.30f * c.p, u = c.t / dur;
        if (u >= 1.0f) { g_clashes.erase(g_clashes.begin() + (long)i); continue; }
        ++i;
        const float eo = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), fd = (1.0f - u) * (1.0f - u);
        zonefx::Additive(dl, true);
        // The light of it, there and gone.
        const float fl = std::exp(-c.t * 15.0f);
        Bloom(dl, c.x, c.y, c.r * (0.62f + 1.05f * c.p), gold, (0.18f + 0.32f * c.p) * fl);
        Bloom(dl, c.x, c.y, c.r * (0.24f + 0.38f * c.p), hot, (0.26f + 0.36f * c.p) * fl);
        for (int side = 0; side < 2; ++side) {
            if (c.won ? side : false) continue;                 // even: both are thrown off
            const float s = c.won < 0 || side ? -1.0f : 1.0f, ux = c.ux * s, uy = c.uy * s;
            // It goes on through, a long soft blade of light.
            const float ln = c.r * (0.60f + 2.10f * c.p) * (0.30f + 0.70f * eo);
            ImVec2 p[12];
            const float tail = c.r * 0.34f / (ln + c.r * 0.34f);    // it has no edge where it starts, either
            for (int k = 0; k < 12; ++k) { const float v = ln - (ln + c.r * 0.34f) * (float)k / 11.0f; p[k] = ImVec2(c.x + ux * v, c.y + uy * v); }
            Veil(dl, p, 12, c.r * (0.30f + 0.22f * c.p) * (1.0f - 0.7f * u), deep, (0.22f + 0.46f * c.p) * fd, tail * 1.6f);
            Veil(dl, p, 12, c.r * (0.10f + 0.09f * c.p) * (1.0f - 0.8f * u), gold, (0.20f + 0.60f * c.p) * fd * fd, tail * 1.6f);
            // And the air driven ahead of it.
            const float at = c.r * (0.10f + (0.55f + 1.25f * c.p) * eo), k = (0.12f + 0.46f * c.p) * std::pow(1.0f - u, 1.5f) * XSmooth(0.0f, 0.06f, u);
            Shell(dl, c.x + ux * at, c.y + uy * at, -ux, -uy, c.r * (0.42f + (0.34f + 0.46f * c.p) * eo), deep, gold, true, [&](float v, float, float body, bool rim) {
                return rim ? 0.0f : body * k * std::exp(-v * v * 1.5f) * (1.0f - XSmooth(1.0f, 1.5f, std::fabs(v))) * (0.70f + 0.55f * XNoise(v * 2.2f + 4.0f, u * 2.0f, c.seed)); });
        }
        zonefx::Additive(dl, false);
    }
}

// ── An Xyz Material spent ────────────────────────────────────────────────────
// It is drawn out from under the monster on the side its pile lies, and burns from
// its far edge in to the monster, which takes the light of it.
struct XSpend {
    uint32_t code, seed; bool flip, down; ImVec2 q[4]; float su, sv, out, tx, ty, t, owed; std::vector<float> f;
};
static std::vector<XSpend> g_spends;
static constexpr float kSpendOut = 0.27f, kSpendBurn = 0.20f, kSpendEnd = 0.92f, kSpendLit = 0.46f;
float SpendMaterial(uint32_t code, bool flip180, const ImVec2 q[4], float tx, float ty) {
    if (g_spends.size() >= 10) g_spends.erase(g_spends.begin());
    const ImVec2 c = FxQuadUV(q, 0.5f, 0.5f), ax(q[1].x - q[0].x, q[1].y - q[0].y), ay(q[3].x - q[0].x, q[3].y - q[0].y);
    int before = 0;
    for (const XSpend& e : g_spends) before += e.t < kSpendOut && std::fabs(FxQuadUV(e.q, 0.5f, 0.5f).x - c.x) < 4.0f && std::fabs(FxQuadUV(e.q, 0.5f, 0.5f).y - c.y) < 4.0f;
    XSpend s{};
    s.code = code; s.seed = (uint32_t)(SummonRand01() * 1.0e6f) + code * 31u; s.flip = flip180; s.tx = tx; s.ty = ty;
    for (int i = 0; i < 4; ++i) s.q[i] = q[i];
    const float to = (tx >= c.x ? 1.0f : -1.0f) * (before & 1 ? -1.0f : 1.0f);        // two at once go to either side
    if (std::fabs(ax.x) >= std::fabs(ay.x)) { s.su = ax.x > 0.0f ? to : -to; s.out = 0.62f; }
    else                                    { s.sv = ay.x > 0.0f ? to : -to; s.out = 0.43f; }
    s.t = -0.13f * (float)before;
    s.f.resize(kXN);
    for (int j = 0; j <= kXV; ++j)
        for (int i = 0; i <= kXU; ++i) {
            const float u = (float)i / kXU, v = (float)j / kXV, e = s.su != 0.0f ? (s.su > 0.0f ? 1.0f - u : u) : (s.sv > 0.0f ? 1.0f - v : v);
            s.f[(size_t)(j * (kXU + 1) + i)] = 0.34f * (0.62f * XNoise(u * 6.0f, v * 8.7f, s.seed) + 0.38f * XNoise(u * 15.0f, v * 22.0f, s.seed + 7u)) + 0.66f * e / s.out;
        }
    g_spends.push_back(std::move(s));
    return (0.80f + 0.13f * (float)before) / settings::CardSpeedScale();
}
void DrawSpends(ImDrawList* dl, float dt) {
    const float sp = settings::CardSpeedScale();
    for (size_t n = 0; n < g_spends.size(); ) {
        XSpend& s = g_spends[n];
        s.t += dt * sp;
        if (s.t >= kSpendEnd + 0.28f) { g_spends.erase(g_spends.begin() + (long)n); continue; }
        ++n;
        if (s.t <= 0.0f) continue;
        const float k = std::min(1.0f, s.t / kSpendOut), out = s.out * (1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k)) * (1.0f + 0.05f * std::sin(k * 3.14159265f));
        const float u = (s.t - kSpendBurn) / (kSpendEnd - kSpendBurn), front = -0.10f + 1.18f * std::min(1.0f, std::max(0.0f, u));
        const float wide = std::sqrt((s.q[1].x - s.q[0].x) * (s.q[1].x - s.q[0].x) + (s.q[1].y - s.q[0].y) * (s.q[1].y - s.q[0].y));
        if (u < 1.0f) {
            // Only what has come out from under the monster is there to be seen: the rest is
            // folded up on the line of its edge.
            static ImVec2 P[kXN]; static float gone[kXN];
            for (int j = 0; j <= kXV; ++j)
                for (int i = 0; i <= kXU; ++i) {
                    const int at = j * (kXU + 1) + i;
                    float x = (float)i / kXU + s.su * out, y = (float)j / kXV + s.sv * out;
                    const float past = s.su > 0.0f ? x - 1.0f : s.su < 0.0f ? -x : s.sv > 0.0f ? y - 1.0f : -y;
                    if (past < 0.0f) { if (s.su > 0.0f) x = 1.0f; else if (s.su < 0.0f) x = 0.0f; else if (s.sv > 0.0f) y = 1.0f; else y = 0.0f; }
                    gone[at] = past < (s.su != 0.0f ? -1.05f / kXU : -1.05f / kXV) ? 1.0f : 0.0f;
                    P[at] = FxQuadUV(s.q, x, y);
                    const float d = s.f[(size_t)at] - front;
                    if (d < 0.16f && d > -0.06f && past > 0.0f) { const float c = 1.0f - std::max(0.0f, d) / 0.16f; P[at].y -= wide * 0.050f * c * c; }
                }
            const float held = 1.0f - XSmooth(0.05f, 0.62f, u), reach = out * (1.0f - 0.85f * XSmooth(0.02f, 0.70f, u));   // drawn in with what is left of it
            if (held > 0.01f) {                                 // its shadow on the table
                ImVec2 h[4];
                for (int c = 0; c < 4; ++c) {
                    float x = (c == 1 || c == 2) ? 1.0f : 0.0f, y = c >= 2 ? 1.0f : 0.0f;
                    if (s.su > 0.0f)      x = x > 0.5f ? 1.0f + reach : 1.0f;
                    else if (s.su < 0.0f) x = x > 0.5f ? 0.0f : -reach;
                    else if (s.sv > 0.0f) y = y > 0.5f ? 1.0f + reach : 1.0f;
                    else                  y = y > 0.5f ? 0.0f : -reach;
                    h[c] = FxQuadUV(s.q, x, y);
                }
                LiftShadow(dl, h, wide * 0.050f * held * k);
            }
            int tw = 0, th = 0;
            ImTextureID tex = textures::GetScaled(s.code, (int)(wide * 1.457f), &tw, &th);
            if (!tex) tex = CardBack(wide * 1.457f, &tw, &th);
            XMesh(dl, tex, P, s.flip, XMode::Cost, front, s.f.data(), s.seed, 0.0f, XSmooth(0.0f, 0.05f, s.t), gone);
            if (u > 0.0f) {
                s.owed += 64.0f * dt * sp;
                int want = (int)s.owed; s.owed -= (float)want;
                for (int tries = 0; want > 0 && tries < 200; ++tries) {
                    const int pk = (int)(SummonRand01() * 0.9999f * (float)kXN);
                    const float d = s.f[(size_t)pk] - front;
                    if (d > 0.03f || d < -0.09f || gone[pk] > 0.0f) continue;
                    FxP* p = FxNew(); if (!p) break;
                    --want;
                    const float dx = s.tx - P[pk].x, dy = s.ty - P[pk].y;
                    p->x = p->vx = P[pk].x; p->y = p->vy = P[pk].y; p->ax = s.tx + FxR(-wide, wide) * 0.16f; p->ay = s.ty + FxR(-wide, wide) * 0.20f;
                    p->rvx = -dy * FxR(-0.12f, 0.12f); p->rvy = dx * FxR(-0.12f, 0.12f) - FxR(S(12.0f), S(40.0f));
                    p->flags = kFxHome | kFxDust; p->life = FxR(0.46f, 0.74f) / sp; p->turb = S(6.0f); p->r0 = FxR(S(0.8f), S(1.6f)); p->r1 = p->r0 * 0.4f; p->alpha = 0.85f;
                    const bool night = SummonRand01() < 0.40f;
                    p->c0 = IM_COL32(255, 236, 190, 255); p->c1 = night ? IM_COL32(150, 116, 214, 255) : IM_COL32(236, 172, 84, 255); p->c2 = night ? IM_COL32(64, 44, 120, 255) : IM_COL32(128, 66, 30, 255);
                }
            }
        }
        // Paid: the monster has the light of it.
        const float g = (s.t - (kSpendEnd - 0.24f)) / kSpendLit;
        if (g > 0.0f && g < 1.0f) {
            static const float lit[3] = { 255.0f, 206.0f, 128.0f }, late[3] = { 146.0f, 104.0f, 226.0f };
            zonefx::Additive(dl, true);
            Aura(dl, s.q, wide * 0.55f, lit, 0.85f * XSmooth(0.0f, 0.22f, g) * (1.0f - XSmooth(0.30f, 1.0f, g)), s.t, s.seed, OneAll);
            Swell(dl, s.q, g, wide * 0.34f, wide * 0.05f, late, 0.85f, s.seed + 5u);
            zonefx::Additive(dl, false);
        }
    }
}

// ── An attack that is stopped ────────────────────────────────────────────────
// The wall is only seen where it is struck: light runs out over it from there, in
// rings that lie across the line of the attack.
struct XWall { float x, y, ux, uy, r, t; uint32_t seed; };
static std::vector<XWall> g_walls;
void WallHit(float x, float y, float ux, float uy, float r) {
    if (g_walls.size() >= 4) g_walls.erase(g_walls.begin());
    g_walls.push_back({ x, y, ux, uy, r, 0.0f, (uint32_t)(ImGui::GetFrameCount() * 31 + 7) });
}
void DrawWalls(ImDrawList* dl, float dt) {
    static const float deep[3] = { 40.0f, 96.0f, 214.0f }, mid[3] = { 120.0f, 184.0f, 255.0f }, pale[3] = { 232.0f, 244.0f, 255.0f };
    const float kDur = 0.86f;
    for (size_t i = 0; i < g_walls.size(); ) {
        XWall& w = g_walls[i];
        w.t += dt;
        if (w.t >= kDur) { g_walls.erase(g_walls.begin() + (long)i); continue; }
        ++i;
        const float u = w.t / kDur, gone = 1.0f - XSmooth(0.46f, 1.0f, u), fl = std::exp(-w.t * 8.5f);
        const float reach = 1.45f * (1.0f - std::pow(1.0f - std::min(1.0f, u * 2.1f), 3.0f)) + 0.05f;
        // Light running out over it from where it was struck: three crests, each fainter.
        auto crest = [&](float dist) {
            float v = 0.0f;
            for (int k = 0; k < 3; ++k) {
                const float f = (w.t - 0.085f * (float)k) / 0.62f;
                if (f <= 0.0f || f >= 1.0f) continue;
                const float r = 1.50f * (1.0f - (1.0f - f) * (1.0f - f)), e = (dist - r) / (0.055f + 0.09f * f);
                v += std::exp(-e * e) * (1.0f - f) * (1.0f - 0.26f * (float)k);
            }
            return v; };
        zonefx::Additive(dl, true);
        Bloom(dl, w.x, w.y, w.r * 1.30f, deep, 0.52f * fl);
        Shell(dl, w.x, w.y, w.ux, w.uy, w.r, deep, mid, false, [&](float s, float d, float body, bool rim) {
            const float as = std::fabs(s), open = 1.0f - XSmooth(reach - 0.42f, reach, as), side = 1.0f - XSmooth(0.55f, 1.45f, as);
            const float c = crest(std::sqrt(s * s + d * d * 2.6f)), grain = 0.72f + 0.42f * XNoise(s * 3.2f + 9.0f, d * 7.0f + u * 1.5f, w.seed);
            return body * open * side * gone * (0.62f * grain + 0.55f * fl) + (rim ? 0.0f : 1.0f) * c * side * (0.42f + 0.60f * body) * (1.0f - 0.55f * d); });
        Bloom(dl, w.x, w.y, w.r * 0.52f, mid, 0.70f * fl);
        Bloom(dl, w.x, w.y, w.r * 0.20f, pale, 0.95f * fl);
        zonefx::Additive(dl, false);
    }
}

} // namespace dfx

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
                // Its outline goes first, softly, from the border inward.
                const float melt = XSmooth(0.10f, 0.50f, u), hem = XSmooth(0.0f, 0.02f + 0.85f * melt, 1.0f - rr + (1.0f - melt) * 0.02f);
                const float rim = hem * (1.0f - XSmooth(0.02f, 0.34f, e) * XSmooth(0.25f, 1.0f, std::min(1.0f, l * 0.92f)));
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
            // It reaches as far in as out: the border melts in it, and is never a line round it.
            const float w = o.side * (1.0f - 0.45f * e), r[9] = { -w * 0.30f, -w * 0.17f, -w * 0.07f, 0.0f, w * 0.05f, w * 0.11f, w * 0.18f, w * 0.27f, w * 0.38f };
            const float a[9] = { 0.0f, 0.11f * edge, 0.32f * edge, 0.42f * edge, 0.32f * edge, 0.16f * edge, 0.065f * edge, 0.018f * edge, 0.0f };
            Skirt(dl, cq, 6, r, a, 9, rgb(lk.mid), [](int, int) { return 1.0f; });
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
            Veil(dl, p, N, half, c[0], c[1], c[2], al, 0.10f);       // its head is lost in the ball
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

float CardExitHold(Exit kind) { return kind == Exit::Ash ? XDur(kind) * 1.34f : kind == Exit::Banish ? XDur(kind) * 1.02f : XDur(kind) * 0.80f + XCarry(); }

// Opens the rift at (x,y), or keeps one already open there open for longer.
static void OpenTear(float x, float y, float hold, uint32_t seed, float half) {
    for (XTear& tr : g_tears)
        if (std::fabs(tr.x - x) < 4.0f && std::fabs(tr.y - y) < 4.0f && tr.t < tr.hold) {
            if (tr.t + hold > tr.hold) tr.hold = tr.t + hold;
            return;
        }
    g_tears.push_back(XTear{ x, y, 0.0f, hold, seed, half });
}

static uint32_t g_exit_last = 0;
uint32_t LastExit() { return g_exit_last; }
void DelayExit(uint32_t id, float wait) { for (XGhost& g : g_exits) if (g.id == id) g.t -= wait; }
float CardExit(Exit kind, uint32_t code, bool face_up, bool flip180, const ImVec2 q[4],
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
    XFieldGrid(kind == Exit::Fire ? XMode::Fire : kind == Exit::Ash ? XMode::Ash : XMode::Banish, g.seed, bu, bv, g.f.data());
    static uint32_t s_id = 0;
    g.id = g_exit_last = ++s_id;
    float wait = 0.0f;
    if (kind == Exit::Ash) {                                   // one after another out of the hand
        int before = 0;
        for (const XGhost& e : g_exits) before += e.kind == Exit::Ash && e.t < 0.02f;
        wait = 0.09f * (float)std::min(before, 6) / settings::CardSpeedScale();
        g.t = -wait;
    }
    g_exits.push_back(std::move(g));
    if (kind == Exit::Banish) OpenTear(tx, ty, XDur(kind) * 0.94f, code * 31u + (uint32_t)tx, 0.5f * std::sqrt(vx.x * vx.x + vx.y * vx.y));
    return wait;
}
float RiftOpen(float x, float y, float half, uint32_t seed) {
    const float wait = 0.13f / settings::CardSpeedScale();
    OpenTear(x, y, wait + 0.26f / settings::CardSpeedScale(), seed, half);
    return wait;
}
float RiftOut(uint32_t code, bool face_up, bool flip180, const ImVec2 q[4], float fx, float fy) {
    CardExit(Exit::Banish, code, face_up, flip180, q, fx, fy);
    XGhost& g = g_exits.back();
    const float wait = 0.12f / settings::CardSpeedScale();
    g.back = true; g.t = -wait; g.dur *= 1.08f;
    for (XTear& tr : g_tears)                                  // shut once the last of it is through
        if (std::fabs(tr.x - fx) < 4.0f && std::fabs(tr.y - fy) < 4.0f) tr.hold = std::max(tr.t + wait + g.dur * 0.60f, tr.hold - g.dur);
    return wait + g.dur * 0.90f;                               // it has been lying flat for the last tenth
}

static constexpr float kAshOver = 1.45f;         // the dust is in, this far on
// A discarded card on its way: tossed clear of the hand, then drawn toward the pile,
// turning a little and shrinking as there is less and less of it.
static ImVec2 AshAt(const XGhost& g, float u) {
    const ImVec2 c = FxQuadUV(g.q, 0.5f, 0.5f);
    const float go = u < 1.0f ? 0.74f * XSmooth(0.0f, 1.30f, u) / XSmooth(0.0f, 1.30f, 1.0f) : 0.74f + 0.26f * std::min(1.0f, (u - 1.0f) / 0.42f), toss = std::sin(std::min(1.0f, u * 1.15f) * 3.14159265f);
    return ImVec2(c.x + (g.tx - c.x) * go, c.y + (g.ty - c.y) * go + g.dy * 0.55f * toss);
}
static void AshPose(const XGhost& g, float u, ImVec2 q[4]) {
    const ImVec2 c = FxQuadUV(g.q, 0.5f, 0.5f), at = AshAt(g, u);
    const float e = XSmooth(0.0f, 1.0f, u), sc = 1.0f - 0.30f * e, an = ((g.tx > c.x) ? 0.20f : -0.20f) * (g.dy > 0.0f ? -1.0f : 1.0f) * e, cs = std::cos(an) * sc, sn = std::sin(an) * sc;
    for (int i = 0; i < 4; ++i) {
        const float x = g.q[i].x - c.x, y = g.q[i].y - c.y;
        q[i] = ImVec2(at.x + x * cs - y * sn, at.y + x * sn + y * cs);
    }
}
// The dust hanging along the way it has come.
static void AshHaze(ImDrawList* dl, const XGhost& g, float u, const ImVec2 q[4], float side) {
    const float k = XSmooth(0.14f, 0.44f, u) * (1.0f - XSmooth(1.05f, kAshOver, u));
    if (k > 0.01f) {
        ImVec2 p[14];
        const float a0 = std::max(0.0f, u - 0.52f);
        for (int L = 0; L < 2; ++L) {
            for (int i = 0; i < 14; ++i) {
                const float w = (float)i / 13.0f;
                p[i] = AshAt(g, a0 + (u - a0) * w);
                p[i].x += side * 0.10f * std::sin(w * 5.0f + (float)L * 2.4f + (float)(g.seed & 7u)) * (1.0f - w);
            }
            Veil(dl, p, 14, side * (L ? 0.46f : 0.80f) * (1.0f - 0.35f * XSmooth(0.7f, kAshOver, u)), L ? 128.0f : 88.0f, L ? 122.0f : 82.0f, L ? 124.0f : 86.0f, (L ? 0.17f : 0.24f) * k, 0.40f);
        }
    }
    // Its shadow, so it is off the table while there is still a card to cast one.
    LiftShadow(dl, q, side * 0.07f * XSmooth(0.0f, 0.14f, u) * (1.0f - XSmooth(0.30f, 0.62f, u)));
}

static void DrawSmokes(ImDrawList* dl, float dt);
void DrawExits(ImDrawList* dl, float dt) {
    DrawSmokes(dl, dt);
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
        const float ran = g.t / g.dur;
        if (ran >= (g.kind == Exit::Ash ? kAshOver : g.back ? 0.90f : 1.0f)) { g_exits.erase(g_exits.begin() + (long)gi); continue; }
        ++gi;
        if (g.back && g.t < 0.0f) continue;                    // still on the other side
        const float u = g.back ? 1.0f - ran : std::min(1.0f, std::max(0.0f, ran));
        const bool ban = g.kind == Exit::Banish, ash = g.kind == Exit::Ash;
        const XMode m = ash ? XMode::Ash : ban ? XMode::Banish : XMode::Fire;
        // Banished, it only frays: the rift takes the card itself.
        const float front = ash ? -0.12f + 1.16f * XSmooth(0.10f, 1.02f, u) : ban ? -0.10f + 0.34f * XSmooth(0.05f, 1.0f, u) : g.t < 0.0f ? -9.0f : -0.10f + 1.12f * (u * (0.70f + 0.30f * u));
        const float eo = 1.0f - (1.0f - u) * (1.0f - u);
        ImVec2 q[4];
        for (int i = 0; i < 4; ++i) q[i] = ImVec2(g.q[i].x + g.dx * eo, g.q[i].y + g.dy * eo);
        if (ash) AshPose(g, u, q);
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
                    // Pulled long, its sides thin away to light instead of ending in a cut edge.
                    const float thin = XSmooth(0.08f, 0.50f, s), side_ = 1.0f - XSmooth(0.0f, 0.46f * thin + 0.001f, XEdge(cu, cv));
                    gone[k] = 1.0f - (1.0f - XSmooth(0.90f, 1.0f, s)) * (1.0f - thin * side_);
                    glow[k] = 0.10f * thin + 0.40f * XSmooth(0.45f, 0.98f, s);
                }
        } else {
            for (int j = 0; j <= kXV; ++j)
                for (int i = 0; i <= kXU; ++i) {
                    const int k = j * (kXU + 1) + i;
                    P[k] = FxQuadUV(q, (float)i / kXU, (float)j / kXV);
                    if (ash) {                                 // it comes loose and is left behind
                        const float x = g.f[(size_t)k] - front;
                        if (x < 0.20f && x > -0.08f) {
                            const float c = 1.0f - std::max(0.0f, x) / 0.20f, n = XNoise((float)i * 11.9f / kXU, (float)j * 16.8f / kXV, g.seed + 3u);
                            const float gx = g.tx - g.q[0].x, gy = g.ty - g.q[0].y, l = std::sqrt(gx * gx + gy * gy) + 0.01f;
                            P[k].x -= gx / l * side * 0.16f * c * c * n;
                            P[k].y -= gy / l * side * 0.16f * c * c * n - side * 0.03f * c * c;
                        }
                        continue;
                    }
                    // Paper curls up and away as the fire comes to it.
                    const float x = g.f[(size_t)k] - front;
                    if (x < 0.16f && x > -0.06f) {
                        const float c = 1.0f - std::max(0.0f, x) / 0.16f;
                        P[k].y -= side * 0.055f * c * c;
                        P[k].x += side * 0.022f * c * c * std::sin(g.t * 17.0f + (float)j * 24.0f / kXV);
                    }
                }
        }
        if (ash) { AshHaze(dl, g, ran, q, side); if (ran >= 1.0f) continue; }
        XMesh(dl, tex, P, g.flip, m, front, g.f.data(), g.seed, XSmooth(0.0f, 0.35f, u), 1.0f, ban ? gone : nullptr, ban ? glow : nullptr);
        // An effect's destruction starts with a flash of heat over the card.
        if (g.kind == Exit::Fire && g.t > 0.0f && u < 0.22f) {
            const float k = 1.0f - u / 0.22f;
            zonefx::Additive(dl, true);
            dl->AddQuadFilled(q[0], q[1], q[2], q[3], IM_COL32(255, 120, 60, (int)(120.0f * k * k)));
            zonefx::Additive(dl, false);
        }
        // Motes leave from wherever the front is now. Points are thrown at the
        // card at random and kept when the front has just reached them, so the
        // spray follows the burn line without having to trace it.
        if (g.back) continue;
        const float rate = g.t < 0.0f ? 0.0f : ash ? 420.0f : ban ? 80.0f : 130.0f;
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
            if (ash) {
                // Fine grey flakes: they hang where they fell off, then are drawn after it.
                p->vx = o.x; p->vy = o.y; p->ax = g.tx + FxR(-side, side) * 0.20f; p->ay = g.ty + FxR(-side, side) * 0.24f;
                p->rvx = nx * FxR(-0.12f, 0.12f) * dl2; p->rvy = ny * FxR(-0.12f, 0.12f) * dl2 + FxR(-S(10.0f), S(16.0f));
                p->flags = kFxHome | kFxDust;
                p->life = left * FxR(0.55f, 0.95f) + XCarry() * FxR(0.55f, 0.95f);
                p->turb = S(9.0f); p->r0 = FxR(S(0.55f), S(1.25f)); p->r1 = p->r0 * 0.6f; p->alpha = 0.80f;
                const bool warm = SummonRand01() < 0.14f;
                p->c0 = warm ? IM_COL32(226, 138, 92, 255) : IM_COL32(196, 190, 190, 255);
                p->c1 = IM_COL32(142, 136, 138, 255); p->c2 = IM_COL32(84, 80, 84, 255);
                continue;
            }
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

// ── Light for the rest of the board ──────────────────────────────────────────
void GlowDot(ImDrawList* dl, float x, float y, float r, ImU32 col) {
    const ImTextureID pic = textures::GetUI("fx/spark");
    if (!pic) { FxDot(dl, ImGui::GetFontTexUvWhitePixel(), x, y, r, col); return; }
    dl->PushTexture(pic); FxGlowDot(dl, x, y, r, col); dl->PopTexture();
}
void GlowStreak(ImDrawList* dl, float x, float y, float dx, float dy, float len, float wid, ImU32 col) {
    const ImTextureID pic = textures::GetUI("fx/spark");
    if (!pic) { FxStreak(dl, ImGui::GetFontTexUvWhitePixel(), x, y, dx, dy, len, wid, col); return; }
    dl->PushTexture(pic); FxGlowStreak(dl, x, y, dx, dy, len, wid, col); dl->PopTexture();
}
static inline void Rgb(ImU32 c, float o[3]) { o[0] = (float)((c >> IM_COL32_R_SHIFT) & 0xFF); o[1] = (float)((c >> IM_COL32_G_SHIFT) & 0xFF); o[2] = (float)((c >> IM_COL32_B_SHIFT) & 0xFF); }
// A line of light, soft to both sides.
void GlowLine(ImDrawList* dl, const ImVec2* p, int n, float hw, ImU32 col, float al) {
    float w[64], a[64], c[3];
    if (n < 2) return;
    n = std::min(n, 64); Rgb(col, c);
    for (int i = 0; i < n; ++i) { w[i] = hw; a[i] = al; }
    Band(dl, p, w, a, n, c);
}
// Light standing on a card's border: `in` and `out` = how far it reaches each way.
void GlowRim(ImDrawList* dl, const ImVec2 q[4], float in, float out, ImU32 col, float al) {
    const float r[8] = { -in, -in * 0.45f, 0.0f, out * 0.12f, out * 0.28f, out * 0.50f, out * 0.75f, out }, a[8] = { 0.0f, 0.42f * al, al, 0.66f * al, 0.36f * al, 0.15f * al, 0.035f * al, 0.0f };
    Skirt(dl, q, 6, r, a, 8, col | IM_COL32_A_MASK, OneAll);
}
// The mark on a monster under attack: four corners of light, each fading along its arms.
void Reticle(ImDrawList* dl, const ImVec2 q[4], float al) {
    if (al < 0.004f) return;
    static const float hot[3] = { 255.0f, 206.0f, 190.0f }, red[3] = { 232.0f, 34.0f, 52.0f };
    const float w = std::fabs(q[1].x - q[0].x);
    zonefx::Additive(dl, true);
    GlowRim(dl, q, w * 0.010f, w * 0.055f, IM_COL32(196, 22, 40, 255), 0.30f * al);
    for (int k = 0; k < 4; ++k)
        for (int s = 0; s < 2; ++s) {
            const ImVec2 &c = q[k], &n = q[(k + (s ? 3 : 1)) & 3];
            const float dx = n.x - c.x, dy = n.y - c.y;
            for (int pass = 0; pass < 2; ++pass) {
                ImVec2 p[8]; float hw[8], a[8];
                for (int i = 0; i < 8; ++i) {
                    const float f = (float)i / 7.0f, g = 1.0f - f;
                    p[i] = ImVec2(c.x + dx * 0.32f * f, c.y + dy * 0.32f * f); hw[i] = w * (pass ? 0.011f : 0.040f) * (0.45f + 0.55f * g); a[i] = al * (pass ? 0.95f : 0.62f) * std::pow(g, 0.7f);
                }
                Band(dl, p, hw, a, 8, pass ? hot : red);
            }
        }
    zonefx::Additive(dl, false);
}
// The card held up when an effect is activated: what stands behind it, and what lies over it.
// One look for all of them, gold for a monster, in its own colour for a Spell or a Trap.
static ImU32 PopFlash(Moment kind, float p) {
    if (kind == Moment::CastMonster) return SummonFlashColor(p, 255);
    const CastTone& k = ToneOf(kind);
    const float f = XSmooth(0.0f, 0.85f, p);
    return XCol(255.0f + (k.mid[0] - 255.0f) * f, 255.0f + (k.mid[1] - 255.0f) * f, 255.0f + (k.mid[2] - 255.0f) * f, 1.0f);
}
ImU32 PopRim(Moment kind) {
    if (kind == Moment::CastMonster) return IM_COL32(216, 184, 92, 255);
    const CastTone& k = ToneOf(kind);
    return XCol(k.mid[0] + 0.25f * (k.pale[0] - k.mid[0]), k.mid[1] + 0.25f * (k.pale[1] - k.mid[1]), k.mid[2] + 0.25f * (k.pale[2] - k.mid[2]), 1.0f);
}
void PopUnder(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t, float a, Moment kind) {
    const ImVec2 q[4] = { mn, ImVec2(mx.x, mn.y), mx, ImVec2(mn.x, mx.y) };
    const float w = mx.x - mn.x, h = mx.y - mn.y, cx = (mn.x + mx.x) * 0.5f;
    LiftShadow(dl, q, w * 0.05f * a);
    zonefx::Additive(dl, true);
    GlowRim(dl, q, 0.0f, w * 0.17f, kind == Moment::CastMonster ? IM_COL32(216, 160, 74, 255) : PopFlash(kind, 1.0f), 0.42f * a);
    const float p = t / 0.30f;
    if (p < 1.0f) {
        // Rays off its top and shoulders, up and outward, thinning to nothing.
        const float bi = (1.0f - p) * (1.0f - p), grow = 0.42f + 0.58f * (1.0f - bi);
        for (int i = 0; i < 17; ++i) {
            const bool top = i < 11;
            const float f = top ? (float)i / 10.0f : 0.10f + 0.13f * (float)((i - 11) / 2), sd = (i & 1) ? 1.0f : -1.0f;
            const float x = top ? mn.x + w * f : (sd < 0.0f ? mn.x : mx.x), y = top ? mn.y + h * 0.012f : mn.y + h * f;
            float dx = top ? (x - cx) * 0.62f : sd * w * 0.30f, dy = -h * (top ? 0.52f + 0.22f * XHash(i, 3, 5u) : 0.34f);
            const float l = std::sqrt(dx * dx + dy * dy); dx /= l; dy /= l;
            const float len = l * grow * (0.62f + 0.55f * XHash(i, 7, 11u));
            GlowStreak(dl, x, y, -dx, -dy, len, w * 0.0085f, FxAlpha(PopFlash(kind, p), 0.62f * bi));
            GlowStreak(dl, x, y, -dx, -dy, len * 0.55f, w * 0.0040f, FxAlpha(PopFlash(kind, p * 0.5f), 0.75f * bi));
        }
    }
    zonefx::Additive(dl, false);
}
void PopOver(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t, float a, Moment kind) {
    const ImVec2 q[4] = { mn, ImVec2(mx.x, mn.y), mx, ImVec2(mn.x, mx.y) };
    const float w = mx.x - mn.x, h = mx.y - mn.y, cx = (mn.x + mx.x) * 0.5f, cy = (mn.y + mx.y) * 0.5f, p = t / 0.30f;
    zonefx::Additive(dl, true);
    if (p < 1.0f) {
        const float bi = (1.0f - p) * (1.0f - p);
        float c[3]; Rgb(PopFlash(kind, p), c);
        GlowRim(dl, q, w * 0.030f, w * 0.11f, PopFlash(kind, p), 0.85f * bi * a);
        ImVec2 e[12]; float hw[12], al[12];                   // brightest along the top, where the rays leave it
        for (int i = 0; i < 12; ++i) { const float f = (float)i / 11.0f; e[i] = ImVec2(mn.x - w * 0.05f + w * 1.10f * f, mn.y); hw[i] = w * 0.075f; al[i] = 0.62f * bi * a * std::sin(f * 3.14159265f); }
        Band(dl, e, hw, al, 12, c);
    }
    // It peaks in a soft white bloom as the card settles.
    float env = t < 0.13f ? t / 0.13f : t < 0.42f ? 1.0f - (t - 0.13f) / 0.29f : 0.0f;
    env *= env;
    if (env > 0.004f) { const float* g = ToneOf(kind).pale; Bloom(dl, cx, cy, h * 0.80f, g[0], g[1], g[2], 0.34f * env * a); Bloom(dl, cx, cy, h * 0.44f, 255.0f, 250.0f, 240.0f, 0.46f * env * a); }
    zonefx::Additive(dl, false);
}

// ── The Field Spell's art on the mat ─────────────────────────────────────────
void DrawSheets(ImDrawList* dl, const Sheet* s, int n, const ImVec2* at, const float* edge, float strength) {
    static constexpr int NU = kSheetU, NV = kSheetV, W = NU + 1, MAX = 4;
    static float grain[kSheetN], torn[kSheetN], cover[MAX][kSheetN], front[MAX][kSheetN];
    static bool made = false;
    if (!made) {
        made = true;
        for (int j = 0; j <= NV; ++j)
            for (int i = 0; i <= NU; ++i) {
                const float u = (float)i / NU * 1.235f, v = (float)j / NV;
                grain[j * W + i] = 0.56f * XNoise(u * 3.1f, v * 3.1f, 401u) + 0.29f * XNoise(u * 7.3f, v * 7.3f, 402u) + 0.15f * XNoise(u * 15.0f, v * 15.0f, 403u);
                torn[j * W + i]  = 0.44f * XNoise(u * 3.6f, v * 3.6f, 404u) + 0.29f * XNoise(u * 8.5f, v * 8.5f, 405u) + 0.18f * XNoise(u * 17.0f, v * 17.0f, 406u) + 0.09f * XNoise(u * 27.0f, v * 27.0f, 407u);      // what the fire eats along
            }
    }
    if (n > MAX) { s += n - MAX; n = MAX; }
    bool moving = false;
    for (int l = 0; l < n; ++l) moving |= s[l].in < 1.0f || s[l].out > 0.0f;
    // How far each has come over each point, or how much of it the fire has left. front: how near the edge of that is.
    static constexpr float kSoft = 0.24f;
    if (moving) for (int l = 0; l < n; ++l) {
        const bool in = s[l].in < 1.0f, out = s[l].out > 0.0f;
        if (!in && !out) continue;
        const float fx = std::max(s[l].from.x, 1.0f - s[l].from.x) * 1.235f, fy = std::max(s[l].from.y, 1.0f - s[l].from.y), far_ = 1.0f / std::sqrt(fx * fx + fy * fy);
        const float share = out ? 0.40f : 0.26f, u = out ? s[l].out : s[l].in;
        const float go = out ? 0.02f + 1.08f * (0.80f * u + 0.20f * u * u) : (1.0f + kSoft) * (1.0f - std::pow(1.0f - u, 1.7f));
        for (int j = 0; j <= NV; ++j) {
            const float dy = (float)j / NV - s[l].from.y;
            for (int i = 0; i <= NU; ++i) {
                const float dx = ((float)i / NU - s[l].from.x) * 1.235f;
                front[l][j * W + i] = go - ((1.0f - share) * std::sqrt(dx * dx + dy * dy) * far_ + share * (out ? torn : grain)[j * W + i]);
            }
        }
        for (int k = 0; k < kSheetN; ++k) cover[l][k] = out ? 1.0f - XSmooth(-0.024f, 0.012f, front[l][k]) : XSmooth(0.0f, kSoft, front[l][k]);
    }
    const int step = moving ? 1 : 5, nu = NU / step, nv = NV / step;
    static float lit[kSheetN];                                 // of the light along an edge: only where there is any is it drawn
    auto grid = [&](auto vtx, bool sparse, const float* along) {        // along: each square is cut the way the edge in it runs, or it shows as teeth
        dl->PrimReserve(nu * nv * 6, (nu + 1) * (nv + 1));
        int unused = 0;
        const unsigned int b = dl->_VtxCurrentIdx;
        for (int j = 0; j <= NV; j += step)
            for (int i = 0; i <= NU; i += step) vtx(j * W + i, (float)i / NU, (float)j / NV);
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                if (sparse) { const float* e = lit + (j * W + i) * step; if (std::max(std::max(e[0], e[1]), std::max(e[W], e[W + 1])) < 0.004f) { unused += 6; continue; } }
                const unsigned int k = b + (unsigned)(j * (nu + 1) + i), m = k + (unsigned)nu + 1;
                const float* f = along ? along + j * W + i : nullptr;
                if (f && std::fabs(f[1] - f[W]) < std::fabs(f[0] - f[W + 1])) {
                    dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
                    dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
                    continue;
                }
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(m + 1));
                dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(m + 1)); dl->PrimWriteIdx((ImDrawIdx)m);
            }
        if (unused) dl->PrimUnreserve(unused, 0);
    };
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    zonefx::Additive(dl, true);
    for (int l = 0; l < n; ++l) {
        if (!s[l].art && !s[l].scene) continue;
        const bool in = s[l].in < 1.0f, out = s[l].out > 0.0f;
        // Light adds up, so each gives way by as much as those over it have come over it.
        auto left = [&](int k) { float a = 1.0f; for (int o = l + 1; o < n; ++o) if (s[o].art || s[o].scene) a *= 1.0f - (s[o].in < 1.0f || s[o].out > 0.0f ? cover[o][k] : 1.0f); return a; };
        const float wane = in ? 1.0f - s[l].in * s[l].in * s[l].in : 0.0f;
        if (s[l].scene) {
            static float there[kSheetN];
            for (int k = 0; k < kSheetN; ++k) there[k] = edge[k] * left(k) * (in || out ? cover[l][k] : 1.0f);
            zonefx::Additive(dl, false);
            s[l].scene(dl, [](float u, float v) {
                if (u <= 0.0f || v <= 0.0f || u >= 1.0f || v >= 1.0f) return 0.0f;
                const float x = u * NU, y = v * NV;
                const int i = std::min((int)x, NU - 1), j = std::min((int)y, NV - 1);
                const float fx = x - i, fy = y - j, *a = there + j * W + i;
                return (a[0] * (1.0f - fx) + a[1] * fx) * (1.0f - fy) + (a[W] * (1.0f - fx) + a[W + 1] * fx) * fy;
            });
            zonefx::Additive(dl, true);
        } else {
        dl->PushTexture(s[l].art);
        grid([&](int k, float u, float v) {
            float a = strength * left(k) * (in || out ? cover[l][k] : 1.0f);
            if (in) { const float e = (front[l][k] - 0.55f * kSoft) / (0.50f * kSoft); if (e * e < 6.0f) a *= 1.0f + 0.75f * wane * std::exp(-e * e); }        // brightest where it is arriving
            if (out) a *= 1.0f - 0.62f * XSmooth(-0.085f, -0.012f, front[l][k]);        // scorched just before it goes
            dl->PrimWriteVtx(at[k], ImVec2(s[l].uv0.x + (s[l].uv1.x - s[l].uv0.x) * u, s[l].uv0.y + (s[l].uv1.y - s[l].uv0.y) * v), IM_COL32(255, 255, 255, (int)(255.0f * std::min(1.0f, a * edge[k]))));
        }, false, in || out ? front[l] : nullptr);
        dl->PopTexture();
        }
        if (!in && !out) continue;
        const float k0 = std::min(1.0f, strength / 0.70f);
        grid([&](int k, float, float) {
            const float x = front[l][k];
            float a = 0.0f, r = 255.0f, g = 214.0f, b = 158.0f;
            if (in) { const float e = (x - 0.32f * kSoft) / (0.36f * kSoft); if (e * e < 6.0f) a = 0.13f * wane * std::exp(-e * e); }
            else if (x > -0.10f && x < 0.19f) {                                             // the fire along its edge: embers behind, a hot lip, a dull glow ahead
                const float hot = std::exp(-x * x / (0.0165f * 0.0165f)), e = x / (x < 0.0f ? 0.040f : 0.075f), glow = std::exp(-e * e);
                a = (0.27f * glow + 0.52f * hot) * left(k) * (1.0f - XSmooth(0.86f, 1.0f, s[l].out)) * XSmooth(0.0f, 0.06f, s[l].out);
                g = 54.0f + 112.0f * hot; b = 16.0f + 62.0f * hot; r = 206.0f + 49.0f * hot;
            }
            lit[k] = std::min(1.0f, a * k0 * edge[k]);
            dl->PrimWriteVtx(at[k], white, XCol(r, g, b, lit[k]));
        }, true, front[l]);
    }
    zonefx::Additive(dl, false);
}

// A card touching down: the light that jumps off its border and runs out over the table,
// and the flash across its face. u = 0..1 of its life; kind 2 = a monster.
void LandLight(ImDrawList* dl, const ImVec2 q[4], float u, int kind) {
    if (u < 0.0f || u >= 1.0f) return;
    static const float gold[3] = { 255.0f, 206.0f, 136.0f };
    const float w = QuadShort(q), fd = (1.0f - u) * (1.0f - u), eo = 1.0f - fd, k = kind == 2 ? 1.0f : kind == 1 ? 0.66f : 0.50f;
    const float flash = kind == 2 ? fd * fd : 0.0f, face = 0.10f * k * fd + 0.24f * flash;
    const float o = w * (kind == 2 ? 0.060f : 0.035f) * eo;            // it lifts off the border as it goes
    const float r[9] = { w * -0.030f, o * 0.3f, o + w * 0.014f, o + w * 0.034f, o + w * 0.062f, o + w * 0.10f, o + w * 0.15f, o + w * 0.21f, o + w * 0.30f };
    const float a[9] = { 0.0f, 0.72f * k * fd, 0.62f * k * fd, 0.42f * k * fd, 0.25f * k * fd, 0.13f * k * fd, 0.055f * k * fd, 0.016f * k * fd, 0.0f };
    zonefx::Additive(dl, true);
    if (face > 0.004f)
        FaceWash(dl, q, 16, 22, [&](float s, float t) { const float e = std::min(1.0f, XEdge(s, t)); return XCol(255.0f, 226.0f, 178.0f, face * (1.0f - 0.55f * e * (1.0f - flash))); });
    Skirt(dl, q, 6, r, a, 9, IM_COL32(255, 216, 152, 255), [](int, int) { return 1.0f; });
    if (kind >= 1) Swell(dl, q, u, w * (kind == 2 ? 0.30f : 0.20f), w * (kind == 2 ? 0.050f : 0.032f), gold, kind == 2 ? 0.44f : 0.34f, (uint32_t)(q[0].x * 3.0f));
    zonefx::Additive(dl, false);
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
        // The dark it leaves, with no edge to it; and the last of its warmth, drawn in from the border and out.
        const float dark = 0.50f * (1.0f - XSmooth(0.30f, 1.0f, u)), in = -0.05f + 0.62f * XSmooth(0.0f, 0.95f, u), lit = XSmooth(0.0f, 0.10f, u) * (1.0f - XSmooth(0.14f, 0.86f, u));
        FaceWash(dl, s.q, 16, 22, [&](float a, float b) { return XCol(6.0f, 3.0f, 6.0f, dark * XSmooth(0.0f, 0.34f, XEdge(a, b))); });
        if (lit <= 0.01f) continue;
        const float w = QuadShort(s.q), r[9] = { -w * 0.20f, -w * 0.12f, -w * 0.05f, 0.0f, w * 0.04f, w * 0.09f, w * 0.15f, w * 0.21f, w * 0.28f };
        // As bright just inside the border as just outside it, or the border would show as a line.
        const float f = lit * (1.0f - XSmooth(0.0f, 0.55f, u)), al[9] = { 0.0f, 0.07f * f, 0.21f * f, 0.27f * f, 0.21f * f, 0.11f * f, 0.045f * f, 0.012f * f, 0.0f };
        const uint32_t seed = (uint32_t)(s.q[0].x * 7.0f);
        zonefx::Additive(dl, true);
        Skirt(dl, s.q, 6, r, al, 9, IM_COL32(196, 92, 58, 255), [](int, int) { return 1.0f; });
        FaceWash(dl, s.q, 26, 36, [&](float a, float b) {
            const float e = XEdge(a, b), d = (e - in) / (0.26f + 0.34f * u), g = std::exp(-d * d) * lit * (1.0f - XSmooth(0.0f, 0.16f, u) * (1.0f - XSmooth(0.0f, 0.30f, e))) * (0.10f + 1.25f * XNoise(a * 3.4f, b * 4.6f + u * 1.6f, seed) * XNoise(a * 7.0f, b * 9.5f, seed + 3u) * 1.6f);
            return g < 0.004f ? 0 : XCol(170.0f + 70.0f * g, 58.0f + 92.0f * g, 44.0f + 36.0f * g, 0.42f * std::min(1.0f, g)); });
        zonefx::Additive(dl, false);
    }
}

void ShardsTo(const ImVec2 q[4], float tx, float ty) {
    for (int i = 0; i < 34; ++i) {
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
        const bool red = SummonRand01() < 0.18f;
        p->c0 = red ? IM_COL32(176, 62, 54, 255) : IM_COL32(214, 206, 198, 255);
        p->c1 = red ? IM_COL32(112, 34, 36, 255) : IM_COL32(150, 142, 142, 255);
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
            const float a = std::pow(std::sin(k * 3.14159265f), 0.8f) * (0.33f + 0.15f * h2);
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

// And back into smoke when it leaves: it comes apart from its border in, and what it was
// made of lifts off and drifts away.
struct XSmoke { uint32_t code, seed; ImVec2 q[4]; bool flip; float t; };
static std::vector<XSmoke> g_smokes;
void SmokeGo(uint32_t code, const ImVec2 q[4], bool flip180) {
    if (g_smokes.size() >= 10) g_smokes.erase(g_smokes.begin());
    XSmoke s{ code, code * 31u + (uint32_t)(SummonRand01() * 1.0e6f), {}, flip180, 0.0f };
    for (int i = 0; i < 4; ++i) s.q[i] = q[i];
    g_smokes.push_back(s);
}
static void DrawSmokes(ImDrawList* dl, float dt) {
    static float f[kXN]; static bool made = false;
    if (!made) { made = true; XFieldGrid(XMode::Form, 78u, 0.0f, 1.0f, f); }
    for (size_t n = 0; n < g_smokes.size(); ) {
        XSmoke& s = g_smokes[n];
        s.t += dt * settings::CardSpeedScale();
        const float t = s.t / 1.05f;
        if (t >= 1.0f) { g_smokes.erase(g_smokes.begin() + (long)n); continue; }
        ++n;
        const ImVec2* q = s.q;
        const float side = std::min(std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y)), std::sqrt((q[3].x - q[0].x) * (q[3].x - q[0].x) + (q[3].y - q[0].y) * (q[3].y - q[0].y)));
        const float wind = (s.seed & 1u) ? 1.0f : -1.0f;
        auto smoke = [&](int half) {
            for (int i = half; i < 46; i += 2) {
                const float h1 = XHash(i, 1, s.seed), h2 = XHash(i, 2, s.seed), h3 = XHash(i, 3, s.seed), h4 = XHash(i, 4, s.seed);
                // Those at the border leave first, as the card does.
                const float mid = std::min(std::min(h1, 1.0f - h1), std::min(h2, 1.0f - h2)) * 2.0f, k = (t - 0.34f * mid - 0.06f * h3) / 0.56f;
                if (k <= 0.0f || k >= 1.0f) continue;
                const float eo = 1.0f - (1.0f - k) * (1.0f - k);
                const ImVec2 at = FxQuadUV(q, 0.04f + 0.92f * h1, 0.04f + 0.92f * h2);
                const float x = at.x + side * ((h1 - 0.5f) * 0.50f * eo + wind * 0.26f * k * k + 0.07f * std::sin(k * 5.0f + h4 * 6.3f)), y = at.y - side * (0.52f + 0.50f * h3) * eo * (0.55f + 0.45f * k);
                FxSoft(dl, x, y, side * (0.13f + 0.09f * h4) * (0.75f + 1.15f * eo), FxAlpha(h1 < 0.5f ? IM_COL32(156, 148, 180, 255) : IM_COL32(92, 82, 116, 255), std::pow(std::sin(std::sqrt(k) * 3.14159265f), 1.2f) * (0.38f + 0.16f * h2)));
            }
        };
        smoke(0);
        static ImVec2 P[kXN];
        const float e = XSmooth(0.0f, 0.74f, t);
        for (int j = 0; j <= kXV; ++j)
            for (int i = 0; i <= kXU; ++i) {
                ImVec2 p = FxQuadUV(q, (float)i / kXU, (float)j / kXV);
                p.y -= side * 0.10f * t * t;
                P[j * (kXU + 1) + i] = p;
            }
        int tw = 0, th = 0;
        const ImTextureID tex = textures::GetScaled(s.code, (int)(side * 1.457f), &tw, &th);
        if (e < 1.0f) XMesh(dl, tex, P, s.flip, XMode::Form, -0.16f + 1.16f * e, f, 78u, 0.0f, 1.0f);
        smoke(1);
    }
}

void ReturnTrail(ImDrawList* dl, uint32_t key, float cx, float cy, float w, float dt, int look) {
    const int now = ImGui::GetFrameCount();
    XTrail* t = nullptr;
    for (XTrail& e : g_trails) if (e.key == key && now - e.stamp < 3) t = &e;
    if (!t) {
        if (g_trails.size() >= 16) g_trails.erase(g_trails.begin());
        g_trails.push_back(XTrail{});
        t = &g_trails.back(); t->key = key; t->n = 0;
    }
    t->w = w; t->stamp = now; t->look = look;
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

void PoolGlow(ImDrawList* dl, const ImVec2 q[4], uint32_t attr, float seed, float k) {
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
    const float breath = k * (0.88f + 0.12f * std::sin((float)ImGui::GetTime() * 1.3f + seed));
    const float hx = (std::fabs(q[1].x - q[0].x) + std::fabs(q[2].x - q[3].x)) * 0.25f, reach = hx * 0.36f;
    const float r[4] = { 0.0f, reach * 0.34f, reach * 0.66f, reach };
    const float a[4] = { 0.55f * breath, 0.162f * breath, 0.041f * breath, 0.0f };
    zonefx::Additive(dl, true);
    Skirt(dl, q, 0, r, a, 4, c, [](int, int) { return 1.0f; });
    zonefx::Additive(dl, false);
}

static const float kJoltDur = 0.34f;
static bool g_jolt_once = false;
void Jolt(float amp, float dx, float dy, bool once) {
    const float l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.001f || amp <= 0.0f) return;
    if (g_jolt_t >= 0.0f && g_jolt_amp * (1.0f - g_jolt_t / kJoltDur) > amp) return;
    g_jolt_t = 0.0f; g_jolt_amp = amp; g_jolt_dx = dx / l; g_jolt_dy = dy / l; g_jolt_once = once;
}
ImVec2 JoltOffset(float dt) {
    if (g_jolt_t < 0.0f) return ImVec2(0, 0);
    const float u = g_jolt_t / kJoltDur;
    g_jolt_t += dt;
    if (u >= 1.0f) { g_jolt_t = -1.0f; return ImVec2(0, 0); }
    // One knock and its rebounds, with a little sideways in it.
    const float env = (1.0f - u) * (1.0f - u);
    if (g_jolt_once) return ImVec2(g_jolt_dx * g_jolt_amp * env * (1.0f - u), g_jolt_dy * g_jolt_amp * env * (1.0f - u));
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
static const BreakCut& BreakCutFor(uint32_t seed, const BreakHow& how = {}) {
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
    const ImVec2 c(how.u >= 0.0f ? how.u : 0.40f + 0.20f * rnd(900), (how.v >= 0.0f ? how.v : 0.36f + 0.18f * rnd(901)) * A);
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
               float crack, float part, uint32_t seed, const BreakHow& how) {
    const BreakCut& k = BreakCutFor(seed, how);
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
        const float far_ = how.push * side * fly * (0.35f + 0.95f * r1 + 0.45f * near_);       // driven back by what it broke on
        const ImVec2 off((g.x - cs.x) * push + side * 0.12f * (r3 - 0.5f) * fly + how.ux * far_,
                         (g.y - cs.y) * push - side * (0.08f + 0.18f * r3) * fly + side * (0.42f + 0.60f * r2) * part * part + how.uy * far_);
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
        dl->PrimWriteVtx(cs, white, XCol(12.0f + 26.0f * heat, 5.0f + 4.0f * heat, 8.0f + 3.0f * heat, 0.97f * d));
        for (int e = 0; e < 4; ++e) {
            const ImVec2 w = place(q[e]);
            dl->PrimWriteVtx(ImVec2(w.x + (cs.x - w.x) * 0.015f, w.y + (cs.y - w.y) * 0.015f), white,
                             XCol(9.0f + 8.0f * heat, 4.0f, 7.0f, 0.97f * d));
        }
        for (int e = 0; e < 4; ++e) {
            dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + e)); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + (e + 1) % 4));
        }
        if (heat > 0.01f) {
            zonefx::Additive(dl, true);
            Bloom(dl, cs.x, cs.y, side * 0.62f, 150.0f, 34.0f, 18.0f, 0.56f * heat * d);
            Bloom(dl, cs.x, cs.y, side * 0.27f, 232.0f, 112.0f, 52.0f, 0.46f * heat * d);
            zonefx::Additive(dl, false);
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
void BreakChips(const ImVec2 q[4], float c0, float c1, uint32_t seed, const BreakHow& how) {
    const float side = std::sqrt((q[1].x - q[0].x) * (q[1].x - q[0].x) + (q[1].y - q[0].y) * (q[1].y - q[0].y));
    for (int j = 0; j < 3; ++j) {
        const float at = kBreakAt[j] + 0.03f;
        if (c0 >= at || c1 < at) continue;
        const BreakCut& k = BreakCutFor(seed, how);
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

// The original centre-screen pop-up burst: the activation card's rect, warm gold or in tint.
void ScreenDuel::SpawnSummonBurst(ImU32 tint) {
    float chh = mat_h_ * 0.46f, cwid = chh * (560.0f / 816.0f);
    float cx = mat_x_ + mat_w_ * 0.5f, cy = mat_y_ + mat_h_ * 0.42f;
    g_fx_burst_ring = false;
    if (tint) SpawnSummonBurstAt(cx, cy, cwid, chh, (float)(tint & 255u), (float)((tint >> 8) & 255u), (float)((tint >> 16) & 255u), false);
    else      SpawnSummonBurstAt(cx, cy, cwid, chh, 255.0f, 205.0f, 80.0f, true);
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
    g_moments.clear();
    g_walls.clear();
    g_equips_fx.clear();
    g_wards.clear();
    g_stands.clear();
    g_presses.clear();
    g_clashes.clear();
    g_knocks.clear();
    g_spends.clear();
    g_wells.clear(); g_slams.clear(); g_pulses.clear(); g_smokes.clear(); g_push = 0.0f;
    g_life.clear();
    g_bosses.clear();
    g_tethers.clear();
    g_links.clear(); g_marks.clear(); g_co.clear();
    g_blows.clear();
    g_rolls.clear();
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
