// ui/signature_naturanthis.cpp: Sylvestrie Naturanthis. In the dark wood only the pearl of his staff glimmers and he stands
// there like a tree in winter, the wings bare branches folded in. Light runs from his foot into the ground and a meadow opens
// round him; the branches are thrown wide and break into leaf, bone to tip, and ribbons of golden light wind up him. He draws
// back, the whole wood leans to his lotus - then he swings it: the sun comes down through the crowns, every leaf is lit from
// behind, the branches flower and petals whirl round him while he hovers there. At the end the wind takes leaves and petals.
#include "signature_naturanthis.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::naturanthis {
namespace {
using namespace pen;
#include "naturanthis_parts.inc"

constexpr float kSeed = 0.22f;                         // light runs into the ground, the meadow opens
constexpr float kOpen = 0.78f;                         // the branches are thrown open
constexpr float kSweep = 1.86f;                        // he swings the staff, spring comes
constexpr float kLeave = 2.84f;                        // the wind takes his leaves
constexpr V2 kHip{ 830, 1180 }, kNeck{ 850, 700 }, kShoulder{ 664, 826 }, kSleeve{ 1010, 850 }, kPalm{ 1345, 945 }, kPearl{ 1312, 948 };
constexpr V2 kWing{ 640, 795 }, kWingR{ 1010, 795 }, kElbow{ 606, 400 };                                                // where each wing sits on his back; the bend of the left one
constexpr Tint kWhite{ 1, 1, 1 }, kLeafGold{ 0.90f, 1.0f, 0.62f }, kMint{ 0.74f, 1.0f, 0.88f }, kMoss{ 0.10f, 0.19f, 0.09f }, kDeep{ 0.035f, 0.085f, 0.055f }, kVoid{ 0.006f, 0.014f, 0.010f };

struct Pose {
    float t = 0;
    float rise = 0, sway = 0, lean = 0, breath = 0;
    float arm = 0, reach = 0;                          // the staff: turned about his shoulder, thrust at us
    float spread = 0, spread_ = 0, beat = 0, beat_ = 0;       // wings: 0 folded, 1 thrown open; beaten down. `_`: a moment ago, for the tips
    float cloth = 0;                                   // how far the tails of his coat fly out
    V2 shake{};
};
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    p.x += (at.x - 800.0f) * 0.014f * q.breath * sm(700.0f, 800.0f, at.y) * sm(1050.0f, 920.0f, at.y);
    p = Turn(p, kHip, q.lean * sm(1700.0f, 1100.0f, at.y) - q.lean * 0.5f * sm(1300.0f, 1850.0f, at.y));
    return { p.x + q.sway * sm(1850.0f, 1200.0f, at.y) + q.shake.x, p.y + q.rise - 4.0f * q.breath * sm(1200.0f, 800.0f, at.y) + q.shake.y };
}
// Something carried by him at `root`, turned about it as one solid piece.
V2 Held(V2 p, V2 root, float turn, const Pose& q) {
    const V2 o = Him(root, q);
    p = Turn(p, root, turn + q.lean);
    return { o.x + p.x - root.x, o.y + p.y - root.y };
}
// The staff, the hand that holds it and the claws behind its lotus: one thing, turned about his shoulder.
V2 Staff(V2 p, const Pose& q) {
    const float big = 1.0f + q.reach;
    return Held({ kShoulder.x + (p.x - kShoulder.x) * big, kShoulder.y + (p.y - kShoulder.y) * big }, kShoulder, q.arm, q);
}
// A wing, as the left one is painted. Folded, its branches close like a fan and hang; the tips come after.
V2 Wing(V2 p, const Pose& q, bool right) {
    const float ex = p.x - kElbow.x, ey = p.y - kElbow.y, r = std::hypot(ex, ey), late = sm(120.0f, 700.0f, r);
    const float open = mix(q.spread, q.spread_, late), beat = mix(q.beat, q.beat_, late), live = std::sin(q.t * 2.3f - late * 1.4f + (right ? 0.8f : 0.0f));
    float up = std::atan2(-ey, -ex);                                                                                       // 0 to the left, positive upward
    const float fan = sm(deg(112.0f), deg(84.0f), up) * sm(deg(-88.0f), deg(-58.0f), up) * sm(40.0f, 190.0f, r);
    up += fan * ((up - deg(-34.0f)) * (-0.52f * (1.0f - open) + 0.05f * beat) - deg(9.0f) * beat * late + deg(1.8f) * live * late);
    p = { kElbow.x - std::cos(up) * r, kElbow.y - std::sin(up) * r };
    p = Turn(p, kWing, deg(-30.0f) * (1.0f - open) + deg(5.0f) * open - deg(13.0f) * beat + deg(0.8f) * live);
    float x = p.x - kWing.x, y = p.y - kWing.y;
    const V2 at = right ? kWingR : kWing, o = Him(at, q);
    if (right) { x = -x * 0.97f; y *= 1.02f; }
    const V2 v = Turn({ x, y }, { 0, 0 }, q.lean);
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
        o.x += push * (o.x < 1000.0f ? -1.0f : 1.0f);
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

// The leaves of a wing, from the outermost row to the innermost: how far from the elbow, how long, where round it, how many.
struct Row { float r, len, from, to; int n; };
constexpr Row kRows[] = { { 505, 250, -44, 72, 17 }, { 390, 250, -47, 76, 16 }, { 262, 232, -50, 78, 14 }, { 150, 200, -56, 80, 12 }, { 60, 160, -62, 74, 8 } };
constexpr int kOuter = 2;                              // these rows lie behind the branches, the others over them
constexpr int kLeafKinds[] = { pLeaf0, pLeaf1, pLeaf6, pLeaf3, pLeaf0, pLeaf2, pLeaf5, pLeaf1, pLeaf4, pLeaf7 };
constexpr int kLit[] = { pLit0, pLit1, pLit6, pLit3, pLit0, pLit2, pLit5, pLit1, pLit4, pLit7 };             // the same with the sun behind them
constexpr int kFlowers[] = { pFlower0, pWhite, pFlower4, pFlower3, pFlower5, pWhite, pFlower2, pFlower6 };
constexpr float kLeafLong[] = { 221, 177, 157, 165, 221, 157, 163, 177, 148, 128 };

// The way of his tail, as painted: from behind his hip down and round his feet.
constexpr int kTailN = 13, kTailJ = 60;
constexpr V2 kTail[kTailN] = { { 930, 1070 }, { 1040, 1150 }, { 1140, 1255 }, { 1225, 1360 }, { 1310, 1465 }, { 1362, 1570 }, { 1350, 1680 }, { 1270, 1780 }, { 1150, 1850 }, { 1010, 1892 }, { 880, 1884 }, { 800, 1820 }, { 800, 1735 } };
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float open = t - kOpen, hit = t - kSweep, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.78f, 1.0f, out)), black = sm(0.20f, 0.70f, out);
    const float burst = sm(-0.10f, 0.06f, open), blow = sm(-0.06f, 0.03f, open) * std::exp(-std::max(open, 0.0f) * 3.4f), flash = sm(-0.02f, 0.02f, hit) * std::exp(-after * 5.4f), blast = sm(-0.05f, 0.05f, hit) * std::exp(-after * 2.2f);
    const float draw = sm(0.52f, 1.02f, open) * (1.0f - sm(-0.05f, 0.03f, hit)), sweep = sm(-0.10f, 0.05f, hit), settle = hit > 0.0f ? std::exp(-after * 5.0f) * std::sin(after * 15.0f) : 0.0f;

    Pose q;
    q.t = t;
    const auto spread = [&](float s) { const float a = s - kOpen; return 1.10f * sm(-0.12f, 0.08f, a) - 0.10f * sm(0.08f, 0.40f, a) - 0.14f * sm(0.52f, 1.02f, a) * (1.0f - sm(-0.10f, 0.05f, s - kSweep)) - 0.30f * sm(0.1f, 1.0f, (s - kLeave) / (kEnd - kLeave)); };
    const auto beat = [&](float s) { const float a = s - kOpen, h = s - kSweep; return 0.55f * sm(-0.02f, 0.12f, a) * (1.0f - sm(0.12f, 0.45f, a)) - 0.85f * sm(0.50f, 1.02f, a) * (1.0f - sm(-0.10f, 0.02f, h)) + 1.15f * sm(-0.06f, 0.07f, h) * (1.0f - 0.80f * sm(0.10f, 0.60f, h)) + 0.12f * std::sin(s * 2.6f) * sm(0.2f, 0.6f, a); };
    q.spread = spread(t); q.spread_ = spread(t - 0.07f); q.beat = beat(t); q.beat_ = beat(t - 0.07f);
    q.breath = 0.6f * std::sin(t * 2.5f) + 1.6f * burst * (1.0f - sm(0.1f, 0.5f, open)) + 1.3f * draw;
    q.rise = 60.0f * (1.0f - burst) - 46.0f * std::sin(kPi * cl((open + 0.06f) / 0.5f)) + 54.0f * draw - 40.0f * sweep * (1.0f - 0.4f * sm(0.15f, 0.9f, hit)) + 7.0f * std::sin(t * 1.9f) + 40.0f * sm(0.0f, 1.0f, out);
    q.sway = -26.0f * draw + 34.0f * sweep * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + 4.0f * std::sin(t * 1.6f);
    q.lean = deg(5.0f) * (1.0f - burst) - deg(2.0f) * std::sin(kPi * cl(open / 0.5f)) - deg(4.6f) * draw + deg(4.4f) * sweep * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(0.6f) * settle + deg(0.6f) * std::sin(t * 1.5f);
    q.arm = deg(24.0f) * (1.0f - burst) - deg(6.0f) * std::sin(kPi * cl((open + 0.02f) / 0.55f)) + deg(17.0f) * draw - deg(15.0f) * sweep * (1.0f - 0.30f * sm(0.15f, 0.9f, hit)) - deg(2.0f) * settle + deg(1.0f) * std::sin(t * 2.0f) + deg(12.0f) * sm(0.0f, 1.0f, out);
    q.reach = -0.06f * draw + 0.15f * sweep * (0.7f + 0.3f * std::exp(-after * 3.0f));
    q.cloth = 0.9f * blow - 0.35f * draw + 1.1f * blast;
    { const float s = 4.0f * blow * blow + 12.0f * flash * flash + 1.5f * draw * draw; q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) }; }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.342f + 0.022f * sm(0.0f, kOpen, t) + 0.046f * sm(-0.12f, 0.07f, open) + 0.010f * blow - 0.014f * draw + 0.036f * sm(-0.09f, 0.08f, hit) + 0.008f * flash + 0.010f * sm(0.0f, 0.95f, hit) - 0.01f * out;
    p.midx = 850.0f; p.midy = 875.0f;
    p.ox = bx; p.oy = ds.y * 0.520f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float wide = p.size * p.u, ground = p.below(), top = p.above(), left = p.midx - bx / wide, right = p.midx + (ds.x - bx) / wide, live = 1.0f - black, unit = 0.46f / p.size;
    const V2 pearl = Staff(kPearl, q);
    // how bright the pearl is: a slow glimmer, swelling while he gathers, burning with the blow, the last thing seen
    const float glimmer = sm(0.05f, 0.25f, t) * (0.36f + 0.14f * std::sin(t * 9.0f)), glow = (glimmer + 0.16f * burst + 0.62f * draw * sm(0.5f, 1.12f, open) + 0.52f * sm(-0.02f, 0.05f, hit) + 0.7f * flash) * (1.0f - 0.72f * sm(0.1f, 0.5f, out)) * (1.0f - sm(0.72f, 0.97f, out));

    // ---- the air of the wood behind him, and the sun that comes down through its crowns
    const float seed = sm(kSeed, kSeed + 0.55f, t), spring = sm(-0.03f, 0.16f, hit);                                       // the meadow, the great light
    const float air = (0.14f * sm(0.05f, 0.6f, t) + 0.12f * seed + 0.32f * sm(-0.08f, 0.10f, open) + 0.16f * blow - 0.12f * draw + 0.36f * spring + 0.14f * blast) * live;
    const Tint sun{ 1.0f, 0.93f, 0.58f };
    Air(p, pRound, { 850, 850 }, 2700 * unit, 1800 * unit, { 0.06f, 0.17f, 0.09f }, 0.95f * cl(air * 1.6f));
    Air(p, pRound, { 850, 620 }, 1500 * unit, 1200 * unit, { 0.34f, 0.46f, 0.15f }, (0.42f * air + 0.34f * spring) * live);
    Air(p, pRound, { 850, 480 }, 900 * unit, 760 * unit, { 0.80f, 0.86f, 0.36f }, (0.14f * sm(0.05f, 0.5f, open) + 0.26f * spring + 0.25f * blast - 0.06f * draw) * live);      // the glow round him, it shines through between the leaves
    for (int i = 0; i < 9; ++i) {                                                                                          // shafts of sun: faint through the wood, broad with the spring
        const float k = (i + 0.5f * rnd(101, i) + 0.25f) / 9.0f, x = mix(-900.0f, 2500.0f, k), slow = 0.6f + 0.4f * std::sin(t * (1.1f + 0.7f * rnd(102, i)) + i * 2.0f), tilt = 0.16f + (x - 850.0f) * -0.00010f, w = (210.0f + 240.0f * rnd(103, i)) * (0.8f + 0.4f * spring), a = (0.07f * sm(0.0f, 0.3f, open) + 0.34f * spring + 0.14f * blast) * slow * live;
        const float ca = std::cos(tilt), sa = std::sin(tilt);
        p.part(pBeam, 2, 4, sun, a, [&](V2& v, float& e, Tint&) { const float vx = (v.x - 100.0f) / 100.0f * w, vy = v.y / 420.0f * 2700.0f; v = { x + vx * ca - vy * sa, top - 160.0f + vx * sa + vy * ca }; e = p.inside(v, false); });
    }
    Haze(p, 5, 9, t * 0.8f, left, right, top + 200, 1300, 950 * unit, 300 * unit, 3.2f, kDeep, mix(kMoss, { 0.40f, 0.50f, 0.20f }, 0.25f * sm(0.0f, 0.4f, open) + 0.55f * spring), 0.98f * cl(0.30f + 1.1f * air) * live, 260.0f * blow + 340.0f * blast, true);
    p.sprite(pRound, pearl, 820, 760, 0, mix(kMint, kLeafGold, 0.4f), 0.26f * cl(glow) * live);
    if (hit > -0.02f) p.sprite(pRays, { 850, 700 }, 3000, 3000, 0.06f * t, sun, (0.30f * flash + 0.10f * spring) * live);

    // ---- broad streams of golden light and pollen that wind up him, once behind him and once before him
    const auto ribbons = [&](bool front) {
        for (int i = 0; i < 3; ++i) {
            const float grow = sm(kSeed + 0.30f + 0.16f * i, kSeed + 1.05f + 0.16f * i, t), fade = 1.0f - sm(0.0f, 0.5f, out);
            if (grow <= 0.01f) continue;
            constexpr int N = 40;
            V2 v[N]; float deep[N], turn[N];
            for (int j = 0; j < N; ++j) {
                const float k = (float)j / (N - 1), u = mix(std::max(grow - 0.62f, 0.0f), grow, k), a = i * 1.75f + u * 5.6f + t * (1.5f + 0.25f * i), r = (430.0f + 120.0f * i) * (0.80f + 0.55f * std::sin(kPi * cl(0.12f + 0.8f * u))) * (1.0f - 0.22f * draw + 0.34f * blast + 0.12f * spring);
                deep[j] = std::sin(a); turn[j] = sm(0.93f, 0.45f, std::cos(a));                                  // it thins out where it doubles back
                v[j] = { 850.0f + std::cos(a) * r * 1.35f, mix(1880.0f, 60.0f + 130.0f * i, u) + deep[j] * r * 0.24f };
            }
            Strip(p, pRibbon, v, N, (0.50f + 0.45f * spring + 0.3f * blast) * fade * live, [&](float k, float& w, float& e) {
                const float d = deep[std::min((int)(k * (N - 1) + 0.5f), N - 1)];
                w = (330.0f + 110.0f * d) * (0.85f + 0.4f * blast);
                const float clear = sm(260.0f, 620.0f, std::hypot(v[(int)(k * (N - 1) + 0.5f)].x - 850.0f, (v[(int)(k * (N - 1) + 0.5f)].y - 700.0f) * 0.62f));
                e = front ? sm(-0.05f, 0.40f, d) * mix(0.12f, 0.75f, clear) : sm(0.40f, -0.05f, d) * 0.9f;
                e *= turn[std::min((int)(k * (N - 1) + 0.5f), N - 1)];                // before him it stays thin: he is what we look at
                return kWhite;
            });
        }
    };
    ribbons(false);

    // ---- the meadow: it opens outward from his foot, and stands in full light with the spring
    const auto meadow = [&](int from, int to) {
        for (int r = from; r < to; ++r) {
            const float y0 = 1712.0f + 50.0f * r, big = 0.56f + 0.115f * r;
            for (int i = 0; i < 27; ++i) {
                const int n = 2000 + r * 60 + i;
                const float x = 850.0f + (i - 13 + (r & 1 ? 0.5f : 0.0f) + 0.7f * (rnd(111, n) - 0.5f)) * 118.0f * big, d = std::hypot(x - 860.0f, (y0 - 1880.0f) * 3.0f), wait = kSeed + 0.10f + d / 2400.0f + 0.10f * rnd(112, n);
                const V2 o{ x + 5.0f * std::sin(t * 2.6f + n) * (1.0f + 3.0f * blow + 3.0f * blast), y0 + 58.0f * (rnd(113, n) - 0.5f) + 0.000028f * (x - 860.0f) * (x - 860.0f) - 14.0f * std::sin(x * 0.006f + 1.0f) };
                const float in = p.inside(o, false) * (1.0f - sm(0.10f, 0.70f, out)) * sm(1750.0f, 950.0f, std::fabs(x - 860.0f) + 90.0f * rnd(127, n));
                if (in <= 0.01f) continue;
                const float g = sm(wait, wait + 0.22f, t) * (1.0f + 0.22f * std::sin(kPi * cl((t - wait) / 0.42f))), near_ = std::exp(-d / 620.0f), lit = cl((0.20f + 0.75f * near_) * seed * (1.0f - 0.3f * draw) + (0.42f + 0.40f * near_) * spring + 0.3f * flash);
                for (int l = 0; l < 2; ++l) Set(p, kLeafKinds[(n + l * 3) % 10], { o.x, o.y + 12.0f }, l ? -0.35f - 0.5f * rnd(114, n) : 3.49f + 0.5f * rnd(115, n), 0.40f * big * g, { 0.62f * lit, 0.78f * lit, 0.52f * lit }, in);
                if (rnd(116, n) < 0.80f) { const float s = g * big * (0.62f + 0.42f * rnd(117, n)); Set(p, kFlowers[(int)(rnd(118, n) * 7.99f)], { o.x, o.y - 22.0f * big }, 0.5f * (rnd(119, n) - 0.5f), s, { lit, lit * 0.98f, lit * 0.90f }, in, 1, 1, [](V2 v) { return V2{ v.x, v.y * 0.80f }; }); }
            }
        }
    };
    Air(p, pRound, { 860, 1880 }, mix(200.0f, 1500.0f, seed) * unit, mix(60.0f, 330.0f, seed) * unit, { 0.98f, 0.90f, 0.42f }, (0.42f * sm(kSeed - 0.05f, kSeed + 0.15f, t) - 0.12f * draw + 0.22f * spring) * live);
    meadow(0, 3);
    Haze(p, 13, 7, t * 1.1f, left, right, 1660, 1780, 820 * unit, 90 * unit, 2.6f, kDeep, mix(kMoss, { 0.46f, 0.50f, 0.22f }, 0.6f * spring), 0.62f * cl(0.3f + air) * live, 240.0f * blast);      // mist over the far flowers

    // ---- the light that falls on him: little at first, the pearl's, and with the blow a wave of it out from the lotus
    const float seen = 0.075f + 0.05f * sm(0.1f, 0.5f, t) + 0.58f * sm(-0.12f, 0.06f, open) + 0.16f * blow - 0.18f * draw + 0.18f * sm(-0.02f, 0.08f, hit), wave = after * 5000.0f, him = 1.0f - sm(0.34f, 0.80f, out);
    const auto shade = [&](V2 at, Tint& c, float far) {
        const float d = std::hypot(at.x - pearl.x, at.y - pearl.y), near_ = cl(glow) * std::exp(-d / 430.0f) * far, run = hit > 0.0f ? std::exp(-std::pow((d - wave) / 480.0f, 2.0f)) * std::exp(-hit * 1.8f) : 0.0f;
        const float k = seen * (1.0f - 0.26f * sm(1300.0f, 1900.0f, at.y));
        const float foot = seed * (0.34f - 0.10f * draw + 0.14f * spring) * sm(900.0f, 1900.0f, at.y), high = spring * 0.22f * sm(900.0f, 0.0f, at.y);   // gold from the meadow, sun from above
        c = { cl((k * 0.96f + 0.52f * near_ + 0.34f * run + foot + high) * live), cl((k * 1.02f + 0.72f * near_ + 0.44f * run + 0.94f * foot + 0.96f * high) * live), cl((k * 0.90f + 0.60f * near_ + 0.26f * run + 0.50f * foot + 0.62f * high) * live) };
    };
    const auto body = [&](int id, int nx, int ny, float dark, auto&& move) {
        p.part(id, nx, ny, kWhite, him, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, 1.0f); c = { c.r * dark, c.g * dark, c.b * dark }; });
    };

    // ---- wings: branches, and the leaves that break out along them, from the bone to the tips
    // One leaf from its stalk `o` toward `to`. `gone`: how far the wind has it.
    const auto leaf = [&](V2 o, V2 to, int kind, float grown, float tint, float gone, int n, float far) {
        if (grown <= 0.01f || gone >= 1.0f) return;
        const float dx = to.x - o.x, dy = to.y - o.y, len = std::hypot(dx, dy), e = gone * gone;
        const float a = std::atan2(dy, dx) + (1.0f - grown) * (n & 1 ? 0.9f : -0.9f) + (2.0f + 3.0f * rnd(41, n)) * gone * (n & 1 ? 1.0f : -1.0f), s = len / kLeafLong[kind] * grown;
        o.x += (700.0f + 900.0f * rnd(42, n)) * e; o.y += (-420.0f - 420.0f * rnd(43, n)) * e + 120.0f * gone * std::sin(gone * 5.0f + n);
        const float ca = std::cos(a) * s, sa = std::sin(a) * s, in = p.inside(o, true) * (1.0f - sm(0.55f, 1.0f, gone));
        p.part(kLeafKinds[kind], 2, 1, kWhite, him * in, [&](V2& v, float&, Tint& c) {
            const float root = mix(0.50f, 1.0f, sm(0.0f, 0.55f, v.x / kLeafLong[kind]));
            v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca };
            shade(v, c, far); c = { c.r * tint * root, c.g * tint * root, c.b * tint * root };
        });
        // the sun behind it: a wave of it runs through the wing when it opens, and it stays with the spring
        const float d = std::hypot(o.x - 850.0f, o.y - 900.0f), wave = std::exp(-std::pow((d - 3400.0f * (t - kOpen - 0.10f)) / 330.0f, 2.0f)) * sm(0.0f, 0.1f, t - kOpen), sunlit = cl(0.62f * wave * (1.0f - spring) + spring * (0.38f + 0.60f * rnd(59, n) * (0.75f + 0.25f * std::sin(t * 3.0f + n))) + 0.35f * flash) * live;
        p.part(kLit[kind], 2, 1, { 0.96f * tint + 0.1f, 0.98f * tint + 0.1f, 0.85f * tint }, him * in * sunlit * far, [&](V2& v, float& e, Tint&) {
            e = mix(0.35f, 1.0f, sm(0.1f, 0.6f, v.x / kLeafLong[kind]));
            v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca };
        });
    };
    const auto row = [&](int side, int i) {
        const Row& w = kRows[i];
        for (int j = 0; j < w.n; ++j) {
            const int n = i * 40 + j + side * 400, kind = (int)(rnd(51, n) * 9.99f);
            const float k = (j + 0.5f + 0.5f * (rnd(52, n) - 0.5f)) / w.n, a = deg(mix(w.from, w.to, i & 1 ? 1.0f - k : k)), r = w.r * (0.93f + 0.14f * rnd(53, n)) * (1.0f - 0.10f * sm(20.0f, -50.0f, a * 57.3f)), len = w.len * (0.86f + 0.28f * rnd(54, n)), tilt = a + deg(9.0f) * (rnd(55, n) - 0.5f) - deg(5.0f);
            const float wait = 0.02f + 0.30f * (r / 520.0f) + 0.09f * rnd(56, n), grown = sm(wait, wait + 0.17f, open) * (1.0f + 0.12f * std::sin(kPi * cl((open - wait) / 0.32f)));
            const float gone = cl((out - 0.02f - 0.34f * (1.0f - r / 560.0f) - 0.12f * rnd(57, n)) / 0.50f);
            const V2 b{ kElbow.x - std::cos(a) * r, kElbow.y - std::sin(a) * r }, e{ b.x - std::cos(tilt) * len, b.y - std::sin(tilt) * len };
            const V2 o = Wing(b, q, side);
            V2 to = Wing(e, q, side);
            to.x += 7.0f * std::sin(t * 5.0f + n) * (1.0f + 1.5f * blast); to.y += 9.0f * std::sin(t * 4.3f + n * 1.7f) * (1.0f + 1.5f * blast);
            leaf(o, to, kind, grown, (0.66f + 0.09f * i) * (0.86f + 0.26f * rnd(58, n)), gone, n, 0.8f);
        }
    };
    const auto armrow = [&](int side) {                                                                                    // the small ones along the upper arm
        for (int j = 0; j < 12; ++j) {
            const int n = 900 + j + side * 400, kind = (int)(rnd(51, n) * 9.99f);
            const float k = (j / 2 + 0.3f) / 6.0f, a = deg(mix(-30.0f, -62.0f, k) + (j & 1 ? 12.0f : -6.0f)), len = mix(205.0f, 150.0f, k) * (j & 1 ? 1.15f : 0.85f), wait = 0.04f + 0.20f * k + 0.06f * rnd(56, n);
            const V2 b{ mix(548.0f, 572.0f, k) - (j & 1 ? 46.0f : 0.0f), mix(500.0f, 770.0f, k) + (j & 1 ? 26.0f : 0.0f) }, e{ b.x - std::cos(a) * len, b.y - std::sin(a) * len };
            leaf(Wing(b, q, side), Wing(e, q, side), kind, sm(wait, wait + 0.17f, open), 0.80f + 0.22f * rnd(58, n), cl((out - 0.30f - 0.12f * rnd(57, n)) / 0.50f), n, 0.9f);
        }
    };
    for (int side = 1; side >= 0; --side) {
        p.part(pSkin, 10, 10, kWhite, him * sm(0.30f, 0.50f, open) * (1.0f - sm(0.0f, 0.4f, out)), [&](V2& o, float& a, Tint& c) {
            const float end = 1.0f - sm(380.0f, 540.0f, o.x) * sm(800.0f, 940.0f, o.y);                                     // it runs out under his arm
            o = Wing(o, q, side); shade(o, c, 0.8f); c = { c.r * 0.62f, c.g * 0.62f, c.b * 0.56f }; a = p.inside(o, true) * end; });
        for (int i = 0; i < kOuter; ++i) row(side, i);
        p.part(pBone, 16, 22, kWhite, him, [&](V2& o, float& a, Tint& c) { o = Wing(o, q, side); shade(o, c, 0.9f); c = { c.r * 0.86f, c.g * 0.86f, c.b * 0.86f }; a = p.inside(o, true); });
        for (int i = kOuter; i < (int)std::size(kRows); ++i) row(side, i);
        armrow(side);
        for (int j = 0; j < 54; ++j) {                                                                                      // with the spring the branches flower
            const int n = 1200 + j + side * 400;
            const float a = deg(mix(-40.0f, 74.0f, (j / 6 + 0.5f + 0.75f * (rnd(121, n) - 0.5f)) / 9.0f)), r = 230.0f + 380.0f * rnd(122, 1200 + j / 6 + side * 400) + 95.0f * (rnd(128, n) - 0.5f), wait = 0.02f + r / 2600.0f + 0.10f * rnd(123, n), g = sm(wait, wait + 0.16f, hit) * (1.0f + 0.25f * std::sin(kPi * cl((hit - wait) / 0.30f))), gone = cl((out - 0.25f * rnd(124, n)) / 0.5f);
            if (g <= 0.01f || gone >= 1.0f) continue;
            V2 o = Wing({ kElbow.x - std::cos(a) * r, kElbow.y - std::sin(a) * r }, q, side);
            o.x += 700.0f * gone * gone; o.y -= 300.0f * gone * gone;
            Tint c; shade(o, c, 1.0f);
            Set(p, j % 6 ? pWhite : pFlower5, o, 6.0f * rnd(125, n) + 0.1f * std::sin(t * 3.0f + n) + 3.0f * gone, g * (j % 6 ? 0.34f + 0.42f * rnd(126, n) : 0.75f + 0.3f * rnd(126, n)), { cl(c.r + 0.12f), cl(c.g + 0.10f), cl(c.b + 0.12f) }, him * (1.0f - gone) * p.inside(o, true));
        }
    }
    Haze(p, 23, 5, t + 3.0f, left + 200, right - 200, 1300, 700, 900 * unit, 240 * unit, 3.0f, kDeep, kMoss, 0.40f * air, 260.0f * blow, true);

    // ---- his tail: a stalk in leaf, round behind him and about his feet. It lashes when he does
    V2 tail[kTailJ + 1];
    {
        V2 c[kTailN];
        for (int i = 0; i < kTailN; ++i) {
            const float k = (float)i / (kTailN - 1), d = sm(0.10f, 0.9f, k), whip = hit > -0.1f ? std::exp(-after * 3.2f) * std::sin(after * 11.0f - k * 3.0f) : 0.0f, curl = 1.0f - burst;
            const V2 h = Him(kTail[i], q);
            c[i] = { mix(h.x, 860.0f + (h.x - 860.0f) * 0.62f, curl * d) + d * (26.0f * std::sin(t * 2.4f - k * 5.5f) + 120.0f * whip + 70.0f * draw * (k - 0.6f)), h.y + d * (18.0f * std::sin(t * 2.0f - k * 5.0f + 1.0f) - 60.0f * whip) + 24.0f * draw * d };
        }
        for (int i = 0; i <= kTailJ; ++i) tail[i] = Along(c, kTailN, (float)i / kTailJ);
        Strip(p, pStalk, tail, kTailJ + 1, him, [&](float k, float& w, float&) { w = mix(74.0f, 5.0f, std::pow(k, 0.75f)); Tint s; shade(tail[(int)(k * kTailJ + 0.5f)], s, 1.0f); const float g = mix(0.42f, 0.86f, sm(0.25f, 0.7f, k)); return Tint{ s.r * g * 0.86f, s.g * g, s.b * g * 0.8f }; });
        constexpr int kPairs = 15;
        for (int j = kPairs - 1; j >= 0; --j) for (int s = 0; s < 2; ++s) {
            const float k = 0.06f + 0.60f * (j + 0.5f * s) / kPairs, len = mix(188.0f, 44.0f, sm(0.0f, 0.66f, k)) * (0.9f + 0.2f * rnd(61, j * 2 + s));
            const int i = std::min((int)(k * kTailJ), kTailJ - 1), n = 1500 + j * 2 + s;
            const V2 o = tail[i], z = tail[i + 1];
            const float a = std::atan2(z.y - o.y, z.x - o.x) + (s ? 0.44f : -0.44f) + 0.05f * std::sin(t * 4.0f + n);
            leaf(o, { o.x + std::cos(a) * len, o.y + std::sin(a) * len }, (int)(rnd(51, n) * 9.99f), 1.0f, 0.86f + 0.2f * rnd(58, n), cl((out - 0.15f - 0.2f * rnd(57, n)) / 0.5f), n, 1.0f);
        }
        const V2 f = tail[(int)(0.20f * kTailJ)];
        body(pBloom, 1, 1, 0.95f, [&](V2 o) { return V2{ f.x + o.x - 1128.0f, f.y + o.y - 1212.0f }; });
    }

    // ---- the tails of his coat, himself, his head
    const auto coat = [&](int id, V2 root, float way) {
        body(id, 14, 10, 1.0f, [&](V2 o) {
            const float d = sm(60.0f, 700.0f, std::hypot(o.x - root.x, o.y - root.y));
            return Held(Turn(o, root, way * d * (deg(8.0f) * q.cloth + deg(3.4f) * std::sin(t * 2.5f - d * 2.6f + way))), root, 0.0f, q);
        });
    };
    coat(pCoatR, { 940, 1110 }, -1.0f);
    coat(pCoatL, { 680, 1150 }, 1.0f);
    {                                                                                                                      // the sleeve of his other arm, as far as the lotus hides it
        constexpr int kN = 12;
        const V2 a = Him(kSleeve, q), z = Staff(kPalm, q);
        V2 v[kN];
        for (int i = 0; i < kN; ++i) { const float k = (float)i / (kN - 1); v[i] = { mix(a.x, z.x, k), mix(a.y, z.y, k) + 46.0f * std::sin(kPi * k) }; }
        Strip(p, pStalk, v, kN, him, [&](float k, float& w, float&) { w = mix(92.0f, 58.0f, k); Tint s; shade(v[(int)(k * (kN - 1) + 0.5f)], s, 0.6f); return Tint{ s.r * 0.16f, s.g * 0.36f, s.b * 0.22f }; });
    }
    const auto staff = [&](V2 o) { return Staff(o, q); };
    body(pArm, 3, 3, 1.0f, staff);
    body(pBody, 14, 24, 1.0f, [&](V2 o) {
        const float hang = sm(700.0f, 580.0f, o.x) * sm(1250.0f, 1550.0f, o.y);                                              // the long moss at his hip swings
        o.x += hang * (16.0f * std::sin(t * 2.7f - o.y * 0.006f) - 34.0f * q.cloth);
        return Him(o, q);
    });
    body(pHead, 1, 1, 1.0f, [&](V2 o) { return Held(o, kNeck, 0.0f, q); });
    {                                                                                                                      // his eye
        const V2 e = Held({ 822, 588 }, kNeck, 0.0f, q);
        const float stare = sm(0.30f, 0.46f, t) * (0.34f + 0.40f * (1.0f - burst) + 0.42f * draw + 0.4f * flash) * (1.0f - sm(0.5f, 0.8f, out));
        p.sprite(pRound, e, 40, 24, 0.2f, { 1.0f, 0.86f, 0.30f }, 0.60f * stare);
        p.sprite(pRound, e, 13, 8, 0.2f, { 1.0f, 0.97f, 0.74f }, 0.90f * stare);
    }
    p.sprite(pRound, pearl, 330, 330, 0, mix(kMint, kLeafGold, 0.35f), 0.34f * cl(glow) * live);
    body(pClaw, 2, 2, 0.94f, staff);
    body(pStaff, 6, 2, 1.0f, staff);
    body(pHand, 1, 1, 1.0f, staff);

    // ---- everything green is drawn to the lotus
    if (draw > 0.02f) {
        const float w = draw * (1.0f - sm(-0.08f, 0.0f, hit));
        for (int i = 0; i < 34; ++i) {
            const float life = 0.50f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 41 + i, kind = (int)(rnd(12, n) * 9.99f);
            const float a = rnd(9, n) * 2 * kPi + 2.3f * f, r = mix(620.0f + 520.0f * rnd(10, n), 46.0f, f * f), s = mix(0.62f, 0.16f, f) * (0.7f + 0.6f * rnd(11, n));
            const V2 o{ pearl.x + std::cos(a) * r, pearl.y + std::sin(a) * r * 0.82f };
            const float e = 0.95f * w * sm(0.0f, 0.25f, f) * sm(1.0f, 0.86f, f) * p.inside(o, true), b = 0.42f + 0.58f * f;
            Set(p, kLeafKinds[kind], o, a + 2.0f + 0.5f * std::sin(t * 9.0f + n), s, { b, b, b * 0.9f }, e);
            if (i % 2) p.sprite(pRound, { pearl.x + std::cos(a + 0.7f) * r * 0.9f, pearl.y + std::sin(a + 0.7f) * r * 0.74f }, 9, 9, 0, kLeafGold, 0.7f * e);
        }
        for (int i = 0; i < 6; ++i) {
            const float ph = t / 0.7f + i / 6.0f, f = ph - std::floor(ph), a = i * 1.1f + 2.4f * f, r = mix(720.0f, 60.0f, f);
            const V2 o{ pearl.x + std::cos(a) * r, pearl.y + std::sin(a) * r * 0.8f };
            p.sprite(pMist0 + i % 3, o, mix(430.0f, 110.0f, f), mix(150.0f, 50.0f, f), a + 1.2f, mix(kMoss, kLeafGold, 0.5f * f), 0.60f * w * std::sin(kPi * f) * p.inside(o, true));
        }
    }
    // ---- the pearl
    {
        const float g = cl(glow), s = 1.0f + 0.5f * flash + 0.12f * draw;
        p.sprite(pRound, pearl, 190 * s, 180 * s, 0, kMint, 0.50f * g);
        p.sprite(pRound, pearl, 84 * s, 70 * s, 0, { 0.95f, 1.0f, 0.95f }, 0.85f * g);
        if (hit > -0.02f) {
            p.sprite(pRound, pearl, 1500, 1350, 0, kLeafGold, 0.50f * flash * flash * live);
            p.sprite(pRound, pearl, 520, 520, 0, { 0.95f, 1.0f, 0.90f }, 0.80f * flash * flash * live);
        }
    }

    ribbons(true);
    meadow(3, 6);
    Haze(p, 17, 6, t * 1.2f, left, right, 1500, 1900, 900 * unit, 150 * unit, 2.8f, kMoss, mix(kMoss, { 0.52f, 0.58f, 0.28f }, 0.35f + 0.4f * spring), 0.30f * cl(air) * live, 300.0f * blast);       // lit mist before his roots

    // ---- petals and loose leaves: they whirl round him with the spring and sink slowly
    if (hit > -0.02f) for (int i = 0; i < 74; ++i) {
        const float x = std::max(hit - 0.10f * rnd(71, i), 0.0f), far_ = rnd(72, i), a = i * 2.4f + x * (2.6f - 1.3f * far_) + 1.5f * (1.0f - std::exp(-x * 4.0f)), r = (300.0f + 1350.0f * far_) * (1.0f - std::exp(-x * 5.0f)) * (1.0f + 0.5f * out), deep = std::sin(a);
        const V2 o{ 850.0f + std::cos(a) * r, 980.0f - 760.0f * (rnd(73, i) - 0.35f) + deep * r * 0.30f + 150.0f * x * x + 24.0f * std::sin(t * 3.0f + i) - 500.0f * out * out };
        const float s = (0.42f + 0.34f * rnd(74, i)) * (1.0f + 0.35f * deep), flip = std::cos(x * (4.0f + 4.0f * rnd(75, i)) + i * 2.0f), b = 0.62f + 0.30f * deep, over = std::hypot(o.x - 850.0f, o.y - 620.0f) < 330.0f && deep > 0.0f ? 0.0f : 1.0f;
        const int kind = i % 6 == 5 ? kLit[i % 10] : i % 3 == 0 ? pPetal2 : i % 3 == 1 ? pPetal1 : i % 2 ? pPetal2 : pPetal0;
        Set(p, kind, o, a * 1.3f + i + x * 2.0f, s, { b, b * 0.97f, b * 0.92f }, sm(0.0f, 0.08f, x) * over * (1.0f - sm(0.35f, 0.8f, out)) * p.inside(o, true), 1, 1, [&](V2 v) { return V2{ v.x, v.y * (0.30f + 0.70f * std::fabs(flip)) }; });
    }
    // pollen that drifts up all the while, thick with the spring
    for (int i = 0; i < 90; ++i) {
        const float life = 1.3f + 0.9f * rnd(81, i), ph = t / life + rnd(82, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ 850.0f + (rnd(83, n) - 0.5f) * 2300.0f + 40.0f * std::sin(t * 2.0f + n), mix(1850.0f, 300.0f, rnd(84, n)) - 260.0f * f };
        p.sprite(pRound, o, 7.0f + 5.0f * rnd(85, n), 7.0f + 5.0f * rnd(85, n), 0, i % 3 ? kLeafGold : kMint, (i < 40 ? 1.0f : spring) * 0.62f * cl(air * 1.6f) * std::sin(kPi * f) * p.inside(o, true));
    }

    // ---- mist at his feet, thrown aside by wings and blow; over him at the end
    const float lit = 0.40f + 0.60f * cl(air * 1.2f);
    Haze(p, 31, 9, t, left, right, ground + 30, ground - 160, 900 * unit, 130 * unit, 2.8f, { kDeep.r * lit * 1.6f, kDeep.g * lit * 1.6f, kDeep.b * lit * 1.6f }, { 0.17f * lit, 0.29f * lit, 0.14f * lit }, 0.55f * sm(0.0f, 0.3f, t) * live, 320.0f * blow + 400.0f * blast);
    if (out > 0.0f) Haze(p, 57, 10, t * 1.3f, left + 200, right - 200, ground - 100, top + 300, 900 * unit, 360 * unit, 1.6f, kDeep, kMoss, 0.70f * sm(0.0f, 0.5f, out) * (1.0f - 0.7f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::naturanthis
