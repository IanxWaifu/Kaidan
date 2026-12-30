// ui/signature_castigation.cpp: Wizardrake Castigation. A gate of golden script flickers in the night, and before it a wizard
// of whom only the blue ring round his claw is alight. A bird of fire streaks past before our eyes; behind it he is near. The
// small fires circle in and go into his claw. He thrusts it out, and the great dragon of fire bursts from it, sweeps down and
// round and rears up before us, with him lit behind it. He goes dark first; the fire burns down last.
#include "signature_castigation.hpp"
#include "signature_pen.hpp"
#include <algorithm>

namespace kaidan::signature_fx::castigation {
namespace {
using namespace pen;
#include "castigation_parts.inc"

constexpr float kPass = 0.46f;                         // the bird of fire goes by
constexpr float kNear = 0.68f;                         // he is close
constexpr float kStrike = 1.78f;                       // the dragon is out
constexpr float kLeave = 2.84f;                        // the fire goes out
constexpr float kMid = 780.0f;
constexpr V2 kHip{ 800, 1080 }, kRing{ 1175, 790 }, kShoulder{ 1010, 640 }, kTailRoot{ 880, 1035 }, kEye{ 853, 489 };
constexpr V2 kNeck{ 330, 800 };                        // the fire-dragon: where its body comes into the neck
constexpr Tint kWhite{ 1, 1, 1 }, kGold{ 1.0f, 0.66f, 0.22f }, kFlame{ 1.0f, 0.42f, 0.10f }, kPale{ 1.0f, 0.92f, 0.66f }, kBlue{ 0.20f, 0.58f, 1.0f }, kNight{ 0.07f, 0.04f, 0.15f }, kViolet{ 0.27f, 0.13f, 0.44f }, kVoid{ 0.012f, 0.007f, 0.022f };

struct Pose {
    float t = 0, lean = 0, legs = 0, arm = 0, spin = 0, reach = 0, trail = 0;
    V2 move{};
};
V2 Him(V2 p, const Pose& q) {
    const float d = sm(1050.0f, 1550.0f, p.y);                                                                         // his feet stay where they are
    p = Turn(p, kHip, mix(q.lean, q.legs, d));
    return { p.x + q.move.x * (1.0f - 0.6f * d), p.y + q.move.y * (1.0f - 0.6f * d) };
}
// The ring round his claw turns about its own middle; the arm carries it.
V2 Arm(V2 p, const Pose& q) {
    p = Turn(p, kRing, q.spin);
    p = { kRing.x + (p.x - kRing.x) * (1.0f + q.reach), kRing.y + (p.y - kRing.y) * (1.0f + q.reach) };
    return Him(Turn(p, kShoulder, q.arm), q);
}
V2 Tail(V2 p, const Pose& q) {
    const V2 o = Him(kTailRoot, q);
    const float d = cl((std::hypot(p.x - kTailRoot.x, p.y - kTailRoot.y) - 60.0f) / 640.0f);
    p = Turn(p, kTailRoot, q.lean + d * (deg(8.0f) * std::sin(q.t * 2.4f - d * 2.4f) + deg(16.0f) * q.trail) + d * d * deg(7.0f) * std::sin(q.t * 3.6f - d * 3.0f));
    return { o.x + p.x - kTailRoot.x, o.y + p.y - kTailRoot.y };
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
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.0f, 0.45f, out), live = 1.0f - black;
    const float here = sm(-0.02f, 0.02f, t - kNear);
    const float draw = sm(0.98f, 1.46f, t) * (1.0f - sm(-0.22f, -0.10f, hit)), burst = sm(-0.24f, 0.02f, hit), flash = hit < -0.16f ? 0.0f : sm(-0.16f, -0.10f, hit) * std::exp(-std::max(hit + 0.10f, 0.0f) * 5.0f);
    const float burn = burst * (1.0f - sm(0.10f, 0.86f, out));                                                         // how much fire there is
    const float flick = 0.88f + 0.07f * std::sin(t * 23.0f) + 0.05f * std::sin(t * 37.0f + 1.0f);

    Pose q;
    q.t = t;
    {
        const float open = sm(0.62f, 0.92f, t), kick = std::exp(-after * 5.0f) * std::sin(after * 16.0f);
        q.lean = -deg(5.0f) * (1.0f - open) - deg(7.0f) * draw + deg(6.0f) * burst * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(0.9f) * std::sin(t * 1.7f) - deg(1.2f) * kick;
        q.legs = deg(1.0f) * std::sin(t * 1.4f);
        q.arm = deg(15.0f) * (1.0f - open) + deg(13.0f) * draw - deg(12.0f) * burst + deg(1.6f) * std::sin(t * 2.1f + 0.5f) + deg(2.0f) * kick;
        q.spin = -deg(26.0f) * std::pow(cl(t), 1.5f) - deg(70.0f) * sm(0.95f, 1.60f, t) - deg(150.0f) * sm(-0.24f, 0.36f, hit) - deg(22.0f) * std::max(t - 1.6f, 0.0f);
        q.reach = -0.10f * draw + 0.16f * burst + 0.10f * std::sin(kPi * cl((hit + 0.24f) / 0.30f));
        q.trail = 0.6f * draw - 0.9f * burst * std::exp(-after * 1.6f);
        const float s = 11.0f * flash * flash + 2.0f * draw * draw;
        q.move = { -18.0f * draw + 30.0f * burst * std::exp(-after * 2.0f) + s * std::sin(t * 83.0f), 8.0f * std::sin(t * 1.9f) + 14.0f * draw + s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float back = sm(-0.26f, 0.10f, hit);                                                                         // the view gives way to the dragon
    p.size = mix(0.185f + 0.03f * t, 0.405f + 0.02f * sm(0.7f, 1.5f, t) + 0.012f * flash + 0.010f * after, here);
    p.midx = mix(kMid, 440.0f, back * here); p.midy = mix(980.0f, 1080.0f, here);
    p.ox = bx + mix(70.0f, 0.0f, here) * p.u; p.oy = ds.y * mix(0.42f, 0.515f, here);
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    Pen w = p; w.size = 0.45f; w.midx = kMid; w.midy = 1000; w.ox = bx; w.oy = ds.y * 0.5f;                             // the night stands still
    const float ground = w.below(), top = w.above(), left = kMid - bx / (w.size * w.u), right = kMid + (ds.x - bx) / (w.size * w.u);

    // ---- where the fire-dragon is: out of the claw, down and round, and up before us
    const V2 ring = Arm(kRing, q), claw = Arm({ 1230, 880 }, q);
    const float out_ = sm(-0.26f, 0.04f, hit), afloat = sm(0.0f, 0.4f, hit);
    const V2 way[] = { claw, { 1080, 1560 }, { 420, 1960 }, { -90, 2010 }, { -120, 1770 } };
    V2 neck = Along(way, 5, out_);
    neck = { neck.x + afloat * (22.0f * std::sin(t * 2.6f) - 46.0f * after), neck.y + afloat * (26.0f * std::sin(t * 3.1f + 1.0f) - 34.0f * after) };
    const float big = mix(0.25f, 2.15f, std::pow(out_, 1.3f)) + 0.10f * std::exp(-after * 4.0f) * std::sin(after * 13.0f) + 0.07f * after, turn = deg(-78.0f) * (1.0f - sm(0.45f, 1.0f, out_)) + deg(4.5f) * std::sin(t * 2.5f) + deg(5.0f) * std::exp(-after * 3.0f) * std::sin(after * 9.0f);
    const auto Drake = [&](V2 v) {
        float x = v.x - kNeck.x, y = v.y - kNeck.y;
        const float up = cl(-y / 480.0f), plume = sm(180.0f, 640.0f, v.x) * sm(720.0f, 560.0f, v.y);
        x += up * up * 46.0f * std::sin(t * 3.3f - up * 1.6f) + plume * 40.0f * (1.0f - afloat);
        y += plume * (17.0f * std::sin(t * 8.0f - v.x * 0.016f) + 8.0f * std::sin(t * 14.0f - v.x * 0.03f + v.y * 0.02f) - 26.0f * (1.0f - afloat));
        const float c = std::cos(turn) * big, s = std::sin(turn) * big;
        return V2{ neck.x + x * c - y * s, neck.y + x * s + y * c };
    };
    const V2 breast = Drake({ 330, 480 });

    // ---- the night, and the gate of script behind him
    const float sky = 0.30f * sm(0.05f, 0.5f, t) + 0.25f * here;
    Air(w, pRound, { kMid, 900 }, 2200, 1400, mix(kNight, { 0.24f, 0.08f, 0.10f }, burn), 0.95f * cl(sky * 1.5f) * live);
    Haze(w, 5, 8, t * 0.8f, left + 260, right - 260, 1500, top + 250, 950, 300, 3.0f, kViolet, mix(kNight, { 0.42f, 0.12f, 0.10f }, burn), (0.22f + 0.14f * here + 0.16f * burn) * live, 460.0f * flash, true);
    {
        const float blink = 0.55f + 0.45f * std::sin(t * 19.0f) * std::sin(t * 7.3f), a = (mix(0.95f * blink, 0.40f, here) * sm(0.04f, 0.22f, t) * (1.0f - 0.45f * draw) + 0.22f * burst) * live;
        for (int i = 0; i < 2; ++i) {                                                                                  // either side of him
            const float f = i ? -1.0f : 1.0f;
            p.part(pScript, 4, 10, i ? Tint{ 0.80f, 0.62f, 0.44f } : kWhite, a, [&](V2& v, float& e, Tint&) {
                e = cl(0.75f + 0.35f * std::sin(v.y * 0.012f - t * 7.0f));
                v = { (i ? 1420.0f : 180.0f) + (v.x - 610.0f) * f * 1.45f + 10.0f * std::sin(t * 1.2f + i), 860.0f + (v.y - 700.0f) * 1.45f };
            });
        }
        p.sprite(pRound, { 800, 900 }, 1300, 1000, 0, { 0.50f, 0.32f, 0.16f }, 0.16f * a);
    }
    if (burn > 0.01f) {
        Air(p, pRound, breast, 1700, 1250, { 0.95f, 0.34f, 0.10f }, (0.30f * burn + 0.25f * flash) * flick * (1.0f - 0.5f * black));
        p.sprite(pRays, claw, 2000, 1800, 0.1f * t, { 1.0f, 0.56f, 0.22f }, 0.55f * flash);
    }

    // ---- the wizard: blue light from the ring, later the dragon's. Never bright.
    const float blue = (0.60f + 0.20f * std::sin(t * 5.0f)) * (1.0f - here) * sm(0.05f, 0.35f, t) + here * (0.50f + 0.50f * draw + 0.25f * flash - 0.15f * burn), seen = (0.085f * (1.0f - here) + here * (0.30f + 0.10f * sm(0.7f, 1.0f, t) - 0.08f * draw + 0.08f * burn)) * live, him = 1.0f - sm(0.35f, 0.70f, out);
    const auto shade = [&](V2 at, Tint& c, float own) {
        const float a = std::exp(-std::hypot(at.x - ring.x, at.y - ring.y) / 380.0f) * blue * 0.8f * own * live, f = std::exp(-std::hypot(at.x - breast.x, at.y - breast.y) / 900.0f) * burn * 0.90f * flick * live;
        c = { cl(seen * 0.86f + 0.16f * a + 0.85f * f), cl(seen * 0.88f + 0.55f * a + 0.50f * f), cl(seen * 1.15f + 0.95f * a + 0.30f * f) };
    };
    const auto body = [&](int id, int nx, int ny, float own, auto&& move) { p.part(id, nx, ny, kWhite, him, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, own); }); };
    body(pTail, 10, 16, 0.7f, [&](V2 o) { return Tail(o, q); });
    body(pBody, 8, 14, 0.8f, [&](V2 o) { return Him(o, q); });
    body(pArm, 10, 10, 1.4f, [&](V2 o) { return Arm(o, q); });
    p.sprite(pRound, ring, 330, 320, 0, kBlue, 0.34f * blue * live); p.sprite(pRound, ring, 700, 640, 0, kBlue, 0.12f * blue * live);
    {
        const V2 e = Him(kEye, q);
        const float a = sm(0.10f, 0.30f, t) * (1.0f - sm(0.55f, 0.80f, out));
        p.sprite(pRound, e, 46, 20, -0.12f, { 1.0f, 0.20f, 0.22f }, 0.75f * a); p.sprite(pRound, e, 14, 9, -0.12f, { 1.0f, 0.80f, 0.76f }, 0.7f * a);
    }

    // ---- the small fires: they circle in and go into the claw
    for (int i = 0; i < 5; ++i) {
        const float f = (t - 0.74f - 0.13f * i) / 0.62f;
        if (f <= 0.0f || f >= 1.0f) continue;
        const auto at = [&](float g) {
            const float k = g * g * (3.0f - 2.0f * g), a = deg(200.0f + 73.0f * i + 230.0f * k), r = mix(1150.0f - 60.0f * i, 40.0f, k);
            return V2{ ring.x + std::cos(a) * r * 1.15f - 260.0f * (1.0f - k), ring.y + std::sin(a) * r * 0.62f };
        };
        const V2 o = at(f), n = at(f + 0.02f);
        const float s = mix(0.85f, 0.22f, f * f), e = sm(0.0f, 0.18f, f) * sm(1.0f, 0.88f, f), go = std::atan2(n.y - o.y, n.x - o.x);      // the way it flies
        const int id = i % 3 == 0 ? pBirdB : i % 3 == 1 ? pBirdC : pShard;
        const float nose = id == pBirdB ? deg(143.0f) : id == pBirdC ? deg(-122.0f) : deg(158.0f);                     // the way its painting points
        const float *m = kPart[id], hx = m[2] * m[6] * 0.5f, hy = m[3] * m[6] * 0.5f;
        p.sprite(pRound, o, 420 * s, 360 * s, 0, kFlame, 0.34f * e);
        Set(p, id, o, go - nose, s, kWhite, 0.95f * e, 6, 6, [&](V2 v) { v = { v.x - m[4] - hx, v.y - m[5] - hy }; v.y += 9.0f * std::sin(t * 17.0f + v.x * 0.02f + i); return v; });
    }

    // ---- the dragon of fire
    if (out_ > 0.0f && burn > 0.004f) {
        const float ember = sm(0.14f, 0.66f, out), spent = 1.3f * sm(0.0f, 0.42f, out), a = 1.0f - sm(0.40f, 0.86f, out);
        const Tint hot = mix({ flick * 1.04f, flick, flick * 0.96f }, { 0.88f, 0.36f, 0.14f }, ember);
        constexpr int kN = 56;
        V2 v[kN];
        const V2 end = Drake({ 332, 715 }), up = Drake({ 338, 600 });
        const float dx = end.x - up.x, dy = end.y - up.y, d = std::max(std::hypot(dx, dy), 1.0f), len = std::hypot(end.x - claw.x, end.y - claw.y);
        const V2 b{ claw.x + 0.10f * len, claw.y + 0.62f * len }, c{ end.x + dx / d * 0.52f * len, end.y + dy / d * 0.52f * len };
        for (int i = 0; i < kN; ++i) {
            const float k = (float)i / (kN - 1), m = 1.0f - k, wave = std::sin(kPi * k) * 26.0f * std::sin(t * 6.0f - k * 9.0f);
            v[i] = { m * m * m * claw.x + 3 * m * m * k * b.x + 3 * m * k * k * c.x + k * k * k * end.x, m * m * m * claw.y + 3 * m * m * k * b.y + 3 * m * k * k * c.y + k * k * k * end.y + wave };
        }
        for (int i = 0; i < 9; ++i) p.sprite(pRound, v[4 + i * 6], 330, 290, 0, kFlame, 0.22f * burn * (0.4f + 0.6f * i / 8.0f));
        Strip(p, pFire, v, kN, a, [&](float k, float& wd, float& e) { wd = mix(40.0f, 178.0f * big, std::pow(k, 0.80f)) * (1.0f + 0.05f * std::sin(t * 11.0f - k * 14.0f)); e = sm(0.0f, 0.10f, k) * sm(spent - 0.25f, spent, k + 0.001f); return mix(mix({ 1.0f, 0.70f, 0.50f }, kWhite, sm(0.0f, 0.5f, k)), hot, 0.6f); });
        p.part(pBird, 16, 16, hot, a, [&](V2& o, float& e, Tint&) { const float low = mix(1100.0f, 120.0f, ember), y = o.y; o = Drake(o); e = p.inside(o, true) * (1.0f - sm(low - 220.0f, low, y)); });
        p.sprite(pRound, breast, 700, 640, 0, kFlame, 0.16f * burn * flick);
        p.sprite(pRound, Drake({ 82, 330 }), 90, 60, 0.4f, kPale, 0.35f * burn);
    }
    if (flash > 0.0f) { p.sprite(pRound, claw, 900, 820, 0, { 1.0f, 0.55f, 0.20f }, 0.65f * flash); p.sprite(pRound, claw, 300, 280, 0, kPale, 0.8f * flash * flash); }

    // ---- sparks: into the claw before, off the feathers after
    if (draw > 0.02f) for (int i = 0; i < 34; ++i) {
        const float life = 0.40f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const float a = rnd(9, n) * 2 * kPi + 1.8f * f, r = mix(480.0f + 420.0f * rnd(10, n), 60.0f, f * f);
        const V2 o{ ring.x + std::cos(a) * r, ring.y + std::sin(a) * r };
        p.sprite(pRound, o, 16.0f + 34.0f * f, 7.0f + 4.0f * rnd(12, n), a + 0.4f, i % 2 ? kGold : kFlame, 0.85f * draw * sm(0.0f, 0.25f, f) * p.inside(o, true));
    }
    if (hit > -0.12f) for (int i = 0; i < 70; ++i) {
        const float life = 0.7f + 0.6f * rnd(32, i), ph = (after + 0.12f + life * rnd(31, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 71 + i;
        V2 o = Drake({ mix(40.0f, 640.0f, rnd(33, n)), mix(220.0f, 860.0f, rnd(34, n)) });
        o = { o.x + (60.0f + 380.0f * rnd(35, n)) * f, o.y - (120.0f + 420.0f * rnd(36, n)) * f + 30.0f * std::sin(f * 9.0f + i) };
        const float s = 7.0f + 8.0f * rnd(37, n);
        p.sprite(pRound, o, s * 1.3f, s, 0, i % 3 ? kGold : kPale, 0.85f * burst * std::pow(1.0f - f, 0.8f) * sm(0.0f, 0.1f, f) * p.inside(o, true) * (1.0f - sm(0.7f, 1.0f, out)));
    }

    // ---- mist along the ground
    const float lit = 0.24f + 0.20f * here;
    Haze(w, 31, 9, t, left, right, ground + 30, ground - 300, 900, 200, 2.8f, mix({ kViolet.r * lit, kViolet.g * lit, kViolet.b * lit }, { 0.46f, 0.16f, 0.09f }, 0.8f * burn), mix({ 0.06f, 0.10f, 0.22f }, { 0.30f, 0.09f, 0.10f }, burn), 0.75f * sm(0.0f, 0.3f, t) * live, 380.0f * flash);

    // ---- the bird of fire that goes by, close before us. It covers the change from far off to near.
    const float pass = (t - kPass) / 0.44f;
    if (pass > 0.0f && pass < 1.0f) {
        Pen n = p;
        n.size = 1.0f; n.midx = n.midy = 0.0f; n.ox = bx; n.oy = ds.y * 0.5f; n.show = vis;
        const float x = mix(1650.0f, -1750.0f, pass), y = mix(150.0f, -40.0f, pass) - 160.0f * std::sin(kPi * pass);
        n.sprite(pRound, { x, y }, 1500, 900, 0, kFlame, 0.55f);
        for (int i = 2; i >= 0; --i) n.part(pBirdC, 12, 12, mix(kWhite, { 0.9f, 0.4f, 0.2f }, i / 3.0f), i ? 0.17f : 0.97f, [&](V2& v, float& e, Tint&) {
            v = { v.x - 1258.0f, v.y - 1200.0f };
            v.x += 12.0f * std::sin(t * 21.0f + v.y * 0.02f); v.y += 14.0f * std::sin(t * 18.0f + v.x * 0.018f);
            v = Turn(v, { 0, 0 }, deg(-52.0f) - 0.05f * i);
            const float big_ = 2.5f - 0.12f * i;
            v = { x + 150.0f * i + v.x * big_, y + 14.0f * i + v.y * big_ };
            e = sm(250.0f, -170.0f, v.x - x - 90.0f * i);                                                                  // its tail goes off in the speed
        });
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::castigation
