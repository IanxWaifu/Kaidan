// ui/signature_gilgamesh.cpp: CXyz Gilgamesh the First True King. He stands in the night, his cloak on the wind. A white
// dove comes flying out of the dark on the right, beats back over his raised hand, settles on it and folds its wings.
// It is still for a breath. Then the king's power stands up round him: the mist is thrown aside, light falls on him from
// above, his cloak is flung open. The mist closes over him, his eyes last.
#include "signature_gilgamesh.hpp"
#include "signature_pen.hpp"
#include <algorithm>

namespace kaidan::signature_fx::gilgamesh {
namespace {
using namespace pen;
#include "gilgamesh_parts.inc"

constexpr float kLand = 1.30f, kMight = 1.72f, kLeave = 2.86f;                      // the dove is down; his power; he goes
constexpr Tint kWhite{ 1, 1, 1 }, kPale{ 0.80f, 0.84f, 1.0f }, kRed{ 1.0f, 0.10f, 0.14f }, kCrimson{ 0.86f, 0.07f, 0.20f }, kViolet{ 0.46f, 0.36f, 1.0f }, kGold{ 1.0f, 0.74f, 0.42f }, kVoid{ 0.010f, 0.008f, 0.026f };
constexpr float kHinge = 1345.0f, kReach = 1260.0f;                                // where the cloak hangs on him, and how far it goes out from there

// Wide light that is gone before it reaches the sides of the screen.
void Air(const Pen& p, int id, V2 o, float rx, float ry, Tint c, float alpha, float turn = 0.0f) {
    const float *m = kPart[id], w = ImGui::GetIO().DisplaySize.x, ca = std::cos(turn), sa = std::sin(turn);
    p.part(id, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
        const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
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
        o.x += push * (o.x < 1700.0f ? -1.0f : 1.0f);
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
// The dove round its shoulders at `o`. `ph` drives the wings, whose tips follow after; `fold` 1 = laid along its back.
void Dove(const Pen& p, V2 o, float size, float turn, float ph, float fold, float force, bool left, Tint c, float alpha) {
    const float ca = std::cos(turn), sa = std::sin(turn), f = left ? 1.0f : -1.0f, rise = (0.20f + 0.80f * std::cos(ph)) * (1.0f - fold);
    const auto put = [&](V2 v) { v = { v.x * f * size, (v.y + 16.0f * rise * force) * size }; return V2{ o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; };
    const auto wing = [&](int id, float axis, float to, float shade) {               // axis: how it points in the painting; to: how it lies when folded
        const float ax = std::cos(axis), ay = std::sin(axis), bx = std::cos(to), by = std::sin(to);
        p.part(id, 5, 6, c, alpha, [&](V2& v, float&, Tint& s) {
            const float along = v.x * ax + v.y * ay, side = -v.x * ay + v.y * ax, far_ = cl(along / 350.0f);
            const float b = 0.16f + 0.84f * (mix(1.0f, std::cos(ph - 1.05f * far_), force)), wide = 1.0f + 0.42f * (1.0f - std::fabs(b));
            const V2 open{ v.x * wide, v.y * b }, shut{ 16.0f + bx * along * 0.52f - by * side * 0.50f, 16.0f + by * along * 0.52f + bx * side * 0.50f };
            v = put({ mix(open.x, shut.x, fold), mix(open.y, shut.y, fold) });
            const float d = mix(0.70f + 0.30f * std::fabs(b), shade - 0.10f * far_, fold);
            s = { s.r * d, s.g * d, s.b * d };
        });
    };
    wing(pWingl, deg(-111.0f), deg(20.0f), 0.74f);
    p.part(pDove, 2, 2, c, alpha, [&](V2& v, float&, Tint&) { v = put({ v.x, v.y - 7.0f }); });
    wing(pWingr, deg(-66.0f), deg(14.0f), 0.96f);
}
// Smoke that rises: soft puffs, each its own way. The aura, and what boils up out of the mist.
void Rise(const Pen& p, int seed, int count, float t, V2 o, float spread, float tall, float r0, float r1, float life, Tint a, Tint b, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 37 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), side = (k - 0.5f) * 2.0f, r = mix(r0, r1, std::sqrt(f)) * (0.75f + 0.5f * g);
        const V2 at{ o.x + side * spread * (1.0f - 0.35f * f) + 60.0f * std::sin(t * 1.7f + i * 2.1f) * f, o.y - tall * f * (0.65f + 0.7f * g) };
        p.sprite(pSmoke0 + (n & 1), at, r, r * 1.35f, k * 6.3f + side * 0.8f * f, mix(a, b, g), alpha * std::pow(std::sin(kPi * std::pow(f, 0.75f)), 1.2f) * p.inside(at, false));
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kMight, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.82f, 1.0f, out)), black = sm(0.40f, 0.82f, out), live = 1.0f - black;
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 4.6f), over = sm(-0.03f, 0.08f, hit), blast = over * std::exp(-after * 2.0f);
    const float woken = sm(0.15f, 1.0f, t), down = sm(kLand - 0.05f, kLand + 0.10f, t), gather = sm(kLand + 0.06f, kMight - 0.04f, t) * (1.0f - over);
    const float surge = over * (0.78f + 0.22f * std::sin(after * 9.0f - 0.6f)) * (1.0f - 0.8f * sm(0.0f, 0.7f, out));                 // his power breathes

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 17.0f * flash * flash + 2.6f * gather * gather + 2.0f * surge;
    p.size = mix(0.500f, 0.615f, sm(0.0f, 1.25f, t)) + 0.030f * gather + 0.050f * over + 0.020f * flash + 0.012f * sm(0.1f, 1.1f, hit) - 0.03f * sm(0.0f, 0.9f, out);
    p.midx = 1715.0f - s * std::sin(t * 83.0f); p.midy = mix(800.0f, 742.0f, sm(0.0f, 1.25f, t)) - 14.0f * over - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- the night behind him: far banks of mist, then the light that breaks through them
    const float storm = (0.26f + 0.26f * woken + 0.10f * gather + 0.34f * over) * sm(0.02f, 0.35f, t) * live;
    Air(p, pRound, { 1750, 700 }, 2300, 1500, mix({ 0.08f, 0.07f, 0.25f }, { 0.22f, 0.16f, 0.50f }, over), 0.95f * cl(storm * 1.5f));
    Air(p, pRound, { 1750, 1300 }, 1800, 700, mix(kPale, kViolet, 0.35f), (0.12f * woken + 0.08f * gather + 0.26f * over + 0.26f * flash) * live);
    Air(p, pRound, { 1790, 700 }, 1050, 1250, kCrimson, (0.05f * gather + 0.34f * surge) * live);
    if (over > 0.0f) p.sprite(pRays, { 1790, 520 }, 1500 + 500 * flash, 1500 + 500 * flash, 0.12f * t, mix(kPale, kViolet, 0.3f), (0.26f + 0.40f * flash) * surge * live);
    Haze(p, 5, 10, t * 0.8f, wideL + 150, wideR - 150, 1350, ceil_ + 100, 950, 300, 3.0f, { 0.13f, 0.11f, 0.34f }, { 0.36f, 0.32f, 0.64f }, 0.66f * storm, 420.0f * blast, true);
    // light that falls on him from above
    {
        const float a = (0.10f * woken + 0.16f * gather + 0.62f * over + 0.25f * flash) * live * (1.0f - sm(0.0f, 0.6f, out));
        p.sprite(pShafts, { 1760, 520 }, 1250, 1050, 0.02f * std::sin(t * 1.1f), mix(kPale, kGold, 0.25f), 1.00f * a);
        p.sprite(pShafts, { 1800, 480 }, 760, 1000, -0.03f * std::sin(t * 1.4f), { 1.0f, 0.93f, 0.88f }, 0.80f * a);
    }

    // ---- light on him
    const float seen = 0.17f + 0.42f * woken - 0.05f * gather + 0.30f * over, gone = 1.0f - 0.78f * sm(0.10f, 0.65f, out);
    const auto lit = [&](V2 at) {
        const float d = std::hypot(at.x - 1800.0f, at.y - 300.0f), k = seen * (1.0f - 0.36f * sm(450.0f, 1500.0f, d) * (1.0f - 0.45f * over)) * gone + 0.34f * flash;
        const float up = hit > 0.0f ? std::exp(-std::pow((at.y - 1500.0f + after * 3600.0f) / 260.0f, 2.0f)) : 0.0f, under = surge * sm(700.0f, 1400.0f, at.y);         // a wave of light goes up him; the aura lights him from below
        return Tint{ cl((k + 0.40f * up + 0.16f * under) * live), cl((k * 0.99f + 0.30f * up + 0.03f * under) * live), cl((k * (1.10f - 0.06f * over) + 0.42f * up + 0.09f * under) * live) };
    };
    const float breath = std::sin(t * 2.2f), lean = deg(0.5f) * std::sin(t * 1.3f) - deg(0.8f) * gather + deg(1.0f) * blast;
    const auto stand = [&](V2 v) { v = Turn(v, { 1800, 1650 }, lean); v.y += 3.0f * breath * sm(1300.0f, 500.0f, v.y) + 9.0f * gather - 10.0f * over; return v; };

    // ---- the cloak lives on the wind behind him. The cloth only swings up and down across the wind and is drawn a little
    // closer or farther along it, never so much that it folds back over itself: its hem and its points stay whole.
    const float flung = sm(-0.02f, 0.18f, hit) + 0.10f * std::exp(-after * 4.5f) * std::sin(after * 13.0f) * over, wind = 0.80f + 0.20f * woken - 0.20f * gather + 0.20f * over + 0.35f * blast;
    const float spread = mix(0.74f - 0.05f * gather + 0.03f * std::sin(t * 1.9f), 0.97f, flung);                                // how far it reaches out
    const auto cloak = [&](int id) {
        p.part(id, 30, 16, kWhite, 1.0f, [&](V2& v, float&, Tint& c) {
            const float r = std::max(kHinge - v.x, 0.0f), k = std::min(r / kReach, 1.0f), back = std::max(v.x - kHinge, 0.0f), y0 = v.y;
            const float ph = t * 8.4f - r * 0.0056f + y0 * 0.0012f, ph2 = t * 12.6f - r * 0.0094f - y0 * 0.0022f;
            const float up = (62.0f * k + 58.0f * k * k) * wind * std::sin(ph) + 24.0f * k * k * wind * std::sin(ph2), along = 26.0f * k * wind * std::sin(ph * 0.8f + 1.1f);
            const V2 q = stand({ kHinge + back - r * spread + along, y0 + up + 46.0f * k * k + 120.0f * k * sm(480.0f, 0.0f, y0) - 34.0f * k * blast + (1.0f - spread) * 0.30f * r * mix(1.0f, 0.6f, sm(400.0f, 1000.0f, y0)) });
            v = q;
            const Tint l = lit(q);
            const float m = 0.98f + 0.26f * k * wind * std::cos(ph) + 0.10f * k * std::cos(ph2);                                 // folds catch the light as they pass
            c = { cl(l.r * m * 1.10f + 0.03f * over), cl(l.g * m * 1.06f + 0.02f * over), cl(l.b * m * 1.14f + 0.04f * over) };
        });
    };
    // the aura: it stands on his outline, near and wide, and smoke of it goes up
    const auto halo = [&](Tint c, float grow, float alpha, float ph) {
        p.part(pHalo, 8, 12, c, alpha * live, [&](V2& v, float& a, Tint&) {
            const float up = sm(1500.0f, 0.0f, v.y), y0 = v.y;
            v = { 1790.0f + (v.x - 1790.0f) * grow + 26.0f * up * std::sin(t * 4.6f + y0 * 0.008f + ph), 1500.0f + (v.y - 1500.0f) * grow + 16.0f * up * std::sin(t * 6.1f + v.x * 0.009f + ph) };
            v = stand(v); a = 1.0f - sm(1350.0f, 1500.0f, y0);
        });
    };
    const float power = 0.10f * woken + 0.34f * gather + 0.95f * surge;
    halo({ 0.56f, 0.04f, 0.14f }, 1.13f, 0.62f * power, 0.0f); halo({ 0.38f, 0.30f, 0.86f }, 1.05f, 0.46f * power, 2.0f); halo(kPale, 1.005f, 0.22f * power + 0.30f * flash, 4.0f);
    Rise(p, 81, 22, t * 1.05f, { 1780, 1500 }, 860.0f, 1500.0f, 200.0f, 520.0f, 1.15f, { 0.60f, 0.05f, 0.17f }, { 0.30f, 0.20f, 0.66f }, 0.62f * power * live);
    Rise(p, 87, 10, t * 1.25f, { 1780, 1450 }, 560.0f, 1650.0f, 120.0f, 330.0f, 0.95f, { 0.80f, 0.42f, 0.62f }, { 0.62f, 0.58f, 0.98f }, 0.40f * power * live);

    cloak(pCloak);                                                                       // over the aura, so the cloth is solid

    // ---- a ring of light runs out over the ground, its far half behind him
    const auto ring = [&](bool front) {
        for (int j = 0; j < 2; ++j) {
            const float x = after - 0.10f * j;
            if (hit <= 0.0f || x <= 0.0f || x > 0.8f) continue;
            constexpr int kN = 41;
            V2 v[kN];
            const float r = 2500.0f * (1.0f - std::exp(-x * 3.0f)), e = std::exp(-x * 3.6f);
            for (int i = 0; i < kN; ++i) { const float b = (front ? 0.0f : kPi) + kPi * i / (kN - 1); v[i] = { 1790.0f + std::cos(b) * r, 1440.0f + std::sin(b) * r * 0.15f }; }
            Strip(p, pStreamline, v, kN, 0.90f * e * live, [&](float k, float& w, float& al) { w = 90.0f + 520.0f * x; al = sm(0.06f, 0.30f, k) * sm(0.94f, 0.70f, k); return mix(kPale, j ? kCrimson : kViolet, 0.35f + 0.4f * j); });
        }
    };
    ring(false);
    Haze(p, 23, 9, t * 0.9f, 700, 2900, 1520, 1330, 820, 170, 2.8f, { 0.20f, 0.17f, 0.42f }, { 0.46f, 0.40f, 0.74f }, (0.50f + 0.30f * over) * sm(0.0f, 0.3f, t) * live, 300.0f * blast);

    // ---- the king
    const auto foot = [](float y) { return 1.0f - sm(1560.0f, 1760.0f, y); };
    p.part(pTail, 9, 5, kWhite, 1.0f, [&](V2& v, float& a, Tint& c) {
        const float k = sm(1540.0f, 980.0f, v.x), y0 = v.y; c = lit(v); a = (1.0f - sm(1385.0f, 1550.0f, y0 + (1200.0f - v.x) * 0.36f)) * sm(955.0f, 1060.0f, v.x + (1444.0f - y0) * 0.6f);
        v = stand({ v.x - 26.0f * k * blast, v.y + 30.0f * k * std::sin(t * 5.6f - (1540.0f - v.x) * 0.008f) - 60.0f * k * blast });
    });
    p.part(pBody, 10, 22, kWhite, 1.0f, [&](V2& v, float& a, Tint& c) { c = lit(v); a = foot(v.y) * (1.0f - sm(1415.0f, 1530.0f, v.y) * sm(1760.0f, 1480.0f, v.x)); v = stand(v); });
    const float weight = down * std::exp(-std::max(t - kLand, 0.0f) * 7.0f) * std::sin(std::max(t - kLand, 0.0f) * 19.0f);     // the dove's weight comes on his hand
    const float lift = deg(34.0f) * (1.0f - sm(0.35f, 1.10f, t)) + deg(4.5f) * weight - deg(5.0f) * over * (0.7f + 0.3f * std::exp(-after * 2.0f)) + deg(0.8f) * std::sin(t * 2.2f);
    const auto arm = [&](V2 v) { return stand(Turn(v, { 2088, 846 }, lift)); };
    // it comes out of the dark on the right in one long curve, slows, beats back over his hand and lets itself down
    {
        const float x = cl((t - 0.22f) / (kLand - 0.22f)), settle = sm(kLand - 0.02f, kLand + 0.24f, t), slow = 1.0f - std::pow(1.0f - x, 1.9f), brake = sm(0.62f, 0.90f, x) * (1.0f - sm(kLand - 0.05f, kLand + 0.12f, t));
        const V2 perch = arm({ 2250, 641 }), rest{ perch.x + 14.0f, perch.y - 96.0f };
        const float ph = 26.0f * t + 6.0f * brake * (t - 0.9f), hop = 0.45f * blast * (0.5f + 0.5f * std::cos(after * 24.0f));
        V2 o{ rest.x + 1020.0f * (1.0f - slow), rest.y - 520.0f * std::pow(1.0f - x, 1.25f) + 190.0f * std::sin(kPi * slow) * (1.0f - x) - 96.0f * brake };
        o.y += (1.0f - settle) * 13.0f * std::sin(ph + 1.2f);
        const float turn = mix(-0.10f - 0.12f * std::sin(kPi * x), 0.34f, brake) * (1.0f - settle) + 0.40f * settle + 0.03f * std::sin(t * 3.0f) * settle, b = 0.50f + 0.25f * woken + 0.10f * down + 0.20f * over;
        Dove(p, o, 0.94f, turn, ph, settle * (1.0f - hop), 1.0f - settle, true, { cl(b * gone * live), cl(b * gone * live), cl(b * 1.07f * gone * live) }, sm(0.0f, 0.10f, x) * p.inside(o, false));
        p.sprite(pRound, o, 300, 260, 0, kPale, (0.13f + 0.20f * gather + 0.14f * surge) * live * sm(0.0f, 0.2f, x));                  // its own white light on him
    }
    p.part(pFore, 3, 3, kWhite, 1.0f, [&](V2& v, float&, Tint& c) { c = lit(v); v = arm(v); });

    // his eyes, red in the dark; the gold on him catches the light
    const float look = (0.95f * sm(0.05f, 0.30f, t) * (1.0f - 0.55f * woken) + 0.22f * gather + 0.20f * surge + 0.25f * flash) * (1.0f - sm(0.72f, 0.95f, out)) + 0.6f * sm(0.2f, 0.5f, out) * (1.0f - sm(0.72f, 0.95f, out));
    for (const V2 e : { V2{ 1816, 242 }, V2{ 1884, 241 } }) { const V2 o = stand(e); const float w = e.x < 1850.0f ? 1.0f : 0.6f; p.sprite(pRound, o, 42, 25, 0, kRed, 0.60f * look * w); p.sprite(pRound, o, 17, 9, 0, { 1.0f, 0.42f, 0.38f }, 0.60f * look * w); }
    const float gold = 0.25f * woken + 0.40f * gather + 0.45f * surge + 0.5f * flash;
    p.sprite(pRound, stand({ 1998, 850 }), 110, 95, 0, { 1.0f, 0.62f, 0.38f }, 0.60f * gold * live * gone); p.sprite(pRound, stand({ 1746, 460 }), 80, 80, 0, { 1.0f, 0.66f, 0.30f }, 0.50f * gold * live * gone);

    // sparks of it go up round him: drawn in first, then thrown up
    for (int i = 0; i < 46; ++i) {
        const float life = 0.7f + 0.7f * rnd(61, i), f = t / life + rnd(62, i), g = f - std::floor(f), z = 5.0f + 6.0f * rnd(63, i), side = rnd(64, i) * 2.0f - 1.0f;
        const V2 o{ 1790.0f + side * (820.0f - 260.0f * g) + 40.0f * std::sin(t * 3.0f + i), 1480.0f - 1350.0f * g * (0.6f + 0.6f * rnd(65, i)) };
        p.sprite(pRound, o, z, z * 1.3f, 0, i % 3 ? mix(kCrimson, kRed, 0.5f) : i % 2 ? kGold : kPale, 0.85f * std::sin(kPi * g) * (0.10f * woken + 0.45f * gather + 0.90f * surge) * live * p.inside(o, true));
    }

    // ---- mist he stands in, in layers, lit from inside by his power
    ring(true);
    const float glow = 0.34f + 0.18f * woken + 0.26f * over;
    const Tint m0{ (0.60f + 0.16f * surge) * glow, 0.56f * glow, 0.98f * glow }, m1{ (0.92f + 0.10f * surge) * glow, 0.88f * glow, 1.16f * glow };
    Rise(p, 91, 9, t, { 1780, 1540 }, 900.0f, 330.0f, 150.0f, 330.0f, 1.5f, m0, m1, (0.20f + 0.34f * surge) * live);
    Haze(p, 31, 13, t, 800, 2800, 1640, 1450, 740, 180, 2.6f, m0, m1, 1.00f * sm(0.0f, 0.3f, t) * live, 230.0f * blast);
    Haze(p, 37, 9, t * 0.9f, wideL, wideR, std::max(ground, 1600.0f) + 40, 1540, 1000, 220, 2.8f, m0, m1, 0.88f * sm(0.0f, 0.3f, t) * live, 420.0f * blast);
    Haze(p, 43, 6, t * 1.2f, wideL + 100, wideR - 100, 1330, 1000, 900, 130, 2.4f, m0, m1, (0.13f + 0.10f * gather + 0.12f * surge) * sm(0.0f, 0.3f, t) * live, 500.0f * blast);         // thin wisps across him, low

    if (flash > 0.01f) p.sprite(pRound, { 1790, 800 }, 1700, 1300, 0, mix(kPale, kViolet, 0.3f), 0.36f * flash * flash * live);
    const float close = sm(0.05f, 0.60f, out);
    if (close > 0.0f) Haze(p, 57, 13, t * 1.4f, wideL + 200, wideR - 200, ground - 100, ceil_ + 200, 1000, 400, 1.6f, { 0.08f, 0.06f, 0.18f }, { 0.18f, 0.14f, 0.32f }, 0.75f * close * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::gilgamesh
