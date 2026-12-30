// ui/signature_gaiaranthis.cpp: Sylvestrie Gaiaranthis. In the dark wood a pair of closed wings glimmers over sleeping ground.
// The garden wakes under her, the wings swing open, and vines of her own flowers climb on both sides of her and close over her
// like a bower. She sinks and draws the wings up, light gathers in them from the root to the tips, and she leaps: the wings
// beat down, the light runs out through the bower and every bud on it bursts open. She hangs on slow wingbeats in a whirl of
// blossoms and glowing dust, then goes dark, the light in her wings last.
#include "signature_gaiaranthis.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::gaiaranthis {
namespace {
using namespace pen;
#include "gaiaranthis_parts.inc"

constexpr float kWake = 0.20f;                         // the garden wakes
constexpr float kNear = 0.58f;                         // the light reaches her
constexpr float kOpen = 0.76f;                         // the wings swing open
constexpr float kLeap = 1.86f;                         // she leaps
constexpr float kLeave = 2.82f;                        // and goes
constexpr V2 kMiddle{ 700, 1180 }, kFore{ 930, 1040 }, kHind{ 730, 1035 }, kLegN{ 420, 1230 }, kLegF{ 700, 1270 }, kArmN{ 890, 1230 }, kArmF{ 1010, 1270 }, kTail{ 320, 1290 };
constexpr Tint kWhite{ 1, 1, 1 }, kPink{ 1.0f, 0.56f, 0.86f }, kDust{ 1.0f, 0.90f, 0.62f }, kMoss{ 0.13f, 0.16f, 0.14f }, kDeep{ 0.040f, 0.075f, 0.062f }, kVoid{ 0.010f, 0.010f, 0.016f };

struct Pose {
    float t = 0;
    float rise = 0, sway = 0, pitch = 0, breath = 0;
    float wing[4]{};                                   // how high the wings stand, now and a little earlier each: 1 upright, 0 flat toward us, below 0 beaten down
    float hind = 0, fore = 0;                          // legs: drawn up, or stretched
    float lash = 0;                                    // the tail's stroke
    V2 shake{};
};
V2 Her(V2 p, const Pose& q) {
    const float belly = sm(1150.0f, 1330.0f, p.y) * sm(420.0f, 560.0f, p.x) * sm(900.0f, 760.0f, p.x);
    p.y += 7.0f * q.breath * belly;
    p = Turn(p, kMiddle, q.pitch);
    return { p.x + q.sway + q.shake.x, p.y + q.rise + q.shake.y };
}
// A leg: still at its joint, and turned the more the farther down. The foot gives a little against it.
V2 Leg(V2 p, V2 joint, float turn, const Pose& q) {
    const float d = std::hypot(p.x - joint.x, p.y - joint.y);
    return Her(Turn(p, joint, turn * sm(40.0f, 330.0f, d) - 0.35f * turn * sm(420.0f, 700.0f, d)), q);
}
// The tail runs from her rump down and round under her to its flowers; it swings the more the farther along.
V2 Tail(V2 p, const Pose& q) {
    const float s = 0.5f * cl((p.y - 1300.0f) / 520.0f) * sm(1000.0f, 700.0f, p.x) + 0.5f * cl((p.x - 330.0f) / 1050.0f) + 0.5f * sm(700.0f, 1000.0f, p.x);
    const float way = q.lash * s * s + 0.055f * s * std::sin(q.t * 2.5f - 3.2f * s);
    p = Turn(p, { mix(kTail.x, 520.0f, s), mix(kTail.y, 1500.0f, s) }, way);
    p.y += 13.0f * s * std::sin(q.t * 3.0f - 5.0f * s);
    return Her(p, q);
}
// A wing, hinged along her back. It stands up as painted, comes down toward us, and its tips come after.
V2 Wing(V2 p, const Pose& q, bool hind, bool far_) {
    const V2 at = hind ? kHind : kFore;
    float x = p.x - at.x, y = p.y - at.y;
    const float r = std::hypot(x, y), late = sm(80.0f, 950.0f, r) * 3.0f;
    const int i = std::min((int)late, 2);
    const float up = mix(q.wing[i], q.wing[i + 1], late - i), flat = 1.0f - up;
    if (!far_) { x = x * (1.0f + 0.10f * flat) - 0.10f * y * flat; y = y * up + 0.05f * r * flat; }
    else { x = x * (0.94f - 0.16f * flat) + 0.34f * r * flat + 70.0f; y = y * (0.96f - 0.42f * flat) - 24.0f; }
    const V2 o = Her(at, q), v = Turn({ x, y }, { 0, 0 }, q.pitch + (hind ? -0.10f : 0.02f) * flat);
    return { o.x + v.x, o.y + v.y };
}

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
        o.x += push * (o.x < 1000.0f ? -1.0f : 1.0f);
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

// The way a vine climbs on one side of her (-1 or 1): up from the ground, and in over her head. `deep`: 0 far back, 1 about her, 2 before us.
V2 Bower(float k, float side, int deep, float t) {
    constexpr V2 kFar[] = { { 1280, 1990 }, { 1420, 1620 }, { 1500, 1220 }, { 1400, 800 }, { 1440, 400 }, { 1250, 60 }, { 930, -120 }, { 560, -210 } };
    constexpr V2 kMid[] = { { 1010, 2080 }, { 1190, 1700 }, { 1110, 1300 }, { 1260, 900 }, { 1190, 480 }, { 1080, 120 }, { 800, -120 }, { 430, -190 } };
    constexpr V2 kNear_[] = { { 1640, 2300 }, { 1800, 1850 }, { 1930, 1400 }, { 1840, 950 }, { 1950, 480 }, { 1850, 40 }, { 1600, -260 }, { 1240, -400 } };
    const V2 v = Along(deep == 0 ? kFar : deep == 1 ? kMid : kNear_, 8, k);
    return { 760.0f + side * v.x + 16.0f * k * std::sin(t * 1.5f - k * 4.0f + side), v.y + 10.0f * k * std::sin(t * 1.9f - k * 5.0f) };
}
// Something that grows, set at its root `o`. The side of it that looks to her light `core` is lit, the rest lies in its own shade.
constexpr V2 kGlow{ 800, 860 };
void Grow(const Pen& p, int id, V2 o, float turn, float size, float flat, Tint body, Tint lit, float alpha, float wave) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size, d = std::max(std::hypot(kGlow.x - o.x, kGlow.y - o.y), 1.0f), dx = (kGlow.x - o.x) / d, dy = (kGlow.y - o.y) / d;
    p.part(id, 4, 3, body, alpha, [&](V2& v, float& e, Tint& c) {
        const float x = v.x, y = v.y * flat + 0.00012f * v.x * v.x * wave;
        v = { o.x + x * ca - y * sa, o.y + x * sa + y * ca };
        const float to = ((v.x - o.x) * dx + (v.y - o.y) * dy) / (330.0f * size), k = sm(-0.35f, 0.95f, to);
        c = { cl(body.r + lit.r * k), cl(body.g + lit.g * k), cl(body.b + lit.b * k) };
        e = p.inside(v, true);
    });
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float near_ = t - kNear, open = t - kOpen, hit = t - kLeap, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.20f, 0.66f, out);
    const float come = sm(-0.10f, 0.10f, near_), burst = sm(-0.06f, 0.08f, open), blow = sm(-0.05f, 0.05f, open) * std::exp(-std::max(open, 0.0f) * 3.2f);
    const float flash = sm(-0.02f, 0.03f, hit) * std::exp(-after * 5.0f), blast = sm(-0.04f, 0.06f, hit) * std::exp(-after * 2.2f), draw = sm(0.46f, 0.98f, open) * (1.0f - sm(-0.06f, 0.03f, hit)), up_ = sm(-0.07f, 0.10f, hit);

    Pose q;
    q.t = t;
    const auto wing = [&](float s) {                                                                                        // one stroke as they open, up high while she gathers, the great stroke, then slow beats
        const float a = s - kOpen, h = s - kLeap, hold = sm(0.22f, 0.50f, h) * (1.0f - sm(0.0f, 0.4f, s - kLeave));
        return 1.0f - 0.78f * sm(-0.05f, 0.12f, a) * (1.0f - sm(0.16f, 0.46f, a)) - 0.10f * sm(0.1f, 0.4f, a) + 0.14f * sm(0.46f, 1.0f, a) * (1.0f - sm(-0.08f, 0.0f, h)) - 1.02f * sm(-0.05f, 0.11f, h) * (1.0f - sm(0.16f, 0.50f, h)) - hold * (0.22f - 0.24f * std::cos((h - 0.50f) * 7.4f)) + 0.03f * std::sin(s * 2.4f);
    };
    for (int i = 0; i < 4; ++i) q.wing[i] = wing(t - 0.034f * i);
    q.breath = 0.6f * std::sin(t * 2.5f) + 1.4f * draw;
    q.rise = 50.0f * (1.0f - burst) - 56.0f * std::sin(kPi * cl((open + 0.02f) / 0.5f)) + 96.0f * draw - 150.0f * sm(-0.03f, 0.15f, hit) * (1.0f - 0.55f * sm(0.18f, 0.6f, hit)) + 24.0f * sm(0.25f, 0.6f, hit) * std::sin((hit - 0.3f) * 7.4f) + 6.0f * std::sin(t * 2.0f) - 60.0f * sm(0.0f, 1.0f, out);
    q.sway = -30.0f * draw + 36.0f * up_ * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + 5.0f * std::sin(t * 1.5f);
    q.pitch = deg(3.0f) * (1.0f - burst) - deg(3.0f) * std::sin(kPi * cl(open / 0.5f)) + deg(5.0f) * draw - deg(13.0f) * up_ * (1.0f - 0.42f * sm(0.15f, 0.9f, hit)) + deg(0.8f) * std::sin(t * 1.7f);
    q.hind = deg(-9.0f) * draw + deg(17.0f) * up_ * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(5.0f) * std::sin(kPi * cl(open / 0.6f)) + deg(2.5f) * std::sin(t * 2.3f);
    q.fore = deg(12.0f) * draw - deg(34.0f) * up_ * (1.0f - 0.35f * sm(0.15f, 0.9f, hit)) - deg(8.0f) * std::sin(kPi * cl(open / 0.6f)) + deg(3.0f) * std::sin(t * 2.6f + 0.8f);
    q.lash = deg(16.0f) * draw - deg(26.0f) * sm(-0.04f, 0.16f, hit) * std::exp(-after * 2.4f) * std::cos(after * 7.0f) - deg(8.0f) * blow;
    { const float s = 3.0f * blow * blow + 9.0f * flash * flash; q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) }; }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.385f + 0.020f * sm(0.0f, 0.6f, t) + 0.022f * come + 0.008f * blow - 0.014f * draw + 0.040f * sm(-0.08f, 0.07f, hit) + 0.014f * flash + 0.010f * sm(0.0f, 0.95f, hit) - 0.02f * sm(0.0f, 1.0f, out);
    p.midx = 760.0f; p.midy = 955.0f;
    p.ox = bx; p.oy = ds.y * 0.530f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float wide = p.size * p.u, ground = p.below(), top = p.above(), left = p.midx - bx / wide, right = p.midx + (ds.x - bx) / wide, live = 1.0f - black, unit = 0.44f / p.size;
    const float air = (0.10f * sm(0.05f, 0.6f, t) + 0.42f * come + 0.14f * blow - 0.14f * draw + 0.34f * sm(-0.02f, 0.10f, hit) + 0.14f * blast) * live, wake = sm(kWake, kWake + 0.6f, t), spring = sm(-0.02f, 0.18f, hit);

    // ---- the air of the wood behind her
    Air(p, pRound, { 760, 900 }, 2500 * unit, 1700 * unit, { 0.05f, 0.12f, 0.10f }, 0.95f * cl(air * 1.6f));
    Air(p, pRound, { 700, 640 }, 1250 * unit, 950 * unit, { 0.46f, 0.20f, 0.42f }, 0.62f * air);
    Air(p, pRound, { 1200, 500 }, 1500 * unit, 1150 * unit, { 0.16f, 0.44f, 0.40f }, (0.22f * come + 0.26f * spring) * live);                       // the teal light of her sky
    for (int i = 0; i < 8; ++i) {                                                                                          // light comes down through the crowns
        const float x = mix(-900.0f, 2700.0f, (i + 0.5f * rnd(101, i) + 0.25f) / 8.0f), slow = 0.6f + 0.4f * std::sin(t * (1.1f + 0.7f * rnd(102, i)) + i * 2.0f), tilt = 0.14f + (x - 760.0f) * -0.00010f, w = (230.0f + 240.0f * rnd(103, i)) * (0.8f + 0.4f * spring), ca = std::cos(tilt), sa = std::sin(tilt);
        p.part(pBeam, 2, 4, i % 3 ? Tint{ 0.66f, 1.0f, 0.86f } : Tint{ 1.0f, 0.80f, 0.90f }, (0.08f * burst + 0.24f * spring + 0.12f * blast) * slow * live, [&](V2& v, float& e, Tint&) { const float vx = (v.x - 80.0f) / 80.0f * w, vy = v.y / 300.0f * 2600.0f; v = { x + vx * ca - vy * sa, top - 160.0f + vx * sa + vy * ca }; e = p.inside(v, false); });
    }
    Haze(p, 5, 9, t * 0.8f, left, right, top + 200, 1400, 950 * unit, 300 * unit, 3.2f, kDeep, mix({ 0.14f, 0.20f, 0.18f }, { 0.34f, 0.26f, 0.36f }, 0.6f * spring), 0.98f * cl(0.30f + 1.1f * air) * live, 300.0f * blow + 420.0f * blast, true);
    if (hit > -0.02f) p.sprite(pRays, { 820, 760 }, 2300, 2300, 0.09f * t, kPink, (0.30f * flash + 0.08f * spring) * live);

    // ---- her bower: vines of her own flowers climb on both sides of her, far back in the haze, about her and dark before us. Her
    // glow lights them and falls off with the distance; with the leap a wave of light opens the buds
    const float him_ = sm(0.1f, 0.4f, t) * (1.0f - sm(0.36f, 0.78f, out)), gone = 1.0f - sm(0.12f, 0.70f, out), glow_ = (0.30f * come + 0.18f * burst - 0.14f * draw + 0.52f * spring) * live;
    const auto falloff = [&](V2 o) { const float d = std::hypot(o.x - kGlow.x, (o.y - kGlow.y) * 1.05f), r = hit > 0.0f ? std::exp(-std::pow((d - after * 4200.0f) / 420.0f, 2.0f)) * std::exp(-hit * 1.6f) * live : 0.0f; return glow_ * std::exp(-std::pow(d / 1420.0f, 2.0f)) * 1.35f + 0.34f * r; };
    const auto vines = [&](int deep) {
        for (int v = 0; v < 2; ++v) {
            const float side = v ? 1.0f : -1.0f, start = kOpen - 0.10f + (deep == 1 ? 0.0f : 0.12f) + 0.05f * v, grow = sm(start, start + 0.85f, t), size = deep == 0 ? 0.56f : deep == 1 ? 0.90f : 1.50f, dim = deep == 0 ? 0.62f : deep == 1 ? 1.0f : 0.42f;
            if (grow <= 0.01f) continue;
            const Tint shade_ = deep == 0 ? Tint{ 0.085f, 0.170f, 0.180f } : deep == 1 ? Tint{ 0.075f, 0.120f, 0.115f } : Tint{ 0.030f, 0.052f, 0.055f }, air_ = deep == 0 ? Tint{ 0.70f, 0.95f, 1.0f } : Tint{ 1.0f, 0.96f, 0.94f };
            const float see = (0.35f + 0.65f * cl(air * 1.5f)) * live;
            constexpr int N = 34;
            V2 w[N];
            for (int j = 0; j < N; ++j) w[j] = Bower(grow * j / (N - 1.0f), side, deep, t);
            Strip(p, pVine, w, N, gone * (deep == 0 ? 0.7f : 1.0f), [&](float k, float& wd, float& e) { wd = 40.0f * size * (1.0f - 0.72f * k * grow) * sm(1.0f, 0.90f, k); (void)e; const float l = falloff(Along(w, N, k)) * dim * 0.75f; return Tint{ cl(shade_.r * see + l * air_.r), cl(shade_.g * see + l * air_.g), cl(shade_.b * see + l * air_.b) }; });
            const int count = deep == 2 ? 15 : 24;
            for (int j = 0; j < count; ++j) {
                const int n = 700 + deep * 200 + v * 40 + j;
                const float k = (j + 0.8f * rnd(111, n)) / count, g = sm(k, k + 0.16f, grow * 1.18f);
                if (g <= 0.01f) continue;
                const V2 o = Bower(k, side, deep, t), z = Bower(k + 0.02f, side, deep, t);
                const float sd = j & 1 ? 1.0f : -1.0f, dir = std::atan2(z.y - o.y, z.x - o.x) + sd * (0.35f + 0.85f * rnd(112, n)) + 0.06f * std::sin(t * 2.2f + n) + 0.09f * (blow + blast) * std::sin(t * 13.0f + n), s = size * g * (0.42f + 0.52f * rnd(113, n)) * (1.0f - 0.30f * k), l = falloff(o) * dim * (0.75f + 0.4f * rnd(114, n));
                const bool flowers = rnd(119, n) < 0.24f;
                Grow(p, deep == 1 ? (flowers ? pSpray : pLeaves) : flowers ? pSpraySoft : pLeavesSoft, o, dir, s, sd * (0.55f + 0.45f * rnd(120, n)), { shade_.r * see + 0.22f * l * air_.r, shade_.g * see + 0.24f * l * air_.g, shade_.b * see + 0.24f * l * air_.b }, { 0.95f * l * air_.r, 0.95f * l * air_.g, 0.90f * l * air_.b }, gone * (deep == 0 ? 0.88f : 1.0f), std::sin(t * 2.6f + n));
                for (int b = 0; b < (deep == 0 ? 1 : deep == 1 ? 2 : 0); ++b) {                                                             // the buds: they burst open as the light reaches them
                    const int m = n * 5 + b;
                    if (rnd(121, m) > (deep == 2 ? 0.35f : 0.74f)) continue;
                    const float at = 0.03f + std::hypot(o.x - kGlow.x, o.y - kGlow.y) / 4200.0f + 0.07f * rnd(115, m), x = hit - at, op = sm(0.0f, 0.15f, x) * (1.0f + 0.28f * std::sin(kPi * cl(x / 0.30f)));
                    if (op <= 0.01f) continue;
                    const float far_ = (110.0f + 330.0f * rnd(116, m)) * s, a = dir + 0.8f * (rnd(117, m) - 0.5f), big = size * (0.32f + 0.72f * rnd(118, m) * rnd(122, m) + 0.14f * rnd(123, m)), pale = 0.65f + 0.35f * rnd(124, m);
                    const V2 c{ o.x + std::cos(a) * far_, o.y + std::sin(a) * far_ };
                    const float lb = falloff(c) * dim * 1.50f + 0.10f * dim, pop = std::sin(kPi * cl(x / 0.34f));
                    p.sprite(pRound, c, 210.0f * big, 210.0f * big, 0, kPink, (0.05f * spring + 0.26f * pop) * dim * gone * p.inside(c, true) * live);
                    Grow(p, deep == 1 ? (m & 1 ? pBloom0 : pBloom1) : pBloomSoft, c, 6.3f * rnd(125, m) + 0.10f * std::sin(t * 2.0f + m), op * big, 0.50f + 0.50f * rnd(126, m), { cl((shade_.r + 0.62f * lb) * air_.r), cl((shade_.g * 0.8f + 0.62f * lb * pale) * air_.g), cl((shade_.b + 0.64f * lb) * air_.b) }, { 0.42f * lb, 0.40f * lb, 0.42f * lb }, gone, 0.0f);
                }
            }
        }
    };
    vines(0);
    Haze(p, 19, 9, t * 0.9f + 1.0f, left, right, top + 150, 1750, 950 * unit, 270 * unit, 3.0f, kDeep, mix(kMoss, { 0.36f, 0.30f, 0.38f }, 0.55f * spring), 0.62f * cl(0.25f + air) * live, 340.0f * blast, true);       // haze between the far ones and hers
    vines(1);

    // ---- the ground under her: leaves and a few flowers in shade, lit only where her glow falls; it is lost in mist toward the back and the sides
    const auto garden = [&](int from, int to) {
        for (int r = from; r < to; ++r) for (int i = 0; i < 17; ++i) {
            const int n = 2000 + r * 40 + i;
            const float big = 0.40f + 0.10f * r, x = 760.0f + (i - 8 + (r & 1 ? 0.5f : 0.0f) + 0.8f * (rnd(121, n) - 0.5f)) * 235.0f * (0.85f + 0.07f * r), y = (r == 4 ? 2150.0f : 1845.0f + 60.0f * r) + 80.0f * (rnd(122, n) - 0.5f) + 0.000024f * (x - 760.0f) * (x - 760.0f), d = std::fabs(x - 760.0f), wait = kWake + 0.06f + d / 2600.0f + 0.10f * rnd(123, n);
            const float g = sm(wait, wait + 0.30f, t) * (1.0f + 0.16f * std::sin(kPi * cl((t - wait) / 0.5f))), in = gone * sm(1750.0f, 900.0f, d + 260.0f * rnd(127, n));
            if (g <= 0.01f || in <= 0.01f || rnd(126, n) < 0.18f) continue;
            const V2 o{ x, y };
            const bool soft_ = r == 0 || r == 4, flowers = rnd(128, n) < 0.30f;
            const float l = ((0.16f * wake + 0.26f * wake * std::exp(-d / 420.0f) - 0.05f * draw + 0.30f * spring) * std::exp(-std::pow(d / 900.0f, 2.0f)) * (r == 4 ? 0.30f : 0.55f + 0.15f * r) + 0.4f * falloff(o)) * live, dark = (0.05f + 0.012f * r) * (0.4f + 0.6f * wake) * live;
            for (int k = 0; k < 2; ++k) Grow(p, soft_ ? (flowers ? pSpraySoft : pLeavesSoft) : flowers ? pSpray : pLeaves, o, (k ? -0.62f : -2.52f) + 0.7f * (rnd(125, n + k) - 0.5f) + 0.05f * std::sin(t * 2.0f + n) + 0.14f * (blow + blast) * (x > 760.0f ? 1.0f : -1.0f), big * g * (0.62f + 0.66f * rnd(124, n + k)) * (r == 4 ? 1.1f : 1.0f), k ? 0.85f : -0.85f, { dark + 0.16f * l, dark * 1.5f + 0.22f * l, dark * 1.45f + 0.20f * l }, { 0.62f * l, 0.72f * l, 0.62f * l }, in, 0.0f);
        }
    };
    Air(p, pRound, { 760, 1900 }, mix(300.0f, 1700.0f, wake) * unit, mix(80.0f, 380.0f, wake) * unit, { 0.92f, 0.46f, 0.66f }, (0.34f * wake - 0.10f * draw + 0.22f * spring) * live);
    garden(0, 2);
    Haze(p, 13, 8, t * 1.1f, left, right, 1660, 1880, 900 * unit, 130 * unit, 2.6f, kDeep, mix(kMoss, { 0.40f, 0.30f, 0.38f }, 0.3f + 0.4f * spring), 0.80f * cl(0.3f + air) * live, 240.0f * blast);
    garden(2, 4);
    p.sprite(pRound, { 700, 1985 }, 1150, 210, 0, kVoid, 0.72f * him_ * (1.0f - 0.35f * sm(0.0f, 0.2f, hit)));                                              // her shadow on it
    p.sprite(pRound, { 660, 1975 }, 420, 90, 0, kVoid, 0.60f * him_ * (1.0f - 0.45f * sm(0.0f, 0.2f, hit)));

    // ---- the light on her, and the light in her wings: it swells from their roots to the tips
    const float seen = 0.05f + 0.05f * sm(0.1f, 0.5f, t) + 0.60f * come + 0.12f * blow - 0.22f * draw + 0.26f * sm(-0.02f, 0.08f, hit), him = 1.0f - sm(0.36f, 0.78f, out), wings = 1.0f - sm(0.56f, 0.94f, out);
    const float glimmer = sm(0.05f, 0.25f, t) * (0.34f + 0.10f * std::sin(t * 6.0f)) * (1.0f - come), fill = sm(0.50f, 1.05f, open), wave = after * 4200.0f;
    const auto run = [&](V2 at) { const float d = std::hypot(at.x - 850.0f, at.y - 1000.0f); return hit > 0.0f ? std::exp(-std::pow((d - wave) / 460.0f, 2.0f)) * std::exp(-hit * 1.7f) : 0.0f; };
    const auto shade = [&](V2 at) {
        const float k = seen * (1.0f - 0.22f * sm(1400.0f, 1950.0f, at.y)), r = run(at), glow = 0.16f * draw * std::exp(-std::hypot(at.x - 850.0f, at.y - 980.0f) / 420.0f);
        const float foot = (0.24f * wake - 0.06f * draw + 0.10f * spring) * sm(1150.0f, 2000.0f, at.y), sky = (0.10f * come + 0.16f * spring) * sm(1250.0f, 300.0f, at.y);     // rose light from the garden, teal from above
        return Tint{ cl((k * 1.0f + 0.40f * r + glow + foot + 0.7f * sky) * live), cl((k * 0.98f + 0.32f * r + 0.7f * glow + 0.66f * foot + sky) * live), cl((k * 1.0f + 0.36f * r + 0.9f * glow + 0.84f * foot + 0.95f * sky) * live) };
    };
    const auto lit = [&](V2 at, bool hind) {
        const V2 o = hind ? kHind : kFore;
        const float d = std::hypot(at.x - o.x, at.y - o.y) / 1050.0f, in = draw * sm(d - 0.10f, d + 0.25f, 1.25f * fill), last = 0.30f * sm(0.1f, 0.4f, out), r = run(at);
        const float k = seen * live + glimmer * (1.0f - 0.4f * d) + 0.50f * in + 0.24f * sm(-0.02f, 0.08f, hit) * live + 0.5f * r * live + last;
        return Tint{ cl(k), cl(k * 0.96f), cl(k) };
    };
    const auto piece = [&](int id, int nx, int ny, float dark, float a, auto&& move, auto&& tint) {
        p.part(id, nx, ny, kWhite, a, [&](V2& o, float& e, Tint& c) { c = tint(o); c = { c.r * dark, c.g * dark, c.b * dark }; o = move(o); e = p.inside(o, true); });
    };
    const auto pair = [&](bool far_, float dark) {
        piece(pHind, 14, 12, dark, wings, [&](V2 o) { return Wing(o, q, true, far_); }, [&](V2 o) { return lit(o, true); });
        piece(pFore, 12, 16, dark, wings, [&](V2 o) { return Wing(o, q, false, far_); }, [&](V2 o) { return lit(o, false); });
    };
    p.sprite(pRound, Her({ 760, 720 }, q), 1700, 1500, 0, kPink, (0.20f * glimmer + 0.26f * draw * fill + 0.20f * flash + 0.16f * come + 0.14f * spring) * (1.0f - out));
    pair(true, 0.50f);
    Haze(p, 23, 4, t + 3.0f, left + 200, right - 200, 1500, 800, 900 * unit, 240 * unit, 3.0f, kDeep, kMoss, 0.32f * air, 260.0f * blow, true);
    piece(pTail, 26, 14, 1.0f, him, [&](V2 o) { return Tail(o, q); }, shade);
    piece(pLegF, 5, 12, 0.90f, him, [&](V2 o) { return Leg(o, kLegF, 0.8f * q.hind - deg(2.0f) * std::sin(t * 2.0f), q); }, shade);
    piece(pArmF, 5, 7, 0.90f, him, [&](V2 o) { return Leg(o, kArmF, 0.75f * q.fore + deg(2.0f) * std::sin(t * 2.2f), q); }, shade);
    piece(pFlw, 10, 10, 1.0f, him, [&](V2 o) {                                                                              // the flowers on her head nod
        const float h = sm(680.0f, 260.0f, o.y);
        return Her({ o.x + h * h * (14.0f * std::sin(t * 2.4f + o.x * 0.004f) - 34.0f * up_ * std::exp(-after * 3.0f) * std::cos(after * 9.0f) + 22.0f * draw), o.y }, q);
    }, shade);
    piece(pBody, 18, 18, 1.0f, him, [&](V2 o) { return Her(o, q); }, shade);
    {                                                                                                                      // her eye
        const V2 e = Her({ 1378, 853 }, q);
        const float stare = (0.25f * come + 0.45f * draw + 0.5f * flash) * him * live;
        p.sprite(pRound, e, 30, 30, 0, { 0.86f, 1.0f, 0.50f }, 0.55f * stare);
    }
    piece(pWhisk, 12, 10, 1.0f, him, [&](V2 o) {
        const float h = sm(1180.0f, 900.0f, o.x);
        return Her({ o.x + 6.0f * h * std::sin(t * 2.2f), o.y + h * (13.0f * std::sin(t * 2.7f + o.y * 0.012f) + 26.0f * up_ * std::exp(-after * 3.0f) - 16.0f * draw) }, q);
    }, shade);
    piece(pLegN, 9, 18, 1.0f, him, [&](V2 o) { return Leg(o, kLegN, q.hind, q); }, shade);
    piece(pArmN, 5, 7, 1.0f, him, [&](V2 o) { return Leg(o, kArmN, q.fore, q); }, shade);
    pair(false, 1.0f);

    // ---- the dust of her wings: a little falls all the while; it is drawn in, and blown out with the leap
    for (int i = 0; i < 100; ++i) {
        const float life = 1.1f + 0.8f * rnd(81, i), ph = t / life + rnd(82, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ 720.0f + (rnd(83, n) - 0.5f) * 1900.0f + 40.0f * std::sin(t * 2.0f + n), mix(200.0f, 1500.0f, rnd(84, n)) + 220.0f * f };
        const float s = 5.0f + 6.0f * rnd(85, n);
        p.sprite(pRound, o, s, s, 0, i % 3 ? kDust : kPink, 0.62f * cl(0.2f + air * 1.4f) * live * std::sin(kPi * f) * p.inside(o, true));
    }
    if (draw > 0.02f) for (int i = 0; i < 34; ++i) {
        const float life = 0.46f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 at = Her({ 850, 1000 }, q);
        const float a = rnd(9, n) * 2 * kPi + 1.9f * f, r = mix(620.0f + 520.0f * rnd(10, n), 90.0f, f * f), s = 6.0f + 6.0f * rnd(11, n);
        const V2 o{ at.x + std::cos(a) * r, at.y + std::sin(a) * r * 0.85f };
        p.sprite(pRound, o, s * 2.4f, s * 0.8f, a + 1.2f, i % 2 ? kDust : kPink, 0.75f * draw * sm(0.0f, 0.25f, f) * sm(1.0f, 0.8f, f) * p.inside(o, true));
    }
    if (hit > -0.02f) {
        for (int i = 0; i < 70; ++i) {
            const float a = rnd(31, i) * 2 * kPi, go = (0.5f + 0.9f * rnd(32, i)) * (1.0f - std::exp(-after * 3.2f)), s = (6.0f + 9.0f * rnd(34, i)) * (1.0f + 1.5f * go);
            const V2 o{ 820.0f + std::cos(a) * (260.0f + 1150.0f * go), 900.0f + std::sin(a) * (220.0f + 820.0f * go) + 260.0f * after * after };
            p.sprite(pRound, o, s, s, 0, i % 3 ? kDust : kPink, 0.80f * sm(0.0f, 0.05f, hit) * (1.0f - sm(0.35f + 0.4f * rnd(33, i), 1.0f, hit)) * p.inside(o, true) * live);
        }
        const V2 face = Her({ 1330, 840 }, q);                                                                              // none over her face
        for (int i = 0; i < 58; ++i) {                                                                                      // single petals on the air, far off, about her and near, each lit by her glow
            const int z = i % 7 == 0 ? 2 : i % 3 == 0 ? 0 : 1;
            const float x = std::max(hit - 0.16f * rnd(71, i), 0.0f), wide_ = rnd(73, i), a = i * 2.4f + 1.5f * (1.0f - std::exp(-x * 2.6f)) + x * (0.7f + 0.5f * rnd(76, i)), r = (460.0f + 1350.0f * wide_) * (1.0f - std::exp(-x * 4.0f)), s = (z == 0 ? 0.48f : z == 1 ? 0.80f : 1.45f) * (0.65f + 0.70f * rnd(72, i));
            const V2 o{ 780.0f + std::cos(a) * r, 1050.0f - 1050.0f * (rnd(75, i) - 0.30f) + std::sin(a) * r * 0.26f + 150.0f * x * x + 60.0f * x + 22.0f * std::sin(x * 6.0f + i) };
            const float flip = std::cos(x * (4.0f + 4.0f * rnd(77, i)) + i * 1.7f), l = (0.16f + 1.45f * falloff(o)) * (z == 2 ? 0.55f : z == 0 ? 0.70f : 0.95f) * (0.72f + 0.28f * std::fabs(flip));
            Set(p, z == 1 ? (i & 1 ? pPetal0 : pPetal1) : i & 1 ? pPetalSoft0 : pPetalSoft1, o, x * (1.5f + 2.0f * rnd(74, i)) * (i & 1 ? 1.0f : -1.0f) + i, s, { cl(l), cl(l * 0.94f), cl(l * 0.97f) }, (z == 1 ? 0.95f : 0.80f) * sm(230.0f, 400.0f, std::hypot(o.x - face.x, o.y - face.y)) * sm(0.0f, 0.10f, x) * p.inside(o, true) * live * gone, 2, 2, [&](V2 v) { return V2{ v.x, v.y * (0.22f + 0.78f * std::fabs(flip)) + 0.004f * v.x * v.x * flip }; });
        }
    }
    vines(2);
    Air(p, pRound, { 800, 880 }, 1750 * unit, 1350 * unit, { 0.72f, 0.46f, 0.62f }, (0.025f * come + 0.055f * spring + 0.06f * blast) * live);                       // one light over all of it
    if (hit > -0.02f) p.sprite(pRound, { 820, 900 }, 1500, 1300, 0, { 1.0f, 0.80f, 0.86f }, 0.30f * flash * flash * live);

    Haze(p, 17, 7, t * 1.2f, left, right, 1560, 2000, 950 * unit, 160 * unit, 2.8f, kMoss, mix({ 0.30f, 0.34f, 0.32f }, { 0.60f, 0.42f, 0.54f }, spring), 0.36f * cl(air * 1.2f) * live, 300.0f * blast);       // lit mist over the flowers
    garden(4, 5);

    // ---- mist under her, thrown aside by the wings
    const float bright = 0.40f + 0.60f * cl(air * 1.2f);
    Haze(p, 31, 9, t, left, right, ground + 30, ground - 170, 900 * unit, 130 * unit, 2.8f, { kDeep.r * bright * 1.4f, kDeep.g * bright * 1.7f, kDeep.b * bright * 1.5f }, { 0.18f * bright, 0.25f * bright, 0.20f * bright }, 0.85f * sm(0.0f, 0.3f, t) * live, 320.0f * blow + 420.0f * blast);
    if (out > 0.0f) {
        Haze(p, 57, 10, t * 1.3f, left + 200, right - 200, ground - 100, top + 300, 900 * unit, 360 * unit, 1.6f, kDeep, { 0.13f, 0.11f, 0.16f }, 0.60f * sm(0.0f, 0.5f, out) * (1.0f - 0.7f * black), 0.0f, true);
        for (int i = 0; i < 40; ++i) {                                                                                      // what is left of her: dust that rises
            const V2 o{ 720.0f + (rnd(94, i) - 0.5f) * 1500.0f + 50.0f * std::sin(t * 4.0f + i), mix(1500.0f, 300.0f, rnd(95, i)) - 420.0f * out * (0.5f + rnd(96, i)) };
            p.sprite(pRound, o, 9, 9, 0, i % 3 ? kDust : kPink, 0.8f * sm(0.05f, 0.35f, out) * (1.0f - sm(0.55f + 0.2f * rnd(97, i), 0.95f, out)) * p.inside(o, true));
        }
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::gaiaranthis
