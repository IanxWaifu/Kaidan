// ui/signature_plagrixva.cpp: Genosynx Plagrixva. A shape in the dark with its wings drawn in, under smog that turns
// slowly above it; only the red cuts in its wings breathe. It throws the wings open, rears its head back and screams:
// the long beak opens, the cage of its chest fills with golden light, the red runs out along both wings and its eye
// flashes. The smog comes down round it at the end and the lights go out in it one after the other.
#include "signature_plagrixva.hpp"
#include "signature_pen.hpp"
#include <iterator>

namespace kaidan::signature_fx::plagrixva {
namespace {
using namespace pen;
#include "plagrixva_parts.inc"

constexpr float kOpen = 0.98f;                         // the wings are thrown open
constexpr float kScream = 1.78f;                       // the beak opens, the chest shines, the eye flashes
constexpr float kHush = 2.26f;                         // the beak closes
constexpr float kLeave = 2.52f;                        // the smog takes it
constexpr V2 kChest{ 915, 1205 };                      // the middle of the cage
constexpr V2 kEye{ 1129, 606 };
constexpr V2 kSmog{ 1050, 60 };                        // what the smog turns round
constexpr Tint kWhite{ 1, 1, 1 }, kGold{ 1.0f, 0.70f, 0.24f }, kPale{ 1.0f, 0.93f, 0.72f }, kRed{ 1.0f, 0.13f, 0.15f }, kHot{ 1.0f, 0.84f, 0.80f }, kCrimson{ 0.72f, 0.05f, 0.15f };

struct Pose {
    float t = 0;
    float beat = 0, bend = 0, tip = 0;                 // the wings: down from the shoulder, down from the joint, the blades trailing behind
    float spread = 1;                                  // how far the blades are fanned out; 1 as painted
    float lean = 0, neck = 0, head = 0, jaw = 0;
    float legs = 0, feet = 0, grip = 0, tail = 0, flow = 0, wind = 0;
    float breath = 0, lift = 0;
    V2 shake{};
};

// The whole of him, turned at the hips.
V2 Torso(V2 p, const Pose& q) {
    p = Turn(p, { 1090, 1420 }, q.lean);
    return { p.x + q.shake.x, p.y - q.lift + q.shake.y };
}
// What is painted as one piece: the neck bends out of the shoulders, the head turns on it as one solid piece, the crest
// and the curled feathers move in the air, the legs hang. `beak`: a point that belongs to the head wherever it is.
V2 Him(V2 p, const Pose& q, bool beak = false, bool leg = false) {
    const V2 at = p;
    const float head = beak ? 1.0f : sm(700.0f, 580.0f, at.y - std::max(at.x - 900.0f, 0.0f) * 0.60f) * sm(870.0f, 800.0f, at.y), neck = beak ? 1.0f : sm(1010.0f, 785.0f, at.y);
    const float crest = sm(960.0f, 640.0f, at.x) * sm(700.0f, 560.0f, at.y), curls = sm(735.0f, 575.0f, at.x) * sm(950.0f, 1060.0f, at.y), nape = sm(780.0f, 660.0f, at.x) * sm(600.0f, 680.0f, at.y) * sm(860.0f, 790.0f, at.y);
    if (crest > 0.0f) p.y += crest * (9.0f + 17.0f * q.wind) * std::sin(q.flow - at.x * -0.012f + 0.6f);
    if (curls + nape > 0.0f) { const float k = curls + nape, s = std::sin(q.flow * 1.15f + at.y * 0.011f + at.x * 0.010f); p.x += k * (6.0f + 9.0f * q.wind) * s; p.y += k * (4.0f + 9.0f * q.wind) * std::cos(q.flow * 0.9f + at.y * 0.013f); }
    const float cage = sm(330.0f, 90.0f, std::hypot(at.x - kChest.x, (at.y - kChest.y) * 0.85f));
    if (cage > 0.0f) p = { kChest.x + (p.x - kChest.x) * (1.0f + q.breath * cage), kChest.y + (p.y - kChest.y) * (1.0f + q.breath * cage) };
    // The hind leg swings from the hip. `leg`: a point of its own piece, that turns with it whole.
    const float low = sm(1400.0f, 1500.0f, at.y), hind = sm(1240.0f, 1560.0f, at.y) * (leg ? 1.0f : sm(mix(1150.0f, 1207.0f, low), mix(1235.0f, 1228.0f, low), at.x));
    if (hind > 0.0f) p = Turn(p, { 1290, 1230 }, (q.legs * -0.75f + deg(1.0f) * std::sin(q.t * 2.4f)) * hind);
    if (head > 0.0f) p = Turn(p, { 935, 640 }, q.head * head);
    if (neck > 0.0f) p = Turn(p, { 850, 985 }, q.neck * neck);
    return Torso(p, q);
}
// A foot: stiff from the ankle down, so no toe or claw ever bends; it hangs from the ankle, and its talons spread.
V2 Foot(V2 p, const Pose& q, V2 ankle, float top, float stiff, float turn, bool hind = false) {
    const float k = sm(top, stiff, p.y);
    p.x = ankle.x + (p.x - ankle.x) * (1.0f + q.grip * k);
    return Him(Turn(p, ankle, turn * k), q, false, hind);
}
V2 Jaw(V2 p, const Pose& q) { return Him(Turn(p, { 1092, 664 }, q.jaw), q, true); }

// The wing at screen right: all of it from the shoulder, what is past the joint from there, the blades closing up
// toward the leading edge like a fan. `side` 1; the other wing is its mirror, with its own points.
V2 WingR(V2 p, const Pose& q) {
    constexpr V2 root{ 1060, 935 }, joint{ 1255, 752 };
    const float dx = p.x - joint.x, dy = p.y - joint.y, r = std::hypot(dx, dy), past = std::max(std::atan2(dy, dx) + deg(100.0f), 0.0f);
    const float held = sm(deg(205.0f), deg(105.0f), past) * sm(20.0f, 240.0f, r);
    const float turn = held * (-(1.0f - q.spread) * past + q.bend + q.tip * sm(120.0f, 900.0f, r) + deg(1.6f) * std::sin(q.flow - r * 0.006f + past * 2.0f) * sm(200.0f, 800.0f, r));
    p = Turn(p, joint, turn);
    p = Turn(p, root, q.beat);
    p.x = root.x + (p.x - root.x) * (1.0f - 0.26f * std::fabs(q.beat));
    return Torso(p, q);
}
V2 WingL(V2 p, const Pose& q) {
    constexpr V2 root{ 670, 905 }, joint{ 600, 815 };
    const float dx = p.x - joint.x, dy = p.y - joint.y, r = std::hypot(dx, dy);
    float past = deg(-100.0f) - std::atan2(dy, dx);
    if (past < deg(-150.0f)) past += 2.0f * kPi;
    past = std::max(past, 0.0f);
    const float held = sm(deg(190.0f), deg(120.0f), past) * sm(20.0f, 260.0f, r);
    const float turn = held * ((1.0f - q.spread) * past - q.bend * 0.8f - q.tip * sm(120.0f, 800.0f, r) - deg(1.6f) * std::sin(q.flow - r * 0.006f + past * 2.0f + 0.8f) * sm(200.0f, 700.0f, r));
    p = Turn(p, joint, turn);
    p = Turn(p, root, -q.beat * 0.92f);
    p.x = root.x + (p.x - root.x) * (1.0f - 0.26f * std::fabs(q.beat));
    return Torso(p, q);
}
V2 BatR(V2 p, const Pose& q) {
    const float far_k = sm(1380.0f, 1500.0f, p.x);
    p.y += 10.0f * sm(1450.0f, 1800.0f, p.x) * std::sin(q.flow * 1.3f - p.x * 0.012f);
    p = Turn(p, { 1410, 1055 }, (q.beat * 0.9f + q.tip * 1.6f + deg(2.5f) * std::sin(q.t * 3.1f)) * far_k);
    return Torso(Turn(p, { 1120, 1015 }, q.beat * 0.55f + q.tip * 0.6f), q);
}
V2 BatL(V2 p, const Pose& q) {
    p.y += 7.0f * sm(600.0f, 350.0f, p.x) * std::sin(q.flow * 1.3f + p.x * 0.014f);
    return Torso(Turn(p, { 665, 1030 }, -q.beat * 0.8f - q.tip * 1.2f - deg(2.0f) * std::sin(q.t * 3.1f + 0.5f)), q);
}
V2 Tail(V2 p, const Pose& q) {
    const float k = sm(1180.0f, 1720.0f, p.x), a = q.tail * k + deg(5.0f) * k * std::sin(q.t * 2.6f - p.x * 0.0042f);
    return Torso(Turn(p, { 1200, 1140 }, a), q);
}

// Mist: wide soft banks that drift sideways, swell, thin out and are followed by others, rolling a little as they go.
void Haze(const Pen& p, int seed, int count, float t, float y0, float y1, float wide, float tall, float life, Tint a, Tint b, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.2f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 29 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), way = i & 1 ? 1.0f : -1.0f, w = wide * (0.75f + 0.5f * k) * (0.85f + 0.35f * f), h = tall * (0.75f + 0.5f * g) * (0.80f + 0.45f * f);
        const V2 o{ mix(-420.0f, 2520.0f, (i + rnd(seed + 3, n)) / count) + way * 330.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 130.0f * f };
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 8, 5, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, false);
        });
    }
}

// The smog above him: a slow whirl seen from below its rim. `spin` is how far it has turned, `wide` its size, `down`
// how far it has come down round him.
struct Whirl { float spin, wide, down; };
V2 Round(const Whirl& w, float a, float r) {
    const float x = std::cos(a) * r * w.wide, y = std::sin(a) * r * w.wide * 0.27f;
    return { kSmog.x + x * 0.985f + y * 0.17f, kSmog.y + y - x * 0.075f + w.down * (0.92f + 0.08f * std::sin(a)) };
}
// One long wisp of it, bent along its way round. It moves with the whirl and winds slowly inward.
void Wisp(const Pen& p, const Whirl& w, int id, float a, float span, float r0, float r1, float thick, Tint c, float alpha) {
    constexpr int n = 26;
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    const float v0 = (s[1] + 1.0f) / kAtlasH, v1 = (s[1] + s[3] - 1.0f) / kAtlasH;
    p.dl->PrimReserve(n * 6, (n + 1) * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i < n; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i <= n; ++i) {
        const float k = (float)i / n, b = a + span * k, r = mix(r0, r1, k) * (1.0f + 0.05f * std::sin(b * 3.0f + r0));
        const V2 o = Round(w, b, r);
        const float near_k = 0.5f + 0.5f * std::sin(b), h = std::min(0.5f * thick * (0.85f + 0.35f * near_k), r * 0.8f);          // laid flat in the whirl, so it never folds over itself
        const float e = p.inside(o, true) * (0.50f + 0.50f * near_k), u = (s[0] + 1.0f + (s[2] - 2.0f) * k) / kAtlasW;
        const ImU32 col = IM_COL32(Pen::byte(c.r * (0.62f + 0.38f * near_k)), Pen::byte(c.g * (0.62f + 0.38f * near_k)), Pen::byte(c.b * (0.62f + 0.38f * near_k)), Pen::byte(e * alpha));
        p.dl->PrimWriteVtx(p.at(Round(w, b, r + h)), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at(Round(w, b, r - h)), { u, v1 }, col);
    }
}
void Smog(const Pen& p, const Whirl& w, float t, float alpha, float from, float to, bool front) {
    for (int i = 0; i < 17; ++i) {                                                                                    // its body: soft banks carried round
        const float a = w.spin * 0.8f + 2.0f * kPi * i / 17.0f + 0.4f * rnd(140, i), r = mix(260.0f, 1120.0f, rnd(141, i)), s = std::sin(a);
        if ((s > 0.15f) != front) continue;
        const V2 o = Round(w, a, r);
        const float k = rnd(142, i), wide = mix(480.0f, 780.0f, k) * w.wide, *m = kPart[pMist0 + i % 3];
        p.part(pMist0 + i % 3, 7, 4, mix({ 0.42f, 0.39f, 0.49f }, { 0.60f, 0.50f, 0.55f }, k), (front ? 0.40f : 0.62f) * alpha * (0.75f + 0.25f * s), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * wide, o.y + y * wide * 0.36f - x * 40.0f + 26.0f * std::sin(t * 1.7f + x * 3.0f + i) };
            e = p.inside(v, true);
        });
    }
    for (int i = 0; i < 20; ++i) {
        const float life = mix(2.0f, 3.2f, rnd(120, i)), ph = t / life + rnd(121, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 37 + i;
        const float k = rnd(122, n), r = mix(420.0f, 1300.0f, rnd(123, n)) * (1.0f - 0.18f * f), a = rnd(124, n) * 2.0f * kPi + w.spin * mix(1.25f, 0.80f, k), span = mix(1.5f, 2.7f, rnd(125, n));
        if ((std::sin(a + span * 0.5f) > 0.15f) != front) continue;
        const bool ember = i % 4 == 3;
        const Tint c = ember ? mix({ 0.86f, 0.22f, 0.12f }, { 0.98f, 0.42f, 0.22f }, k) : mix({ 0.50f, 0.47f, 0.55f }, { 0.80f, 0.74f, 0.78f }, k);
        Wisp(p, w, i & 1 ? pStreak1 : pStreak0, a, span, r, r * 0.52f, ember ? mix(190.0f, 300.0f, k) : mix(420.0f, 760.0f, rnd(126, n)), c, (ember ? 0.60f : 0.62f) * alpha * mix(from, to, k) * std::pow(std::sin(kPi * f), 0.7f) * (front ? 0.75f : 1.0f));
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.36f, t) * (1.0f - sm(0.80f, 1.0f, out)), him = 1.0f - sm(0.26f, 0.62f, out);
    const float open = t - kOpen, cry = t - kScream, burst = cry < 0.0f ? 0.0f : std::exp(-cry * 3.4f), gust = open < 0.0f ? 0.0f : std::exp(-open * 3.0f);
    const float awake = sm(0.0f, 0.55f, open), blaze = sm(-0.05f, 0.24f, cry) * (1.0f - 0.45f * sm(kHush, kLeave + 0.35f, t)), scream = sm(-0.03f, 0.17f, cry) * (1.0f - sm(kHush - 0.12f, kHush + 0.26f, t));
    const float away = sm(0.0f, 0.75f, out);

    Pose q;
    q.t = t;
    q.wind = 0.25f + 0.55f * awake + 0.5f * gust + 0.45f * scream;
    q.flow = t * 3.3f + 1.6f * sm(0.0f, 0.8f, open) + 1.3f * sm(0.0f, 0.8f, cry);
    {
        // Drawn in; a little deeper just before; then thrown up and open past the painting, and slow beats from there.
        const float dip = sm(kOpen - 0.34f, kOpen - 0.04f, t) * (1.0f - sm(kOpen - 0.02f, kOpen + 0.16f, t)), k = cl(open / 0.62f), rise = 1.0f - std::pow(1.0f - k, 3.0f);
        const float w = 2.0f * kPi * (t - kOpen) / 1.02f, on = sm(0.30f, 0.85f, open), wave = std::sin(w - 1.9f), lag = std::sin(w - 2.9f), last = std::sin(w - 3.8f);
        const float held = 1.0f - 0.35f * scream;                                                                    // while it screams they are held wide
        q.beat = deg(20.0f) * (1.0f - rise) + deg(5.0f) * dip - deg(7.0f) * std::sin(kPi * cl(open / 0.8f)) + deg(9.0f) * wave * on * held + deg(6.0f) * scream + deg(16.0f) * away;
        q.bend = deg(26.0f) * (1.0f - rise) + deg(6.0f) * dip + deg(7.5f) * lag * on * held + deg(18.0f) * away;
        q.tip = -deg(13.0f) * std::sin(kPi * cl(open / 0.55f)) + deg(6.0f) * last * on * held;
        q.spread = 0.52f - 0.05f * dip + 0.50f * rise + 0.07f * std::sin(kPi * cl(open / 0.9f)) + 0.06f * scream - 0.035f * wave * on - 0.34f * away;
        q.lift = -46.0f * (1.0f - rise) - 24.0f * dip + 30.0f * std::sin(w - 0.7f) * on * held + 20.0f * scream - 40.0f * away;
        q.legs = deg(-7.0f) * (1.0f - rise) + deg(5.0f) * std::sin(w - 2.2f) * on + deg(2.0f) * std::sin(t * 2.0f);
        // the feet trail the legs a little; the talons are drawn together at first, are thrown open with the wings, and strain wide as it screams
        q.feet = deg(9.0f) * (1.0f - rise) - deg(5.0f) * std::sin(kPi * cl(open / 0.7f)) + deg(4.5f) * std::sin(w - 3.0f) * on - deg(3.0f) * scream + deg(8.0f) * away;
        q.grip = -0.13f * (1.0f - rise) - 0.05f * dip + 0.11f * std::sin(kPi * cl(open / 0.7f)) + 0.03f * rise + 0.08f * scream + 0.015f * std::sin(t * 2.7f) - 0.12f * away;
    }
    {
        // The head hangs; it dips and draws in before the scream, then is thrown up and forward with the beak wide.
        const float draw = sm(-0.42f, -0.10f, cry) * (1.0f - sm(-0.07f, 0.10f, cry)), idle = std::sin(t * 2.0f + 0.5f);
        q.neck = deg(9.0f) * (1.0f - awake) + deg(8.0f) * draw - deg(7.0f) * scream + deg(1.2f) * idle + deg(5.0f) * away;
        q.head = deg(13.0f) * (1.0f - awake) + deg(10.0f) * draw - deg(15.0f) * scream + deg(1.5f) * std::sin(t * 2.0f - 0.4f) + deg(9.0f) * away;
        q.jaw = deg(17.0f) * scream + deg(1.0f) * scream * std::sin(t * 37.0f) + deg(1.5f) * gust;
        q.lean = deg(5.5f) * (1.0f - awake) + deg(3.0f) * draw - deg(4.0f) * scream + deg(1.3f) * std::sin(t * 1.7f);
        q.breath = 0.014f * std::sin(t * 3.4f) - 0.020f * draw + 0.034f * scream;
        q.tail = deg(-10.0f) * (1.0f - awake) + deg(9.0f) * scream + deg(5.0f) * std::sin(t * 1.9f);
        const float s = 3.4f * scream * (0.35f + 0.65f * burst);
        q.shake = { s * std::sin(t * 71.0f), s * std::sin(t * 83.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.335f, 0.452f, sm(0.1f, kOpen + 0.55f, t)) + 0.010f * sm(0.0f, 0.9f, cry) + 0.012f * burst - 0.030f * away;
    p.midx = 1055.0f; p.midy = 925.0f;
    p.ox = bx; p.oy = ds.y * 0.5f;
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, { 0.022f, 0.012f, 0.024f }, dim);
    p.show = vis;
    const float ground = p.below();
    const V2 chest = Him(kChest, q), eye = Him(kEye, q);

    // ---- light in the air behind him, the mist, and the far side of the smog
    p.sprite(pRound, { 1055, 1000 }, 1750, 1350, 0, kCrimson, 0.13f + 0.15f * awake + 0.08f * blaze);
    if (blaze > 0.0f) {
        const float g = blaze * him;
        p.sprite(pRound, chest, 1150, 1000, 0, { 0.95f, 0.50f, 0.14f }, (0.17f + 0.16f * burst) * g);
        p.sprite(pRays, chest, 1500, 1500, t * 0.17f, kGold, 0.46f * g);
        p.sprite(pRays, chest, 1120, 1120, 0.9f - t * 0.23f, kGold, 0.55f * g);
    }
    const float climb = sm(0.0f, 1.0f, t) * (0.40f + 0.60f * awake) * (1.0f - sm(0.45f, 1.0f, out));
    Haze(p, 11, 9, t, ground - 40, ground - 700, 920, 400, 3.4f, { 0.58f, 0.06f, 0.15f }, { 0.60f, 0.16f, 0.36f }, 0.58f * climb);
    p.mist(pSmoke0, 21, 11, t, -420, 2520, ground - 60, ground - 560, 330, 260, 560, 3.0f, { 0.36f, 0.05f, 0.11f }, { 0.44f, 0.14f, 0.34f }, 0.36f * climb);
    Whirl w;
    w.spin = 0.95f * t + 1.1f * sm(-0.1f, 1.0f, open) + 1.5f * sm(0.0f, 1.1f, cry) + 2.2f * out * out;
    w.wide = 0.82f + 0.16f * awake + 0.10f * sm(0.0f, 0.5f, cry) - 0.34f * away;
    w.down = 900.0f * sm(0.0f, 0.85f, out);
    const float smog = sm(0.05f, 0.75f, t) * (0.66f + 0.34f * awake) * (1.0f - sm(0.62f, 1.0f, out));
    Smog(p, w, t, smog, 0.75f, 1.0f, false);

    // dark feathers the whirl has torn loose
    for (int i = 0; i < 13; ++i) {
        const float a = rnd(171, i) * 2.0f * kPi + w.spin * mix(0.75f, 1.15f, rnd(172, i)), r = mix(620.0f, 1180.0f, rnd(173, i)), fall = std::fmod(t * mix(0.16f, 0.30f, rnd(174, i)) + rnd(175, i), 1.0f), s = mix(46.0f, 88.0f, rnd(176, i));
        const V2 o{ 1055 + std::cos(a) * r * w.wide, mix(60.0f, 1750.0f, fall) + std::sin(a) * r * 0.22f };
        const float flat = 0.30f + 0.70f * std::fabs(std::sin(t * mix(1.3f, 2.6f, rnd(177, i)) + i)), lum = mix(0.12f, 0.24f, rnd(178, i)) + 0.10f * blaze;
        p.sprite(pFeather0 + (i & 1), o, s * 0.42f * flat, s, a * 1.3f + t * mix(-1.2f, 1.2f, rnd(179, i)), { lum * 1.25f, lum * 0.95f, lum * 1.05f }, 0.90f * sm(-0.05f, 0.25f, open) * std::sin(kPi * fall) * (1.0f - sm(0.2f, 0.7f, out)) * p.inside(o, true));
    }

    // ---- he himself: little more than a shape at first; then the red of his own wings and the gold of his chest light him
    const float seen = mix(0.17f, 0.86f, sm(-0.02f, 0.50f, open)) + 0.14f * blaze - 0.30f * away;
    const auto shade = [&](V2 at, Tint& c, float gold_k) {
        const float d = std::hypot(at.x - kChest.x, at.y - kChest.y), g = blaze * sm(900.0f, 120.0f, d) * gold_k, low = 1.0f - 0.08f * sm(1600.0f, 1900.0f, at.y);
        c = { cl(seen * low * (1.0f + 0.10f * g)), cl(seen * low * (0.97f - 0.03f * g)), cl(seen * low * (0.99f - 0.32f * g)) };
    };
    // The red in the wings: a slow breath while he waits; a wave from the shoulder out as they open, and again as he screams.
    const auto cuts = [&](float d) {                                                                                  // d: how far out, 0 to 1
        const float idle = 0.26f + 0.16f * std::sin(t * 4.2f - d * 3.0f), first = open - d * 0.30f, second = cry - d * 0.34f;
        const float run = (first > 0.0f ? sm(0.0f, 0.07f, first) * std::exp(-first * 2.6f) : 0.0f) * 0.75f + (second > 0.0f ? sm(0.0f, 0.07f, second) * (0.45f + 0.75f * std::exp(-second * 2.2f)) : 0.0f);
        return (mix(idle, 0.44f + 0.15f * std::sin(t * 5.0f - d * 4.0f), awake) + run) * (1.0f - sm(0.55f, 0.92f, out + 0.25f * d));
    };
    const float lights = 1.0f - sm(0.45f, 0.86f, out);                                                                 // they outlast his shape
    p.part(pTail, 24, 10, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 0.6f); v = Tail(v, q); });
    p.part(pBatR, 22, 8, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 0.6f); c = { c.r * 0.86f, c.g * 0.84f, c.b * 0.90f }; v = BatR(v, q); });
    p.part(pBatL, 14, 7, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 0.6f); c = { c.r * 0.86f, c.g * 0.84f, c.b * 0.90f }; v = BatL(v, q); });
    p.part(pWingR, 24, 28, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 0.5f); v = WingR(v, q); });
    p.part(pWingL, 20, 28, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 0.5f); v = WingL(v, q); });
    p.part(pGlowR, 14, 20, kWhite, 0.92f * lights, [&](V2& v, float& a, Tint&) { a = cl(cuts(cl(std::hypot(v.x - 1130.0f, v.y - 930.0f) / 640.0f))); v = WingR(v, q); });
    p.part(pGlowL, 10, 18, kWhite, 0.92f * lights, [&](V2& v, float& a, Tint&) { a = cl(cuts(cl(std::hypot(v.x - 640.0f, v.y - 920.0f) / 560.0f))); v = WingL(v, q); });
    // light of the cuts in the air round the wings
    static constexpr struct { float x, y, r; } kCuts[] = { { 1372, 438, 190 }, { 1452, 582, 230 }, { 1405, 738, 220 }, { 1310, 856, 170 }, { 1205, 918, 130 } }, kCutsL[] = { { 432, 525, 180 }, { 440, 672, 150 }, { 512, 790, 150 }, { 592, 898, 130 } };
    for (const auto& s : kCuts) p.sprite(pRound, WingR({ s.x, s.y }, q), s.r, s.r, 0, kRed, 0.30f * cl(cuts(cl(std::hypot(s.x - 1130.0f, s.y - 930.0f) / 640.0f))) * lights);
    for (const auto& s : kCutsL) p.sprite(pRound, WingL({ s.x, s.y }, q), s.r, s.r, 0, kRed, 0.30f * cl(cuts(cl(std::hypot(s.x - 640.0f, s.y - 920.0f) / 560.0f))) * lights);

    // ---- the open beak: the dark of the mouth between its two halves, lit from the throat, behind both of them
    if (q.jaw > 0.004f) {
        static constexpr V2 kRim[] = { { 1096, 657 }, { 1120, 669 }, { 1150, 675 }, { 1185, 687 }, { 1215, 701 }, { 1245, 718 }, { 1285, 747 }, { 1314, 770 } };
        constexpr int n = (int)std::size(kRim);
        const float* r = kPart[pRound];
        const ImVec2 uv((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve((n - 1) * 6, n * 2);
        const unsigned base = dl->_VtxCurrentIdx;
        for (int i = 0; i + 1 < n; ++i) { const unsigned b = base + i * 2; for (unsigned k : { b, b + 1, b + 3, b, b + 3, b + 2 }) dl->PrimWriteIdx((ImDrawIdx)k); }
        for (int i = 0; i < n; ++i) {
            const float k = (float)i / (n - 1), deep = 1.0f - sm(0.0f, 0.62f, k), a = him * vis * (1.0f - 0.9f * sm(0.45f, 1.0f, k));
            const Tint up = mix({ 0.050f, 0.012f, 0.024f }, { 0.34f, 0.045f, 0.035f }, deep * scream), down = mix({ 0.085f, 0.018f, 0.032f }, { 0.62f, 0.13f, 0.06f }, deep * scream);
            dl->PrimWriteVtx(p.at(Him({ kRim[i].x, kRim[i].y - 9.0f * (1.0f - k) - 3.0f }, q)), uv, IM_COL32(Pen::byte(up.r), Pen::byte(up.g), Pen::byte(up.b), Pen::byte(a)));
            dl->PrimWriteVtx(p.at(Jaw({ kRim[i].x, kRim[i].y + 7.0f }, q)), uv, IM_COL32(Pen::byte(down.r), Pen::byte(down.g), Pen::byte(down.b), Pen::byte(a)));
        }
    }
    p.part(pBody, 26, 46, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 1.0f); v = Him(v, q); });
    p.part(pLegH, 6, 14, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 1.0f); v = Foot(v, q, { 1260, 1742 }, 1690.0f, 1775.0f, q.feet * -0.7f, true); });
    p.part(pLegL, 9, 9, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 1.0f); v = Foot(v, q, { 800, 1468 }, 1462.0f, 1506.0f, q.feet * 1.15f + q.legs); });
    p.part(pLegM, 8, 16, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 1.0f); v = Foot(v, q, { 1026, 1472 }, 1444.0f, 1530.0f, q.feet + q.legs * 0.8f); });
    p.part(pJaw, 8, 5, kWhite, him, [&](V2& v, float&, Tint& c) { shade(v, c, 1.0f); v = Jaw(v, q); });

    // ---- the lights in him: the spots of the neck, one after another up to the throat, and the gold in the cage
    p.part(pGlowN, 10, 14, kWhite, lights, [&](V2& v, float& a, Tint&) {
        const float d = cl((1010.0f - v.y) / 370.0f), up = cry + 0.26f - d * 0.30f;
        a = cl((0.20f + 0.12f * std::sin(t * 4.2f - d * 3.0f)) * (0.5f + 0.5f * awake) + (up > 0.0f ? sm(0.0f, 0.08f, up) * (0.50f + 0.55f * std::exp(-up * 2.0f)) * mix(1.0f, 0.5f, sm(kHush, kLeave, t)) : 0.0f));
        v = Him(v, q);
    });
    const float ember = (0.14f + 0.07f * std::sin(t * 3.4f)) * (0.4f + 0.6f * awake) + sm(-0.40f, -0.02f, cry) * 0.22f, gold = cl(ember + blaze * (0.86f + 0.08f * std::sin(t * 9.0f)) + 0.2f * burst);
    p.part(pGold, 8, 8, kWhite, him * gold, [&](V2& v, float&, Tint&) { v = Him(v, q); });
    if (blaze > 0.0f) {
        const float g = blaze * him, f = 1.0f + 0.05f * std::sin(t * 17.0f);
        p.sprite(pRound, chest, 430 * f, 410 * f, 0, kGold, (0.34f + 0.20f * burst) * g);
        p.sprite(pRound, { chest.x - 15, chest.y }, 190 * f, 185 * f, 0, kPale, (0.24f + 0.42f * burst) * g);
        for (int i = 0; i < 7; ++i) {                                                                                 // soft shafts out between the ribs
            const float a = deg(-78.0f + 58.0f * i) + 0.22f * std::sin(t * 1.3f + i * 2.1f) + t * 0.10f, l = 560.0f + 150.0f * std::sin(t * 2.3f + i * 1.7f) + 160.0f * burst, c = std::cos(a), s = std::sin(a);
            const float* m = kPart[pShafts];
            p.part(pShafts, 3, 8, mix(kGold, kPale, 0.35f), (0.17f + 0.32f * burst) * g * (0.75f + 0.25f * std::sin(t * 3.1f + i * 1.9f)), [&](V2& v, float& k, Tint&) {
                const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * l * 0.52f, y = (v.y - m[5]) / (m[3] * m[6]) * 1.9f * l;
                v = { chest.x + c * y + s * x, chest.y + s * y - c * x };
                k = p.inside(v, true);
            });
        }
        p.sprite(pRound, chest, 1000, 34, deg(-6.0f), kPale, 0.55f * burst * g);
    }
    // his breath, thrown out of the beak: hot haze, never a flame
    if (scream > 0.0f) {
        const V2 gape = Him({ 1240, 735 }, q), tip = Jaw({ 1330, 790 }, q), top = Him({ 1330, 765 }, q);
        const float dx = 0.5f * (tip.x + top.x) - Him({ 1100, 660 }, q).x, dy = 0.5f * (tip.y + top.y) - Him({ 1100, 660 }, q).y, d = std::max(std::hypot(dx, dy), 1.0f);
        for (int i = 0; i < 9; ++i) {
            const float ph = t / 0.62f + i / 9.0f, f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 11 + i;
            const float k = rnd(161, n) - 0.5f, go = 60.0f + 560.0f * std::sqrt(f), r = mix(34.0f, 210.0f, f);
            p.sprite(pSmoke0 + (n & 1), { gape.x + dx / d * go - dy / d * k * 0.55f * go, gape.y + dy / d * go + dx / d * k * 0.55f * go }, r * 1.2f, r, k * 6.0f + f, mix({ 1.0f, 0.42f, 0.20f }, { 0.62f, 0.10f, 0.16f }, cl(f * 1.6f)), 0.55f * scream * std::sin(kPi * std::pow(f, 0.55f)));
        }
        p.sprite(pRound, Him({ 1130, 684 }, q), 90, 74, 0, { 1.0f, 0.36f, 0.16f }, 0.50f * scream);
    }

    // ---- his eye: an ember in the dark; at the scream a red flash with long soft arms, that dies down to a glow
    {
        const float on = sm(0.15f, 0.5f, t) * (1.0f - sm(0.62f, 0.95f, out)), blink = 0.80f + 0.20f * std::sin(t * 6.0f), flash = cry < -0.02f ? 0.0f : sm(-0.02f, 0.07f, cry) * std::exp(-std::max(cry - 0.10f, 0.0f) / 0.30f), first = open < 0.0f ? 0.0f : sm(0.0f, 0.06f, open) * std::exp(-open / 0.16f) * 0.5f;
        const float k = std::max(flash, first), a = deg(-14.0f) + q.head + 0.25f * sm(0.0f, 0.6f, cry);
        p.sprite(pRound, eye, 92 + 190 * k, 92 + 190 * k, 0, kRed, (0.40f * blink + 0.45f * k) * on);
        p.sprite(pRound, eye, 26 + 34 * k, 20 + 34 * k, 0, kHot, (0.55f * blink + 0.45f * k) * on);
        if (k > 0.01f) {
            p.sprite(pRound, eye, 620 * k, 17, a, kRed, 0.95f * k * on);
            p.sprite(pRound, eye, 330 * k, 9, a, kHot, 1.00f * k * on);
            p.sprite(pRound, eye, 14, 330 * k, a, kRed, 0.90f * k * on);
            p.sprite(pRound, eye, 7, 180 * k, a, kHot, 0.95f * k * on);
        }
    }

    // ---- what passes in front of him: sparks, the near side of the smog, mist low down
    for (int i = 0; i < 32; ++i) {
        const float life = mix(1.3f, 2.4f, rnd(80, i)), ph = t / life + rnd(81, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ 1055 + (rnd(82, n) * 2 - 1) * 1450 + 60 * std::sin(t * 1.6f + i), mix(ground - 80, 500.0f, rnd(83, n)) - f * mix(260.0f, 620.0f, rnd(84, n)) };
        const float r = mix(4.0f, 9.0f, rnd(85, n)) * (1.0f - 0.4f * f), e = std::sin(kPi * std::pow(f, 0.7f)) * (0.20f * sm(0.3f, 1.0f, t) + 0.50f * awake + 0.30f * blaze) * (1.0f - sm(0.4f, 0.9f, out)) * p.inside(o, true);
        const bool g = i % 3 == 0;
        p.sprite(pRound, o, r * 3.8f, r * 3.8f, 0, g ? kGold : kRed, 0.42f * e * (g ? 0.3f + 0.7f * blaze : 1.0f));
        p.sprite(pRound, o, r, r, 0, g ? kPale : kHot, 0.90f * e * (g ? 0.3f + 0.7f * blaze : 1.0f));
    }
    Smog(p, w, t, smog * (0.45f + 0.75f * away), 0.75f, 1.0f, true);
    if (away > 0.0f) for (int i = 0; i < 8; ++i) {                                                                    // and it closes over him
        const float a = w.spin * 1.2f + 2.0f * kPi * i / 8.0f, k = rnd(191, i), wide = mix(620.0f, 900.0f, k);
        const V2 o{ 1050 + std::cos(a) * 420.0f, mix(300.0f, 1500.0f, (i + 0.5f) / 8.0f) + std::sin(a) * 120.0f };
        p.sprite(pMist0 + i % 3, o, wide * (0.8f + 0.4f * out), wide * 0.44f * (0.8f + 0.4f * out), 0.25f * std::sin(a), mix({ 0.36f, 0.32f, 0.40f }, { 0.46f, 0.22f, 0.28f }, k), 0.62f * sm(0.06f, 0.42f, out) * (1.0f - sm(0.55f, 0.98f, out)));
    }
    Haze(p, 37, 8, t + 5.0f, ground + 60, ground - 150, 880, 250, 2.8f, { 0.66f, 0.08f, 0.19f }, { 0.76f, 0.26f, 0.46f }, 0.70f * climb);
    p.mist(pSmoke0, 61, 8, t, -420, 2520, ground + 40, ground - 90, 150, 240, 430, 2.6f, { 0.32f, 0.05f, 0.10f }, { 0.50f, 0.16f, 0.36f }, 0.40f * climb);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::plagrixva
