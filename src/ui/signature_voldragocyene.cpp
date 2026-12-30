// ui/signature_voldragocyene.cpp: Voldragocyene, The Voltaicumulonimbus. Far lightning inside a thundercloud shows a small dark
// machine hanging there with its wings folded. The cloud begins to turn round it, it comes near and its wings of all kinds
// spread, the discs spin up at its hands, and between them the storm is drawn together into one ball of power. It draws
// back, throws itself forward, and the storm breaks out of both discs. It hovers, everything turning, and the cloud closes.
#include "signature_voldragocyene.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::voldragocyene {
namespace {
using namespace pen;
#include "voldragocyene_parts.inc"

constexpr float kOpen = 0.90f, kGather = 1.26f, kCut = 1.90f, kLeave = 2.82f;
constexpr float kAxis = 756.0f;                        // the left wings are the right ones, turned round this line
constexpr V2 kMid{ 745, 760 }, kOrb{ 810, 725 }, kElbow{ 950, 790 }, kLeft{ 372, 330 }, kRight{ 1165, 335 };
constexpr V2 kTop{ 950, 560 }, kSide{ 1050, 660 }, kPlume{ 1040, 810 }, kLow{ 860, 885 };
constexpr Tint kWhite{ 1, 1, 1 }, kLime{ 0.62f, 1.0f, 0.36f }, kGold{ 1.0f, 0.78f, 0.24f }, kHot{ 0.97f, 1.0f, 0.86f }, kVoid{ 0.012f, 0.014f, 0.008f };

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
// A strip of a picture along n points: side(i, middle, half width, along, look) says what it is there.
template <class F>
void Band(const Pen& p, int id, int n, float alpha, F&& side) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    p.dl->PrimReserve((n - 1) * 6, n * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i + 1 < n; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i < n; ++i) {
        V2 o, way; float w, along, e = 1.0f; Tint c;
        side(i, o, way, w, along, c, e);
        const float d = std::max(std::hypot(way.x, way.y), 0.001f), nx = -way.y / d * w, ny = way.x / d * w, u = (s[0] + 0.5f + (s[2] - 1.0f) * along) / kAtlasW;
        const ImU32 col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * e));
        p.dl->PrimWriteVtx(p.at({ o.x + nx, o.y + ny }), { u, (s[1] + 0.5f) / kAtlasH }, col);
        p.dl->PrimWriteVtx(p.at({ o.x - nx, o.y - ny }), { u, (s[1] + s[3] - 0.5f) / kAtlasH }, col);
    }
}

float Spring(float x) { return x <= 0.0f ? 0.0f : 1.0f - std::exp(-x * 7.0f) * (std::cos(x * 11.0f) + 0.55f * std::sin(x * 11.0f)); }
// The gear disc, seen aslant: `size` its half length, `slim` how much of its width shows, `lean` which way it leans.
void Gear(const Pen& p, V2 o, float size, float slim, float lean, float spin, Tint c, float alpha) {
    const float cs = std::cos(spin), sn = std::sin(spin), ca = std::cos(lean), sa = std::sin(lean);
    p.part(pDisc, 4, 4, c, alpha, [&](V2& v, float&, Tint&) {
        const float x = (v.x * cs - v.y * sn) / 220.0f * size * slim, y = (v.x * sn + v.y * cs) / 220.0f * size;
        v = { o.x + x * ca - y * sa, o.y + x * sa + y * ca };
    });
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
// Its colours: the wide glow, the light inside that, the edge of the core, the core.
struct Look { Tint wide, near_, edge, core; };
constexpr Look kGreen{ { 0.30f, 0.85f, 0.20f }, { 0.48f, 1.0f, 0.36f }, { 0.62f, 1.0f, 0.46f }, { 0.96f, 1.0f, 0.92f } }, kGilt{ { 1.0f, 0.60f, 0.12f }, { 1.0f, 0.70f, 0.24f }, { 1.0f, 0.80f, 0.36f }, { 1.0f, 0.97f, 0.86f } };
// One arm of it: a wide soft glow, a stronger one inside that, a white core; thick where it starts and nothing at its end.
template <int N>
void Arm(const Pen& p, const V2* v, float wide, float grown, float alpha, const Look& look) {
    const int n = std::clamp((int)(grown * (N - 1)) + 1, 5, N);
    const auto thin = [](float k) { return std::pow(1.0f - k, 0.75f); };
    // the glow: soft round lights that melt into each other along the great bends, so nothing folds at a corner
    const int kG = N > 40 ? 15 : 8;
    float run = 0;
    for (int i = 1; i < n; ++i) run += std::hypot(v[i].x - v[i - 1].x, v[i].y - v[i - 1].y);
    // while it is still short the lights stand close: then they are smaller and weaker, and always weaker where several bolts start
    const float young = sm(0.15f, 1.0f, grown);
    for (int i = 0; i < kG; ++i) {
        const float k = (i + 0.5f) / kG, z = std::max(wide * (0.8f + 2.6f * thin(k)) * (0.30f + 0.70f * young), 0.75f * run / kG);
        const float e = sm(1.05f, 0.55f, k) * young * cl(run / kG / (0.45f * z)) * (0.40f + 0.60f * sm(0.0f, 0.28f, k));
        const V2 o = v[std::min((int)(k * (n - 1)), n - 1)];
        p.sprite(pRound, o, z * 1.5f, z * 1.5f, 0, look.wide, 0.17f * alpha * e); p.sprite(pRound, o, z * 0.62f, z * 0.62f, 0, look.near_, 0.22f * alpha * e);
    }
    // where it is thick its smallest kinks are rounded off
    V2 c[N];
    for (int i = 0; i < n; ++i) {
        const V2 a = v[std::max(i - 1, 0)], b = v[std::min(i + 1, n - 1)];
        const float m = i == 0 || i == n - 1 ? 0.0f : 0.66f * cl(wide / 60.0f) * sm(0.75f, 0.35f, i / (n - 1.0f));
        c[i] = { mix(v[i].x, (a.x + b.x) * 0.5f, m), mix(v[i].y, (a.y + b.y) * 0.5f, m) };
    }
    Strip(p, pTrail, c, n, 0.80f * alpha, [&](float k, float& w, float&) { w = wide * 1.55f * thin(k); return look.edge; });
    Strip(p, pTrail, c, n, alpha, [&](float k, float& w, float&) { w = wide * thin(k); return look.core; });
}
// A whole bolt with `forks` branches; another `seed` is another shape.
void Bolt(const Pen& p, V2 a, V2 b, float wide, int seed, int forks, float grown, float alpha, const Look& look) {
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
        Arm<kF>(p, f, wide * 0.55f * std::pow(1.0f - k, 0.75f), cl((grown - k) / (1.0f - k) * 1.4f), 0.85f * alpha, look);
    }
    Arm<kN>(p, v, wide, grown, alpha, look);
}
// Cloud that boils up: soft puffs, each its own way.
void Boil(const Pen& p, int seed, int count, float t, V2 o, float spread, float tall, float r0, float r1, float life, Tint a, Tint b, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 37 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), side = k * 2.0f - 1.0f, z = mix(r0, r1, std::sqrt(f)) * (0.75f + 0.5f * g);
        const V2 at{ o.x + side * spread * (0.80f + 0.30f * f) + 50.0f * std::sin(t * 1.7f + i * 2.1f) * f, o.y - tall * f * (0.6f + 0.7f * g) };
        p.sprite(pSmoke0 + (n & 1), at, z, z * 1.1f, k * 6.3f + side * 0.9f * f, mix(a, b, g), alpha * std::pow(std::sin(kPi * std::pow(f, 0.75f)), 1.2f) * p.inside(at, false));
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kCut, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.84f, 1.0f, out)), black = sm(0.40f, 0.78f, out), live = 1.0f - black, him = 1.0f - sm(0.52f, 0.84f, out);
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), over = sm(-0.02f, 0.05f, hit), blast = over * std::exp(-after * 2.0f);
    const float open = Spring(t - kOpen), close_ = sm(kOpen - 0.12f, kOpen + 0.30f, t), gust = t > kOpen ? std::exp(-(t - kOpen) * 3.4f) : 0.0f;
    const float gather = sm(kGather, kCut - 0.10f, t) * (1.0f - over), drop = sm(-0.12f, 0.04f, hit);
    const int beat = (int)std::floor(t * 21.0f);           // lightning has a new shape every two or three frames
    // lightning far off in the cloud, before he is near
    const auto wink = [&](float at, float len) { const float x = t - at; return x < 0.0f ? 0.0f : std::exp(-x / len) * (0.75f + 0.25f * std::sin(x * 90.0f)); };
    const float distant = (wink(0.20f, 0.10f) + 0.75f * wink(0.46f, 0.08f) + 0.9f * wink(0.80f, 0.12f)) * (1.0f - close_ * 0.7f);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 5.0f * gust * close_ + 17.0f * flash * flash + 5.0f * gather * gather;
    p.size = 0.300f + 0.045f * sm(0.0f, 0.9f, t) + 0.295f * close_ + 0.018f * sm(1.2f, 1.8f, t) - 0.075f * gather + 0.075f * drop + 0.20f * drop * std::exp(-after * 5.0f) - 0.020f * sm(0.0f, 0.8f, hit) - 0.05f * sm(0.0f, 0.95f, out);
    p.midx = kMid.x - s * std::sin(t * 83.0f); p.midy = kMid.y - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * (0.505f + 0.05f * drop * std::exp(-after * 5.0f));
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u), deep = 1.0f / (0.42f + 0.58f * close_);

    // ---- he hangs in the air; all of him tilts as one
    const float bob = 13.0f * std::sin(t * 2.7f) + 34.0f * gather - 30.0f * drop * std::exp(-after * 2.4f), tilt = deg(1.4f) * std::sin(t * 1.7f) - deg(3.0f) * gather + deg(4.0f) * drop * std::exp(-after * 2.2f);
    const auto placed = [&](V2 v) { v = Turn(v, kMid, tilt); return V2{ v.x, v.y + bob }; };
    // each wing turns about its root, is drawn in while folded, and its tip comes after
    const float slow = sm(kOpen + 0.35f, kOpen + 0.75f, t) * (1.0f - gather), folded = 1.0f - open;
    const auto wing = [&](V2 v, V2 root, float fold, float beat, float ph, float in) {
        const float far = std::hypot(v.x - root.x, v.y - root.y), w = sm(10.0f, 130.0f, far);
        const float raise = beat * (-gather + 1.7f * drop * std::exp(-after * 2.8f) + 0.26f * slow * std::sin((t - 1.2f) * 4.2f + ph));
        const float lag = beat * (0.9f * gust * open * std::sin((t - kOpen) * 10.0f + ph) + 0.6f * gather - 1.1f * drop * std::exp(-after * 3.0f) * std::cos(after * 7.0f) + 0.2f * slow * std::sin((t - 1.4f) * 4.2f + ph));
        V2 q{ root.x + (v.x - root.x) * (1.0f - in * folded * w), v.y };
        q = Turn(q, root, (fold * folded + raise) * w);
        return Turn(q, root, lag * sm(120.0f, 480.0f, far));
    };
    const float arm = -deg(9.0f) * gather - deg(15.0f) * drop * (0.45f + 0.55f * std::exp(-after * 2.0f)) + deg(2.0f) * std::sin(t * 2.3f) + deg(16.0f) * folded;
    const auto armed = [&](V2 v) { return placed(Turn(v, kElbow, arm * sm(20.0f, 90.0f, std::hypot(v.x - kElbow.x, v.y - kElbow.y)))); };
    const V2 discL = placed({ kLeft.x + 60.0f * folded, kLeft.y + 60.0f * folded }), discR = armed(kRight), heart = placed(kMid);

    // ---- the thundercloud, lit from inside
    const float storm = (0.40f * sm(0.05f, 0.4f, t) + 0.26f * close_ + 0.30f * over) * live, lit = distant + 0.45f * gather * (0.6f + 0.4f * std::sin(t * 51.0f)) + 1.1f * flash;
    Air(p, pRound, { 745, 720 }, 1500 * deep, 1080 * deep, mix({ 0.07f, 0.09f, 0.045f }, { 0.13f, 0.17f, 0.07f }, close_), 0.95f * cl(storm * 1.5f));
    Air(p, pRound, { 745 + 500 * std::sin(t * 5.0f), 420 }, 900 * deep, 640 * deep, { 0.42f, 0.62f, 0.26f }, 0.75f * cl(lit) * live);
    Haze(p, 5, 10, t * 0.8f, wideL + 250, wideR - 200, ground - 200, ceil_ + 60, 760 * deep, 300 * deep, 2.9f, mix({ 0.13f, 0.15f, 0.10f }, { 0.50f, 0.62f, 0.34f }, cl(lit)), mix({ 0.07f, 0.09f, 0.10f }, { 0.34f, 0.40f, 0.20f }, cl(lit)), 0.85f * storm, 380.0f * (blast + 0.6f * gust * close_), true);
    // the far flashes: the cloud lights up behind him, and a fork stands in it
    if (distant > 0.02f) {
        const float side = t < 0.45f ? -1.0f : t < 0.79f ? 1.0f : -0.5f;
        p.sprite(pRound, { 745.0f + 420.0f * side, 520 }, 2100, 1500, 0, { 0.46f, 0.66f, 0.30f }, 0.62f * distant);
        Bolt(p, { 745.0f + 900.0f * side, ceil_ - 150 }, { 745.0f + 420.0f * side, 1750 }, 100.0f, 900 + beat * 31, 3, 1.0f, cl(1.5f * distant), kGreen);
    }
    if (over > 0.0f) p.sprite(pRays, heart, 1050 + 350 * flash, 1050 + 350 * flash, 0.05f * t, { 0.66f, 0.90f, 0.40f }, (0.14f + 0.50f * flash) * over * live);

    const float swirl = sm(0.25f, 1.0f, t) * live, fast = t * 1.5f + 2.6f * std::pow(cl((t - 0.8f) / 1.1f), 2.0f);
    const Tint dark_ = mix({ 0.15f, 0.21f, 0.15f }, { 0.44f, 0.64f, 0.30f }, cl(0.8f * lit + 0.22f * close_ + 0.36f * over)), pale_ = mix({ 0.36f, 0.48f, 0.30f }, { 0.82f, 1.06f, 0.54f }, cl(0.8f * lit + 0.22f * close_ + 0.36f * over));
    const auto wheel = [&](bool front) {
        for (int j = 0; j < 3; ++j) for (int i = 0; i < 9; ++i) {
            const float a = fast * (1.0f - 0.16f * j) + 2.0f * kPi * (i + 0.6f * rnd(140 + j, i)) / 9.0f, depth = std::sin(a), show = front ? sm(0.0f, 0.45f, depth) : sm(0.10f, -0.35f, depth);
            if (show <= 0.01f) continue;
            const float rx = (880.0f + 330.0f * j) * (1.0f - 0.14f * gather + 0.35f * blast), z = (260.0f + 130.0f * rnd(150 + j, i)) * (1.0f + 0.20f * depth);
            const V2 o{ 755.0f + std::cos(a) * rx, 1240.0f - 330.0f * j + depth * rx * (front ? 0.24f : 0.30f) };
            if (front && o.y < 1130.0f) continue;                                  // nothing thick over his face
            p.sprite(pSmoke0 + ((i + j) & 1), o, z * 1.7f, z * 0.72f, 0.5f * std::cos(a), mix(dark_, pale_, rnd(160 + j, i)), (front ? 0.50f - 0.22f * flash : 0.80f) * show * swirl * (0.55f + 0.45f * close_) * p.inside(o, true));
        }
    };
    Boil(p, 171, 16, t, { 755, 1500 }, 1100.0f, 1500.0f, 260.0f, 620.0f, 1.9f, dark_, pale_, 0.55f * (0.35f + 0.45f * close_ + 0.35f * over) * live);
    Boil(p, 176, 14, t * 0.9f, { -520, 1550 }, 720.0f, 1600.0f, 300.0f, 620.0f, 2.0f, dark_, pale_, 0.80f * (0.35f + 0.45f * close_ + 0.35f * over) * live);
    wheel(false);
    // light stands on him from behind, and rises off him as mist
    const float power = (0.24f * close_ + 0.50f * gather + 0.72f * over * (0.8f + 0.2f * std::sin(after * 9.0f))) * live * (1.0f - sm(0.0f, 0.6f, out));
    p.sprite(pRound, heart, 1000, 1050, 0, { 0.30f, 0.62f, 0.18f }, 0.60f * power);
    p.sprite(pRays, { heart.x, heart.y - 100.0f }, 1150, 1150, -0.10f * t, { 0.72f, 0.95f, 0.42f }, 0.42f * power);
    Boil(p, 181, 16, t * 1.2f, { heart.x, heart.y + 420.0f }, 640.0f, 1250.0f, 170.0f, 400.0f, 1.1f, { 0.26f, 0.52f, 0.14f }, { 0.74f, 0.94f, 0.40f }, 0.62f * power);

    // ---- the power he draws together between his discs, over his head
    const V2 core{ (discL.x + discR.x) * 0.5f, (discL.y + discR.y) * 0.5f + 10.0f };
    const float ball = sm(kGather - 0.16f, kCut - 0.06f, t) * (1.0f - sm(0.0f, 0.10f, hit)) + 0.62f * sm(0.34f, 0.62f, hit) * (1.0f - sm(0.0f, 0.45f, out)), throb = 0.90f + 0.10f * std::sin(t * 47.0f);
    if (ball > 0.01f) {
        for (int i = 0; i < 20; ++i) {                                             // cloud is dragged into it from all sides, round and round
            const float ph = t / 0.55f + rnd(191, i), f = ph - std::floor(ph), a = 6.28f * rnd(192, i) + 3.4f * f, far_ = (1.0f - f) * (620.0f + 320.0f * rnd(193, i)) + 40.0f, z = mix(210.0f, 60.0f, f);
            const V2 o{ core.x + std::cos(a) * far_, core.y + std::sin(a) * far_ * 0.62f };
            p.sprite(pSmoke0 + (i & 1), o, z * 1.35f, z * 0.80f, a + 1.57f, mix({ 0.30f, 0.52f, 0.18f }, { 0.90f, 1.20f, 0.60f }, f), 0.75f * ball * std::sin(kPi * std::pow(f, 1.3f)) * live * p.inside(o, true));
        }
        const float z = (90.0f + 230.0f * ball) * throb;
        p.sprite(pRound, core, z * 3.4f, z * 2.8f, 0, { 0.34f, 0.80f, 0.20f }, 0.62f * ball * live);
        p.sprite(pRays, core, z * 2.6f, z * 2.6f, 1.7f * t, kLime, 0.75f * ball * live); p.sprite(pRays, core, z * 2.0f, z * 2.0f, -2.3f * t, kGold, 0.60f * ball * live);
        p.sprite(pRound, core, z * 1.25f, z * 1.25f, 0, kLime, 0.85f * ball * live); p.sprite(pRound, core, z * 0.70f, z * 0.70f, 0, kHot, ball * live);
    }

    // ---- light on him
    const float seen = 0.24f + 0.42f * distant * (1.0f - close_) + 0.51f * close_ - 0.18f * gather + 0.26f * over, spark = 0.80f + 0.20f * std::sin(t * 53.0f) * std::sin(t * 31.0f);
    const auto shade = [&](V2 at) {
        const float a = std::hypot(at.x - discL.x, at.y - discL.y), b = std::hypot(at.x - discR.x, at.y - discR.y);
        const float glow = (0.12f * close_ + 0.50f * gather * spark + 0.20f * over) * (std::exp(-a / 230.0f) + 0.8f * std::exp(-b / 190.0f)) + 0.36f * flash * std::exp(-std::hypot(at.x - heart.x, at.y - heart.y) / 900.0f), k = seen * (1.0f - 0.75f * sm(0.0f, 0.6f, out));
        return Tint{ cl((k + 0.80f * glow) * live), cl((k * 0.97f + glow) * live), cl((k * 0.92f + 0.52f * glow) * live) };
    };

    // ---- the bands that trail from him, behind
    const auto band = [&](V2 root, float dir, float len, float wide, float ph) {
        constexpr int kN = 20;
        V2 v[kN];
        V2 o = root;
        const float wind = 0.6f * gust * open + 0.55f * drop * std::exp(-after * 2.0f);
        for (int i = 0; i < kN; ++i) {
            v[i] = o;
            const float k = i / (kN - 1.0f), a = dir + (0.34f + 0.3f * wind) * k * std::sin(t * 3.4f - k * 4.0f + ph) + wind * k * std::sin(ph * 3.0f) + 0.5f * k * k * std::sin(ph * 2.0f + 0.6f) - 0.35f * gather * k * (dir > 1.57f ? -1.0f : 1.0f);
            o = { o.x + std::cos(a) * len / (kN - 1), o.y + std::sin(a) * len / (kN - 1) };
        }
        Band(p, pBand, kN, him, [&](int i, V2& q, V2& way, float& w, float& along, Tint& c, float&) {
            const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, kN - 1)];
            along = i / (kN - 1.0f); q = v[i]; way = { z.x - a.x, z.y - a.y }; w = 0.5f * wide * (0.62f + 0.38f * sm(0.0f, 0.3f, along)) * (1.0f - 0.90f * sm(0.62f, 1.0f, along)); c = shade(q); c = { cl(c.r * 1.15f), cl(c.g * 0.80f), cl(c.b * 0.55f) };
        });
    };
    const float grown = 0.62f + 0.38f * open;
    for (int i = 0; i < 6; ++i) { const float k = (i - 2.5f) / 2.5f; band(placed({ 735.0f + 120.0f * k, 1010.0f - 26.0f * std::fabs(k) }), deg(91.0f - 40.0f * k), (430.0f + 150.0f * rnd(81, i)) * grown, 40.0f + 10.0f * rnd(82, i), i * 1.9f + 0.4f); }

    // ---- the wings
    struct Kind { int id; V2 root; float fold, beat, ph, in; int nx, ny; };
    constexpr Kind kWings[4] = { { pFeath, kPlume, -0.55f, 0.10f, 0.9f, 0.45f, 10, 12 }, { pMid, kSide, -0.70f, 0.13f, 0.4f, 0.45f, 12, 8 }, { pTop, kTop, -0.42f, 0.17f, 0.0f, 0.50f, 14, 14 }, { pGear, kLow, 0.30f, -0.10f, 1.4f, 0.40f, 12, 14 } };
    for (int flip = 1; flip >= 0; --flip)
        for (const Kind& w : kWings)
            p.part(w.id, w.nx, w.ny, kWhite, him, [&](V2& v, float&, Tint& c) { V2 q = wing(v, w.root, w.fold, w.beat, w.ph, w.in); if (flip) q.x = 2.0f * kAxis - q.x; v = placed(q); c = shade(v); if (flip) c = { c.r * 0.86f, c.g * 0.88f, c.b * 0.90f }; });

    // ---- himself: cloth and tubes behind his arms, then his body, then the arm
    for (int flip = 1; flip >= 0; --flip) p.part(pBack, 4, 4, kWhite, him, [&](V2& v, float&, Tint& c) { if (flip) v.x = 2.0f * kAxis - v.x; v = placed(v); c = shade(v); const float k = flip ? 0.50f : 0.85f; c = { c.r * k, c.g * k, c.b * k }; });
    p.part(pBody, 10, 16, kWhite, him, [&](V2& v, float&, Tint& c) { v = placed(v); c = shade(v); });
    p.part(pArmR, 8, 12, kWhite, him, [&](V2& v, float&, Tint& c) { v = armed(v); c = shade(v); });
    const float pulse = (0.25f * close_ + 0.55f * gather * spark + 0.5f * flash + 0.12f * over) * (1.0f - sm(0.6f, 0.9f, out));
    p.sprite(pRound, placed(kOrb), 150, 170, 0, kLime, 0.40f * pulse);

    // ---- the discs at his hands. They turn, faster and faster.
    const float turn = 1.3f * t + 5.5f * sm(kGather, kCut + 0.2f, t) + 2.2f * after, ring = 0.20f + 0.62f * close_ + 0.10f * gather + 0.12f * flash;
    const auto disc = [&](V2 o, float size, float slim, float lean, float spin) {
        const float g = (0.18f * close_ + 0.50f * gather * spark + 0.30f * over + 0.4f * flash) * live;
        p.sprite(pRound, o, size * 1.75f, size * 1.75f, 0, kLime, 0.55f * g);
        Gear(p, o, size, slim, lean, spin, { cl(ring * live), cl(ring * live), cl(ring * 0.94f * live) }, him);
        p.sprite(pRound, o, size * 0.55f, size * 0.55f, 0, kHot, 0.60f * g);
    };
    disc(discL, 205.0f * (0.55f + 0.45f * open), 0.70f, deg(40.0f) + tilt, turn);
    disc(discR, 140.0f * (0.55f + 0.45f * open), 0.60f, deg(115.0f) + tilt + arm, -turn * 1.3f);

    // ---- lightning: from disc to disc while it gathers, then out of both
    const float arc = sm(kGather + 0.02f, kGather + 0.20f, t) * (1.0f - sm(-0.02f, 0.10f, hit)), hum = 0.80f * sm(0.40f, 0.50f, after) * (1.0f - sm(0.0f, 0.3f, out));
    const auto leap = [&](V2 a, V2 b, float wide, int seed, float often, float alpha, const Look& look) { const float on = rnd(seed, beat); if (on < often) Bolt(p, a, b, wide, seed * 7 + beat * 13, 1, 1.0f, alpha * (0.65f + 0.35f * on / often), look); };
    leap(discL, placed({ 1040, 290 }), 34.0f, 100, 0.85f * arc + 0.40f * hum, std::max(arc, hum), kGreen);
    leap(discR, placed({ 500, 280 }), 30.0f, 111, 0.80f * arc + 0.40f * hum, std::max(arc, hum), kGreen);
    leap(discL, placed(kOrb), 24.0f, 122, 0.60f, 0.9f * arc, kGilt); leap(discR, placed(kOrb), 22.0f, 133, 0.60f, 0.9f * arc, kGilt);
    leap(discL, core, 40.0f, 144, 0.95f * ball, cl(1.4f * ball), kGreen); leap(discR, core, 38.0f, 155, 0.95f * ball, cl(1.4f * ball), kGilt); leap(core, placed({ 800, 560 }), 26.0f, 166, 0.5f * ball, ball, kGreen);
    const float strike = hit > -0.02f ? (1.0f - sm(0.33f, 0.46f, hit)) * (hit < 0.06f ? 1.0f : 0.55f + 0.45f * rnd(77, beat)) * live : 0.0f;
    if (strike > 0.02f) {
        const float grown = sm(-0.02f, 0.06f, hit);
        struct Ray { float turn, len, wide; bool gilt; };
        constexpr Ray kRays_[] = { { 158, 1250, 84, false }, { 212, 1050, 58, true }, { 262, 800, 54, false }, { 118, 1000, 46, true } };
        for (int n = 0; n < 2; ++n) for (int i = 0; i < 4; ++i) {
            // the great one always burns, the lesser ones come and go
            if (i && hit > 0.06f && rnd(310 + i + n * 50, beat) < 0.28f) continue;
            const Ray& r = kRays_[i];
            const V2 o = n ? discR : discL;
            const float a = deg(n ? 180.0f - r.turn : r.turn) + 0.16f * (rnd(320 + i + n * 50, beat) - 0.5f);
            Bolt(p, o, { o.x + std::cos(a) * r.len, o.y + std::sin(a) * r.len }, r.wide * (n ? 0.9f : 1.0f), 500 + n * 400 + i * 97 + beat * 31, i ? 2 : 3, grown, strike, r.gilt != (n == 1 && i == 2) ? kGilt : kGreen);
        }
    }

    // ---- the storm breaks
    if (over > 0.0f) {
        p.sprite(pRound, heart, 1500, 1200, 0, { 0.80f, 1.0f, 0.60f }, 0.08f * flash * flash * live);
        p.sprite(pRays, core, 700 + 1500 * (1.0f - flash), 700 + 1500 * (1.0f - flash), 0.4f * t, kHot, 0.55f * flash * live);
        for (int j = 0; j < 2; ++j) {
            const float x = after - 0.07f * j, e = std::exp(-x * 4.6f);
            if (x <= 0.0f || e < 0.03f) continue;
            constexpr int kN = 41;
            V2 v[kN];
            const float rr = 2300.0f * (1.0f - std::exp(-x * 3.6f));
            for (int i = 0; i < kN; ++i) { const float a = 2.0f * kPi * i / (kN - 1); v[i] = { 755.0f + std::cos(a) * rr, 1420.0f + std::sin(a) * rr * 0.16f }; }
            Strip(p, pTrail, v, kN, 0.80f * e * live, [&](float k, float& w, float& al) { w = 90.0f + 480.0f * x; al = sm(0.12f, 0.65f, std::fabs(std::sin(k * 2.0f * kPi))); return j ? kGold : kLime; });
        }
        for (int i = 0; i < 44; ++i) {
            const V2 c = i & 1 ? discL : discR;
            const float a = rnd(61, i) * 2 * kPi, r = 260.0f + 900.0f * rnd(62, i), k = 1.0f - std::exp(-after * 6.5f), z = 9.0f * (0.5f + rnd(64, i));
            const V2 o{ c.x + std::cos(a) * r * k, c.y + std::sin(a) * r * k + 260.0f * after * after };
            p.sprite(pRound, o, z, z, 0, i % 3 ? kLime : kGold, 0.9f * (1.0f - sm(0.40f, 1.0f, after)) * live * p.inside(o, true));
        }
    }

    // ---- cloud below him, and over all of it at the end
    wheel(true);
    Boil(p, 201, 12, t * 1.1f, { 755, 1640 }, 1250.0f, 420.0f, 230.0f, 430.0f, 1.5f, dark_, pale_, (0.45f + 0.35f * over) * sm(0.0f, 0.4f, t) * live);
    const float low = 0.30f + 0.24f * close_ + 0.30f * over + 0.30f * cl(lit);
    Haze(p, 23, 8, t * 0.9f, wideL, wideR, 1500, 1250, 950, 170, 2.6f, dark_, pale_, (0.38f + 0.20f * over) * (1.0f - 0.5f * flash) * sm(0.0f, 0.3f, t) * live, 380.0f * blast);
    Haze(p, 31, 13, t, wideL, wideR, ground + 70, ground - 120 * deep, 800 * deep, 180 * deep, 2.8f, { 0.52f * low, 0.62f * low, 0.36f * low }, { 0.24f * low, 0.31f * low, 0.26f * low }, 0.90f * sm(0.0f, 0.3f, t) * live, 420.0f * (blast + 0.8f * gust * close_));
    const float closing = sm(0.04f, 0.56f, out);
    if (closing > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 200, 850, 360, 1.6f, { 0.15f, 0.18f, 0.10f }, { 0.07f, 0.09f, 0.07f }, 0.75f * closing * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::voldragocyene
