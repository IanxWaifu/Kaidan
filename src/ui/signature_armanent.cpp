// ui/signature_armanent.cpp: Divine Armanent - First Star Relic. High in the night one star lets go and falls: a sword,
// turning end over end, its ribbon after it. It cuts by close before us and is gone below. Then it rises out of the
// mist, upright; seals kindle round it, silk winds about it, red light climbs the blade, and at its point the star is lit again.
#include "signature_armanent.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::armanent {
namespace {
using namespace pen;
#include "armanent_parts.inc"

constexpr float kFall = 0.10f, kPass = 0.98f;          // it falls, and is past us
constexpr float kRise = 1.02f;
constexpr float kStar = 1.88f;
constexpr float kLeave = 2.74f;
constexpr V2 kMid{ 797, 1000 }, kTip{ 795, 14 }, kGem{ 796, 1215 }, kHilt{ 803, 1930 };
constexpr Tint kWhite{ 1, 1, 1 }, kRose{ 1.0f, 0.34f, 0.62f }, kRed{ 1.0f, 0.12f, 0.26f }, kHot{ 1.0f, 0.92f, 0.94f }, kIce{ 0.45f, 0.72f, 1.0f }, kNight{ 0.05f, 0.05f, 0.24f }, kPlum{ 0.26f, 0.08f, 0.36f }, kVoid{ 0.008f, 0.006f, 0.026f };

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
// Something long that winds about the sword: its picture repeats along the n points of `v` from `from` on, `each` of the
// picture to a point. Its breadth stands upright and leans as it turns. Only what lies before the sword (half = 1) or behind it.
template <class F>
void Wind(const Pen& p, int id, const V2* v, const float* depth, int n, int half, float from, float each, float alpha, F&& tint) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    constexpr float kLong = 768.0f;                         // the picture is so long, and its beginning follows once more
    const float* s = kPart[id];
    const float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
    static ImVec2 up[200], down[200];
    static ImU32 col[200];
    n = std::min(n, 200);
    for (int i = 0; i < n; ++i) {
        float w = 1.0f, e = 1.0f, lean = 0.0f;
        const Tint c = tint(i, (float)i / (n - 1), w, e, lean);
        col[i] = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * e * p.inside(v[i], true)));
        w *= 0.5f; up[i] = p.at({ v[i].x + lean * w, v[i].y - w }); down[i] = p.at({ v[i].x - lean * w, v[i].y + w });
    }
    for (int i = 0; i + 1 < n; ++i) {
        if ((depth[i] + depth[i + 1] >= 0.0f) != (half > 0) || ((col[i] | col[i + 1]) >> IM_COL32_A_SHIFT) == 0) continue;
        float a = from + i * each;
        a -= std::floor(a);
        const float u0 = (s[0] + 0.5f + a * kLong) / kAtlasW, u1 = u0 + each * kLong / kAtlasW;
        p.dl->PrimReserve(6, 4);
        const unsigned b = p.dl->_VtxCurrentIdx;
        for (unsigned k : { b, b + 1, b + 2, b, b + 2, b + 3 }) p.dl->PrimWriteIdx((ImDrawIdx)k);
        p.dl->PrimWriteVtx(up[i], { u0, v0 }, col[i]); p.dl->PrimWriteVtx(up[i + 1], { u1, v0 }, col[i + 1]);
        p.dl->PrimWriteVtx(down[i + 1], { u1, v1 }, col[i + 1]); p.dl->PrimWriteVtx(down[i], { u0, v1 }, col[i]);
    }
}
// A piece whose numbers are measured from its own middle or root: set down at `o`, turned, `size` times as large.
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }

// A ring of signs, seen aslant: `front` draws the near half, otherwise the far half; `whole` draws all of it.
template <class F>
void Ring(const Pen& p, V2 o, float rx, float ry, float lean, float spin, float wide, float alpha, int half, Tint c, F&& carry) {
    constexpr int kSeg = 18;
    const float ca = std::cos(lean), sa = std::sin(lean);
    for (int s = 0; s < 4; ++s) {
        V2 v[kSeg + 1];
        float e_[kSeg + 1];
        for (int i = 0; i <= kSeg; ++i) {
            const float a = spin + (s + (float)i / kSeg) * kPi * 0.5f, x = std::cos(a) * rx, y = std::sin(a) * ry, n = std::sin(a);
            v[i] = carry({ o.x + x * ca - y * sa, o.y + x * sa + y * ca });
            e_[i] = half == 0 ? 1.0f : half > 0 ? sm(-0.10f, 0.04f, n) : 0.75f * sm(0.10f, -0.04f, n);
        }
        Strip(p, pRunes, v, kSeg + 1, alpha, [&](float k, float& w, float& e) { const int i = (int)(k * kSeg + 0.5f); w = wide; e = e_[i]; return c; });
    }
}
struct Pose { V2 at{}; float turn = 0, big = 1; };
V2 Put(V2 p, const Pose& q) {
    const float ca = std::cos(q.turn) * q.big, sa = std::sin(q.turn) * q.big, x = p.x - kMid.x, y = p.y - kMid.y;
    return { q.at.x + x * ca - y * sa, q.at.y + x * sa + y * ca };
}
Pose Falling(float t) {
    const float u = std::max((t - kFall) / (kPass - kFall), 0.0f), k = std::pow(u, 2.5f);
    return { { mix(1330.0f, -760.0f, k) + 240.0f * std::sin(kPi * std::min(u, 1.0f)), mix(-20.0f, 2350.0f, k) }, deg(205.0f) - deg(790.0f) * std::pow(u, 1.55f), 0.045f + 2.05f * std::pow(u, 3.0f) };
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float up_ = t - kRise, hit = t - kStar, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.40f, 0.80f, out), live = 1.0f - black;
    const float here = sm(0.0f, 0.10f, up_), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.2f), over = sm(-0.01f, 0.05f, hit), sunk = 1.0f - sm(0.10f, 0.72f, out);
    const float gather = sm(1.42f, 1.84f, t) * (1.0f - over), ring = hit > 0.0f ? std::exp(-after * 7.0f) * std::cos(after * 32.0f) : 0.0f;
    const float whoosh = std::exp(-std::pow((t - 0.86f) / 0.085f, 2.0f));

    // upright: it shoots up out of the mist, past its place, and settles
    Pose q;
    const float x = std::max(up_, 0.0f), spring = std::exp(-x * 6.8f) * (std::cos(x * 9.5f) + 0.55f * std::sin(x * 9.5f));
    q.at = { kMid.x + 5.0f * std::sin(t * 1.3f), kMid.y + 2250.0f * spring + 12.0f * std::sin(t * 2.0f) + 34.0f * gather - 40.0f * blast + 120.0f * sm(0.0f, 1.0f, out) };
    q.turn = deg(26.0f) * std::exp(-x * 7.0f) * std::cos(x * 11.0f) + deg(1.2f) * std::sin(t * 1.7f) + deg(1.4f) * ring;
    q.big = 1.0f;
    const float s = 16.0f * whoosh + 18.0f * flash * flash + 4.0f * gather * gather;
    q.at.x += s * std::sin(t * 83.0f); q.at.y += s * std::sin(t * 97.0f + 1.0f);
    const auto put = [&](V2 o) { return Put(o, q); };

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.385f + 0.010f * sm(0.0f, 1.0f, t) - 0.022f * gather + 0.058f * sm(-0.04f, 0.05f, hit) + 0.016f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.045f * sm(0.0f, 0.95f, out);
    p.midx = kMid.x; p.midy = kMid.y - 20.0f - 74.0f * sm(1.5f, 2.0f, t); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);
    const float pulse = 0.94f + 0.06f * std::sin(t * 27.0f), climb = sm(1.30f, 1.84f, t);                                  // how far the light has come up the blade
    const V2 tip = put(kTip), gem = put(kGem);

    // ---- the night: indigo and plum, a breath of the painting's light once the star is lit
    const float storm = (0.22f * sm(0.05f, 0.4f, t) + 0.14f * whoosh + 0.42f * here + 0.34f * over) * (1.0f - 0.25f * gather) * live;
    Air(p, pRound, { 797, 1000 }, 2500, 1800, mix(kNight, { 0.22f, 0.13f, 0.44f }, over), 0.95f * cl(storm * 1.8f));
    Haze(p, 5, 10, t * 0.8f, wideL + 300, wideR - 200, 1700, ceil_ + 100, 950, 330, 3.2f, mix(kPlum, kNight, 0.25f), mix(kIce, kNight, 0.75f), 0.80f * storm, 420.0f * blast, true);
    for (int i = 0; i < 46; ++i) {                                                                                        // small far stars
        const V2 o{ mix(wideL, wideR, rnd(71, i)), mix(ceil_, ground, rnd(72, i)) };
        const float r = 3.5f + 5.0f * rnd(73, i), tw = 0.55f + 0.45f * std::sin(t * (3.0f + 4.0f * rnd(74, i)) + i);
        p.sprite(pRound, o, r * 1.6f, r * 1.6f, 0, i % 4 ? kIce : kRose, 0.60f * tw * sm(0.0f, 0.3f, t) * live * (0.45f + 0.55f * over));
    }
    if (over > 0.0f) {
        Air(p, pRound, { gem.x, gem.y - 250.0f }, 1050 + 300 * flash, 1500, { 0.62f, 0.26f, 0.72f }, 0.42f * over * sunk);
        Air(p, pRound, tip, 700 + 500 * flash, 560 + 400 * flash, { 1.0f, 0.62f, 0.80f }, 0.52f * over * sunk);
    }

    // ---- four seals kindle round it, one after another, as in the painting
    static constexpr struct { float x, y, r, late; } kSeal[] = { { 250, 430, 250, 0.10f }, { 1390, 440, 250, 0.20f }, { 230, 1520, 270, 0.30f }, { 1380, 1490, 280, 0.40f } };
    for (int i = 0; i < 4; ++i) {
        const auto& c = kSeal[i];
        const float k = up_ - c.late, on = sm(0.0f, 0.12f, k), lit = on * (0.50f + 0.5f * std::exp(-std::max(k, 0.0f) * 6.0f) + 0.20f * gather + 0.45f * over) * sunk * pulse;
        if (lit <= 0.01f) continue;
        const float grown = 1.0f - std::pow(1.0f - cl(k / 0.35f), 3.0f), way = i & 1 ? 1.0f : -1.0f, push = 1.0f + 0.10f * blast;
        const V2 o{ kMid.x + (c.x - kMid.x) * push + 0.3f * (q.at.x - kMid.x), kMid.y + (c.y - kMid.y) * push };
        const auto same = [](V2 v) { return v; };
        p.sprite(pRound, o, 420, 380, 0, { 0.72f, 0.36f, 0.86f }, 0.42f * lit);
        Ring(p, o, c.r * grown, c.r * 0.80f * grown, way * 0.32f, way * 0.8f * t, 30.0f, 0.75f * lit, 0, { 1.0f, 0.78f, 0.90f }, same);
        Ring(p, o, c.r * 0.56f * grown, c.r * 0.45f * grown, way * 0.32f, -way * 1.3f * t, 18.0f, 0.55f * lit, 0, { 0.80f, 0.74f, 1.0f }, same);
        for (int d = 0; d < 2; ++d) p.sprite(pRound, o, (430.0f + 160.0f * over) * grown, 13.0f, way * 0.80f + d * kPi * 0.5f, kHot, 0.55f * lit);  // the crossed light in it
        p.sprite(pRound, o, 64, 58, 0, kHot, 0.75f * lit);
    }

    // ---- silk. One long band about the sword, near side before it and far side behind it
    const float wound = 1.0f - std::pow(1.0f - cl((up_ - 0.06f) / 0.62f), 2.2f), loose = sm(-0.02f, 0.28f, hit) * (0.72f + 0.28f * std::exp(-after * 2.0f)) + 0.35f * sm(0.0f, 1.0f, out), him = 1.0f - sm(0.62f, 0.90f, out);
    const float seen = 0.84f * here + 0.10f * climb - 0.18f * gather + 0.22f * over;
    const auto shade = [&](V2 at) {
        const float dt = std::hypot(at.x - tip.x, at.y - tip.y), dg = std::hypot(at.x - gem.x, at.y - gem.y), k = seen * (1.0f - 0.6f * sm(0.05f, 0.65f, out)), a = 0.50f * over * sunk * std::exp(-dt / 560.0f) + 0.24f * flash, b = 0.22f * climb * sunk * std::exp(-dg / 330.0f);
        return Tint{ cl((k + a + b) * live), cl((k * 0.97f + 0.80f * a + 0.35f * b) * live), cl((k * 1.02f + 0.95f * a + 0.60f * b) * live) };
    };
    // Two bands of it in great loops, and about them streams of light, rose and blue, that climb to the point and burst from it
    constexpr int kN = 150, kM = 110, kStreams = 5;
    static V2 band[2][kN + 1], flow[kStreams][kM + 1];
    static float depth[2][kN + 1], turned_[2][kN + 1], deep[kStreams][kM + 1];
    const float storm_ = here * (0.42f + 0.38f * climb + 0.30f * over + 0.45f * blast) * sunk;
    if (up_ > 0.0f) {
        for (int r = 0; r < 2; ++r) for (int i = 0; i <= kN; ++i) {
            const float k = (float)i / kN, reach = k * mix(0.25f, 1.0f, wound), turns = mix(r ? 2.6f : 3.1f, r ? 2.1f : 2.5f, loose), swell = 0.5f + 0.5f * std::sin(k * (r ? 9.0f : 7.5f) - t * 1.7f + r * 2.2f);
            const float a = turns * 2.0f * kPi * reach - 2.9f * t - 2.4f * wound + (r ? 2.6f : 0.0f), wide = (r ? 300.0f : 390.0f) * mix(1.0f, 0.66f, gather) * (0.60f + 0.75f * swell) * (1.0f + loose * (0.55f + 0.55f * k)) * (1.0f - 0.35f * sm(0.7f, 1.0f, k));
            const float y = mix(1840.0f, r ? 560.0f : 260.0f, reach) + 90.0f * loose * std::sin(a * 0.7f + t * 2.0f), wave = (26.0f + 46.0f * loose) * k * std::sin(k * 11.0f - t * 6.5f + r * 2.0f);
            const V2 o = put({ kMid.x + std::cos(a) * wide + wave, y + std::sin(a) * wide * 0.50f + 0.6f * wave });
            band[r][i] = { o.x, o.y + 3600.0f * spring * 0.10f * k };
            depth[r][i] = std::sin(a); turned_[r][i] = a;
        }
        for (int r = 0; r < kStreams; ++r) for (int i = 0; i <= kM; ++i) {
            const float k = (float)i / kM, a = (2.3f + 0.22f * r) * 2.0f * kPi * k - (3.6f + 0.5f * r) * t + r * 1.37f - 3.0f * climb;
            const float bell = std::sin(kPi * std::pow(k, 0.8f)), wide = (330.0f + 95.0f * r) * (0.35f + 0.95f * bell) * mix(1.0f, 0.62f, gather) * (1.0f + 0.55f * blast + 0.20f * over);
            const V2 o = put({ kMid.x + std::cos(a) * wide, mix(1960.0f - 50.0f * r, 200.0f, k) + std::sin(a) * wide * 0.47f });
            flow[r][i] = o; deep[r][i] = std::sin(a);
        }
    }
    const auto weave = [&](int half) {
        if (up_ <= 0.0f) return;
        for (int r = 0; r < kStreams; ++r) {
            const bool rose = r % 2 == 0;
            for (int thick = 0; thick < 2; ++thick) Wind(p, pStream, flow[r], deep[r], kM + 1, half, r * 0.31f + thick * 0.4f - (0.85f + 0.2f * r) * t, 0.036f, him, [&, r, thick, half](int i, float k, float& w, float& e, float& lean) {
                w = (thick ? 110.0f : 250.0f + 30.0f * r) * (0.55f + 0.6f * std::sin(kPi * k)) * (1.0f + 0.35f * blast);
                lean = 1.1f * std::cos((2.3f + 0.22f * r) * 2.0f * kPi * k - (3.6f + 0.5f * r) * t + r * 1.37f - 3.0f * climb);
                e = cl(storm_ * (thick ? 0.95f : 0.80f) * (half > 0 ? 0.42f : 0.95f) * sm(0.0f, 0.14f, k) * (1.0f - sm(0.80f, 1.0f, k)) * sm(k - 0.02f, k + 0.25f, 1.3f * sm(0.0f, 0.55f, up_)));
                const float white = (thick ? 0.55f : 0.12f) + 0.35f * sm(0.6f, 1.0f, k) * over;
                (void)i;
                return mix(rose ? Tint{ 0.86f, 0.36f, 0.82f } : Tint{ 0.24f, 0.62f, 1.0f }, Tint{ 1.0f, 0.94f, 1.0f }, cl(white));
            });
        }
        for (int r = 1; r >= 0; --r) Wind(p, half > 0 ? pSilk : pLining, band[r], depth[r], kN + 1, half, 0.37f * r + 0.05f * t, 0.027f, him * here, [&, r, half](int i, float k, float& w, float& e, float& lean) {
            const float a = turned_[r][i], d = depth[r][i], open = 0.70f + 0.30f * std::sin(k * 13.0f + t * 1.9f + r);
            w = (r ? 118.0f : 172.0f) * sm(0.0f, 0.05f, k) * (1.0f - 0.92f * sm(0.62f, 1.0f, k)) * open * (1.0f + 0.22f * d);
            lean = 0.75f * std::cos(a); e = 1.0f;
            const Tint c = shade(band[r][i]);
            // light from above and the left slides over it as it turns; the side away from us lies in the glow of the sword
            const float sheen = std::pow(cl(std::sin(a + 0.55f)), 5.0f), b = half > 0 ? 0.52f + 0.30f * d + 0.55f * sheen : 0.62f + 0.25f * climb + 0.30f * over, warm = half > 0 ? 0.10f * over : 0.16f * climb + 0.22f * over;
            return Tint{ cl(c.r * b + warm * sunk), cl(c.g * b + 0.45f * warm * sunk), cl(c.b * b + 0.75f * warm * sunk) };
        });
        // sparks that ride the streams
        for (int i = 0; i < 70; ++i) {
            const int r = i % kStreams;
            const float ph = t * (0.55f + 0.35f * rnd(91, i)) + rnd(92, i), f = ph - std::floor(ph), off = (rnd(93, i) - 0.5f) * 240.0f, z = 7.0f + 10.0f * rnd(94, i) * rnd(95, i);
            const int at = std::min((int)(f * kM), kM - 1);
            if ((deep[r][at] >= 0.0f) != (half > 0)) continue;
            const V2 a = flow[r][at], b = flow[r][at + 1], o{ mix(a.x, b.x, f * kM - at), mix(a.y, b.y, f * kM - at) + off };
            const float e = 0.95f * cl(storm_ * 1.4f) * std::sin(kPi * f) * him * p.inside(o, true);
            p.sprite(pRound, o, z * 3.2f, z * 0.9f, std::atan2(b.y - a.y, b.x - a.x), i % 2 ? kRose : kIce, 0.55f * e); p.sprite(pRound, o, z, z, 0, kHot, e);
        }
    };
    if (up_ > 0.0f) {                                                                                                     // the light it stands in, as painted: white and blue at the guard, rose above
        const V2 g = put({ kMid.x, 1050 });
        p.sprite(pRound, g, 620 + 260 * over, 900 + 260 * over, 0, { 0.24f, 0.56f, 1.0f }, (0.12f * here + 0.22f * climb + 0.22f * over) * sunk);
        p.sprite(pRound, g, 260 + 120 * over, 760 + 200 * over, 0, { 0.86f, 0.90f, 1.0f }, (0.05f * here + 0.20f * climb + 0.24f * over) * sunk);
    }
    weave(-1);

    // ---- the sword, upright
    if (up_ > 0.0f) {
        for (int i = 3; i > 0; --i) { const float e = 0.16f * std::exp(-x * 9.0f); if (e > 0.01f) p.part(pSword, 1, 1, { 0.55f, 0.40f, 0.75f }, e, [&](V2& o, float&, Tint&) { o = put(o); o.y += 240.0f * i * std::exp(-x * 6.0f); }); }
        p.part(pSword, 2, 14, kWhite, him, [&](V2& o, float&, Tint& c) {
            const float at = (1215.0f - o.y) / 1200.0f, run = std::exp(-std::pow((at - 1.08f * climb) / 0.10f, 2.0f)) * (1.0f - over) * sm(0.02f, 0.2f, climb);
            o = put(o); c = shade(o); c = { cl(c.r + 0.40f * run), cl(c.g + 0.16f * run), cl(c.b + 0.26f * run) };
        });
        // red light: the gem, and the groove as far as it has climbed
        const float burn = (sm(0.10f, 0.30f, up_) * 0.45f + 0.45f * gather + 0.55f * over) * pulse * (1.0f - sm(0.55f, 0.95f, out));
        p.sprite(pRound, gem, 200, 200, 0, kRed, 0.55f * burn); p.sprite(pRound, gem, 46, 60, 0, kHot, 0.85f * burn); p.sprite(pRound, gem, 340, 9, q.turn, { 1.0f, 0.5f, 0.6f }, 0.75f * burn);
        const float top = mix(1160.0f, 40.0f, climb), mid = (top + 1160.0f) * 0.5f, half = (1160.0f - top) * 0.5f + 40.0f;
        if (climb > 0.01f) { p.sprite(pRound, put({ 795, mid }), half * 1.25f, 58, q.turn + kPi * 0.5f, kRed, 0.60f * sunk); p.sprite(pRound, put({ 795, mid }), half * 1.15f, 13, q.turn + kPi * 0.5f, { 1.0f, 0.74f, 0.80f }, 0.85f * sunk); }
        if (gather > 0.01f) { const V2 o = put({ 795, top }); p.sprite(pRound, o, 130, 130, 0, kRose, 0.8f * gather); p.sprite(pRound, o, 34, 34, 0, kHot, gather); }
    }
    weave(1);

    // ---- light from the seals runs along the silk and into it
    if (gather > 0.01f) for (int i = 0; i < 40; ++i) {
        const float life = 0.36f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph), k = f * f;
        const int n = (int)std::floor(ph) * 47 + i;
        const V2 a{ kSeal[i % 4].x, kSeal[i % 4].y }, b = put({ 795, mix(1160.0f, 200.0f, rnd(9, n)) }), m{ (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f + (rnd(10, n) - 0.5f) * 500.0f };
        const auto on = [&](float u) { return V2{ (1 - u) * (1 - u) * a.x + 2 * u * (1 - u) * m.x + u * u * b.x, (1 - u) * (1 - u) * a.y + 2 * u * (1 - u) * m.y + u * u * b.y }; };
        const V2 o = on(k), z = on(std::min(k + 0.03f, 1.0f));
        p.sprite(pRound, o, 24.0f + 44.0f * f, 9.0f, std::atan2(z.y - o.y, z.x - o.x), i % 3 ? kRose : kHot, 0.85f * gather * sm(0.0f, 0.2f, f) * p.inside(o, true));
    }

    // ---- the star at its point
    if (hit > -0.03f) {
        const float on = sm(-0.03f, 0.03f, hit) * (0.62f + 0.38f * std::exp(-after * 3.0f)) * pulse * (1.0f - sm(0.20f, 0.85f, out));
        p.sprite(pRays, tip, 760 + 620 * flash, 760 + 620 * flash, 0.12f * t, { 1.0f, 0.80f, 0.90f }, 0.60f * on);
        p.sprite(pRound, tip, 360 + 900 * flash * flash, 360 + 900 * flash * flash, 0, kRose, 0.62f * on);
        p.sprite(pRound, tip, 760 + 420 * flash, 20, 0, kHot, 0.85f * on); p.sprite(pRound, tip, 18, 330 + 240 * flash, 0, kHot, 0.85f * on);
        for (int d = 0; d < 2; ++d) p.sprite(pRound, tip, 300 + 200 * flash, 13, kPi * (0.25f + 0.5f * d), kHot, 0.60f * on);
        p.sprite(pRound, tip, 110 + 260 * flash, 110 + 260 * flash, 0, kHot, on);
        for (int i = 0; i < 34; ++i) {
            const float a = rnd(61, i) * 2 * kPi, r = (260.0f + 1250.0f * rnd(62, i)) * (1.0f - std::exp(-after * 2.8f)), e = (1.0f - sm(0.4f, 1.1f, after)) * live, z = 13.0f * (0.5f + rnd(64, i));
            const V2 o{ tip.x + std::cos(a) * r, tip.y + std::sin(a) * r + 260.0f * after * after };
            p.sprite(pRound, o, z, z, 0, i % 3 ? kRose : kHot, 0.9f * e * p.inside(o, true));
        }
    }

    // ---- mist on the ground, thrown up where it rises
    const float lit = 0.34f + 0.34f * here + 0.34f * over, thrown = here * std::exp(-x * 4.0f);
    Haze(p, 31, 9, t, wideL, wideR, ground + 30, ground - 300, 820, 200, 2.8f, { 0.20f * lit, 0.20f * lit, 0.66f * lit }, { 0.52f * lit, 0.17f * lit, 0.52f * lit }, 0.85f * sm(0.0f, 0.3f, t) * live, 420.0f * thrown + 420.0f * blast);
    if (thrown > 0.02f) for (int i = 0; i < 12; ++i) {
        const float g = rnd(81, i) * 2.0f - 1.0f, r = 1.0f - std::exp(-x * 5.0f);
        p.sprite(pMist0 + i % 3, { kMid.x + g * (260.0f + 900.0f * r), ground + 80.0f - (260.0f + 520.0f * rnd(82, i)) * r * (1.0f - 0.6f * std::fabs(g)) }, 260 + 300 * r, 120 + 120 * r, g * 0.8f, { 0.42f, 0.30f, 0.78f }, 0.55f * thrown);
    }
    const float close = sm(0.10f, 0.62f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 850, 360, 1.6f, { 0.06f, 0.05f, 0.20f }, { 0.13f, 0.04f, 0.18f }, 0.70f * close * (1.0f - 0.6f * black), 0.0f, true);

    // ---- the fall: a star that lets go, a sword that turns, its silk drawn after it, and by us it goes
    if (t < kPass + 0.12f) {
        const Pose f = Falling(t);
        const float u = cl((t - kFall) / (kPass - kFall)), show = sm(0.02f, 0.10f, t), near_ = sm(0.25f, 1.1f, f.big), lit_ = mix(0.85f, 0.42f, near_);
        constexpr int kT = 26;
        V2 tail[kT + 1];
        for (int i = 0; i <= kT; ++i) { const float ago = 0.20f * i / kT * (0.5f + 0.5f * u); const Pose g = Falling(std::max(t - ago, kFall)); const V2 h = Put({ kHilt.x, mix(kHilt.y, kMid.y, sm(0.0f, 0.5f, (float)i / kT)) }, g); tail[i] = { h.x + 30.0f * g.big * std::sin(i * 0.6f - t * 20.0f), h.y }; }
        Strip(p, pSilk, tail, kT + 1, show, [&](float k, float& w, float& e) { w = 150.0f * f.big * (1.0f - 0.8f * k) * (0.5f + 0.5f * std::fabs(std::sin(k * 7.0f + t * 9.0f))); e = 1.0f - sm(0.6f, 1.0f, k); return Tint{ lit_, lit_, lit_ }; }, false);
        for (int i = 3; i >= 0; --i) {
            const Pose g = Falling(std::max(t - 0.007f * i, kFall));
            const float a = i ? 0.22f * sm(0.3f, 0.9f, u) : 1.0f, c = i ? lit_ * 0.7f : lit_;
            p.part(pSword, 1, 1, { c, c * 0.95f, c }, a * show, [&](V2& o, float&, Tint&) { o = Put(o, g); });
        }
        const float star = show * (1.0f - sm(0.35f, 0.75f, u)) * pulse;
        p.sprite(pRound, f.at, 150, 150, 0, kRose, 0.7f * star); p.sprite(pRound, f.at, 42, 42, 0, kHot, star); p.sprite(pRound, f.at, 230, 7, 0, kHot, 0.8f * star); p.sprite(pRound, f.at, 7, 200, 0, kHot, 0.8f * star);
        const V2 g = Put(kGem, f);
        p.sprite(pRound, g, 210 * f.big, 210 * f.big, 0, kRed, 0.55f * near_);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::armanent
