// ui/signature_tetraannexed.cpp: Full Tetra Annexed. In the dark, far off, burn the lamps, the runes and the one red eye of
// something folded in its wings, and a storm begins to wheel round it. The wings ratchet open in three hard steps. It draws
// the storm into its claws until they hold more than they can; the arms are flung wide, the wings lock, and it strikes, and
// strikes again, while violet power pours up round it. The metal goes dark first, the eye last.
#include "signature_tetraannexed.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::tetraannexed {
namespace {
using namespace pen;
#include "tetraannexed_parts.inc"

constexpr float kStep[3] = { 0.98f, 1.12f, 1.26f };    // the wings open, one notch after another
constexpr float kGather = 1.42f, kLock = 1.88f;
constexpr float kLeave = 2.76f;
constexpr V2 kMid{ 1265, 1080 }, kGearL{ 887, 796 }, kGearR{ 1718, 555 }, kArmL{ 920, 1130 }, kArmR{ 1825, 985 }, kHook{ 1360, 760 }, kEye{ 1055, 1208 };
constexpr V2 kClawL[] = { { 487, 1850 }, { 652, 1945 }, { 720, 1882 }, { 856, 1755 } }, kClawR[] = { { 2248, 1628 }, { 2316, 1566 }, { 2092, 1532 } };
constexpr Tint kWhite{ 1, 1, 1 }, kEmber{ 1.0f, 0.45f, 0.14f }, kViolet{ 0.46f, 0.30f, 1.0f }, kPale{ 0.88f, 0.84f, 1.0f }, kEyeRed{ 1.0f, 0.26f, 0.12f };
constexpr Tint kDusk{ 0.22f, 0.06f, 0.055f }, kNight{ 0.12f, 0.09f, 0.24f }, kVoid{ 0.014f, 0.007f, 0.014f };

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
        o.x += push * (o.x < 1265.0f ? -1.0f : 1.0f);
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
V2 mixv(V2 a, V2 b, float k) { return { mix(a.x, b.x, k), mix(a.y, b.y, k) }; }
// Its tail as it hangs in the painting, from the hip to the tip, and how thick it is there.
constexpr V2 kTail[] = { { 1850, 1415 }, { 1925, 1507 }, { 2005, 1570 }, { 2085, 1645 }, { 2144, 1710 }, { 2150, 1780 }, { 2115, 1855 }, { 2065, 1898 }, { 1995, 1960 }, { 1920, 1985 },
                         { 1830, 2020 }, { 1770, 2040 }, { 1710, 2065 }, { 1620, 2105 }, { 1530, 2155 }, { 1460, 2205 }, { 1410, 2245 }, { 1350, 2320 }, { 1320, 2370 }, { 1303, 2415 } };
constexpr float kThick[] = { 157, 127, 114, 113, 109, 97, 87, 72, 66, 60, 56, 53, 49, 45, 43, 43, 41, 35, 24, 5 };
constexpr int kJoints = (int)std::size(kTail);
float Thick(float k) { const float at = cl(k) * (kJoints - 1); const int i = std::min((int)at, kJoints - 2); return mix(kThick[i], kThick[i + 1], at - i); }

// The way of a bolt: the middle of each stretch is pushed aside, then the middles of the halves, less each time, so it has
// a few great bends and many small kinks. n is a power of two, plus one.
void Way(V2* v, int n, V2 a, V2 b, float rough, int seed) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    v[0] = a; v[n - 1] = b;
    float push = rough;
    for (int step = n - 1; step > 1; step /= 2, push *= 0.57f)
        for (int i = step / 2; i < n; i += step) {
            const V2 p = v[i - step / 2], q = v[i + step / 2];
            const float o = (rnd(seed, i) - 0.5f) * 2.0f * push, l = (rnd(seed + 1, i) - 0.5f) * 0.9f * push;
            v[i] = { (p.x + q.x) * 0.5f - dy * o + dx * l, (p.y + q.y) * 0.5f + dx * o + dy * l };
        }
}
// One arm of it: a wide soft glow, violet inside that, a white core; thick where it starts and nothing at its end.
template <int N>
void Arm(const Pen& p, const V2* v, float wide, float grown, float alpha) {
    const int n = std::clamp((int)(grown * (N - 1)) + 1, 5, N);
    const auto thin = [](float k) { return std::pow(1.0f - k, 0.75f); };
    // the glow: soft round lights that melt into each other along the great bends, so nothing folds at a corner
    const int kG = N > 40 ? 15 : 8;
    float run = 0;
    for (int i = 1; i < n; ++i) run += std::hypot(v[i].x - v[i - 1].x, v[i].y - v[i - 1].y);
    // while it is still short the lights stand close: then they are smaller and weaker, and always weaker where several bolts start
    const float young = sm(0.15f, 1.0f, grown);
    wide *= 0.45f + 0.55f * young;
    for (int i = 0; i < kG; ++i) {
        const float k = (i + 0.5f) / kG, z = std::max(wide * (0.8f + 2.6f * thin(k)), 0.75f * run / kG), e = sm(1.05f, 0.55f, k) * young * cl(run / kG / (0.45f * z)) * (0.55f + 0.45f * sm(0.0f, 0.28f, k));
        const V2 o = v[std::min((int)(k * (n - 1)), n - 1)];
        p.sprite(pRound, o, z * 1.5f, z * 1.5f, 0, kViolet, 0.17f * alpha * e); p.sprite(pRound, o, z * 0.62f, z * 0.62f, 0, { 0.56f, 0.40f, 1.0f }, 0.22f * alpha * e);
    }
    // where it is thick its smallest kinks are rounded off
    V2 c[N];
    for (int i = 0; i < n; ++i) {
        const V2 a = v[std::max(i - 1, 0)], b = v[std::min(i + 1, n - 1)];
        const float m = i == 0 || i == n - 1 ? 0.0f : 0.66f * cl(wide / 60.0f) * sm(0.75f, 0.35f, i / (n - 1.0f));
        c[i] = { mix(v[i].x, (a.x + b.x) * 0.5f, m), mix(v[i].y, (a.y + b.y) * 0.5f, m) };
    }
    Strip(p, pTrail, c, n, 0.80f * alpha, [&](float k, float& w, float&) { w = wide * 1.55f * thin(k); return Tint{ 0.66f, 0.53f, 1.0f }; });
    Strip(p, pTrail, c, n, alpha, [&](float k, float& w, float&) { w = wide * thin(k); return Tint{ 0.97f, 0.95f, 1.0f }; });
}
// A whole bolt with `forks` branches; another `seed` is another shape.
void Bolt(const Pen& p, V2 a, V2 b, float wide, int seed, int forks, float grown, float alpha) {
    if (alpha <= 0.01f || grown <= 0.02f) return;
    constexpr int kN = 65, kF = 33;
    V2 v[kN], f[kF];
    Way(v, kN, a, b, 0.20f, seed);
    const float len = std::hypot(b.x - a.x, b.y - a.y), dir = std::atan2(b.y - a.y, b.x - a.x);
    for (int i = 0; i < forks; ++i) {
        const float k = 0.16f + (i + 0.8f * rnd(seed + 5, i)) * 0.62f / forks, side = (i + (int)(rnd(seed + 6, 0) * 2.0f)) & 1 ? 1.0f : -1.0f;
        if (grown < k) continue;
        const float t = dir + side * deg(24.0f + 26.0f * rnd(seed + 7, i)), far = len * (0.26f + 0.24f * rnd(seed + 8, i)) * (1.15f - 0.6f * k);
        const V2 o = v[(int)(k * (kN - 1))];
        Way(f, kF, o, { o.x + std::cos(t) * far, o.y + std::sin(t) * far }, 0.22f, seed + 40 + i * 9);
        Arm<kF>(p, f, wide * 0.55f * std::pow(1.0f - k, 0.75f), cl((grown - k) / (1.0f - k) * 1.4f), 0.85f * alpha);
    }
    Arm<kN>(p, v, wide, grown, alpha);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kLock, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.88f, 1.0f, out)), black = sm(0.42f, 0.80f, out), live = 1.0f - black, sunk = 1.0f - sm(0.08f, 0.62f, out);
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 6.5f), over = sm(-0.01f, 0.05f, hit), blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.0f);
    const float gather = sm(kGather, kLock - 0.06f, t) * (1.0f - over), fling = sm(-0.09f, 0.04f, hit), ring = after > 0.0f ? std::exp(-after * 4.5f) * std::sin(after * 17.0f) : 0.0f;
    // the wings: each notch lands hard and rings a little
    float open = 0.0f, jolt = 0.0f;
    for (const float s : kStep) {
        const float x = t - s;
        open += sm(-0.045f, 0.015f, x) / 3.0f;
        if (x > 0.0f) { open += 0.035f * std::exp(-x * 17.0f) * std::cos(x * 60.0f); jolt = std::max(jolt, std::exp(-x * 15.0f)); }
    }
    const float slow = std::sin(t * 3.0f);
    const float in = (1.0f - open) + 0.34f * gather - 0.05f * fling - 0.05f * ring - 0.012f * slow * over;

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float shake = 34.0f * flash * flash + 10.0f * jolt + 6.0f * gather * gather;
    p.size = 0.226f + 0.034f * sm(0.0f, 0.9f, t) + 0.086f * cl(open) + 0.020f * sm(1.1f, 1.8f, t) - 0.035f * gather + 0.026f * fling - 0.017f * sm(0.0f, 0.8f, hit) - 0.02f * out;
    p.midx = kMid.x - 8.0f - shake * std::sin(t * 83.0f); p.midy = kMid.y - 5.0f - shake * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.525f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - p.ox / (p.size * p.u), wideR = p.midx + (ds.x - p.ox) / (p.size * p.u), far_ = 0.41f / p.size;
    const float bob = 22.0f * std::sin(t * 2.2f) + 60.0f * gather - 40.0f * fling * std::exp(-after * 3.0f), tilt = deg(5.0f) * (1.0f - cl(open)) + deg(4.0f) * gather - deg(3.0f) * ring + deg(0.9f) * std::sin(t * 1.5f);
    const auto placed = [&](V2 v) { v = Turn(v, kMid, tilt); return V2{ v.x, v.y + bob }; };

    // ---- the dusk behind it
    const float storm = (0.46f * sm(0.05f, 0.4f, t) + 0.18f * cl(open) + 0.30f * over) * live;
    Air(p, pRound, { 1250, 1150 }, 2500 * far_, 1650 * far_, mix({ 0.10f, 0.035f, 0.05f }, { 0.21f, 0.085f, 0.09f }, over), 0.95f * cl(storm * 1.4f));
    Air(p, pRound, placed({ 1330, 950 }), 1350, 1150, mix({ 0.50f, 0.17f, 0.09f }, { 0.42f, 0.24f, 0.62f }, 0.6f * gather + 0.55f * over), (0.24f + 0.10f * cl(open) + 0.12f * gather + 0.14f * over + 0.3f * flash) * sm(0.1f, 0.5f, t) * sunk);
    Haze(p, 5, 9, t * 0.9f, wideL + 350, wideR - 300, 1300 * far_, ceil_ + 120, 1500 * far_, 540 * far_, 2.9f, kDusk, kNight, 0.75f * storm, 600.0f * (blast + 0.4f * jolt), true);
    if (over > 0.0f) p.sprite(pRays, placed({ 1300, 1000 }), 2300 + 700 * flash, 2300 + 700 * flash, 0.05f * t, { 0.42f, 0.30f, 0.80f }, (0.12f + 0.50f * flash) * over * sunk);

    // ---- light on it: brass out of the dark, violet from its claws
    const float seen = 0.16f + 0.12f * sm(0.1f, 0.6f, t) + 0.48f * cl(open) - 0.16f * gather + 0.40f * over, him = 1.0f - sm(0.50f, 0.82f, out);
    const float turnL = deg(-16.0f) * (1.0f - cl(open)) - deg(12.0f) * gather + deg(34.0f) * fling + deg(4.0f) * ring + deg(2.0f) * std::sin(t * 2.7f), turnR = deg(20.0f) * (1.0f - cl(open)) + deg(12.0f) * gather - deg(30.0f) * fling - deg(4.0f) * ring - deg(2.0f) * std::sin(t * 2.7f + 0.8f);
    const auto armL = [&](V2 v) { return placed(Turn(v, kArmL, turnL)); };
    const auto armR = [&](V2 v) { return placed(Turn(v, kArmR, turnR)); };
    const V2 palmL = armL({ 690, 1650 }), palmR = armR({ 2110, 1350 });
    const float charge = (0.85f * gather + 0.40f * over * sunk + 0.55f * flash) * (0.80f + 0.20f * std::sin(t * 53.0f) * std::sin(t * 31.0f));
    // two strikes, each about a third of a second: a new shape every two or three frames, never equally bright
    const int beat = (int)std::floor(t * 21.0f), which = hit < 0.50f ? 0 : 1;
    const float since = which ? hit - 0.54f : hit, flick = 0.50f + 0.50f * rnd(77, beat), strike = since > -0.02f ? (1.0f - sm(0.33f, 0.43f, since)) * (since < 0.06f ? 1.0f : flick) * (which ? 0.85f : 1.0f) * sunk : 0.0f;
    const auto shade = [&](V2 v) {
        const float d = std::min(std::hypot(v.x - palmL.x, v.y - palmL.y), std::hypot(v.x - palmR.x, v.y - palmR.y)), g = charge * std::exp(-d / 330.0f) * 0.55f + 0.30f * flash, near_ = strike * std::exp(-d / 620.0f), k = seen * (1.0f - 0.8f * sm(0.0f, 0.55f, out)) * (1.0f - 0.30f * strike);
        return Tint{ cl((k + 0.55f * g + 0.42f * near_) * live), cl((k * (1.0f - 0.10f * strike) + 0.46f * g + 0.34f * near_) * live), cl((k + g + 0.75f * near_ + 0.10f * strike) * live) };
    };

    // ---- the storm: great banks of cloud that wheel round it, faster and closer while it draws them in, then thrown wide
    const float power = (0.34f * sm(0.10f, 0.7f, t) + 0.16f * cl(open) + 0.26f * gather + 0.36f * over) * live * sunk;
    {
        const float spin = 0.9f * t + 2.6f * gather * gather + 2.0f * over + 0.5f * after, reach = far_ * (1.0f - 0.22f * gather + 0.30f * blast);
        const V2 eye_ = placed({ 1300, 1000 });
        for (int ring_ = 2; ring_ >= 0; --ring_) for (int i = 0; i < 11; ++i) {
            const int n = ring_ * 20 + i;
            const float k = rnd(21, n), a = spin * (1.35f - 0.28f * ring_) + 2 * kPi * (i + 0.6f * rnd(22, n)) / 11, rad = (760.0f + 520.0f * ring_ + 220.0f * rnd(23, n)) * reach;
            const V2 o{ eye_.x + std::cos(a) * rad, eye_.y + 0.60f * std::sin(a) * rad };
            const float w = (520.0f + 260.0f * k) * far_, lit_ = std::pow(rnd(25, (int)std::floor(t * 9.0f) * 40 + n), 6.0f) * (gather + 0.8f * over);      // it flares from inside
            const Tint c = mix(mix(Tint{ 0.05f, 0.03f, 0.13f }, Tint{ 0.56f, 0.40f, 1.0f }, k * k * (3.0f - 2.0f * k)), { 0.74f, 0.64f, 1.0f }, 0.8f * lit_);
            p.sprite(pMist0 + n % 3, o, w * 1.35f, w * 0.62f, std::atan2(0.60f * std::cos(a), -std::sin(a)), c, power * (0.72f + 0.28f * lit_) * p.inside(o, true));
        }
        p.sprite(pRound, eye_, 1250 * reach, 1000 * reach, 0, { 0.34f, 0.20f, 0.80f }, 0.30f * power);
    }
    // what it cannot hold pours up round it from the ground
    const float pour = (0.30f * gather + 0.85f * over * (0.75f + 0.25f * std::exp(-after * 2.0f))) * live * sunk;
    const auto rising = [&](int seed, int count, float x0, float x1, float al) {
        for (int i = 0; i < count && pour > 0.01f; ++i) {
            const float life = 0.75f + 0.5f * rnd(seed, i), ph = t / life + rnd(seed + 1, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i;
            const float k = rnd(seed + 2, n), x = mix(x0, x1, (i + rnd(seed + 3, n)) / count);
            const V2 o{ x + (x - 1265.0f) * 0.25f * f + 70.0f * std::sin(t * 4.0f + i), mix(ground + 200.0f, 300.0f, f * (0.75f + 0.35f * k)) };
            p.sprite(pMist0 + n % 3, o, 330.0f + 220.0f * f, 560.0f + 260.0f * k, deg(12.0f) * (k - 0.5f), mix(kViolet, { 0.78f, 0.70f, 1.0f }, 0.5f * k), al * pour * std::sin(kPi * f) * p.inside(o, true));
        }
    };
    rising(151, 15, 250, 2300, 0.42f);

    // ---- cloud driven out by the lock on all sides, lit from within while it is fresh
    if (hit > 0.0f && hit < 0.75f) for (int i = 0; i < 26; ++i) {
        const float a = 2 * kPi * (i + 0.7f * rnd(131, i)) / 26, k = rnd(132, i), far = 2500.0f * (0.55f + 0.45f * k) * (1.0f - std::exp(-hit * (5.0f + 2.0f * k))) + 200.0f, w = (420.0f + 330.0f * k) * (0.7f + 1.5f * hit), hot = std::exp(-hit * 8.0f);
        const V2 c = placed({ 1300, 1100 }), o{ c.x + std::cos(a) * far, c.y + 0.66f * std::sin(a) * far - 150.0f * hit };
        p.sprite(pMist0 + i % 3, o, w * 1.5f, w * 0.8f, a, mix(mix(Tint{ 0.24f, 0.14f, 0.50f }, Tint{ 0.40f, 0.14f, 0.16f }, k), { 0.82f, 0.76f, 1.0f }, hot), (0.34f + 0.24f * hot) * sm(0.0f, 0.04f, hit) * (1.0f - sm(0.22f, 0.75f, hit)) * live * p.inside(o, true));
    }

    // the light of the strike behind it: the wings' edges stand against it
    if (strike > 0.01f) for (const V2 o : { palmL, palmR }) p.sprite(pRound, o, 1500, 1250, 0, { 0.40f, 0.26f, 0.95f }, 0.55f * strike * live);

    // ---- the wings. The right one is the same as the left, seen the other way round, nearer and raised
    const auto wing = [&](bool right) {
        p.part(pWing, 26, 26, kWhite, him, [&](V2& v, float&, Tint& c) {
            const float r = std::hypot(v.x - kGearL.x, v.y - kGearL.y), far = sm(150.0f, 900.0f, r);
            V2 q{ (v.x - kGearL.x) * (1.0f - 0.58f * in), (v.y - kGearL.y) * (1.0f - 0.10f * in) };
            q = Turn(q, { 0, 0 }, deg(-14.0f) * in + deg(3.5f) * slow * over * (0.4f + 0.6f * far) - deg(7.0f) * ring * far - 0.10f * jolt * far);
            if (right) { q = Turn({ -q.x * 1.17f, q.y * 1.17f }, { 0, 0 }, deg(-37.0f + 26.0f * in)); v = placed({ kGearR.x + q.x, kGearR.y + q.y }); }
            else v = placed({ kGearL.x + q.x, kGearL.y + q.y });
            c = shade(v);
        });
    };
    wing(true); wing(false);
    p.part(pHooks, 6, 6, kWhite, him, [&](V2& v, float&, Tint& c) { v = placed(Turn(v, kHook, deg(5.0f) * std::sin(t * 3.7f) - deg(10.0f) * gather + deg(9.0f) * ring)); c = shade(v); });

    // ---- its tail
    {
        constexpr int kN = 40;
        V2 v[kN], o = kTail[0];
        float a0 = 0;
        for (int i = 0; i < kN; ++i) {
            const float k = i / (kN - 1.0f), at = k * (kJoints - 1);
            const int j = std::min((int)at, kJoints - 2);
            const V2 d{ kTail[j + 1].x - kTail[j].x, kTail[j + 1].y - kTail[j].y };
            const float sway = k * (0.22f * std::sin(t * 3.0f - k * 3.4f) + 0.55f * (1.0f - cl(open)) + 0.38f * gather - 0.62f * fling * std::exp(-after * 1.6f) - 0.30f * ring);
            a0 = std::atan2(d.y, d.x) + sway;
            v[i] = placed(o);
            const float step = std::hypot(d.x, d.y) * (kJoints - 1.0f) / (kN - 1.0f);
            o = { o.x + std::cos(a0) * step, o.y + std::sin(a0) * step };
        }
        Strip(p, pTail, v, kN, him, [&](float k, float& w, float&) { w = Thick(k); return shade(v[std::min((int)(k * (kN - 1) + 0.5f), kN - 1)]); }, false);
    }

    // ---- what it holds in its claws: a ball of storm that swells until the strike
    const float held = (0.18f * sm(kStep[2], kGather, t) + 0.82f * gather + over * (0.42f + 0.58f * strike)) * live * sunk, swell = 0.45f + 0.55f * gather + 0.20f * over + 0.5f * flash;
    if (held > 0.01f) for (const V2 o : { palmL, palmR }) {
        p.sprite(pRound, o, 760 * swell, 760 * swell, 0, kViolet, 0.42f * held);
        for (int i = 0; i < 5; ++i) p.sprite(pMist0 + i % 3, o, (470.0f - 40.0f * i) * swell, (250.0f + 20.0f * i) * swell, t * (5.0f + 1.6f * i) * (i & 1 ? 1.0f : -1.0f) + i * 1.3f, mix(kViolet, { 0.80f, 0.72f, 1.0f }, 0.2f * i), 0.62f * held);
        p.sprite(pRound, o, 250 * swell, 250 * swell, 0, { 0.72f, 0.60f, 1.0f }, 0.62f * held);
    }

    // ---- itself
    p.part(pArmL, 8, 12, kWhite, him, [&](V2& v, float&, Tint& c) { v = armL(v); c = shade(v); });
    p.part(pBlade, 2, 2, kWhite, him, [&](V2& v, float&, Tint& c) { v = armR(v); c = shade(v); });      // the root of the blade under its elbow
    p.part(pBody, 20, 26, kWhite, him, [&](V2& v, float&, Tint& c) { v = placed(v); c = shade(v); });
    p.part(pArmR, 8, 12, kWhite, him, [&](V2& v, float&, Tint& c) { v = armR(v); c = shade(v); });

    // ---- its own lights: they burn before the rest is seen, and after
    const float wake = sm(0.12f, 0.55f, t) * (0.62f + 0.38f * cl(open)) * (0.90f + 0.10f * std::sin(t * 9.0f)), runes = cl(wake + 0.3f * gather) * (1.0f - sm(0.30f, 0.72f, out)), stare = cl(wake * 1.1f + 0.3f * gather) * (1.0f - sm(0.82f, 0.99f, out));
    p.part(pLights, 2, 2, kWhite, 0.95f * runes, [&](V2& v, float&, Tint&) { v = placed(v); });
    p.part(pLightsR, 2, 2, kWhite, 0.95f * runes, [&](V2& v, float&, Tint&) { v = armR(v); });
    struct Lamp { V2 o; float r; Tint c; };
    constexpr Tint kLamp{ 1.0f, 0.70f, 0.16f }, kRune{ 0.24f, 0.80f, 0.95f };
    for (const Lamp& l : { Lamp{ kGearL, 105, kLamp }, Lamp{ kGearR, 105, kLamp }, Lamp{ { 1413, 1128 }, 130, kLamp }, Lamp{ { 1745, 1338 }, 110, kLamp }, Lamp{ { 1380, 1060 }, 210, kRune }, Lamp{ { 1595, 870 }, 160, kRune }, Lamp{ { 1945, 1930 }, 170, kRune } })
        p.sprite(pRound, placed(l.o), l.r, l.r, 0, l.c, 0.26f * runes);
    p.sprite(pRound, armR({ 1980, 1040 }), 230, 270, 0, kRune, 0.26f * runes);
    const V2 eye = placed(kEye);
    p.sprite(pRound, eye, 170, 120, tilt, kEyeRed, 0.62f * stare);
    p.sprite(pRound, eye, 46, 34, tilt, { 1.0f, 0.86f, 0.74f }, 0.95f * stare);

    if (held > 0.01f) for (const V2 o : { palmL, palmR }) p.sprite(pRound, o, 105 * swell, 105 * swell, 0, { 0.96f, 0.93f, 1.0f }, 0.80f * held * (0.8f + 0.2f * std::sin(t * 47.0f)));

    // ---- lightning: it crawls over the claws and up the arms, then strikes
    const float crawl = (sm(kGather - 0.05f, kGather + 0.25f, t) * (1.0f - over) + 0.75f * over * std::exp(-after * 1.3f)) * live * (1.0f - sm(0.0f, 0.5f, out));
    if (crawl > 0.01f) {
        p.sprite(pRound, palmL, 430, 430, 0, kViolet, 0.26f * charge * live); p.sprite(pRound, palmR, 430, 430, 0, kViolet, 0.26f * charge * live);
        const V2 upL = armL({ 850, 1250 }), upR = armR({ 1960, 960 });
        const auto arc = [&](V2 a, V2 b, int seed) { const float on = rnd(seed, beat); if (on > 0.35f) Bolt(p, a, b, 26.0f, seed + beat * 13, 1, 1.0f, crawl * (0.45f + 0.55f * on)); };
        for (int i = 0; i < 4; ++i) arc(armL(kClawL[i]), mixv(palmL, upL, 0.25f * i + 0.2f), 100 + i * 11);
        for (int i = 0; i < 3; ++i) arc(armR(kClawR[i]), mixv(palmR, upR, 0.3f * i + 0.2f), 200 + i * 11);
    }
    if (strike > 0.02f) {
        const float grown = sm(0.012f, 0.070f, since), w = 1.0f / (p.size * p.u);
        const auto to = [&](float x, float y, int seed) { return V2{ p.midx + (x + 0.10f * (rnd(seed, beat) - 0.5f)) * ds.y * w, p.midy + (y + 0.12f * (rnd(seed + 1, beat) - 0.5f)) * ds.y * w }; };
        struct Way_ { int claw; float x, y, wide; };
        // the first goes out and down to both sides, the second up into the storm
        constexpr Way_ kUpL[] = { { 0, -0.84f, -0.26f, 116 }, { 2, -0.62f, 0.44f, 80 }, { 1, -0.84f, 0.16f, 74 } }, kUpR[] = { { 0, 0.84f, -0.04f, 116 }, { 2, 0.56f, 0.45f, 80 }, { 1, 0.80f, 0.34f, 74 } };
        constexpr Way_ kLeft[] = { { 0, -0.82f, 0.36f, 116 }, { 2, -0.46f, 0.47f, 74 }, { 1, -0.80f, -0.10f, 84 } }, kRight[] = { { 0, 0.80f, 0.42f, 116 }, { 2, 0.36f, 0.47f, 74 }, { 1, 0.84f, -0.12f, 84 } };
        for (int i = 0; i < 3; ++i) {
            // the great one always burns, the lesser two come and go
            const float l = i ? (rnd(310 + i, beat) > 0.28f ? 1.0f : 0.0f) : 1.0f, q = i ? (rnd(410 + i, beat) > 0.28f ? 1.0f : 0.0f) : 1.0f;
            const Way_ &a = which ? kUpL[i] : kLeft[i], &b = which ? kUpR[i] : kRight[i];
            Bolt(p, armL(kClawL[a.claw]), to(a.x, a.y, 320 + i * 3), a.wide, 500 + i * 97 + beat * 31, i ? 2 : 3, grown, l * strike * live);
            Bolt(p, armR(kClawR[b.claw]), to(b.x, b.y, 420 + i * 3), b.wide, 900 + i * 97 + beat * 31, i ? 2 : 3, grown, q * strike * live);
        }
        for (const V2 o : { palmL, palmR }) { p.sprite(pRound, o, 560, 500, 0, kViolet, 0.20f * strike * grown * live); }
        p.sprite(pRound, placed({ 1300, 1100 }), 2900, 2200, 0, kViolet, 0.42f * flash * flash * live);
    }

    // ---- embers: a few that drift, and those the lock shakes off
    for (int i = 0; i < 30 && over > 0.0f; ++i) {
        const float a = rnd(61, i) * 2 * kPi, far = 600.0f + 1700.0f * rnd(62, i), x = after, k = 1.0f - std::exp(-x * 7.0f), z = 17.0f * (0.5f + rnd(64, i));
        const V2 c = placed({ 1300, 1050 }), o{ c.x + std::cos(a) * far * k, c.y + std::sin(a) * far * k + 300.0f * x * x };
        p.sprite(pRound, o, z, z, 0, i % 3 ? kEmber : kPale, 0.80f * (1.0f - sm(0.45f, 1.05f, x)) * live * p.inside(o, true));
    }
    for (int i = 0; i < 16; ++i) {
        const float life = 1.7f + 1.2f * rnd(72, i), f = std::fmod(t / life + rnd(71, i), 1.0f), z = (5.0f + 6.0f * rnd(73, i)) / (0.25f + p.size);
        const V2 o{ mix(wideL + 300, wideR - 300, rnd(74, i)) + 120.0f * std::sin(t * 1.4f + i), mix(ground, ceil_ + 300, f * (0.6f + 0.4f * rnd(75, i))) };
        p.sprite(pRound, o, z, z, 0, kEmber, 0.55f * std::sin(kPi * f) * sm(0.1f, 0.5f, t) * live * p.inside(o, true));
    }

    // ---- mist: deep along the ground, violet and ash red, thrown aside by the lock, and over all of it at the end
    rising(161, 6, 500, 2050, 0.20f);
    const float low = 0.50f + 0.20f * cl(open) + 0.28f * over;
    Haze(p, 31, 10, t, wideL, wideR, ground + 30, ground - 520 * far_, 1600 * far_, 430 * far_, 2.5f, { 0.62f * low, 0.24f * low, 0.24f * low }, { 0.40f * low, 0.29f * low, 0.80f * low }, 0.72f * sm(0.0f, 0.3f, t) * live, 700.0f * (blast + 0.4f * jolt));
    const float close = sm(0.04f, 0.56f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 300, wideR - 300, ground - 150, ceil_ + 400, 1700, 700, 1.6f, { 0.16f, 0.045f, 0.04f }, { 0.07f, 0.05f, 0.13f }, 0.72f * close * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::tetraannexed
