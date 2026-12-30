// ui/signature_andrometeor.cpp: Andrometeor, Full Ordinal Link. Two enemies in a red dusk after the battle. The dark winged
// one dives in from the top right, Andrometeor from the bottom left, their blades flying after them. They run into each
// other almost at once, hard, in the painting's pose; the blades are flung out round them. Then neither gives way: locked,
// they grind and tremble, the sword bends, sparks run off it, and a second blow goes through both. So until the dark.
#include "signature_andrometeor.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::andrometeor {
namespace {
using namespace pen;
#include "andrometeor_parts.inc"

constexpr float kCharge = 0.36f, kClash = 0.64f;       // each has seen the other; they run into each other
constexpr float kSurge = 1.82f;                        // he throws his whole weight in
constexpr float kLeave = 2.80f;
constexpr V2 kMid{ 850, 800 }, kHim{ 790, 810 }, kHer{ 1080, 560 }, kHilt{ 792, 578 }, kPoint{ 1251, 852 }, kBite{ 922, 654 };
constexpr Tint kWhite{ 1, 1, 1 }, kRed{ 0.92f, 0.13f, 0.12f }, kEmber{ 1.0f, 0.46f, 0.14f }, kHot{ 1.0f, 0.90f, 0.74f }, kSteel{ 0.34f, 0.46f, 0.86f };
constexpr Tint kDusk{ 0.25f, 0.045f, 0.06f }, kViolet{ 0.13f, 0.09f, 0.21f }, kVoid{ 0.016f, 0.006f, 0.012f };

// Where a blade belongs: its hilt and its point round the two, and whether it hangs before or behind them.
struct Place { int id; V2 hilt, point; bool front; };
constexpr Place kPlace[] = {
    { pSa, { 184, 1572 }, { 882, 977 }, true },   { pSb, { 1088, 1872 }, { 1220, 918 }, true },  { pFa, { 1642, 722 }, { 987, 1278 }, true },
    { pSa, { 295, 2002 }, { 762, 1216 }, false }, { pSa, { -184, 357 }, { 696, 605 }, true },    { pFa, { 1630, 156 }, { 1258, 930 }, true },
    { pFa, { 793, -330 }, { 833, 417 }, false },  { pFa, { 1410, -330 }, { 1100, 330 }, false }, { pSb, { 1465, 1440 }, { 1298, 886 }, false },
    { pSb, { 160, 80 }, { 600, 460 }, false },
};
constexpr int kBlades = (int)std::size(kPlace);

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
        o.x += push * (o.x < 820.0f ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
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
// How they hold themselves: each wing turns about its shoulder and is drawn in (`in` 1 = folded close).
struct Pose { float in = 0, left = 0, right = 0, fan = 0, arm = 0, tail = 0; };
V2 Wing(V2 v, V2 o, float w, float a, float in) { return mixv(v, Turn({ o.x + (v.x - o.x) * (1.0f - in), o.y + (v.y - o.y) * (1.0f - 0.25f * in) }, o, a), w); }
V2 BentHim(V2 v, const Pose& b) {
    if (v.x < 520.0f && v.y > 560.0f) v = Wing(v, { 500, 740 }, sm(520.0f, 330.0f, v.x) * sm(560.0f, 690.0f, v.y), b.left, 0.40f * b.in);
    else if (v.x > 1180.0f && v.y > 700.0f && v.y < 1140.0f) v = Wing(v, { 1190, 760 }, sm(1180.0f, 1380.0f, v.x) * sm(700.0f, 830.0f, v.y), b.right, 0.40f * b.in);
    if (v.y > 1040.0f && v.x > 1085.0f) v = Wing(v, { 1000, 1410 }, sm(1085.0f, 1165.0f, v.x) * sm(1040.0f, 1085.0f, v.y), b.tail, 0.0f);
    return v;
}
V2 BentHer(V2 v, const Pose& b) {
    if (v.y < 505.0f && v.x < 805.0f) v = Wing(v, { 830, 560 }, sm(805.0f, 700.0f, v.x) * sm(505.0f, 420.0f, v.y), b.fan, 0.20f * b.in);
    else if (v.y < 500.0f && v.x > 1180.0f) v = Wing(v, { 1150, 390 }, sm(1180.0f, 1480.0f, v.x) * sm(500.0f, 430.0f, v.y), b.arm, 0.0f);
    return v;
}
// Where one of them is: a move away from the painted place, how large (1 = the painting), how far turned.
struct Body {
    V2 o, off; float s, a;
    V2 operator()(V2 v) const { v = Turn({ o.x + (v.x - o.x) * s, o.y + (v.y - o.y) * s }, o, a); return { v.x + off.x, v.y + off.y }; }
};
// The way in: far off in their corner, a wide swoop until they face each other, then the charge.
Body Flight(float t, bool his) {
    const float f = cl((t + 0.10f) / (kCharge + 0.10f)), k = 1.0f - std::pow(1.0f - f, 1.7f), d = std::pow(cl((t - kCharge) / (kClash - kCharge)), 3.0f), back = std::sin(kPi * cl((t - kCharge + 0.12f) / 0.24f));
    const V2 a = his ? V2{ -1260, 520 } : V2{ 1200, -470 }, m = his ? V2{ -900, 640 } : V2{ 960, -600 }, z = his ? V2{ -690, 270 } : V2{ 600, -270 };
    V2 q = mixv(mixv(a, m, k), mixv(m, z, k), k);
    q.x += (his ? -70.0f : 70.0f) * back; q.y += (his ? 40.0f : -40.0f) * back + 18.0f * std::sin(t * 6.0f + (his ? 0.0f : 2.0f));
    const float lean = his ? deg(24.0f) : deg(-30.0f);
    return { his ? kHim : kHer, { q.x * (1.0f - d), q.y * (1.0f - d) }, mix(mix(0.24f, 0.72f, k), 1.0f, d), lean * (1.0f - 0.45f * back) * (1.0f - d * d) };
}
// Who has the upper hand: 1 he, -1 she.
float Upper(float t) { return sm(0.95f, 1.15f, t) - 1.9f * sm(1.32f, 1.52f, t) + 1.9f * sm(kSurge - 0.05f, kSurge + 0.07f, t) - 0.8f * sm(2.20f, 2.55f, t); }

// A blade from its hilt to its point; `fa`, `fb`: how near each end is to us (1 = in the painting's plane).
template <class F>
void Blade(const Pen& p, int id, V2 a, float fa, V2 b, float fb, float alpha, F&& shade) {
    const float *m = kPart[id], x0 = m[4], len = m[2] * m[6], d = std::max(std::hypot(b.x - a.x, b.y - a.y), 0.001f);
    const V2 n{ -(b.y - a.y) / d, (b.x - a.x) / d };
    p.part(id, 9, 1, kWhite, alpha, [&](V2& v, float&, Tint& c) {
        const float k = (v.x - x0) / len, f = mix(fa, fb, k), y = v.y * f;
        v = { mix(a.x, b.x, k) + n.x * y, mix(a.y, b.y, k) + n.y * y };
        c = shade(v, f);
    });
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kClash, after = std::max(hit, 0.0f), second = std::max(t - kSurge, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.12f, t) * (1.0f - sm(0.86f, 1.0f, out)), black = sm(0.40f, 0.78f, out), live = 1.0f - black, sunk = 1.0f - sm(0.08f, 0.62f, out);
    const float over = sm(-0.01f, 0.04f, hit), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 6.0f), flash2 = t < kSurge ? 0.0f : std::exp(-second * 7.0f);
    const float blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.4f) + 0.7f * sm(-0.02f, 0.05f, t - kSurge) * std::exp(-second * 3.0f), rush = sm(kCharge, kClash, t) * (1.0f - over);
    const float upper = Upper(t), strain = cl(std::fabs(Upper(t + 0.02f) - Upper(t - 0.02f)) * 4.0f);      // how hard they push just now
    const float tense = over * sm(0.9f, kSurge, t) * (1.0f - 0.5f * sm(kSurge, kSurge + 0.4f, t));      // it builds up to the second blow
    const float grip = over * (1.0f - sm(0.2f, 0.8f, out)), kick = after > 0.0f ? std::exp(-after * 5.0f) * std::sin(after * 17.0f) : 0.0f, kick2 = second > 0.0f ? std::exp(-second * 6.0f) * std::sin(second * 19.0f) : 0.0f;
    const float beat = std::sin(t * 12.5f) * (1.0f - 0.55f * over), beat2 = std::sin(t * 11.0f + 1.7f) * (1.0f - 0.55f * over);

    Pose b;
    b.in = 0.75f * rush + 0.12f * (1.0f - over);
    b.left = deg(11.0f) * beat - deg(16.0f) * rush + deg(15.0f) * kick + deg(9.0f) * kick2 + deg(2.0f) * upper * over;
    b.right = -deg(11.0f) * beat + deg(16.0f) * rush - deg(15.0f) * kick - deg(9.0f) * kick2 - deg(2.0f) * upper * over;
    b.fan = deg(8.0f) * beat2 + deg(9.0f) * rush - deg(12.0f) * kick - deg(8.0f) * kick2 + deg(2.0f) * upper * over;
    b.arm = -deg(8.0f) * beat2 + deg(6.0f) * rush - deg(9.0f) * kick - deg(7.0f) * kick2 - deg(2.0f) * upper * over;
    b.tail = deg(9.0f) * std::sin(t * 5.0f) - deg(14.0f) * kick - deg(9.0f) * kick2 - deg(2.0f) * upper * over;

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float shake = 52.0f * flash * flash + 24.0f * flash2 * flash2 + 1.6f * grip * (0.3f + strain + 0.6f * tense) + 5.0f * rush * rush;
    p.size = 0.540f + 0.050f * sm(0.0f, kCharge, t) - 0.020f * sm(kCharge - 0.1f, kCharge + 0.1f, t) + 0.215f * sm(-0.07f, 0.02f, hit) - 0.105f * sm(0.02f, 0.26f, hit) + 0.018f * sm(0.3f, 1.4f, hit) + 0.030f * flash2 + 0.03f * out;
    p.midx = kMid.x - shake * std::sin(t * 83.0f); p.midy = kMid.y - shake * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.525f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - p.ox / (p.size * p.u), wideR = p.midx + (ds.x - p.ox) / (p.size * p.u);

    // ---- the two: apart until the clash, then one knot that is wrenched back and forth
    const float roll = deg(-0.3f) * upper - deg(2.4f) * kick - deg(1.3f) * kick2;
    const auto knot = [&](V2 v) { v = Turn(v, kMid, roll * over); return V2{ v.x + (2.5f * upper + 9.0f * kick2) * over, v.y + (-2.0f * upper - 8.0f * kick2 + 4.0f * std::sin(t * 2.3f)) * over }; };
    const float jar = (2.0f + 2.2f * tense + 2.6f * strain + 9.0f * flash + 5.0f * flash2) * grip, bounce = after > 0.0f ? std::exp(-after * 9.0f) * std::sin(after * 26.0f) : 0.0f;
    Body him = Flight(t, true), her = Flight(t, false);
    if (over > 0.0f) {
        him.off = { -46.0f * bounce + 1.5f * upper + jar * std::sin(t * 171.0f), 26.0f * bounce - 1.0f * upper + jar * std::sin(t * 149.0f + 1.0f) };
        her.off = { 58.0f * bounce + 5.0f * upper - jar * std::sin(t * 163.0f + 0.6f), -34.0f * bounce - 3.5f * upper - jar * std::sin(t * 181.0f + 2.0f) };
        him.a = deg(-0.5f) * upper + deg(3.0f) * bounce; her.a = deg(0.8f) * upper - deg(4.0f) * bounce;
    }
    const V2 bite = knot(mixv(him({ kBite.x + 24.0f * upper, kBite.y + 14.0f * upper }), kBite, 0.4f)), mid = knot(kMid);

    // ---- the dusk behind them; from his side steel and embers, from hers red, and they press against each other too
    const float storm = (0.62f * sm(0.0f, 0.20f, t) + 0.20f * rush + 0.46f * over) * live, edge = mid.x + 90.0f * upper * over;
    Air(p, pRound, { mid.x, 860 }, 2300, 1500, mix({ 0.13f, 0.035f, 0.05f }, { 0.19f, 0.045f, 0.055f }, over), 0.95f * cl(storm * 1.5f));
    const V2 hisC = knot(him(kHim)), herC = knot(her(kHer));
    const float hisK = 0.5f + 0.5f * upper * over, herK = 1.0f - hisK;
    Air(p, pRound, { mix(hisC.x, edge - 560.0f, over), mix(hisC.y, 1000.0f, over) }, mix(620.0f, 1050.0f, over), mix(460.0f, 900.0f, over), mix(kSteel, kEmber, 0.30f), (0.44f * sm(0.0f, 0.20f, t) * (1.0f - 0.4f * over) + 0.16f * hisK * over + 0.2f * flash) * sunk);
    Air(p, pRound, { mix(herC.x, edge + 560.0f, over), mix(herC.y, 460.0f, over) }, mix(620.0f, 1050.0f, over), mix(460.0f, 900.0f, over), { 0.80f, 0.12f, 0.12f }, (0.36f * sm(0.0f, 0.20f, t) * (1.0f - 0.3f * over) + 0.18f * herK * over + 0.2f * flash) * sunk);
    Haze(p, 5, 8, t * 1.1f, wideL + 200, edge + 100, 1300, ceil_ + 200, 900, 360, 2.6f, { 0.20f, 0.24f, 0.44f }, { 0.32f, 0.12f, 0.05f }, 0.92f * storm, 520.0f * blast, true);
    Haze(p, 9, 8, t * 1.1f + 0.4f, edge - 100, wideR - 200, 1200, ceil_ + 80, 900, 360, 2.6f, { 0.58f, 0.10f, 0.09f }, { 0.09f, 0.025f, 0.08f }, 0.92f * storm, 520.0f * blast, true);
    Haze(p, 13, 7, t * 1.3f + 0.7f, wideL + 250, wideR - 250, 1150, ceil_ + 150, 620, 230, 2.0f, { 0.74f, 0.32f, 0.22f }, { 0.05f, 0.02f, 0.05f }, 0.55f * storm, 620.0f * blast, true);
    if (over > 0.0f) p.sprite(pRays, bite, 1500 + 700 * flash + 400 * flash2, 1500 + 700 * flash + 400 * flash2, 0.06f * t, { 0.95f, 0.42f, 0.22f }, (0.10f + 0.60f * flash + 0.45f * flash2 + 0.12f * strain) * over * sunk);

    // ---- the wake each draws behind him: mist that stays where he flew and swells
    if (t < kClash + 0.55f) for (int side = 0; side < 2; ++side) for (int i = 15; i >= 0; --i) {
        const float step = 0.045f;
        const int n = (int)std::floor(t / step) - i;
        const float born = n * step, age = t - born;
        if (born < 0.02f || born > kClash) continue;
        const Body q = Flight(born, side == 0);
        const V2 c = q(q.o), o{ c.x + 90.0f * (rnd(81 + side, n) - 0.5f), c.y + 90.0f * (rnd(83 + side, n) - 0.5f) - 60.0f * age };
        const float w = (240.0f + 760.0f * age) * q.s, k = rnd(85 + side, n);
        const Tint c0 = side == 0 ? mix(Tint{ 0.24f, 0.30f, 0.56f }, Tint{ 0.62f, 0.25f, 0.08f }, k) : mix(Tint{ 0.72f, 0.07f, 0.09f }, Tint{ 0.30f, 0.07f, 0.26f }, k);
        p.sprite(pMist0 + n % 3, o, w * 1.25f, w * 0.72f, deg(-26.0f) + 0.5f * (k - 0.5f), c0, 0.60f * sm(0.0f, 0.06f, age) * (1.0f - sm(0.25f, 0.70f, age)));
    }

    // ---- the blades: they fly after the one they belong to; the clash flings them out, and they stand round the two
    const float lit = 0.24f + 0.14f * sm(0.0f, 0.22f, t) + 0.16f * rush + 0.34f * over;
    const auto blades = [&](bool front) {
        int hisN = 0, herN = 0;
        for (int i = 0; i < kBlades; ++i) {
            const Place& q = kPlace[i];
            const bool his = q.id != pFa;
            const int n = his ? hisN++ : herN++;
            if ((over > 0.0f && q.front) != front) continue;
            const Body f = Flight(std::min(t, kClash) - 0.035f - 0.012f * n, his);
            const V2 c = f(f.o), to{ kMid.x - c.x + (his ? 90.0f : -90.0f), kMid.y - c.y };
            const float far = std::max(std::hypot(to.x, to.y), 1.0f), side = (n - (his ? 2.5f : 1.5f)) * (his ? 215.0f : 250.0f), len = std::hypot(q.point.x - q.hilt.x, q.point.y - q.hilt.y);
            const V2 e = far > 200.0f ? V2{ to.x / far, to.y / far } : his ? V2{ 0.924f, -0.381f } : V2{ -0.902f, 0.431f };
            const float lag = (330.0f + 0.33f * std::fabs(side) + 60.0f * std::sin(t * 5.0f + i)) * f.s, L = 0.5f * len * f.s * 0.86f;
            V2 m{ c.x - e.x * lag - e.y * side * f.s, c.y - e.y * lag + e.x * side * f.s };
            V2 A{ m.x - e.x * L, m.y - e.y * L }, B{ m.x + e.x * L, m.y + e.y * L };
            float fc = f.s, blur = 0.0f;
            if (over > 0.0f) {
                // flung: it turns over on its way out and stops hard, hums, and is shaken by every push
                const float x = after - 0.012f * (i % 4), k = cl(x / 0.20f), in = 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k), y = std::max(x - 0.20f, 0.0f), hum = x > 0.20f ? std::exp(-y * 7.0f) * std::cos(y * 46.0f) : 0.0f;
                const V2 h = knot(q.hilt), z = knot(q.point), w{ (h.x + z.x) * 0.5f, (h.y + z.y) * 0.5f };
                const float r = std::max(std::hypot(w.x - mid.x, w.y - mid.y), 1.0f), a0 = std::atan2(e.y, e.x), a1 = std::atan2(z.y - h.y, z.x - h.x);
                const V2 ray{ (w.x - mid.x) / r, (w.y - mid.y) / r };
                const float go = sm(0.0f, 0.60f, out - 0.02f * (i % 5)), push = 200.0f * std::sin(kPi * k) - 26.0f * hum + 1080.0f * second * std::exp(-second * 8.0f) + 10.0f * std::sin(t * 2.0f + i * 1.7f) + 2300.0f * go * go;
                float turn = a1 - a0;
                turn -= 2 * kPi * std::floor((turn + kPi) / (2 * kPi));
                const float a = a0 + (turn + (i & 1 ? 2.0f : -2.0f) * kPi) * in + deg(1.4f) * hum + deg(0.35f + 0.5f * tense) * grip * std::sin(t * 120.0f + i);
                fc = mix(f.s, 1.0f, in) * (1.0f + 1.6f * go * go);
                m = mixv(m, w, in); m.x += ray.x * push; m.y += ray.y * push;
                const float l = 0.5f * len * fc;
                A = { m.x - std::cos(a) * l, m.y - std::sin(a) * l }; B = { m.x + std::cos(a) * l, m.y + std::sin(a) * l };
                blur = x > 0.0f ? 1.0f - k : 0.0f;
            }
            Blade(p, q.id, A, fc, B, fc, sm(0.0f, 0.12f, t) * (1.0f - 0.25f * blur) * (1.0f - sm(0.45f, 0.8f, out)), [&](V2 v, float) {
                const float r = std::hypot(v.x - bite.x, v.y - bite.y), glow = (0.8f * flash + 0.55f * flash2 + 0.12f * strain * over) * std::exp(-r / 560.0f), k = lit * (front || over < 1.0f ? 1.0f : 0.62f) * (1.0f - 0.5f * sm(0.1f, 0.6f, out));
                return Tint{ cl((k + glow) * live), cl((k * 0.95f + 0.58f * glow) * live), cl((k * 1.02f + 0.32f * glow) * live) };
            });
        }
    };
    blades(false);

    // ---- the shock: dust and smoke driven out from the blow on all sides, lit from within while it is fresh
    const auto shock = [&](float x, float size, float al, int seed) {
        if (x <= 0.0f || x > 0.75f) return;
        for (int q = 0; q < 2; ++q) for (int i = 0; i < 20; ++i) {
            const float a = 2 * kPi * (i + 0.7f * rnd(seed + q, i)) / 20, k = rnd(seed + 2 + q, i), reach = size * (0.55f + 0.45f * k) * (q ? 0.62f : 1.0f) * (1.0f - std::exp(-x * (5.5f + 2.0f * k))) + 60.0f, w = (230.0f + 190.0f * k) * (0.7f + 1.5f * x);
            const V2 o{ bite.x + std::cos(a) * reach, bite.y + 0.70f * std::sin(a) * reach - 90.0f * x };
            const float hot = std::exp(-x * 8.0f);
            p.sprite(pMist0 + i % 3, o, w * 1.5f, w * 0.80f, a, mix(mix(Tint{ 0.50f, 0.13f, 0.11f }, Tint{ 0.26f, 0.13f, 0.28f }, k), { 1.0f, 0.66f, 0.40f }, hot), al * (0.42f + 0.28f * hot) * sm(0.0f, 0.04f, x) * (1.0f - sm(0.22f, 0.75f, x)) * live * p.inside(o, true));
        }
    };
    shock(after, 1900, 1.0f, 131); shock(after - 0.07f, 1150, 0.9f, 151); shock(second, 1300, 0.85f, 141);

    // ---- the two of them. In the charge each leaves a dark image of itself behind
    const float seen = 0.44f + 0.12f * sm(0.0f, 0.22f, t) + 0.12f * sm(0.15f, kCharge, t) + 0.24f * over, there = 1.0f - sm(0.52f, 0.84f, out), dusk = 1.0f - 0.75f * sm(0.0f, 0.55f, out);
    // under the strain the held sword bends between its hilt and its point; his face is well clear of it
    const float flex = ((3.0f + 4.0f * tense + 4.0f * strain) * std::sin(t * 74.0f) + 5.0f * tense + 26.0f * kick + 14.0f * kick2) * grip;
    const auto bent = [&](V2 v) {
        const float lx = kPoint.x - kHilt.x, ly = kPoint.y - kHilt.y, l = std::hypot(lx, ly), x = v.x - kHilt.x, y = v.y - kHilt.y, u = (x * lx + y * ly) / l, d = (y * lx - x * ly) / l;
        const float w = flex * sm(170.0f, 420.0f, u) * sm(700.0f, 540.0f, u) * sm(110.0f, 30.0f, std::fabs(d));
        return V2{ v.x - ly / l * w, v.y + lx / l * w };
    };
    const auto draw = [&](int id, const Body& q, bool his, float alpha, int nx, int ny) {
        const Tint own = his ? Tint{ 0.98f, 0.98f, 1.06f } : Tint{ 1.06f, 0.92f, 0.94f };
        p.part(id, nx, ny, kWhite, alpha, [&](V2& v, float&, Tint& c) {
            v = knot(q(id == pKnight ? BentHim(bent(v), b) : id == pDark ? BentHer(v, b) : bent(v)));
            const float d = std::hypot(v.x - bite.x, v.y - bite.y), glow = (0.75f * flash + 0.50f * flash2) * std::exp(-d / 760.0f) + (0.16f + 0.14f * tense + 0.14f * strain) * grip * std::exp(-d / 220.0f), k = seen * dusk;
            c = { cl((k * own.r + glow) * live), cl((k * own.g + 0.66f * glow) * live), cl((k * own.b + 0.40f * glow) * live) };
        });
    };
    if (rush > 0.05f) for (int i = 2; i >= 1; --i) {
        const float a = 0.26f * rush / i;
        draw(pKnight, Flight(t - 0.032f * i, true), true, a, 24, 22); draw(pDark, Flight(t - 0.032f * i, false), false, a, 24, 20);
    }
    draw(pKnight, him, true, there, 40, 38);
    draw(pDark, her, false, there, 34, 26);
    draw(pSword, him, true, there, 12, 8);

    // ---- the fire at his hilt: it burns from the start and is the last to go
    const V2 hilt = knot(him(kHilt));
    const float kindle = (0.50f * sm(0.0f, 0.16f, t) + 0.25f * rush + 0.4f * flash + 0.12f * strain) * (0.90f + 0.10f * std::sin(t * 31.0f) * std::sin(t * 17.0f)) * (1.0f - sm(0.78f, 0.98f, out));
    p.sprite(pRound, hilt, 200 * him.s, 110 * him.s, him.a + deg(31.0f), kEmber, 0.42f * kindle);
    p.sprite(pRound, hilt, 64 * him.s, 36 * him.s, him.a + deg(31.0f), kHot, 0.80f * cl(kindle));

    // ---- where the swords bite: white hot, flaring with every push, and a stream of sparks
    if (over > 0.0f) {
        const float raw = (0.44f + 0.30f * tense + 0.45f * strain + 1.2f * flash + 1.0f * flash2) * (0.80f + 0.20f * std::sin(t * 67.0f) * std::sin(t * 41.0f)) * grip;
        p.sprite(pRound, bite, 330 + 420 * flash + 260 * flash2, 210 + 300 * flash + 190 * flash2, deg(30.0f), kEmber, 0.55f * cl(raw));
        p.sprite(pRound, bite, 84 + 190 * flash + 120 * flash2, 54 + 130 * flash + 80 * flash2, deg(30.0f), kHot, 0.95f * cl(raw));
        for (int i = 0; i < 64; ++i) {
            const float life = 0.26f + 0.26f * rnd(41, i), ph = after / life + rnd(42, i), n = std::floor(ph), f = ph - n, born = t - f * life;
            if (born < kClash) continue;
            const int s = (int)n * 97 + i;
            const float hard = cl(0.55f * sm(0.9f, kSurge, born) + std::fabs(Upper(born + 0.02f) - Upper(born - 0.02f)) * 4.0f + (born > kSurge ? 1.4f * std::exp(-(born - kSurge) * 9.0f) : 0.0f) + 1.2f * std::exp(-(born - kClash) * 8.0f));
            if (rnd(43, s) > 0.34f + 0.66f * hard) continue;
            const float a = deg(30.0f) + (rnd(44, s) < 0.5f ? 0.0f : kPi) + (rnd(45, s) - 0.5f) * 1.9f, v = (700.0f + 1500.0f * rnd(46, s)) * (0.65f + 0.60f * hard), x = f * life, g = 2300.0f;
            const V2 o{ bite.x + std::cos(a) * v * x, bite.y + std::sin(a) * v * x - 180.0f * x + 0.5f * g * x * x };
            const float dir = std::atan2(std::sin(a) * v - 180.0f + g * x, std::cos(a) * v), z = 7.5f + 7.0f * rnd(47, s);
            p.sprite(pRound, o, z * 4.2f, z, dir, f < 0.35f ? kHot : kEmber, 0.95f * (1.0f - sm(0.45f, 1.0f, f)) * live * p.inside(o, true));
        }
    }
    blades(true);

    // ---- the two blows: one hard light out of the middle, and embers
    for (int q = 0; q < 2; ++q) {
        const float g = q ? 0.7f * flash2 : flash, x = q ? second : after;
        if (x <= 0.0f || x > 1.1f) continue;
        p.sprite(pRound, bite, 2000, 1500, 0, kRed, 0.45f * g * g * live);
        p.sprite(pRound, bite, 760, 560, 0, kEmber, 0.80f * g * g * live);
        for (int i = 0; i < 34; ++i) {
            const float a = rnd(61 + q, i) * 2 * kPi, far = 420.0f + 1150.0f * rnd(63 + q, i), k = 1.0f - std::exp(-x * 7.0f), z = 12.0f * (0.5f + rnd(65 + q, i));
            const V2 o{ bite.x + std::cos(a) * far * k, bite.y + std::sin(a) * far * k + 260.0f * x * x };
            p.sprite(pRound, o, z, z, 0, i % 4 || x > 0.15f ? kEmber : kHot, 0.85f * (1.0f - sm(0.40f, 1.0f, x)) * live * p.inside(o, true));
        }
    }
    for (int i = 0; i < 18; ++i) {                     // a few that drift up all the time
        const float life = 1.5f + 1.1f * rnd(72, i), f = std::fmod(t / life + rnd(71, i), 1.0f), z = (5.0f + 6.0f * rnd(73, i)) / (0.4f + p.size);
        const V2 o{ mix(wideL + 200, wideR - 200, rnd(74, i)) + 80.0f * std::sin(t * 1.4f + i), mix(ground, ceil_ + 200, f * (0.6f + 0.4f * rnd(75, i))) };
        p.sprite(pRound, o, z, z, 0, kEmber, 0.55f * std::sin(kPi * f) * sm(0.0f, 0.22f, t) * live * p.inside(o, true));
    }

    // ---- mist: deep along the ground, his cold and hers red, thrown aside by each blow, and over all of it at the end
    const float low = 0.60f + 0.18f * rush + 0.36f * over;
    Haze(p, 31, 8, t * 1.15f, wideL, edge + 150, ground + 20, ground - 470, 1050, 330, 2.5f, { 0.30f * low, 0.30f * low, 0.48f * low }, { 0.60f * low, 0.24f * low, 0.14f * low }, 0.90f * sm(0.0f, 0.18f, t) * live, 520.0f * blast);
    Haze(p, 37, 8, t * 1.15f + 0.3f, edge - 150, wideR, ground + 20, ground - 470, 1050, 330, 2.5f, { 0.74f * low, 0.20f * low, 0.18f * low }, { 0.26f * low, 0.12f * low, 0.24f * low }, 0.90f * sm(0.0f, 0.18f, t) * live, 520.0f * blast);
    const float close = sm(0.04f, 0.56f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 1050, 430, 1.6f, { 0.17f, 0.04f, 0.045f }, { 0.07f, 0.05f, 0.11f }, 0.72f * close * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::andrometeor
