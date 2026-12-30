// ui/signature_garupegrim.cpp: Garupegrim. Black feathers sink through a red dusk; far off something hangs folded in its
// own wings. One great feather falls past close before us, and behind it he beats his wings open: the eyes in them wake
// one after another, look about, and find us. The scythe on his wing gathers a red star, he drops on us, and it cuts the
// dark crosswise. The eyes close again one by one, his mask's own last.
#include "signature_garupegrim.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::garupegrim {
namespace {
using namespace pen;
#include "garupegrim_parts.inc"

constexpr float kOpen = 0.92f;                         // his wings open
constexpr float kWake[4] = { 1.18f, 1.26f, 1.33f, 1.39f };
constexpr float kGather = 1.46f, kCut = 1.92f;
constexpr float kLeave = 2.74f;
constexpr V2 kMid{ 690, 790 }, kLeft{ 440, 775 }, kRight{ 610, 890 }, kNeck{ 565, 775 }, kStar{ 311, 752 }, kPelvis{ 480, 1080 }, kStaff{ 250, 992 };
constexpr V2 kEye[4] = { { 387, 555 }, { 919, 846 }, { 831, 936 }, { 717, 963 } };
constexpr Tint kWhite{ 1, 1, 1 }, kRed{ 0.95f, 0.10f, 0.20f }, kRose{ 1.0f, 0.34f, 0.46f }, kHot{ 1.0f, 0.90f, 0.92f }, kNight{ 0.05f, 0.20f, 0.27f }, kDusk{ 0.24f, 0.02f, 0.07f }, kVoid{ 0.016f, 0.004f, 0.010f };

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
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }
V2 mixv(V2 a, V2 b, float k) { return { mix(a.x, b.x, k), mix(a.y, b.y, k) }; }
// How he holds himself. Each wing turns about its shoulder, folds (`in` 1 = drawn close) and its tip lags behind.
struct Bird { float left = 0, right = 0, in = 0, lagL = 0, lagR = 0, legs = 0, kick = 0; };
V2 Bent(V2 v, const Bird& b) {
    // the left wing, with the scythe
    float w = sm(462.0f, 330.0f, v.x) + sm(700.0f, 600.0f, v.y) * sm(560.0f, 440.0f, v.x) * (1.0f - sm(462.0f, 330.0f, v.x));
    w = std::max(w, sm(735.0f, 640.0f, v.y) * (v.x < 1000.0f ? 1.0f : 0.0f) * sm(1000.0f, 960.0f, v.x));
    if (w > 0.0f) {
        const float far = std::hypot(v.x - kLeft.x, v.y - kLeft.y);
        V2 q{ kLeft.x + (v.x - kLeft.x) * (1.0f - 0.36f * b.in), v.y };
        q = Turn(q, kLeft, b.left + b.lagL * sm(200.0f, 750.0f, far));
        return mixv(v, q, w);
    }
    w = sm(600.0f, 720.0f, v.x) * (1.0f - sm(1085.0f, 1100.0f, v.y));
    if (w > 0.0f) {
        const float far = std::hypot(v.x - kRight.x, v.y - kRight.y);
        V2 q{ kRight.x + (v.x - kRight.x) * (1.0f - 0.44f * b.in), v.y };
        q = Turn(q, kRight, b.right + b.lagR * sm(150.0f, 700.0f, far));
        return mixv(v, q, w);
    }
    w = sm(1010.0f, 1110.0f, v.y);                     // his talons, thrust at us
    if (w > 0.0f) {
        const V2 hip{ 520, 1020 };
        V2 q{ hip.x + (v.x - hip.x) * (1.0f + b.kick), hip.y + (v.y - hip.y) * (1.0f + b.kick) };
        return mixv(v, Turn(q, hip, b.legs), w);
    }
    return v;
}
float Spring(float x) { return x <= 0.0f ? 0.0f : 1.0f - std::exp(-x * 8.0f) * (std::cos(x * 13.0f) + 0.45f * std::sin(x * 13.0f)); }
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float mat, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float bx = mat + ds.y * 0.044f;                                            // his own middle on the middle of the mat
    const float hit = t - kCut, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.86f, 1.0f, out)), black = sm(0.42f, 0.78f, out), live = 1.0f - black;
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 6.0f), blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.0f), over = sm(-0.01f, 0.05f, hit), sunk = 1.0f - sm(0.10f, 0.66f, out);
    const float open = Spring(t - kOpen), gust = t > kOpen ? std::exp(-(t - kOpen) * 3.4f) : 0.0f, gather = sm(kGather, kCut - 0.05f, t) * (1.0f - over), drop = sm(-0.10f, 0.05f, hit);
    // wings: folded, flung open, held high while he gathers, struck down at the cut, then slow
    const float hover = std::sin((t - 1.2f) * 4.4f), slow = sm(kOpen + 0.3f, kOpen + 0.7f, t) * (1.0f - gather) * (1.0f - 0.45f * over);
    Bird b;
    const float lift = 0.20f * sm(kGather, kCut - 0.10f, t) * (1.0f - drop), down = 0.30f * drop * std::exp(-after * 3.2f);
    b.in = 1.0f - open - 0.10f * gather + 0.05f * slow * hover;
    b.left = deg(-34.0f) * (1.0f - open) + lift - 0.75f * down + 0.050f * slow * hover;
    b.right = deg(40.0f) * (1.0f - open) - lift + down - 0.060f * slow * hover;
    b.lagL = -0.20f * gust * std::sin((t - kOpen) * 11.0f) + 0.24f * down + 0.05f * slow * std::sin((t - 1.4f) * 4.4f);
    b.lagR = 0.24f * gust * std::sin((t - kOpen) * 11.0f) - 0.26f * down - 0.06f * slow * std::sin((t - 1.4f) * 4.4f);
    b.legs = deg(10.0f) * (1.0f - open) - deg(5.0f) * gather + deg(7.0f) * drop + deg(1.5f) * std::sin(t * 2.1f);
    b.kick = -0.10f * gather + 0.16f * drop * (0.45f + 0.55f * std::exp(-after * 2.5f));

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 6.0f * gust * sm(kOpen, kOpen + 0.05f, t) + 17.0f * flash * flash + 5.0f * gather * gather;
    p.size = 0.700f + 0.045f * sm(0.0f, 0.9f, t) + 0.120f * open + 0.030f * sm(1.1f, 1.8f, t) - 0.040f * gather + 0.125f * drop - 0.030f * sm(0.0f, 0.7f, hit) - 0.05f * sm(0.0f, 0.95f, out);
    p.midx = kMid.x - s * std::sin(t * 83.0f); p.midy = kMid.y + 50.0f - 74.0f * open - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);
    const float bob = 16.0f * std::sin(t * 2.6f) - 46.0f * gather + 40.0f * drop * std::exp(-after * 2.4f), tilt = deg(-4.0f) * gather + deg(5.0f) * drop * std::exp(-after * 2.0f) + deg(1.2f) * std::sin(t * 1.5f);
    const auto placed = [&](V2 v) { v = Turn(v, kMid, tilt); return V2{ v.x, v.y + bob }; };
    const auto whole = [&](V2 v) { return placed(Bent(v, b)); };

    // ---- the dusk behind him
    const float storm = (0.30f * sm(0.05f, 0.4f, t) + 0.34f * open + 0.30f * over) * live;
    Air(p, pRound, { 690, 850 }, 2100, 1500, mix({ 0.10f, 0.02f, 0.05f }, { 0.20f, 0.03f, 0.08f }, over), 0.95f * cl(storm * 1.5f));
    Air(p, pRound, placed({ 640, 800 }), 900, 780, { 0.10f, 0.42f, 0.52f }, (0.10f + 0.24f * open + 0.10f * over) * sm(0.1f, 0.5f, t) * sunk);
    Haze(p, 5, 9, t * 0.9f, wideL + 250, wideR - 200, 1300, ceil_ + 80, 900, 330, 2.9f, kDusk, kNight, 0.95f * storm, 420.0f * (blast + 0.6f * gust * open), true);
    // red and blue-green mist that rolls up about him from the ground, and curls in as he gathers
    const float bank = (0.30f * sm(0.05f, 0.5f, t) + 0.36f * open + 0.30f * over) * live;
    Haze(p, 11, 12, t * 1.1f, wideL + 100, wideR - 100, ground - 60, ground - 760, 820, 300, 2.4f, { 0.50f, 0.05f, 0.12f }, { 0.07f, 0.24f, 0.30f }, 0.80f * bank, 520.0f * (blast + 0.7f * gust * open));
    for (int i = 0; i < 18; ++i) {
        const float ph = t * (0.50f + 0.12f * rnd(201, i)) + rnd(202, i), f = ph - std::floor(ph), a = i * 2.4f + 1.5f * f + 1.1f * t * (0.4f + 0.6f * gather), r = mix(980.0f, 420.0f, f) * (1.0f - 0.35f * gather) * (1.0f + 0.7f * blast);
        const V2 c = placed({ 620, 860 }), o{ c.x + std::cos(a) * r * 1.15f, c.y + std::sin(a) * r * 0.78f };
        p.sprite(pMist0 + i % 3, o, 470, 170, a + kPi * 0.5f, i % 3 ? Tint{ 0.62f, 0.08f, 0.17f } : Tint{ 0.10f, 0.36f, 0.44f }, 0.42f * std::sin(kPi * f) * (0.5f * open + 0.45f * gather + 0.4f * over) * sunk * p.inside(o, true));
    }
    if (over > 0.0f) p.sprite(pRays, placed(kStar), 1250 + 500 * flash, 1250 + 500 * flash, 0.05f * t, { 0.85f, 0.12f, 0.22f }, (0.22f + 0.55f * flash) * over * sunk);

    // ---- feathers: they sink; the wings scatter them; before the cut they are drawn in, then flung away
    const auto feathers = [&](int from, int to, bool front) {
        for (int i = from; i < to; ++i) {
            const float seed = rnd(41, i), life = 2.6f + 1.4f * rnd(42, i), f = std::fmod(t / life + seed, 1.0f), far = 0.55f + 0.75f * rnd(43, i);
            V2 o{ mix(wideL + 80, wideR - 80, rnd(44, i)) + 90.0f * std::sin(t * 1.7f + i), mix(ceil_ - 120, ground + 120, f) };
            const V2 c = placed({ 620, 830 });
            V2 d{ o.x - c.x, o.y - c.y };
            const float r = std::max(std::hypot(d.x, d.y), 60.0f), push = 520.0f * (1.0f - std::exp(-std::max(t - kOpen, 0.0f) * 7.0f)) * std::exp(-std::max(t - kOpen, 0.0f) * 1.6f) * std::exp(-r / 900.0f) + 900.0f * (1.0f - std::exp(-after * 6.0f)) * std::exp(-r / 1100.0f) - 0.30f * r * gather;
            const float swirl = 0.55f * gather + 0.9f * after * std::exp(-after);
            o = Turn({ o.x + d.x / r * push, o.y + d.y / r * push }, c, swirl);
            const float a = 1.2f * std::sin(t * 1.9f + i * 2.3f) + i + 5.0f * after * (rnd(45, i) - 0.5f), roll = 0.35f + 0.65f * std::fabs(std::cos(t * 2.4f + i));
            const float e = sm(0.0f, 0.12f, f) * sm(1.0f, 0.88f, f) * sm(0.0f, 0.3f, t) * live, k = far * (front ? 1.15f : 0.75f);
            Set(p, i % 2 ? pFea : pFeb, o, a, k, mix({ 0.24f, 0.13f, 0.20f }, { 0.80f, 0.34f, 0.44f }, 0.25f * open + 0.45f * over), e * (front ? 0.95f : 0.75f), 1, 1, [&](V2 v) { return V2{ v.x - 90.0f, v.y * roll }; });
        }
    };
    feathers(0, 13, false);

    // ---- light on him
    const float seen = 0.14f + 0.16f * sm(0.1f, 0.5f, t) + 0.64f * sm(0.0f, 0.5f, open) - 0.18f * gather + 0.24f * over, him = 1.0f - sm(0.56f, 0.86f, out);
    const V2 star = whole(kStar);
    const auto shade = [&](V2 at) {
        const float d = std::hypot(at.x - star.x, at.y - star.y), glow = (0.75f * gather * std::exp(-d / 260.0f) + 0.16f * over * sunk + 0.40f * flash * std::exp(-d / 900.0f)), k = seen * (1.0f - 0.7f * sm(0.0f, 0.6f, out));
        return Tint{ cl((k + 1.0f * glow) * live), cl((k * 0.95f + 0.34f * glow) * live), cl((k + 0.46f * glow) * live) };
    };

    // ---- the long plumes behind him: from his back, from the scythe, from his crest
    const auto plume = [&](int id, V2 root, float dir, float len, float wide, float sway, float ph, float alpha) {
        constexpr int kN = 15;
        V2 v[kN];
        V2 o = root;
        const float wind = 0.55f * gust * open + 0.7f * drop * std::exp(-after * 2.2f), curl = 0.35f * gather;
        for (int i = 0; i < kN; ++i) {
            v[i] = o;
            const float k = i / (kN - 1.0f), a = dir + sway * k * std::sin(t * 3.1f - k * 4.2f + ph) + (wind * std::sin(ph * 3.0f + 1.0f) + curl) * k * 1.2f + (0.60f + 0.25f * std::sin(ph * 2.0f)) * k * k * (id == pPlume2 ? -0.4f : 1.0f);
            o = { o.x + std::cos(a) * len / (kN - 1), o.y + std::sin(a) * len / (kN - 1) };
        }
        Strip(p, id, v, kN, alpha * him, [&](float, float& w, float&) { w = wide; return shade(root); }, false);
    };
    const float grown = 0.70f + 0.30f * open;
    const V2 back = whole(kPelvis), staff = whole(kStaff);
    for (int i = 0; i < 7; ++i) plume(i % 3 == 0 ? pPlume1 : pPlume0, { back.x + (i - 3) * 17.0f, back.y - 40.0f + 8.0f * std::fabs(i - 3.0f) }, deg(94.0f - (i - 3) * 8.5f) + 0.5f * tilt, (560.0f + 210.0f * rnd(81, i)) * grown, 74.0f + 26.0f * rnd(82, i), 0.40f, i * 1.7f, 1.0f);

    // ---- himself
    p.part(pMain, 30, 28, kWhite, him, [&](V2& o, float&, Tint& c) { o = whole(o); c = shade(o); });
    for (int i = 0; i < 4; ++i) plume(i == 1 ? pPlume2 : pPlume0, { staff.x + (i - 1.5f) * 9.0f, staff.y - 14.0f }, deg(86.0f - i * 9.0f) + 0.6f * b.left, (380.0f + 170.0f * rnd(83, i)) * grown, 42.0f + 18.0f * rnd(84, i), 0.42f, 2.0f + i * 1.3f, 1.0f);

    // ---- the eyes in his wings
    for (int i = 0; i < 4; ++i) {
        const float x = t - kWake[i], lid = x <= 0.0f ? 0.0f : 1.0f - std::exp(-x * 16.0f) * std::cos(x * 20.0f), shut = sm(0.10f + 0.10f * i, 0.24f + 0.10f * i, out);
        const float blink = 1.0f - 0.9f * std::exp(-std::pow((t - 2.42f - 0.05f * i) / 0.035f, 2.0f)), ajar = cl(lid) * (1.0f - shut) * blink * (1.0f + 0.16f * gather + 0.12f * flash);
        if (ajar <= 0.02f) continue;
        const V2 o = whole(kEye[i]), q = whole({ kEye[i].x + 40.0f, kEye[i].y });
        const float turn = std::atan2(q.y - o.y, q.x - o.x);
        // they start, look left, right, then straight at us
        const float dart = x < 0.10f ? -1.0f : x < 0.22f ? 1.0f : 0.0f, look = dart * 7.0f * (i == 1 ? 1.3f : 1.0f);
        const V2 at{ o.x + look * std::cos(turn), o.y + look * std::sin(turn) };
        p.sprite(pRound, o, 130, 100, turn, kRed, (0.30f + 0.35f * gather + 0.35f * flash) * ajar);
        const float e = std::max(live * 0.95f, 0.0f);
        Set(p, pEye0 + (i == 0 ? 0 : i == 1 ? 1 : i == 2 ? 3 : 2), at, turn, 1.12f, { e, e * (0.92f - 0.25f * gather), e * (0.90f - 0.25f * gather) }, him, 1, 1, [&](V2 v) { return V2{ v.x, v.y * ajar }; });
    }

    // ---- his head, whole
    const float nod = deg(13.0f) * (1.0f - open) - deg(6.0f) * gather + deg(8.0f) * drop * (0.4f + 0.6f * std::exp(-after * 3.0f)) + deg(1.6f) * std::sin(t * 2.3f + 1.0f);
    const auto headed = [&](V2 v) { return placed(Turn(v, kNeck, nod)); };
    for (int i = 0; i < 4; ++i) plume(pPlume2, headed({ 632.0f + 12.0f * i, 690.0f + 9.0f * i }), deg(-74.0f + 17.0f * i) + nod, (250.0f + 90.0f * rnd(85, i)) * grown, 26.0f + 8.0f * rnd(86, i), 0.60f, 4.0f + i * 1.9f, 1.0f);
    p.part(pHead, 3, 3, kWhite, him, [&](V2& o, float&, Tint& c) { o = headed(o); c = shade(o); });
    const float stare = (0.45f * sm(0.15f, 0.45f, t) + 0.35f * open + 0.45f * gather + 0.4f * flash) * (1.0f - sm(0.80f, 0.98f, out));
    for (const V2 o : { V2{ 629, 746 }, V2{ 647, 747 }, V2{ 636, 791 } }) { const V2 at = headed(o); p.sprite(pRound, at, 78, 78, 0, kRed, 0.55f * stare); p.sprite(pRound, at, 21, 26, 0, kHot, 0.95f * cl(stare * 1.3f)); }

    // ---- the star on his scythe, and the cut
    const auto beam = [&](V2 o, float a, float len, float wide, Tint c, float alpha) {
        constexpr int kN = 13;
        V2 v[kN];
        for (int i = 0; i < kN; ++i) { const float k = i / (kN - 1.0f) * 2.0f - 1.0f; v[i] = { o.x + std::cos(a) * len * k, o.y + std::sin(a) * len * k }; }
        Strip(p, pTrail, v, kN, alpha, [&](float k, float& w, float& e) { const float d = 1.0f - std::fabs(k * 2.0f - 1.0f); w = wide * (0.10f + 0.90f * std::sqrt(d)); e = sm(0.0f, 0.25f, d); return c; }, false);
    };
    const float lean = tilt + 0.5f * b.left, kindle = gather * (0.80f + 0.20f * std::sin(t * 47.0f));
    if (kindle > 0.01f) {
        const float len = 420.0f * gather * gather + 60.0f;
        p.sprite(pRound, star, 480 * gather, 480 * gather, 0, kRed, 0.60f * kindle);
        for (const float a : { deg(55.5f), deg(-19.5f) }) { beam(star, a + lean, len, 60, kRed, 0.85f * kindle); beam(star, a + lean, len * 0.8f, 20, kHot, kindle); }
        p.sprite(pRound, star, 92, 92, 0, kHot, kindle);
    }
    if (hit > -0.02f && hit < 0.75f) {
        const V2 o = placed({ 640, 800 });
        for (int i = 0; i < 2; ++i) {                  // two crescents, one after the other, swept from edge to edge
            const float x = hit + 0.02f - 0.075f * i, run = 1.0f - std::exp(-std::max(x, 0.0f) * 17.0f), e = std::exp(-std::max(x - 0.05f, 0.0f) * 10.0f) * live;
            if (x <= 0.0f || e < 0.02f) continue;
            constexpr int kN = 33;
            V2 v[kN];
            const V2 a = i ? V2{ wideR + 200, o.y - 620 } : V2{ wideL + 700, ceil_ - 200 }, z = i ? V2{ wideL - 200, o.y + 330 } : V2{ wideR - 250, ground + 200 }, c = i ? V2{ o.x + 60, o.y + 760 } : V2{ o.x - 620, o.y + 420 };
            for (int k = 0; k < kN; ++k) { const float q = k / (kN - 1.0f), w0 = (1 - q) * (1 - q), w1 = 2 * q * (1 - q), w2 = q * q; v[k] = { a.x * w0 + c.x * w1 + z.x * w2, a.y * w0 + c.y * w1 + z.y * w2 }; }
            const auto crescent = [&](float wide, Tint tint, float alpha) {
                Strip(p, pTrail, v, kN, alpha * e, [&](float k, float& w, float& al) { const float d = std::sin(kPi * cl(k)); w = wide * (0.05f + 0.95f * d * d); al = sm(run * 1.25f + 0.02f, run * 1.25f - 0.12f, k) * sm(0.02f, 0.22f, k + 0.3f * (1.0f - e)); return tint; }, false);
            };
            crescent(620, { 0.70f, 0.02f, 0.10f }, 0.75f); crescent(300, kRed, 0.90f); crescent(120, kRose, 0.95f); crescent(46, kHot, 1.0f);
        }
        p.sprite(pRound, o, 1700, 1400, 0, kRed, 0.55f * flash * flash * live);
    }
    feathers(20, 27, true);
    for (int i = 0; i < 34 && over > 0.0f; ++i) {
        const float a = rnd(61, i) * 2 * kPi, far = 420.0f + 1100.0f * rnd(62, i), x = after, k = 1.0f - std::exp(-x * 7.0f), z = 13.0f * (0.5f + rnd(64, i));
        const V2 c = placed({ 620, 800 }), o{ c.x + std::cos(a) * far * k, c.y + std::sin(a) * far * k + 210.0f * x * x };
        p.sprite(pRound, o, z, z, 0, i % 3 ? kRose : kHot, 0.9f * (1.0f - sm(0.45f, 1.05f, x)) * live * p.inside(o, true));
    }

    // ---- two great feathers fall past close before us as his wings open, one on either side of him
    for (int side = 0; side < 2; ++side) {
        const float from = side ? 0.80f : 0.66f, k = (t - from) / 0.62f;
        if (k <= 0.0f || k >= 1.0f) continue;
        const float w = 1.0f / (p.size * p.u), mid = bx / ds.x, x = side ? mix(mid - 0.40f, mid - 0.27f, k) + 0.025f * std::sin(k * 7.0f) : mix(mid + 0.40f, mid + 0.25f, k) + 0.025f * std::sin(k * 6.0f + 2.0f), y = mix(-0.45f, 1.45f, k * (0.72f + 0.28f * k));
        const V2 o{ p.midx + (ds.x * x - bx) * w, p.midy + (ds.y * y - ds.y * 0.5f) * w };
        const float big = (side ? 0.98f : 1.10f) * w * p.u, turn = side ? deg(62.0f) - 0.75f * k : deg(118.0f) + 0.85f * k, flat = 0.80f + 0.28f * std::cos(k * 4.4f + side), dusk = 0.55f + 0.35f * open;
        for (int i = 1; i >= 0; --i) Set(p, pGreat, { o.x, o.y - 70.0f * i * w * p.u }, turn, big, { dusk, dusk * 0.72f, dusk * 0.78f }, i ? 0.20f : 0.98f, 8, 2, [&](V2 v) { const float q = v.x / 430.0f; return V2{ v.x, v.y * flat * (side ? -1.0f : 1.0f) + 34.0f * q * q * std::sin(k * 6.0f) }; });
    }

    // ---- mist: low and red, thrown aside by his wings, and over all of it at the end
    const float lit = 0.40f + 0.32f * open + 0.26f * over;
    Haze(p, 31, 10, t, wideL, wideR, ground + 30, ground - 330, 950, 240, 2.8f, { 0.66f * lit, 0.07f * lit, 0.15f * lit }, { 0.12f * lit, 0.34f * lit, 0.42f * lit }, 0.95f * sm(0.0f, 0.3f, t) * live, 460.0f * (blast + 0.8f * gust * open));
    const float close = sm(0.06f, 0.58f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 1000, 420, 1.6f, { 0.17f, 0.02f, 0.05f }, { 0.05f, 0.08f, 0.10f }, 0.72f * close * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::garupegrim
