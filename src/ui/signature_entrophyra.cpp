// ui/signature_entrophyra.cpp: Novalxon Matron Entrophyra. Three pairs of cold eyes open far off in the night, three blue
// lights begin to swing. Her sceptre sweeps past before us, and she stands there, the wolf at her feet, the claw at her side.
// Starlight runs into the lights; then the dark sun behind her lights up at its rim, and a silent wave of light goes out.
// It all dims, the wolf's eyes last.
#include "signature_entrophyra.hpp"
#include "signature_pen.hpp"
#include <algorithm>

namespace kaidan::signature_fx::entrophyra {
namespace {
using namespace pen;
#include "entrophyra_parts.inc"

constexpr float kNear = 0.92f;                         // she is close
constexpr float kStrike = 1.78f;                       // the dark sun lights up
constexpr float kLeave = 2.84f;                        // the dark takes her
constexpr float kMid = 660.0f;
constexpr V2 kFoot{ 660, 1500 }, kHip{ 800, 725 }, kWrist{ 450, 610 }, kSun{ 657, 440 };
constexpr V2 kOrb[] = { { 945, 1049 }, { 1075, 1007 }, { 1044, 1091 } }, kWolfEye[] = { { 609, 1204 }, { 456, 1253 }, { 795, 1276 } }, kEye[] = { { 621, 416 }, { 684, 405 } };
constexpr Tint kWhite{ 1, 1, 1 }, kPale{ 0.90f, 0.90f, 1.0f }, kIce{ 0.52f, 0.78f, 1.0f }, kBlue{ 0.16f, 0.42f, 1.0f }, kViolet{ 0.56f, 0.40f, 0.92f }, kDusk{ 0.22f, 0.15f, 0.44f }, kNight{ 0.07f, 0.07f, 0.20f }, kVoid{ 0.010f, 0.008f, 0.024f };

// Wide light that is gone before it reaches the sides of the screen.
void Air(const Pen& p, int id, V2 o, float rx, float ry, Tint c, float alpha, float turn = 0.0f, float flip = 1.0f) {
    const float *m = kPart[id], w = ImGui::GetIO().DisplaySize.x, ca = std::cos(turn), sa = std::sin(turn);
    p.part(id, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
        const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * flip, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
        v = { o.x + (x * ca - y * sa) * rx, o.y + (x * sa + y * ca) * ry };
        const float at = p.at(v).x;
        a = sm(0.0f, 0.16f * w, at) * sm(w, 0.84f * w, at);
    });
}
// Mist: wide soft banks that drift sideways, swell, thin out and are followed by others. `push` throws them aside.
void Haze(const Pen& p, int seed, int count, float t, float x0, float x1, float y0, float y1, float wide, float tall, float life, Tint a, Tint b, float alpha, float push = 0.0f, bool head = false) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.2f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 29 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), way = i & 1 ? 1.0f : -1.0f, w = wide * (0.75f + 0.5f * k) * (0.85f + 0.35f * f), h = tall * (0.75f + 0.5f * g) * (0.80f + 0.45f * f);
        V2 o{ mix(x0, x1, (i + rnd(seed + 3, n)) / count) + way * 260.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 110.0f * f };
        o.x += push * (o.x < kMid ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
}

// A point on the smooth line through n points, k from 0 to 1.
V2 Along(const V2* c, int n, float k) {
    const float at = cl(k) * (n - 1);
    const int i = std::min((int)at, n - 2);
    const float f = at - i;
    const V2 a = c[std::max(i - 1, 0)], b = c[i], d = c[i + 1], e = c[std::min(i + 2, n - 1)];
    const auto one = [f](float a, float b, float c, float d) { return 0.5f * (2 * b + (c - a) * f + (2 * a - 5 * b + 4 * c - d) * f * f + (3 * b - a - 3 * c + d) * f * f * f); };
    return { one(a.x, b.x, d.x, e.x), one(a.y, b.y, d.y, e.y) };
}
// A strip of the picture laid along the n points of `v`. tint(k, width, strength) gives how it looks there.
template <class F>
void Strip(const Pen& p, int id, const V2* v, int n, float alpha, F&& tint, bool fade = true) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    const float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
    p.dl->PrimReserve((n - 1) * 6, n * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i + 1 < n; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i < n; ++i) {
        const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, n - 1)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / (n - 1);
        float w = 1.0f, e = 1.0f;
        const Tint c = tint(k, w, e);
        const ImU32 col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * e * (fade ? p.inside(v[i], true) : 1.0f)));
        const float u = (s[0] + 0.5f + (s[2] - 1.0f) * k) / kAtlasW;
        w *= 0.5f;
        p.dl->PrimWriteVtx(p.at({ v[i].x + dy / d * w, v[i].y - dx / d * w }), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at({ v[i].x - dy / d * w, v[i].y + dx / d * w }), { u, v1 }, col);
    }
}
// A piece whose numbers are measured from its own middle or root: set down at `o`, turned, `size` times as large.
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }


} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.84f, 1.0f, out)), black = sm(0.0f, 0.50f, out), live = 1.0f - black;
    const float fly = sm(0.34f, kNear, t), draw = sm(1.02f, 1.62f, t) * (1.0f - sm(-0.10f, 0.05f, hit));
    const float sun = sm(-0.14f, 0.10f, hit) * (1.0f - sm(0.02f, 0.58f, out)), flash = hit < -0.08f ? 0.0f : sm(-0.08f, 0.0f, hit) * std::exp(-after * 4.2f);
    const float wind = sm(-0.06f, 0.12f, hit) * (0.30f + 0.70f * std::exp(-after * 1.6f)), rise = sm(-0.10f, 0.26f, hit), pulse = 0.92f + 0.08f * std::sin(t * 7.0f);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.17f * std::pow(0.645f / 0.17f, fly) + 0.025f * draw - 0.045f * rise + 0.010f * after;
    p.midx = kMid; p.midy = mix(1010.0f, 846.0f, fly) - 26.0f * draw;
    p.ox = bx; p.oy = ds.y * mix(0.52f, 0.505f, fly);
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    Pen w = p; w.size = 0.60f; w.midx = kMid; w.midy = 846; w.ox = bx; w.oy = ds.y * 0.5f;                              // the night stands still
    const float ground = w.below(), top = w.above(), left = kMid - bx / (w.size * w.u), right = kMid + (ds.x - bx) / (w.size * w.u);

    // ---- how everything moves. Head, arms and body are one solid piece; hair, cape and chain follow it.
    const float lean = deg(-1.6f) * (1.0f - fly) + deg(1.1f) * draw - deg(1.5f) * rise + deg(0.45f) * std::sin(t * 1.5f), lift = 6.0f * std::sin(t * 1.7f) + 12.0f * draw - 20.0f * rise;
    const auto Her = [&](V2 v) {
        const float hem = sm(1000.0f, 1450.0f, v.y) * sm(110.0f, 330.0f, std::fabs(v.x - 660.0f)), side = v.x < 660.0f ? -1.0f : 1.0f;
        v.x += hem * (side * 44.0f * wind + 11.0f * std::sin(t * 2.4f + v.y * 0.006f + side));
        v = Turn(v, kFoot, lean);
        return V2{ v.x, v.y + lift };
    };
    const auto Hair = [&](V2 v, float side) {
        const float k = sm(520.0f, 1260.0f, v.y);
        v.x += k * (side * (78.0f * wind - 26.0f * draw) + 20.0f * std::sin(t * 2.5f - v.y * 0.006f + side) + 7.0f * std::sin(t * 4.7f - v.y * 0.013f));
        v.y -= k * (54.0f * wind) * (0.5f + 0.5f * std::sin(v.x * 0.010f + 1.0f));
        return Her(v);
    };
    const float grip = deg(4.5f) * draw + deg(-7.0f) * rise + deg(1.2f) * std::sin(t * 2.1f);
    const auto Claw = [&](V2 v) {
        v = Turn(v, kWrist, -grip);
        return Her({ v.x - 26.0f * rise + 10.0f * draw, v.y - 16.0f * rise + 7.0f * std::sin(t * 2.1f + 1.0f) });
    };
    const float swing = deg(7.0f) * std::sin(t * 2.3f + 0.6f) * (1.0f - 0.8f * std::max(draw, rise)) + deg(9.0f) * draw - deg(13.0f) * rise + deg(1.4f) * std::sin(t * 2.0f) * rise;
    const auto Mace = [&](V2 v) { return Her(Turn(v, kHip, swing)); };
    const auto Wolf = [&](V2 v) {
        const float up = sm(1640.0f, 1330.0f, v.y), tail = sm(935.0f, 1080.0f, v.x), s = 1.0f + 0.020f * draw + 0.045f * rise + 0.006f * std::sin(t * 3.1f);
        v.x += up * (5.0f * std::sin(t * 1.9f) - 12.0f * rise) + tail * 14.0f * std::sin(t * 3.4f);
        v.y += tail * (12.0f * std::sin(t * 2.7f + 1.0f) - 26.0f * rise);
        return V2{ 660.0f + (v.x - 660.0f) * s, 1680.0f + (v.y - 1680.0f) * s + 10.0f * draw };
    };

    // ---- the night, and the dark sun behind her
    Air(w, pRound, { kMid, 760 }, 1750, 1150, mix(kNight, { 0.17f, 0.12f, 0.36f }, std::max(0.5f * fly, sun)), 0.95f * cl(0.4f * sm(0.02f, 0.4f, t) + 0.5f * fly) * live);
    Haze(w, 5, 8, t * 0.7f, left + 200, right - 200, 1250, top + 200, 720, 230, 3.2f, kDusk, mix(kNight, kDusk, 0.5f + 0.5f * sun), (0.30f + 0.16f * fly + 0.14f * sun) * live, 300.0f * flash, true);
    const V2 o0 = Her(kSun);
    {
        const float a = (0.16f * fly + 0.10f * draw + 0.50f * sun + 0.30f * flash) * live, r = 1.0f + 0.05f * rise;
        p.sprite(pRound, o0, 1080 * r, 1040 * r, 0, mix(kViolet, kIce, 0.25f), 0.50f * a);
        p.sprite(pRound, o0, 760 * r, 740 * r, 0, mix(kViolet, kPale, 0.55f), 0.95f * a * pulse);
        if (sun > 0.01f) p.sprite(pRays, o0, 1150 * r, 1120 * r, 0.05f * t, kPale, 0.20f * sun * pulse + 0.35f * flash);
        for (int i = 0; i < 3; ++i) p.sprite(pRound, o0, 560 * r, 545 * r, 0, { 0.030f, 0.018f, 0.075f }, cl(1.6f * a));      // the sun itself stays dark
        for (int i = 0; i < 100; ++i) {                                                                                // its thin bright rim
            const float g = i * 2.0f * kPi / 100.0f, b = 0.26f + 0.74f * std::pow(0.5f + 0.5f * std::cos(g + 0.9f - 0.5f * after), 2.0f);
            p.sprite(pRound, { o0.x + std::cos(g) * 392.0f * r, o0.y + std::sin(g) * 384.0f * r }, 58, 24, g + 0.5f * kPi, kPale, b * (0.40f * sun + 0.35f * flash + 0.06f * fly * live));
        }
    }
    {                                                                                                                  // the broken ring, turning a little with her
        const float a = sm(0.55f, 1.05f, t) * live, turn = deg(-5.0f) + deg(5.0f) * draw - deg(8.0f) * rise + deg(2.0f) * std::sin(t * 0.9f), s = 0.30f + 0.12f * draw + 0.42f * sun + 0.2f * flash;
        p.part(pHalo, 10, 8, kWhite, a, [&](V2& v, float& e, Tint& c) {
            const float end = sm(640.0f, 560.0f, v.y) + sm(700.0f, 900.0f, v.x);
            e = cl(end); c = { cl(s * 0.94f), cl(s * 0.94f), cl(s * 1.10f) };
            v = Her(Turn(v, kSun, turn));
        });
    }

    // ---- the silent wave of light
    const float wave = (hit + 0.02f) / 0.85f;
    if (wave > 0.0f && wave < 1.0f) {
        const float f = 1.0f - (1.0f - wave) * (1.0f - wave), r = 330.0f + 1500.0f * f, a = std::pow(1.0f - wave, 1.4f);
        for (int i = 0; i < 44; ++i) {
            const float g = i * 2.0f * kPi / 44.0f;
            const V2 o{ o0.x + std::cos(g) * r, o0.y + 150.0f + std::sin(g) * r * 0.80f };
            p.sprite(pRound, o, 130.0f + 0.16f * r, 40.0f + 70.0f * f, g + 0.5f * kPi, i % 3 ? kViolet : kIce, 0.42f * a * p.inside(o, true));
        }
    }

    // ---- hair, claw, sceptre, herself. Seen by the light of her machines, from above; below she stays in the dark.
    const float seen = (mix(0.09f, 0.60f, sm(0.45f, 1.0f, t)) - 0.15f * draw + 0.17f * rise + 0.20f * flash) * live, body = 1.0f - sm(0.45f, 0.82f, out), glow = (0.35f * fly + 0.65f * draw + 0.75f * rise) * live;
    const auto Lit = [&](V2 v, float cold) {
        const float high = sm(1050.0f, 420.0f, v.y), s = seen * mix(0.62f, 1.06f, high), rim = 0.20f * (sun + flash) * sm(120.0f, 480.0f, std::fabs(v.x - 660.0f));
        return Tint{ cl(s * (1.0f - 0.12f * cold) + 0.7f * rim), cl(s * (1.0f - 0.04f * cold) + 0.7f * rim), cl(s * 1.12f + rim) };
    };
    p.part(pHairO, 5, 10, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 1.0f); const float k = sm(860.0f, 1010.0f, v.y); const V2 a = Claw(v), b = Hair(v, -1.0f); v = { mix(a.x, b.x, k), mix(a.y, b.y, k) }; });
    p.part(pHairL, 8, 18, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.6f); v = Hair(v, -1.0f); });
    p.part(pHairR, 10, 18, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.6f); v = Hair(v, 1.0f); });
    p.sprite(pRound, Claw({ 300, 760 }), 260, 260, 0, kBlue, 0.34f * glow * pulse);
    p.part(pClaw, 8, 12, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.3f); c.b = cl(c.b + 0.22f * glow); c.g = cl(c.g + 0.07f * glow); v = Claw(v); });
    for (const V2 q : kOrb) p.sprite(pRound, Mace(q), 230, 220, 0, kBlue, (0.24f * sm(0.05f, 0.35f, t) + 0.34f * glow) * live * pulse);
    p.part(pMace, 10, 14, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.2f); const float k = 0.20f * glow; c = { cl(c.r + 0.5f * k), cl(c.g + 0.8f * k), cl(c.b + k) }; v = Mace(v); });
    p.part(pHer, 16, 30, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.0f); v = Her(v); });
    p.part(pChain, 10, 16, kWhite, body, [&](V2& v, float&, Tint& c) {
        c = Lit(v, 0.2f);
        const float k = sm(560.0f, 330.0f, v.x), low = sm(900.0f, 1230.0f, v.y);
        const V2 a = Her(v), b = Claw(v);
        v = { mix(a.x, b.x, k) + low * 12.0f * std::sin(t * 3.0f), mix(a.y, b.y, k) };
    });
    for (int i = 0; i < 3; ++i) {                                                                                      // the three lights, which are there from the start
        const V2 q = Mace(kOrb[i]);
        const float a = sm(0.06f + 0.08f * i, 0.26f + 0.08f * i, t) * (1.0f - sm(0.30f, 0.80f, out)) * (0.45f + 0.30f * draw + 0.35f * rise + 0.3f * flash) * pulse, s = 1.0f + 0.7f * (1.0f - fly);
        p.sprite(pRound, q, 92 * s, 90 * s, 0, kIce, 0.62f * a); p.sprite(pRound, q, 38 * s, 37 * s, 0, kWhite, 0.70f * a);
    }
    for (const V2 q : kEye) p.sprite(pRound, Her(q), 26, 14, 0, { 0.80f, 0.56f, 1.0f }, (0.20f * fly + 0.45f * draw + 0.35f * rise) * live);

    // ---- the wolf
    p.sprite(pRound, { 660, 1500 }, 640, 330, 0, { 0.02f, 0.02f, 0.06f }, 0.55f * fly * live);
    p.part(pWolf, 14, 12, kWhite, body, [&](V2& v, float& e, Tint& c) {
        const float s = (0.10f + 0.58f * fly - 0.08f * draw + 0.20f * rise) * live;
        c = { cl(s * 0.86f), cl(s * 0.96f + 0.04f * rise), cl(s * 1.12f + 0.08f * rise) };
        v = Wolf(v); e = p.inside(v, false);
    });
    for (int i = 0; i < 3; ++i) {
        const V2 q = Wolf(kWolfEye[i]);
        const float a = sm(0.10f + 0.10f * i, 0.18f + 0.10f * i, t) * (1.0f - sm(0.62f, 0.96f, out)), s = 1.0f + 1.0f * (1.0f - fly) + 0.5f * flash;
        p.sprite(pRound, q, 86 * s, 50 * s, -0.15f, kIce, (0.36f + 0.22f * draw + 0.20f * rise) * a); p.sprite(pRound, q, 27 * s, 11 * s, -0.18f, kWhite, 0.85f * a);
    }

    // ---- starlight: into the three lights before, drifting outward after
    if (draw > 0.02f) for (int i = 0; i < 46; ++i) {
        const float life = 0.48f + 0.22f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 q = Mace(kOrb[i % 3]);
        const float a = rnd(9, n) * 2 * kPi + 1.5f * f, r = mix(420.0f + 480.0f * rnd(10, n), 40.0f, f * f);
        const V2 o{ q.x + std::cos(a) * r, q.y + std::sin(a) * r };
        p.sprite(pRound, o, 9.0f + 20.0f * f, 4.5f + 3.0f * rnd(12, n), a + 0.35f, i % 3 ? kIce : kPale, 0.80f * draw * sm(0.0f, 0.25f, f) * p.inside(o, true));
    }
    for (int i = 0; i < 70; ++i) {                                                                                     // small stars, and what the wave carries with it
        const float g = 2.0f * kPi * rnd(31, i), r = 420.0f + 900.0f * std::sqrt(rnd(32, i)) + 230.0f * rise * (1.0f - std::exp(-after * 2.4f)) + 26.0f * after, s = 3.6f + 3.6f * rnd(33, i);
        const V2 o{ 660.0f + std::cos(g) * r * 1.15f, 700.0f + std::sin(g) * r * 0.75f + 10.0f * std::sin(t + i) };
        p.sprite(pRound, o, s, s, 0, i % 3 ? kPale : kIce, (0.16f * fly + 0.60f * rise * std::exp(-after * 0.7f)) * (0.55f + 0.45f * std::sin(t * (3.0f + 3.0f * rnd(34, i)) + i)) * live * p.inside(o, true));
    }

    // ---- mist along the ground
    const float lit = 0.40f + 0.25f * fly;
    Haze(p, 23, 7, t + 3.0f, 120, 1200, 1690, 1600, 520, 120, 2.6f, kDusk, { 0.10f, 0.14f, 0.36f }, 0.80f * fly * live);
    Haze(w, 31, 9, t, left, right, ground + 20, ground - 190, 720, 160, 2.8f, { kDusk.r * lit * 1.6f, kDusk.g * lit * 1.6f, kDusk.b * lit * 1.6f }, { 0.07f, 0.11f, 0.28f }, 0.76f * sm(0.0f, 0.3f, t) * live, 380.0f * flash);

    // ---- her sceptre, swung past close before us
    const float f = (t - 0.40f) / 0.50f;
    if (f > 0.0f && f < 1.0f) {
        Pen n = p;
        n.size = 1.0f; n.midx = n.midy = 0.0f; n.ox = bx; n.oy = ds.y * 0.5f;
        const float g = mix(deg(78.0f), deg(-96.0f), f), len = 1.9f;
        const V2 root{ mix(420.0f, -260.0f, f), -1180.0f };
        const auto At = [&](V2 v) { v = Turn({ v.x - kHip.x, v.y - kHip.y }, { 0, 0 }, deg(38.0f) + g); return V2{ root.x + v.x * len, root.y + 420.0f + v.y * len * 1.35f }; };
        for (const V2 q : kOrb) n.sprite(pRound, At(q), 620, 600, 0, kBlue, 0.34f);
        for (int i = 2; i >= 0; --i) n.part(pMace, 12, 14, i ? Tint{ 0.20f, 0.32f, 0.70f } : Tint{ 0.80f, 0.86f, 1.0f }, i ? 0.16f : 1.0f, [&](V2& v, float&, Tint&) { v = At(Turn(v, kHip, deg(5.0f) * i)); });
        for (const V2 q : kOrb) { n.sprite(pRound, At(q), 210, 205, 0, kIce, 0.60f); n.sprite(pRound, At(q), 80, 78, 0, kWhite, 0.65f); }
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::entrophyra
