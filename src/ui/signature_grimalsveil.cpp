// ui/signature_grimalsveil.cpp: Necroidia Grimalsveil. Something vast stands in the mist, only the eye in its chest and
// the gem on its brow alight. Red comes up behind it and its tails uncoil across it. Its wings beat: the mist is thrown
// aside, and spines climb out of the ground. The gem draws all light in, the wings go up again and the great front claw
// waits small and closed under it. Then the ray goes out from one side of the screen to the other, and with it the wings come
// down and the claw is thrust right at us. At the end the mist closes, and the gem is the last to go.
#include "signature_grimalsveil.hpp"
#include "signature_pen.hpp"
#include <iterator>

namespace kaidan::signature_fx::grimalsveil {
namespace {
using namespace pen;
#include "grimalsveil_parts.inc"

constexpr float kStir = 0.42f;                         // red behind him, the tails uncoil
constexpr float kFirst = 1.42f;                        // the first beat of the wings is down
constexpr float kShine = 2.38f;                        // the gem's ray
constexpr float kLeave = 3.00f;                        // the mist closes
constexpr V2 kGem{ 1212, 541 };                        // where the painting's ray starts
constexpr V2 kBrow{ 1213, 424 };                       // the red stone above it
constexpr V2 kEye{ 1364, 1392 };
constexpr float kFloor = 2110.0f;
constexpr Tint kWhite{ 1, 1, 1 }, kPink{ 0.96f, 0.34f, 0.62f }, kMagenta{ 0.62f, 0.10f, 0.34f }, kPlum{ 0.26f, 0.05f, 0.17f }, kSalmon{ 0.92f, 0.36f, 0.36f }, kRed{ 1.0f, 0.10f, 0.12f }, kHot{ 1.0f, 0.86f, 0.88f }, kVoid{ 0.020f, 0.006f, 0.020f };

struct Pose {
    float t = 0;
    float lean = 0, head = 0, breath = 0;              // of all above the hips; of head and neck; how full his chest is
    float open = 0, down = 0, up = 0;                  // wings: 0 folded in, 1 as painted; how far beaten down and toward us; how far raised
    float open_ = 0, down_ = 0;                        // the same a moment ago: the ends of the blades come after
    float beat = 0;                                    // and the air in them
    float reach[2]{};                                  // hands, left and right on the screen: 0 drawn back and far off, 1 thrust at us
    float grip[2]{};                                   // how far the claws close
    float front = 0, clench = 0;                       // the great claw in front: 0 held back under him and far off, 1 thrust at us; how far it closes
    V2 shake{};
};

V2 All(V2 p, const Pose& q) { return { p.x + q.shake.x, p.y + q.shake.y }; }

// Neck, head and horns turn as one solid piece; so do the bones that hang from the horns.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float neck = std::max(sm(960.0f, 660.0f, at.y), sm(1316.0f, 1340.0f, at.x) * sm(812.0f, 790.0f, at.y));
    if (neck > 0.0f) p = Turn(p, { 1130, 960 }, q.head * neck);
    const float up = sm(1640.0f, 900.0f, at.y);
    p = Turn(p, { 1240, 1560 }, q.lean * up);
    const float chest = sm(760.0f, 980.0f, at.y) * sm(1560.0f, 1200.0f, at.y);
    p.x += (at.x - 1250.0f) * 0.016f * std::clamp(q.breath, -1.0f, 1.6f) * chest;
    p.y -= 9.0f * q.breath * up;
    return All(p, q);
}
// Two full beats: up, and down as the mist parts; up, and down as the ray goes out.
void Beat(float t, float& open, float& down, float& up) {
    static constexpr struct { float t, open, down, up; } kAt[] = {
        { 0.00f, 0.20f, 0, 0.1f }, { 0.50f, 0.45f, 0.10f, 0 }, { 1.05f, 0.00f, 0, 1 }, { kFirst + 0.03f, 1.00f, 1, 0 }, { 1.64f, 0.80f, 0.35f, 0 }, { 2.05f, 0.00f, 0, 1 },
        { kShine + 0.03f, 1.02f, 1, 0 }, { 2.72f, 0.96f, 0.25f, 0 }, { 2.90f, 0.84f, 0, 0.25f }, { kLeave, 0.92f, 0.15f, 0 }, { kEnd, 0.45f, 0, 0.2f } };
    int i = 0;
    while (i + 2 < (int)std::size(kAt) && kAt[i + 1].t <= t) ++i;
    const auto &a = kAt[i], &b = kAt[i + 1];
    const float k = sm(a.t, b.t, t);
    open = mix(a.open, b.open, k); down = mix(a.down, b.down, k); up = mix(a.up, b.up, k);
}
// A forearm with its wing: they turn at the elbow, and the blades trail behind the more the longer they are. Beaten
// down they come toward us, so they are seen shorter and not only lower.
V2 Wing(V2 p, const Pose& q, bool left) {
    const float side = left ? -1.0f : 1.0f;
    const V2 elbow{ left ? 330.0f : 2050.0f, 1400.0f }, at = p;
    const float far = std::hypot(at.x - elbow.x, at.y - elbow.y), out = sm(500.0f, 1900.0f, far), late = sm(250.0f, 1700.0f, far);
    const float fold = 1.0f - mix(q.open, q.open_, late), down = mix(q.down, q.down_, late);
    p = { elbow.x + (p.x - elbow.x) * (1.0f - 0.15f * down), elbow.y + (p.y - elbow.y) * (1.0f - 0.08f * down + 0.05f * q.up) };
    p = Turn(p, elbow, side * (deg(-12.0f) * fold + deg(17.0f) * down + q.beat * deg(1.0f) + out * (deg(-9.0f) * fold + deg(2.0f) * q.beat)));
    const float wide = side * (at.x - (left ? 260.0f : 2130.0f));                                                      // the outer blades close toward the arm
    if (wide > 0.0f) p.x -= side * wide * (0.42f * fold + 0.10f * down) * sm(0.0f, 260.0f, wide);
    p.y += 75.0f * q.down - 70.0f * q.up - 7.0f * q.breath;
    return All(p, q);
}
V2 Hand(V2 p, const Pose& q, bool left) {
    const float side = left ? -1.0f : 1.0f, reach = q.reach[left ? 0 : 1], grip = q.grip[left ? 0 : 1];
    const V2 wrist{ left ? 430.0f : 2010.0f, 800.0f }, palm{ left ? 640.0f : 1800.0f, 880.0f };
    const float d = std::hypot(p.x - palm.x, p.y - palm.y), tip = sm(90.0f, 330.0f, d) * sm(20.0f, 170.0f, -side * (p.x - wrist.x));
    p = { palm.x + (p.x - palm.x) * (1.0f - 0.12f * grip * tip), palm.y + (p.y - palm.y) * (1.0f - 0.12f * grip * tip) };
    p = Turn(p, palm, side * deg(-6.0f) * grip * tip);
    p = Turn(p, wrist, side * deg(6.0f) * (0.7f - reach));
    const float k = mix(0.92f, 1.08f, reach);
    const V2 base = Wing(wrist, q, left);                                                                               // it goes with the wrist but does not turn with the wing
    return { base.x + (p.x - wrist.x) * k, base.y + (p.y - wrist.y) * k };
}
// The upper arm hangs between the shoulder, which stays, and the elbow, which goes with the wing.
V2 Arm(V2 p, const Pose& q, bool left) {
    const float k = left ? sm(660.0f, 400.0f, p.x) : sm(1730.0f, 1990.0f, p.x);
    const V2 a = All({ p.x, p.y - 7.0f * q.breath }, q), b = Wing(p, q, left);
    return { mix(a.x, b.x, k), mix(a.y, b.y, k) };
}
// The great claw in front, in perspective. Held back it is small and close under the belly. Thrust at us it is large, the
// claws in front, which are nearest, the most, and those behind it less.
V2 Front(V2 p, const Pose& q) {
    const V2 root{ 890, 1500 }, palm{ 900, 1700 };
    const float claws = sm(1480.0f, 1680.0f, p.y), f = q.front;
    const V2 joint{ p.x < 900.0f ? 640.0f : 1150.0f, 1870 };                                                             // the two claws behind hang from here
    const float behind = 1.0f - 0.28f * cl(f) * sm(1880.0f, 2070.0f, p.y);
    p = { joint.x + (p.x - joint.x) * behind, joint.y + (p.y - joint.y) * behind };
    p.x = palm.x + (p.x - palm.x) * (1.0f - 0.10f * q.clench * claws);                                                  // closing: the claws come together and under
    p.y -= 34.0f * q.clench * claws * sm(120.0f, 420.0f, std::fabs(p.x - palm.x));
    p = Turn(p, root, deg(5.0f) * (1.0f - f) - deg(2.0f) * f);
    const float k = mix(0.82f, mix(1.10f, 1.48f, claws), f);
    return All({ root.x + (p.x - root.x) * k + mix(60.0f, -50.0f, f), root.y + (p.y - root.y) * k + mix(-20.0f, -130.0f, f) - 4.0f * q.breath * (1.0f - cl(f)) }, q);
}

// Wide light that is gone before it reaches the sides of the screen.
void Air(const Pen& p, V2 o, float rx, float ry, Tint c, float alpha) {
    const float* m = kPart[pRound];
    const float w = ImGui::GetIO().DisplaySize.x;
    p.part(pRound, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
        v = { o.x + ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * rx, o.y + ((v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f) * ry };
        const float x = p.at(v).x;
        a = sm(0.0f, 0.16f * w, x) * sm(w, 0.84f * w, x);
    });
}
// Mist: wide soft banks that drift sideways, swell, thin out and are followed by others. `part_` opens a gap round `mid`.
void Haze(const Pen& p, int seed, int count, float t, float x0, float x1, float y0, float y1, float wide, float tall, float life, Tint a, Tint b, float alpha, float push = 0.0f, bool head = false) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.2f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 29 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), way = i & 1 ? 1.0f : -1.0f, w = wide * (0.75f + 0.5f * k) * (0.85f + 0.35f * f), h = tall * (0.75f + 0.5f * g) * (0.80f + 0.45f * f);
        V2 o{ mix(x0, x1, (i + rnd(seed + 3, n)) / count) + way * 260.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 110.0f * f };
        o.x += push * (o.x < 1080.0f ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
}

// A line that leaves `root` along `dir`, writhes and curls. `grown` 0 to 1 is how much of it there is.
constexpr int kJoints = 40;
void Coil(V2* v, V2 root, float dir, float length, float curl, float t, float phase, float grown, float wave) {
    V2 o = root;
    const float step = length * grown / kJoints;
    for (int i = 0; i <= kJoints; ++i) {
        v[i] = o;
        const float k = (float)i / kJoints * grown;
        const float a = dir + wave * (0.42f * std::sin(t * 1.25f + phase - k * 4.6f) * (0.2f + 0.8f * k) + 0.16f * std::sin(t * 2.2f + phase * 1.7f - k * 8.5f) * k) + curl * (k * k * 1.25f + 0.40f * k);
        o = { o.x + std::cos(a) * step, o.y + std::sin(a) * step };
    }
}
// A strip of the picture laid along such a line. `flip`: its other side outward. `tint(k)` gives colour and strength along it.
template <class F>
void Strip(const Pen& p, int id, const V2* v, float width, bool flip, float alpha, F&& tint, bool head = true) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
    if (flip) std::swap(v0, v1);
    p.dl->PrimReserve(kJoints * 6, (kJoints + 1) * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i < kJoints; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i <= kJoints; ++i) {
        const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, kJoints)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / kJoints, w = 0.5f * width;
        float e = 1.0f;
        const Tint c = tint(k, e);
        const ImU32 col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * e * p.inside(v[i], head)));
        const float u = (s[0] + 0.5f + (s[2] - 1.0f) * k) / kAtlasW;
        p.dl->PrimWriteVtx(p.at({ v[i].x + dy / d * w, v[i].y - dx / d * w }), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at({ v[i].x - dy / d * w, v[i].y + dx / d * w }), { u, v1 }, col);
    }
}
V2 On(const V2* v, float k) {
    const float at = cl(k) * kJoints;
    const int j = std::min((int)at, kJoints - 1);
    return { mix(v[j].x, v[j + 1].x, at - j), mix(v[j].y, v[j + 1].y, at - j) };
}
// One spine: a sheath of pink mist, and bones that float in it one behind the other, great ones below and small ones toward the tip.
void Spine(const Pen& p, const V2* v, float length, float size, bool flip, float t, float phase, Tint c, float alpha, float glow) {
    if (alpha <= 0.01f) return;
    Strip(p, pSheath0, v, size * 330.0f, flip, 0.62f * alpha * glow, [&](float k, float& e) { e = 0.8f + 0.2f * std::sin(t * 3.0f + phase - k * 9.0f); return Tint{ 0.80f * c.r + 0.1f, 0.62f * c.g, 0.78f * c.b }; }, false);
    Strip(p, pSheath1, v, size * 215.0f, !flip, 0.60f * alpha * glow, [&](float k, float& e) { e = 0.75f + 0.25f * std::sin(t * 4.1f + phase * 2.0f + k * 7.0f); return c; }, false);
    static constexpr int kBig[] = { pBone9, pBone8, pBone7, pBone6, pBone5 }, kSmall[] = { pBone2, pBone4, pBone1, pBone5, pBone3 };
    static constexpr int kMost = 52;
    struct { V2 o; float turn, s; int id; } b[kMost];
    int n = 0;
    float at = 40.0f * size;
    while (n < kMost && at < length * 0.955f) {
        const float k = at / length, s = size * mix(1.0f, 0.36f, std::pow(k, 0.85f));
        const int id = k < 0.45f ? kBig[n % 5] : kSmall[n % 5];
        const float wide = kPart[id][2] * kPart[id][6] * s;
        const V2 o = On(v, (at + wide * 0.45f) / length), e = On(v, (at + wide * 0.45f) / length + 0.02f), a = On(v, (at + wide * 0.45f) / length - 0.02f);
        const float bob = 5.0f * s * std::sin(t * 2.6f + phase + n * 1.3f);
        const float dx = e.x - a.x, dy = e.y - a.y, d = std::max(std::hypot(dx, dy), 0.01f);
        b[n++] = { { o.x - dy / d * bob, o.y + dx / d * bob }, std::atan2(-dy, -dx) + deg(3.0f) * std::sin(t * 2.1f + n * 2.2f + phase), s, id };
        at += wide * 0.80f;
    }
    for (int i = n - 1; i >= 0; --i) {
        const float ca = std::cos(b[i].turn) * b[i].s, sa = std::sin(b[i].turn) * b[i].s, f = flip ? -1.0f : 1.0f;
        const float in = p.inside(b[i].o, true);
        p.part(b[i].id, 1, 1, c, alpha * in, [&](V2& q, float&, Tint&) { q = { b[i].o.x + q.x * ca - f * q.y * sa, b[i].o.y + q.x * sa + f * q.y * ca }; });
    }
}

// The eye in his chest never rests: it stares, then is somewhere else at once. Twice it blinks.
void Look(float t, V2& o, float& shut) {
    static constexpr struct { float t, x, y; } kAt[] = {
        { 0.00f, 0, 0 }, { 0.62f, -13, -22 }, { 0.80f, 12, -8 }, { 1.12f, 9, 26 }, { 1.27f, -12, 18 }, { 1.50f, 2, -30 }, { 1.66f, 13, 2 }, { 1.74f, -13, 6 }, { 1.98f, -4, 30 }, { 2.10f, 11, -20 }, { 2.26f, 0, 0 },
        { 2.86f, -13, -12 }, { 2.95f, 13, -16 }, { 3.20f, 10, 22 }, { 3.33f, -10, 28 }, { 3.52f, 0, -4 } };
    int i = 0;
    while (i + 1 < (int)std::size(kAt) && kAt[i + 1].t <= t) ++i;
    const float k = i ? sm(0.0f, 0.045f, t - kAt[i].t) : 1.0f;
    const auto& a = kAt[i ? i - 1 : 0];
    o = { mix(a.x, kAt[i].x, k) + 0.9f * std::sin(t * 57.0f), mix(a.y, kAt[i].y, k) + 1.2f * std::sin(t * 43.0f) };
    const auto blink = [&](float at) { return t < at ? 0.0f : sm(0.0f, 0.055f, t - at) * (1.0f - sm(0.085f, 0.20f, t - at)); };
    shut = std::max({ blink(0.98f), blink(2.66f), blink(2.90f) * 0.0f, 1.0f - sm(0.50f, 0.74f, t) });
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.32f, t) * (1.0f - sm(0.72f, 1.0f, out));
    const float stir = t - kStir, first = t - kFirst, shine = t - kShine;
    const float blow = first < 0.0f ? 0.0f : std::exp(-first * 3.4f), flash = shine < 0.0f ? 0.0f : std::exp(-shine * 4.6f);
    const float gust = blow + 0.8f * sm(-0.10f, 0.06f, shine) * std::exp(-std::max(shine, 0.0f) * 2.4f);              // the air that both beats throw aside
    const float draw = sm(-0.46f, -0.05f, shine) * (1.0f - sm(-0.02f, 0.02f, shine));                                  // the gem draws light in
    const float ray = sm(-0.02f, 0.05f, shine) * (0.52f * (1.0f - sm(0.75f, 1.25f, shine)) + 0.48f * std::exp(-std::max(shine, 0.0f) * 2.6f));
    const float close = sm(0.0f, 0.62f, out), black = sm(0.30f, 0.74f, out);
    const float glow = (0.42f * sm(0.0f, 0.75f, stir) + 0.40f * sm(-0.02f, 0.22f, first) + 0.18f * sm(0.0f, 0.12f, shine)) * (1.0f - 0.30f * draw);

    Pose q;
    q.t = t;
    q.breath = 0.6f * std::sin(t * 2.0f) + 1.3f * sm(-0.40f, 0.0f, shine) * (1.0f - sm(0.0f, 0.5f, shine));
    {
        float none;
        Beat(t, q.open, q.down, q.up);
        Beat(t - 0.085f, q.open_, q.down_, none);
        q.beat = 0.45f * std::sin(t * 2.3f);
        // The great claw: held back, small and closed, until the gem breaks. It comes out once, as the ray does, and stays out.
        const float thrust = std::pow(cl((shine + 0.27f) / 0.27f), 2.2f), held = std::max(shine, 0.0f);
        q.front = thrust + 0.05f * (1.0f - std::exp(-held * 5.0f));
        q.clench = mix(0.95f, -0.45f, sm(0.25f, 1.0f, thrust)) + 0.04f * std::sin(t * 2.7f);
        for (int i = 0; i < 2; ++i) {
            const float w = t + i * 1.1f;
            q.reach[i] = 0.35f + 0.10f * std::sin(w * 1.6f) + 0.40f * sm(-0.02f, 0.22f, first) * (1.0f - 0.8f * draw) + 0.30f * sm(-0.05f, 0.16f, shine) - 0.5f * close;
            q.grip[i] = 0.75f * (1.0f - sm(-0.04f, 0.12f, first)) + 0.9f * draw + 0.12f * std::sin(w * 2.7f) + 0.5f * close;
        }
        q.head = deg(0.9f) * std::sin(t * 1.4f) + deg(2.0f) * std::sin(kPi * cl(first / 0.5f)) + deg(2.6f) * sm(-0.44f, -0.08f, shine) * (1.0f - sm(-0.03f, 0.10f, shine)) - deg(2.0f) * std::sin(kPi * cl(shine / 0.9f));
        q.breath += 2.6f * q.down - 1.6f * q.up;                                                                  // the beat lifts him
        q.lean = deg(1.6f) * thrust * std::exp(-held * 1.4f) - deg(1.1f) * sm(0.10f, 0.55f, first) * (1.0f - thrust) + deg(0.5f) * std::sin(t * 1.1f + 1.0f);
        const float s = 4.0f * blow * blow + 14.0f * flash * flash;
        q.shake = { s * std::sin(t * 79.0f), s * std::sin(t * 93.0f + 1.0f) };
    }

    // From far off he comes nearer; the blow and the ray each bring him nearer still. All of him is on the screen all the time.
    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.312f, 0.345f, sm(0.0f, kFirst, t)) + 0.026f * sm(-0.03f, 0.16f, first) + 0.005f * blow + 0.009f * sm(-0.02f, 0.10f, shine) + 0.004f * sm(0.0f, 1.2f, shine);
    p.midx = 1180.0f; p.midy = 1000.0f;
    p.ox = bx; p.oy = ds.y * mix(0.520f, 0.542f, sm(0.2f, kFirst, t));
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = 1180.0f - bx / (p.size * p.u), right = 1180.0f + (ds.x - bx) / (p.size * p.u);      // he stands before the board, not in the middle of the screen
    const V2 gem = Him(kGem, q), eye = Him(kEye, q);

    // ---- the red sky of the painting comes up behind him, clouds in it
    const float sky = glow * (1.0f - black);
    Air(p, { 1200, 900 }, 2500, 1700, { 0.36f, 0.03f, 0.11f }, 0.75f * sky);
    Air(p, { 1200, 560 }, 1900, 1200, { 0.74f, 0.20f, 0.27f }, 0.70f * sky);
    Air(p, { 1210, 520 }, 1250, 900, kSalmon, 0.66f * sky);
    Air(p, { 1210, 420 }, 700, 560, { 1.0f, 0.62f, 0.58f }, 0.40f * sky);
    Haze(p, 13, 7, t * 0.7f + 2.0f, 150, 2250, 1000, top + 200, 640, 210, 3.8f, { 0.52f, 0.12f, 0.22f }, { 0.98f, 0.58f, 0.56f }, 0.62f * sky, 0.0f, true);
    Haze(p, 5, 9, t * 0.8f, left + 300, right - 200, 1300, top + 120, 950, 340, 3.6f, { 0.88f, 0.36f, 0.42f }, { 0.60f, 0.14f, 0.28f }, 0.62f * sky, 0.0f, true);
    if (shine > 0.0f) p.sprite(pRays, gem, 2300, 2300, 0.12f * t, { 1.0f, 0.42f, 0.44f }, 0.62f * (0.35f * ray + 0.65f * flash));

    // ---- his tails, far behind, uncoiling over the whole of it
    {
        static constexpr struct { float x, y, dir, len, curl, width, late, near_; } kTails[] = {
            { 1500, 1330, -22, 3500, -4.9f, 340, 0.00f, 1.0f }, { 880, 1380, -168, 3050, 2.9f, 310, 0.10f, 1.0f },
            { 1750, 1450, 4, 2900, -2.7f, 290, 0.24f, 0.8f }, { 660, 1500, 168, 3100, 4.6f, 290, 0.18f, 0.8f },
            { 1250, 1000, -52, 2700, 2.2f, 250, 0.32f, 0.6f }, { 1120, 1000, -118, 2600, -2.6f, 250, 0.36f, 0.6f } };
        V2 v[kJoints + 1];
        for (int i = (int)std::size(kTails) - 1; i >= 0; --i) {
            const auto& a = kTails[i];
            const float grown = 0.24f + 0.50f * sm(0.0f, 1.0f, stir - a.late) + 0.26f * sm(-0.05f, 0.5f, first - a.late * 0.5f);
            Coil(v, { a.x, a.y }, deg(a.dir), a.len, a.curl * (0.85f + 0.10f * std::sin(t * 0.9f + i)) + (a.curl > 0 ? 0.5f : -0.5f) * close, t, i * 1.9f, grown, 1.0f + 0.5f * blow);
            const float lit = 0.34f + 0.52f * glow + 0.20f * flash;
            Strip(p, pTail, v, a.width, a.curl < 0.0f, 0.90f * sm(0.0f, 0.5f, stir - a.late * 0.5f) * (1.0f - black), [&](float k, float& e) {
                e = sm(0.0f, 0.12f, k);
                const float far = 1.0f - 0.30f * (1.0f - a.near_);
                return Tint{ lit * far, lit * far * 0.66f, lit * far * 0.76f };
            });
        }
    }
    Haze(p, 23, 8, t + 3.0f, left + 200, right - 200, 1500, 500, 950, 330, 3.2f, { 0.74f, 0.24f, 0.32f }, { 0.44f, 0.08f, 0.22f }, 0.40f * sky, 0.0f, true);     // the air between them and him

    // ---- the spines that rise behind him, half in the mist
    const auto spine = [&](V2 root, float dir, float len, float curl, float size, bool flip, float phase, float late, Tint c, float alpha) {
        const float g = sm(0.0f, 0.62f, first - late), sink = 1.0f - 0.55f * close;
        if (g <= 0.02f) return;
        V2 v[kJoints + 1];
        const float grown = (g + 0.05f * std::sin(kPi * cl((first - late) / 0.9f))) * sink;
        Coil(v, root, deg(dir), len, curl, t * 0.9f, phase, grown, 0.8f);
        const float lit = 1.0f + 0.25f * flash;
        Spine(p, v, len * grown, size, flip, t, phase, { cl(c.r * lit), cl(c.g * lit), cl(c.b * lit) }, alpha * (1.0f - sm(0.45f, 0.80f, out)), 0.75f + 0.25f * ray);
    };
    spine({ 330, ground + 120 }, -112, 1550, 1.3f, 0.80f, false, 0.7f, 0.16f, { 0.62f, 0.44f, 0.56f }, 0.90f);
    spine({ 2060, ground + 120 }, -66, 1600, -1.4f, 0.80f, true, 2.9f, 0.20f, { 0.62f, 0.44f, 0.56f }, 0.90f);
    Haze(p, 41, 8, t, left, right, ground - 60, ground - 700, 950, 360, 3.4f, kPlum, kMagenta, 0.62f * sm(0.0f, 0.6f, t) * (1.0f - black), 260.0f * gust);

    // ---- he himself. In the dark he is a shape; the red behind and below lights him, and the ray runs over him from the gem out
    const float seen = 0.13f + 0.34f * sm(0.05f, 0.9f, stir) + 0.33f * sm(-0.02f, 0.18f, first) - 0.22f * draw, him = 1.0f - sm(0.56f, 0.82f, out), wave = std::max(shine, 0.0f) * 3600.0f;
    const auto shade = [&](V2 at, Tint& c) {
        const float d = std::hypot(at.x - kGem.x, (at.y - kGem.y) * 1.2f), run = shine > 0.0f ? std::exp(-std::pow((d - wave) / 420.0f, 2.0f)) * std::exp(-shine * 1.8f) : 0.0f;
        const float lit = shine > 0.0f ? sm(wave, wave - 500.0f, d) * (0.30f * ray) : 0.0f, near_ = draw * std::exp(-d / 520.0f), low = sm(1250.0f, 2050.0f, at.y);
        const float k = (seen + 0.62f * run + lit + 0.40f * near_) * (1.0f - black);
        const float r = k * (1.0f + 0.10f * low) + 0.16f * blow * low + 0.06f * run, g = k * (1.0f - 0.16f * low) * mix(0.86f, 1.0f, sm(0.0f, 0.6f, first + 0.3f)) - 0.05f * run;
        c = { cl(r), cl(g), cl(k * (1.0f - 0.04f * low)) };
    };
    const auto body = [&](int id, int nx, int ny, auto&& move, float dark = 1.0f) {
        p.part(id, nx, ny, kWhite, him, [&](V2& o, float&, Tint& c) { shade(o, c); c = { c.r * dark, c.g * dark * std::min(1.0f, 0.70f + 0.30f * dark), c.b * dark }; o = move(o); });
    };
    for (int i = 0; i < 2; ++i) body(i ? pWingR : pWingL, 12, 18, [&](V2 o) { return Wing(o, q, !i); });
    for (int i = 0; i < 2; ++i) body(i ? pArmR : pArmL, 9, 7, [&](V2 o) { return Arm(o, q, !i); });
    body(pHaunch, 6, 6, [&](V2 o) { return All({ o.x, o.y - 7.0f * q.breath * sm(1700.0f, 1200.0f, o.y) }, q); });
    body(pLeg, 4, 4, [&](V2 o) { return All(o, q); }, 0.92f);
    body(pBody, 18, 24, [&](V2 o) { return Him(o, q); });

    // ---- the eye in his chest: ball, iris, lids, and the flesh round it over them
    {
        V2 look; float shut;
        Look(t, look, shut);
        const float wake = 0.10f + 0.42f * sm(0.50f, 1.35f, t) + 0.48f * sm(-0.04f, 0.30f, first);                        // it wakes with him: a dull ember at first, alight from the first beat on
        const float on = him, k = mix(0.80f, 1.0f, std::max(glow, flash)) * wake * (1.0f - 0.9f * black);
        const Tint c{ k, k, k };
        p.part(pIris, 1, 1, c, on, [&](V2& o, float&, Tint&) { o = Him({ 1362.0f + (o.x - 50.0f) * 0.86f + look.x, 1390.0f + (o.y - 50.0f) + look.y }, q); });
        p.part(pGlint, 1, 1, c, on, [&](V2& o, float&, Tint&) { o = Him({ 1355.0f + (o.x - 50.0f) + look.x * 0.45f, 1368.0f + (o.y - 50.0f) + look.y * 0.45f }, q); });
        if (shut > 0.01f) for (int i = 0; i < 2; ++i) {
            const float side = i ? 1.0f : -1.0f;
            p.part(i ? pLidR : pLidL, 3, 12, { k * 0.9f, k * 0.9f, k * 0.9f }, on, [&](V2& o, float&, Tint&) {
                const float s = cl((o.y - 1296.0f) / 186.0f), mid = 1367.0f - 5.0f * std::sin(kPi * s), w = 42.0f * std::pow(std::max(std::sin(kPi * std::pow(s, 0.96f)), 0.0f), 0.80f) + 2.0f, rim = mid + side * w;
                o = Him({ mix(rim, o.x, shut), o.y }, q);
            });
        }
        body(pRim, 3, 5, [&](V2 o) { return Him(o, q); });                                                                  // lit just as the body is, or its outline would show; the glow is all round and soft
        const float e = on * wake * (1.0f - 0.72f * shut) * (1.0f - black) * (0.88f + 0.12f * std::sin(t * 5.0f));
        p.sprite(pRound, eye, 170, 270, 0, kRed, (0.30f + 0.12f * blow + 0.12f * flash) * e);
        p.sprite(pRound, eye, 330, 430, 0, kRed, (0.17f + 0.08f * blow + 0.08f * flash) * e);
        p.sprite(pRound, eye, 640, 720, 0, kRed, (0.08f + 0.08f * blow) * e);
    }
    for (int i = 0; i < 2; ++i) body(i ? pHandR : pHandL, 10, 8, [&](V2 o) { return Hand(o, q, !i); });

    // ---- what the air does: at the first beat the mist goes out to both sides; when the claw comes it bursts from under it, red
    const auto burst = [&](float u, V2 o, float red, float strong, int seed) {
        if (u < -0.03f || u > 0.9f) return;
        const float hot = u < 0.0f ? 0.0f : std::exp(-u * 3.4f), k = cl(u / 0.85f), go = 1.0f - std::pow(1.0f - k, 2.6f);
        if (red > 0.0f) {
            Air(p, o, 1700 + 900 * (1.0f - hot), 460, kRed, 0.60f * hot * red);
            p.sprite(pRound, o, 760, 210, 0, { 1.0f, 0.56f, 0.60f }, 0.50f * hot * hot * red);
        }
        for (int i = 0; i < 16; ++i) {
            const float side = i & 1 ? 1.0f : -1.0f, r = rnd(seed, i), w = mix(260.0f, 620.0f, r) * (0.5f + 1.0f * go);
            const V2 c{ o.x + 200.0f * go + side * mix(240.0f, 2100.0f, go) * mix(0.45f, 1.1f, rnd(seed + 1, i)), kFloor + 40.0f - mix(20.0f, 330.0f, rnd(seed + 2, i)) * (0.3f + 0.7f * go) };
            p.sprite(pMist0 + i % 3, c, w * 1.5f, w * 0.60f, side * -0.18f, mix(kPink, kMagenta, r), strong * std::sin(kPi * std::pow(k, 0.45f)) * p.inside(c, false));
        }
    };
    burst(first, { 1080, kFloor - 60.0f }, 0.35f, 0.34f, 61);
    burst(shine, { 900, kFloor - 90.0f }, 1.0f, 0.42f, 64);

    // ---- in front of him: the great spines on both sides, the mist they rise out of, chips of stone hanging in it
    Haze(p, 71, 9, t + 5.0f, left, right, ground + 40, ground - 330, 1000, 300, 3.0f, kMagenta, { 0.80f, 0.20f, 0.46f }, 0.62f * (0.35f * sm(0.0f, 0.5f, t) + 0.65f * glow) * (1.0f - black), 330.0f * gust);
    Haze(p, 131, 7, t * 1.1f + 1.0f, 300, 2100, ground + 10, ground - 250, 760, 210, 2.8f, kMagenta, { 0.80f, 0.22f, 0.44f }, 0.70f * (0.30f * sm(0.1f, 0.6f, t) + 0.70f * glow) * (1.0f - black) * (1.0f - 0.7f * blow));      // thickest round his feet
    // the board leaves less room on his right: there they stand closer and lean in over his wing
    const float roomL = std::min(1180.0f - left, 3000.0f), roomR = std::min(right - 1180.0f, 3000.0f);
    spine({ 1180.0f - std::min(roomL * 0.62f, 1750.0f), ground + 160 }, -98, 2650, 1.30f, 1.0f, false, 1.6f, 0.00f, { 0.95f, 0.82f, 0.93f }, 1.0f);
    spine({ 1180.0f + std::min(roomR * 0.84f, 1750.0f), ground + 160 }, -74, 1950, -1.45f, 1.0f, true, 4.4f, 0.06f, { 0.95f, 0.82f, 0.93f }, 1.0f);
    spine({ 1180.0f - std::min(roomL * 0.86f, 2550.0f), ground + 200 }, -70, 1900, -1.6f, 1.15f, true, 3.1f, 0.10f, { 0.80f, 0.62f, 0.76f }, 1.0f);
    spine({ 1180.0f - std::min(roomL * 0.34f, 900.0f), ground + 220 }, -122, 1000, -1.7f, 1.10f, false, 0.4f, 0.16f, { 0.80f, 0.62f, 0.76f }, 1.0f);
    spine({ 1180.0f + std::min(roomR * 0.52f, 1050.0f), ground + 220 }, -58, 950, 1.7f, 1.10f, true, 5.7f, 0.14f, { 0.80f, 0.62f, 0.76f }, 1.0f);
    // the great claw is in front of all that; as it shoots out it leaves a trace of itself behind
    {
        const float speed = sm(-0.24f, -0.10f, shine) * (1.0f - sm(0.0f, 0.10f, shine)), near_ = cl(q.front), dark = mix(0.66f, 1.24f, near_);
        p.sprite(pRound, Front({ 900, 1690 }, q), mix(420.0f, 900.0f, near_), mix(260.0f, 470.0f, near_), 0, kVoid, mix(0.42f, 0.55f, near_) * him * (1.0f - black));      // its shadow on him
        if (speed > 0.01f) for (int i = 3; i > 0; --i) {
            Pose g = q;
            g.front = std::max(q.front - 0.11f * i * speed, 0.0f);
            p.part(pFoot, 10, 8, { 0.55f, 0.20f, 0.36f }, him * 0.15f * (4 - i) * speed, [&](V2& o, float&, Tint&) { o = Front(o, g); });
        }
        body(pFoot, 16, 14, [&](V2 o) { return Front(o, q); }, dark);
    }
    for (int i = 0; i < 26; ++i) {
        const float life = mix(1.7f, 3.0f, rnd(80, i)), ph = t / life + rnd(81, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ mix(left + 100, right - 100, rnd(82, n)) + 60.0f * std::sin(t * 1.2f + i), mix(ground, 700.0f, rnd(83, n)) - f * mix(200.0f, 620.0f, rnd(84, n)) - 120.0f * blow };
        const float r = mix(5.0f, 12.0f, rnd(85, n)), e = std::sin(kPi * std::pow(f, 0.7f)) * glow * (1.0f - black) * p.inside(o, true);
        if (i % 3) p.sprite(pSmoke0 + (n & 1), o, r * 2.2f, r * 1.2f, f * 4.0f + i, { 0.10f, 0.03f, 0.07f }, 0.95f * e);
        else { p.sprite(pRound, o, r * 3.2f, r * 3.2f, 0, kPink, 0.42f * e); p.sprite(pRound, o, r * 0.8f, r * 0.8f, 0, kHot, 0.8f * e); }
    }
    Haze(p, 97, 8, t + 2.0f, left, right, ground + 90, ground - 130, 950, 250, 2.7f, { 0.72f, 0.16f, 0.42f }, { 0.94f, 0.36f, 0.60f }, 0.52f * glow * (1.0f - black), 260.0f * gust);

    // ---- the gem. A glint with a short ray like the painting's; it draws the light in; then the ray goes out to both ends of the screen
    const auto stone = [&](float a) {
        const float idle = sm(0.12f, 0.50f, t) * (0.62f + 0.18f * std::sin(t * 6.0f) + 0.10f * std::sin(t * 17.0f)), last = sm(0.35f, 0.62f, out), pinch = 1.0f - sm(0.62f, 0.93f, out);
        const float toL = gem.x - left, toR = right - gem.x, glare = std::max(idle * (0.55f + 0.45f * sm(-0.02f, 0.1f, first)), std::max(ray, 0.8f * draw));
        const V2 brow = Him(kBrow, q);
        p.sprite(pRound, gem, 190 + 260 * draw + 520 * ray, 150 + 200 * draw + 330 * ray, 0, kRed, (0.34f * glare + 0.22f * flash) * a);
        p.sprite(pRound, brow, 46 + 60 * ray, 60 + 80 * ray, 0, kRed, 0.50f * glare * a);
        if (draw > 0.01f) for (int i = 0; i < 18; ++i) {                                                               // light on its way into it, mostly along the line the ray will take
            const float f0 = cl((shine + 0.46f) / 0.44f) * 1.35f - 0.35f * rnd(101, i), f = cl(f0);
            if (f <= 0.0f || f >= 1.0f) continue;
            const float side = i & 1 ? 1.0f : -1.0f, turn = side * deg(24.0f) * (rnd(102, i) - 0.5f) * 2.0f, far = mix(700.0f, 1700.0f, rnd(103, i)) * (1.0f - f * f);
            const V2 o{ gem.x + side * std::cos(turn) * far, gem.y + side * std::sin(turn) * far };
            p.sprite(pRound, o, 90.0f * (1.0f - 0.6f * f), 9.0f, turn, kHot, 0.75f * std::sin(kPi * f) * a * p.inside(o, true));
        }
        const auto line = [&](float rl, float rr, float ry, float turn, Tint c, float alpha) {                     // its two halves reach as far as there is room
            const float* m = kPart[pRay];
            const float ca = std::cos(turn), sa = std::sin(turn);
            p.part(pRay, 16, 1, c, alpha * a, [&](V2& v, float& e, Tint&) {
                const float x = (v.x / m[2] * 2.0f - 1.0f), y = (v.y / m[3] * 2.0f - 1.0f) * ry, d = x < 0.0f ? x * rl : x * rr;
                v = { gem.x + d * ca - y * sa, gem.y + d * sa + y * ca };
                e = p.inside(v, true);
            });
        };
        const float calm = idle * (1.0f - 0.7f * draw) * (1.0f - ray);
        const float short_ = (520.0f + 90.0f * std::sin(t * 2.4f)) * mix(1.0f, 0.55f + 0.45f * pinch, last) * (0.15f + 0.85f * pinch);
        line(short_, short_, 62, 0, kWhite, 0.85f * calm);
        if (ray > 0.0f) {
            const float go = 1.0f - std::pow(1.0f - cl(shine / 0.16f), 3.0f), thin = 1.0f - sm(0.45f, 1.25f, shine), pulse = 0.9f + 0.1f * std::sin(t * 31.0f);
            line(toL * go, toR * go, (90.0f + 330.0f * flash + 60.0f * thin) * pulse, 0, { 1.0f, 0.50f, 0.52f }, 0.90f * ray);
            line(toL * go, toR * go, 60.0f + 170.0f * flash, 0, kWhite, cl(1.4f * ray));
            line(toL * go * 0.94f, toR * go * 0.94f, 34.0f + 40.0f * flash, 0, kWhite, cl(1.2f * ray));
            for (int i = 0; i < 4; ++i) {                                                                              // it breaks: fainter rays fan out of it and close on it again
                const float side = i & 1 ? 1.0f : -1.0f, spread = side * deg(i < 2 ? 5.5f : 13.0f) * std::sin(kPi * cl(shine / 1.15f)) * (0.8f + 0.2f * std::sin(t * 2.0f + i));
                line(toL * go * (i < 2 ? 0.80f : 0.56f), toR * go * (i < 2 ? 0.80f : 0.56f), 54.0f + 40.0f * flash, spread, { 1.0f, 0.62f, 0.66f }, (i < 2 ? 0.55f : 0.42f) * ray);
            }
            for (int i = 0; i < 12; ++i) {                                                                             // sparks that run out along it
                const float f = cl((shine - 0.05f * (i / 2)) / mix(0.35f, 0.75f, rnd(111, i))), side = i & 1 ? 1.0f : -1.0f;
                if (f <= 0.0f || f >= 1.0f) continue;
                const V2 o{ gem.x + side * (i & 1 ? toR : toL) * 0.92f * (1.0f - std::pow(1.0f - f, 2.0f)), gem.y + 24.0f * (rnd(112, i) - 0.5f) };
                p.sprite(pRound, o, 150.0f * (1.0f - 0.5f * f), 12.0f, 0, kHot, 0.9f * std::sin(kPi * f) * a * p.inside(o, true));
            }
            const float r = cl(shine / 0.55f);                                                                         // and the glint that stands on it
            p.sprite(pStar, gem, 1050.0f * (0.45f + 0.55f * go) * (0.55f + 0.45f * thin), 800.0f * (0.35f + 0.65f * go) * (0.45f + 0.55f * thin), 0, { 1.0f, 0.66f, 0.68f }, cl(1.05f * ray));
            p.sprite(pStar, gem, 520.0f + 260.0f * r, 520.0f + 260.0f * r, deg(18.0f) + 0.5f * shine, { 1.0f, 0.40f, 0.44f }, 0.60f * ray * (1.0f - 0.5f * r));
            p.sprite(pRound, gem, 210.0f + 260.0f * flash, 150.0f + 180.0f * flash, 0, kHot, cl(0.55f * ray + 0.4f * flash));
        } else p.sprite(pStar, gem, (150.0f + 110.0f * draw) * (0.4f + 0.6f * pinch), (170.0f + 150.0f * draw) * (0.4f + 0.6f * pinch), 0, { 1.0f, 0.82f, 0.84f }, cl(0.62f * idle + 0.5f * draw));
    };
    stone(1.0f);
    if (flash > 0.02f) Air(p, gem, 2600, 1800, { 1.0f, 0.62f, 0.66f }, 0.34f * flash * flash);

    // ---- the mist closes over him from both sides and below; the gem is the last light in it
    if (out > 0.0f) {
        for (int i = 0; i < 18; ++i) {
            const float side = i & 1 ? 1.0f : -1.0f, k = rnd(121, i), g = sm(0.0f, 0.55f, out - 0.12f * rnd(122, i)), w = mix(800.0f, 1250.0f, k);
            const V2 o{ 1180.0f + side * mix((i & 1 ? right - 1180.0f : 1180.0f - left) + 900.0f, 620.0f * rnd(123, i), g), mix(ground + 100.0f, top + 300.0f, (i / 2 + 0.5f) / 9.0f) + 40.0f * std::sin(t * 1.4f + i) };
            const Tint c = mix(mix(kMagenta, kPlum, k), kVoid, black);
            const float* m = kPart[pMist0 + i % 3];
            p.part(pMist0 + i % 3, 6, 4, c, 0.95f * g, [&](V2& v, float&, Tint&) {
                const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
                v = { o.x + x * w * side, o.y + y * w * 0.46f + 40.0f * std::sin(t * 1.6f + x * 2.4f + i) };
            });
        }
        p.dark(pRound, kVoid, 0.96f * black * vis);
        if (black > 0.0f) stone(black);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::grimalsveil
