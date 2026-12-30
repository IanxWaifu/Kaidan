// ui/signature_castigationalt.cpp: Wizardrake Castigation, the second painting. Rings of script turn far off in the night, and
// in their light stands a tall bent hat. We fly to him through the rings; they settle beside him, his little dragon of light
// spreads its wings. He draws the rings in, their white goes over into gold, and a line of fire runs once round him and closes
// into a dragon coiled about him, its head before him. It burns out head first, back along its body; his own eyes go last.
#include "signature_castigationalt.hpp"
#include "signature_pen.hpp"
#include <algorithm>

namespace kaidan::signature_fx::castigationalt {
namespace {
using namespace pen;
#include "castigationalt_parts.inc"

constexpr float kNear = 0.90f;                         // he is close
constexpr float kStrike = 1.80f;                       // the fire has closed
constexpr float kLeave = 2.84f;                        // the dark takes him
constexpr float kMid = 690.0f;
constexpr V2 kFoot{ 645, 1010 }, kHeart{ 690, 820 }, kPet{ 347, 385 }, kEyeA{ 153, 1170 }, kEyeB{ 549, 1179 }, kMouth{ 382, 1396 };
constexpr Tint kWhite{ 1, 1, 1 }, kGold{ 1.0f, 0.70f, 0.28f }, kFlame{ 1.0f, 0.44f, 0.14f }, kPale{ 1.0f, 0.93f, 0.74f }, kIce{ 0.70f, 0.82f, 1.0f }, kCyan{ 0.18f, 0.72f, 0.95f }, kNight{ 0.08f, 0.05f, 0.17f }, kViolet{ 0.28f, 0.14f, 0.46f }, kVoid{ 0.012f, 0.007f, 0.022f };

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


// How far along the fire's way round him a point lies: 0 where it comes in at the upper left, 1 where it has closed.
float Way(V2 v) {
    float a = std::atan2(v.y - kHeart.y, v.x - kHeart.x) + deg(136.0f);
    if (a < 0.0f) a += 2.0f * kPi;
    return a / (2.0f * kPi);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.82f, 1.0f, out)), black = sm(0.0f, 0.45f, out), live = 1.0f - black;
    const float fly = sm(0.30f, kNear, t), draw = sm(1.02f, 1.52f, t) * (1.0f - sm(-0.20f, -0.04f, hit));
    const float run = 1.08f * sm(-0.40f, 0.02f, hit), flash = hit < -0.06f ? 0.0f : sm(-0.06f, 0.0f, hit) * std::exp(-after * 4.6f), gone = 1.12f * sm(0.04f, 0.74f, out);
    const float burn = cl(run) * (1.0f - sm(0.05f, 0.72f, out)), flick = 0.90f + 0.06f * std::sin(t * 21.0f) + 0.04f * std::sin(t * 34.0f + 1.0f), warm = std::max(0.75f * draw, burn);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float back = sm(-0.45f, 0.05f, hit);                                                                         // the view gives way to the fire
    p.size = 0.20f * std::pow(0.70f / 0.20f, fly) * mix(1.0f, 0.575f / 0.70f, back) + 0.012f * flash + 0.010f * after + 0.02f * sm(kNear, 1.6f, t) * (1.0f - back);
    p.midx = mix(645.0f, 672.0f, back); p.midy = mix(570.0f, 868.0f, back);
    p.ox = bx; p.oy = ds.y * mix(0.46f, 0.50f, fly);
    const float shake = 12.0f * flash * flash;
    p.midx += shake * std::sin(t * 83.0f); p.midy += shake * std::sin(t * 97.0f + 1.0f);
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    Pen w = p; w.size = 0.60f; w.midx = kMid; w.midy = 868; w.ox = bx; w.oy = ds.y * 0.5f;                              // the night stands still
    const float ground = w.below(), top = w.above(), left = kMid - bx / (w.size * w.u), right = kMid + (ds.x - bx) / (w.size * w.u);

    const float lean = deg(-3.5f) * (1.0f - fly) - deg(2.6f) * draw + deg(3.0f) * sm(-0.2f, 0.0f, hit) * std::exp(-after * 1.8f) + deg(0.7f) * std::sin(t * 1.7f), lift = 9.0f * std::sin(t * 1.9f) + 10.0f * draw - 16.0f * flash;
    const float wind = std::exp(-after * 2.0f) * sm(-0.2f, 0.0f, hit);
    // Hat, face and collar are one solid piece; the hat's tip, the sleeve and the coat follow it.
    const auto Him = [&](V2 v) {
        const float tip = sm(300.0f, 84.0f, v.y), coat = sm(690.0f, 1030.0f, v.y), sleeve = sm(620.0f, 840.0f, v.y) * sm(570.0f, 430.0f, v.x);
        v.x += tip * tip * (13.0f * std::sin(t * 2.6f) - 44.0f * wind + 24.0f * (1.0f - fly)) + coat * (12.0f * std::sin(t * 2.3f - v.y * 0.008f) - 26.0f * wind) - sleeve * (10.0f * std::sin(t * 2.9f + 0.6f) + 36.0f * wind + 12.0f * draw);
        v.y += tip * tip * 14.0f * wind - sleeve * (22.0f * wind + 10.0f * draw + 6.0f * std::sin(t * 2.9f));
        v = Turn(v, kFoot, lean);
        return V2{ v.x, v.y + lift };
    };

    // ---- the night
    const float sky = 0.34f * sm(0.02f, 0.4f, t) + 0.30f * fly;
    Air(w, pRound, { kMid, 800 }, 1750, 1100, mix(kNight, { 0.27f, 0.10f, 0.12f }, burn), 0.95f * cl(sky * 1.4f) * live);
    Haze(w, 5, 8, t * 0.8f, left + 200, right - 200, 1250, top + 200, 720, 230, 3.0f, kViolet, mix(kNight, { 0.46f, 0.15f, 0.14f }, warm), (0.26f + 0.12f * fly + 0.14f * burn) * live, 340.0f * flash, true);
    p.sprite(pRound, { 660, 520 }, 620, 640, 0, mix({ 0.34f, 0.30f, 0.62f }, { 0.95f, 0.46f, 0.18f }, warm), (0.10f * sm(0.05f, 0.4f, t) + 0.17f * fly + 0.14f * burn) * live);
    if (flash > 0.01f) p.sprite(pRays, { 660, 760 }, 1500, 1350, 0.1f * t, { 1.0f, 0.62f, 0.28f }, 0.50f * flash);

    // ---- the rings of script. They turn, come close to him, and go over into gold.
    static constexpr struct { int id; float way, x, y, big; } kRing[] = { { pRingB, 1, 1060, 700, 1.45f }, { pRingA, -1, 872, 520, 1.25f }, { pRingC, 1, 965, 940, 1.20f }, { pRingF, -1, 225, 560, 1.30f }, { pRingG, 1, 392, 640, 1.10f } };
    const auto ring = [&](const Pen& n, int id, V2 o, float turn, float s, Tint c, float a) {
        const float *m = kPart[id], h = m[2] * 0.5f;
        Set(n, id, o, turn, s, c, a, 1, 1, [&](V2 v) { return V2{ v.x - m[4] - h, v.y - m[5] - h }; });
    };
    for (int i = 0; i < 5; ++i) {
        const auto& r = kRing[i];
        const float on = sm(0.04f + 0.07f * i, 0.24f + 0.07f * i, t) * (0.84f + 0.16f * std::sin(t * 13.0f + i * 2.1f)), turn = r.way * (0.7f * t + 3.4f * sm(1.0f, 1.9f, t) + 1.6f * sm(0.3f, 1.0f, t)), in = 0.34f * draw - 0.14f * sm(-0.1f, 0.1f, hit);
        const V2 o{ mix(r.x, 650.0f, in) + 9.0f * std::sin(t * 1.5f + i), mix(r.y, 560.0f, in) + 13.0f * std::sin(t * 1.8f + i * 1.7f) + 60.0f * burn };
        const Tint c = mix(kIce, kGold, warm);
        const float a = on * live * (1.0f - 0.35f * burn);
        p.sprite(pRound, o, 170 * r.big, 170 * r.big, 0, c, 0.20f * a * (1.0f + draw));
        ring(p, r.id, o, turn, r.big * (1.0f + 0.05f * draw), mix(c, kWhite, 0.45f), 0.78f * a);
    }

    // ---- the little dragon at his shoulder
    {
        const float on = sm(0.62f, 1.0f, t) * live, beat = std::sin(t * 7.0f), rush = sm(-0.35f, 0.05f, hit);
        const V2 o{ 235.0f + 26.0f * std::sin(t * 1.3f) - 20.0f * rush, 300.0f + 20.0f * std::sin(t * 2.0f) + 70.0f * (1.0f - on) };
        p.sprite(pRound, o, 300, 230, 0, kCyan, 0.26f * on);
        p.part(pPet, 14, 8, mix({ 0.92f, 0.96f, 1.0f }, { 1.0f, 0.92f, 0.86f }, burn), on, [&](V2& v, float&, Tint&) {
            float x = v.x - kPet.x, y = v.y - kPet.y;
            const float d = std::max(std::fabs(x) - 42.0f, 0.0f) / 170.0f, tail = sm(-60.0f, -180.0f, x) * sm(-60.0f, -20.0f, y);
            y += (1.0f - tail) * d * (-34.0f * beat - 12.0f) + tail * 14.0f * std::sin(t * 4.0f); x *= 1.0f - 0.10f * d * (0.5f + 0.5f * beat);
            v = { o.x + x * 1.12f, o.y + y * 1.12f + 7.0f * beat };
        });
        p.sprite(pRound, { o.x, o.y - 14.0f + 7.0f * beat }, 34, 22, 0, kIce, 0.55f * on);
    }

    // ---- himself: seen by the rings' light, then by the fire's
    const float seen = (mix(0.10f, 0.66f, sm(0.45f, 1.0f, t)) - 0.16f * draw + 0.20f * burn) * live, him = 1.0f - sm(0.46f, 0.80f, out);
    p.part(pHim, 14, 26, kWhite, him, [&](V2& v, float& e, Tint& c) {
        const float side = sm(520.0f, 860.0f, v.x), low = sm(640.0f, 1000.0f, v.y);
        const float gold = warm * (0.16f + 0.34f * side + 0.40f * low) * flick * live, ice = 0.16f * fly * side * (1.0f - warm) * live;
        c = { cl(seen * 0.92f + gold + 0.7f * ice), cl(seen * 0.92f + 0.60f * gold + 0.8f * ice), cl(seen * 1.08f + 0.26f * gold + ice) };
        e = 1.0f - 0.55f * sm(880.0f, 1010.0f, v.y) * (1.0f - burn);
        v = Him(v);
    });
    {                                                                                                                  // the light behind his mask
        const float a = sm(0.12f, 0.34f, t) * (1.0f - sm(0.86f, 0.99f, out)) * (0.55f + 0.45f * std::max(draw, flash));
        for (const V2 v : { V2{ 635, 455 }, V2{ 690, 446 } }) { const V2 e = Him(v); p.sprite(pRound, e, 30, 17, -0.18f, mix(kIce, kGold, 0.7f * warm), 0.60f * a); p.sprite(pRound, e, 9, 6, -0.18f, kWhite, 0.55f * a); }
    }
    Haze(p, 23, 5, t + 3.0f, 420, 880, 1040, 940, 420, 110, 2.4f, mix(kViolet, { 0.55f, 0.20f, 0.12f }, warm), mix(kNight, { 0.34f, 0.10f, 0.12f }, warm), 0.60f * fly * live);

    // ---- the fire. It runs round him once, shimmers there, and burns out from the tail.
    if (run > 0.01f) {
        const auto stir = [&](V2 v) {
            const float k = Way(v), s = 1.0f + 0.012f * std::sin(k * 40.0f - t * 8.0f) + 0.008f * std::sin(k * 71.0f - t * 13.0f) + 0.05f * (1.0f - sm(-0.3f, 0.02f, hit)) + 0.02f * flash;
            return V2{ kHeart.x + (v.x - kHeart.x) * s, kHeart.y + (v.y - kHeart.y) * s };
        };
        const auto Here = [&](float k, float soft) { return sm(0.0f, soft, run - k) * sm(0.0f, 0.12f, 1.0f - gone - k + 0.12f * (1.0f - sm(0.0f, 0.05f, gone))); };
        const auto Flow = [&](float k) { const float f = k * 2.2f - t * 1.9f, g = f - std::floor(f); return std::pow(0.5f + 0.5f * std::cos(2.0f * kPi * g), 3.0f); };          // light running from the tail to the head
        static constexpr V2 kBody[] = { { 130, 230 }, { 400, 92 }, { 720, 112 }, { 960, 215 }, { 1150, 430 }, { 1240, 700 }, { 1250, 1000 }, { 1190, 1270 }, { 1000, 1440 }, { 740, 1430 }, { 500, 1340 }, { 330, 1260 } };
        for (int i = 0; i < 14; ++i) {                                                                                 // its light on the night
            const float k = (i + 0.5f) / 14.0f, a = k * 2.0f * kPi - deg(136.0f), e = Here(k, 0.08f);
            p.sprite(pRound, { kHeart.x + std::cos(a) * 600.0f, kHeart.y + std::sin(a) * 700.0f }, 360, 340, 0, i % 3 ? kFlame : Tint{ 0.9f, 0.24f, 0.16f }, 0.20f * e * flick);
        }
        p.sprite(pRound, { 370, 1250 }, 520, 420, 0, { 0.72f, 0.10f, 0.08f }, 0.42f * sm(0.80f, 1.02f, run) * burn * Here(0.80f, 0.08f));
        p.part(pBody, 24, 30, kWhite, 0.94f, [&](V2& v, float& e, Tint& c) {                                            // the body itself, one glow from end to end
            const float k = Way(v), s = (0.66f + 0.10f * std::sin(k * 31.0f - t * 6.0f)) * flick + 0.44f * Flow(k) + 0.5f * flash;
            e = Here(k, 0.07f); c = { cl(s * 1.05f), cl(s), cl(s * 0.9f) };
            v = stir(v);
        });
        for (int i = 0; i < 30; ++i) {                                                                                 // flame and haze that drift along it
            const float life = 1.0f + 0.5f * rnd(61, i), ph = t / life + rnd(62, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i;
            const float at = (i + rnd(63, n)) / 30.0f * 0.92f + 0.09f * f, big = 0.55f + 0.45f * sm(0.0f, 0.6f, at);
            const V2 a = Along(kBody, 12, at), b = Along(kBody, 12, at + 0.01f), o = stir({ a.x + 90.0f * big * (rnd(64, n) - 0.5f), a.y + 90.0f * big * (rnd(65, n) - 0.5f) - 34.0f * f });
            const float k = Way(a);
            p.sprite(pMist0 + n % 3, o, 235.0f * big, (74.0f + 30.0f * f) * big, std::atan2(b.y - a.y, b.x - a.x) + 0.25f * (rnd(66, n) - 0.5f), i % 3 ? kFlame : Tint{ 1.0f, 0.68f, 0.30f }, 0.40f * std::sin(kPi * f) * Here(k, 0.1f) * (0.7f + 0.6f * Flow(k)) * p.inside(o, true));
        }
        p.part(pFire, 26, 32, kWhite, 0.96f, [&](V2& v, float& e, Tint& c) {
            const float k = Way(v), head = std::exp(-std::pow((k - run) / 0.06f, 2.0f)) * (1.0f - sm(1.0f, 1.08f, run)), glow = 0.80f + 0.20f * (0.5f + 0.5f * std::sin(k * 26.0f - t * 11.0f)) + 0.5f * flash + 0.25f * Flow(k);
            e = Here(k, 0.07f);
            c = { cl(glow * flick + head), cl((0.86f * glow + 0.4f * flash) * flick + head), cl(0.72f * glow * flick + 0.8f * head) };
            e *= sm(18.0f, 150.0f, v.y) * sm(16.0f, 70.0f, v.x) * sm(1366.0f, 1310.0f, v.x) * sm(1768.0f, 1690.0f, v.y);
            v = stir(v);
        });
        const float f = (hit + 0.24f) / 0.62f;                                                                         // the strokes of flame that come with it
        if (f > 0.0f && f < 1.0f) p.part(pSweep, 14, 8, { 1.0f, 0.86f, 0.74f }, 0.80f * sm(0.0f, 0.12f, f) * sm(1.0f, 0.45f, f), [&](V2& v, float& a, Tint&) {
            const float g = 1.0f - f;
            a = sm(-0.15f, 0.12f, 1.89f * f - (1383.0f - v.x) / 1383.0f);
            v = { v.x + 260.0f * g * g - 60.0f * f, v.y - 70.0f * g * g + 26.0f * f };
        });
        if (run < 1.06f) {                                                                                             // its front
            const float a = run * 2.0f * kPi - deg(136.0f);
            const V2 o{ kHeart.x + std::cos(a) * 610.0f, kHeart.y + std::sin(a) * 690.0f };
            p.sprite(pRound, o, 420, 400, 0, kFlame, 0.55f); p.sprite(pRound, o, 150, 140, 0, kPale, 0.75f);
        }
        // the dragon's head: two stars and a glowing mouth
        const float woke = sm(-0.02f, 0.08f, hit) * (1.0f - sm(0.0f, 0.22f, out)), burst = 1.0f + 1.3f * flash + 0.06f * std::sin(t * 17.0f);
        for (const V2 e0 : { kEyeA, kEyeB }) {
            const V2 e = stir(e0);
            p.sprite(pRound, e, 150 * burst, 130 * burst, 0, kFlame, 0.50f * woke);
            p.sprite(pRound, e, 118 * burst, 9, deg(-16.0f), kPale, 0.80f * woke); p.sprite(pRound, e, 9, 104 * burst, deg(-16.0f), kPale, 0.80f * woke); p.sprite(pRound, e, 62 * burst, 8, deg(33.0f), kPale, 0.55f * woke); p.sprite(pRound, e, 8, 62 * burst, deg(33.0f), kPale, 0.55f * woke);
            p.sprite(pRound, e, 40, 38, 0, kWhite, 0.95f * woke);
        }
        const V2 m = stir(kMouth);
        p.sprite(pRound, m, 300 * burst, 190 * burst, 0, { 1.0f, 0.38f, 0.14f }, 0.22f * woke * flick); p.sprite(pRound, m, 130 * burst, 50 * burst, 0, { 1.0f, 0.62f, 0.26f }, 0.55f * woke * flick); p.sprite(pRound, { m.x, m.y + 8.0f }, 66 * burst, 34 * burst, 0, kPale, 0.55f * woke * flick);
    }

    // ---- small lights: drawn in with the rings, then thrown off the fire
    if (draw > 0.02f) for (int i = 0; i < 40; ++i) {
        const float life = 0.44f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const float a = rnd(9, n) * 2 * kPi + 1.7f * f, r = mix(480.0f + 300.0f * rnd(10, n), 90.0f, f * f);
        const V2 o{ 650.0f + std::cos(a) * r, 560.0f + std::sin(a) * r };
        p.sprite(pRound, o, 10.0f + 20.0f * f, 5.0f + 3.0f * rnd(12, n), a + 0.4f, i % 2 ? kGold : kIce, 0.80f * draw * sm(0.0f, 0.25f, f) * p.inside(o, true));
    }
    if (run > 0.05f) for (int i = 0; i < 74; ++i) {
        const float life = 0.7f + 0.6f * rnd(32, i), ph = (t + life * rnd(31, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 71 + i;
        const float k = rnd(33, n), a = k * 2.0f * kPi - deg(136.0f), r = 1.0f + 0.12f * (rnd(34, n) - 0.5f), s = 4.5f + 5.0f * rnd(37, n);
        const V2 o{ kHeart.x + std::cos(a) * 610.0f * r + 90.0f * (rnd(35, n) - 0.5f) * f, kHeart.y + std::sin(a) * 700.0f * r - (60.0f + 190.0f * rnd(36, n)) * f };
        p.sprite(pRound, o, s, s, 0, i % 3 ? kGold : kPale, 0.85f * sm(0.0f, 0.05f, run - k) * (k < 1.0f - gone ? 1.0f : 0.4f) * std::pow(1.0f - f, 0.8f) * sm(0.0f, 0.1f, f) * p.inside(o, true) * (1.0f - sm(0.75f, 1.0f, out)));
    }
    const float lit = 0.26f + 0.18f * fly;
    Haze(w, 31, 9, t, left, right, ground + 20, ground - 200, 680, 150, 2.8f, mix({ kViolet.r * lit, kViolet.g * lit, kViolet.b * lit }, { 0.48f, 0.16f, 0.10f }, 0.8f * burn), mix({ 0.06f, 0.08f, 0.20f }, { 0.30f, 0.09f, 0.10f }, burn), 0.70f * sm(0.0f, 0.3f, t) * live * (1.0f - 0.4f * burn), 300.0f * flash);

    // ---- the rings we fly through
    for (int i = 0; i < 3; ++i) {
        const float f = (t - 0.26f - 0.13f * i) / 0.46f;
        if (f <= 0.0f || f >= 1.0f) continue;
        Pen n = p;
        n.size = 1.0f; n.midx = n.midy = 0.0f; n.ox = bx; n.oy = ds.y * 0.5f;
        const float s = 0.39f * std::pow(16.0f, f), a = sm(0.0f, 0.25f, f) * sm(1.0f, 0.70f, f), way = i & 1 ? -1.0f : 1.0f;
        const V2 o{ way * 60.0f * (1.0f + 3.0f * f * f), -40.0f + 30.0f * way };
        ring(n, i == 0 ? pBigC : i == 1 ? pBigB : pBigA, o, way * (0.8f + 1.5f * f), s, mix(kIce, kGold, 0.35f), 0.62f * a);
        n.sprite(pRound, o, 270 * s, 270 * s, 0, { 0.36f, 0.34f, 0.72f }, 0.14f * a);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::castigationalt
