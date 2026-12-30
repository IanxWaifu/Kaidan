// ui/signature_belial.cpp: Daemon Belial. A last pale light falls on a knight in the dark, and goes out. Only the lines
// of his visor are left; then the air behind him turns to blood, and the black smoke of what he is bound to climbs over
// his shoulders and reaches round him in tendrils, red running down them into him. He lifts the sword and drives it down, and everything
// breaks open in blood red. At the end the tendrils close, and the dark has only the eyes left in it.
#include "signature_belial.hpp"
#include "signature_pen.hpp"

namespace kaidan::signature_fx::belial {
namespace {
using namespace pen;
#include "belial_parts.inc"

constexpr float kSnuff = 0.86f;                        // the light from above goes out
constexpr float kOpen = 1.04f;                         // red swells up behind him, and the smoke with it
constexpr float kSlam = 1.90f;                         // the sword comes down
constexpr float kLeave = 2.62f;                        // the tendrils close
constexpr V2 kVisor{ 1962, 336 };
constexpr V2 kHeart{ 1985, 760 };                      // what the smoke turns round
constexpr Tint kWhite{ 1, 1, 1 }, kPale{ 1.0f, 0.88f, 0.66f }, kBlood{ 0.86f, 0.02f, 0.05f }, kRed{ 1.0f, 0.07f, 0.07f }, kDeep{ 0.40f, 0.0f, 0.03f }, kHot{ 1.0f, 0.60f, 0.48f }, kVoid{ 0.012f, 0.004f, 0.010f };

struct Pose {
    float t = 0, flow = 0, wind = 0;
    float raise = 0, tilt = 0;                         // the sword and the hand that holds it
    float horns = 0;                                   // how far the horned shoulders spread
    float lean = 0, breath = 0, cape = 0;              // cape: how far it is thrown out to both sides
    V2 shake{};
};

V2 All(V2 p, const Pose& q) {
    p = Turn(p, { 1985, 2000 }, q.lean);
    return { p.x + q.shake.x, p.y + q.shake.y };
}
// The knight: armour stands still but for the breath in it and the horns of the shoulders; from the belt down it is all
// cloth, that waves more the lower and the further out it hangs.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float left = sm(1850.0f, 1640.0f, at.x) * sm(760.0f, 480.0f, at.y), right = sm(2070.0f, 2280.0f, at.x) * sm(800.0f, 480.0f, at.y);
    if (left > 0.0f) p = Turn(p, { 1720, 720 }, -q.horns * left);
    if (right > 0.0f) p = Turn(p, { 2330, 700 }, q.horns * right);
    const float chest = sm(1250.0f, 900.0f, at.y);
    p.y -= q.breath * 9.0f * chest;
    p.x += (at.x - 1960.0f) * q.breath * 0.010f * chest;
    const float fore = sm(2415.0f, 2510.0f, at.x) * sm(2690.0f, 2600.0f, at.x) * sm(745.0f, 860.0f, at.y) * sm(1180.0f, 1010.0f, at.y);
    p.y -= 0.55f * q.raise * fore;
    const float low = sm(1180.0f, 2100.0f, at.y), side = std::fabs(at.x - 1985.0f), out = sm(420.0f, 1700.0f, side), way = at.x < 1985.0f ? -1.0f : 1.0f;
    if (low > 0.0f) {
        const float w = low * (0.35f + 0.65f * q.wind);
        p.x += w * (20.0f + 34.0f * out) * std::sin(q.flow - at.y * 0.0060f + side * 0.0026f) + w * 9.0f * std::sin(q.flow * 1.8f - at.y * 0.013f + at.x * 0.006f);
        p.y += w * (10.0f + 46.0f * out) * std::sin(q.flow * 0.9f - side * 0.0042f + 1.0f);
    }
    const float wing = sm(1230.0f, 1500.0f, at.y) * out;
    p.x += way * 90.0f * q.cape * wing;
    p.y -= q.cape * wing * (120.0f + 80.0f * std::sin(q.flow * 1.1f - side * 0.0058f + (way > 0.0f ? 0.8f : 0.0f)));
    return All(p, q);
}
V2 Blade(V2 p, const Pose& q) {
    p = Turn(p, { 2380, 900 }, q.tilt);
    p.y -= q.raise;
    return All(p, q);
}

// The painting's own smoke, always turning: three of it in turn come up, wind round their middle and fade.
// `hx`, `hy`: what it winds round; `way` which way; `size` how large; `lift` moves all of it.
void Shroud(const Pen& p, int id, V2 mid, float way, float t, float life, float size, V2 lift, bool flip, Tint c, float alpha) {
    if (alpha <= 0.004f) return;
    for (int i = 0; i < 3; ++i) {
        const float ph = t / life + i / 3.0f, f = ph - std::floor(ph), a = way * (f - 0.5f) * 0.85f, s = size * (0.86f + 0.30f * f);
        const float ca = std::cos(a) * s, sa = std::sin(a) * s;
        p.part(id, 12, 12, c, alpha * std::pow(std::sin(kPi * f), 0.9f), [&](V2& v, float& e, Tint&) {
            float x = v.x - mid.x, y = v.y - mid.y;
            const float r = std::hypot(x, y);
            x += 34.0f * std::sin(t * 1.9f + y * 0.0062f + i * 2.0f) + 16.0f * std::sin(t * 3.1f - y * 0.013f);
            y += 34.0f * std::sin(t * 1.6f + x * 0.0056f + i * 1.3f) + 12.0f * std::sin(r * 0.012f - t * 3.4f);
            v = { mid.x + lift.x + (flip ? -1.0f : 1.0f) * (x * ca - y * sa), mid.y + lift.y + x * sa + y * ca };
            e = p.inside(v, true);
        });
    }
}

// One tendril: it leaves `root` along `dir`, writhes, and curls up on itself toward its end like the strands in the
// painting. `grown` 0 to 1 is how much of it there is. The points go to `v`, so that light can run along it.
constexpr int kJoints = 26;
void Coil(V2* v, V2 root, float dir, float length, float curl, float t, float phase, float grown) {
    V2 o = root;
    const float step = length * (0.25f + 0.75f * grown) / kJoints;
    for (int i = 0; i <= kJoints; ++i) {
        v[i] = o;
        const float k = (float)i / kJoints;
        const float a = dir + 0.55f * std::sin(t * 1.5f + phase - k * 4.2f) * (0.25f + 0.75f * k) + 0.24f * std::sin(t * 2.9f + phase * 1.7f - k * 9.0f) * k + curl * (k * k * 1.5f + 0.35f * k) * (0.75f + 0.25f * std::sin(t * 1.1f + phase));
        o = { o.x + std::cos(a) * step, o.y + std::sin(a) * step };
    }
}
void Tendril(const Pen& p, int id, const V2* v, float width, float grown, Tint c, float alpha) {
    alpha *= p.show * sm(0.0f, 0.12f, grown);
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    const float v0 = (s[1] + 1.0f) / kAtlasH, v1 = (s[1] + s[3] - 1.0f) / kAtlasH;
    p.dl->PrimReserve(kJoints * 6, (kJoints + 1) * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i < kJoints; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i <= kJoints; ++i) {
        const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, kJoints)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / kJoints, w = 0.5f * width * (1.0f - 0.45f * k);
        const ImU32 col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * p.inside(v[i], false)));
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
        const V2 o{ mix(450.0f, 3520.0f, (i + rnd(seed + 3, n)) / count) + way * 330.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 130.0f * f };
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 8, 5, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, false);
        });
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.34f, t) * (1.0f - sm(0.72f, 1.0f, out));
    const float open = t - kOpen, slam = t - kSlam, burst = slam < 0.0f ? 0.0f : std::exp(-slam * 3.2f), hell = 0.42f * sm(0.0f, 0.60f, open) + 0.58f * sm(-0.02f, 0.16f, slam);
    // the light from above: weak, then it stutters and is gone
    const float stutter = t < kSnuff - 0.30f ? 1.0f : 0.55f + 0.45f * std::sin(t * 61.0f) * std::sin(t * 23.0f);
    const float holy = sm(0.05f, 0.45f, t) * (1.0f - sm(kSnuff - 0.10f, kSnuff + 0.04f, t)) * stutter;
    const float close = sm(0.0f, 0.60f, out), black = sm(0.34f, 0.72f, out);

    Pose q;
    q.t = t;
    q.wind = 0.20f + 0.35f * sm(0.0f, 0.6f, open) + 0.45f * sm(0.0f, 0.2f, slam) + 0.5f * burst;
    q.flow = t * 2.6f + 1.8f * sm(0.0f, 0.9f, slam);
    {
        const float up = sm(0.12f, 0.70f, open), fall = sm(-0.10f, 0.0f, slam), knock = slam > 0.0f ? std::exp(-slam * 7.0f) * std::sin(slam * 30.0f) : 0.0f;
        q.raise = 215.0f * up * (1.0f - fall) - 16.0f * fall * (1.0f - sm(0.0f, 0.5f, slam)) + 16.0f * knock + 5.0f * std::sin(t * 1.7f);
        q.tilt = deg(-4.0f) * up * (1.0f - fall) + deg(0.8f) * knock;
        q.horns = deg(-2.0f) * (1.0f - up) + deg(1.4f) * up + deg(4.2f) * sm(0.0f, 0.22f, slam) + deg(2.0f) * burst + deg(0.7f) * std::sin(t * 1.9f) - deg(3.0f) * close;
        q.breath = std::sin(t * 1.9f) + 1.6f * up * (1.0f - fall);
        q.lean = deg(0.35f) * std::sin(t * 1.3f);
        q.cape = 0.10f * up + 0.62f * sm(0.0f, 0.30f, slam) + 0.38f * std::sin(kPi * cl(slam / 0.8f)) - 0.35f * close + 0.05f * std::sin(t * 2.2f);
        const float s = 11.0f * burst * burst;
        q.shake = { s * std::sin(t * 77.0f), s * std::sin(t * 91.0f + 1.0f) };
    }

    // He stands on the foot of the screen and looms up out of it, so that nothing of him ever ends above it.
    const float lift = mix(62.0f, 48.0f, sm(0.0f, kSlam, t)) * (1.0f - sm(-0.04f, 0.20f, slam));                      // until the blow he stands a little higher, his foot lost in the dark
    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.396f, 0.412f, sm(0.0f, kSlam, t)) + 0.030f * sm(-0.02f, 0.14f, slam) + 0.010f * burst + 0.012f * sm(0.1f, 1.6f, slam);
    p.midx = 2000.0f; p.midy = 2130.0f;
    p.ox = bx; p.oy = ds.y * 1.02f - lift * p.u;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, { 0.012f, 0.004f, 0.010f }, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above();
    const V2 visor = Him(kVisor, q);

    // ---- the last light there is, falling on him from high above
    if (holy > 0.0f) {
        const float* m = kPart[pShafts];
        for (int i = 0; i < 2; ++i)
            p.part(pShafts, 3, 8, kPale, (i ? 0.30f : 0.42f) * holy, [&](V2& v, float& e, Tint&) {
                const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]);
                v = { 1965.0f + (i ? -1.0f : 1.0f) * x * (820.0f + 200.0f * i) + 30.0f * std::sin(t * 0.8f + i), top - 420.0f + y * 2500.0f };
                e = p.inside(v, true);
            });
        p.sprite(pRound, { 1965, 260 }, 900, 620, 0, { 0.80f, 0.68f, 0.52f }, 0.20f * holy);
    }

    // Wide light that is gone before it reaches the sides of the screen.
    const auto air = [&](V2 o, float rx, float ry, Tint c, float alpha) {
        const float* m = kPart[pRound];
        p.part(pRound, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
            v = { o.x + ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * rx, o.y + ((v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f) * ry };
            const float x = p.at(v).x, w = 0.16f * ds.x;
            a = sm(0.0f, w, x) * sm(ds.x, ds.x - w, x);
        });
    };

    // ---- what he is bound to: red air, that swells up behind him
    air({ 2000, 900 }, 2300, 1700, kDeep, 0.55f * hell * (1.0f - 0.8f * black));
    air({ 2000, 620 }, 1350, 1000, kBlood, (0.34f * hell + 0.22f * burst) * (1.0f - black));
    for (int i = 0; i < 2; ++i) {                                                                                      // light behind the smoke on both sides, for its black to stand against
        const V2 o{ i ? 3150.0f : 800.0f, 980.0f + 40.0f * std::sin(t * 0.8f + i) };
        air(o, 1350, 1250, { 0.62f, 0.02f, 0.04f }, 0.62f * hell * (1.0f - sm(0.10f, 0.55f, out)));
        air({ o.x + (i ? -260.0f : 260.0f), o.y - 60.0f }, 760, 720, { 0.95f, 0.06f, 0.06f }, (0.42f * hell + 0.18f * burst) * (1.0f - sm(0.10f, 0.50f, out)));
    }
    if (slam > 0.0f) p.sprite(pRays, { visor.x, visor.y + 200 }, 2100, 2100, t * 0.10f, kBlood, (0.34f + 0.34f * burst) * (1.0f - black));
    air({ 2000, 380 }, 1750, 980, { 0.92f, 0.04f, 0.05f }, (0.40f * hell + 0.10f * burst) * (1.0f - black));                           // behind his shoulders, for the smoke that climbs there

    // ---- its smoke: the painting's own, winding on both sides of him, the farther of it a little red with the light
    const float reach = 0.35f + 0.35f * sm(0.0f, 0.7f, open) + 0.30f * sm(0.0f, 0.25f, slam), press = 420.0f * close;
    const auto smoke = [&](float size, V2 off, Tint c, float alpha) {
        Shroud(p, pShroudL, { 690, 940 }, 1.0f, t, 3.4f, size, { 130.0f + press + off.x, off.y }, false, c, alpha);
        Shroud(p, pShroudR, { 3180, 900 }, -1.0f, t + 1.1f, 3.7f, size, { -90.0f - press + off.x, off.y }, false, c, alpha);
    };
    smoke(1.30f, { 0, -60 }, { 0.10f, 0.0f, 0.01f }, 0.85f * reach);
    smoke(1.05f, { 0, 0 }, kVoid, 1.0f * reach);
    {                                                                                                                  // and over his shoulders, climbing behind the horns
        const float up = sm(0.0f, 0.85f, open) * (0.62f + 0.38f * sm(0.0f, 0.3f, slam)), y = -600.0f + 260.0f * (1.0f - up) + 24.0f * std::sin(t * 0.9f);
        Shroud(p, pShroudR, { 3180, 900 }, 1.0f, t + 0.4f, 3.1f, 0.98f, { -1960.0f + press * 0.5f, y }, true, kVoid, 0.68f * up);
        Shroud(p, pShroudL, { 690, 940 }, -1.0f, t + 1.7f, 3.3f, 0.92f, { 2090.0f - press * 0.5f, y - 40.0f }, true, kVoid, 0.68f * up);
    }

    // ---- its tendrils: they come out of the dark behind him and writhe out to every side; red runs down them into him
    constexpr int kArms = 26;
    V2 v[kJoints + 1];
    const auto arm = [&](int i, float& width, float& grown) {
        const float k = (i + 0.5f) / kArms, side = i & 1 ? 1.0f : -1.0f, a = deg(-90.0f) + side * deg(mix(16.0f, 116.0f, rnd(31, i))), late = 0.32f * rnd(32, i);
        grown = 0.42f * sm(0.0f, 0.75f, open - late) + 0.58f * sm(0.0f, 0.34f, slam - 0.35f * late);
        width = mix(150.0f, 360.0f, rnd(33, i)) * (0.8f + 0.2f * grown);
        const V2 root{ 1985.0f + side * mix(80.0f, 420.0f, rnd(34, i)), mix(620.0f, 1500.0f, k) };
        const float turn = side * (rnd(35, i) < 0.55f ? 1.0f : -1.0f) * mix(1.2f, 3.6f, rnd(36, i));
        Coil(v, root, a + side * 0.9f * close, mix(1050.0f, 1750.0f, rnd(37, i)) * (1.0f - 0.25f * close), turn + side * 2.2f * close, t * (1.0f + 0.4f * burst), i * 2.39f, grown);
        return pStrand0 + i % 3;
    };
    for (int i = 0; i < kArms; ++i) {
        float w, g;
        const int id = arm(i, w, g);
        Tendril(p, id, v, w * 1.9f, g, kVoid, 0.45f);
        Tendril(p, id, v, w, g, kVoid, 1.0f);
        Tendril(p, pStrand2, v, w * 0.55f, g, { 0.75f, 0.03f, 0.05f }, 0.20f * hell * (0.6f + 0.4f * std::sin(t * 4.0f + i)));
        const float f = t * 0.85f + rnd(38, i), run = 1.0f - (f - std::floor(f)), at = run * kJoints;                 // a drop of light on its way in
        const int j = std::min((int)at, kJoints - 1);
        const V2 o{ mix(v[j].x, v[j + 1].x, at - j), mix(v[j].y, v[j + 1].y, at - j) };
        const float e = g * std::sin(kPi * run) * p.inside(o, true) * (1.0f - close);
        p.sprite(pRound, o, 78, 78, 0, kRed, 0.40f * e);
        p.sprite(pRound, o, 20, 20, 0, kHot, 0.75f * e);
    }
    const float climb = sm(0.0f, 0.9f, t) * (0.25f + 0.75f * hell) * (1.0f - black);
    Haze(p, 11, 8, t, ground - 40, ground - 760, 1100, 470, 3.6f, { 0.30f, 0.01f, 0.03f }, { 0.46f, 0.02f, 0.05f }, 0.55f * climb);

    // ---- he himself: gold under the last light, a black shape after it, then lit red from below and from behind
    const float seen = (0.10f * sm(0.0f, 0.5f, open) + 0.26f * sm(0.25f, 0.8f, open) + 0.62f * sm(-0.02f, 0.13f, slam)) * (1.0f - black);
    const auto shade = [&](V2 at, Tint& c) {
        const float up = sm(1250.0f, 120.0f, at.y), low = sm(900.0f, 2050.0f, at.y), h = holy * (0.06f + 0.66f * up * up);
        const float r = seen * (1.0f - 0.10f * low) + 0.10f * burst, gb = seen * mix(0.90f, 0.62f, low) * mix(0.80f, 1.0f, sm(0.0f, 0.55f, slam));
        const float cloth = 1.0f - 0.62f * sm(1150.0f, 1500.0f, at.y) * sm(380.0f, 720.0f, std::fabs(at.x - 1900.0f));             // the wide cape is nearly black
        c = { cl((h + r) * cloth + 0.02f), cl((h * 0.90f + gb) * cloth * mix(0.80f, 1.0f, cloth) + 0.010f), cl((h * 0.74f + gb * 0.97f) * cloth * mix(0.80f, 1.0f, cloth) + 0.014f) };
    };
    const float him = 1.0f - sm(0.52f, 0.76f, out);
    p.sprite(pRound, { 2000, ground + 40 }, 2900, 520, 0, kVoid, 0.96f * sm(4.0f, 34.0f, lift) * him);                    // black under him, where his foot is lost
    p.part(pLower, 40, 14, kWhite, him, [&](V2& o, float& a, Tint& c) { shade(o, c); a = 1.0f - sm(1960.0f, 2140.0f, o.y) * sm(4.0f, 34.0f, lift); o = Him(o, q); a *= p.inside(o, false); });
    p.part(pUpper, 26, 26, kWhite, him, [&](V2& o, float&, Tint& c) { shade(o, c); o = Him(o, q); });
    p.part(pSword, 8, 22, kWhite, him, [&](V2& o, float&, Tint& c) { shade(o, c); o = Blade(o, q); });
    // the red that climbs the blade as it is lifted, and stays in it
    const float edge = sm(0.30f, 0.80f, open) * 0.45f + 0.55f * sm(-0.03f, 0.06f, slam);
    p.part(pBladeR, 4, 14, kWhite, him * edge * (0.62f + 0.38f * burst), [&](V2& o, float& a, Tint&) { a = 0.80f + 0.20f * std::sin(t * 7.0f - o.y * 0.006f); o = Blade(o, q); });

    // ---- light in him: the visor, stroke by stroke, and the red stones of the armour
    const float wake = sm(0.40f, 0.95f, t), alive = 1.0f - sm(0.86f, 0.97f, out), flick = 0.88f + 0.07f * std::sin(t * 11.0f) + 0.05f * std::sin(t * 27.0f);
    const auto face = [&](float k) {
        const float glare = sm(kSnuff, kSnuff + 0.18f, t) * 0.35f + 0.65f * sm(-0.03f, 0.08f, slam) + 0.7f * burst, g = k * wake * alive * flick;
        p.sprite(pRound, visor, 330 + 170 * glare, 230 + 130 * glare, 0, kRed, (0.12f + 0.24f * glare) * g);
        p.part(pVisor, 4, 4, kWhite, cl(g * (0.62f + 0.45f * glare)), [&](V2& o, float& a, Tint&) { a = sm(0.0f, 0.35f, wake * 1.5f - std::fabs(o.x - kVisor.x) / 80.0f * 0.5f); o = Him(o, q); });
        if (glare > 0.4f) p.part(pVisor, 4, 4, kWhite, cl(g * (glare - 0.4f)), [&](V2& o, float&, Tint&) { o = Him(o, q); });
        p.sprite(pRound, { visor.x, visor.y - 10 }, 900 * burst, 20, 0, kRed, 0.85f * burst * k);
        for (int i = 0; i < 4; ++i) {                                                                                  // the glow trails off his eyes as smoke
            const float side = i & 1 ? 1.0f : -1.0f;
            Coil(v, Him({ kVisor.x + side * mix(38.0f, 60.0f, rnd(51, i)), 312 }, q), deg(-90.0f) + side * mix(0.75f, 1.25f, rnd(52, i)), mix(130.0f, 230.0f, rnd(53, i)), -side * mix(0.4f, 1.5f, rnd(54, i)), t * 1.5f, i * 1.9f, 1.0f);
            Tendril(p, pStrand1, v, 44.0f, 1.0f, kRed, 0.30f * k * wake * (1.0f - sm(0.0f, 0.3f, out)) * sm(0.35f, 1.0f, glare));
        }
    };
    face(1.0f);
    static constexpr struct { float x, y, r; bool sword; } kStones[] = { { 1953, 238, 30, false }, { 2106, 634, 46, false }, { 2060, 664, 38, false }, { 2277, 528, 48, true }, { 2122, 950, 42, true } };
    for (const auto& s : kStones) {
        const V2 o = s.sword ? Blade({ s.x, s.y }, q) : Him({ s.x, s.y }, q);
        const float k = him * (0.18f * wake + 0.82f * sm(0.0f, 0.5f, open)) * (0.7f + 0.3f * std::sin(t * 3.3f + s.x)) * (1.0f - black);
        p.sprite(pRound, o, s.r * 3.4f, s.r * 3.4f, 0, kRed, (0.34f + 0.3f * burst) * k);
        p.sprite(pRound, o, s.r * 0.6f, s.r * 0.6f, 0, kHot, 0.55f * k);
    }

    // ---- the blow: the ground lights up under the blade and the shock of it runs out through the mist
    if (slam > -0.02f) {
        const V2 foot{ 2560, ground + 30 };
        air(foot, 1500 + 900 * (1.0f - burst), 420, kRed, 0.62f * burst);
        p.sprite(pRound, foot, 560, 210, 0, kHot, 0.75f * burst * burst);
        const float k = cl(slam / 0.75f), go = 1.0f - std::pow(1.0f - k, 2.4f);
        for (int i = 0; i < 12; ++i) {
            const float side = i & 1 ? 1.0f : -1.0f, r = rnd(61, i), w = mix(260.0f, 560.0f, r) * (0.6f + 0.9f * go);
            const V2 o{ foot.x - 300.0f * go + side * mix(250.0f, 1900.0f, go) * mix(0.55f, 1.1f, rnd(62, i)), ground - mix(20.0f, 260.0f, rnd(63, i)) * (0.4f + 0.6f * go) };
            p.sprite(pMist0 + i % 3, o, w * 1.5f, w * 0.62f, side * -0.2f, mix(kBlood, kDeep, r), 0.62f * std::sin(kPi * std::pow(k, 0.5f)) * p.inside(o, false));
        }
    }

    // ---- in front of him: sparks and ash, mist, and tendrils that reach in from below
    for (int i = 0; i < 38; ++i) {
        const float life = mix(1.2f, 2.3f, rnd(80, i)), ph = t / life + rnd(81, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ 2000 + (rnd(82, n) * 2 - 1) * 1750 + 80 * std::sin(t * 1.5f + i), mix(ground - 60, 700.0f, rnd(83, n)) - f * mix(300.0f, 820.0f, rnd(84, n)) };
        const float r = mix(5.0f, 11.0f, rnd(85, n)) * (1.0f - 0.4f * f), e = std::sin(kPi * std::pow(f, 0.7f)) * hell * (1.0f - black) * p.inside(o, true);
        if (i % 3 == 2) { p.sprite(pSmoke0 + (n & 1), o, r * 3.0f, r * 1.8f, f * 5.0f + i, { 0.03f, 0.01f, 0.01f }, 0.9f * e); continue; }
        p.sprite(pRound, o, r * 4.0f, r * 4.0f, 0, kRed, 0.40f * e);
        p.sprite(pRound, o, r, r, 0, kHot, 0.85f * e);
    }
    Haze(p, 37, 8, t + 5.0f, ground + 60, ground - 190, 1050, 300, 2.9f, { 0.34f, 0.01f, 0.03f }, { 0.58f, 0.04f, 0.07f }, 0.62f * climb);
    Haze(p, 53, 7, t + 2.0f, ground + 90, ground - 90, 1000, 260, 2.6f, { 0.02f, 0.00f, 0.01f }, { 0.07f, 0.00f, 0.02f }, 0.85f * sm(0.0f, 0.5f, t) * (1.0f - black));
    for (int i = 0; i < 10; ++i) {
        const float side = i & 1 ? 1.0f : -1.0f, k = rnd(91, i), g = 0.55f * sm(0.05f, 0.5f, slam - 0.25f * k) + 0.45f * sm(-0.05f, 0.35f, out - 0.12f * k);
        if (g <= 0.01f) continue;
        const float in = sm(-0.02f, 0.50f, out);
        const V2 root{ 2000.0f + side * mix(mix(780.0f, 1750.0f, k), mix(420.0f, 1300.0f, k), in), ground + 120.0f };
        Coil(v, root, deg(-90.0f) + side * mix(0.10f, -0.42f, in), mix(900.0f, 1500.0f, rnd(92, i)) * (1.0f + 0.75f * in), -side * mix(1.0f, 2.9f, rnd(93, i)), t * 1.1f, 7.0f + i * 1.7f, g);
        const float w = mix(150.0f, 300.0f, rnd(94, i)) * (1.0f + 0.6f * in);
        Tendril(p, pStrand0 + i % 3, v, w * 1.7f, g, kVoid, 0.50f);
        Tendril(p, pStrand0 + i % 3, v, w, g, kVoid, 1.0f);
        Tendril(p, pStrand2, v, w * 0.6f, g, { 0.70f, 0.02f, 0.04f }, 0.13f * (1.0f - black));
    }

    // ---- the smoke closes over him; when all is black, his eyes are still there, and then they are not
    if (out > 0.0f) {
        Shroud(p, pShroudL, { 690, 940 }, 1.0f, t * 1.3f, 2.4f, 1.25f, { 1180.0f * close, 40.0f }, false, kVoid, close);
        Shroud(p, pShroudR, { 3180, 900 }, -1.0f, t * 1.3f + 0.7f, 2.5f, 1.25f, { -1120.0f * close, 40.0f }, false, kVoid, close);
        p.dark(pRound, kVoid, black * vis);
        if (black > 0.0f) face(black);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::belial
