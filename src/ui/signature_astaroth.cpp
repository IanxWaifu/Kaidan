// ui/signature_astaroth.cpp: Daemon Astaroth, Solomon's Key. She has her back to us. The moon lights up behind the dead tree and
// its light runs over her; crows come in and circle her, ribbons of night rise round her like the cloth of her dress. She
// draws her dress forward, turns her head and looks at us: and the moon beats once. Its light goes over her, her hair
// gleams, the stars in her dress light up, petals turn round her. She smirks; and every bird leaves at once.
#include "signature_astaroth.hpp"
#include "signature_pen.hpp"

namespace kaidan::signature_fx::astaroth {
namespace {
using namespace pen;
#include "astaroth_parts.inc"

constexpr float kMoonUp = 0.18f;                       // the moon lights up
constexpr float kPull = 1.00f;                         // her hand draws the dress forward
constexpr float kTurn = 1.66f;                         // she turns her head, and blinks
constexpr float kLook = 2.28f;                         // she looks at us
constexpr float kBeat = 2.36f;                         // the moon's pulse
constexpr float kSmirk = 2.46f;
constexpr float kBurst = 2.76f;                        // the crows fly off
constexpr float kLeave = 3.14f;                        // the dark closes
constexpr V2 kMoon{ 2273, 346 }, kNeck{ 1465, 775 }, kElbow{ 1296, 1212 }, kHand{ 905, 1490 };
constexpr Tint kWhite{ 1, 1, 1 }, kLilac{ 0.80f, 0.66f, 1.0f }, kViolet{ 0.46f, 0.24f, 0.78f }, kVoid{ 0.010f, 0.006f, 0.018f };

struct Pose {
    float t = 0, flow = 0, wind = 0, gust = 0;
    float head = 0, lean = 0, breath = 0;
    float arm = 0, reach = 1;                          // the forearm: how far it is lifted, and how far it reaches
    V2 hand{}, late{};                                 // how far the hand has gone, now and a moment ago
};
struct Arm { float lift, reach; };

// The hand: it gathers, draws the cloth up and forward, and settles a little.
Arm Drawn(float t) {
    const float k = t - kPull, up = sm(0.0f, 0.62f, k), back = sm(0.55f, 1.25f, k), dip = std::sin(kPi * cl((k + 0.22f) / 0.30f));
    return { deg(13.0f) * up - deg(2.6f) * back - deg(1.3f) * (k < 0.08f ? dip : 0.0f) + deg(0.35f) * std::sin(t * 1.7f), 1.0f + 0.085f * up - 0.018f * back };
}
V2 Reach(V2 p, float lift, float reach) {
    const float k = sm(1318.0f, 1120.0f, p.x);         // bends in the elbow
    p = Turn(p, kElbow, lift * k);
    return { kElbow.x + (p.x - kElbow.x) * mix(1.0f, reach, k), kElbow.y + (p.y - kElbow.y) * mix(1.0f, 1.0f + (reach - 1.0f) * 0.4f, k) };
}
V2 All(V2 p, const Pose& q) {
    p = Turn(p, { 1330, 2160 }, q.lean * sm(2160.0f, 1300.0f, p.y));
    return { p.x, p.y - 5.0f * q.breath * sm(1450.0f, 900.0f, p.y) };
}
// Her body. The head turns as one piece on the neck; the dress follows the hand that holds it, later the further off it is.
V2 Her(V2 p, const Pose& q) {
    const V2 at = p;
    if (at.y < 835.0f) p = Turn(p, kNeck, q.head * sm(835.0f, 700.0f, at.y));
    const float d = std::hypot(at.x - kHand.x, (at.y - kHand.y) * 0.85f), low = sm(1330.0f, 1480.0f, at.y + 0.35f * (at.x - 985.0f)) * sm(1560.0f, 1180.0f, at.x);
    if (low > 0.0f) {
        const float near = sm(430.0f, 40.0f, d), far = sm(860.0f, 200.0f, d) * 0.30f, w = low * std::max(near, far), late = sm(60.0f, 430.0f, d);
        p.x += w * mix(q.hand.x, q.late.x, late);
        p.y += w * mix(q.hand.y, q.late.y, late);
    }
    const float hem = sm(1500.0f, 1880.0f, at.y), side = sm(1180.0f, 930.0f, at.x);
    const float air = 0.4f + q.wind + 0.5f * q.gust;                                                                   // the skirt billows: long folds that run down it and out to its hem
    p.x += hem * (17.0f + 24.0f * side) * air * std::sin(q.flow - at.y * 0.0075f + at.x * 0.004f) + low * sm(60.0f, 430.0f, d) * 14.0f * air * std::sin(q.flow * 1.15f - d * 0.011f);
    p.y += hem * (13.0f + 17.0f * side) * air * std::sin(q.flow * 0.9f + at.x * 0.010f) - hem * 26.0f * q.gust;
    return All(p, q);
}
V2 Limb(V2 p, const Pose& q) { return All(Reach(p, q.arm, q.reach), q); }
// What streams away from her: near the head it goes with the head, further out it waves more and more, and later.
V2 Stream(V2 p, V2 root, float held, float loose, float far, const Pose& q) {
    const V2 at = p;
    const float d = std::hypot(at.x - root.x, at.y - root.y), k = sm(held, far, d), w = k * (0.45f + 0.75f * q.wind);
    if (loose > 0.0f) p = Turn(p, kNeck, q.head * (1.0f - sm(260.0f, loose, d)));
    const float s = q.flow - d * 0.0043f + at.y * 0.0009f;
    p.y += w * (70.0f * std::sin(s) + 22.0f * std::sin(q.flow * 1.9f - d * 0.0090f + at.y * 0.004f) + 26.0f * std::sin(q.flow * 0.45f + at.y * 0.0012f)) - q.gust * k * (150.0f + 70.0f * std::sin(s * 1.3f));
    p.x += w * (30.0f * std::cos(s * 0.9f + 0.6f)) + q.gust * k * 56.0f;
    return All(p, q);
}

// One ribbon of night, cut from the same cloth as her dress: it leaves `root` along `dir`, sweeps round by `bend` and back
// by `turn`, and long slow waves run out along it. `grown` 0 to 1 is how much of it there is.
constexpr int kJoints = 30;
void Sweep(V2* v, V2 root, float dir, float length, float bend, float turn, float t, float phase, float grown) {
    V2 o = root;
    const float step = length * (0.30f + 0.70f * grown) / kJoints;
    for (int i = 0; i <= kJoints; ++i) {
        v[i] = o;
        const float k = (float)i / kJoints, a = dir + bend * sm(0.0f, 0.75f, k) + turn * sm(0.45f, 1.0f, k) + (0.08f + 0.24f * k) * std::sin(t * 2.3f + phase - k * 4.6f);
        o = { o.x + std::cos(a) * step, o.y + std::sin(a) * step };
    }
}
// `light(p)` is how bright it is at a point. It turns about itself as silk does: wide, then nearly edge on.
template <class F>
void Ribbon(const Pen& p, int id, const V2* v, float width, float t, float phase, float grown, float alpha, F&& light) {
    alpha *= p.show * sm(0.0f, 0.15f, grown);
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    const float v0 = (s[1] + 1.0f) / kAtlasH, v1 = (s[1] + s[3] - 1.0f) / kAtlasH;
    p.dl->PrimReserve(kJoints * 6, (kJoints + 1) * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i < kJoints; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i <= kJoints; ++i) {
        const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, kJoints)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / kJoints;
        const float w = 0.5f * width * (0.80f + 0.20f * std::sin(k * 4.0f - t * 1.4f + phase)), l = light(v[i]);
        const ImU32 col = IM_COL32(Pen::byte(l), Pen::byte(l * 0.97f), Pen::byte(l * 1.03f), Pen::byte(alpha * p.inside(v[i], false)));
        const float u = (s[0] + 1.0f + (s[2] - 2.0f) * k) / kAtlasW;
        p.dl->PrimWriteVtx(p.at({ v[i].x - dy / d * w, v[i].y + dx / d * w }), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at({ v[i].x + dy / d * w, v[i].y - dx / d * w }), { u, v1 }, col);
    }
}

// Mist: wide soft banks that drift sideways, swell, thin out and are followed by others.
void Haze(const Pen& p, int seed, int count, float t, float y0, float y1, float wide, float tall, float life, Tint a, Tint b, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.2f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 29 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), way = i & 1 ? 1.0f : -1.0f, w = wide * (0.75f + 0.5f * k) * (0.85f + 0.35f * f), h = tall * (0.75f + 0.5f * g) * (0.80f + 0.45f * f);
        const V2 o{ mix(300.0f, 3300.0f, (i + rnd(seed + 3, n)) / count) + way * 330.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 130.0f * f };
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 8, 5, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, false);
        });
    }
}

// ---- the crows
// One on the wing. Its body is seen from the side, `yaw` 1 flying to the left and -1 to the right; the wings are hinged on
// its back, one toward us and one away, beat round that hinge, and their outer half comes a moment later. `fold` 1: they
// lie along its back, as it sits.
void Crow(const Pen& p, V2 o, float size, float yaw, float pitch, float beat, float power, Tint c, float alpha, float fold = 0.0f) {
    if (alpha <= 0.004f) return;
    const float dusk = mix(0.40f, 1.0f, sm(420.0f, 1000.0f, o.x)) * mix(1.0f, 0.62f, sm(1050.0f, 1350.0f, o.y));       // away from the moon they are black, never pale against the dark
    c = { c.r * dusk, c.g * dusk, c.b * dusk };
    const float full = cl(std::fabs(yaw) * 1.9f), turn = (yaw < 0.0f ? -1.0f : 1.0f) * mix(0.26f, 1.0f, full), ca = std::cos(pitch), sa = std::sin(pitch);
    const auto put = [&](float x, float y, float across = 0.0f) { x = (x * turn + across) * size; y *= size; return V2{ o.x + x * ca - y * sa, o.y + x * sa + y * ca }; };
    const auto angle = [&](float ph) { return deg(14.0f) + deg(52.0f) * power * (std::sin(ph) + 0.18f * std::sin(ph * 2.0f + 0.6f)); };
    const float in = angle(beat), end = angle(beat - 0.95f), bob = -26.0f * power * std::sin(beat - 0.5f) * (1.0f - fold);
    const auto wing = [&](float side, Tint tint) {                                                                     // side 1: toward us
        const auto dir = [&](float a) { return V2{ mix(0.24f - side * 0.20f * std::cos(a), 0.56f, fold), mix(-std::sin(a) + side * 0.40f * std::cos(a), 0.31f, fold) }; };
        const V2 a = dir(in), b = dir(end), hinge{ side > 0.0f ? 2.0f : -26.0f, bob - (side > 0.0f ? 52.0f : 66.0f) };
        p.part(pWing, 8, 3, tint, alpha, [&](V2& v, float&, Tint&) {
            const float s = (v.x - 40.0f) / 560.0f, w = (v.y - 90.0f) * mix(1.18f, 0.62f, fold), l = 520.0f, i = std::min(s, 0.46f) * l, e = std::max(s - 0.46f, 0.0f) * l;
            v = put(hinge.x - 34.0f * fold + a.x * i + b.x * e + w * mix(0.94f, -0.30f, fold), hinge.y + 16.0f * fold + a.y * i + b.y * e + w * mix(0.16f + 0.10f * side, 0.90f, fold),
                    side * (1.0f - full) * (1.0f - fold) * 0.92f * (std::cos(in) * i + std::cos(end) * e));                                   // seen from the front its wings reach out to both sides
        });
    };
    wing(-1.0f, { c.r * 0.62f, c.g * 0.62f, c.b * 0.66f });
    p.part(pCrow, 1, 1, c, alpha, [&](V2& v, float&, Tint&) { v = put(v.x - 235.0f, v.y - 95.0f + bob); });
    wing(1.0f, c);
}
struct Bird { V2 o; float depth, size; };               // depth: -1 far behind her, 1 in front
// Where bird i of the circling ones is: in from outside, round her, and out again when they all leave.
Bird Circling(int i, float t) {
    const float start = 0.06f + 0.15f * i, come = 1.0f - std::pow(1.0f - cl((t - start) / 1.15f), 2.2f), go = std::max(t - kBurst - 0.10f * rnd(3, i), 0.0f), then = std::min(t, kBurst + 0.10f * rnd(3, i));
    const float way = i % 3 == 1 ? -1.0f : 1.0f, turn = way * (1.75f + 0.35f * rnd(5, i)), first = 6.2832f * rnd(4, i) + i * 2.1f, a = first + turn * (then + 0.24f * (1.0f - std::exp(-go * 4.2f))), wide = mix(1050.0f, 1380.0f, rnd(6, i)), out = 1.0f + 2.6f * (1.0f - come);
    const float z = std::sin(a), side = std::cos(first + turn * (then + 0.25f)) < 0.0f ? -1.0f : 1.0f;                 // the near half of the round lies low, in front of her dress: never before her face
    return { { 1560.0f + std::cos(a) * wide * out + side * (700.0f * go + 2300.0f * go * go), 790.0f + (z * 420.0f + z * z * 160.0f) * mix(0.85f, 1.1f, rnd(7, i)) * out + 40.0f * std::sin(t * 1.9f + i * 2.0f) - 150.0f * go - 560.0f * go * go }, z, mix(0.27f, 0.56f, 0.5f + 0.5f * z) * (0.85f + 0.3f * rnd(8, i)) * (1.0f + 0.4f * go) };
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.34f, t) * (1.0f - sm(0.70f, 1.0f, out)), black = sm(0.10f, 0.70f, out);
    const float rise = t - kMoonUp, look = t - kLook, burst = t - kBurst;
    const float moon = 0.10f * sm(0.0f, 0.3f, t) + 0.62f * sm(0.0f, 0.75f, rise) + 0.28f * sm(-0.35f, 0.15f, look), flare = look > -0.1f ? std::exp(-std::max(look, 0.0f) * 2.6f) * sm(-0.1f, 0.05f, look) : 0.0f, breathe = 1.0f + 0.04f * std::sin(t * 2.3f);

    Pose q;
    q.t = t;
    q.gust = t > kBeat + 0.18f ? 0.80f * sm(0.0f, 0.40f, t - kBeat - 0.18f) * std::exp(-(t - kBeat - 0.18f) * 0.70f) : 0.0f;     // the pulse lifts her hair as it goes through it
    q.wind = 0.60f + 0.30f * sm(kMoonUp, 1.2f, t) + 0.5f * q.gust;
    q.flow = t * 3.1f + 1.5f * sm(0.0f, 0.9f, t - kBeat);
    q.breath = std::sin(t * 1.9f);
    q.lean = deg(0.30f) * std::sin(t * 1.15f) - deg(0.75f) * sm(0.0f, 0.55f, t - kPull) + deg(0.45f) * sm(0.6f, 1.4f, t - kPull);
    {
        const float k = cl((t - kTurn) / (kLook - kTurn)), turned = k * k * k * (k * (k * 6.0f - 15.0f) + 10.0f);
        q.head = deg(-5.2f) * (1.0f - turned) + deg(0.55f) * std::sin(kPi * cl(look / 0.55f)) - deg(0.5f) * std::sin(t * 1.4f) * (1.0f - turned) - deg(1.7f) * sm(0.0f, 0.5f, t - kSmirk);      // at the grin her chin goes down a little: she looks at us from under her brow
        const Arm a = Drawn(t), b = Drawn(t - 0.13f);
        const V2 h = Reach(kHand, a.lift, a.reach), l = Reach(kHand, b.lift, b.reach);
        q.arm = a.lift; q.reach = a.reach;
        q.hand = { h.x - kHand.x, h.y - kHand.y };
        q.late = { l.x - kHand.x, l.y - kHand.y };
    }

    // The tips of her horns stay near the upper edge; the camera comes nearer as she turns to us.
    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float close = sm(kTurn - 0.25f, kLook + 0.15f, t);
    p.size = 0.500f + 0.018f * sm(0.0f, kTurn, t) + 0.062f * close + 0.012f * sm(kLook, kEnd, t);
    p.midx = mix(1640.0f, 1575.0f, close); p.midy = 178.0f;
    p.ox = bx; p.oy = mix(92.0f, 58.0f, close) * p.u;
    dl->PushTexture(pic);
    const float dim = 0.96f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below();
    // The night lies further back: it comes nearer more slowly than she does.
    const float back = std::pow(0.500f / p.size, 0.55f);
    const auto night = [&](V2 v) { return V2{ p.midx + 65.0f * 0.4f * close + (v.x - 1640.0f) * back, 700.0f + (v.y - 700.0f) * back - 16.0f * close }; };
    const V2 orb = night(kMoon);
    const auto air = [&](V2 o, float rx, float ry, Tint c, float alpha) {                                              // wide light that is gone before it reaches the sides of the screen
        const float* m = kPart[pRound];
        p.part(pRound, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
            v = { o.x + ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * rx, o.y + ((v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f) * ry };
            const float x = p.at(v).x, w = 0.16f * ds.x;
            a = sm(0.0f, w, x) * sm(ds.x, ds.x - w, x);
        });
    };
    // How far the moonlight has come at a point: it runs out from the moon.
    const auto lit = [&](V2 v, float slow) { return sm(0.0f, 0.55f, rise - std::hypot(v.x - kMoon.x, v.y - kMoon.y) / 3400.0f - slow); };
    const float awake = 1.0f - black;

    // ---- the moon's pulse: one wall of light that runs out from it, and a fainter one after it
    const float beat = t - kBeat, front = beat > 0.0f ? 90.0f + 2750.0f * std::pow(beat, 0.92f) : 0.0f, spent = beat > 0.0f ? std::exp(-beat * 1.15f) : 0.0f;
    const float swell = beat < 0.0f ? -0.35f * sm(-0.34f, -0.06f, beat) * (1.0f - sm(-0.06f, 0.0f, beat)) : std::exp(-beat * 3.4f) * sm(0.0f, 0.05f, beat) + 0.55f * (beat > 0.42f ? std::exp(-(beat - 0.42f) * 4.0f) * sm(0.42f, 0.47f, beat) : 0.0f);      // it draws in first, then beats twice
    // How much of it lies on a point: all at once as the front goes by, then dying away.
    const auto wave = [&](V2 o) {
        if (beat <= 0.0f) return 0.0f;
        const float d = front - std::hypot(o.x - orb.x, o.y - orb.y);
        return sm(-150.0f, 60.0f, d) * std::exp(-std::max(d, 0.0f) / 1150.0f);
    };
    const auto rings = [&](float alpha) {
        const float x = 1.0f / 0.88f;
        p.part(pRing, 12, 12, mix(Tint{ 0.88f, 0.76f, 1.0f }, Tint{ 0.42f, 0.30f, 0.92f }, sm(0.1f, 0.65f, beat)), 1.35f * alpha * spent * sm(0.0f, 0.06f, beat) * awake, [&](V2& v, float& a, Tint&) { const float* m = kPart[pRing]; v = { orb.x + ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * front * x, orb.y + ((v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f) * front * x }; a = p.inside(v, false); });
        const float b2 = beat - 0.42f, r2 = b2 > 0.0f ? 90.0f + 2300.0f * b2 : 0.0f;
        if (b2 > 0.0f) p.part(pRing, 12, 12, { 0.52f, 0.38f, 0.96f }, 0.45f * alpha * std::exp(-b2 * 1.6f) * sm(0.0f, 0.06f, b2) * awake, [&](V2& v, float& a, Tint&) { const float* m = kPart[pRing]; v = { orb.x + ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * r2 * x, orb.y + ((v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f) * r2 * x }; a = p.inside(v, false); });
    };

    // ---- the night, all of it light and mist
    const float glow = (moon + 0.5f * std::max(swell, 0.0f)) * awake;
    air({ 1500, 900 }, 2100, 1250, { 0.13f, 0.11f, 0.36f }, 0.62f * glow);
    air(orb, 1700, 1250, kViolet, 0.26f * glow);
    air({ 640, 1050 }, 1150, 900, { 0.16f, 0.13f, 0.44f }, 0.40f * glow);
    Haze(p, 21, 9, t * 0.8f, 1350, 420, 1150, 380, 4.6f, { 0.12f, 0.13f, 0.44f }, { 0.30f, 0.20f, 0.60f }, 0.50f * glow);
    Haze(p, 91, 6, t * 1.1f, 640, 120, 900, 190, 3.6f, { 0.44f, 0.32f, 0.72f }, { 0.60f, 0.46f, 0.86f }, 0.34f * glow);        // banks of it far behind her, lit by the moon
    air(orb, 760, 640, kLilac, (0.24f * moon + 0.22f * flare + 0.30f * std::max(swell, 0.0f)) * breathe * awake);
    p.sprite(pRays, orb, 1650, 1650, t * 0.05f, kLilac, (0.26f * moon * moon + 0.24f * flare + 0.16f * std::max(swell, 0.0f)) * awake);
    p.sprite(pRays, orb, 1050, 1050, 1.3f - t * 0.07f, { 0.95f, 0.84f, 1.0f }, (0.26f * moon * moon + 0.20f * flare) * awake);
    const auto beams = [&](float alpha, float wide, float lean, float seed) {
        const float* m = kPart[pShafts];
        const float a = deg(lean) + deg(1.6f) * std::sin(t * 0.7f + seed), ca = std::cos(a), sa = std::sin(a);
        p.part(pShafts, 5, 8, kLilac, alpha, [&](V2& v, float& e, Tint&) {
            const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * wide, y = (v.y - m[5]) / (m[3] * m[6]) * 2300.0f - 60.0f;
            v = { orb.x + x * ca - y * sa, orb.y + x * sa + y * ca };
            e = p.inside(v, false);
        });
    };
    const float shaft = sm(0.20f, 0.90f, rise) * (0.72f + 0.28f * sm(-0.3f, 0.1f, look)) * awake;
    beams(0.46f * shaft + 0.2f * flare, 1050.0f, 46.0f, 0.0f);
    beams(0.26f * shaft + 0.1f * flare, 1250.0f, 72.0f, 4.0f);
    beams(0.30f * shaft, 860.0f, -20.0f, 2.0f);
    for (int i = 0; i < 34; ++i) {                                                                                     // the same small stars as in her dress, adrift in it
        const float life = mix(2.4f, 4.2f, rnd(70, i)), ph = t / life + rnd(71, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 o{ mix(420.0f, 2950.0f, rnd(72, n)) + 120.0f * f, mix(180.0f, 1500.0f, rnd(73, n)) - 90.0f * f };
        const float r = mix(5.0f, 11.0f, rnd(74, n) * rnd(74, n)), a = std::sin(kPi * f) * (0.55f + 0.45f * std::sin(t * 6.0f + i * 2.3f)) * (0.35f * moon + 0.9f * wave(o)) * awake * p.inside(o, true);
        p.sprite(pRound, o, r, r, 0, { 0.90f, 0.88f, 1.0f }, a);
    }
    p.sprite(pRound, orb, 230 + 60 * swell, 230 + 60 * swell, 0, { 0.96f, 0.90f, 1.0f }, (0.55f * moon + 0.25f * flare + 0.30f * std::max(swell, 0.0f)) * breathe * awake);
    { const float k = (0.16f + 0.84f * cl(moon * 1.05f)) * (1.0f + 0.25f * std::min(swell, 0.0f)), r = 88.0f * (1.0f + 0.09f * swell); p.sprite(pMoon, orb, r, r, 0, { k, k, k }, 1.0f - sm(0.55f, 0.95f, out)); p.sprite(pRound, orb, 124, 124, 0, { 0.97f, 0.94f, 1.0f }, (0.20f * moon + 0.25f * flare + 0.45f * std::max(swell, 0.0f)) * awake); }
    rings(0.62f);

    // ---- the dead tree and its lanterns stand before that light
    p.part(pTree, 18, 16, kWhite, 1.0f, [&](V2& v, float& a, Tint& c) {
        const V2 at = v;
        v = night({ v.x, v.y - 26.0f });
        const float l = lit(at, 0.0f), k = (0.07f + l * (0.62f + 0.16f * moon) + 0.30f * wave(v)) * mix(1.0f, 0.45f, sm(850.0f, 1400.0f, at.y)) * awake;
        c = { cl(k), cl(k * 0.97f), cl(k * 1.08f) };
        a = p.inside(v, true) * (1.0f - sm(0.5f, 0.95f, out));
    });
    static constexpr V2 kLamps[] = { { 1845, 519 }, { 2100, 829 }, { 2465, 386 }, { 2500, 532 }, { 2670, 719 }, { 2740, 206 } };
    for (int i = 0; i < 6; ++i) {
        const float on = sm(0.0f, 0.16f, t - 0.62f - 0.09f * ((i * 5) % 6)) * (0.88f + 0.12f * std::sin(t * 5.3f + i * 2.0f)) * awake;
        const V2 o = night(kLamps[i]);
        p.sprite(pRound, o, 150, 170, 0, { 1.0f, 0.50f, 0.42f }, 0.24f * on);
        p.sprite(pRound, o, 34, 50, 0, { 1.0f, 0.86f, 0.66f }, 0.62f * on);
    }

    // ---- crows in the branches: two sit there from the start, two more come to them
    static constexpr struct { V2 at; float yaw, come, size; } kPerch[] = { { { 1722, 246 }, -1.0f, -9.0f, 0.23f }, { { 2590, 274 }, 1.0f, -9.0f, 0.27f }, { { 2436, 766 }, 1.0f, 1.10f, 0.30f }, { { 2908, 342 }, 1.0f, 1.40f, 0.27f } };
    for (int i = 0; i < 4; ++i) {
        const auto& s = kPerch[i];
        const float gone = kBurst + 0.05f + 0.09f * i, k = cl((t - s.come + 1.15f) / 1.15f), e = 1.0f - std::pow(1.0f - k, 1.7f), l = 0.42f + 0.58f * lit(s.at, 0.0f);
        const float sit = sm(-0.04f, 0.16f, t - s.come) * (1.0f - sm(0.0f, 0.10f, t - gone)), away = std::max(t - gone, 0.0f), side = s.yaw;
        const Tint c{ 0.86f * l, 0.80f * l, 1.0f * l };
        V2 o = night(s.at);
        o = { o.x - side * 46.0f * s.size, o.y - 118.0f * s.size };                                                    // its feet on the branch
        o.x -= side * (1500.0f * (1.0f - e)) + side * (320.0f * away + 1000.0f * away * away);                         // it comes in, brakes with open wings and folds them; and it leaves
        o.y += -620.0f * (1.0f - e) + 330.0f * std::sin(kPi * e) * (1.0f - 0.4f * e) - 430.0f * away - 720.0f * away * away;
        const float nod = deg(20.0f) + deg(5.0f) * std::sin(t * 2.6f + i * 2.0f) * std::sin(t * 1.1f + i) - deg(9.0f) * sm(-0.32f, -0.04f, t - gone) * (1.0f - sm(0.0f, 0.1f, t - gone));
        Crow(p, o, s.size * (1.0f + 0.6f * away), side * (t < s.come ? -1.0f : 1.0f), side * (t < s.come ? -1.0f : 1.0f) * mix(mix(deg(-6.0f), deg(30.0f), k * k), nod, sit), t * 24.0f + i, 0.9f + 0.25f * k * k, c, (s.come < 0.0f ? 1.0f : sm(0.0f, 0.10f, k)) * p.inside(o, true) * awake, sit);
    }

    // ---- crows that circle her
    constexpr int kBirds = 7;
    const auto birds = [&](bool front) {
        for (int i = 0; i < kBirds; ++i) {
            Bird b = Circling(i, t), n = Circling(i, t + 0.05f);
            for (Bird* s : { &b, &n }) { const float x = (s->o.x - 1330.0f) / 520.0f, y = (s->o.y - 560.0f) / 420.0f; s->o.y -= 330.0f * std::exp(-(x * x + y * y) * 1.4f); }        // their way bends up and over her head, off her face
            if ((b.depth > 0.0f && i == 3 && t < 1.2f) != front) continue;                              // only one of them passes before her, early, and low
            const float vx = (n.o.x - b.o.x) / 0.05f, vy = (n.o.y - b.o.y) / 0.05f, v = std::max(std::hypot(vx, vy * 1.6f), 1.0f), yaw = -vx / v;
            const float glide = burst > 0.0f ? 1.0f : 0.30f + 0.70f * sm(-0.25f, 0.45f, std::sin(t * 1.55f + i * 1.9f)), l = 0.40f + 0.60f * lit(b.o, 0.1f);
            const Tint c = front ? Tint{ 0.92f * l, 0.88f * l, 1.0f * l } : Tint{ 0.70f * l, 0.64f * l, 0.86f * l };
            Crow(p, b.o, b.size, yaw, (yaw > 0.0f ? -1.0f : 1.0f) * std::clamp(vy / v, -0.6f, 0.6f) * 0.75f, t * (burst > 0.0f ? 25.0f : 19.5f + 2.0f * rnd(9, i)) + i * 1.7f, 0.95f * glide, c, sm(0.06f + 0.15f * i, 0.14f + 0.15f * i, t) * p.inside(b.o, false) * awake);
        }
    };
    birds(false);

    // ---- ribbons of night: they rise round her like the train of her dress, and frame her
    V2 v[kJoints + 1];
    const float grow = sm(0.20f, 1.55f, t);
    const auto silk = [&](V2 o) { return (0.22f + 0.60f * lit(o, 0.05f) * moon + 0.75f * wave(o)) * awake; };
    static constexpr struct { float x, y, dir, len, bend, turn, wide, wait; } kSilk[] = {
        { 1250, 60, -158, 1900, 74, 26, 520, 0.00f }, { 1100, 120, -138, 1700, 10, 70, 460, 0.18f }, { 1400, 20, -176, 1750, 26, 30, 420, 0.10f },
        { 1750, 60, -24, 1750, -44, 20, 520, 0.06f }, { 2050, 100, -20, 1500, -30, -14, 440, 0.22f }, { 1600, 20, -6, 1850, -20, -18, 420, 0.14f },
    };
    for (int i = 0; i < 6; ++i) {
        const auto& s = kSilk[i];
        const float g = cl(grow * (1.0f + s.wait) - s.wait);
        Sweep(v, { s.x, ground + s.y }, deg(s.dir), s.len * (1.0f + 0.08f * q.gust), deg(s.bend), deg(s.turn), t, i * 2.1f, g);
        Ribbon(p, pRibbon0 + i % 2, v, s.wide, t, i * 1.7f, g, 0.92f * (1.0f - sm(0.5f, 0.9f, out)), silk);
    }
    Haze(p, 11, 7, t, ground - 40, ground - 520, 1150, 400, 3.8f, { 0.13f, 0.09f, 0.30f }, { 0.22f, 0.14f, 0.42f }, 0.46f * (0.25f + 0.75f * moon) * awake);

    const V2 brow = Her({ 1380, 600 }, q);
    const auto clear = [&](V2 o) { return sm(250.0f, 430.0f, std::hypot(o.x - brow.x, o.y - brow.y)); };               // nothing ever drifts across her face
    const auto feathers = [&](bool front) {                                                                            // black feathers they leave, rocking down: behind her on the side of her hand
        for (int i = front ? 0 : 1; i < 16; i += 2) {
            const float k = burst - 0.30f * rnd(90, i), side = front ? 1.0f : -1.0f;
            if (k <= 0.0f) continue;
            const float go = 1.0f - std::exp(-k * 2.2f), rock = std::sin(k * 3.4f + i * 1.9f);
            const V2 o{ 1560.0f + side * mix(front ? 760.0f : 620.0f, 1400.0f, rnd(93, i)) * (0.55f + 0.45f * go) + 60.0f * rock, mix(420.0f, 1250.0f, rnd(92, i)) - 170.0f * go + 260.0f * k * mix(0.7f, 1.2f, rnd(91, i)) };
            const float r = mix(40.0f, 68.0f, rnd(94, i));
            p.sprite(pFeather0, o, r * 0.34f, r, side * 1.05f + 0.75f * rock, { 0.10f, 0.085f, 0.14f }, 0.96f * sm(0.0f, 0.12f, k) * p.inside(o, true) * clear(o) * awake);
        }
    };
    feathers(false);
    // at the pulse: petals rise and turn round her, most of them behind her, some low before her dress
    const auto wreath = [&](bool before) {
        const float k = beat - 0.16f;
        if (k <= 0.0f) return;
        for (int i = 0; i < 26; ++i) {
            const float a = 6.2832f * (i + 0.6f * rnd(100, i)) / 26.0f + 2.6f * (1.0f - std::exp(-k * 1.3f)) + 0.35f * k, z = std::sin(a), wide = mix(420.0f, 1180.0f, rnd(101, i)) * (0.35f + 0.65f * (1.0f - std::exp(-k * 2.6f)));
            if ((z > 0.0f) != before) continue;
            const V2 o{ 1470.0f + std::cos(a) * wide * 1.15f, (before ? mix(1780.0f, 1560.0f, rnd(102, i)) : mix(1450.0f, 700.0f, rnd(102, i))) + z * wide * (before ? 0.20f : 0.34f) - 230.0f * (1.0f - std::exp(-k * 1.6f)) + 70.0f * k * k };
            const float r = mix(15.0f, 27.0f, rnd(103, i)) * (1.0f + 0.25f * z) * sm(0.0f, 0.28f, k - 0.10f * rnd(105, i)), l = 0.55f + 0.45f * cl(wave(o) * 1.6f);
            p.sprite(pPetal, o, r * (0.35f + 0.65f * std::fabs(std::sin(t * 2.8f + i))), r, t * (1.5f + rnd(104, i)) + i, { l, l, l }, sm(0.0f, 0.05f, k - 0.10f * rnd(105, i)) * p.inside(o, true) * clear(o) * awake);
        }
    };
    wreath(false);
    // and a few that drift by on the wind the whole time, always behind her
    for (int i = 0; i < 14; ++i) {
        const float life = mix(2.6f, 4.4f, rnd(80, i)), ph = t / life + rnd(81, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ mix(3000.0f, 500.0f, f) + mix(-500.0f, 500.0f, rnd(82, n)) - 300.0f * q.gust, mix(150.0f, 1500.0f, rnd(83, n)) + 420.0f * f + 60.0f * std::sin(t * 2.0f + i * 1.7f) };
        const float r = mix(13.0f, 25.0f, rnd(84, n)) * sm(0.0f, 0.18f, f) * sm(1.0f, 0.82f, f), a = sm(0.0f, 0.04f, f) * sm(0.6f, 0.8f, t) * awake * p.inside(o, true), l = 0.35f + 0.65f * lit(o, 0.1f);
        p.sprite(pPetal, o, r * (0.35f + 0.65f * std::fabs(std::sin(t * 2.4f + i))), r, t * (1.2f + rnd(85, n)) + i, { l, l, l }, a);
    }
    air({ 1480, 820 }, 900, 900, { 0.62f, 0.50f, 1.0f }, 0.46f * wave({ 1480, 820 }) * awake);                         // for a moment she stands against the light

    // ---- she herself: a shape against the sky at first, then the moonlight runs over her from behind
    const auto shade = [&](V2 at, Tint& c) {
        const float l = lit(at, 0.10f), k = (0.075f + l * (0.70f + 0.235f * sm(-0.6f, 0.1f, look)) + 0.03f * flare + 0.10f * wave(at)) * mix(1.0f, 0.62f, sm(1500.0f, 2160.0f, at.y)) * awake;
        const float cold = 0.14f * (1.0f - sm(-0.6f, 0.1f, look));
        c = { cl(k * (1.0f - cold)), cl(k * (1.0f - cold * 0.9f)), cl(k * 1.03f) };
    };
    const float her = 1.0f - sm(0.60f, 0.86f, out);
    p.part(pTrain, 26, 12, kWhite, her, [&](V2& o, float& a, Tint& c) { shade(o, c); o = Stream(o, { 1570, 1480 }, 60.0f, 0.0f, 1500.0f, q); a = p.inside(o, false); });
    p.part(pHair, 30, 26, kWhite, her, [&](V2& o, float& a, Tint& c) { shade(o, c); o = Stream(o, { 1500, 560 }, 170.0f, 950.0f, 1550.0f, q); a = p.inside(o, false); });
    if (beat > 0.0f) p.part(pGleamH, 30, 26, { 0.90f, 0.84f, 1.0f }, her * awake, [&](V2& o, float& a, Tint&) { a = 0.92f * cl(wave(o) * 1.2f); o = Stream(o, { 1500, 560 }, 170.0f, 950.0f, 1550.0f, q); a *= p.inside(o, false); });
    p.part(pLocks, 10, 20, kWhite, her, [&](V2& o, float&, Tint& c) {
        shade(o, c);
        const float d = std::hypot(o.x - 1360.0f, o.y - 520.0f), k = sm(140.0f, 800.0f, d);
        const V2 at = o;
        o = Turn(o, kNeck, q.head * (1.0f - sm(240.0f, 760.0f, d)));
        o.x += k * (0.5f + 0.7f * q.wind) * (40.0f * std::sin(q.flow - at.y * 0.0056f) + 13.0f * std::sin(q.flow * 1.8f - at.y * 0.012f + at.x * 0.02f)) - 40.0f * q.gust * k;
        o = All(o, q);
    });
    p.part(pHer, 30, 52, kWhite, her, [&](V2& o, float&, Tint& c) { shade(o, c); o = Her(o, q); });
    // her eyes: away from us and half closed; a blink, and under it they turn to us
    {
        const float turn = sm(0.10f, 0.42f, t - kTurn), shut = sm(0.10f, 0.17f, t - kTurn) * (1.0f - sm(0.26f, 0.36f, t - kTurn)), half = 0.92f * (1.0f - sm(0.26f, 0.44f, t - kTurn));
        const V2 off{ -9.0f * (1.0f - turn), 2.6f * (1.0f - turn) };
        const float sly = sm(0.06f, 0.30f, t - kSmirk), grin = sm(0.0f, 0.38f, t - kSmirk);
        const auto eye = [&](int id, float alpha, V2 by) {
            const bool lips = id == pGrin;
            p.part(id, lips ? 14 : 2, lips ? 4 : 2, kWhite, her * alpha, [&](V2& o, float&, Tint& c) {
                shade(o, c);
                o = { o.x + by.x, o.y + by.y };
                if (lips) { const float k = std::clamp((o.x - 1290.0f) / 37.0f, 0.0f, 1.2f), left = 1.0f - grin; o.x -= 10.0f * left * std::pow(k, 1.5f); o.y += 19.0f * left * std::pow(k, 2.1f); }   // it starts as the painted line, and its corner is drawn up
                o = Her(o, q);
            });
        };
        eye(pIris, 1.0f, off);
        eye(pLids, 1.0f, {});
        eye(pHalf, half, {});
        eye(pSly, sly, {});
        eye(pShut, shut, {});
        eye(pMouth, 1.0f - sm(0.10f, 0.30f, grin), {});
        eye(pGrin, sm(0.0f, 0.20f, grin), {});
        const V2 o = Her({ 1392, 588 }, q);
        p.sprite(pRound, o, 60, 40, 0, { 0.80f, 0.45f, 1.0f }, 0.34f * flare * her);
    }
    p.part(pArm, 16, 14, kWhite, her, [&](V2& o, float&, Tint& c) { shade(o, c); o = Limb(o, q); });
    // the pulse goes over her: her hair and the edges of her catch the moon, and the stars in her dress light up
    if (beat > 0.0f) {
        const float stay = her * awake;
        p.part(pGleamB, 16, 28, { 0.94f, 0.90f, 1.0f }, stay, [&](V2& o, float& a, Tint&) { a = 0.80f * cl(wave(o) * 1.15f); o = Her(o, q); });
        static constexpr V2 kStars[] = { { 1157, 1035 }, { 1206, 1016 }, { 1190, 958 }, { 1172, 1082 }, { 1059, 1651 }, { 1128, 1793 }, { 1101, 1709 }, { 1092, 1585 }, { 875, 1809 }, { 1125, 1640 }, { 865, 1863 }, { 1286, 1860 }, { 1242, 1911 }, { 928, 1818 }, { 1225, 1826 }, { 817, 1884 }, { 1081, 1858 }, { 1321, 1932 }, { 904, 1846 }, { 1146, 1942 }, { 1141, 1564 }, { 1179, 1772 }, { 1339, 1874 }, { 1252, 1778 }, { 1180, 1897 }, { 1075, 1615 }, { 1150, 1690 }, { 1390, 1905 }, { 1040, 1750 }, { 1300, 1800 } };
        int i = 0;
        for (const V2& s : kStars) {
            const float on = cl(wave(s) * 1.7f) * (0.45f + 0.55f * std::sin(t * 7.0f + i * 2.4f) * std::sin(t * 4.3f + i)) * stay, r = mix(8.0f, 15.0f, rnd(110, i));
            const V2 o = Her(s, q);
            p.sprite(pRound, o, r * 3.4f, r * 3.4f, 0, { 0.52f, 0.48f, 1.0f }, 0.42f * on);
            p.sprite(pRound, o, r, r, 0, { 0.96f, 0.96f, 1.0f }, on);
            ++i;
        }
    }

    // ---- in front of her: moonlight, birds, feathers, low petals, mist
    beams(0.09f * shaft + 0.08f * flare, 950.0f, 46.0f, 1.0f);
    rings(0.16f);
    birds(true);
    feathers(true);
    wreath(true);
    Haze(p, 37, 7, t + 5.0f, ground + 70, ground - 130, 1050, 270, 3.2f, { 0.15f, 0.09f, 0.32f }, { 0.25f, 0.16f, 0.46f }, 0.58f * (0.25f + 0.75f * moon) * awake);
    Haze(p, 53, 7, t + 2.0f, ground + 100, ground - 50, 1000, 230, 2.8f, kVoid, { 0.05f, 0.03f, 0.09f }, 0.86f * sm(0.0f, 0.5f, t) * awake);
    // two low before her, like cloth laid round her feet; at the end more of them come over her
    static constexpr struct { float x, y, dir, len, bend, turn, wide; bool last; } kFold[] = {
        { 1250, 60, 186, 1500, 22, -30, 430, false }, { 1500, 80, -4, 1700, -18, 22, 430, false },
        { 350, 90, -22, 2000, 4, 30, 700, true }, { 2900, 90, -160, 2000, -4, -30, 700, true }, { 800, 220, -40, 1700, 30, 26, 760, true }, { 2350, 220, -140, 1700, -30, -26, 760, true },
    };
    for (int i = 0; i < 6; ++i) {
        const auto& s = kFold[i];
        const float g = s.last ? sm(0.0f, 0.62f, out - 0.05f * (i - 2)) : grow;
        if (g <= 0.0f) continue;
        Sweep(v, { s.x, ground + s.y }, deg(s.dir), s.len, deg(s.bend), deg(s.turn), t, 4.0f + i * 1.9f, g);
        Ribbon(p, pRibbon0 + i % 2, v, s.wide, t, 2.0f + i * 1.3f, g, s.last ? 0.97f : 0.86f, silk);
    }

    if (black > 0.0f) {                                                                                                // all goes out; the moon is the last of it
        p.dark(pRound, kVoid, black * vis * 0.98f);
        const float k = 1.0f - sm(0.55f, 0.95f, out);
        p.sprite(pRound, orb, 300, 300, 0, kLilac, 0.30f * k * black);
        p.sprite(pMoon, orb, 88, 88, 0, { 0.9f * k, 0.9f * k, 0.95f * k }, k * black);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::astaroth
