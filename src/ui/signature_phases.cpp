// ui/signature_phases.cpp: Phases of the Zodiakieri. Night; a thin moon behind clouds. A bank of cloud rolls past close
// before us and the sky lies open: step by step the moon fills, and with every step more of the twelve signs are lit in the
// ring about it. It is full, its light throws the clouds apart; then a shadow slides over it, and its rim goes last.
#include "signature_phases.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::phases {
namespace {
using namespace pen;
#include "phases_parts.inc"

constexpr float kStep[4] = { 1.10f, 1.32f, 1.54f, 1.76f };   // crescent, half, gibbous, near full
constexpr float kFull = 1.94f;
constexpr float kDark = 2.62f, kLeave = 2.86f;               // the shadow comes; it is over
constexpr V2 kMoon{ 0, -42 };
constexpr float kRing = 535.0f;
constexpr Tint kWhite{ 1, 1, 1 }, kPale{ 0.80f, 0.93f, 1.0f }, kIce{ 0.45f, 0.76f, 1.0f }, kRose{ 0.96f, 0.56f, 0.92f }, kGold{ 1.0f, 0.88f, 0.62f }, kNight{ 0.05f, 0.09f, 0.30f }, kPlum{ 0.22f, 0.08f, 0.32f }, kVoid{ 0.006f, 0.006f, 0.030f };
constexpr V2 kSky[] = { { -0.95f, 0.15f }, { -0.15f, -0.35f }, { 0.50f, -0.15f }, { 0.72f, 0.22f }, { -0.95f, -0.75f }, { -0.20f, -0.05f }, { 0.00f, 0.22f }, { 0.22f, 0.00f }, { 0.90f, -0.70f }, { 0.22f, 0.00f }, { 0.00f, 0.22f }, { 0.10f, 0.80f }, { -0.55f, -0.85f }, { -0.45f, -0.10f }, { -0.70f, 0.75f }, { -0.45f, -0.10f }, { 0.40f, -0.20f }, { 0.65f, 0.70f }, { 0.40f, -0.20f }, { 0.42f, -0.90f }, { -0.80f, 0.70f }, { -0.05f, 0.10f }, { 0.02f, -0.35f }, { 0.10f, -0.90f }, { 0.02f, -0.35f }, { -0.05f, 0.10f }, { 0.80f, 0.60f }, { 0.30f, -0.90f }, { 0.02f, -0.70f }, { 0.00f, -0.30f }, { 0.35f, 0.00f }, { 0.30f, 0.55f }, { -0.55f, 0.50f }, { -0.95f, 0.70f }, { -0.55f, 0.50f }, { -0.50f, 0.05f }, { 0.35f, 0.00f }, { -0.90f, -0.30f }, { -0.35f, -0.15f }, { 0.00f, 0.10f }, { 0.45f, -0.05f }, { 0.55f, -0.75f }, { 0.45f, -0.05f }, { 0.80f, 0.45f }, { 0.45f, -0.05f }, { 0.00f, 0.10f }, { -0.20f, 0.80f }, { -0.65f, 0.80f }, { -0.50f, 0.00f }, { 0.00f, -0.75f }, { 0.60f, -0.10f }, { -0.50f, 0.00f }, { 0.60f, -0.10f }, { 0.70f, 0.75f }, { 0.85f, -0.80f }, { 0.55f, -0.40f }, { 0.80f, -0.10f }, { 0.55f, -0.40f }, { 0.15f, 0.05f }, { 0.00f, 0.50f }, { -0.35f, 0.80f }, { -0.75f, 0.65f }, { -0.85f, 0.25f }, { -0.85f, -0.20f }, { -0.25f, -0.25f }, { 0.00f, -0.80f }, { 0.35f, -0.30f }, { -0.25f, -0.25f }, { -0.10f, 0.40f }, { 0.45f, 0.30f }, { 0.35f, -0.30f }, { 0.90f, -0.05f }, { 0.45f, 0.30f }, { 0.30f, 0.85f }, { -0.90f, -0.55f }, { -0.20f, -0.20f }, { 0.85f, -0.45f }, { 0.40f, 0.35f }, { -0.10f, 0.70f }, { -0.90f, -0.55f }, { -0.90f, -0.30f }, { -0.40f, -0.60f }, { 0.00f, -0.35f }, { 0.35f, -0.55f }, { 0.00f, -0.35f }, { 0.10f, 0.20f }, { -0.25f, 0.70f }, { 0.10f, 0.20f }, { 0.75f, 0.35f }, { 0.90f, 0.80f }, { -0.95f, -0.75f }, { -0.70f, -0.35f }, { -0.90f, -0.05f }, { -0.70f, -0.35f }, { -0.30f, 0.35f }, { 0.00f, 0.75f }, { 0.50f, 0.45f }, { 0.95f, 0.25f }, { 0.75f, -0.05f }, { 0.50f, 0.45f } };
constexpr int kFrom[13] = { 0, 4, 12, 20, 27, 37, 47, 54, 63, 74, 80, 90, 100 };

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
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kFull, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.60f, 1.0f, out));
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), over = sm(-0.02f, 0.06f, hit), shadow = sm(kDark, kDark + 0.34f, t), day = over * (1.0f - 0.92f * shadow);
    // how far the moon has filled: 0 new, 1 full
    float fill = 0.10f + 0.05f * sm(0.1f, 0.9f, t), step = 0.0f;
    const float share[4] = { 0.13f, 0.23f, 0.21f, 0.15f };
    for (int i = 0; i < 4; ++i) { const float x = t - kStep[i]; if (x > 0.0f) { fill += share[i] * (1.0f - std::exp(-x * 17.0f)); step = std::max(step, std::exp(-x * 7.0f)); } }
    fill = mix(fill, 1.0f, sm(-0.05f, 0.04f, hit));
    const float apart = sm(0.70f, 1.15f, t);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 2.5f * step + 13.0f * flash * flash;
    p.size = 0.385f + 0.05f * sm(0.0f, 0.9f, t) + 0.13f * apart + 0.05f * sm(1.0f, 1.9f, t) + 0.085f * sm(-0.04f, 0.05f, hit) - 0.02f * sm(0.0f, 0.7f, hit) - 0.03f * shadow;
    p.midx = -s * std::sin(t * 83.0f); p.midy = 20.0f - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);
    const V2 moon{ kMoon.x, kMoon.y + 8.0f * std::sin(t * 1.4f) };
    const float turn = 0.10f * t + 0.34f * fill;       // the ring of signs goes round with the months

    // ---- the night, and its stars
    const float open = 0.22f * sm(0.05f, 0.4f, t) + 0.38f * apart + 0.30f * day - 0.25f * shadow;
    Air(p, pRound, moon, 1900, 1450, mix(kNight, { 0.10f, 0.20f, 0.46f }, fill), 0.95f * cl(open * 1.5f));
    Haze(p, 5, 9, t * 0.8f, wideL + 250, wideR - 200, 760, ceil_ + 120, 950, 340, 3.2f, kPlum, mix(kNight, kIce, 0.12f), 0.75f * open, 420.0f * flash, true);
    for (int i = 0; i < 90; ++i) {
        const float a = rnd(31, i) * 2 * kPi + 0.35f * turn, r = 300.0f + 1900.0f * std::sqrt(rnd(32, i)), z = 5.0f + 8.0f * rnd(33, i) * rnd(34, i), tw = 0.55f + 0.45f * std::sin(t * (3.0f + 5.0f * rnd(35, i)) + i * 2.0f);
        const V2 o{ moon.x + std::cos(a) * r, moon.y + std::sin(a) * r };
        const float e = tw * (0.30f + 0.70f * apart) * (1.0f - 0.25f * shadow) * p.inside(o, true);
        const Tint c = i % 5 == 0 ? kRose : i % 7 == 0 ? kGold : kPale;
        if (i < 9) Set(p, pStar, o, 0.0f, 0.55f + 0.5f * rnd(36, i), i % 2 ? kIce : kPale, 0.85f * e); else p.sprite(pRound, o, z * 1.6f, z * 1.6f, 0, c, 0.8f * e);
    }

    // ---- moonlight
    const float shine = (0.16f + 0.55f * fill * fill + 0.28f * step + 0.55f * flash) * (1.0f - 0.95f * shadow) * sm(0.1f, 0.6f, t);
    if (over > 0.0f) p.sprite(pRays, moon, 1500 + 600 * flash, 1500 + 600 * flash, 0.06f * t, { 0.62f, 0.86f, 1.0f }, (0.26f + 0.5f * flash) * day);
    p.sprite(pRound, moon, 1150, 1150, 0, { 0.24f, 0.52f, 0.86f }, 0.42f * shine); p.sprite(pRound, moon, 640, 640, 0, kIce, 0.55f * shine);

    // ---- the ring about it, drawn round as the moon fills, and the twelve signs
    const float signs = apart * (1.0f - 0.80f * shadow), reach = cl(fill * 1.12f - 0.11f);
    const auto circle = [&](float r, float wide, Tint c, float alpha, float from, float part) {
        if (part <= 0.004f || alpha <= 0.004f) return;
        constexpr int kN = 65;
        V2 v[kN];
        for (int i = 0; i < kN; ++i) { const float a = from + part * 2 * kPi * i / (kN - 1); v[i] = { moon.x + std::cos(a) * r, moon.y + std::sin(a) * r }; }
        Strip(p, pTrail, v, kN, alpha, [&](float k, float& w, float& e) { w = wide; e = part < 0.995f ? sm(1.0f, 0.93f, k) * sm(0.0f, 0.05f, k) : 1.0f; return c; }, false);
    };
    const float start = -0.5f * kPi + turn;
    circle(kRing - 128.0f, 26.0f, kIce, 0.34f * signs, start, reach); circle(kRing + 128.0f, 30.0f, kIce, 0.34f * signs, start, reach);
    circle(kRing + 128.0f, 60.0f, kPale, 0.55f * flash * day, 0, 1);
    for (int i = 0; i < 12; ++i) {
        const float k = (i + 0.5f) / 12.0f, a = start + k * 2 * kPi, on = sm(k - 0.05f, k + 0.05f, reach), fresh = on * std::exp(-std::max(reach - k, 0.0f) * 9.0f) * (1.0f - over);
        const V2 o{ moon.x + std::cos(a) * kRing, moon.y + std::sin(a) * kRing };
        const float size = 92.0f + 10.0f * flash, up = 0.10f * std::sin(a * 2.0f + t), ca = std::cos(up), sa = std::sin(up);
        const int n = kFrom[i + 1] - kFrom[i];
        V2 v[12];
        for (int j = 0; j < n; ++j) { const V2 q = kSky[kFrom[i] + j]; v[j] = { o.x + (q.x * ca - q.y * sa) * size, o.y + (q.x * sa + q.y * ca) * size }; }
        const float e = signs * (0.14f + 0.86f * on);
        if (on > 0.01f) {
            p.sprite(pRound, o, 210, 210, 0, i % 3 == 1 ? kRose : kIce, (0.12f + 0.40f * fresh + 0.30f * flash) * on * signs);
            for (int j = 0; j + 1 < n; ++j) {
                const float m = sm((float)j / n, (j + 1.0f) / n, on);
                if (m <= 0.0f) continue;
                V2 w[3];
                for (int q = 0; q < 3; ++q) w[q] = { mix(v[j].x, v[j + 1].x, m * q * 0.5f), mix(v[j].y, v[j + 1].y, m * q * 0.5f) };
                Strip(p, pTrail, w, 3, (0.50f + 0.35f * fresh + 0.25f * flash) * on * signs, [&](float, float& wd, float&) { wd = 15.0f + 8.0f * fresh; return mix(kIce, kPale, 0.45f + 0.5f * fresh); }, false);
            }
        }
        for (int j = 0; j < n; ++j) { const float z = (j % 3 == 0 ? 25.0f : 17.0f) * (0.75f + 0.45f * on + 0.35f * fresh); p.sprite(pRound, v[j], z * 2.4f, z * 2.4f, 0, i % 3 == 1 ? kRose : kIce, 0.45f * e * on); p.sprite(pRound, v[j], z, z, 0, kPale, 0.95f * e); }
    }

    // ---- the moon. The sun goes round behind us: its light creeps over the face
    const float sun = kPi * (1.0f - fill), sx = std::sin(sun), sz = std::cos(sun), tip = -0.42f;
    const float big = 1.0f + 0.05f * flash + 0.012f * step;
    p.part(pMoon, 34, 34, kWhite, sm(0.05f, 0.5f, t), [&](V2& o, float&, Tint& c) {
        const float x = o.x / 197.4f, y = o.y / 197.4f, z = std::sqrt(std::max(1.0f - x * x - y * y, 0.0f)), xr = x * std::cos(tip) - y * std::sin(tip);
        const float face = sm(-0.05f, 0.16f, xr * sx + z * sz + 0.24f * sm(0.90f, 1.0f, fill));
        // the shadow of the earth, sliding over it at the end, copper where it is thin
        const float ex = x + 2.5f - 2.5f * shadow, ey = y - 0.30f + 0.30f * shadow, dark = sm(1.42f, 1.10f, std::hypot(ex, ey)) * sm(0.0f, 0.02f, shadow), rust = dark * (1.0f - sm(0.65f, 1.0f, shadow)) * sm(0.70f, 1.35f, std::hypot(ex, ey));
        const float k = mix(0.085f + 0.05f * fill, 1.0f + 0.25f * flash, face) * (1.0f - 0.97f * dark);
        const float cold = 1.0f - face;
        c = { cl(k * (0.99f - 0.25f * cold) + 0.34f * rust), cl(k * (1.0f + 0.35f * cold) + 0.08f * rust), cl(k * (1.04f + 1.7f * cold) + 0.05f * rust) };
        o = { moon.x + o.x * big, moon.y + o.y * big };
    });
    if (over > 0.0f) { p.sprite(pRound, moon, 720 + 900 * flash, 720 + 900 * flash, 0, { 0.80f, 0.94f, 1.0f }, 0.80f * flash * flash); }
    // totality: only its rim
    const float rim = sm(0.55f, 0.95f, shadow) * (1.0f - sm(0.50f, 0.95f, out));
    if (rim > 0.0f) { circle(202.0f, 90.0f, kIce, 0.45f * rim, 0, 1); circle(199.0f, 24.0f, kPale, 0.95f * rim, 0, 1); const V2 bead{ moon.x + 150.0f, moon.y - 132.0f }; Set(p, pStar, bead, 0.3f, 2.6f * rim, kPale, rim); }

    // ---- the clouds of the painting below and beside it, lit by the moon; its full light drives them apart
    const auto cloud = [&](int id, V2 o, float k, float alpha, float flip, Tint c) {
        Set(p, id, o, 0.0f, k, c, alpha, 4, 3, [&](V2 v) { return V2{ v.x * flip, v.y + 7.0f * std::sin(v.x * 0.010f + t * 1.6f) }; });
    };
    const float bright = 0.13f + 0.10f * apart + 0.50f * fill * apart + 0.18f * step * apart + 0.30f * flash, l = cl(bright * (1.0f - 0.88f * shadow));
    const float thrown = 190.0f * (1.0f - std::exp(-after * 6.0f)) + 40.0f * after, away = 420.0f * (1.0f - apart);
    const Tint far{ l * 0.62f, l * 0.66f, l * 0.84f }, nearer{ l, l * 0.98f, l };
    const float low = std::min(ground - 60.0f, 860.0f);
    cloud(pCloudR, { -760.0f - thrown - 26.0f * t, low - 230.0f + 0.2f * thrown }, 1.45f, 0.85f, -1.0f, far); cloud(pCloudL, { 800.0f + thrown + 26.0f * t, low - 200.0f + 0.2f * thrown }, 1.50f, 0.85f, -1.0f, far);
    cloud(pCloudM, { -60.0f + 20.0f * t, low - 60.0f + 0.7f * thrown + 0.1f * away }, 1.75f, 0.95f, 1.0f, nearer);
    cloud(pCloudL, { -1000.0f - 1.3f * thrown + 14.0f * t, low - 70.0f + 0.4f * thrown }, 1.75f, 1.0f, 1.0f, nearer); cloud(pCloudR, { 1010.0f + 1.3f * thrown - 14.0f * t, low - 90.0f + 0.4f * thrown }, 1.80f, 1.0f, 1.0f, nearer);

    // ---- one bank rolls by right before us and opens the sky
    if (t > 0.30f && t < 1.32f) {
        const float k = cl((t - 0.30f) / 1.02f), go = k * k * (3.0f - 2.0f * k), w = (wideR - wideL), e = sm(0.0f, 0.22f, k) * sm(1.0f, 0.62f, k), g = 0.40f + 0.34f * k;
        cloud(pCloudM, { mix(wideL + 0.30f * w, wideR + 0.75f * w, go), mix(120.0f, 330.0f, go) }, 4.2f + 3.0f * go, 0.92f * e, 1.0f, { g * 0.72f, g * 0.70f, g * 0.95f });
        cloud(pCloudL, { mix(wideR - 0.30f * w, wideL - 0.80f * w, go), mix(-150.0f, -420.0f, go) }, 4.6f + 3.4f * go, 0.88f * e, 1.0f, { g * 0.60f, g * 0.62f, g * 0.95f });
    }

    // ---- star dust thrown out by the full light, and mist
    for (int i = 0; i < 40 && over > 0.0f; ++i) {
        const float a = rnd(61, i) * 2 * kPi, r = 230.0f + 1250.0f * rnd(62, i) * (1.0f - std::exp(-after * 5.0f)), z = 12.0f * (0.5f + rnd(64, i));
        const V2 o{ moon.x + std::cos(a) * r, moon.y + std::sin(a) * r + 60.0f * after * after };
        p.sprite(pRound, o, z, z, 0, i % 3 ? kPale : kRose, 0.9f * (1.0f - sm(0.45f, 1.0f, after)) * p.inside(o, true));
    }
    Haze(p, 33, 9, t, wideL, wideR, ground + 40, ground - 330, 1000, 240, 3.0f, { 0.55f * l + 0.04f, 0.30f * l + 0.03f, 0.62f * l + 0.08f }, { 0.22f * l + 0.02f, 0.40f * l + 0.04f, 0.70f * l + 0.10f }, 0.72f * sm(0.0f, 0.3f, t), 380.0f * flash);
    if (out > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 1000, 420, 1.6f, { 0.04f, 0.04f, 0.14f }, { 0.07f, 0.03f, 0.12f }, 0.7f * sm(0.0f, 0.5f, out), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::phases
