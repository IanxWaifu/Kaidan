// ui/signature_conduit.cpp: Deathrall Origin - Abyssal Conduit. Over an abyss with a cold light at its bottom hangs a thing of
// armour and crystal, shut up behind its own shards. One gem after another kindles; the shards are thrown open, the
// largest right past us, and the rings of signs light up round it. It draws the light in, everything trembles, and then
// what lies below comes up through it in one pillar. The light sinks back, the shards close, its eyes go out last.
#include "signature_conduit.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::conduit {
namespace {
using namespace pen;
#include "conduit_parts.inc"

constexpr float kGem[4] = { 0.40f, 0.56f, 0.72f, 0.86f };   // left, right, the large one, the eye in its chest
constexpr float kOpen = 0.98f;
constexpr float kSurge = 1.88f;
constexpr float kLeave = 2.74f;
constexpr V2 kMid{ 820, 1000 }, kHandL{ 332, 850 }, kHandR{ 1010, 810 }, kTopO{ 1130, 330 }, kEye{ 703, 700 }, kCrown{ 604, 470 }, kLook[2] = { { 604, 565 }, { 668, 541 } }, kHalo{ 596, 430 }, kWell{ 960, 1500 };
constexpr Tint kWhite{ 1, 1, 1 }, kCyan{ 0.14f, 0.70f, 1.0f }, kHot{ 0.80f, 0.97f, 1.0f }, kBlue{ 0.10f, 0.26f, 0.95f }, kDeep{ 0.03f, 0.10f, 0.32f }, kViolet{ 0.30f, 0.12f, 0.62f }, kVoid{ 0.006f, 0.008f, 0.026f };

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
// A piece whose numbers are measured from its own middle or root: set down at `o`, turned, `size` times as large.
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }

// The shards: each turns about one point (a hand, or its own middle) and is carried by the body.
struct Hold { V2 pin{}, off{}; float turn = 0, big = 1; };
V2 Held(V2 p, const Hold& h) {
    p = { h.pin.x + (p.x - h.pin.x) * h.big, h.pin.y + (p.y - h.pin.y) * h.big };
    p = Turn(p, h.pin, h.turn);
    return { p.x + h.off.x, p.y + h.off.y };
}
float Spring(float x) { return x <= 0.0f ? 0.0f : 1.0f - std::exp(-x * 9.0f) * (std::cos(x * 15.0f) + 0.45f * std::sin(x * 15.0f)); }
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
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float free_ = t - kOpen, hit = t - kSurge, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.40f, 0.80f, out), live = 1.0f - black;
    const float open = sm(-0.02f, 0.06f, free_), blow = free_ < 0.0f ? 0.0f : std::exp(-free_ * 5.0f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.2f), over = sm(-0.01f, 0.06f, hit), sunk = 1.0f - sm(0.05f, 0.62f, out);
    const float gather = sm(1.40f, 1.82f, t) * (1.0f - over), ring = hit > 0.0f ? std::exp(-after * 6.5f) * std::cos(after * 30.0f) : 0.0f, shut = sm(0.05f, 0.95f, out);
    float gem[4], spark = 0.0f;
    for (int i = 0; i < 4; ++i) { const float x = t - kGem[i]; gem[i] = sm(-0.02f, 0.07f, x); if (x > 0.0f) spark += 0.5f * std::exp(-x * 8.0f); }

    // the body floats; it is pressed down while it draws the light in, and lifted by what comes up
    V2 off{ 5.0f * std::sin(t * 1.3f), 14.0f * std::sin(t * 2.0f) + 46.0f * (1.0f - open) + 40.0f * gather - 34.0f * blow * open - 44.0f * over * (0.6f + 0.4f * std::exp(-after * 3.0f)) + 14.0f * ring + 90.0f * shut };
    const float tilt = deg(1.3f) * std::sin(t * 1.6f) - deg(3.0f) * (1.0f - open) + deg(2.2f) * gather - deg(2.6f) * blast + deg(1.0f) * ring;
    const float s = 7.0f * spark * spark + 9.0f * blow * blow + 18.0f * flash * flash + 5.0f * gather * gather;
    off.x += s * std::sin(t * 83.0f); off.y += s * std::sin(t * 97.0f + 1.0f);
    const auto carry = [&](V2 o) { o = Turn(o, { 800, 1100 }, tilt); return V2{ o.x + off.x, o.y + off.y }; };

    // the shards
    const float a0 = Spring(free_), a1 = Spring(free_ - 0.04f), a2 = 1.0f - std::pow(1.0f - cl((free_ + 0.02f) / 0.52f), 2.4f), pull = 0.16f * gather + 0.70f * shut, kick = blast * 0.9f;
    Hold left, right, top;
    left.pin = kHandL; right.pin = kHandR; top.pin = kTopO;
    left.turn = deg(33.0f) * (1.0f - a0 + pull) - deg(7.0f) * kick + deg(1.6f) * std::sin(t * 1.9f) + deg(2.0f) * ring + deg(0.9f) * gather * std::sin(t * 71.0f);
    right.turn = -deg(40.0f) * (1.0f - a1 + pull) + deg(7.0f) * kick + deg(1.8f) * std::sin(t * 1.7f + 1.0f) - deg(2.0f) * ring + deg(0.9f) * gather * std::sin(t * 77.0f);
    const float shutTop = cl(1.0f - a2 + 0.10f * gather + 0.62f * shut), arc = std::sin(kPi * a2);
    top.turn = deg(56.0f) * shutTop + deg(16.0f) * arc - deg(4.0f) * kick + deg(1.4f) * std::sin(t * 1.5f + 2.0f) + deg(0.7f) * gather * std::sin(t * 67.0f);
    top.off = { -330.0f * shutTop + 330.0f * arc + 40.0f * kick, 560.0f * shutTop + 140.0f * arc - 46.0f * kick + 12.0f * std::sin(t * 1.9f + 1.0f) };
    top.big = 1.0f + 1.75f * arc;
    left.off = { -34.0f * kick, 0.0f }; right.off = { 0.0f, 0.0f };

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.335f, 0.385f, sm(0.0f, 0.95f, t)) + 0.105f * sm(-0.02f, 0.10f, free_) + 0.014f * blow - 0.028f * gather + 0.080f * sm(-0.04f, 0.05f, hit) + 0.016f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.060f * sm(0.0f, 0.95f, out);
    p.midx = mix(780.0f, 830.0f, open); p.midy = mix(1000.0f, 880.0f, open); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);
    const float pulse = 0.94f + 0.06f * std::sin(t * 27.0f), well = (0.34f * sm(0.05f, 0.5f, t) + 0.10f * spark + 0.30f * open + 0.25f * gather + 0.55f * over) * sunk * pulse;
    const V2 eye = carry(kEye), halo = carry(kHalo), mouth = carry(kWell);

    // ---- the abyss: cold light at its bottom, dark blue and violet mist over it
    const float storm = (0.24f * sm(0.05f, 0.4f, t) + 0.10f * spark + 0.36f * open + 0.18f * blow + 0.40f * over) * (1.0f - 0.35f * gather) * live;
    Air(p, pRound, { 820, 1000 }, 2500, 1800, mix({ 0.03f, 0.07f, 0.24f }, { 0.05f, 0.20f, 0.46f }, over), 0.95f * cl(storm * 1.7f));
    Air(p, pRound, { 900, ground + 60.0f }, 1500, 720, { 0.10f, 0.52f, 0.95f }, 0.50f * cl(well * 1.4f));
    Haze(p, 5, 10, t * 0.8f, wideL + 300, wideR - 200, 1500, ceil_ + 100, 950, 330, 3.2f, mix(kViolet, kDeep, 0.35f), mix(kBlue, kDeep, 0.55f), 0.75f * storm, 420.0f * blow + 520.0f * blast, true);

    // ---- the pillar: what lies below comes up behind it, through it and out of sight
    const float up = over * (0.55f + 0.45f * std::exp(-after * 1.8f)) * sunk, rise = mix(ground + 500.0f, 700.0f, sm(-0.03f, 0.05f, hit));
    if (up > 0.005f) {
        Air(p, pRound, { 880, rise }, 760 + 240 * flash, 2300, { 0.08f, 0.42f, 1.0f }, 0.62f * up);
        Air(p, pRound, { 900, rise }, 330 + 160 * flash, 2100, { 0.34f, 0.86f, 1.0f }, 0.60f * up);
    }
    const float flow = cl(0.20f * open + 0.95f * over) * sunk;
    if (flow > 0.01f) for (int i = 0; i < 34; ++i) {
        const float life = mix(0.62f, 0.34f, over) * (0.8f + 0.5f * rnd(31, i)), ph = t / life + rnd(32, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 43 + i;
        const float g = rnd(33, n) - 0.5f, x = 900.0f + g * (820.0f + 700.0f * f * f), y = mix(ground + 200.0f, ceil_ - 300.0f, f);
        p.sprite(pRound, { x, y }, 260.0f + 300.0f * rnd(34, n), 13.0f + 16.0f * rnd(35, n), kPi * 0.5f - g * 0.5f, i % 3 ? kCyan : kHot, 0.62f * flow * std::sin(kPi * f) * (1.0f - 0.6f * std::fabs(g)));
    }

    // ---- the ring of signs behind its head, with its rays
    const float crown = sm(0.10f, 0.42f, free_) * (1.0f - 0.35f * gather + 0.25f * over) * sunk, grown = 1.0f - std::pow(1.0f - cl((free_ - 0.08f) / 0.40f), 3.0f);
    if (crown > 0.01f) {
        p.sprite(pRound, halo, 520, 520, 0, { 0.12f, 0.62f, 1.0f }, 0.62f * crown);
        p.sprite(pRays, halo, 620 + 420 * blast, 620 + 420 * blast, 0.10f * t, { 0.50f, 0.92f, 1.0f }, (0.42f + 0.4f * flash) * crown);
        Ring(p, kHalo, 222.0f * grown, 222.0f * grown, 0.0f, 0.55f * t, 34.0f, 0.95f * crown, 0, { 0.62f, 0.95f, 1.0f }, carry);
        Ring(p, kHalo, 128.0f * grown, 128.0f * grown, 0.0f, -0.8f * t, 20.0f, 0.60f * crown, 0, { 0.45f, 0.86f, 1.0f }, carry);
    }
    const float band = sm(0.04f, 0.30f, free_) * (0.85f + 0.15f * over) * (1.0f - sm(0.10f, 0.70f, out)), reach = 1.0f - std::pow(1.0f - cl((free_ - 0.02f) / 0.42f), 3.0f), spin = -1.1f * t - 2.6f * sm(1.40f, 2.1f, t);
    const Tint signs = mix(Tint{ 0.55f, 0.66f, 1.0f }, kHot, 0.4f + 0.4f * over);
    Ring(p, { 820, 1005 }, 455.0f * reach, 82.0f * reach, deg(-22.6f), spin, 38.0f, 0.90f * band, -1, signs, carry);

    // ---- it itself
    const float seen = 0.09f + 0.07f * sm(0.1f, 0.5f, t) + 0.10f * spark + 0.52f * open + 0.20f * blow - 0.16f * gather + 0.26f * over, him = 1.0f - sm(0.64f, 0.92f, out);
    const auto shade = [&](V2 at, float far) {
        const float low = std::exp(-std::max(ground - at.y, 0.0f) / 900.0f) * well, de = std::hypot(at.x - eye.x, at.y - eye.y), dh = std::hypot(at.x - halo.x, at.y - halo.y);
        const float glow = 0.26f * low + 0.22f * gem[3] * (0.4f + 0.6f * open + 0.8f * gather) * sunk * std::exp(-de / 260.0f) + 0.16f * crown * std::exp(-dh / 330.0f) + 0.24f * flash, k = seen * far * (1.0f - 0.55f * sm(0.05f, 0.6f, out));
        return Tint{ cl((k * 0.98f + 0.30f * glow) * live), cl((k + 0.95f * glow) * live), cl((k * 1.05f + 1.20f * glow) * live) };
    };
    p.part(pBody, 8, 12, kWhite, him, [&](V2& o, float&, Tint& c) {
        const float hem = sm(1180.0f, 1560.0f, o.y);
        o.x += hem * (13.0f * std::sin(t * 2.3f + o.y * 0.006f) + 26.0f * (o.x - 850.0f) / 400.0f * (blast - 0.6f * gather)); o.y -= hem * 40.0f * blast;
        o = carry(o); c = shade(o, 1.0f);
    });
    // its hem is lost in what streams out under it
    const float stream = (0.30f * sm(0.1f, 0.6f, t) + 0.35f * open + 0.55f * over) * sunk;
    p.sprite(pRound, { mouth.x - 40.0f, mouth.y + 60.0f }, 560, 250, 0, { 0.08f, 0.60f, 0.98f }, 0.50f * stream);
    for (int i = 0; i < 22; ++i) {
        const float life = 0.95f + 0.4f * rnd(51, i), ph = t / life + rnd(52, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 31 + i;
        const float g = rnd(53, n) * 2.0f - 1.0f, z = rnd(54, n), a = kPi * 0.5f - g * 1.25f, r = (90.0f + (700.0f + 500.0f * z) * f) * (1.0f + 0.4f * blast);
        const V2 o{ mouth.x - 40.0f + std::cos(a) * r, mouth.y - 40.0f + std::sin(a) * r * 0.62f };
        p.sprite(pMist0 + n % 3, o, mix(120.0f, 480.0f, f), mix(46.0f, 130.0f, f), a * 0.72f + 0.45f * g, mix(kCyan, z < 0.4f ? kViolet : kDeep, 0.65f * f), 0.62f * stream * std::sin(kPi * std::pow(f, 0.6f)) * p.inside(o, true));
    }
    const auto lamp = [&](V2 o, float r, float e, float lean = 0.0f) {
        if (e <= 0.01f) return;
        p.sprite(pRound, o, r * 2.1f, r * 1.8f, lean, kCyan, 0.50f * e); p.sprite(pRound, o, r * 0.62f, r * 0.52f, lean, kHot, 0.75f * e);
    };
    const float power = (0.55f + 0.25f * open + 0.35f * gather + 0.30f * over) * pulse * sunk;
    lamp(eye, 74.0f, gem[3] * power); lamp(carry(kCrown), 34.0f, gem[3] * power);
    const float look = sm(0.02f, 0.14f, t - kGem[3]) * (1.0f - sm(0.82f, 0.98f, out));
    for (const V2 e : kLook) { const V2 o = carry(e); p.sprite(pRound, o, 52, 44, 0, kCyan, 0.75f * look); p.sprite(pRound, o, 17, 14, 0, kHot, 0.95f * look); }
    Ring(p, { 820, 1005 }, 455.0f * reach, 82.0f * reach, deg(-22.6f), spin, 38.0f, band, 1, signs, carry);

    // ---- its shards
    const auto shard = [&](int id, const Hold& h, float lit_, float far, bool carried) {
        p.part(id, 2, 3, kWhite, him, [&](V2& o, float&, Tint& c) { o = Held(o, h); if (carried) o = carry(o); c = shade(o, far); c = { cl(c.r + 0.05f * lit_), cl(c.g + 0.15f * lit_), cl(c.b + 0.24f * lit_) }; });
    };
    const auto at = [&](V2 o, const Hold& h, bool carried) { o = Held(o, h); return carried ? carry(o) : o; };
    shard(pRight, right, gem[1] * power * live, 1.05f, true);
    lamp(at({ 1262, 585 }, right, true), 92.0f, 0.85f * gem[1] * power); lamp(at({ 1030, 690 }, right, true), 52.0f, 0.75f * gem[1] * power);
    shard(pLeft, left, gem[0] * power * live, 1.05f, true);
    lamp(at({ 152, 615 }, left, true), 116.0f, 0.85f * gem[0] * power, 1.3f);
    const float close_ = 1.0f - 0.62f * sm(0.35f, 1.0f, arc);                                                             // out of the light while it goes by us
    shard(pTop, top, gem[2] * power * live, close_, false);
    lamp(at({ 1010, 195 }, top, false), 124.0f * top.big, 0.85f * gem[2] * power, 0.5f + top.turn);

    // ---- it draws the light in: from the gems and from below, into the eye
    if (gather > 0.01f) {
        const V2 from[] = { at({ 152, 615 }, left, true), at({ 1262, 585 }, right, true), at({ 1010, 195 }, top, false), { mouth.x, mouth.y + 200.0f } };
        for (int i = 0; i < 44; ++i) {
            const float life = 0.34f + 0.22f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph), k = f * f;
            const int n = (int)std::floor(ph) * 47 + i;
            const V2 a = from[i % 4], m{ (a.x + eye.x) * 0.5f + (rnd(9, n) - 0.5f) * 420.0f, (a.y + eye.y) * 0.5f + (rnd(10, n) - 0.5f) * 420.0f };
            const auto on = [&](float u) { return V2{ (1 - u) * (1 - u) * a.x + 2 * u * (1 - u) * m.x + u * u * eye.x, (1 - u) * (1 - u) * a.y + 2 * u * (1 - u) * m.y + u * u * eye.y }; };
            const V2 o = on(k), z = on(std::min(k + 0.03f, 1.0f));
            p.sprite(pRound, o, 26.0f + 46.0f * f, 9.0f + 6.0f * rnd(12, n), std::atan2(z.y - o.y, z.x - o.x), i % 3 ? kCyan : kHot, 0.85f * gather * sm(0.0f, 0.2f, f) * p.inside(o, true));
        }
    }
    if (hit > -0.02f) {
        p.sprite(pRound, eye, 1700, 1700, 0, { 0.34f, 0.78f, 1.0f }, 0.62f * flash * flash * live); p.sprite(pRound, eye, 460, 460, 0, kHot, 0.85f * flash * flash * live);
        for (int i = 0; i < 30; ++i) {                                                                                    // motes, borne up and away by it
            const float a = rnd(61, i) * 2 * kPi, x = after, r = (300.0f + 1000.0f * rnd(62, i)) * (1.0f - std::exp(-x * 3.0f)), e = (1.0f - sm(0.35f, 1.0f, x)) * live;
            const V2 o{ eye.x + std::cos(a) * r, eye.y + std::sin(a) * r - 420.0f * x * (0.5f + rnd(63, i)) };
            p.sprite(pRound, o, 15.0f * (0.5f + rnd(64, i)), 13.0f * (0.5f + rnd(64, i)), 0, i % 3 ? kCyan : kHot, 0.9f * e * p.inside(o, true));
        }
    }

    // ---- mist: low over the abyss, thrown aside when it opens and when it surges, and over all of it at the end
    const float lit = 0.36f + 0.40f * open + 0.26f * over;
    Haze(p, 31, 9, t, wideL, wideR, ground + 30, ground - 300, 820, 200, 2.8f, { 0.08f * lit, 0.32f * lit, 0.72f * lit }, { 0.28f * lit, 0.13f * lit, 0.58f * lit }, 0.85f * sm(0.0f, 0.3f, t) * live, 340.0f * blow + 420.0f * blast);
    const float close = sm(0.10f, 0.62f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 850, 360, 1.6f, { 0.04f, 0.06f, 0.20f }, { 0.10f, 0.04f, 0.20f }, 0.70f * close * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::conduit
