// ui/signature_akumanohinoo.cpp: Kijin, Akumanohinoo. Far off in the dark a horn glows like a coal. He comes near with his
// sleeves thrown open, dark red and violet mist rolling off him, flame licking at horn and claw. He draws the claw back,
// low, and all of it runs into his palm: flame, mist, the light, his cloth after it. For a breath nothing moves. Then he
// thrusts the claw at us and it breaks loose, one heavy wave of flame and mist past us. The mist takes him, the horn last.
#include "signature_akumanohinoo.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::akumanohinoo {
namespace {
using namespace pen;
#include "akumanohinoo_parts.inc"

constexpr float kRise = 0.94f;                         // he is near
constexpr float kStrike = 1.94f;                       // the claw is thrust out
constexpr float kLeave = 2.84f;                        // the mist closes
constexpr V2 kHip{ 960, 1080 }, kTail{ 800, 640 }, kLeft{ 720, 860 }, kRight{ 1120, 690 }, kElbow{ 1150, 790 }, kPalm{ 1312, 850 }, kEye{ 893, 531 };
constexpr Tint kWhite{ 1, 1, 1 }, kEmber{ 1.0f, 0.36f, 0.09f }, kHot{ 1.0f, 0.93f, 0.76f }, kClaw{ 0.86f, 0.12f, 0.72f }, kBlood{ 0.60f, 0.07f, 0.09f }, kViolet{ 0.36f, 0.09f, 0.52f }, kDusk{ 0.27f, 0.075f, 0.05f }, kVoid{ 0.026f, 0.011f, 0.008f };

struct Pose {
    float t = 0;
    float crouch = 0, lean = 0, sway = 0, breath = 0;
    float open[2]{}, open_[2]{};                       // sleeves: 0 let down, 1 as painted, thrown open; `_`: a moment ago, for their ends
    float wind = 0;                                    // how hard it blows
    float claw = 0, reach = 0;                         // turned from the painted pose; how far thrust at us
    float tail = 0;
    float drag = 0;                                    // how hard the claw draws his cloth to it
    V2 shake{};
};

// All above his foot: he stands, sinks and leans. His skirt and the ends of his sashes hang on the wind.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float up = sm(1720.0f, 1120.0f, at.y), leg = std::hypot((at.x - 1250.0f) * 0.9f, std::max(1610.0f - at.y, 0.0f) * 0.8f), foot = at.y > 1640.0f && at.x > 1180.0f ? 0.0f : sm(40.0f, 260.0f, leg);
    const float skirt = sm(1060.0f, 1480.0f, at.y) * foot, w = 0.55f + 0.45f * q.wind;
    p.x += skirt * w * (17.0f * std::sin(q.t * 3.1f - at.y * 0.0085f + at.x * 0.0052f) + 6.0f * std::sin(q.t * 5.3f - at.y * 0.015f + at.x * 0.009f)) - skirt * 24.0f * q.wind * (at.x < 1000.0f ? 1.0f : -0.4f);
    p.y += skirt * w * 9.0f * std::sin(q.t * 2.7f + at.x * 0.011f) - skirt * 10.0f * q.wind;
    const float left = sm(640.0f, 400.0f, at.x) * sm(1120.0f, 1210.0f, at.y), right = sm(1210.0f, 1600.0f, at.x) * sm(840.0f, 900.0f, at.y) * sm(1120.0f, 1050.0f, at.y);
    p.y += left * w * 26.0f * std::sin(q.t * 3.6f + at.x * 0.012f) - left * 34.0f * q.wind + right * w * 34.0f * std::sin(q.t * 4.0f - at.x * 0.010f) - right * 46.0f * q.wind;
    p.x += left * 9.0f * std::sin(q.t * 2.9f + 1.0f) + right * 10.0f * std::sin(q.t * 3.1f);
    const float pull = q.drag * std::max(skirt * 0.10f, std::max(left * 0.12f, right * 0.10f));
    p.x += (kPalm.x - 60.0f - p.x) * pull; p.y += (kPalm.y + 60.0f - p.y) * pull;
    p.y -= 4.0f * q.breath * sm(1100.0f, 760.0f, at.y);
    p = Turn(p, kHip, q.lean * sm(1420.0f, 940.0f, at.y));
    p.x += q.sway * up; p.y += q.crouch * up;
    return { p.x + q.shake.x, p.y + q.shake.y };
}
V2 Held(V2 p, V2 root, float turn, const Pose& q) {
    const V2 o = Him(root, q);
    p = Turn(p, root, turn + q.lean);
    return { o.x + p.x - root.x, o.y + p.y - root.y };
}
// A sleeve: it turns about the shoulder, its end comes after, and waves run out along it.
V2 Sleeve(V2 p, const Pose& q, int i) {
    const V2 r = i ? kRight : kLeft;
    const float d = std::hypot(p.x - r.x, p.y - r.y), far_ = sm(60.0f, 640.0f, d), late = sm(160.0f, 620.0f, d), shut = 1.0f - mix(q.open[i], q.open_[i], late), way = i ? 1.0f : -1.0f, w = 0.5f + 0.6f * q.wind;
    const float wave = far_ * w * (deg(5.0f) * std::sin(q.t * 4.2f - d * 0.0088f + i * 1.4f) + deg(2.2f) * std::sin(q.t * 7.1f - d * 0.017f + i));
    p = Turn(p, r, (i ? deg(74.0f) : deg(-30.0f)) * shut * (0.55f + 0.45f * far_) + wave - way * deg(5.0f) * q.wind * far_);
    const float k = 1.0f - 0.24f * shut * far_, pull = 0.17f * q.drag * far_ * far_;
    p.x += (kPalm.x - p.x) * pull; p.y += (kPalm.y - p.y) * pull;
    return Held({ r.x + (p.x - r.x) * k, r.y + (p.y - r.y) * k }, r, 0.0f, q);
}
V2 Tail(V2 p, const Pose& q) {
    const float d = std::hypot(p.x - kTail.x, p.y - kTail.y), f = sm(40.0f, 640.0f, d);
    return Held(Turn(p, kTail, f * (q.tail + deg(5.5f) * std::sin(q.t * 2.5f - f * 2.2f) + deg(2.4f) * std::sin(q.t * 4.3f - f * 4.0f))), kTail, 0.0f, q);
}
V2 Claw(V2 p, const Pose& q) {
    const float d = std::hypot(p.x - kElbow.x, p.y - kElbow.y), big = 1.0f + 0.62f * q.reach * sm(20.0f, 190.0f, d), k = 1.0f + 0.20f * q.reach * sm(0.0f, 160.0f, d);
    p = { kPalm.x + (p.x - kPalm.x) * big, kPalm.y + (p.y - kPalm.y) * big };
    p = { kElbow.x + (p.x - kElbow.x) * k, kElbow.y + (p.y - kElbow.y) * k };
    return Held(p, kElbow, q.claw, q);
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
        o.x += push * (o.x < p.midx ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
}
// Small soft sparks that rise round `o`.
void Sparks(const Pen& p, int seed, int count, float t, V2 o, float wide, float tall, float rise, Tint c, Tint hot, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float life = mix(1.1f, 2.2f, rnd(seed, i)), ph = t / life + rnd(seed + 1, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 v{ o.x + (rnd(seed + 2, n) * 2.0f - 1.0f) * wide + 50.0f * std::sin(t * 1.7f + i), o.y + (rnd(seed + 3, n) - 0.5f) * tall - rise * f };
        const float r = mix(3.5f, 7.5f, rnd(seed + 4, n)) * (1.0f - 0.5f * f) * 0.52f / p.size, e = alpha * std::sin(kPi * std::pow(f, 0.6f)) * (0.7f + 0.3f * std::sin(t * 11.0f + i * 2.0f)) * p.inside(v, true);
        p.sprite(pRound, v, r * 3.4f, r * 3.4f, 0, c, 0.50f * e);
        p.sprite(pRound, v, r, r, 0, hot, 0.90f * e);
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
// A tongue of flame standing on `o`: it grows, thins and is gone, and the next one is another shape.
void Lick(const Pen& p, int seed, float t, V2 o, float turn, float wide, float tall, float alpha) {
    if (alpha <= 0.01f) return;
    for (int i = 0; i < 2; ++i) {
        const float ph = t / 0.46f + rnd(seed, 3) + 0.5f * i, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 7 + seed * 13 + i, id = pLick0 + (int)(rnd(n, 1) * 2.99f);
        const float *m = kPart[id], w = wide * (0.8f + 0.4f * rnd(n, 2)) * (1.0f - 0.35f * f), h = tall * (0.45f + 0.75f * f) * (0.8f + 0.4f * rnd(n, 4)), way = rnd(n, 5) < 0.5f ? -1.0f : 1.0f, ca = std::cos(turn), sa = std::sin(turn);
        p.part(id, 3, 7, kWhite, alpha * std::pow(std::sin(kPi * std::pow(f, 0.7f)), 0.8f), [&](V2& v, float& e, Tint&) {
            const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * way, k = 1.0f - (v.y - m[5]) / (m[3] * m[6]);
            const float a = x * w + 0.55f * w * std::pow(k, 1.4f) * std::sin(t * 9.0f - k * 3.2f + seed), b = -(k - 0.06f + 0.22f * f) * h;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
            e = p.inside(v, true);
        });
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float rise = t - kRise, hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.76f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.76f, out);
    const float blow = rise < -0.08f ? 0.0f : sm(-0.08f, 0.04f, rise) * std::exp(-std::max(rise, 0.0f) * 3.4f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.4f), blast = sm(-0.04f, 0.05f, hit) * std::exp(-after * 1.7f);
    const float draw = sm(0.20f, 0.70f, rise) * (1.0f - sm(-0.04f, 0.03f, hit)), burst = sm(-0.20f, 0.03f, rise), lunge = sm(-0.09f, 0.05f, hit);
    const float flick = 1.0f + 0.05f * std::sin(t * 23.0f) + 0.04f * std::sin(t * 37.0f + 1.0f);

    Pose q;
    q.t = t;
    {
        const auto open = [&](float x, float late) {
            const float r = x - kRise - late, h = x - kStrike - late;
            return sm(-0.22f, 0.08f, r) * (1.0f + 0.12f * std::exp(-std::max(r - 0.08f, 0.0f) * 5.0f) * std::sin(std::max(r - 0.08f, 0.0f) * 15.0f)) - 0.52f * sm(0.30f, 0.84f, r) * (1.0f - sm(-0.08f, 0.07f, h)) + 0.10f * sm(-0.04f, 0.06f, h) * std::exp(-std::max(h, 0.0f) * 3.0f);
        };
        for (int i = 0; i < 2; ++i) { q.open[i] = open(t, 0.02f * i); q.open_[i] = open(t - 0.085f, 0.02f * i); }
        const float settle = std::exp(-after * 5.0f) * std::sin(after * 14.0f);
        q.wind = cl(0.15f + 0.85f * blow + 0.95f * blast) + 0.15f * draw;
        q.breath = std::sin(t * 2.3f) + 1.2f * draw;
        q.crouch = 90.0f * (1.0f - burst) - 26.0f * std::sin(kPi * cl((rise + 0.10f) / 0.44f)) + 78.0f * draw - 20.0f * lunge * std::exp(-after * 2.0f) + 36.0f * close;
        q.lean = deg(-4.0f) * (1.0f - burst) - deg(4.6f) * draw + deg(4.2f) * lunge * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(0.8f) * settle + deg(0.6f) * std::sin(t * 1.5f);
        q.sway = -16.0f * draw + 34.0f * lunge * (1.0f - 0.4f * sm(0.1f, 0.8f, hit)) + 4.0f * std::sin(t * 1.6f);
        q.claw = deg(38.0f) * (1.0f - burst) + deg(36.0f) * draw - deg(17.0f) * lunge * (1.0f - sm(0.10f, 0.60f, hit)) + deg(2.0f) * std::sin(t * 2.2f) + deg(3.0f) * settle + deg(16.0f) * close;
        q.reach = -0.22f * (1.0f - burst) - 0.30f * draw + lunge * (0.92f + 0.30f * std::exp(-after * 3.5f)) - 0.40f * close;
        q.tail = deg(-34.0f) * (1.0f - burst) + deg(9.0f) * blow + deg(24.0f) * draw - deg(15.0f) * lunge * std::exp(-after * 1.6f) - deg(12.0f) * close;
        q.drag = draw;
        const float s = 4.0f * blow * blow + 13.0f * flash * flash + 2.4f * draw * draw * draw;
        q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.290f, 0.350f, sm(0.0f, 0.8f, t)) + 0.150f * sm(-0.20f, 0.08f, rise) + 0.012f * blow - 0.012f * draw + 0.052f * sm(-0.08f, 0.07f, hit) + 0.016f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.018f * close;
    p.midx = 935.0f; p.midy = 985.0f;
    p.ox = bx; p.oy = ds.y * mix(0.49f, 0.515f, sm(-0.2f, 0.1f, rise));
    dl->PushTexture(pic);
    const float dim = 0.94f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);
    const V2 palm = Claw(kPalm, q);
    const float held = (0.16f * sm(-0.1f, 0.1f, rise) + 0.84f * std::pow(sm(0.24f, 0.80f, rise), 1.5f)) * (hit < 0.0f ? 1.0f : 0.72f + 0.6f * flash) * (0.92f + 0.05f * std::sin(t * 29.0f) + 0.05f * std::sin(t * 43.0f)) * (1.0f - 0.95f * sm(0.05f, 0.62f, out));

    // ---- the aura: mist that comes off him and rolls up; the claw draws it in, the blow drives it off
    const float work = sm(0.18f, 0.36f, rise) * (1.0f - sm(0.68f, 0.82f, rise)), aura = (0.22f * sm(0.15f, 0.6f, t) + 0.78f * sm(-0.12f, 0.10f, rise)) * (1.0f - 0.55f * sm(0.45f, 0.85f, rise) * (1.0f - sm(-0.02f, 0.05f, hit))) * live;
    const auto wisps = [&](int seed, int count, bool front, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float life = mix(1.0f, 1.5f, rnd(seed, i)), ph = t * (1.0f + 0.0f * i) / life + rnd(seed + 1, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 37 + i, id = pWisp0 + (n & 1);
            const float *m = kPart[id], k = rnd(seed + 2, n), side = ((i + rnd(seed + 3, n)) / count) * 2.0f - 1.0f, w = mix(190.0f, 320.0f, rnd(seed + 4, n)) * (0.7f + 0.6f * f), h = mix(300.0f, 460.0f, rnd(seed + 5, n)) * (0.6f + 0.6f * f);
            V2 o = Him({ 940.0f + side * (front ? 480.0f : 430.0f), (front ? 1560.0f : 1300.0f) - 240.0f * (1.0f - side * side) }, q);
            o.x += side * 260.0f * f + 60.0f * std::sin(t * 1.3f + i * 2.0f); o.y -= (front ? 300.0f : 640.0f) * f;
            const float in = 0.62f * draw * sm(0.1f, 0.9f, f); o.x = mix(o.x, palm.x, in); o.y = mix(o.y, palm.y, in);
            const float off = (260.0f * blow + 760.0f * blast), dx = o.x - 960.0f, dy = o.y - 1000.0f, d = std::max(std::hypot(dx, dy), 1.0f); o.x += dx / d * off; o.y += dy / d * off * 0.6f;
            const Tint c = mix(kBlood, kViolet, k < 0.5f ? 0.15f : 0.9f);
            p.part(id, 5, 7, c, alpha * aura * std::pow(std::sin(kPi * f), 1.1f), [&](V2& v, float& e, Tint&) {
                const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * (k < 0.5f ? 1.0f : -1.0f), y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
                v = { o.x + x * w * (1.0f - 0.4f * in) + 0.30f * w * std::sin(t * 2.4f + y * 2.6f + i) + side * 90.0f * (1.0f - y) * f, o.y + y * h * (1.0f - 0.4f * in) + 0.08f * h * std::sin(t * 1.9f + x * 2.2f + i) };
                e = p.inside(v, true);
            });
        }
    };

    // ---- the air of the painting behind him, embers under it
    const float warm = 0.90f * (0.10f * sm(0.05f, 0.6f, t) + 0.06f * sm(0.3f, 0.8f, t) + 0.34f * sm(-0.10f, 0.12f, rise) + 0.18f * blow + 0.22f * sm(-0.02f, 0.10f, hit)) * (1.0f - 0.40f * draw) * live;
    Air(p, pRound, { 940, 980 }, 1650, 1250, mix(kDusk, { 0.50f, 0.13f, 0.06f }, sm(-0.02f, 0.12f, hit)), 0.95f * cl(warm * 1.6f));
    Air(p, pCloud0, { 330, 560 }, 1500, 940, { 0.86f, 0.40f, 0.34f }, 0.80f * warm, 0.08f * t);
    Air(p, pCloud0, { 1650, 520 }, 1500, 940, { 0.70f, 0.38f, 0.62f }, 0.80f * warm, -0.07f * t + 0.4f, -1.0f);
    Air(p, pCloud1, { 1000, 1650 }, 2000, 760, { 0.70f, 0.36f, 0.34f }, 0.75f * warm, 0.05f * std::sin(t));
    Air(p, pRound, { palm.x - 40.0f, palm.y }, 760, 700, { 0.40f, 0.05f, 0.33f }, 0.58f * held * live);
    Haze(p, 5, 7, t * 0.8f, left + 300, right - 200, 1450, top + 200, 900, 300, 3.2f, kDusk, { 0.40f, 0.10f, 0.10f }, 0.55f * warm, 380.0f * blow + 480.0f * blast, true);
    if (hit > -0.01f) p.sprite(pRays, palm, 1900, 1900, 0.10f * t, { 1.0f, 0.50f, 0.28f }, 0.46f * flash);

    // ---- what light falls on him: little of its own, the horn's embers, the claw
    const float coal = cl((0.55f + 0.45f * std::sin(t * 5.2f - 0.6f)) * (1.0f - burst) + 0.75f * burst) * sm(0.04f, 0.30f, t) * flick;
    const float seen = 0.045f + 0.05f * sm(0.1f, 0.6f, t) + 0.70f * sm(-0.16f, 0.06f, rise) + 0.16f * blow - 0.25f * draw + 0.24f * sm(-0.02f, 0.08f, hit), wave = after * 4800.0f, him = 1.0f - sm(0.52f, 0.84f, out);
    const V2 horn = Him({ 930, 420 }, q);
    const auto shade = [&](V2 at, Tint& c, float far_) {
        const float dh = std::hypot(at.x - horn.x, at.y - horn.y), dp = std::hypot(at.x - palm.x, at.y - palm.y);
        float fire = 0.34f * coal * (1.0f - 0.5f * burst) * std::exp(-dh * dh / (210.0f * 210.0f));
        const float claw = 0.78f * held * std::exp(-dp / 360.0f) * far_, run = hit > 0.0f ? std::exp(-std::pow((dp - wave) / 460.0f, 2.0f)) * std::exp(-hit * 1.7f) : 0.0f, k = seen * (1.0f - 0.22f * sm(1350.0f, 1850.0f, at.y));
        fire *= far_;
        c = { cl((k * 1.04f + fire + 1.05f * claw + 0.55f * run) * live), cl((k * 0.94f + 0.46f * fire + 0.34f * claw + 0.30f * run) * live), cl((k * 0.90f + 0.16f * fire + 0.42f * claw + 0.22f * run) * live) };
    };
    const auto body = [&](int id, int nx, int ny, float dark, float far_, auto&& move) {
        p.part(id, nx, ny, kWhite, him, [&](V2& o, float& e, Tint& c) { o = move(o); shade(o, c, far_); c = { c.r * dark, c.g * dark, c.b * dark }; e = p.inside(o, false); });
    };
    // ---- the aura behind him, tail, sleeves, himself
    wisps(21, 11, false, 0.95f);
    body(pTail, 10, 12, 0.88f, 0.7f, [&](V2 o) { return Tail(o, q); });
    body(pSleeveR, 9, 10, 0.94f, 0.9f, [&](V2 o) { return Sleeve(o, q, 1); });
    body(pSleeveL, 14, 10, 0.96f, 0.9f, [&](V2 o) { return Sleeve(o, q, 0); });
    body(pBody, 26, 30, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });
    // his horns glow by themselves, first of all and last of all
    p.part(pHorn, 6, 7, kWhite, 1.0f - sm(0.80f, 0.98f, out), [&](V2& o, float& e, Tint& c) { const float y = o.y; o = Him(o, q); const float g = coal * (0.80f + 0.20f * std::sin(t * 7.0f + y * 0.03f)); c = { cl(0.25f + g), cl(0.12f + 0.86f * g), cl(0.10f + 0.72f * g) }; e = 0.30f + 0.70f * coal; });
    p.sprite(pRound, Him({ 925, 440 }, q), 120, 190, 0, kEmber, (0.34f - 0.14f * burst) * coal);
    p.sprite(pRound, Him({ 1015, 345 }, q), 110, 90, -0.6f, kEmber, (0.28f - 0.12f * burst) * coal);
    {
        const float a = (0.35f * sm(0.35f, 0.7f, t) + 0.65f * burst) * (1.0f - 0.45f * draw) * live, lean = -0.25f * q.wind + 0.35f * draw;
        Lick(p, 1, t, Him({ 908, 320 }, q), lean, 34, 150, 0.80f * a); Lick(p, 2, t, Him({ 1046, 282 }, q), lean + 0.1f, 30, 130, 0.75f * a); Lick(p, 3, t, Him({ 940, 420 }, q), lean, 26, 110, 0.60f * a);
    }
    {
        const V2 e = Him(kEye, q);
        const float stare = sm(0.18f, 0.40f, t) * (1.0f - sm(0.82f, 0.98f, out)) * (0.75f - 0.45f * burst + 0.40f * draw + 0.3f * flash);
        p.sprite(pRound, e, 34, 22, 0.1f, kEmber, 0.70f * stare);
        p.sprite(pRound, e, 11, 7, 0.1f, kHot, 0.80f * stare);
    }

    // ---- the claw and the light it holds
    if (held > 0.02f) {
        p.sprite(pRound, palm, 270 + 190 * held, 270 + 190 * held, 0, mix(kClaw, kEmber, 0.45f), 0.40f * cl(held) * live);
        p.sprite(pBlaze0, palm, 105 + 95 * held, 105 + 95 * held, t * 2.6f, { 1.0f, 0.85f, 0.85f }, 0.60f * cl(held * held) * live * (hit < 0.0f ? 1.0f : std::exp(-hit * 5.0f)));
    }
    p.part(pHand, 8, 7, kWhite, him, [&](V2& o, float&, Tint& c) { o = Claw(o, q); shade(o, c, 1.0f); const float g = 0.30f * held; c = { cl(c.r + g), cl(c.g + 0.8f * g), cl(c.b + g) }; });
    if (held > 0.02f) {
        const float s = 0.55f + 0.5f * held;
        p.sprite(pRound, palm, 76 * s, 76 * s, 0, { 1.0f, 0.42f, 0.92f }, 0.40f * cl(held) * live);
        p.sprite(pRound, palm, 34 * s, 34 * s, 0, { 1.0f, 0.88f, 1.0f }, 0.75f * cl(held * held) * live);
        const float b = (0.30f + 0.70f * cl(held)) * cl(held * 3.0f) * live, h = 1.0f + 0.9f * sm(0.5f, 1.0f, held), lean = -0.5f * q.wind;
        Lick(p, 4, t, { palm.x - 10.0f, palm.y + 20.0f }, lean, 52 * h, 170 * h, 0.80f * b); Lick(p, 5, t, { palm.x + 44.0f, palm.y + 30.0f }, lean + 0.25f, 38 * h, 130 * h, 0.75f * b); Lick(p, 6, t, { palm.x - 56.0f, palm.y + 16.0f }, lean - 0.2f, 34 * h, 110 * h, 0.70f * b);
    }

    // ---- the mist before him, never over his face
    wisps(41, 6, true, 0.55f);

    // ---- flame and mist run into the claw, round and round it
    if (work > 0.0f) for (int i = 0; i < 9; ++i) {
        const float life = 0.52f + 0.16f * rnd(80, i), ph = (t + rnd(81, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 31 + i;
        const float a0 = 2.0f * kPi * (i + 0.7f * rnd(82, n)) / 9.0f, r0 = mix(560.0f, 900.0f, rnd(83, n)), head = 1.35f * f, tail = head - 0.62f;
        constexpr int kN = 16;
        V2 v[kN];
        for (int j = 0; j < kN; ++j) {
            const float k = cl(mix(tail, head, (float)j / (kN - 1))), a = a0 + 2.3f * k * k, rr = r0 * std::pow(1.0f - k, 1.25f) + 6.0f;
            v[j] = { palm.x + std::cos(a) * rr, palm.y + std::sin(a) * rr * 0.78f };
        }
        const bool flame = i % 3 == 0;
        const Tint c = flame ? kWhite : mix({ 0.85f, 0.12f, 0.12f }, { 0.52f, 0.14f, 0.74f }, (float)(i % 3 - 1));
        Strip(p, flame ? pStreamF : pStreamM, v, kN, (flame ? 0.78f : 0.85f) * work * sm(0.0f, 0.2f, f), [&](float s, float& w, float& e) {
            const float k = mix(tail, head, s);
            w = mix(190.0f, 34.0f, cl(k)) * (0.35f + 0.65f * std::sin(kPi * mix(0.08f, 0.92f, s)));
            e = std::sin(kPi * s) * sm(-0.02f, 0.12f, k) * sm(1.04f, 0.94f, k);
            return c;
        });
    }

    // ---- embers with them
    if (work > 0.0f) for (int i = 0; i < 30; ++i) {
        const float life = 0.42f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const float a = rnd(9, n) * 2 * kPi + 1.9f * f, r = mix(480.0f + 460.0f * rnd(10, n), 40.0f, f * f), len = (18.0f + 40.0f * f) * (0.6f + 0.7f * rnd(11, n));
        const V2 o{ palm.x + std::cos(a) * r, palm.y + std::sin(a) * r };
        p.sprite(pRound, o, len, 9.0f + 6.0f * rnd(12, n), a + 0.42f, i % 3 ? kEmber : kHot, 0.80f * work * sm(0.0f, 0.25f, f) * p.inside(o, true));
    }

    // ---- the blow: one heavy wave of flame rolls out of the claw and past us, and drags the mist along
    if (hit > -0.01f && hit < 0.9f) {
        for (int i = 0; i < 9; ++i) {
            const float x = hit - 0.022f * i, g = x / mix(0.50f, 0.72f, rnd(90, i));
            if (g <= 0.0f || g >= 1.0f) continue;
            const float go = 1.0f - (1.0f - g) * (1.0f - g), a = 2.0f * kPi * (i * 0.382f + 0.1f * rnd(91, i)), far_ = mix(500.0f, 1200.0f, rnd(92, i)), size = mix(150.0f, mix(480.0f, 760.0f, rnd(93, i)), go);
            const V2 o{ palm.x - 180.0f * go + std::cos(a) * far_ * go, palm.y + 200.0f * go + std::sin(a) * far_ * 0.60f * go };
            const float e = sm(0.0f, 0.10f, g) * (1.0f - sm(0.30f, 1.0f, g)) * live;
            p.sprite(pWisp0 + (i & 1), o, size, size * 1.1f, a + 0.7f * g, i & 1 ? kViolet : kBlood, 0.80f * e);
        }
        for (int i = 2; i >= 0; --i) {
            const float x = std::max(hit + 0.01f - 0.055f * i, 0.0f) / (0.46f + 0.07f * i), a = sm(0.0f, 0.10f, x) * (1.0f - sm(0.62f, 1.0f, x)) * live;
            if (a <= 0.0f) continue;
            const float go = 0.45f * x + 0.55f * x * x, front = 170.0f + 2500.0f * go;
            const int id = i == 0 ? pWaveF : pWaveM;
            const float* m = kPart[id];
            const Tint c = i == 0 ? mix(kWhite, { 0.80f, 0.50f, 0.52f }, sm(0.35f, 0.95f, x)) : i == 1 ? Tint{ 0.62f, 0.08f, 0.10f } : Tint{ 0.38f, 0.10f, 0.56f };
// its front goes ahead, what trails after it is swept round toward the claw
            p.part(id, 40, 8, c, (i == 0 ? 0.95f : 0.80f) * a, [&](V2& o, float& e, Tint&) {
                const float k = (o.x - m[4]) / (m[2] * m[6]), d = (o.y - m[5]) / (m[3] * m[6]), mid = std::sin(kPi * k);
                const float turn = mix(deg(-40.0f), deg(232.0f), k) - 0.95f * std::pow(d, 1.15f), r = front * (0.62f + 0.38f * mid) * (1.0f - (0.90f - 0.04f * i) * d) * (1.0f + 0.04f * std::sin(k * 17.0f + t * 9.0f + i));
                o = { palm.x - 260.0f * go + std::cos(turn) * r, palm.y + 190.0f * go + std::sin(turn) * r * 0.66f };
                e = sm(0.0f, 0.34f, k) * sm(1.0f, 0.66f, k);
            });
        }
    }

    // ---- the blow's light over all of it
    if (hit > -0.02f) {
        p.sprite(pRound, palm, 1500, 1300, 0, { 1.0f, 0.50f, 0.26f }, 0.44f * flash * flash * live);
        p.sprite(pRound, palm, 520, 520, 0, { 1.0f, 0.86f, 0.86f }, 0.80f * flash * flash * live);
    }
    Sparks(p, 90, 34, t, { 940, 1250 }, 950, 900, 620, kEmber, kHot, sm(0.35f, 0.95f, t) * (0.45f + 0.35f * blow + 0.8f * blast) * live);

    // ---- mist: round his feet all the time, thrown aside, over all of him at the end
    const float glow = 0.34f + 0.40f * sm(-0.1f, 0.1f, rise) + 0.26f * blast;
    Haze(p, 31, 9, t, left, right, ground + 20, ground - 250, 780, 170, 2.8f, { 0.40f * glow, 0.10f * glow, 0.08f * glow }, { 0.26f * glow, 0.09f * glow, 0.27f * glow }, 0.74f * sm(0.0f, 0.3f, t) * live, 300.0f * blow + 380.0f * blast);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 800, 340, 1.6f, { 0.17f, 0.03f, 0.035f }, { 0.12f, 0.035f, 0.17f }, 0.80f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::akumanohinoo
