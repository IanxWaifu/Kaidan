// ui/signature_anomalith.cpp: Novalxon Sovereign Anomalith. Bubbles with starlight in them rise from the dark; one drifts past
// close before us, and she stands there while her great spear glides into its place. The bubbles go into its rings, light runs
// down the shaft, the spear swings forward and three rings of pale light travel out from its point without a sound.
#include "signature_anomalith.hpp"
#include "signature_pen.hpp"
#include <algorithm>

namespace kaidan::signature_fx::anomalith {
namespace {
using namespace pen;
#include "anomalith_parts.inc"

constexpr float kNear = 0.92f;                         // she is close
constexpr float kStrike = 1.76f;                       // the light has reached the point
constexpr float kLeave = 2.84f;                        // the dark takes her
constexpr float kMid = 1400.0f;
constexpr V2 kFoot{ 1430, 1420 }, kHold{ 1340, 372 }, kTip{ 29, 836 }, kFar{ 2229, 77 }, kHub{ 645, 590 }, kRingA{ 930, 480 }, kRingB{ 1168, 392 }, kEye[] = { { 1365, 253 }, { 1447, 251 } }, kJewel{ 1473, 474 };
constexpr Tint kWhite{ 1, 1, 1 }, kPale{ 0.90f, 0.90f, 1.0f }, kIce{ 0.52f, 0.80f, 1.0f }, kBlue{ 0.16f, 0.42f, 1.0f }, kViolet{ 0.58f, 0.42f, 0.94f }, kRose{ 0.86f, 0.52f, 0.92f }, kDusk{ 0.21f, 0.15f, 0.44f }, kNight{ 0.06f, 0.08f, 0.22f }, kVoid{ 0.010f, 0.008f, 0.024f };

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
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.84f, 1.0f, out)), black = sm(0.0f, 0.55f, out), live = 1.0f - black;
    const float fly = sm(0.32f, kNear, t), draw = sm(1.04f, 1.56f, t) * (1.0f - sm(-0.14f, 0.02f, hit));
    const float run = sm(-0.40f, 0.0f, hit), flash = hit < -0.06f ? 0.0f : sm(-0.06f, 0.0f, hit) * std::exp(-after * 4.4f);
    const float wind = sm(-0.08f, 0.10f, hit) * (0.30f + 0.70f * std::exp(-after * 1.6f)), rise = sm(-0.14f, 0.12f, hit), pulse = 0.92f + 0.08f * std::sin(t * 7.0f), shine = std::max(0.70f * draw, rise * (0.55f + 0.45f * std::exp(-after * 1.3f)));

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.17f * std::pow(0.68f / 0.17f, fly) + 0.022f * draw - 0.035f * rise + 0.010f * after;
    p.midx = kMid + 26.0f * draw - 30.0f * rise; p.midy = mix(900.0f, 716.0f, fly) - 14.0f * draw;
    p.ox = bx; p.oy = ds.y * mix(0.52f, 0.505f, fly);
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    Pen w = p; w.size = 0.64f; w.midx = kMid; w.midy = 716; w.ox = bx; w.oy = ds.y * 0.5f;                              // the night stands still
    const float ground = w.below(), top = w.above(), left = kMid - bx / (w.size * w.u), right = kMid + (ds.x - bx) / (w.size * w.u);

    // ---- how everything moves. Head, arms and body are one solid piece; hair and gown follow it. The spear never bends.
    const float lean = deg(1.4f) * (1.0f - fly) + deg(1.3f) * draw - deg(1.9f) * rise + deg(0.45f) * std::sin(t * 1.5f), lift = 6.0f * std::sin(t * 1.7f) + 10.0f * draw - 16.0f * rise;
    const auto Her = [&](V2 v) {
        const float hem = sm(930.0f, 1400.0f, v.y), side = (v.x - 1390.0f) / 380.0f;
        v.x += hem * (side * 46.0f * wind + (9.0f + 5.0f * std::fabs(side)) * std::sin(t * 2.3f + v.y * 0.006f + side * 2.0f));
        v = Turn(v, kFoot, lean);
        return V2{ v.x, v.y + lift };
    };
    const auto Hair = [&](V2 v) {
        const float k = sm(240.0f, 1150.0f, v.y);
        v.x += k * (96.0f * wind - 34.0f * draw + 24.0f * std::sin(t * 2.4f - v.y * 0.0055f) + 8.0f * std::sin(t * 4.6f - v.y * 0.012f));
        v.y += k * (-62.0f * wind + 12.0f * std::sin(t * 2.0f + v.x * 0.004f));
        return Her(v);
    };
    const auto Veil = [&](V2 v) {
        const float k = sm(1290.0f, 960.0f, v.x) * sm(600.0f, 860.0f, v.y);
        v.x += k * (-54.0f * wind + 20.0f * draw + 15.0f * std::sin(t * 2.6f + v.y * 0.006f));
        v.y += k * (-46.0f * wind + 17.0f * std::sin(t * 2.2f + v.x * 0.007f));
        return Her(v);
    };
    const float glide = 1.0f - sm(0.60f, 1.12f, t), turn = deg(-7.0f) * draw + deg(6.5f) * rise + deg(1.0f) * std::sin(t * 1.6f + 0.7f) + deg(-10.0f) * glide, thrust = 95.0f * draw - 150.0f * rise * (0.45f + 0.55f * std::exp(-after * 2.4f)) + 1250.0f * glide * glide;
    const auto Spear = [&](V2 v) {
        v = Turn({ v.x + 0.945f * thrust, v.y - 0.326f * thrust }, kHold, turn);
        return V2{ v.x, v.y + 0.8f * lift + 6.0f * std::sin(t * 1.9f + 1.0f) };
    };

    // ---- the night
    Air(w, pRound, { kMid, 640 }, 1800, 1100, mix(kNight, { 0.15f, 0.12f, 0.36f }, std::max(0.5f * fly, rise)), 0.95f * cl(0.4f * sm(0.02f, 0.4f, t) + 0.5f * fly) * live);
    Haze(w, 5, 8, t * 0.7f, left + 200, right - 200, 1050, top + 200, 720, 230, 3.2f, kDusk, mix(kNight, { 0.10f, 0.22f, 0.44f }, 0.6f), (0.30f + 0.16f * fly + 0.14f * shine) * live, 320.0f * flash, true);
    p.sprite(pRound, Her({ 1430, 400 }), 760, 740, 0, mix(kViolet, kIce, 0.3f), (0.05f + 0.13f * fly + 0.16f * shine + 0.18f * flash) * live);

    // ---- bubbles. They rise, and when she gathers they drift into the rings and go out there.
    for (int i = 0; i < 13; ++i) {
        const float s = i < 3 ? 0.40f + 0.13f * i : 0.10f + 0.20f * rnd(41, i), go = sm(0.0f, 1.0f, (draw + rise - 0.10f - 0.045f * i) / 0.42f) * sm(1.0f, 1.04f, t), again = sm(0.25f + 0.05f * i, 0.65f + 0.05f * i, after);
        const V2 home{ kMid + (i & 1 ? 1.0f : -1.0f) * (330.0f + 760.0f * rnd(42, i)), 1250.0f - 720.0f * rnd(43, i) - (60.0f + 60.0f * rnd(44, i)) * t }, ring = Spear(i % 2 ? kRingA : kRingB);
        const auto Bubble = [&](V2 o, float size, float a) {
            const int id = i % 3 == 2 ? pSmall : pBubble;
            const float *m = kPart[id], hx = m[2] * m[6] * 0.5f, hy = m[3] * m[6] * 0.5f, k = size * 243.0f / hx, wob = 0.05f * std::sin(t * 3.0f + i * 1.7f);
            p.sprite(pRound, o, 330 * size, 330 * size, 0, kIce, 0.12f * a);
            p.part(id, 4, 4, mix(kWhite, { 0.72f, 0.80f, 1.0f }, rnd(45, i)), a, [&](V2& v, float& e, Tint&) { v = { o.x + (v.x - m[4] - hx) * k * (1.0f + wob), o.y + (v.y - m[5] - hy) * k * (1.0f - wob) }; e = p.inside(v, true); });
        };
        const float on = sm(0.03f + 0.03f * i, 0.30f + 0.03f * i, t);
        if (go < 1.0f) Bubble({ mix(home.x, ring.x, go * go) + 24.0f * std::sin(t * 1.4f + i), mix(home.y, ring.y, go) - 60.0f * std::sin(kPi * go) }, s * mix(1.0f, 0.25f, go), 0.62f * on * (1.0f - go * go) * live);
        if (again > 0.0f && i < 8) Bubble({ home.x + 0.4f * (home.x - kMid) * 0.3f + 24.0f * std::sin(t * 1.4f + i), 1280.0f - 640.0f * rnd(46, i) - 170.0f * after }, 0.55f * s + 0.05f, 0.50f * again * (1.0f - sm(0.2f + 0.08f * i, 0.4f + 0.08f * i, out)));
    }

    // ---- hair, spear, herself. Seen by the light of her spear, from above and the left; below she stays in the dark.
    const float seen = (mix(0.09f, 0.60f, sm(0.45f, 1.0f, t)) - 0.15f * draw + 0.15f * rise + 0.20f * flash) * live, body = 1.0f - sm(0.45f, 0.82f, out);
    const auto Lit = [&](V2 v, float cold) {
        const float high = sm(1000.0f, 360.0f, v.y), s = seen * mix(0.60f, 1.05f, high), rim = 0.16f * shine * sm(1480.0f, 1000.0f, v.x) * live;
        return Tint{ cl(s * (1.0f - 0.14f * cold) + 0.6f * rim), cl(s * (1.0f - 0.04f * cold) + 0.8f * rim), cl(s * 1.12f + rim) };
    };
    // the spear, and the light that runs down it
    const float armed = sm(0.58f, 0.80f, t) * body;
    for (const V2 q : { kRingA, kRingB }) p.sprite(pRound, Spear(q), 300, 330, 0, mix(kBlue, kIce, 0.4f), 0.36f * shine * live * pulse);
    p.sprite(pRound, Spear({ 420, 672 }), 420, 190, deg(-20.0f), kBlue, (0.14f * fly + 0.34f * shine) * live);
    p.part(pSpear, 20, 8, kWhite, armed, [&](V2& v, float& e, Tint& c) {
        const float k = cl((kFar.x - v.x) / (kFar.x - kTip.x)), head = std::exp(-std::pow((k - 1.08f * run) / 0.10f, 2.0f)) * (run > 0.001f && hit < 0.12f ? 1.0f : 0.0f), s = std::max(seen, 0.30f * fly * live) * 0.95f + (0.26f * shine + 0.7f * head + 0.25f * flash) * live;
        c = { cl(s * 0.90f), cl(s * 0.98f), cl(s * 1.14f) };
        v = Spear(v); e = p.inside(v, true);
    });
    if (run > 0.001f && hit < 0.10f) {
        const V2 o = Spear({ mix(kFar.x, kTip.x, run), mix(kFar.y, kTip.y, run) });
        p.sprite(pRound, o, 330, 130, deg(-19.0f) + turn, kIce, 0.55f); p.sprite(pRound, o, 130, 46, deg(-19.0f) + turn, kWhite, 0.70f);
    }
    p.part(pHair, 14, 20, kWhite, body, [&](V2& v, float& e, Tint& c) { c = Lit(v, 0.5f); v = Hair(v); e = p.inside(v, true); });
    p.part(pVeil, 10, 10, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.5f); v = Veil(v); });
    p.part(pHer, 16, 26, kWhite, body, [&](V2& v, float&, Tint& c) { c = Lit(v, 0.0f); v = Her(v); });
    for (const V2 q : kEye) p.sprite(pRound, Her(q), 25, 13, 0, { 0.96f, 0.60f, 1.0f }, (0.16f * fly + 0.40f * draw + 0.34f * rise) * live);
    p.sprite(pRound, Her(kJewel), 74, 84, 0, kIce, (0.12f * fly + 0.40f * shine) * live * pulse);
    for (const V2 q : { kRingA, kRingB, kHub }) p.sprite(pRound, Spear(q), 110, 120, 0, kPale, 0.32f * shine * live * pulse);

    // ---- three rings of light, thrown out along the spear without a sound
    for (int i = 0; i < 3; ++i) {
        const float f = (hit + 0.03f - 0.11f * i) / 0.80f;
        if (f <= 0.0f || f >= 1.0f) continue;
        const float g = 1.0f - (1.0f - f) * (1.0f - f), r = 90.0f + (980.0f - 170.0f * i) * g, a = std::pow(1.0f - f, 1.3f) * sm(0.0f, 0.06f, f), tilt = deg(-19.0f) + turn;
        const V2 o = Spear(kTip), c{ o.x + 60.0f - 420.0f * g, o.y - 20.0f + 146.0f * g };
        for (int j = 0; j < 40; ++j) {
            const float h = j * 2.0f * kPi / 40.0f, x = std::cos(h) * r * 0.42f, y = std::sin(h) * r, x1 = -std::sin(h) * 0.42f, y1 = std::cos(h);
            const V2 q{ c.x + x * std::cos(tilt) - y * std::sin(tilt), c.y + x * std::sin(tilt) + y * std::cos(tilt) };
            p.sprite(pRound, q, 46.0f + 0.13f * r, 16.0f + 32.0f * g, std::atan2(y1, x1) + tilt, j % 3 ? mix(kViolet, kIce, 0.5f) : kPale, 0.52f * a * p.inside(q, true));
        }
    }
    if (flash > 0.01f) { const V2 o = Spear(kTip); p.sprite(pRound, o, 620, 520, 0, mix(kViolet, kIce, 0.5f), 0.55f * flash); p.sprite(pRound, o, 170, 150, 0, kWhite, 0.80f * flash); }

    // ---- starlight: into the rings before, drifting after
    if (draw > 0.02f) for (int i = 0; i < 44; ++i) {
        const float life = 0.48f + 0.22f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 q = Spear(i % 2 ? kRingA : kRingB);
        const float a = rnd(9, n) * 2 * kPi + 1.5f * f, r = mix(400.0f + 480.0f * rnd(10, n), 50.0f, f * f);
        const V2 o{ q.x + std::cos(a) * r, q.y + std::sin(a) * r };
        p.sprite(pRound, o, 9.0f + 18.0f * f, 4.5f + 3.0f * rnd(12, n), a + 0.35f, i % 3 ? kIce : kPale, 0.80f * draw * sm(0.0f, 0.25f, f) * p.inside(o, true));
    }
    for (int i = 0; i < 70; ++i) {                                                                                     // small stars, and what the rings carry with them
        const float g = 2.0f * kPi * rnd(31, i), r = 420.0f + 900.0f * std::sqrt(rnd(32, i)) + 220.0f * rise * (1.0f - std::exp(-after * 2.4f)) + 26.0f * after, s = 3.4f + 3.4f * rnd(33, i);
        const V2 o{ 1330.0f + std::cos(g) * r * 1.2f, 640.0f + std::sin(g) * r * 0.72f + 10.0f * std::sin(t + i) };
        p.sprite(pRound, o, s, s, 0, i % 3 ? kPale : i % 2 ? kIce : kRose, (0.16f * fly + 0.60f * rise * std::exp(-after * 0.7f)) * (0.55f + 0.45f * std::sin(t * (3.0f + 3.0f * rnd(34, i)) + i)) * live * p.inside(o, true));
    }

    // ---- mist along the ground
    const float lit = 0.65f + 0.35f * fly;
    Haze(p, 23, 8, t + 3.0f, 860, 1960, 1470, 1390, 520, 130, 2.6f, kDusk, { 0.10f, 0.15f, 0.38f }, 0.85f * fly * live);
    Haze(w, 31, 9, t, left, right, ground + 20, ground - 190, 720, 160, 2.8f, { kDusk.r * lit, kDusk.g * lit, kDusk.b * lit }, { 0.07f, 0.12f, 0.30f }, 0.76f * sm(0.0f, 0.3f, t) * live, 380.0f * flash);

    // ---- the great bubble that drifts past close before us
    const float f = (t - 0.34f) / 0.62f;
    if (f > 0.0f && f < 1.0f) {
        Pen n = p;
        n.size = 1.0f; n.midx = n.midy = 0.0f; n.ox = bx; n.oy = ds.y * 0.5f;
        const float *m = kPart[pBubble], hx = m[2] * m[6] * 0.5f, hy = m[3] * m[6] * 0.5f, s = mix(1.5f, 3.3f, f), a = sm(0.0f, 0.20f, f) * sm(1.0f, 0.80f, f);
        const V2 o{ mix(1150.0f, -1900.0f, f * (0.55f + 0.45f * f)), mix(620.0f, -330.0f, f) };
        n.sprite(pRound, o, 330 * s, 340 * s, 0, { 0.08f, 0.20f, 0.50f }, 0.34f * a);
        n.part(pBubble, 10, 10, { 0.62f, 0.70f, 0.88f }, 0.74f * a, [&](V2& v, float&, Tint&) {
            const float x = (v.x - m[4] - hx) / hx, y = (v.y - m[5] - hy) / hy, k = 1.0f + 0.035f * std::sin(t * 9.0f + 2.0f * std::atan2(y, x));
            const V2 q = Turn({ x * hx * s * k, y * hy * s * k }, { 0, 0 }, 0.5f * f);
            v = { o.x + q.x, o.y + q.y };
        });
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::anomalith
