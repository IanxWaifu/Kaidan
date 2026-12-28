// ui/signature_angramalog.cpp: Azhimaou - Angramalog. The figure of his art, cut out and in pieces, with the
// orbs and the black hole of it: a point of nothing opens behind his head; the crystals of his staff light one
// after another and each gives him the orb of its attribute; then he throws out his claw and his staff, the
// hole tears open to its full size, and the six orbs swing wide round him, behind him and before.
#include "signature_angramalog.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::angramalog {
namespace {
#include "angramalog_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kOpen = 0.30f;                         // the hole: a point
constexpr float kLight = 0.54f, kNext = 0.105f;        // the first crystal lights, and each after it
constexpr float kDraw = 1.36f, kApex = 1.70f;          // he draws himself in, and throws his arms out
constexpr float kFling = 0.28f;                        // how long that takes
constexpr float kLeave = 3.12f;                        // he goes
constexpr float kMiddle = 1066.0f;                     // of him, cloth and staff and all: it stands on the middle of the mat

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
    float claws = 0;                                   // 0 half shut, 2 as wide as they go
    float reach = 0;                                   // his arm: -1 drawn in, 0 as painted, 1 thrown out
    float staff = 0;                                   // his staff, the same
    float power = 0;                                   // how strongly the hole pulls at everything
    float flow = 0;                                    // how far his cloth and hair have waved
    float lean = 0;                                    // of his body, back
    float swell = 0;                                   // of his chest
    float head = 0;                                    // -1 bowed, 1 thrown up
};

// ---- his body, from the waist up: it leans back from the hips, and his chest fills.
constexpr V2 kWaist{ 1135, 900 };
V2 Body(V2 p, const Pose& q) {
    const float w = sm(1010.0f, 640.0f, p.y), chest = std::exp(-((p.x - 1040) * (p.x - 1040) / 24000.0f + (p.y - 700) * (p.y - 700) / 15000.0f));
    p.x += (p.x - 1040.0f) * 0.045f * q.swell * chest; p.y -= 8.0f * q.swell * chest;
    p = Turn(p, kWaist, q.lean * w);
    p.y -= 3.0f * std::sin(q.t * 2.2f) * w;
    return p;
}
// What hangs from a point of his body goes with it whole.
V2 With(V2 p, V2 joint, const Pose& q) {
    const V2 to = Body(joint, q), o = Turn(p, joint, q.lean * sm(1010.0f, 640.0f, joint.y));
    return { o.x + to.x - joint.x, o.y + to.y - joint.y };
}

// ---- his arm: one piece, bent at the elbow and the wrist, its claws spreading from the palm.
constexpr V2 kShoulder{ 848, 705 }, kElbow{ 765, 868 }, kWrist{ 562, 940 }, kPalm{ 556, 1012 };
constexpr float kIn[3] = { deg(-9), deg(-13), deg(-9) }, kOut[3] = { deg(13), deg(11), deg(8) };
V2 Limb(V2 p, const Pose& q) {
    const float k = q.reach;
    auto turn = [&](int i) { return k < 0.0f ? kIn[i] * -k : kOut[i] * k; };
    const float up = turn(0), fore = up + turn(1), hand = fore + turn(2), way = deg(97);
    const float ox = p.x - kPalm.x, oy = p.y - kPalm.y, r = std::hypot(ox, oy);
    const float dx = p.x - kWrist.x, dy = p.y - kWrist.y, fx = kWrist.x - kElbow.x, fy = kWrist.y - kElbow.y, fl = std::hypot(fx, fy);
    const float past = sm(-34.0f, 46.0f, dy - 0.25f * dx);      // his hand hangs down from the wrist
    if (r > 1.0f && p.y > 1000.0f) {
        float th = std::atan2(oy, ox) - way;
        while (th > kPi) th -= 2 * kPi;
        while (th < -kPi) th += 2 * kPi;
        const float s = (q.claws - 0.60f) * 0.22f * sm(1000.0f, 1050.0f, p.y) * sm(24.0f, 110.0f, r);
        const float tremble = 0.014f * q.power * noise(q.t * 24.0f, th * 2.0f, 41) * sm(30.0f, 130.0f, r), n = way + th * (1.0f + s) + tremble, g = r * (1.0f + 0.16f * s);
        p = { kPalm.x + g * std::cos(n), kPalm.y + g * std::sin(n) };
    }
    const V2 e = Turn(kElbow, kShoulder, up), w0 = Turn(kWrist, kElbow, fore), w{ w0.x + e.x - kElbow.x, w0.y + e.y - kElbow.y };
    const V2 p1 = Turn(p, kShoulder, up), f = Turn(p, kElbow, fore), p2{ f.x + e.x - kElbow.x, f.y + e.y - kElbow.y }, h = Turn(p, kWrist, hand), p3{ h.x + w.x - kWrist.x, h.y + w.y - kWrist.y };
    const float ux = kElbow.x - kShoulder.x, uy = kElbow.y - kShoulder.y, ul = std::hypot(ux, uy), bx = ux / ul + fx / fl, by = uy / ul + fy / fl, bl = std::hypot(bx, by);
    V2 o = mix(p1, p2, sm(-64.0f, 64.0f, ((p.x - kElbow.x) * bx + (p.y - kElbow.y) * by) / bl));
    o = mix(o, p3, past * sm(740.0f, 660.0f, p.x));
    return With(o, kShoulder, q);
}

// ---- his staff, from the hand behind him; the far end of it swings a little after the rest.
constexpr V2 kGrip{ 1268, 748 };
float StaffTurn(const Pose& q) { return deg(q.staff < 0.0f ? 7.0f : -8.0f) * std::fabs(q.staff) + 0.008f * std::sin(q.t * 2.1f); }
V2 Staff(V2 p, const Pose& q) {
    const float far_k = sm(1480.0f, 1900.0f, p.x);
    p.y += far_k * (5.0f + 9.0f * q.power) * std::sin(q.t * 3.3f - 0.8f);
    return With(Turn(p, kGrip, StaffTurn(q) * (1.0f + 0.16f * far_k)), kGrip, q);
}

// ---- his head turns on his neck; his hair and the scarf go with it, and the further from it the more the wind has them.
constexpr V2 kNeck{ 900, 604 };
V2 Head(V2 p, const Pose& q) { return With(Turn(p, kNeck, 0.095f * q.head + 0.010f * std::sin(q.t * 1.7f)), kNeck, q); }
V2 Mane(V2 p, const Pose& q) {
    const float x = p.x - 935.0f, y = p.y - 430.0f, d = std::hypot(x, y), w = sm(150.0f, 540.0f, d), f = q.flow, big = 0.35f + 1.0f * q.power, side = x < 0.0f ? 0.0f : 1.9f;
    p.y += w * big * (19.0f * std::sin(f * 1.35f - d * 0.0085f + side) + 7.0f * std::sin(f * 2.6f - d * 0.017f + side));
    p.x += w * big * (12.0f * std::sin(f * 1.1f - d * 0.0075f + side + 1.1f) + 5.0f * std::sin(f * 2.3f - p.y * 0.02f));
    return Head(p, q);
}

// ---- his cloth: held at his hips, and the further from there the more the wind has it. Every piece of it is moved by this one
// rule, so where two meet they stay met.
constexpr V2 kHips{ 1140, 950 };
V2 Cloth(V2 p, const Pose& q) {
    const float x = p.x - kHips.x, y = p.y - kHips.y, d = std::hypot(x, y), w = sm(130.0f, 1000.0f, d) * sm(820.0f, 1010.0f, p.y + 0.10f * std::fabs(x)), f = q.flow, big = 0.30f + 1.0f * q.power, side = x < 0.0f ? -1.0f : 1.0f;
    const float s = 1.1f * sm(-200.0f, 200.0f, x);
    p.y += w * big * (30.0f * std::sin(f * 1.2f - d * 0.0058f + s) + 9.0f * std::sin(f * 2.3f - d * 0.012f + s)) - w * w * 46.0f * q.power;
    p.x += w * big * (17.0f * std::sin(f * 1.0f - d * 0.0050f + s + 1.0f)) + side * w * w * 22.0f * q.power;
    return Body(p, q);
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
            const float a = ((v.x - p[4]) / (p[2] * p[6]) * 2 - 1) * rx, b = ((v.y - p[5]) / (p[3] * p[6]) * 2 - 1) * ry;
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
    // A shaft of light from a point: soft at its sides, wider the further it gets, and gone at its end.
    void shaft(V2 from, float angle, float len, float w0, float w1, Tint c, float alpha) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        constexpr int n = 8;
        const float* p = kPart[pRound];
        const float um = (p[0] + p[2] * 0.5f) / kAtlasW, v0 = (p[1] + 1.0f) / kAtlasH, v1 = (p[1] + p[3] - 1.0f) / kAtlasH, dx = std::cos(angle), dy = std::sin(angle);
        dl->PrimReserve(n * 6, (n + 1) * 2);
        const unsigned q = dl->_VtxCurrentIdx;
        for (unsigned i = 0; i < n; ++i) for (unsigned v : { 0u, 1u, 3u, 0u, 3u, 2u }) dl->PrimWriteIdx((ImDrawIdx)(q + i * 2 + v));
        for (int i = 0; i <= n; ++i) {
            const float k = (float)i / n, w = mix(w0, w1, k), x = from.x + dx * len * k, y = from.y + dy * len * k;
            const ImU32 tone = IM_COL32(byte(c.r), byte(c.g), byte(c.b), byte(alpha * (1.0f - k) * (1.0f - 0.45f * k)));
            dl->PrimWriteVtx(at({ x - dy * w, y + dx * w }), { um, v0 }, tone);
            dl->PrimWriteVtx(at({ x + dy * w, y - dx * w }), { um, v1 }, tone);
        }
    }
};
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.24f, t) * (1.0f - sm(0.52f, 1.0f, out));
    const float since = t - kApex, wind = std::max(since, 0.0f), burst = since > 0.0f ? std::exp(-since / 0.32f) : 0.0f;
    const float power = sm(kApex - 0.02f, kApex + 0.22f, t) * (1.0f - 0.5f * sm(0.0f, 0.9f, out));

    Pose q;
    q.t = t;
    float pull;
    {
        const float wake = sm(kLight, kLight + 0.55f, t);
        pull = sm(kDraw, kApex - 0.03f, t) * (1.0f - sm(kApex - 0.03f, kApex + 0.08f, t));
        const float g = cl((t - (kApex - 0.03f)) / kFling), go = 1.0f - std::pow(1.0f - g, 3.2f);
        const float over = since > 0.10f ? std::exp(-(since - 0.10f) * 5.0f) * std::sin((since - 0.10f) * 15.0f) : 0.0f;      // they swing a little too far, and settle
        q.claws = 0.45f * wake - 0.55f * pull + 1.75f * go + 0.25f * over;
        q.reach = mix(-0.80f + 0.16f * wake - 0.34f * pull, 1.0f, go) + 0.10f * over + 0.05f * power * std::sin(t * 3.4f);
        q.staff = mix(-0.75f + 0.30f * wake - 0.45f * pull, 1.0f, go) + 0.14f * over + 0.07f * power * std::sin(t * 2.7f + 1.0f);
        q.power = power;
        q.flow = t * 2.6f + 6.0f * wind * sm(0.0f, 0.35f, since);
        q.lean = deg(3.4f) * go - deg(2.6f) * (pull + 0.45f * (1.0f - go)) + deg(0.7f) * over;
        q.swell = go * (1.0f + 0.35f * std::sin(t * 4.4f)) - 0.5f * pull + 0.6f * burst;
        q.head = mix(-0.75f - 0.45f * pull + 0.25f * wake, 0.95f, 1.0f - std::pow(1.0f - cl((t - kApex + 0.02f) / 0.34f), 3.0f)) + 0.16f * over;
    }

    // He hangs far back in the dark, and comes nearer as the hole opens. All of him is on the mat, head to foot.
    Pen p{};
    const float near_k = 1.0f - cl((t - kApex + 0.04f) / 0.42f), come_on = 1.0f - near_k * near_k * near_k, seen = mix(0.34f * sm(kLight, kLight + 0.7f, t), 1.0f, sm(kApex - 0.04f, kApex + 0.14f, t));
    p.dl = dl; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = (mix(0.358f + 0.018f * t, 0.466f, come_on) + 0.004f * wind - 0.012f * sm(kDraw, kApex - 0.04f, t) * near_k) * (1.0f - 0.07f * out * out);
    p.midx = kMiddle; p.midy = 1074.0f;
    const float quake = burst + 0.12f * power, roll = 0.005f * std::sin(t * 1.4f);
    p.cr = std::cos(roll); p.sr = std::sin(roll);
    p.ox = bx + p.u * 8.0f * quake * noise(t * 32.0f, 0, 5);
    p.oy = ds.y * 0.512f + p.u * (8.0f * quake * noise(t * 31.0f, 9, 6) + 26.0f * (1.0f - sm(0.0f, 0.6f, t)));
    p.show = 1.0f;
    dl->PushTexture(pic);

    const float dim = 0.84f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(5, 4, 11, (int)(dim * 255.0f)));
    }
    p.show = vis;
    constexpr Tint kNight{ 0.13f, 0.09f, 0.34f }, kViolet{ 0.40f, 0.20f, 0.86f }, kGold{ 1.0f, 0.68f, 0.28f }, kEmber{ 0.86f, 0.30f, 0.12f }, kPale{ 1.0f, 0.93f, 0.78f };
    const float come = sm(0.0f, 0.55f, t), glow = come * (0.30f + 0.52f * come_on + 0.40f * burst);
    const float ground = p.midy + (p.bottom - p.oy) / (p.u * p.size), wide = 0.466f / p.size;            // the foot of the screen, in the painting
    const float lift = 26.0f * sm(kApex - 0.05f, kApex + 0.45f, t) - 9.0f * pull + (5.0f + 6.0f * power) * std::sin(t * 2.4f);      // he floats
    V2 mouth{ 1030, 640 };                                 // the middle of the hole: at the end it drinks him, the nearest of him first
    auto stand = [&](V2& v) {
        v.y -= lift;
        if (out <= 0.0f) return;
        const float d = std::hypot(v.x - mouth.x, v.y - mouth.y), k = sm(0.0f, 1.0f, out * 1.75f - 0.55f * cl(d / 1500.0f));
        v = Turn(v, mouth, -1.5f * k * k);
        v = mix(v, mouth, k);
    };

    // The light behind him, and mist. Every puff rises, turns, swells and thins, then starts again somewhere else.
    p.sprite(pRound, { kMiddle, 1050 }, 2100, 1500, 0, kNight, 0.62f * glow);
    p.sprite(pRound, { kMiddle - 60, 700 }, 1250, 1150, 0, kViolet, 0.26f * glow);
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
    mist(pSmoke0, 11, 10, -500, 2600, 600, 1900, 180, 220, 420, 760, 2.6f, kNight, { 0.22f, 0.10f, 0.42f }, 0.50f * come);

    // ---- the black hole: a point behind his head, that draws breath with every orb and then tears open.
    float lit_n = 0.0f;
    for (int i = 0; i < 6; ++i) lit_n += sm(0.0f, 0.12f, t - kLight - kNext * i);
    const float tear = cl((since + 0.02f) / 0.40f), wide_open = tear <= 0.0f ? 0.0f : 1.0f + 2.2f * std::pow(tear - 1.0f, 3.0f) + 1.2f * (tear - 1.0f) * (tear - 1.0f);      // too far, and back
    const float seed_r = 335.0f * sm(kOpen, kOpen + 0.30f, t) * (0.16f + 0.84f * lit_n / 6.0f) * (1.0f - 0.36f * pull) * (1.0f + 0.03f * std::sin(t * 21.0f));
    const float hole_r = mix(seed_r, 560.0f + 12.0f * std::sin(t * 5.0f), wide_open) * (1.0f - sm(0.34f, 0.98f, out));
    const V2 hole{ mix(930.0f, 1030.0f, cl(wide_open)), mix(430.0f, 640.0f, cl(wide_open)) - lift };
    mouth = hole;
    const float top = p.midy - p.oy / (p.u * p.size);                                   // the head of the screen: light goes out before it gets there
    auto below = [&](float y) { return sm(top + 10.0f, top + 230.0f, y); };
    if (hole_r > 2.0f) {
        const float R = hole_r, turn = -(t * 1.5f + 3.4f * wind), full = cl(wide_open);
        p.sprite(pRound, hole, R * 2.75f + 60, R * 2.65f + 60, 0, kViolet, (0.42f + 0.25f * burst) * come);
        p.sprite(pRound, hole, R * 1.95f + 26, R * 1.95f + 26, 0, kEmber, (0.50f + 0.35f * burst) * come);
        // what it drinks: arms of light wound in from far out
        const int arms = full > 0.0f ? 8 : 4;
        for (int i = 0; i < arms; ++i) {
            const float a0 = i * 2.0f * kPi / arms + 0.4f * rnd(300, i) + turn * (0.80f + 0.10f * rnd(301, i)), far_r = mix(1.75f, 2.25f, rnd(302, i)), sweep = mix(2.6f, 3.5f, rnd(303, i));
            auto line = [&](float k) {
                const float a = a0 - sweep * k, r = R * mix(far_r, 0.96f, std::pow(k, 0.72f)) * (1.0f + 0.03f * std::sin(k * 11.0f - t * 9.0f + i));
                return V2{ hole.x + r * std::cos(a), hole.y + r * std::sin(a) };
            };
            const bool gold = i % 2 == 0;
            p.stream(gold ? pStreamG : pStreamW, 44, t * 2.4f + i * 0.37f, 5.0f, gold ? Tint{ 0.74f, 0.40f, 0.24f } : Tint{ 0.34f, 0.17f, 0.78f }, (gold ? 0.58f : 0.66f) * come, line,
                     [&](float k) { return R * (0.36f - 0.20f * k); }, [&](float k) { return sm(0.0f, 0.45f, k) * sm(1.0f, 0.84f, k) * below(line(k).y); });
        }
        // itself: its whirl, twice, the inner one ahead of the outer
        const float* b = kPart[pHole];
        auto disc = [&](float at, float scale, float alpha, float twist) {
            const float ca = std::cos(at), sa = std::sin(at), half = R * 1.412f * scale;
            p.part(pHole, 14, 14, kWhite, alpha, [&](V2& v, float&, float&) {
                const float x = (v.x - b[4]) / (b[2] * b[6]) * 2 - 1, y = (v.y - b[5]) / (b[3] * b[6]) * 2 - 1, r = std::hypot(x, y), an = std::atan2(y, x);
                const float tw = -twist * (1.0f - r), wave = 1.0f + 0.018f * std::sin(an * 4.0f + t * 9.0f) * sm(0.3f, 0.7f, r);
                const float X = (x * std::cos(tw) - y * std::sin(tw)) * wave, Y = (x * std::sin(tw) + y * std::cos(tw)) * wave;
                v = { hole.x + half * (X * ca - Y * sa), hole.y + half * (X * sa + Y * ca) };
            }, false);
        };
        disc(turn, 1.0f, 1.0f, 0.5f);
        disc(turn * 1.55f + 2.0f, 0.80f, 0.55f, 0.8f);
        p.sprite(pRound, hole, R * 0.80f, R * 0.80f, 0, { 0, 0, 0 }, 1.0f);
        // its rim, burning: brighter on the side that comes toward us
        auto rim = [&](float k) { const float a = -2.0f * kPi * k, r = R * (1.02f + 0.012f * std::sin(a * 5.0f + t * 12.0f)); return V2{ hole.x + r * std::cos(a), hole.y + r * std::sin(a) }; };
        p.stream(pStreamG, 72, -t * 2.2f, 12.0f, { 1.0f, 0.78f, 0.60f }, 0.86f * come, rim, [&](float k) { return R * (0.13f + 0.06f * std::sin(-2.0f * kPi * k - turn * 1.3f)) + 5.0f; },
                 [&](float k) { return (0.62f + 0.38f * std::sin(-2.0f * kPi * k - turn * 1.3f)) * below(rim(k).y); });
        // dust falling in
        for (int i = 0; i < 26; ++i) {
            const float life = 0.7f + 0.6f * rnd(320, i), ph = t / life + rnd(321, i), f = ph - std::floor(ph), a = rnd(322, i + (int)std::floor(ph) * 29) * 6.283f - 2.6f * f * f + turn * 0.3f;
            const float r = R * mix(2.6f, 0.90f, f * f), size = (4.0f + 7.0f * rnd(323, i)) * (0.45f + 0.55f * full);
            const V2 at{ hole.x + r * std::cos(a), hole.y + r * std::sin(a) };
            p.sprite(pRound, at, size * 3.0f, size * 3.0f, 0, i % 3 ? kGold : kViolet, 0.40f * come * std::sin(kPi * f));
            p.sprite(pRound, at, size, size, 0, kPale, 0.90f * come * std::sin(kPi * f));
        }
    }
    // The tearing: light thrown out all round it.
    if (since > 0.0f && since < 0.75f) for (int j = 0; j < 22; ++j) {
        const float f = since / (0.40f + 0.32f * rnd(340, j));
        if (f >= 1.0f) continue;
        const float a = (j + rnd(341, j)) / 22.0f * 2.0f * kPi - f * 0.9f, d = 540.0f * (0.55f + (0.9f + 0.9f * rnd(342, j)) * (1.0f - (1.0f - f) * (1.0f - f)));
        p.flame(j & 1 ? pFlameW0 : pFlameW1, { hole.x + d * std::cos(a), hole.y + d * std::sin(a) }, a - 0.7f, 520.0f - 180.0f * f, 210.0f, 0, j % 3 ? Tint{ 0.92f, 0.50f, 0.24f } : Tint{ 0.52f, 0.32f, 1.0f }, 0.62f * (1.0f - f) * (1.0f - f) * below(hole.y + (d + 260.0f) * std::sin(a)));
    }

    // ---- the orbs: one to an attribute. Each is lit by its own crystal, flies to its place, and circles him: three on
    // one path and three on another that crosses it.
    enum Kind { kDark, kWater, kWindy, kLightly, kEarth, kFire };
    struct Orb { int part; Kind kind; V2 crystal; Tint deep, pale; };
    static constexpr Orb kOrbs[6] = {
        { pOrbDark,  kDark,    { 1396, 416 }, { 0.46f, 0.16f, 0.95f }, { 0.86f, 0.70f, 1.0f } },
        { pOrbWater, kWater,   { 1400, 478 }, { 0.12f, 0.42f, 1.0f },  { 0.66f, 0.90f, 1.0f } },
        { pOrbWind,  kWindy,   { 1346, 498 }, { 0.20f, 0.85f, 0.34f }, { 0.80f, 1.0f, 0.78f } },
        { pOrbLight, kLightly, { 1412, 562 }, { 1.0f, 0.76f, 0.24f },  { 1.0f, 0.96f, 0.80f } },
        { pOrbEarth, kEarth,   { 1346, 606 }, { 0.86f, 0.44f, 0.14f }, { 1.0f, 0.84f, 0.60f } },
        { pOrbFire,  kFire,    { 1620, 596 }, { 1.0f, 0.16f, 0.08f },  { 1.0f, 0.72f, 0.52f } },
    };
    const float swing = wide_open * (1.0f - 0.60f * sm(0.10f, 0.90f, out)), path_r = mix(520.0f - 150.0f * pull, 985.0f, swing) * (1.0f - 0.92f * sm(0.12f, 0.86f, out)), spun = 1.9f * t + 2.9f * wind + 0.55f * (1.0f - std::exp(-wind * 5.0f)) + 2.0f * out * out;
    const V2 heart = mix(V2{ 1070, 1010 - lift }, hole, sm(0.06f, 0.70f, out));
    struct At { V2 o; float z; };
    auto path = [&](int i, float back) {                                                                          // where orb i is, or was `back` radians ago
        const float a = i * kPi / 3.0f + 0.4f - spun + back, tilt = i & 1 ? deg(15.0f) : deg(-17.0f), z = std::sin(a);
        const float x = path_r * std::cos(a), y = path_r * mix(0.36f, 0.31f, swing) * z;
        return At{ { heart.x + x * std::cos(tilt) - y * std::sin(tilt), heart.y + 40.0f * swing + x * std::sin(tilt) + y * std::cos(tilt) }, z };
    };
    auto crystal = [&](int i) {
        V2 c = Staff(kOrbs[i].crystal, q);
        stand(c);
        return c;
    };
    auto orbs = [&](bool front) {
        for (int n = 0; n < 6; ++n) {
            const int i = front ? n : 5 - n;
            const Orb& o = kOrbs[i];
            const float s = t - kLight - kNext * i;
            if (s <= 0.0f) continue;
            const At at = path(i, 0.0f);
            const float fly = sm(0.03f, 0.40f, s), pop = 1.0f + 0.5f * std::sin(kPi * cl(s / 0.34f)) - std::pow(1.0f - cl(s / 0.22f), 3.0f);
            const float k = 1.0f - sm(0.70f, 0.95f, out), depth = 1.0f + 0.24f * at.z * swing;
            const float R = mix(50.0f, 96.0f, swing) * pop * depth * (1.0f - 0.62f * sm(0.30f, 0.90f, out)) * (1.0f + 0.05f * std::sin(t * 9.0f + i * 2.0f)) * (1.0f + 0.25f * burst);
            const float dimmed = mix(1.0f, 0.80f, sm(0.0f, -0.8f, at.z) * swing);
            const V2 c = mix(crystal(i), at.o, fly);
            // its trail, the half of it that is on this side of him
            if (fly > 0.5f) {
                const float len = mix(0.75f, 1.45f, swing), tr = (fly - 0.5f) * 2.0f * k;
                auto line = [&](float u) { const At w = path(i, len * u); return mix(c, w.o, sm(0.0f, 0.10f, u) * sm(0.7f, 1.0f, fly) + (1.0f - sm(0.7f, 1.0f, fly)) * u); };
                auto side = [&](float u) { const float z = path(i, len * u).z; return (front ? sm(-0.06f, 0.10f, z) : sm(0.10f, -0.06f, z)) * std::pow(1.0f - u, 1.3f) * sm(0.0f, 0.05f, u); };
                p.stream(pStreamW, 34, -t * 1.6f + i * 0.31f, 4.0f, o.deep, 0.78f * tr, line, [&](float u) { return R * (2.0f - 1.2f * u); }, side);
                p.stream(pStreamW, 34, -t * 2.3f + i * 0.71f, 3.0f, o.pale, 0.62f * tr, line, [&](float u) { return R * (0.95f - 0.70f * u); }, side);
            }
            if (front != (at.z > 0.0f)) continue;
            const float turn = t * (1.6f + 0.3f * i) + 3.0f * wind, live = k * dimmed;
            p.sprite(pRound, c, R * (front ? 2.7f : 3.3f), R * (front ? 2.7f : 3.3f), 0, o.deep, (front ? 0.46f : 0.60f) * live);
            // the way each element is about it
            const float big = sm(0.10f, 0.8f, swing);
            auto wound = [&](int arms, float reach, float fast, float broad, Tint tint, float alpha) {               // water and wind run round it
                for (int j = 0; j < arms; ++j) {
                    const float a0 = j * 2.0f * kPi / arms - turn * fast;
                    auto line = [&](float u) {
                        const float a = a0 + u * 3.4f, r = R * reach * (1.0f + 0.35f * u + 0.06f * std::sin(u * 9.0f - t * 10.0f + j));
                        return V2{ c.x + r * std::cos(a), c.y + r * (j & 1 ? 0.62f : 0.88f) * std::sin(a + 0.4f * j) };
                    };
                    p.stream(pStreamW, 16, -t * 2.0f + j * 0.4f, 1.7f, tint, alpha * live, line, [&](float u) { return R * broad * (1.0f - 0.6f * u); }, [](float u) { return sm(0.0f, 0.12f, u) * sm(1.0f, 0.4f, u); });
                }
            };
            auto tongues = [&](int count, int f0, int f1, Tint tint, float len, float alpha, float curl) {
                for (int j = 0; j < count; ++j) {
                    const float life = mix(0.26f, 0.48f, rnd(500 + i, j)), ph = t / life + rnd(510 + i, j), f = ph - std::floor(ph);
                    const int m = (int)std::floor(ph) * 13 + j;
                    const float a = (j + rnd(520 + i, m)) / count * 2.0f * kPi + turn * 0.3f, L = R * len * mix(0.7f, 1.3f, rnd(530 + i, m)) * (0.5f + 0.7f * f);
                    p.flame(m & 1 ? f0 : f1, { c.x + R * 0.70f * std::cos(a), c.y + R * 0.70f * std::sin(a) }, a + curl, L, R * 0.72f, curl * L * 0.3f * std::sin(t * 9.0f + j), tint, alpha * std::sin(kPi * std::pow(f, 0.6f)) * live);
                }
            };
            if (o.kind == kFire) tongues(13, pFlameF0, pFlameF1, kWhite, 1.9f, 0.95f, 0.45f);
            if (o.kind == kLightly) tongues(12, pFlameW0, pFlameW1, o.pale, 1.35f, 0.60f, 0.0f);
            if (o.kind == kWater) wound(3, 1.15f, 0.9f, 0.62f, { 0.36f, 0.72f, 1.0f }, 0.80f);
            if (o.kind == kWindy) wound(4, 1.35f, 1.7f, 0.46f, { 0.62f, 1.0f, 0.66f }, 0.72f);
            if (o.kind == kDark) for (int j = 0; j < 7; ++j) {
                const float life = 0.75f + 0.4f * rnd(540, j), ph = t / life + rnd(541, j), f = ph - std::floor(ph), a = j * 0.9f + turn * 0.5f;
                const float r = R * (0.7f + 1.0f * f);
                p.sprite(pSmoke0 + (j & 1), { c.x + r * std::cos(a), c.y + r * std::sin(a) }, R * (0.9f + 0.7f * f), R * (0.8f + 0.7f * f), a * 2.0f, j % 3 ? Tint{ 0.24f, 0.06f, 0.46f } : Tint{ 0.52f, 0.22f, 0.95f }, 0.80f * std::sin(kPi * std::pow(f, 0.6f)) * live);
            }
            auto stones = [&](bool before) {
                if (o.kind == kEarth) for (int j = 0; j < 8; ++j) {
                    const float a = j * 2.0f * kPi / 8.0f + turn * 0.8f, z = std::sin(a), r = R * (1.45f + 0.35f * rnd(550, j)), size = R * mix(0.17f, 0.36f, rnd(551, j)) * (1.0f + 0.2f * z) * (0.4f + 0.6f * big);
                    if ((z > 0.0f) == before) p.sprite(pShard, { c.x + r * std::cos(a), c.y + r * 0.45f * z + R * 0.5f * std::sin(j * 2.4f) }, size, size * 0.86f, turn * (0.6f + rnd(552, j)) + j, kWhite, live);
                }
            };
            stones(false);
            const float half = R * 144.0f / 62.0f;
            p.sprite(o.part, c, half, half, 0.25f * std::sin(t * 1.3f + i), kWhite, live);
            p.sprite(o.part, c, half * 0.80f, half * 0.80f, -turn * 0.8f, kWhite, 0.50f * live);
            stones(true);
            const float beat = 1.0f + 0.12f * std::sin(t * 17.0f + i * 2.0f);
            p.sprite(pRound, c, R * 1.15f * beat, R * 1.15f * beat, 0, o.deep, 0.34f * live);
            p.sprite(pRound, c, R * 0.55f * beat, R * 0.55f * beat, 0, o.pale, 0.62f * live);
        }
    };
    orbs(false);

    // ---- him. A dark shape until his crystals burn, and then their light is on him.
    const float him = sm(0.04f, 0.40f, t) * (1.0f - sm(0.56f, 0.72f, out));
    p.show = him;
    const float base = 0.19f + 0.06f * sm(0.3f, 0.9f, t) + 0.72f * seen + 0.12f * burst, sunk = 1.0f - 0.80f * sm(0.15f, 0.62f, out);
    const Tint lit{ base * sunk * mix(0.80f, 1.0f, seen), base * sunk * mix(0.76f, 0.99f, seen), base * sunk }, dark{ lit.r * 0.88f, lit.g * 0.88f, lit.b * 0.92f };
    p.part(pChain, 5, 18, dark, 1.0f, [&](V2& v, float&, float&) {                             // the blade on its chain: the chain bends, the blade does not
        constexpr V2 tie{ 1716, 1112 };
        const V2 to = Cloth(tie, q);
        const float a = -0.10f * q.power + (0.05f + 0.07f * q.power) * std::sin(q.flow * 0.85f - 1.6f * sm(1100.0f, 1370.0f, v.y));
        v = Turn(v, tie, a * sm(1090.0f, 1370.0f, v.y));
        v = { v.x + to.x - tie.x, v.y + to.y - tie.y }; stand(v);
    });
    p.part(pLow, 40, 22, dark, 1.0f, [&](V2& v, float&, float&) { v = Cloth(v, q); stand(v); });
    p.part(pMane, 26, 20, lit, 1.0f, [&](V2& v, float&, float&) { v = Mane(v, q); stand(v); });
    p.part(pStaff, 18, 10, lit, 1.0f, [&](V2& v, float&, float&) { v = Staff(v, q); stand(v); });
    auto loose = [&](int id, V2 mid, float beat) {                                          // three of its crystals hang free of it
        p.part(id, 2, 2, lit, 1.0f, [&](V2& v, float&, float&) {
            v = Turn(v, mid, 0.05f * std::sin(t * 2.4f + beat) * (0.5f + q.power));
            v.x -= 9.0f * q.power + 3.0f * std::sin(t * 2.9f + beat); v.y += (3.0f + 4.0f * q.power) * std::sin(t * 3.5f + beat);
            v = Staff(v, q); stand(v);
        });
    };
    loose(pGemV, { 1392, 415 }, 0.0f); loose(pGemG, { 1318, 495 }, 2.0f); loose(pGemO, { 1328, 604 }, 4.0f);
    p.part(pBandL, 8, 14, dark, 1.0f, [&](V2& v, float&, float&) {                            // the scarf that hangs from his wrist
        constexpr V2 tie{ 524, 965 };
        const V2 to = Limb(tie, q);
        const float d = std::hypot(v.x - tie.x, v.y - tie.y), w = sm(40.0f, 520.0f, d), f = q.flow, big = 0.35f + q.power;
        v.x += w * big * 17.0f * std::sin(f * 1.2f - d * 0.009f); v.y += w * big * 13.0f * std::sin(f * 1.5f - d * 0.008f + 1.0f);
        v = Turn(v, tie, 0.10f * q.reach);
        v = { v.x + to.x - tie.x, v.y + to.y - tie.y }; stand(v);
    });
    const float hang = sm(kApex, kApex + 0.4f, t) * (1.0f + 0.30f * std::sin(t * 2.4f)) + 0.25f * std::sin(t * 1.9f);
    auto leg = [&](int id, V2 hip, V2 knee, float a, float b, int nx, int ny, Tint c) {
        p.part(id, nx, ny, c, 1.0f, [&](V2& v, float&, float&) {
            const V2 k = Turn(v, knee, b * hang * sm(knee.y - 90.0f, knee.y + 90.0f, v.y));
            v = Turn(k, hip, a * hang * sm(hip.y - 20.0f, hip.y + 140.0f, v.y)); stand(v);
        });
    };
    leg(pLegL, { 1205, 1390 }, { 1165, 1650 }, deg(1.5f), deg(4.0f), 6, 14, dark);
    leg(pLegR, { 1225, 1050 }, { 1300, 1360 }, deg(-1.2f), deg(3.6f), 8, 20, lit);
    p.part(pArmR, 18, 20, lit, 1.0f, [&](V2& v, float&, float&) { v = Limb(v, q); stand(v); });
    p.part(pCore, 20, 24, lit, 1.0f, [&](V2& v, float&, float&) {
        const float hand = sm(1200.0f, 1290.0f, v.x) * sm(890.0f, 850.0f, v.y) * sm(690.0f, 720.0f, v.y);       // the hand behind him goes with the staff
        v = Turn(v, { 1205, 790 }, 0.55f * StaffTurn(q) * hand);
        v = Cloth(v, q); stand(v);
    });
    p.part(pFront, 10, 7, lit, 1.0f, [&](V2& v, float&, float&) { v = Cloth(v, q); stand(v); });
    p.part(pHead, 14, 10, lit, 1.0f, [&](V2& v, float&, float&) { v = Head(v, q); stand(v); });

    // ---- light on him: each crystal as it lights, and again as he looses them all; his claws, and the point of his horn.
    for (int i = 0; i < 6; ++i) {
        const float s = t - kLight - kNext * i;
        if (s <= 0.0f) continue;
        const V2 c = crystal(i);
        const float flash = std::sin(kPi * std::pow(cl(s / 0.36f), 0.5f)), on = (sm(0.0f, 0.1f, s) * (0.36f + 0.10f * std::sin(t * 7.0f + i)) + 0.40f * burst) * (1.0f - out), r = i == 5 ? 120.0f : 72.0f;
        p.sprite(pRound, c, r * (1.0f + 0.8f * flash), r * (0.8f + 0.7f * flash), 0, kOrbs[i].deep, 0.62f * on + 0.55f * flash);
        p.sprite(pRound, c, r * 0.42f, r * 0.30f, 0, kOrbs[i].pale, 0.70f * on + 0.60f * flash);
        if (flash > 0.02f) p.sprite(pStar, c, 105.0f * flash, 88.0f * flash, 0.2f, kOrbs[i].pale, std::min(1.0f, flash * 1.2f));
    }
    {
        constexpr V2 kTips[] = { { 456, 1172 }, { 514, 1244 }, { 604, 1164 }, { 676, 1138 } };
        for (int i = 0; i < 4; ++i) {
            V2 a = Limb(kTips[i], q); stand(a);
            const Tint c = kOrbs[(i * 2 + 1) % 6].deep;
            p.sprite(pRound, a, 62, 62, 0, c, 0.42f * power * (1.0f - out) * (0.8f + 0.2f * std::sin(t * 11.0f + i)));
        }
        V2 horn = Head({ 563, 305 }, q); stand(horn);
        const float star = std::sin(kPi * std::pow(cl((since - 0.02f) / 0.50f), 0.5f)) * (1.0f - out), ember = come * (0.18f + 0.45f * power) * (1.0f - out);
        p.sprite(pRound, horn, 60 + 50 * star, 60 + 50 * star, 0, kGold, 0.50f * ember + 0.5f * star);
        // God rays off the point of it, for a moment: uneven shafts that open, turn slowly and go out one by one.
        if (since > 0.04f && since < 0.95f) for (int i = 0; i < 11; ++i) {
            const float last = 0.62f + 0.28f * rnd(600, i), f = cl((since - 0.04f - 0.06f * rnd(601, i)) / last), open = 1.0f - (1.0f - f) * (1.0f - f) * (1.0f - f);
            const float a = (i + 0.7f * rnd(602, i)) / 11.0f * 2.0f * kPi + 0.34f * since, len = mix(300.0f, 620.0f, rnd(603, i)) * (0.35f + 0.65f * open);
            const float live = sm(0.0f, 0.16f, f) * sm(1.0f, 0.42f, f) * (0.82f + 0.18f * std::sin(t * 15.0f + i * 2.3f)) * (1.0f - out);
            p.shaft(horn, a, len, 7.0f, len * mix(0.17f, 0.32f, rnd(604, i)), i % 3 ? Tint{ 1.0f, 0.82f, 0.46f } : kPale, 0.74f * live * below(horn.y + len * std::sin(a)));
        }
        if (star > 0.01f) p.sprite(pStar, horn, 84 * star, 74 * star, 0.2f, kPale, std::min(1.0f, star * 1.2f));
        // His eye, as his arms reach their widest: a gold glint that flares, turns a little and dies down to an ember.
        V2 eye = Head({ 838, 493 }, q); stand(eye);                                   // the one set in his helmet, above his mouth
        const float u = since - 0.24f, flare = (u < 0.0f ? sm(-0.12f, 0.0f, u) : 0.22f + 0.78f * std::exp(-u / 0.34f)) * (1.0f - sm(0.0f, 0.3f, out)) * (1.0f + 0.05f * std::sin(t * 37.0f));
        if (flare > 0.01f) {
            const float swell = 0.55f + 0.45f * flare, near_e = 1.0f + 0.12f * std::sin(t * 7.0f);
            p.sprite(pRound, eye, 150 * swell, 112 * swell, 0, { 1.0f, 0.60f, 0.12f }, 0.30f * flare);
            for (int i = 0; i < 4; ++i) {
                constexpr float kSlant[4] = { -0.16f, 1.41f, 0.62f, -0.94f }, kLong[4] = { 330, 170, 84, 84 }, kWide[4] = { 8, 8, 7, 7 };
                p.sprite(pRound, eye, kLong[i] * swell * flare, kWide[i] * swell, kSlant[i] + 0.16f * std::max(u, 0.0f), { 1.0f, 0.80f, 0.36f }, (i < 2 ? 0.95f : 0.55f) * flare);
            }
            p.sprite(pStar, eye, 104 * flare, 88 * flare, 0.12f + 0.3f * std::max(u, 0.0f), { 1.0f, 0.86f, 0.46f }, std::min(1.0f, 1.2f * flare));
            p.sprite(pRound, eye, 27 * swell * near_e, 15 * swell * near_e, -0.16f, { 1.0f, 0.74f, 0.24f }, 0.95f * flare);
            p.sprite(pRound, eye, 13 * swell, 8 * swell, -0.16f, { 1.0f, 0.97f, 0.84f }, std::min(1.0f, 1.3f * flare));
        }
    }

    // The orbs that are before him, and what their light does to him as they pass.
    p.show = vis;
    for (int i = 0; i < 6; ++i) {
        const At at = path(i, 0.0f);
        if (swing > 0.05f && at.z > 0.0f) p.sprite(pRound, { at.o.x, at.o.y - 60 }, 420, 380, 0, kOrbs[i].deep, 0.13f * cl(swing) * at.z * (1.0f - out));
    }
    orbs(true);

    // ---- the mist under him.
    for (int i = 0; i < 14; ++i) {
        const float way = i & 1 ? 1.0f : -1.0f, x = (std::fmod(rnd(81, i) + i / 14.0f + way * t * 0.018f + 2.0f, 1.0f) * 2.0f - 1.0f) * 1950.0f;
        const float live = 0.76f + 0.24f * noise(t * 0.9f + i * 3.0f, (float)i, 83), h = mix(150.0f, 260.0f, rnd(82, i));
        p.sprite(pRound, { p.midx + x * wide, ground + 20.0f * wide }, 540.0f * wide, h * 1.2f * wide, 0, { 0.22f, 0.12f, 0.62f }, 0.50f * glow * live);
        p.sprite(pRound, { p.midx + (x + 50.0f * way) * wide, ground + 40.0f * wide }, 310.0f * wide, h * 0.62f * wide, 0, i % 4 == 0 ? Tint{ 0.90f, 0.56f, 0.24f } : kViolet, 0.34f * glow * live);
    }
    mist(pSmoke0, 47, 14, p.midx - 1950 * wide, p.midx + 1950 * wide, ground - 40 * wide, ground + 90 * wide, 100, 220, 190, 340, 2.1f, kNight, { 0.42f, 0.28f, 0.80f }, 0.60f * glow);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::angramalog
