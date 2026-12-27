// ui/signature_geas.cpp: the beast of Geas-Atma, Sins of Yore.
//
// He stands dark in the mist with his jaws shut and his arm drawn far back. Only the
// arm comes at us out of the dark, open handed and dragging mist. As it closes to a
// fist the rest of him is seen, and he throws his head back and roars.
//
// All of him is pieces of one picture (geas_parts.inc) in the pixels of his
// painting, bent as meshes: the arm by its distance from us, each claw along
// its own length, the jaws about their hinge. No shader of its own.
#include "signature_geas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::geas {
namespace {
#include "geas_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kLunge = 0.58f, kReach = 0.86f;        // the arm leaves; it is as near as it comes, and stays there
constexpr float kGrip = 1.16f, kShut = 1.36f;          // the hand starts to close; it is a fist
constexpr float kRoar = 1.42f, kLeave = 3.05f;         // the jaws open; he goes
constexpr float kFlare = kRoar + 0.18f;                // his eye blazes
constexpr float kMidX = 1235.0f, kMidY = 600.0f;       // what he is centred on

struct V2 { float x, y; };
struct Tint { float r, g, b; };
constexpr Tint kWhite{ 1, 1, 1 };

float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }
float mix(float a, float b, float k) { return a + (b - a) * k; }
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

// How he stands at one moment.
struct Pose {
    float away = 0;                               // how much further from us his hand is than in the painting (0: as painted)
    float grip = 0;                               // 0 open, 1 a fist, below 0 spread
    float shut = 0;                               // his jaws: 1 closed, 0 as painted
};

// ---- his arm: one straight limb from the shoulder to the hand, which is `away` further back. All of
// it recedes, the upper arm too: thinner and shorter with distance, and level instead of reaching down.
constexpr V2 kShoulder{ 1300, 455 }, kHand{ 600, 690 }, kFarHand{ 838, 470 };
constexpr float kFar = 0.54f;                    // how large the hand is seen at kFarHand
float Along(V2 p) { return 1.0f - sm(600.0f, 1250.0f, p.x); }
V2 Arm(V2 p, const Pose& q) {
    if (q.away == 0.0f) return p;
    // What is arm: left of the shoulder, and none of the horns over it.
    const float low = sm(600.0f, 820.0f, p.y);   // under the arm there is a gap before his chest
    float part = sm(0.0f, mix(170.0f, 120.0f, low), mix(1320.0f, 1294.0f, low) - p.x);
    if (p.x > 900.0f) part *= mix(1.0f, sm(225.0f, mix(370.0f, 262.0f, cl((p.x - 1012.0f) / 280.0f)), p.y), sm(900.0f, 965.0f, p.x));
    if (part <= 0.0f) return p;
    const float ax = kHand.x - kShoulder.x, ay = kHand.y - kShoulder.y, len = std::sqrt(ax * ax + ay * ay), dx = ax / len, dy = ay / len;
    const float u = ((p.x - kShoulder.x) * dx + (p.y - kShoulder.y) * dy) / len, v = (p.y - kShoulder.y) * dx - (p.x - kShoulder.x) * dy;
    // Where the hand is seen moves evenly with how large it is seen.
    const float k = 1.0f / (1.0f + q.away), g = (1.0f - k) / (1.0f - kFar);
    const V2 hand{ mix(kHand.x, kFarHand.x, g), mix(kHand.y, kFarHand.y, g) };
    const float bx = hand.x - kShoulder.x, by = hand.y - kShoulder.y, far = std::sqrt(bx * bx + by * by);
    const float w = 1.0f / (1.0f + q.away * std::clamp(u, 0.0f, 1.12f));
    float f = u;                                  // how far along the limb as seen
    if (u > 1.0f) f = 1.0f + (u - 1.0f) * len * w / far;
    else if (u > 0.0f) f = u * (1.0f + q.away) / (1.0f + q.away * u);
    // The hand turns with the arm only in part: the wrist bends.
    const float bend = (std::atan2(by, bx) - std::atan2(ay, ax));
    const float turn = std::remainder(bend, 2.0f * kPi) * sm(0.0f, 0.35f, u) * (1.0f - 0.45f * sm(0.65f, 1.05f, u));
    const float c = std::cos(turn), n = std::sin(turn), sx = -dy * c - dx * n, sy = dx * c - dy * n;      // across the limb
    V2 o{ kShoulder.x + bx * std::min(f, 1.0f) + sx * v * w, kShoulder.y + by * std::min(f, 1.0f) + sy * v * w };
    if (f > 1.0f) { o.x += (dx * c - dy * n) * (f - 1.0f) * far; o.y += (dx * n + dy * c) * (f - 1.0f) * far; }
    return { mix(p.x, o.x, part), mix(p.y, o.y, part) };
}

// ---- a claw: from its root to its tip. It curls along its length, and its root end is seen shorter as it comes over.
struct Claw {
    int part; V2 root, tip; float turn;
    V2 tuck;                                      // where its root goes in a fist
    float swing = 0, fold = 0;                    // it leans over at the root; how much of the root end we stop seeing
    float size = 1;                               // how large it is in a fist: the back ones go away from us as they close
};
constexpr Claw kClaw[5] = {
    { pClaw1, { 345, 560 }, { 498, 202 }, 2.30f, { 62, 96 }, -0.20f, 0.42f, 0.88f },
    { pClaw2, { 735, 455 }, { 820, 199 }, 2.70f, { -48, 118 }, -0.55f, 0.12f, 0.70f },
    { pClaw3, { 425, 720 }, { 685, 384 }, 0.95f, { -14, 58 }, -0.38f, 0.58f },
    { pClaw4, { 668, 770 }, { 758, 491 }, -0.62f, { 2, 84 }, 0.0f, 0.36f },
    { pClaw5, { 850, 800 }, { 966, 555 }, -1.45f, { -30, 22 }, 0.0f, 0.42f },
};
constexpr V2 kPalm{ 610, 690 };
V2 Palm(V2 p, float grip) {                       // the hand draws together as it closes
    const float dx = p.x - kPalm.x, dy = p.y - kPalm.y, w = 1.0f - sm(200.0f, 560.0f, std::sqrt(dx * dx + dy * dy));
    return { p.x - dx * 0.20f * w * grip, p.y - dy * (dy < 0.0f ? 0.20f : 0.16f) * w * grip };
}
V2 Curl(V2 p, const Claw& c, float grip, float& shade, float& show) {
    float dx = c.tip.x - c.root.x, dy = c.tip.y - c.root.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    dx /= len; dy /= len;
    const float ax = p.x - c.root.x, ay = p.y - c.root.y, u = (ax * dx + ay * dy) / len, v = ay * dx - ax * dy;
    if (grip == 0.0f) return p;
    const float g = std::max(grip, 0.0f);
    if (c.part == pClaw5) show = 1.0f - cl(g) * (1.0f - sm(-0.05f, 0.30f, u));        // its thin root goes under the fur
    if (u <= 0.0f) {
        const float k = g * sm(-0.35f, 0.0f, u), z = mix(1.0f, c.size, k);
        return { c.root.x + ax * z + c.tuck.x * k, c.root.y + ay * z + c.tuck.y * k };
    }
    const float a0 = std::atan2(dy, dx);
    // All five close on the middle of the palm: walk the bent line to u, then step out sideways.
    // The bend is over before the point, which stays as straight and sharp as it is painted.
    auto heading = [&](float w) { const float k = std::min(w / 0.85f, 1.0f); return a0 + grip * (c.swing * sm(0.0f, 0.3f, w) + c.turn * k * (1.5f - 0.5f * k * k)); };
    float x = 0, y = 0, b = a0;
    constexpr int kSteps = 10;
    for (int i = 0; i < kSteps; ++i) {
        const float w = u * (i + 0.5f) / kSteps, d = (1.0f - c.fold * g * (1.0f - sm(0.30f, 0.70f, w))) * u / kSteps;       // never the point: it stays long
        b = heading(w);
        x += std::cos(b) * d; y += std::sin(b) * d;
    }
    b = heading(u);
    const float z = mix(1.0f, c.size, g), wide = 1.0f + (c.size < 1.0f ? 0.0f : 0.22f) * g * std::sin(kPi * std::pow(cl(u), 0.6f));
    shade = 1.0f - 0.25f * g * (1.0f - sm(0.0f, 0.5f, u));
    return { c.root.x + c.tuck.x * g + (x * len - std::sin(b) * v * wide) * z, c.root.y + c.tuck.y * g + (y * len + std::cos(b) * v * wide) * z };
}

// ---- his head: it tips back as the jaws open. Neck and chest fur give way below it.
constexpr V2 kNeck{ 1475, 275 };
constexpr V2 kUpper[5] = { { 1545, 215 }, { 1625, 205 }, { 1660, 188 }, { 1700, 182 }, { 1768, 178 } };      // his lips, as painted
constexpr V2 kLower[5] = { { 1545, 284 }, { 1625, 284 }, { 1660, 298 }, { 1700, 304 }, { 1768, 320 } };
float Line(const V2 (&l)[5], float x) {
    for (int i = 1; i < 5; ++i) if (x < l[i].x) return mix(l[i - 1].y, l[i].y, cl((x - l[i - 1].x) / (l[i].x - l[i - 1].x)));
    return l[4].y;
}
V2 Turn(V2 p, V2 o, float a) {
    const float c = std::cos(a), s = std::sin(a), x = p.x - o.x, y = p.y - o.y;
    return { o.x + x * c - y * s, o.y + x * s + y * c };
}
V2 Head(V2 p, float shut, bool stiff = false) {
    if (shut == 0.0f || p.x < 930.0f) return p;
    float w = 1.0f;
    if (!stiff) {
        if (p.x > 1500.0f && p.x < 1880.0f) {
            // The lower jaw comes up to the upper lip; what is between them is squeezed to nothing.
            const float up = Line(kUpper, p.x), low = Line(kLower, p.x), gape = low - up;
            const float j = cl((p.y - up) / gape) * (1.0f - sm(low + 60.0f, low + 270.0f, p.y));
            p.y -= gape * std::min(shut, 1.0f) * j * sm(1500.0f, 1572.0f, p.x) * (1.0f - sm(1775.0f, 1880.0f, p.x));
        }
        const float e = sm(1400.0f, 1560.0f, p.x);
        w = 1.0f - sm(mix(225.0f, 330.0f, e), mix(335.0f, 500.0f, e), p.y);
    }
    return Turn(p, kNeck, 0.20f * shut * w);
}

struct Pen {
    ImDrawList* dl;
    float ox, oy, u, size, cr, sr, show;
    ImVec2 at(V2 p) const {
        const float x = (p.x - kMidX) * size, y = (p.y - kMidY) * size;
        return { ox + (x * cr - y * sr) * u, oy + (x * sr + y * cr) * u };
    }
    // One piece as nx by ny cells. move(p, a, shade) puts each corner where it belongs.
    // `lines(f, across)` may gather the cells: f 0..1 along the piece in, 0..1 out.
    static float even(float f, bool) { return f; }
    template <class F, class G = float (*)(float, bool)>
    void part(int id, int nx, int ny, Tint c, float alpha, F&& move, G&& lines = even) const {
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
        auto byte = [](float x) { return (int)(cl(x) * 255.0f + 0.5f); };
        for (int j = 0; j <= ny; ++j) for (int i = 0; i <= nx; ++i) {
            const float fx = p[2] * lines((float)i / nx, true), fy = p[3] * lines((float)j / ny, false);
            V2 v{ p[4] + fx * p[6], p[5] + fy * p[6] };
            float a = 1.0f, s = 1.0f;
            move(v, a, s);
            dl->PrimWriteVtx(at(v), { (p[0] + fx) / kAtlasW, (p[1] + fy) / kAtlasH }, IM_COL32(byte(c.r * s), byte(c.g * s), byte(c.b * s), byte(a * alpha)));
        }
    }
    // A puff of smoke or a soft light round a point of his.
    void sprite(int id, V2 o, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = kPart[id];
        const float ca = std::cos(turn), sa = std::sin(turn);
        part(id, 1, 1, c, alpha, [&](V2& v, float&, float&) {
            const float a = ((v.x - p[4]) / p[2] * 2 - 1) * rx, b = ((v.y - p[5]) / p[3] * 2 - 1) * ry;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
        });
    }
};

// ---- the lightning. Each bolt leaves `from`; the hand's go where the hand goes.
struct Bolt { int part; V2 from; float dx, dy; bool flip, hand; float first; };
constexpr Bolt kBolts[] = {
    { pBoltMain, { 600, 770 }, 0, 0, false, true, kShut },
    { pBoltL1, { 414, 524 }, 0, 0, false, true, kShut + 0.03f },
    { pBoltL2, { 320, 460 }, 0, 0, false, true, kShut + 0.06f },
    { pBoltTop, { 673, 236 }, 0, 0, false, false, kRoar + 0.10f },
    { pBoltLow, { 930, 940 }, 0, 0, false, false, kRoar + 0.16f },
    { pBoltR1, { 1930, 795 }, 0, 0, false, false, kRoar + 0.08f },
    { pBoltR2, { 2072, 870 }, 0, 0, false, false, kRoar + 0.12f },
    { pBoltL1, { 985, 170 }, 571, -354, false, false, kRoar + 0.04f },        // off his left horn
    { pBoltL2, { 1850, 280 }, 2170, -180, true, false, kRoar + 0.06f },       // and off the far one
};
constexpr int kBoltCount = (int)(sizeof(kBolts) / sizeof(kBolts[0]));
float StrikeOf(int k, float t, float& age, int& n) {
    const float u = t - kBolts[k].first;
    age = u; n = 0;
    if (u < 0.0f) return 0.0f;
    float from = 0.0f;
    for (;; ++n) { const float next = from + 0.12f + 0.20f * rnd(k + 40, n); if (next > u) break; from = next; }
    age = u - from;
    const float a = n == 0 ? 1.0f : 0.70f + 0.30f * rnd(k + 80, n);
    const float v = std::min(1.0f, 2.0f * std::exp(-age / (n == 0 ? 0.17f : 0.095f))) * a * ((int)(t * 60.0f) % 4 == 1 ? 0.78f : 1.0f);
    return (v < 0.22f ? 0.0f : v) * (1.0f - sm(kLeave - 0.05f, kLeave + 0.10f, t));
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float by) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    by = std::min(by, ds.y * 0.475f);
    const float out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.16f, t) * (1.0f - sm(0.25f, 1.0f, out));
    const float shut_hit = t > kShut ? std::exp(-(t - kShut) / 0.12f) : 0.0f;
    const float roar = sm(kRoar, kRoar + 0.20f, t) * (1.0f - sm(kLeave - 0.10f, kLeave + 0.25f, t));
    const float burst = t > kRoar + 0.10f ? std::exp(-(t - kRoar - 0.10f) / 0.30f) : 0.0f;

    auto pose = [&](float at) {
        Pose q;
        // Back, a little further back, then all of it at once. From there it never draws back again.
        const float go = cl((at - kLunge) / (kReach - kLunge)), rush = (1.0f - std::exp(-5.0f * go * go * go)) / (1.0f - std::exp(-5.0f));
        const float back = 0.62f + 0.23f * sm(0.18f, kLunge, at);
        // Even steps in size, not in distance.
        q.away = (1.0f + back) * std::pow(0.77f / (1.0f + back), rush) - 1.0f - 0.015f * sm(kReach - 0.05f, kGrip, at) - 0.025f * sm(kGrip, kShut, at);
        // The hand opens on the way, waits a moment, and shuts hard.
        const float g = cl((at - kGrip) / (kShut - kGrip)), e = g * g * (3.0f - 2.0f * g);
        q.grip = 0.35f * (1.0f - sm(kLunge, kReach, at)) - 0.13f * sm(kLunge, kReach, at) * (1.0f - g) - 0.05f * std::sin(kPi * cl((at - kGrip + 0.12f) / 0.16f)) + e;
        if (at > kShut) q.grip += 0.07f * std::exp(-(at - kShut) / 0.09f) * std::cos((at - kShut) * 40.0f) + 0.012f * std::sin(at * 61.0f);
        // Jaws: shut, tighter for a moment, then wide, trembling with it.
        const float o = cl((at - kRoar) / 0.22f), z = o - 1.0f, over = 1.0f + 2.9f * z * z * z + 1.9f * z * z;
        q.shut = 1.0f + 0.05f * sm(kRoar - 0.22f, kRoar - 0.05f, at) * (1.0f - o) - over;
        q.shut += (0.030f * std::sin(at * 47.0f) + 0.018f * std::sin(at * 71.0f)) * roar + 0.30f * sm(kLeave, kEnd, at);
        return q;
    };
    const Pose now = pose(t);

    // He stays back in the dark until the fist closes: then he comes forward, jolts, and shakes while he roars.
    const float reach = sm(kLunge, kReach - 0.04f, t), lean = sm(kGrip + 0.05f, kShut + 0.06f, t), quake = shut_hit * 0.8f + roar * (0.42f + 0.9f * burst);
    Pen p{};
    p.dl = dl; p.u = ds.y / 1080.0f;
    p.size = 0.645f * (0.90f + 0.085f * lean + 0.05f * sm(kRoar, kRoar + 0.25f, t) + 0.012f * t / kEnd);
    const float roll = -0.030f + 0.010f * lean + 0.004f * std::sin(t * 2.0f);
    p.cr = std::cos(roll); p.sr = std::sin(roll);
    p.ox = bx + p.u * (-34.0f + 6.0f * quake * noise(t * 31.0f, 0, 3) - 20.0f + 12.0f * lean);
    p.oy = by + p.u * (6.0f * quake * noise(t * 31.0f, 9, 4) + 34.0f * (1.0f - sm(0.0f, 0.45f, t)) + 3.0f * std::sin(t * 2.4f));
    p.show = 1.0f;

    float bolt[kBoltCount], age[kBoltCount], zap = 0.0f;
    int nth[kBoltCount];
    for (int k = 0; k < kBoltCount; ++k) zap = std::max(zap, bolt[k] = StrikeOf(k, t, age[k], nth[k]));

    dl->PushTexture(pic);

    // The duel goes dark, with a violet light behind him.
    const float dim = 0.80f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(5, 0, 9, (int)(dim * 255.0f)));
    }
    const float mood = vis * (0.30f * sm(0.05f, 0.6f, t) + 0.24f * shut_hit + 0.34f * roar + 0.16f * zap * roar);
    p.sprite(pRound, { 1130, 520 }, 1750, 1150, 0, { 0.46f, 0.10f, 0.72f }, mood);

    // Mist. Every puff rises, turns, swells and thins, then starts again somewhere else.
    p.show = vis;
    auto mist = [&](int seed, int count, float x0, float x1, float y0, float y1, float rise, float drift, float r0, float r1, float life, Tint a, Tint b, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + rnd(seed, i * 7), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i * 7;
            const float x = mix(x0, x1, (i + rnd(seed + 1, n)) / count), y = mix(y0, y1, rnd(seed + 2, n));
            const float sway = noise(t * 0.7f + i, (float)i, seed) * 42.0f, k = rnd(seed + 3, n);
            const float r = mix(r0, r1, std::sqrt(f)) * (0.8f + 0.4f * k), e = std::sin(kPi * std::pow(f, 0.7f));
            p.sprite(pSmoke0 + (n % 3 + 3) % 3, { x + sway + drift * (k - 0.35f) * f, y - rise * f * (0.7f + 0.6f * k) }, r * 1.18f, r, k * 6.3f + (k - 0.5f) * 1.6f * f,
                     { mix(a.r, b.r, k), mix(a.g, b.g, k), mix(a.b, b.b, k) }, alpha * e);
        }
    };
    constexpr Tint kDeep{ 0.36f, 0.08f, 0.62f }, kViolet{ 0.66f, 0.24f, 1.0f }, kWine{ 0.62f, 0.08f, 0.56f };
    const float come = sm(0.0f, 0.5f, t), thick = come * (0.55f + 0.25f * shut_hit + 0.45f * roar);
    mist(11, 9, 100, 2250, 380, 900, 170, 260, 380, 620, 2.4f, kDeep, kWine, 0.26f * thick);
    mist(23, 13, 760, 2000, 330, 640, 330, 200, 120, 270, 1.25f, kViolet, kDeep, (0.20f * come + 0.38f * roar) * (1.0f - 0.5f * out));

    // The light behind his horns: an ember until he roars.
    const float glow = come * (0.20f + 0.06f * std::sin(t * 7.0f)) + 0.25f * shut_hit + roar * (0.58f + 0.24f * zap + 0.2f * noise(t * 17.0f, 0, 8)) + 0.3f * burst;
    auto head = [&](V2& v, float&, float&) { v = Head(v, now.shut); };
    p.sprite(pRound, Head({ 1230, 170 }, now.shut, true), 620, 420, 0, { 0.66f, 0.20f, 1.0f }, std::min(glow, 1.0f) * 0.60f);
    p.part(pGlowHorns, 14, 10, kWhite, std::min(glow, 1.0f), head);
    p.part(pGlowLegs, 1, 1, kWhite, std::min(glow, 1.0f) * 0.9f, [](V2&, float&, float&) {});

    const int jag = (int)(t * 60.0f + 0.01f) / 3;
    auto strike = [&](int k) {
        if (bolt[k] < 0.02f) return;
        const Bolt& b = kBolts[k];
        const float* r = kPart[b.part];
        const float front = age[k] / 0.030f * 300.0f + 80.0f, size = 1.0f + (nth[k] ? 0.16f * (rnd(k + 120, nth[k]) - 0.3f) : 0.0f);
        const float turn = nth[k] ? 0.24f * (rnd(k + 160, nth[k]) - 0.5f) : 0.0f, hot = cl(bolt[k] * 1.6f - 0.10f);
        p.part(b.part, std::max(6, (int)(r[2] / 14.0f)), std::max(6, (int)(r[3] / 14.0f)), { 0.62f + 0.38f * hot, 0.28f + 0.72f * hot, 1.0f }, std::pow(std::min(1.0f, bolt[k] * 1.3f), 0.8f),
               [&](V2& v, float& a, float&) {
            v = { b.flip ? b.dx - v.x : v.x + b.dx, v.y + b.dy };
            const float dx = v.x - b.from.x, dy = v.y - b.from.y, d = std::sqrt(dx * dx + dy * dy);
            if (front < 1400.0f) a = 1.0f - sm(front - 90.0f, front, d);
            v = Turn({ b.from.x + dx * size, b.from.y + dy * size }, b.from, turn);
            const float x = v.x, y = v.y;
            v.x += noise(x / 80.0f, y / 80.0f, jag) * 15.0f + noise(x / 30.0f, y / 30.0f, jag + 50) * 7.0f;
            v.y += noise(x / 80.0f, y / 80.0f, jag + 100) * 15.0f + noise(x / 30.0f, y / 30.0f, jag + 150) * 7.0f;
            if (b.hand) v = Arm(v, now);
            const ImVec2 s = p.at(v);
            a *= sm(0.0f, 30.0f * p.u, std::min(std::min(s.y, ds.y - s.y), std::min(s.x, ds.x - s.x)));       // no hard cut at the edge of the screen
        });
    };
    for (int k = 3; k < kBoltCount; ++k) strike(k);

    // What the hand drags after it: mist off the claws and the edge of the paw, drawn out along the way they came,
    // and puffs left hanging in the air. It catches up when the hand stops.
    constexpr int kBack = 12;
    constexpr float kTail = 0.38f;
    Pose was[kBack + 1];
    const bool dragging = t > kLunge && t < kReach + kTail + 0.75f;
    if (dragging) for (int i = 0; i <= kBack; ++i) was[i] = pose(t - kTail * i / kBack);
    auto drag = [&](bool front) {
        if (!dragging) return;
        constexpr V2 kEdge[9] = { { 498, 202 }, { 820, 199 }, { 330, 390 }, { 230, 610 }, { 690, 384 }, { 300, 830 }, { 540, 900 }, { 800, 930 }, { 960, 560 } };
        constexpr float kThick[9] = { 105, 95, 130, 150, 80, 160, 150, 130, 75 };
        for (int k = 0; k < 9; ++k) {
            V2 c[kBack + 1];
            // The way it came is all but a straight line, so one direction does for the whole trail.
            const V2 tip = Arm(kEdge[k], was[0]), end = Arm(kEdge[k], was[kBack]);
            const float len = std::hypot(tip.x - end.x, tip.y - end.y), dx = (tip.x - end.x) / std::max(len, 0.01f), dy = (tip.y - end.y) / std::max(len, 0.01f);
            for (int i = 0; i <= kBack; ++i) {
                const float f = (float)i / kBack;
                c[i] = Arm(kEdge[k], was[i]);
                // Even along its length, or it bunches up where the hand was slow.
                c[i] = { mix(c[i].x, mix(tip.x, end.x, f), 0.6f), mix(c[i].y, mix(tip.y, end.y, f), 0.6f) };
                c[i].x += noise(t * 2.2f + k, f * 2.4f, 61) * 46.0f * f * std::min(len / 260.0f, 1.0f);
                c[i].y += noise(t * 2.2f + k, f * 2.4f, 62) * 46.0f * f * std::min(len / 260.0f, 1.0f) - 34.0f * f * f;
            }
            const float a = sm(130.0f, 330.0f, len) * (front ? 0.36f : 0.88f);
            if (a <= 0.01f) continue;
            const int id = pSmoke0 + k % 3;
            const float* r = kPart[id];
            p.part(id, kBack, 4, { 0.74f, 0.36f, 1.0f }, a, [&](V2& v, float& show, float&) {
                const float f = (v.x - r[4]) / (r[2] * r[6]), s = (v.y - r[5]) / (r[3] * r[6]) * 2.0f - 1.0f;
                // Its first soft bit lies over the hand itself.
                const float q = cl((f - 0.16f) / 0.84f) * kBack;
                const int i = std::min((int)q, kBack - 1);
                const V2 m{ mix(c[i].x, c[i + 1].x, q - i), mix(c[i].y, c[i + 1].y, q - i) };
                const float ahead = std::max(0.16f - f, 0.0f) * 420.0f, w = kThick[k] * (0.55f + 0.75f * f) * std::min(len / 260.0f, 1.0f) * s;
                v = { m.x + dx * ahead - dy * w, m.y + dy * ahead + dx * w };
                show = 1.0f - 0.55f * f;
            });
        }
        for (int i = front ? 0 : 1; i < 18; i += 2) {
            const float born = mix(kLunge + 0.05f, kReach - 0.06f, (i + 0.5f) / 18.0f), f = (t - born) / (0.60f + 0.30f * rnd(91, i));
            if (f <= 0.0f || f >= 1.0f) continue;
            const V2 o = Arm(kEdge[i * 5 % 9], pose(born));
            const float k = rnd(92, i), size = mix(70.0f, 210.0f, std::sqrt(f)) * (0.75f + 0.5f * k);
            p.sprite(pSmoke0 + i % 3, { o.x - 110.0f * f * (k + 0.2f), o.y + (50.0f * k - 95.0f * f) * f }, size * 1.3f, size, k * 6.3f + f, { 0.60f, 0.25f, 0.95f },
                     (front ? 0.26f : 0.44f) * sm(0.0f, 0.12f, f) * (1.0f - f) * (1.0f - f * 0.4f));
        }
    };
    p.show = vis;
    drag(false);

    // Him. A shape in the dark, but for the arm that comes out of it, until the fist closes; the lightning lights him.
    p.show = sm(0.02f, 0.22f, t) * (1.0f - sm(0.10f, 0.85f, out));
    const float more = 0.10f * std::max(zap, burst) * lean + 0.10f * shut_hit, body_lit = 0.24f + 0.68f * lean + more, arm_lit = 0.26f + 0.66f * std::max(reach, lean) + more;
    const Tint skin{ 0.94f + 0.05f * lean, 0.80f + 0.19f * lean, 1.0f }, him{ skin.r * body_lit, skin.g * body_lit, skin.b * std::min(body_lit * 1.06f, 1.0f) };
    // How much a point of him is arm, as the light falls: none of the horns above it.
    auto light = [&](V2 v) { return mix(body_lit, arm_lit, (1.0f - sm(820.0f, 1230.0f, v.x)) * (v.x < 900.0f ? 1.0f : mix(1.0f, sm(225.0f, 300.0f, v.y), sm(900.0f, 965.0f, v.x)))); };
    p.part(pFarHorn, 4, 5, { him.r * 0.66f, him.g * 0.58f, him.b * 0.78f }, 1.0f, [&](V2& v, float&, float&) { v = Head(v, now.shut, true); });
    // A quarter of the lines go to the mouth, which is small and moves the most.
    auto lines = [](float f, bool across) {
        const float* b = kPart[pBody];
        const float a0 = across ? (1500.0f - b[4]) / (b[2] * b[6]) : (150.0f - b[5]) / (b[3] * b[6]), a1 = across ? (1790.0f - b[4]) / (b[2] * b[6]) : (345.0f - b[5]) / (b[3] * b[6]);
        const float f0 = across ? 0.56f : 0.12f, f1 = across ? 0.80f : 0.50f;
        return f < f0 ? a0 * f / f0 : f < f1 ? mix(a0, a1, (f - f0) / (f1 - f0)) : mix(a1, 1.0f, (f - f1) / (1.0f - f1));
    };
    auto arm = [&](const Pose& q, float alpha, Tint c, bool only) {
        auto claw = [&](const Claw& w) {
            const float d = &w < kClaw + 2 ? 1.0f - 0.35f * std::max(q.grip, 0.0f) : 1.0f;
            p.part(w.part, 7, 14, { c.r * d, c.g * d, c.b * d }, alpha, [&](V2& v, float& a, float& s) { v = Arm(Palm(Curl(v, w, q.grip, s, a), std::max(q.grip, 0.0f)), q); s *= arm_lit; });
        };
        p.part(pBody, 92, 48, c, alpha, [&](V2& v, float& a, float& s) {
            s = light(v);
            if (only) a = sm(0.35f, 0.75f, Along(v));
            // The fur the back claw stands in goes down with it.
            if (q.grip > 0.0f && v.y < 560.0f) a *= 1.0f - cl(q.grip) * (1.0f - sm(430.0f, 555.0f, v.y)) * sm(560.0f, 640.0f, v.x) * (1.0f - sm(850.0f, 935.0f, v.x));
            v = Arm(Palm(Head(v, q.shut), std::max(q.grip, 0.0f)), q);
        }, lines);
        for (int k = only ? 2 : 0; k < 5; ++k) claw(kClaw[k]);
    };
    p.sprite(pRound, Arm({ 620, 600 }, now), 620, 520, 0, { 0.02f, 0.0f, 0.04f }, 0.62f * reach);        // dark behind the arm, so it stands out
    arm(now, 1.0f, skin, false);
    // Coming at us it is a blur.
    if (const float rush = sm(kLunge + 0.04f, kLunge + 0.10f, t) * (1.0f - sm(kReach - 0.08f, kReach, t)); rush > 0.0f)
        for (int g = 1; g <= 3; ++g) arm(pose(t - 0.0055f * g), 0.42f * rush / (g + 0.4f), skin, true);
    drag(true);

    // His eye.
    {
        const V2 e = Head({ 1588, 161 }, now.shut);
        const float k = 0.25f * sm(0.25f, 0.5f, t) + 0.55f * roar + 0.3f * shut_hit;
        p.sprite(pRound, e, 74, 40, -0.28f, { 1.0f, 0.10f, 0.34f }, k * 0.75f);
        p.sprite(pRound, e, 26, 11, -0.28f, { 1.0f, 0.72f, 0.82f }, k * 0.8f);
        // At the height of the roar it blazes: red light over his brow, and rays that turn a little as they die down.
        const float u = t - kFlare, flare = (u < 0.0f ? sm(-0.12f, 0.0f, u) : 0.42f + 0.58f * std::exp(-u / 0.42f)) * roar * (1.0f + 0.07f * std::sin(t * 39.0f));
        if (flare > 0.01f) {
            const float swell = 0.65f + 0.35f * flare;
            p.sprite(pRound, e, 430 * swell, 330 * swell, 0, { 1.0f, 0.03f, 0.10f }, 0.46f * flare);
            for (int i = 0; i < 4; ++i) {
                constexpr float kTurn[4] = { -0.24f, 0.62f, -1.02f, 1.42f }, kLong[4] = { 640, 330, 390, 270 }, kWide[4] = { 26, 34, 30, 36 };
                const float shine = flare * (0.80f + 0.20f * std::sin(t * 9.0f + i * 2.1f));
                p.sprite(pRound, e, kLong[i] * swell * shine, kWide[i] * swell, kTurn[i] + 0.10f * u, { 1.0f, 0.10f, 0.16f }, (i ? 0.40f : 0.72f) * shine);
            }
            p.sprite(pRound, e, 120 * swell, 78 * swell, -0.28f, { 1.0f, 0.16f, 0.20f }, 0.95f * flare);
            p.sprite(pRound, e, 52 * swell, 27 * swell, -0.28f, { 1.0f, 0.86f, 0.82f }, flare);
        }
    }

    // The fist: light between the fingers, and its own bolts.
    const V2 fist = Arm({ 640, 640 }, now);
    p.sprite(pRound, fist, 470, 400, 0, { 0.80f, 0.32f, 1.0f }, 0.34f * shut_hit + 0.16f * std::max(bolt[0], bolt[1]));
    p.show = vis;
    for (int k = 0; k < 3; ++k) strike(k);

    // Mist before him, where he fades into it, and what he roars.
    mist(41, 15, 120, 2050, 930, 1080, 90, 160, 140, 250, 1.5f, kDeep, kViolet, 0.46f * thick + 0.10f * come);
    if (roar > 0.0f) for (int i = 0; i < 12; ++i) {
        const float ph = (t - kRoar) / 0.62f - i / 12.0f;
        if (ph < 0.0f) continue;
        const float f = ph - std::floor(ph), k = rnd(71, i + 13 * (int)ph), a = -0.20f + 0.50f * (k - 0.5f);
        const V2 m = Head({ 1690, 250 }, now.shut);
        p.sprite(pSmoke0 + i % 3, { m.x + std::cos(a) * 560.0f * f, m.y + std::sin(a) * 560.0f * f - 40.0f * f * f }, 38 + 170 * f, 32 + 140 * f, k * 6.0f + f, { 0.74f, 0.34f, 1.0f }, 0.42f * roar * sm(0.0f, 0.12f, f) * (1.0f - f) * (1.0f - f));
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::geas
