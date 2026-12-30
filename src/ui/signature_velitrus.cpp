// ui/signature_velitrus.cpp: Azhimaou - Archdaemon Velitrus. The figure of his art, cut out and in pieces:
// he comes out of the dark with empty hands, opens his claws and a spark of fire lights over each of two;
// then he throws all four arms out and the sparks become spheres of fire, whose draught winds a vortex
// of flame about him and takes hold of his cloth and his wings.
#include "signature_velitrus.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::velitrus {
namespace {
#include "velitrus_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kClaws = 0.98f;                        // his claws open, and the sparks light
constexpr float kDraw = 1.42f, kApex = 1.76f;          // he draws himself in, and throws his arms out
constexpr float kFling = 0.26f;                        // how long that takes
constexpr float kLeave = 2.48f;                        // he goes
constexpr float kMiddle = 985.0f;                      // of him, wings and fires and all: it stands on the middle of the mat

struct V2 { float x, y; };
struct Tint { float r, g, b; };
constexpr Tint kWhite{ 1, 1, 1 };

float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }
float mix(float a, float b, float k) { return a + (b - a) * k; }
V2 mix(V2 a, V2 b, float k) { return { mix(a.x, b.x, k), mix(a.y, b.y, k) }; }
// The same "random" 0..1 for the same two numbers.
float rnd(int a, int b) {
    uint32_t h = (uint32_t)a * 374761393u + (uint32_t)b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFF) / 16777215.0f;
}
// Smooth noise, about -1..1, one cell to a unit.
float noise(float x, float y, int seed) {
    const int i = (int)std::floor(x), j = (int)std::floor(y);
    float u = x - i, v = y - j;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    auto at = [&](int a, int b) { return rnd(i + a + seed * 57, (j + b) * 131 + seed * 7) * 2.0f - 1.0f; };
    return (at(0, 0) * (1 - u) + at(1, 0) * u) * (1 - v) + (at(0, 1) * (1 - u) + at(1, 1) * u) * v;
}
V2 Turn(V2 p, V2 o, float a) {
    const float c = std::cos(a), s = std::sin(a), x = p.x - o.x, y = p.y - o.y;
    return { o.x + x * c - y * s, o.y + x * s + y * c };
}
constexpr float deg(float d) { return d * kPi / 180.0f; }

// How he stands at one moment.
struct Pose {
    float t = 0;
    float claws = 0;                                   // 0 half shut, 1 a little open, 2 as wide as they go
    float reach = 0;                                   // his arms: -1 drawn in, 0 as painted, 1 thrown out
    float power = 0;                                   // how strongly the vortex blows
    float flow = 0;                                    // how far his cloth has waved: it goes faster in the wind
    float lean = 0;                                    // of his body, back
    float swell = 0;                                   // of his chest
    float head = 0;                                    // up from as painted
    float rise = 0;                                    // off the ground
    float wing = 0;                                    // -1 folded down, 1 spread
};

// ---- his body, from the waist up: it leans back from the hips, and his chest fills.
constexpr V2 kWaist{ 745, 745 };
V2 Body(V2 p, const Pose& q) {
    const float w = sm(860.0f, 470.0f, p.y), chest = std::exp(-((p.x - 740) * (p.x - 740) / 26000.0f + (p.y - 510) * (p.y - 510) / 16000.0f));
    p.x += (p.x - 740.0f) * 0.050f * q.swell * chest; p.y -= 9.0f * q.swell * chest;
    p = Turn(p, kWaist, q.lean * w);
    p.y -= 3.0f * std::sin(q.t * 2.3f) * w;
    return p;
}
// What hangs from a point of his body goes with it whole.
V2 With(V2 p, V2 joint, const Pose& q) {
    const V2 to = Body(joint, q), o = Turn(p, joint, q.lean * sm(860.0f, 470.0f, joint.y));
    return { o.x + to.x - joint.x, o.y + to.y - joint.y };
}

// ---- an arm: one piece, bent at the elbow and the wrist, its claws spreading from the palm.
struct Arm {
    int part;
    V2 shoulder, elbow, wrist, palm;
    float way;                                         // which way his fingers point, as painted
    float in[3], out[3];                               // turns of the upper arm, the forearm and the hand: drawn in, thrown out
    float open;                                        // how much his claws spread for one step
    float bend;                                        // how much of the arm the elbow's bend takes
};
constexpr Arm kArmA{ pArmA, { 960, 508 }, { 1160, 488 }, { 1330, 318 }, { 1372, 262 }, deg(-52), { deg(7), deg(-10), deg(-9) }, { deg(-15), deg(27), deg(4) }, 0.20f, 62 };
constexpr Arm kArmB{ pArmB, { 668, 648 }, { 535, 728 }, { 388, 664 }, { 346, 632 }, deg(-118), { deg(-9), deg(9), deg(6) }, { deg(29), deg(-36), deg(2) }, 0.20f, 50 };
constexpr Arm kArmC{ pArmC, { 930, 520 }, { 1006, 668 }, { 1212, 742 }, { 1300, 730 }, deg(-40), { deg(9), deg(-6), deg(-5) }, { deg(-21), deg(13), deg(-3) }, 0.17f, 66 };
constexpr Arm kArmD{ pArmD, { 668, 742 }, { 655, 775 }, { 512, 895 }, { 440, 895 }, deg(-160), { deg(-5), deg(-4), deg(-6) }, { deg(12), deg(16), deg(12) }, 0.17f, 40 };
V2 Limb(V2 p, const Arm& a, const Pose& q) {
    const float k = q.reach;
    auto turn = [&](int i) { return k < 0.0f ? a.in[i] * -k : a.out[i] * k; };
    const float up = turn(0), fore = up + turn(1), hand = fore + turn(2);
    // his claws, about the palm
    const float ox = p.x - a.palm.x, oy = p.y - a.palm.y, r = std::hypot(ox, oy);
    const float dx = p.x - a.wrist.x, dy = p.y - a.wrist.y, fx = a.wrist.x - a.elbow.x, fy = a.wrist.y - a.elbow.y, fl = std::hypot(fx, fy);
    const float past = (dx * fx + dy * fy) / fl;       // how far beyond the wrist
    const float beyond = sm(-26.0f, 34.0f, past);
    if (beyond > 0.0f && r > 1.0f) {
        float th = std::atan2(oy, ox) - a.way;
        while (th > kPi) th -= 2 * kPi;
        while (th < -kPi) th += 2 * kPi;
        const float s = (q.claws - 0.55f) * a.open * beyond * sm(24.0f, 105.0f, r) * sm(kPi, 1.9f, std::fabs(th));
        const float tremble = 0.012f * q.power * noise(q.t * 24.0f, th * 2.0f, 41) * sm(30.0f, 120.0f, r);
        const float n = a.way + th * (1.0f + s) + tremble, g = r * (1.0f + 0.14f * s);
        p = { a.palm.x + g * std::cos(n), a.palm.y + g * std::sin(n) };
    }
    // each joint carries what is beyond it
    const V2 e = Turn(a.elbow, a.shoulder, up), w0 = Turn(a.wrist, a.elbow, fore), w{ w0.x + e.x - a.elbow.x, w0.y + e.y - a.elbow.y };
    const V2 p1 = Turn(p, a.shoulder, up), f = Turn(p, a.elbow, fore), p2{ f.x + e.x - a.elbow.x, f.y + e.y - a.elbow.y }, h = Turn(p, a.wrist, hand), p3{ h.x + w.x - a.wrist.x, h.y + w.y - a.wrist.y };
    const float ux = a.elbow.x - a.shoulder.x, uy = a.elbow.y - a.shoulder.y, ul = std::hypot(ux, uy);
    const float bx = ux / ul + fx / fl, by = uy / ul + fy / fl, bl = std::hypot(bx, by);
    const float at = ((p.x - a.elbow.x) * bx + (p.y - a.elbow.y) * by) / bl;
    V2 o = mix(p1, p2, sm(-a.bend, a.bend, at));
    o = mix(o, p3, sm(-30.0f, 30.0f, past));
    return With(o, a.shoulder, q);
}

// ---- his head: his neck bends from the collar up, his mane blows.
constexpr V2 kNeck{ 742, 402 };
V2 Head(V2 p, const Pose& q) {
    const float mane = sm(775.0f, 860.0f, p.x) * sm(300.0f, 335.0f, p.y);
    const float w = sm(398.0f, 285.0f, p.y) * (1.0f - 0.85f * mane);
    p.x += mane * (5.0f + 9.0f * q.power) * std::sin(q.flow * 1.5f - p.x * 0.03f); p.y += mane * (4.0f + 8.0f * q.power) * std::sin(q.flow * 1.8f - p.x * 0.035f);
    p.y -= 10.0f * std::max(q.head, 0.0f) * w;
    p = Turn(p, kNeck, (0.20f * q.head + 0.012f * std::sin(q.t * 1.7f)) * w);
    return With(p, kNeck, q);
}

// ---- his wings. Both are the right one's pieces; the left is that one turned over and a little smaller.
constexpr V2 kRoot{ 1390, 930 }, kJoint{ 1705, 1095 };
struct Wing {
    bool left; const Pose& q;
    float arm() const { return -0.105f * q.wing - 0.030f * (0.4f + q.power) * std::sin(q.flow * 1.05f + (left ? 0.7f : 0.0f)); }
    V2 held(V2 p) const { return Turn(p, kRoot, arm()); }                                  // whatever is fixed to the wing's arm
    V2 fan(V2 p) const {                                                                  // its long feathers open like a hand, and ripple
        const float x = p.x - kJoint.x, y = p.y - kJoint.y, r = std::hypot(x, y), far_k = sm(50.0f, 330.0f, r);
        float th = std::atan2(y, x) - deg(100.0f);
        const float beat = (0.35f + q.power) * std::sin(q.flow * 1.05f - 0.55f - r * 0.0030f + (left ? 0.7f : 0.0f));
        const float ripple = (0.010f + 0.028f * q.power) * std::sin(q.flow * 2.3f + th * 7.0f - r * 0.011f);
        th = th * (1.0f + (0.13f * q.wing - 0.05f) * far_k) - 0.075f * beat * far_k + ripple * far_k - 0.10f * q.wing * far_k + deg(100.0f);
        const float g = r * (1.0f + 0.030f * beat * far_k);
        return held({ kJoint.x + g * std::cos(th), kJoint.y + g * std::sin(th) });
    }
    V2 rows(V2 p) const {
        const float w = sm(1560.0f, 1310.0f, p.x);
        p.y += w * (4.0f + 15.0f * q.power) * std::sin(q.flow * 1.7f + p.y * 0.017f); p.x += w * (2.0f + 7.0f * q.power) * std::sin(q.flow * 2.1f + p.y * 0.022f);
        return held(p);
    }
    static V2 over(V2 p) { return { -0.82966f * p.x + 0.13140f * p.y + 1520.68f, 0.13140f * p.x + 0.82966f * p.y + 49.98f }; }
    static V2 back(V2 p) {                                                                // and from his left back to the right
        const float x = p.x - 1520.68f, y = p.y - 49.98f, d = 0.82966f * 0.82966f + 0.13140f * 0.13140f;
        return { (-0.82966f * x + 0.13140f * y) / d, (0.13140f * x + 0.82966f * y) / d };
    }
    V2 to(V2 p) const { return left ? over(p) : p; }
};

// ---- his cloth: held at his hips, and the further from there the more the wind has it.
V2 Cloth(V2 p, const Pose& q, float w, float side, float slow) {
    const float f = q.flow, big = 0.30f + 1.0f * q.power;
    p.y += w * big * (17.0f * std::sin(f * 1.25f - w * 4.2f + slow) + 7.0f * std::sin(f * 2.3f - w * 7.5f + slow * 2.0f)) - w * w * 40.0f * q.power;
    p.x += w * big * 13.0f * std::sin(f * 1.05f - w * 3.4f + slow + 1.0f) + side * w * w * 30.0f * q.power;
    return p;
}

struct Pen {
    ImDrawList* dl;
    float ox, oy, u, size, cr, sr, show, bottom;
    float midx, midy;
    ImVec2 at(V2 p) const {
        const float x = (p.x - midx) * size, y = (p.y - midy) * size;
        return { ox + (x * cr - y * sr) * u, oy + (x * sr + y * cr) * u };
    }
    static int byte(float x) { return (int)(cl(x) * 255.0f + 0.5f); }
    // One piece as nx by ny cells. move(p, a, shade) puts each corner where it belongs.
    template <class F>
    void part(int id, int nx, int ny, Tint c, float alpha, F&& move, bool sinks = true) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        const float* p = kPart[id];
        dl->PrimReserve(nx * ny * 6, (nx + 1) * (ny + 1));
        const unsigned base = dl->_VtxCurrentIdx;
        for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
            const unsigned q = base + j * (nx + 1) + i, d = q + nx + 1;
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(d + 1));
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
        for (int j = 0; j <= ny; ++j) for (int i = 0; i <= nx; ++i) {
            const float fx = p[2] * i / nx, fy = p[3] * j / ny;
            V2 v{ p[4] + fx * p[6], p[5] + fy * p[6] };
            float a = 1.0f, s = 1.0f;
            move(v, a, s);
            const ImVec2 o = at(v);
            if (sinks) a *= sm(0.0f, 34.0f * u, bottom - o.y);                   // no hard cut at the foot of the screen: he goes into the mist
            dl->PrimWriteVtx(o, { (p[0] + fx) / kAtlasW, (p[1] + fy) / kAtlasH }, IM_COL32(byte(c.r * s), byte(c.g * s), byte(c.b * s), byte(a * alpha)));
        }
    }
    // A puff of smoke or a soft light round a point of his.
    void sprite(int id, V2 o, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = kPart[id];
        const float ca = std::cos(turn), sa = std::sin(turn);
        part(id, 1, 1, c, alpha, [&](V2& v, float&, float&) {
            const float a = ((v.x - p[4]) / p[2] * 2 - 1) * rx, b = ((v.y - p[5]) / p[3] * 2 - 1) * ry;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
        }, false);
    }
    // A tongue of fire from its foot, `way` the way it points; it licks to one side as it goes.
    void flame(int id, V2 foot, float way, float len, float wide, float lick, Tint c, float alpha) const {
        const float* p = kPart[id];
        const float dx = std::cos(way), dy = std::sin(way);
        part(id, 1, 5, c, alpha, [&](V2& v, float&, float&) {
            const float a = ((v.x - p[4]) / p[2] * 2 - 1) * wide * 0.5f, b = 1.0f - (v.y - p[5]) / p[3], off = a + lick * b * b;
            v = { foot.x + dx * len * b - dy * off, foot.y + dy * len * b + dx * off };
        }, false);
    }
    // A stream of fire along a line: line(k) its middle for k 0..1, wide(k) and seen(k) how broad and how bright; `count` lengths
    // of the picture go into it. `run`: how far it has flowed.
    template <class L, class W, class A>
    void stream(int id, int n, float run, float count, Tint c, float alpha, L&& line, W&& wide, A&& seen) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        constexpr float kOnce = 256.0f, kSpare = 40.0f;                          // the picture is one length, and a little more at both ends
        const float* p = kPart[id];
        ImVec2 a0{}, b0{}; float s0 = 0.0f;
        for (int i = 0; i <= n; ++i) {
            const float k = (float)i / n, s1 = seen(k);
            const V2 m = line(k), a = line(std::max(k - 0.01f, 0.0f)), b = line(std::min(k + 0.01f, 1.0f));
            const float dx = b.x - a.x, dy = b.y - a.y, l = std::max(std::hypot(dx, dy), 0.01f), w = wide(k) * 0.5f;
            const ImVec2 a1 = at({ m.x + dy / l * w, m.y - dx / l * w }), b1 = at({ m.x - dy / l * w, m.y + dx / l * w });
            if (i && (s0 > 0.004f || s1 > 0.004f)) {
                const float from = count * (float)(i - 1) / n - run, f = from - std::floor(from), over = f + count / n;
                // the join of two lengths falls inside this cell or not: the spare ends cover it
                const float shift = over > 1.0f + kSpare / kOnce ? -1.0f : 0.0f, u0 = (p[0] + kSpare + std::max(f + shift, -kSpare / kOnce) * kOnce) / kAtlasW, u1 = (p[0] + kSpare + (over + shift) * kOnce) / kAtlasW;
                const float v0 = (p[1] + 1.0f) / kAtlasH, v1 = (p[1] + p[3] - 1.0f) / kAtlasH;
                const ImU32 c0 = IM_COL32(byte(c.r), byte(c.g), byte(c.b), byte(alpha * s0)), c1 = IM_COL32(byte(c.r), byte(c.g), byte(c.b), byte(alpha * s1));
                dl->PrimReserve(6, 4);
                const unsigned q = dl->_VtxCurrentIdx;
                for (unsigned v : { 0u, 1u, 3u, 0u, 3u, 2u }) dl->PrimWriteIdx((ImDrawIdx)(q + v));
                dl->PrimWriteVtx(a0, { u0, v0 }, c0); dl->PrimWriteVtx(b0, { u0, v1 }, c0);
                dl->PrimWriteVtx(a1, { u1, v0 }, c1); dl->PrimWriteVtx(b1, { u1, v1 }, c1);
            }
            a0 = a1; b0 = b1; s0 = s1;
        }
    }
};
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.24f, t) * (1.0f - sm(0.20f, 1.0f, out));
    const float since = t - kApex, burst = since > 0.0f ? std::exp(-since / 0.32f) : 0.0f;
    const float power = sm(kApex - 0.02f, kApex + 0.22f, t) * (1.0f - 0.55f * sm(0.0f, 0.9f, out));

    Pose q;
    q.t = t;
    {
        const float open = sm(kClaws - 0.05f, kClaws + 0.24f, t), pull = sm(kDraw, kApex - 0.03f, t) * (1.0f - sm(kApex - 0.03f, kApex + 0.08f, t));
        const float g = cl((t - (kApex - 0.03f)) / kFling), go = 1.0f - std::pow(1.0f - g, 3.2f);
        const float over = since > 0.10f ? std::exp(-(since - 0.10f) * 5.0f) * std::sin((since - 0.10f) * 15.0f) : 0.0f;      // they swing a little too far, and settle
        q.claws = 0.95f * open - 0.45f * pull + 1.35f * go + 0.25f * over;
        q.reach = mix(-0.78f + 0.14f * open - 0.36f * pull, 1.0f, go) + 0.10f * over + 0.05f * power * std::sin(t * 3.4f);
        q.power = power;
        q.flow = t * 2.6f + 6.6f * std::max(since, 0.0f) * sm(0.0f, 0.35f, since);
        q.lean = deg(3.2f) * go - deg(2.4f) * (pull + 0.45f * (1.0f - go)) + deg(0.7f) * over;
        q.swell = go * (1.0f + 0.35f * std::sin(t * 4.4f)) - 0.5f * pull + 0.6f * burst;
        q.head = mix(-0.55f - 0.55f * pull + 0.20f * open, 1.0f, 1.0f - std::pow(1.0f - cl((t - kApex + 0.02f) / 0.34f), 3.0f)) + 0.16f * over;
        q.rise = 30.0f * sm(kApex - 0.05f, kApex + 0.45f, t) - 9.0f * pull + 5.0f * power * std::sin(t * 2.6f);
        q.wing = mix(-1.0f + 0.12f * open - 0.25f * pull, 1.0f, 1.0f - std::pow(1.0f - cl((t - kApex + 0.03f) / 0.36f), 3.0f)) + 0.22f * over;
    }

    // He stands far back in the dark, and comes nearer as his power comes loose. All of him is on the mat, head to foot.
    Pen p{};
    const float near_k = 1.0f - cl((t - kApex + 0.04f) / 0.42f), come_on = 1.0f - near_k * near_k * near_k, seen = mix(0.30f * sm(kClaws, kClaws + 0.35f, t), 1.0f, sm(kApex - 0.04f, kApex + 0.14f, t));
    p.dl = dl; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.420f + 0.022f * t, 0.552f, come_on) + 0.004f * std::max(since, 0.0f) - 0.012f * sm(kDraw, kApex - 0.04f, t) * near_k;
    p.midx = kMiddle; p.midy = mix(900.0f, 842.0f, come_on);
    const float quake = burst + 0.16f * power, roll = 0.004f * std::sin(t * 1.4f);
    p.cr = std::cos(roll); p.sr = std::sin(roll);
    p.ox = bx + p.u * 8.0f * quake * noise(t * 32.0f, 0, 5);
    p.oy = ds.y * 0.512f + p.u * (8.0f * quake * noise(t * 31.0f, 9, 6) + 26.0f * (1.0f - sm(0.0f, 0.6f, t)));
    p.show = 1.0f;
    dl->PushTexture(pic);

    const float dim = 0.82f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(9, 3, 8, (int)(dim * 255.0f)));
    }
    p.show = vis;
    constexpr Tint kCrimson{ 0.62f, 0.05f, 0.12f }, kRose{ 1.0f, 0.24f, 0.42f }, kDeep{ 0.26f, 0.03f, 0.10f }, kBlue{ 0.16f, 0.34f, 1.0f }, kIce{ 0.60f, 0.86f, 1.0f }, kPink{ 1.0f, 0.62f, 0.80f };
    const float come = sm(0.0f, 0.55f, t), glow = come * (0.30f + 0.52f * come_on + 0.40f * burst);
    const float ground = p.midy + (p.bottom - p.oy) / (p.u * p.size), wide = 0.552f / p.size;            // the foot of the screen, in the painting

    // ---- the two fires. Each lights at an eighth of its size in the hollow of his claws, and stands over the hand at its full size.
    struct Orb { int part, flame0, flame1, stream; const Arm* arm; V2 spark, full; float body, whole, spin; Tint deep, pale; int seed; };
    static constexpr Orb kOrbs[2] = {
        { pOrbBlue, pFlameB0, pFlameB1, pStreamB, &kArmA, { 1318, 214 }, { 1172, 232 }, 154.0f, 275.0f,  1.0f, { 0.16f, 0.34f, 1.0f }, { 0.60f, 0.86f, 1.0f }, 700 },
        { pOrbRed,  pFlameR0, pFlameR1, pStreamR, &kArmB, { 372, 566 },  { 420, 486 },  112.0f, 215.0f, -1.0f, { 0.95f, 0.08f, 0.20f }, { 1.0f, 0.62f, 0.76f }, 740 },
    };
    float grown[2], lit_k[2]; V2 mid_of[2];
    for (int i = 0; i < 2; ++i) {
        const Orb& o = kOrbs[i];
        const float s = t - kClaws - 0.06f - 0.07f * i, light = cl(s / 0.24f), pop = light <= 0.0f ? 0.0f : 1.0f + 0.55f * std::sin(kPi * light) - std::pow(1.0f - light, 3.0f);
        const float g = cl((since - 0.02f) / 0.30f), e = g <= 0.0f ? 0.0f : 1.0f + 2.3f * std::pow(g - 1.0f, 3.0f) + 1.3f * (g - 1.0f) * (g - 1.0f);      // too far, and back
        const float charge = sm(kDraw, kApex, t) * (1.0f - g);
        grown[i] = mix(0.125f * pop * (1.0f + 0.10f * std::sin(t * 23.0f + i) - 0.22f * charge), 1.0f + 0.035f * std::sin(t * 9.0f + i * 2.0f) + 0.10f * std::sin(kPi * cl((since - 0.70f) / 0.35f)), e);
        lit_k[i] = light;
        const V2 a = Limb(o.spark, *o.arm, q), hand = Limb(o.arm->palm, *o.arm, q);
        const V2 b{ o.full.x + 0.55f * (hand.x - o.arm->palm.x), o.full.y + 0.55f * (hand.y - o.arm->palm.y) - 6.0f };
        mid_of[i] = mix(a, b, sm(0.0f, 1.0f, g));
        mid_of[i].x += (4.0f + 5.0f * power) * std::sin(t * 4.1f + i * 2.0f) * grown[i]; mid_of[i].y += (3.0f + 8.0f * power) * std::sin(t * 3.3f + i) * grown[i] + 2.0f * std::sin(t * 6.0f + i);
    }

    // The light behind him: the dark red of the place, and each fire's own.
    p.sprite(pRound, { kMiddle, 950 }, 1900, 1300, 0, { 0.46f, 0.05f, 0.14f }, 0.44f * glow);
    p.sprite(pRound, { kMiddle - 120, 760 }, 900, 1050, 0, { 0.70f, 0.09f, 0.24f }, 0.40f * glow);
    for (int i = 0; i < 2; ++i) p.sprite(pRound, mid_of[i], 160 + 720 * grown[i], 150 + 640 * grown[i], 0, kOrbs[i].deep, (0.30f + 0.18f * grown[i] + 0.25f * burst) * lit_k[i]);

    // Mist. Every puff rises, turns, swells and thins, then starts again somewhere else.
    auto mist = [&](int id, int seed, int count, float x0, float x1, float y0, float y1, float rise, float drift, float r0, float r1, float life, Tint a, Tint b, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + rnd(seed, i * 7), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i * 7;
            const float x = mix(x0, x1, (i + rnd(seed + 1, n)) / count), y = mix(y0, y1, rnd(seed + 2, n));
            const float sway = noise(t * 0.7f + i, (float)i, seed) * 34.0f, k = rnd(seed + 3, n);
            const float r = mix(r0, r1, std::sqrt(f)) * (0.8f + 0.4f * k), e = std::sin(kPi * std::pow(f, 0.7f));
            p.sprite(id + (n & 1), { x + sway + drift * (k - 0.35f) * f, y - rise * f * (0.7f + 0.6f * k) }, r * 1.1f, r, k * 6.3f + (k - 0.5f) * 1.4f * f,
                     { mix(a.r, b.r, k), mix(a.g, b.g, k), mix(a.b, b.b, k) }, alpha * e);
        }
    };
    mist(pSmoke0, 11, 10, -400, 2400, 500, 1600, 170, 220, 380, 680, 2.6f, kDeep, kCrimson, 0.46f * come);
    if (power > 0.0f) mist(pSmoke0, 211, 8, 0, 2000, 300, 1500, 280, 340, 280, 540, 1.8f, kCrimson, { 0.20f, 0.16f, 0.62f }, 0.50f * power);

    // ---- the vortex: ribbons of fire wind up round him, wide at his feet and wider over his head, half of each
    // behind him and half before. Those before him stay low and thin, so he is never hidden.
    const float wind = std::max(since, 0.0f), spun = 0.9f * t + 5.2f * wind;
    auto vortex = [&](bool front) {
        if (power <= 0.0f) return;
        const float up = sm(0.0f, 0.62f, since);
        constexpr int kTurns = 6;
        for (int i = 0; i < kTurns; ++i) {
            const bool blue = i % 3 == 1;
            const float a0 = i * 2.0f * kPi / kTurns + 0.5f * rnd(300, i), tall = mix(1050.0f, 1500.0f, rnd(301, i)), turns = mix(1.15f, 1.55f, rnd(302, i));
            auto ang = [&](float k) { return a0 + turns * 2.0f * kPi * k - spun * (1.0f + 0.12f * rnd(303, i)); };
            auto line = [&](float k) {
                const float a = ang(k), r = mix(560.0f, 900.0f, k) * (0.55f + 0.45f * up) + 26.0f * std::sin(k * 9.0f - t * 11.0f + i);
                return V2{ kMiddle - 40.0f + r * std::cos(a), 1585.0f - tall * k * up + 0.24f * r * std::sin(a) + 16.0f * std::sin(k * 13.0f - t * 13.0f + i * 2) };
            };
            auto seen_k = [&](float k) {
                const float z = std::sin(ang(k)), side = front ? sm(0.02f, 0.45f, z) * mix(0.95f, 0.10f, sm(0.10f, 0.50f, k)) : sm(-0.02f, -0.45f, z);
                return side * sm(0.0f, 0.10f, k) * sm(1.0f, 0.62f, k);
            };
            const float w = mix(150.0f, 235.0f, rnd(304, i));
            auto wide_k = [&](float k) { return w * (0.7f + 0.8f * k) * (0.8f + 0.35f * std::sin(k * 11.0f - t * 9.0f + i)) * (front ? 0.85f : 1.0f); };
            p.stream(blue ? pStreamB : pStreamR, 96, -t * (2.6f + 0.6f * rnd(305, i)), 13.0f, kWhite, (front ? 0.72f : 0.95f) * power, line, wide_k, seen_k);
        }
        // sparks caught in it
        for (int i = 0; i < (front ? 12 : 26); ++i) {
            const int s = i + (front ? 60 : 0);
            const float life = 0.9f + 0.7f * rnd(320, s), ph = t / life + rnd(321, s), f = ph - std::floor(ph), a = rnd(322, s) * 6.3f - spun * 1.25f, z = std::sin(a);
            if (front != (z > 0.0f)) continue;
            const float r = mix(420.0f, 980.0f, rnd(323, s)), size = 5.0f + 9.0f * rnd(324, s);
            const V2 at{ kMiddle - 40.0f + r * std::cos(a), 1600.0f - 1450.0f * f + 0.24f * r * z };
            const bool blue = s % 3 == 0;
            p.sprite(pRound, at, size * 3.0f, size * 3.0f, 0, blue ? kBlue : kRose, 0.45f * power * std::sin(kPi * f));
            p.sprite(pRound, at, size, size, 0, blue ? kIce : kPink, 0.95f * power * std::sin(kPi * f));
        }
    };
    vortex(false);

    // A fire: a halo, tongues of flame thrown off it all round, its own spiral arms, and the sphere, turning.
    auto fire = [&](int i) {
        const Orb& o = kOrbs[i];
        const float g = grown[i], k = lit_k[i] * (1.0f - out);
        if (g <= 0.0f || k <= 0.0f) return;
        const V2 c = mid_of[i];
        const float big = sm(0.2f, 0.9f, g), R = o.body * g, turn = o.spin * (t * 2.6f + 7.5f * wind);
        p.sprite(pRound, c, R * 2.7f + 26.0f, R * 2.7f + 26.0f, 0, o.deep, 0.62f * k);
        if (big > 0.0f) for (int j = 0; j < 4; ++j) {                                // its draught: arms of fire wound round it, drawn in
            const float a0 = j * kPi * 0.5f + turn * 0.62f;
            auto line = [&](float s) {
                const float a = a0 + o.spin * s * 2.7f, r = R * (2.35f - 1.55f * s) * (1.0f + 0.05f * std::sin(s * 9.0f - t * 12.0f + j));
                return V2{ c.x + r * std::cos(a), c.y + r * 0.92f * std::sin(a) };
            };
            p.stream(o.stream, 30, t * 4.0f + j * 0.3f, 3.4f, kWhite, 0.90f * big * k, line, [&](float s) { return R * (0.55f + 0.50f * s); }, [&](float s) { return sm(0.0f, 0.35f, s) * sm(1.0f, 0.80f, s); });
        }
        const int tongues = big > 0.0f ? 18 : 7;
        auto tongue = [&](int j, float from, float size) {
            const float life = mix(0.26f, 0.50f, rnd(o.seed, j)), ph = t / life + rnd(o.seed + 1, j), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 13 + j;
            const float a = (j + rnd(o.seed + 2, n)) / tongues * 2.0f * kPi + turn * 0.35f, hot = std::sin(kPi * std::pow(f, 0.6f));
            const float len = R * mix(0.85f, 1.65f, rnd(o.seed + 3, n)) * (0.45f + 0.75f * f) * (1.0f + 0.5f * burst) * size + 7.0f, way = a + o.spin * (0.55f + 0.5f * f);
            const V2 foot{ c.x + R * from * std::cos(a), c.y + R * from * std::sin(a) };
            p.flame(n & 1 ? o.flame0 : o.flame1, foot, mix(way, -kPi * 0.5f, 0.18f * (std::sin(a) < 0.0f)), len, R * 0.62f + 5.0f, o.spin * len * 0.30f * std::sin(t * 9.0f + j), kWhite, 0.90f * hot * k);
        };
        for (int j = 0; j < tongues; ++j) tongue(j, 0.66f, 1.45f);
        // the sphere itself: two turns of it, one against the other, neither ever quite round
        const float* b = kPart[o.part];
        auto ball = [&](float at, float scale, float alpha, float shake) {
            const float ca = std::cos(at), sa = std::sin(at), half = o.whole * g * scale;
            p.part(o.part, 12, 12, { 1, 1, 1 }, alpha * k, [&](V2& v, float&, float&) {
                float x = (v.x - b[4]) / (b[2] * b[6]) * 2 - 1, y = (v.y - b[5]) / (b[3] * b[6]) * 2 - 1;
                const float r = std::hypot(x, y), an = std::atan2(y, x), wave = 1.0f + shake * sm(0.15f, 0.8f, r) * (std::sin(an * 3.0f + t * 13.0f) * 0.6f + std::sin(an * 5.0f - t * 17.0f) * 0.4f);
                const float tw = o.spin * 0.45f * big * (1.0f - r);                   // its middle runs ahead of its rim
                const float X = (x * std::cos(tw) - y * std::sin(tw)) * wave, Y = (x * std::sin(tw) + y * std::cos(tw)) * wave;
                v = { c.x + half * (X * ca - Y * sa), c.y + half * (X * sa + Y * ca) };
            }, false);
        };
        p.sprite(pRound, c, R * 1.25f, R * 1.25f, 0, { o.deep.r * 0.35f, o.deep.g * 0.35f, o.deep.b * 0.45f }, 0.85f * k);
        ball(turn, 1.0f, 1.0f, 0.10f);
        ball(-turn * 0.7f + 1.0f, 0.86f, 0.60f, 0.13f);
        if (big > 0.0f) for (int j = 40; j < 54; ++j) tongue(j, 0.92f, 0.95f * big);     // and some before it: it burns all over
        const float beat = 1.0f + 0.14f * std::sin(t * 19.0f + i * 2.0f);
        p.sprite(pRound, c, R * 0.95f * beat + 9.0f, R * 0.95f * beat + 9.0f, 0, o.pale, 0.55f * k);
        p.sprite(pRound, c, R * 0.42f * beat + 5.0f, R * 0.42f * beat + 5.0f, 0, kWhite, 0.90f * k);
    };

    // The burst: fire thrown out of each as it opens.
    if (since > 0.0f && since < 0.75f) for (int i = 0; i < 2; ++i) for (int j = 0; j < 14; ++j) {
        const Orb& o = kOrbs[i];
        const float f = since / (0.38f + 0.34f * rnd(o.seed + 20, j));
        if (f >= 1.0f) continue;
        const float a = (j + rnd(o.seed + 21, j)) / 14.0f * 2.0f * kPi + o.spin * f * 1.1f, d = o.body * (0.7f + (1.6f + 1.8f * rnd(o.seed + 22, j)) * (1.0f - (1.0f - f) * (1.0f - f)));
        p.flame(j & 1 ? o.flame0 : o.flame1, { mid_of[i].x + d * std::cos(a), mid_of[i].y + d * std::sin(a) }, a + o.spin * 0.7f, o.body * (1.4f - 0.5f * f), o.body * 0.62f, 0, kWhite, 0.95f * (1.0f - f) * (1.0f - f));
    }

    // ---- him. A dark shape until his hands burn, and then their light is on him.
    const float him = sm(0.04f, 0.40f, t) * (1.0f - sm(0.10f, 0.85f, out));
    p.show = him;
    const float base = 0.19f + 0.08f * sm(0.3f, 0.9f, t) + 0.70f * seen + 0.12f * burst;
    const Tint lit{ base * mix(0.95f, 1.0f, seen), base * mix(0.72f, 0.98f, seen), base * mix(0.88f, 1.0f, seen) };
    const Tint dark{ lit.r * 0.90f, lit.g * 0.88f, lit.b * 0.90f };
    const float lift = q.rise;
    auto stand = [&](V2& v) { v.y -= lift; };
    const Wing right{ false, q }, left{ true, q };

    p.part(pWingBack, 4, 6, dark, 1.0f, [&](V2& v, float&, float&) { v = right.held(v); stand(v); });
    p.part(pRowsL, 8, 8, dark, 1.0f, [&](V2& v, float&, float&) { v = Wing::over(left.rows(v)); stand(v); });
    p.part(pLow, 28, 22, dark, 1.0f, [&](V2& v, float&, float&) {                       // the wings' lower halves, and the cloth between them
        const float r = sm(1290.0f, 1540.0f, v.x), l = sm(500.0f, 330.0f, v.x), side = v.x < 760.0f ? -1.0f : 1.0f;
        const V2 o = v, c = Cloth(v, q, 0.55f * sm(930.0f, 1480.0f, v.y) * sm(60.0f, 330.0f, std::fabs(v.x - 780.0f)), side, v.x * 0.006f);
        v = mix(mix(c, right.held(o), r), Wing::over(left.held(Wing::back(o))), l);
        stand(v);
    });
    p.part(pUp, 26, 14, dark, 1.0f, [&](V2& v, float&, float&) {                        // the loose feathers behind him
        const float w = v.x < 700.0f ? sm(640.0f, 320.0f, v.x) : sm(850.0f, 1450.0f, v.x), k = 0.4f + 1.5f * q.power;
        v.y += w * k * 13.0f * std::sin(q.flow * 1.6f - v.x * 0.011f) - w * 26.0f * q.power; v.x += w * k * 7.0f * std::sin(q.flow * 1.9f + v.y * 0.02f);
        v = Body(v, q); stand(v);
    });

    // The fires stand behind his arms.
    for (V2& m : mid_of) m.y -= lift;
    p.show = vis;
    fire(1); fire(0);
    p.show = him;

    auto limb = [&](const Arm& a, int nx, int ny) { p.part(a.part, nx, ny, lit, 1.0f, [&](V2& v, float&, float&) { v = Limb(v, a, q); stand(v); }); };
    limb(kArmA, 20, 22);
    limb(kArmB, 18, 10);
    auto float_by = [&](int id, V2 mid, float way, float beat, int nx, int ny) {           // the crescents hang in the air behind his shoulders
        p.part(id, nx, ny, lit, 1.0f, [&](V2& v, float&, float&) {
            v = Turn(v, mid, way * (0.10f * q.wing + 0.030f * std::sin(t * 2.0f + beat) * (1.0f + q.power)));
            v.x += way * (10.0f + 16.0f * q.wing); v.y += 6.0f * std::sin(t * 2.2f + beat) - 10.0f * q.power;
            v = Body(v, q); stand(v);
        });
    };
    float_by(pFin, { 960, 330 }, 1.0f, 0.0f, 6, 8);
    float_by(pCresL, { 600, 440 }, -1.0f, 1.7f, 5, 6);

    // His legs hang a little as he leaves the ground.
    const float hang = sm(kApex, kApex + 0.4f, t) * (1.0f + 0.25f * std::sin(t * 2.6f));
    auto leg = [&](int id, V2 hip, V2 knee, float a, float b, int nx, int ny, Tint c) {
        p.part(id, nx, ny, c, 1.0f, [&](V2& v, float&, float&) {
            const float w = sm(knee.y - 90.0f, knee.y + 90.0f, v.y);
            const V2 k = Turn(v, knee, b * hang * w); v = Turn(k, hip, a * hang * sm(hip.y - 20.0f, hip.y + 120.0f, v.y)); stand(v);
        });
    };
    leg(pLegL, { 770, 960 }, { 880, 1230 }, deg(1.6f), deg(4.5f), 8, 16, lit);
    leg(pLegR, { 860, 900 }, { 1110, 1190 }, deg(-1.4f), deg(5.0f), 10, 16, lit);
    p.part(pSpike, 6, 4, lit, 1.0f, [&](V2& v, float&, float&) { v = Cloth(v, q, 0.35f, 1.0f, 3.0f); stand(v); });

    // The straps of his cloak, loose in the wind.
    p.part(pClothL, 8, 20, lit, 1.0f, [&](V2& v, float&, float&) { v = Cloth(v, q, sm(890.0f, 1390.0f, v.y), -1.0f, 0.0f); stand(v); });
    p.part(pRib2, 24, 10, lit, 1.0f, [&](V2& v, float&, float&) { v = Cloth(v, q, sm(850.0f, 1440.0f, v.x), 0.4f, 1.3f); stand(v); });
    p.part(pRib1, 20, 22, lit, 1.0f, [&](V2& v, float&, float&) {
        const float along = sm(860.0f, 1340.0f, v.x), down = sm(985.0f, 1130.0f, v.y) * sm(1180.0f, 1090.0f, v.x);      // the strap, and the tail that hangs from its middle
        const float tail = 0.42f + 0.58f * sm(1000.0f, 1480.0f, v.y);
        const V2 a = Cloth(v, q, along, 0.4f, 2.4f), b = Cloth(v, q, tail, -1.0f, 2.9f);
        v = mix(a, b, down); stand(v);
    });

    p.part(pHead, 16, 18, lit, 1.0f, [&](V2& v, float&, float&) { v = Head(v, q); stand(v); });
    limb(kArmC, 22, 14);
    limb(kArmD, 12, 11);
    p.part(pTorso, 12, 20, lit, 1.0f, [&](V2& v, float&, float&) {
        const float flap = sm(860.0f, 1130.0f, v.y);
        v.x += flap * (3.0f + 9.0f * q.power) * std::sin(q.flow * 1.1f - v.y * 0.006f);
        v = Body(v, q); stand(v);
    });
    p.part(pRowsR, 12, 12, lit, 1.0f, [&](V2& v, float&, float&) { v = right.rows(v); stand(v); });
    for (const Wing* w : { &right, &left }) p.part(pHorn, 5, 7, w->left ? dark : lit, 1.0f, [&](V2& v, float&, float&) { v = w->to(w->held(v)); stand(v); });
    for (const Wing* w : { &left, &right }) p.part(pFan, 22, 18, w->left ? dark : lit, 1.0f, [&](V2& v, float&, float&) { v = w->to(w->fan(v)); stand(v); });

    // ---- light on him: his jewels answer the fires, his claws burn, his eyes do not rest.
    auto on_body = [&](V2 v) { v = Body(v, q); stand(v); return v; };
    auto on_arm = [&](V2 v, const Arm& a) { v = Limb(v, a, q); stand(v); return v; };
    const float gems = (0.20f * sm(kClaws, kClaws + 0.3f, t) + 0.55f * q.power + 0.5f * burst) * (1.0f - out);
    auto jewel = [&](V2 at, float r, Tint c, int seed) {
        const float k = gems * (0.65f + 0.35f * std::sin(t * 8.0f + seed * 1.9f));
        p.sprite(pRound, at, r * 2.6f, r * 2.6f, 0, c, 0.60f * k);
        p.sprite(pRound, at, r * 0.8f, r * 0.8f, 0, kWhite, 0.50f * k);
    };
    jewel(on_body({ 760, 520 }), 26, kBlue, 1); jewel(on_body({ 668, 568 }), 24, kBlue, 2); jewel(on_body({ 830, 448 }), 13, kRose, 3);
    jewel(on_body({ 800, 763 }), 32, kRose, 4); jewel(on_body({ 660, 812 }), 28, kRose, 5);
    constexpr Tint kMagenta{ 1.0f, 0.20f, 0.72f };
    jewel(on_arm({ 1175, 447 }, kArmA), 15, kMagenta, 6); jewel(on_arm({ 1226, 404 }, kArmA), 11, kMagenta, 7); jewel(on_arm({ 1048, 709 }, kArmC), 20, kMagenta, 8);
    jewel(on_arm({ 1126, 752 }, kArmC), 12, kMagenta, 9); jewel(on_arm({ 404, 698 }, kArmB), 9, kMagenta, 10); jewel(on_arm({ 446, 709 }, kArmB), 9, kMagenta, 11); jewel(on_arm({ 618, 828 }, kArmD), 12, kMagenta, 12);
    {                                                                              // small blue flames run off the claws that hold nothing
        constexpr V2 kTips[] = { { 1392, 505 }, { 1290, 610 }, { 1215, 640 }, { 1206, 672 }, { 1330, 690 }, { 385, 850 }, { 372, 905 }, { 440, 838 } };
        for (int i = 0; i < 8; ++i) {
            const Arm& a = i < 5 ? kArmC : kArmD;
            const float life = 0.32f + 0.2f * rnd(400, i), ph = t / life + rnd(401, i), f = ph - std::floor(ph), k = q.power * (1.0f - out) * std::sin(kPi * std::pow(f, 0.6f));
            const V2 at = on_arm(kTips[i], a);
            p.sprite(pRound, at, 46, 46, 0, kBlue, 0.40f * q.power * (1.0f - out));
            p.flame(i & 1 ? pFlameB0 : pFlameB1, { at.x, at.y + 8.0f }, -kPi * 0.5f + 0.5f * std::sin(t * 7.0f + i), 44.0f + 60.0f * f, 34.0f, 12.0f * std::sin(t * 11.0f + i), kWhite, 0.75f * k);
        }
    }
    {
        const float dart = std::floor(t * 5.5f), hop = sm(0.0f, 0.30f, t * 5.5f - dart), look = mix(rnd(500, (int)dart - 1), rnd(500, (int)dart), hop) * 2.0f - 1.0f;
        constexpr V2 kSight[2] = { { 682, 295 }, { 716, 270 } };
        for (int i = 0; i < 2; ++i) {
            V2 e = Head({ kSight[i].x + 2.4f * look, kSight[i].y + 1.0f * look }, q); stand(e);
            const float burn = come * (0.55f + 0.12f * std::sin(t * 9.0f + i)) * (1.0f - out) + 0.40f * q.power * (1.0f - out), slant = i ? -0.7f : 0.5f;
            const float star = std::sin(kPi * std::pow(cl((since + 0.02f) / 0.55f), 0.55f)) * (1.0f - out), first = std::sin(kPi * cl((t - 0.36f) / 0.42f));
            p.sprite(pRound, e, 40 + 46 * star, 28 + 30 * star, slant, { 1.0f, 0.10f, 0.20f }, 0.62f * burn);
            p.sprite(pRound, e, 15, 7.5f, slant, { 1.0f, 0.72f, 0.74f }, burn);
            const float s = std::max(star, 0.62f * first);
            if (s > 0.01f) p.sprite(pStar, e, 82 * s, 66 * s, 0.2f, { 1.0f, 0.88f, 0.90f }, std::min(s * 1.2f, 1.0f));
        }
    }

    // The fires again, thinly, over his hands and arms: their light spills on him.
    p.show = vis;
    for (int i = 0; i < 2; ++i) p.sprite(pRound, mid_of[i], kOrbs[i].body * 2.5f * grown[i], kOrbs[i].body * 2.3f * grown[i], 0, kOrbs[i].deep, (0.16f + 0.30f * burst) * lit_k[i] * (1.0f - out));
    vortex(true);

    // ---- the mist he stands in, burning low along the ground.
    for (int i = 0; i < 14; ++i) {
        const float way = i & 1 ? 1.0f : -1.0f, x = (std::fmod(rnd(81, i) + i / 14.0f + way * t * 0.018f + 2.0f, 1.0f) * 2.0f - 1.0f) * 1650.0f;
        const float live = 0.76f + 0.24f * noise(t * 0.9f + i * 3.0f, (float)i, 83), h = mix(130.0f, 230.0f, rnd(82, i));
        p.sprite(pRound, { p.midx + x * wide, ground + 20.0f * wide }, 460.0f * wide, h * 1.2f * wide, 0, { 0.60f, 0.05f, 0.20f }, 0.50f * glow * live);
        p.sprite(pRound, { p.midx + (x + 50.0f * way) * wide, ground + 40.0f * wide }, 270.0f * wide, h * 0.62f * wide, 0, i % 4 == 0 ? Tint{ 0.34f, 0.44f, 1.0f } : kRose, 0.42f * glow * live);
    }
    mist(pSmoke0, 47, 14, p.midx - 1650 * wide, p.midx + 1650 * wide, ground - 40 * wide, ground + 90 * wide, 90, 200, 170, 300, 2.1f, kCrimson, kRose, 0.60f * glow);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::velitrus
