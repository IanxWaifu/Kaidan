// ui/signature_draganthis.cpp: Draganthis, the Supreme Wizardrake Dracoverlord. In a violet storm that turns slowly round
// him he hangs with folded wings; only the molten seams in his arms are seen. He draws in mist and embers from the whole
// field, fire wakes along his arms, the wings lift. Then he lets it go: the wings slam open, he drives forward, fire rolls
// from his jaws and bursts out behind him, and its light comes red through the skin of his wings. The gold leaves last.
#include "signature_draganthis.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::draganthis {
namespace {
using namespace pen;
#include "draganthis_parts.inc"

constexpr float kBlow = 1.66f;                         // he lets it go
constexpr float kLeave = 2.88f;                        // the dark takes him
constexpr float kMid = 1005.0f;
constexpr V2 kHip{ 850, 1470 }, kArmL{ 850, 1160 }, kArmR{ 1235, 1395 }, kKnee{ 800, 1430 }, kTailRoot{ 505, 1475 };
constexpr V2 kFeelA{ 968, 1395 }, kFeelB{ 1062, 1434 }, kWingL{ 912, 1225 }, kWingR{ 1330, 1275 }, kWrist{ -420, -720 };
constexpr V2 kClaw{ 985, 1800 }, kFist{ 500, 990 }, kEye{ 1350, 992 }, kJaws{ 1404, 1046 }, kChest{ 1010, 1180 };
constexpr Tint kWhite{ 1, 1, 1 }, kGold{ 1.0f, 0.62f, 0.20f }, kCrimson{ 0.92f, 0.10f, 0.24f }, kPale{ 1.0f, 0.90f, 0.66f }, kNight{ 0.09f, 0.04f, 0.16f }, kViolet{ 0.30f, 0.13f, 0.46f }, kVoid{ 0.014f, 0.007f, 0.024f };

struct Pose {
    float t = 0;
    float lean = 0, legs = 0;                          // the upper body about his hip; the legs, which come after
    float breath = 0;                                  // the chest swells
    float fold = 0, lift = 0, fold_ = 0, lift_ = 0;    // wings: 1 folded; how far raised. `_`: a moment ago, for the tips
    float arm[2]{}, reach = 0;                         // the raised arm, the lower arm; how far that one is thrust at us
    float whip = 0, trail = 0;                         // the feelers thrown back; the tail
    V2 move{};
};

V2 Off(V2 p, const Pose& q) { return { p.x + q.move.x, p.y + q.move.y }; }
// Head, neck, shoulders and chest: one solid piece about the hip. It grows by a hair as he breathes in.
V2 Him(V2 p, const Pose& q) {
    const float k = 1.0f + 0.022f * q.breath;
    return Off(Turn({ kHip.x + (p.x - kHip.x) * k, kHip.y + (p.y - kHip.y) * k }, kHip, q.lean), q);
}
V2 Legs(V2 p, const Pose& q) {
    const float d = sm(1380.0f, 1800.0f, p.y);
    return Off(Turn(p, kHip, mix(q.lean, q.legs, d)), q);
}
V2 Knee(V2 p, const Pose& q) {
    const V2 o = Legs(kKnee, q);
    const float d = sm(420.0f, 760.0f, std::hypot(p.x - kKnee.x, p.y - kKnee.y));
    p = Turn(p, kKnee, q.legs * 1.25f + deg(2.2f) * std::sin(q.t * 2.3f) * d);
    return { o.x + p.x - kKnee.x, o.y + p.y - kKnee.y };
}
V2 ArmL(V2 p, const Pose& q) { return Him(Turn(p, kArmL, q.arm[0]), q); }
V2 ArmR(V2 p, const Pose& q) {
    const float d = std::hypot(p.x - kArmR.x, p.y - kArmR.y), k = 1.0f + q.reach * sm(60.0f, 460.0f, d);          // what is nearer is larger
    p = { kArmR.x + (p.x - kArmR.x) * k, kArmR.y + (p.y - kArmR.y) * k };
    return Him(Turn(p, kArmR, q.arm[1]), q);
}
// The strap: held at his shoulder, lying on his thigh, held in his hand.
V2 Band(V2 p, const Pose& q) {
    const V2 a = Him(p, q), b = Legs(p, q), c = ArmR(p, q);
    const float top = sm(1430.0f, 1235.0f, p.y), end = sm(800.0f, 1165.0f, p.x) * sm(1560.0f, 1640.0f, p.y);
    const V2 v{ mix(b.x, a.x, top), mix(b.y, a.y, top) };
    return { mix(v.x, c.x, end), mix(v.y, c.y, end) };
}
V2 Feeler(V2 p, const Pose& q, int i) {
    const V2 r = i ? kFeelB : kFeelA;
    const float d = cl((std::hypot(p.x - r.x, p.y - r.y) - 110.0f) / 640.0f), w = q.t * (i ? 3.0f : 2.7f) + i * 1.9f;
    p = Turn(p, r, d * (deg(5.0f) * std::sin(w - d * 2.6f) + (i ? deg(-15.0f) : deg(-19.0f)) * q.whip) + d * d * deg(5.0f) * std::sin(w * 1.7f - d * 4.0f));
    return Him(p, q);
}
V2 Tail(V2 p, const Pose& q) {
    const V2 o = Legs(kTailRoot, q);
    const float d = cl((std::hypot(p.x - kTailRoot.x, p.y - kTailRoot.y) - 60.0f) / 440.0f);
    p = Turn(p, kTailRoot, q.legs + d * (deg(9.0f) * std::sin(q.t * 2.6f - d * 1.8f) + deg(24.0f) * q.trail));
    return { o.x + p.x - kTailRoot.x, o.y + p.y - kTailRoot.y };
}
void Beat(float t, float& fold, float& lift) {
    static constexpr struct { float t, fold, lift; } kAt[] = {
        { 0.00f, 0.90f, 2.0f }, { 0.55f, 0.96f, -3.0f }, { 1.10f, 0.80f, 8.0f }, { kBlow - 0.12f, 0.62f, 27.0f }, { kBlow + 0.07f, -0.05f, 3.0f }, { 1.98f, 0.03f, 6.0f },
        { 2.26f, 0.12f, 13.0f }, { 2.50f, 0.0f, 2.0f }, { 2.86f, 0.04f, 6.5f }, { kEnd + 0.1f, 0.40f, 13.0f } };
    int i = 0;
    while (i + 2 < (int)std::size(kAt) && kAt[i + 1].t <= t) ++i;
    const auto &a = kAt[i], &b = kAt[i + 1];
    const float k = sm(a.t, b.t, t);
    fold = mix(a.fold, b.fold, k); lift = deg(mix(a.lift, b.lift, k));
}
// One wing, measured from its root. The arm turns in the shoulder, the fingers close like a fan about the wrist, and what is
// far from the shoulder comes after. The far wing is the same one turned over, smaller and steeper.
V2 Wing(V2 p, const Pose& q, bool far_) {
    const float live = std::sin(q.t * 2.6f + (far_ ? 0.7f : 0.0f)), way = std::hypot(p.x, p.y), late = sm(300.0f, 1450.0f, way);
    float x = p.x - kWrist.x, y = p.y - kWrist.y, r = std::hypot(x, y), a = std::atan2(y, x);
    if (a < deg(-60.0f)) a += 2 * kPi;
    const float base = std::atan2(-kWrist.y, -kWrist.x), open = std::max(a - base, 0.0f), fold = mix(q.fold, q.fold_, sm(250.0f, 1000.0f, r));
    a -= open * 0.70f * fold;
    a += open * deg(3.0f) * std::sin(q.t * 3.1f - r * 0.0045f + (far_ ? 0.9f : 0.0f));                                  // the skin and fingers give in the wind
    r *= 1.0f - 0.10f * std::max(fold, 0.0f) * sm(0.2f, 1.0f, open);
    V2 v{ kWrist.x + std::cos(a) * r, kWrist.y + std::sin(a) * r };
    const float lift = mix(q.lift, q.lift_, late);
    v = Turn(v, { 0, 0 }, lift + deg(1.0f) * live + late * deg(1.6f) * live);
    v.x *= 1.0f - 0.10f * sm(deg(8.0f), deg(28.0f), lift);
    if (far_) v = Turn({ -v.x * 0.70f, v.y * 0.80f }, { 0, 0 }, deg(-15.0f) + deg(4.0f) * q.fold);
    const V2 o = Him(far_ ? kWingR : kWingL, q);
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


// One standing flame of his arms: `o` is its foot. The eight pictures follow one another without end.
void Flame(const Pen& p, V2 o, float wide, float tall, float turn, float t, float alpha) {
    if (alpha <= 0.004f) return;
    const float at = (t - 8.0f * std::floor(t / 8.0f)) * 0.99999f, f = at - std::floor(at), cw = kPart[pFlame][2] / 4.0f, ch = kPart[pFlame][3] / 2.0f, mid = 0.40f * tall;
    for (int k = 0; k < 2; ++k) {
        const int n = ((int)at + k) & 7;
        const float cell[1][7] = { { kPart[pFlame][0] + cw * (n % 4) + 1.0f, kPart[pFlame][1] + ch * (n / 4) + 1.0f, cw - 2.0f, ch - 2.0f, 0, 0, 1 } };
        Pen q = p;
        q.parts = cell;
        q.sprite(0, { o.x + std::sin(turn) * mid, o.y - std::cos(turn) * mid }, wide * 0.5f, tall * 0.5f, turn, kWhite, alpha * (k ? sm(0.0f, 0.75f, f) : 1.0f - sm(0.25f, 1.0f, f)));
    }
}
// A ball of fire at `age` 0 to 1: from white heat to smoke, one picture passing into the next.
void Fire(const Pen& p, V2 o, float r, float turn, float age, float alpha, float flat = 1.0f) {
    if (age <= 0.0f || age >= 1.0f || alpha <= 0.004f) return;
    const float at = age * 14.99f, f = at - std::floor(at), side = kPart[pFire][2] / 4.0f;
    for (int k = 0; k < 2; ++k) {
        const int n = (int)at + k;
        const float cell[1][7] = { { kPart[pFire][0] + side * (n % 4) + 1.0f, kPart[pFire][1] + side * (n / 4) + 1.0f, side - 2.0f, side - 2.0f, 0, 0, 1 } };
        Pen q = p;
        q.parts = cell;
        q.sprite(0, o, r, r * flat, turn, kWhite, alpha * (k ? sm(0.0f, 0.75f, f) : 1.0f - sm(0.25f, 1.0f, f)));
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float mat, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float bx = mat + ds.y * 0.066f;                                            // his own middle on the middle of the mat
    const float hit = t - kBlow, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.74f, 1.0f, out)), black = sm(0.08f, 0.62f, out), live = 1.0f - black;
    const float gather = sm(0.42f, 1.50f, t) * (1.0f - sm(-0.05f, 0.04f, hit)), go = sm(-0.09f, 0.06f, hit), blast = go * std::exp(-after * 1.7f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 6.0f);
    const float roar = sm(-0.02f, 0.08f, hit) * (1.0f - sm(0.62f, 0.95f, hit));                                         // how strongly the fire leaves his jaws
    const float flick = 0.5f + 0.28f * std::sin(t * 17.0f) + 0.22f * std::sin(t * 29.0f + 1.3f);

    Pose q;
    q.t = t;
    {
        Beat(t, q.fold, q.lift); Beat(t - 0.075f, q.fold_, q.lift_);
        const float settle = std::exp(-after * 4.6f) * std::sin(after * 14.0f), rest = sm(0.12f, 0.9f, hit), idle = 1.0f - gather;
        q.breath = 0.35f * std::sin(t * 2.4f) * idle + 1.0f * gather - 0.5f * go * (1.0f - rest);
        q.lean = -deg(3.0f) * sm(0.0f, 0.5f, t) * (1.0f - go) - deg(8.0f) * gather + deg(7.0f) * go * (1.0f - 0.55f * rest) - deg(1.5f) * settle + deg(0.8f) * std::sin(t * 1.9f);
        q.legs = deg(3.0f) * (1.0f - go) + deg(6.0f) * gather - deg(6.0f) * go * (1.0f - 0.5f * rest) + deg(1.6f) * std::sin(t * 1.9f + 1.0f);
        q.arm[0] = deg(-10.0f) * (1.0f - go) - deg(17.0f) * gather + deg(9.0f) * go * (1.0f - 0.4f * rest) + deg(1.8f) * std::sin(t * 2.2f) + deg(2.0f) * settle;
        q.arm[1] = deg(8.0f) * (1.0f - go) + deg(24.0f) * gather - deg(15.0f) * go * (1.0f - 0.4f * rest) - deg(3.0f) * settle + deg(1.6f) * std::sin(t * 2.0f + 1.2f);
        q.reach = -0.06f * gather + 0.07f * go * (1.0f - 0.5f * rest);
        q.whip = -0.35f * gather + 1.0f * blast + 0.15f * go; q.trail = 0.45f * gather - 0.8f * blast;
        const float s = 13.0f * flash * flash + 1.8f * gather * gather + 1.6f * roar;
        q.move = { 8.0f * std::sin(t * 1.5f) - 24.0f * gather + 26.0f * go * (1.0f - 0.7f * rest) + s * std::sin(t * 83.0f),
                   -1.3f * (q.lift_ - deg(12.0f)) * -60.0f + 22.0f * gather - 14.0f * go * (1.0f - rest) + s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.464f + 0.014f * t - 0.010f * gather + 0.034f * sm(-0.08f, 0.09f, hit) + 0.012f * flash - 0.02f * black;
    p.midx = kMid; p.midy = 1190.0f; p.ox = bx; p.oy = ds.y * 0.556f;
    dl->PushTexture(pic);
    const float dim = 0.955f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    // the storm stands still while he comes nearer
    Pen w = p; w.size = 0.50f;
    const float ground = w.below(), top = w.above(), left = kMid - bx / (w.size * w.u), right = kMid + (ds.x - bx) / (w.size * w.u);
    const V2 claw = ArmR(kClaw, q), fist = ArmL(kFist, q), eye = Him(kEye, q), chest = Him(kChest, q), jaws = Him(kJaws, q);
    const float heat = cl(0.55f * sm(0.02f, 0.30f, t) + 0.10f * std::sin(t * 7.0f) * live + 0.40f * gather + 0.55f * go * (1.0f - 0.25f * sm(0.5f, 1.2f, hit))) * (1.0f - sm(0.45f, 0.95f, out));
    const float burn = cl(0.30f * gather + go * (1.0f - 0.42f * sm(0.25f, 1.2f, hit))) * live;                              // how far the fire lights the storm
    const float storm = (0.42f * sm(0.0f, 0.4f, t) + 0.10f * gather + 0.40f * go) * live;

    // ---- the storm: cloud wound round him, violet far out, the fire's colours near the middle
    Air(w, pRound, { kMid, 1040 }, 2100, 1450, mix(kNight, { 0.30f, 0.08f, 0.16f }, burn), 0.95f * cl(storm * 1.5f));
    const auto whirl = [&](V2 o, float rx, float ry, float turn, float flip, float alpha, Tint in, Tint far_) {
        const float *m = kPart[pWhirl], ca = std::cos(turn), sa = std::sin(turn);
        w.part(pWhirl, 18, 16, kWhite, alpha, [&](V2& v, float& a, Tint& c) {
            const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * flip, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f, r = std::hypot(x, y);
            c = mix(in, far_, sm(0.12f, 0.80f, r));
            v = { o.x + (x * ca - y * sa) * rx, o.y + (x * sa + y * ca) * ry };
            a = w.inside(v, false);
        });
    };
    const float spin = 0.30f * t + 0.9f * sm(0.5f, kBlow, t) + 0.55f * sm(-0.05f, 0.9f, hit), pull = 1.0f - 0.16f * gather + 0.20f * go * (1.0f - std::exp(-after * 3.0f));
    whirl({ 1000, 1010 }, 1960 * pull, 1430 * pull, -0.6f * spin, 1.0f, 0.85f * storm, mix(Tint{ 0.46f, 0.27f, 0.70f }, { 1.0f, 0.44f, 0.26f }, burn), mix(Tint{ 0.28f, 0.17f, 0.50f }, { 0.54f, 0.20f, 0.36f }, burn));
    whirl({ 1000, 1040 }, 1330 * pull, 1040 * pull, -spin + 1.9f, 1.0f, 1.15f * storm, mix(Tint{ 0.54f, 0.30f, 0.76f }, { 1.0f, 0.78f, 0.44f }, burn), mix(Tint{ 0.34f, 0.19f, 0.58f }, { 0.86f, 0.30f, 0.26f }, burn));
    p.sprite(pRound, chest, 1050, 900, 0, mix({ 0.42f, 0.10f, 0.34f }, { 1.0f, 0.42f, 0.18f }, burn), (0.14f * gather + 0.36f * blast + 0.10f * go) * live);
    Haze(w, 5, 8, t * 0.8f, left + 260, right - 260, 1500, top + 250, 950, 300, 3.0f, kViolet, mix(kNight, kCrimson, 0.25f + 0.3f * burn), 0.30f * storm, 420.0f * blast, true);

    // ---- the fire that bursts out behind him and rolls away into smoke
    if (hit > -0.03f) for (int i = 0; i < 64; ++i) {
        const float x = hit + 0.03f - 0.30f * rnd(61, i) * rnd(67, i), life = 0.80f + 0.60f * rnd(62, i), f = x / life;
        if (f <= 0.0f || f >= 1.0f) continue;
        const float a = 2 * kPi * rnd(63, i) + 0.4f * i, far_ = (160.0f + 960.0f * rnd(64, i)) * (1.0f - std::exp(-f * 3.4f)), r = (230.0f + 190.0f * rnd(65, i)) * (0.60f + 1.0f * f);
        const V2 o{ 1010.0f + std::cos(a + 0.5f * f) * far_ * 1.25f, 1090.0f + std::sin(a + 0.5f * f) * far_ * 0.86f - 150.0f * f * f };
        Fire(p, o, r, rnd(66, i) * 6.3f + 0.7f * f, 0.04f + 0.92f * f, 0.86f * p.inside(o, true) * live);
    }

    // ---- what light falls on him: a little of the storm's, then his own fire's
    const float seen = 0.13f + 0.17f * sm(0.05f, 0.5f, t) + 0.20f * gather + 0.68f * go, him = 1.0f - sm(0.52f, 0.86f, out);
    const auto shade = [&](V2 at, Tint& c, float body_) {
        const float a = std::hypot(at.x - claw.x, at.y - claw.y), b = std::hypot(at.x - fist.x, at.y - fist.y), d = std::hypot(at.x - jaws.x, at.y - jaws.y);
        const float warm = heat * (0.34f * std::exp(-a / 330.0f) + 0.30f * std::exp(-b / 330.0f)) * body_ + 0.45f * roar * std::exp(-d / 420.0f) * (0.8f + 0.2f * flick), k = seen * (1.0f - 0.20f * (1.0f - go) * sm(1400.0f, 1950.0f, at.y));
        const Tint sky = mix({ 0.86f, 0.80f, 1.16f }, { 1.06f, 0.97f, 0.97f }, go);
        c = { cl((k * sky.r + 0.62f * warm) * live), cl((k * sky.g + 0.32f * warm) * live), cl((k * sky.b + 0.14f * warm) * live) };
    };
    const float rim = cl(0.10f * sm(0.1f, 0.5f, t) + 0.42f * gather + 0.95f * go * (0.80f + 0.20f * flick) - 0.30f * sm(0.5f, 1.2f, hit)) * (1.0f - sm(0.30f, 0.80f, out));
    const auto body = [&](int id, int rimmed, int nx, int ny, float dark, auto&& move) {
        p.part(id, nx, ny, kWhite, him, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, 1.0f); c = { c.r * dark, c.g * dark, c.b * dark }; });
        if (rimmed >= 0) p.part(rimmed, nx, ny, kWhite, rim, [&](V2& o, float& a, Tint&) { o = move(o); a = 0.62f + 0.38f * std::sin(o.x * 0.006f + o.y * 0.004f - t * 8.0f); });
    };
    const auto glow = [&](int id, int nx, int ny, float k, auto&& move) {                                              // the heat itself: seen whatever light there is
        p.part(id, nx, ny, kWhite, cl(k * heat), [&](V2& o, float& a, Tint&) { a = 0.72f + 0.28f * std::sin(o.x * 0.012f + o.y * 0.010f - t * 9.0f); o = move(o); });
    };

    // ---- the wings, and the fire's light through their skin
    for (int i = 1; i >= 0; --i) {
        const float d = i ? 0.74f : 1.0f, cold = i ? 1.16f : 1.06f;
        p.part(pWing, 24, 22, kWhite, him, [&](V2& o, float& e, Tint& c) {
            const float r = std::hypot(o.x, o.y), root = i ? sm(90.0f, 230.0f, std::hypot(o.x - 45.0f, o.y - 215.0f)) : 1.0f;
            o = Wing(o, q, i == 1); shade(o, c, 0.4f);
            const float k = d * (1.0f - 0.30f * cl(q.fold) * sm(200.0f, 1100.0f, r)) * 1.08f;
            c = { cl(c.r * k), cl(c.g * k), cl(c.b * k * cold) }; e = p.inside(o, false) * root;
        });
        const float through = cl(0.60f * gather + 0.98f * go * (0.86f + 0.14f * flick) - 0.20f * sm(0.35f, 1.2f, hit)) * (1.0f - sm(0.25f, 0.75f, out)) * (i ? 0.88f : 1.0f);
        p.part(pWingLit, 24, 22, kWhite, through, [&](V2& o, float& e, Tint& c) {
            const float r = std::hypot(o.x + 200.0f, o.y + 200.0f), run = mix(0.36f, 1.0f, sm(0.0f, 420.0f, 200.0f + after * 5600.0f - r));        // it runs from the shoulder to the tips
            const float fall = 0.62f + 0.38f * std::exp(-r / 800.0f), wave = 0.84f + 0.16f * std::sin(r * 0.008f - t * 7.0f + i);
            c = { 1.0f, (0.70f + 0.30f * fall) * (1.0f - 0.24f * sm(0.3f, 1.2f, hit)), (0.80f + 0.20f * fall) * (1.0f - 0.3f * sm(0.3f, 1.2f, hit)) }; e = run * fall * wave;
            o = Wing(o, q, i == 1); e *= p.inside(o, false);
        });
    }
    Haze(w, 23, 6, t + 3.0f, left + 300, right - 300, 1700, 950, 850, 240, 2.8f, kViolet, mix(kNight, kCrimson, 0.35f), 0.30f * storm, 300.0f * blast, true);
    // ---- flames that stand on his arms and shoulders and are carried up and back
    const float alight = cl(0.95f * sm(0.55f, 1.35f, t) + 0.2f * go) * (1.0f - 0.45f * sm(0.6f, 1.2f, hit)) * (1.0f - sm(0.20f, 0.70f, out));
    const auto flames = [&](int seed, int count, bool front) {
        static constexpr V2 kL[] = { { 520, 1005 }, { 575, 1060 }, { 670, 1095 }, { 790, 1130 }, { 890, 1130 } }, kR[] = { { 1030, 1790 }, { 1130, 1740 }, { 1235, 1650 }, { 1270, 1530 }, { 1260, 1420 } };
        for (int i = 0; i < count; ++i) {
            const bool r = i & 1;
            const float at = ((i / 2) + 0.5f) / ((count + 1) / 2), k = rnd(seed, i), beat = 0.86f + 0.14f * std::sin(t * (6.0f + 3.0f * k) + i * 2.1f);
            V2 b = Along(r ? kR : kL, 5, at);
            b.y += front ? 34.0f : 12.0f;
            const V2 o = r ? ArmR(b, q) : ArmL(b, q);
            const float tall = (front ? 120.0f : 250.0f) * (0.75f + 0.5f * k) * beat * (0.55f + 0.45f * alight) * (1.0f + 0.35f * blast), lean = -deg(10.0f) * std::sin(t * 2.7f + i) - deg(16.0f) * go - 1.1f * blast * (r ? 0.3f : 0.5f);
            Flame(p, o, tall * (front ? 0.80f : 0.72f), tall, lean, t * (15.0f + 4.0f * k) + 8.0f * rnd(seed + 1, i), (front ? (r ? 0.38f * sm(0.15f, 0.5f, at) : 0.50f) : 0.95f) * alight);
        }
    };
    body(pTail, pRimTail, 14, 6, 0.95f, [&](V2 o) { return Tail(o, q); });
    body(pLegs, pRimLegs, 8, 10, 1.0f, [&](V2 o) { return Legs(o, q); });
    body(pLegL, pRimLegL, 10, 6, 1.0f, [&](V2 o) { return Knee(o, q); });
    flames(101, 14, false);

    // ---- himself
    body(pArmL, pRimArmL, 9, 7, 1.0f, [&](V2 o) { return ArmL(o, q); });
    glow(pHeatL, 6, 5, 1.0f, [&](V2 o) { return ArmL(o, q); });
    body(pBand, -1, 14, 14, 1.0f, [&](V2 o) { return Band(o, q); });
    body(pArmR, pRimArmR, 8, 10, 1.0f, [&](V2 o) { return ArmR(o, q); });
    glow(pHeatR, 5, 6, 1.0f, [&](V2 o) { return ArmR(o, q); });
    // ---- the fire from his jaws, behind his teeth and lips: it leaves them white, swells, turns up and becomes smoke
    if (hit > -0.02f && roar + out < 1.99f) {
        constexpr float kEvery = 0.0125f, kLife = 0.72f;
        const int last = (int)std::floor((hit + 0.02f) / kEvery), first = std::max(0, last - (int)(kLife / kEvery));
        for (int i = first; i <= last; ++i) {                                                                          // the oldest first
            const float born = i * kEvery - 0.02f, f = (hit - born) / kLife;
            if (f <= 0.0f || f >= 1.0f || born > 0.86f) continue;
            const float force = sm(-0.04f, 0.04f, born) * (1.0f - 0.75f * sm(0.50f, 0.86f, born)), k = rnd(71, i) - 0.5f, a = q.lean + deg(3.0f) + deg(22.0f) * k * (0.4f + f) - deg(16.0f) * f * f;
            const float d = 950.0f * (1.0f - std::exp(-f * 2.1f)) * (0.85f + 0.3f * rnd(72, i)) * (0.55f + 0.45f * force), r = (34.0f + 330.0f * std::pow(f, 0.72f)) * (0.75f + 0.5f * rnd(73, i)) * (0.55f + 0.45f * force);
            const V2 o{ jaws.x + std::cos(a) * d, jaws.y + std::sin(a) * d - 80.0f * f * f };
            if (i % 6 == 0) p.sprite(pRound, o, 1.5f * r + 60.0f, 1.2f * r + 40.0f, 0, mix(kGold, kCrimson, sm(0.2f, 0.8f, f)), 0.42f * force * (1.0f - f) * p.inside(o, true) * live);
            Fire(p, o, r * (1.55f - 0.5f * f), a + kPi * (i & 1) + 0.5f * k, 0.03f + 0.93f * f, 0.90f * force * p.inside(o, true) * live, 0.42f + 0.55f * f);
        }
        for (int i = 0; i < 3; ++i) {                                                                                  // its hot core, one long flame over another
            const float a = q.lean + deg(94.0f) + deg(3.5f) * std::sin(t * 13.0f + 2.1f * i), far_ = sm(-0.02f, 0.16f, hit);
            Flame(p, { jaws.x - 60.0f, jaws.y + 6.0f }, 150.0f + 85.0f * i, (330.0f + 170.0f * i) * far_, a, t * (23.0f + 3.0f * i) + 2.7f * i, (0.95f - 0.18f * i) * roar);
        }
        p.sprite(pRound, { jaws.x + 90, jaws.y }, 260, 190, 0, { 1.0f, 0.60f, 0.26f }, 0.50f * roar * (0.8f + 0.2f * flick));
    }
    body(pTorso, pRimTorso, 8, 8, 1.0f, [&](V2 o) { return Him(o, q); });
    glow(pHeatT, 4, 4, 0.9f, [&](V2 o) { return Him(o, q); });
    body(pFeelA, -1, 4, 22, 1.0f, [&](V2 o) { return Feeler(o, q, 0); });
    flames(131, 8, true);

    body(pFeelB, -1, 18, 14, 1.0f, [&](V2 o) { return Feeler(o, q, 1); });

    // ---- the light round what is hot, and his eye
    {
        const float e = heat * (0.45f + 0.55f * std::max(gather, blast)), stare = sm(0.06f, 0.24f, t) * (1.0f - sm(0.72f, 0.97f, out));
        p.sprite(pRound, ArmL({ 640, 1110 }, q), 380, 260, 0.4f, kGold, 0.26f * e);
        p.sprite(pRound, ArmR({ 1240, 1600 }, q), 270, 380, 0.2f, kGold, 0.28f * e);
        p.sprite(pRound, claw, 330, 290, 0, { 1.0f, 0.34f, 0.18f }, 0.42f * heat * std::max(gather, blast));
        p.sprite(pRound, fist, 330, 290, 0, { 1.0f, 0.34f, 0.18f }, 0.42f * heat * std::max(gather, blast));
        p.sprite(pRound, eye, 36, 21, 0.25f, { 1.0f, 0.70f, 0.20f }, 0.60f * stare); p.sprite(pRound, eye, 13, 7, 0.25f, { 1.0f, 0.96f, 0.74f }, 0.70f * stare);
        p.sprite(pRound, { jaws.x - 46, jaws.y + 4 }, 74, 50, 0, { 1.0f, 0.50f, 0.18f }, (0.50f * gather + 0.55f * roar) * live);
    }

    // ---- what he draws to him: mist and embers in long turns, into both claws and the jaws
    if (gather > 0.02f) {
        for (int i = 0; i < 26; ++i) {
            const float life = 0.62f + 0.25f * rnd(41, i), ph = t / life + rnd(42, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 43 + i;
            const V2 h = i % 3 == 0 ? fist : i % 3 == 1 ? claw : chest;
            const float a = rnd(43, n) * 2 * kPi + 2.0f * f * f, r = (720.0f + 520.0f * rnd(44, n)) * std::pow(1.0f - f, 1.25f) + 30.0f;
            const V2 o{ h.x + std::cos(a) * r * 1.2f, h.y + std::sin(a) * r * 0.85f };
            p.part(pMist0 + n % 3, 1, 1, mix(kViolet, { 0.86f, 0.24f, 0.26f }, f), 0.60f * gather * std::sin(kPi * cl(f * 1.02f)) * p.inside(o, true), [&](V2& v, float&, Tint&) {
                const float* m = kPart[pMist0 + n % 3];
                const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2 - 1) * (240.0f - 120.0f * f), y = ((v.y - m[5]) / (m[3] * m[6]) * 2 - 1) * (120.0f - 85.0f * f), b = a + 0.62f, c = std::cos(b), s = std::sin(b);
                v = { o.x + x * c - y * s, o.y + x * s + y * c };
            });
        }
        for (int i = 0; i < 60; ++i) {
            const float life = 0.42f + 0.22f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 41 + i;
            const V2 h = i % 3 == 0 ? fist : i % 3 == 1 ? claw : jaws;
            const float a = rnd(9, n) * 2 * kPi + 1.9f * f, r = mix(480.0f + 560.0f * rnd(10, n), 26.0f, f * f), len = (12.0f + 30.0f * f) * (0.6f + 0.7f * rnd(11, n));
            const V2 o{ h.x + std::cos(a) * r, h.y + std::sin(a) * r };
            p.sprite(pRound, o, len, 5.0f + 4.0f * rnd(12, n), a + 0.45f, i % 2 ? kGold : Tint{ 1.0f, 0.36f, 0.24f }, 0.85f * gather * sm(0.0f, 0.25f, f) * p.inside(o, true));
        }
    }
    // ---- embers: thrown off by the blow, then rising through the whole picture
    if (hit > 0.0f) for (int i = 0; i < 80; ++i) {
        const float x = hit - 0.10f * rnd(31, i), life = 0.7f + 0.8f * rnd(32, i), f = x / life;
        if (f <= 0.0f || f >= 1.0f) continue;
        const float a = rnd(33, i) * 2 * kPi, d = 330.0f + (300.0f + 950.0f * rnd(34, i)) * (1.0f - std::exp(-f * 3.2f));
        const V2 o{ chest.x + std::cos(a) * d * 1.2f + 40.0f * std::sin(6.0f * f + i), chest.y + std::sin(a) * d * 0.75f - 220.0f * f * f };
        p.sprite(pRound, o, 7.0f + 14.0f * (1.0f - f), 5.0f + 4.0f * rnd(35, i), a, i % 3 ? kGold : kPale, 0.9f * (1.0f - f) * sm(0.0f, 0.10f, f) * p.inside(o, true) * live);
    }
    for (int i = 0; i < 34; ++i) {
        const float life = 1.1f + 0.8f * rnd(51, i), ph = t / life + rnd(52, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ mix(left + 300, right - 150, rnd(53, n)) + 46.0f * std::sin(5.0f * f + n), mix(ground - 40, 900.0f, rnd(54, n)) - 480.0f * f };
        const float s = 4.0f + 4.5f * rnd(55, n);
        w.sprite(pRound, o, s, s, 0, i % 2 ? kGold : Tint{ 1.0f, 0.38f, 0.22f }, (0.25f * sm(0.1f, 0.6f, t) + 0.55f * go) * std::sin(kPi * f) * live * w.inside(o, true));
    }

    // ---- mist before and under him, thrown aside by the blow, lit by the fire
    const float lit = 0.34f + 0.16f * gather + 0.52f * burn;
    Haze(w, 31, 10, t, left, right, ground + 60, ground - 210, 900, 210, 2.8f, { kViolet.r * lit * 1.1f, kViolet.g * lit, kViolet.b * lit * 1.1f }, { 0.74f * lit, 0.20f * lit, 0.20f * lit }, 0.86f * sm(0.0f, 0.3f, t) * live, 420.0f * blast);
    Haze(p, 47, 5, t * 1.1f + 2.0f, 250, 1750, 2060, 1850, 620, 120, 2.2f, { kViolet.r * lit, kViolet.g * lit, kViolet.b * lit }, { 0.80f * lit, 0.26f * lit, 0.22f * lit }, 0.34f * sm(0.1f, 0.5f, t) * live, 260.0f * blast);
    if (out > 0.0f) Haze(w, 57, 10, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 900, 360, 1.6f, { 0.07f, 0.03f, 0.12f }, { 0.12f, 0.03f, 0.09f }, 0.55f * sm(0.0f, 0.5f, out) * (1.0f - 0.7f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::draganthis
