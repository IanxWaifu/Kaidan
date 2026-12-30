// ui/signature_malbriva.cpp: Genosynx Malbriva. She floats in the dark before a ring of light that barely glows, her
// arm drawn in, one leg folded behind the other. Sparks crawl round the ring; then lightning strikes it, it shines out,
// and she opens: arm, legs, sleeves and hair on the wind of it, crimson mist gathering round her. The lightning runs
// round the ring, out of it and into her hand. At the end the ring closes and takes her with it.
#include "signature_malbriva.hpp"
#include "signature_pen.hpp"
#include <iterator>

namespace kaidan::signature_fx::malbriva {
namespace {
using namespace pen;
#include "malbriva_parts.inc"

constexpr float kShine = 1.30f;                        // the ring lights up
constexpr float kGrasp = 2.12f;                        // lightning goes into her hand
constexpr float kLeave = 2.72f;                        // the ring closes
constexpr V2 kRing{ 850, 640 };                        // its middle, behind her head and shoulders
constexpr float kRadius = 575.0f;
constexpr V2 kHand{ 425, 1075 };                       // her palm
constexpr Tint kWhite{ 1, 1, 1 }, kPale{ 1.0f, 0.93f, 0.98f }, kRose{ 1.0f, 0.42f, 0.66f }, kViolet{ 0.62f, 0.34f, 1.0f }, kCrimson{ 0.86f, 0.10f, 0.26f };

struct Pose {
    float t = 0;
    float flow = 0, wind = 0;                          // how far the air has carried hair and cloth, and how much of it there is
    float open = 0;                                    // 0 drawn in, 1 as painted, a little over 1 stretched out
    float sway = 0, lean = 0;                          // of all of her, and of her upper body
    float swing = 0, trail = 0;                        // of the leg in front, and of the one behind it
    float lift = 0;
};

// All of her but what only one piece does: her upper body leans from the hips as one solid piece, the leg swings from the
// hip and folds at the knee, and the whole of her turns slowly where she floats.
V2 Her(V2 p, const Pose& q) {
    const V2 at = p;
    const float shut = 1.0f - q.open;
    const float thigh = std::max(sm(60.0f, 300.0f, (at.x - 900.0f) * 0.90f + (at.y - 1000.0f) * 0.45f), sm(1120.0f, 1250.0f, at.y)), shin = sm(1070.0f, 1330.0f, at.y);
    if (shin > 0.0f) p = Turn(p, { 1235, 1085 }, (deg(19.0f) * shut + q.swing * 1.35f) * shin);
    if (thigh > 0.0f) p = Turn(p, { 930, 980 }, (deg(-9.0f) * shut + q.swing * 0.55f) * thigh);
    const float up = sm(960.0f, 770.0f, at.y);
    if (up > 0.0f) p = Turn(p, { 900, 960 }, q.lean * up);
    p = Turn(p, { 900, 860 }, q.sway);
    p.y -= q.lift;
    return p;
}
// Air: waves that run outward from `root`, stronger the further out.
V2 Air(V2 p, V2 root, const Pose& q, float reach, float amount, float phase) {
    const float dx = p.x - root.x, dy = p.y - root.y, r = std::hypot(dx, dy), w = sm(0.05f * reach, reach, r) * (0.40f + 0.60f * q.wind) * amount;
    if (r < 1.0f) return p;
    const float nx = -dy / r, ny = dx / r, a = w * (std::sin(q.flow - r * 0.0058f + phase) + 0.32f * std::sin(q.flow * 1.9f - r * 0.0125f + phase * 2.1f)), b = 0.30f * w * std::sin(q.flow * 1.25f - r * 0.0070f + phase + 1.2f);
    return { p.x + nx * a + dx / r * b, p.y + ny * a + dy / r * b };
}
// Her right arm: from the shoulder, then from the elbow; the open sleeve waves behind the hand.
V2 Arm(V2 p, const Pose& q) {
    const V2 at = p;
    const float shut = 1.0f - q.open, cloth = sm(430.0f, 170.0f, at.x) * sm(1080.0f, 960.0f, at.y);
    p = Air(p, { 560, 900 }, q, 430, 26.0f * cloth, 0.7f);
    const float fore = sm(640.0f, 520.0f, at.x + (930.0f - at.y) * 0.5f);
    p = Turn(p, { 588, 915 }, (deg(-26.0f) * shut + deg(5.5f) * std::sin(q.t * 2.3f - 0.9f)) * fore);
    p = Turn(p, { 688, 748 }, deg(-25.0f) * shut + deg(4.0f) * std::sin(q.t * 2.3f));
    return Her(p, q);
}

// Mist: wide soft banks that drift sideways, swell, thin out and are followed by others, rolling a little as they go.
void Haze(const Pen& p, int seed, int count, float t, float y0, float y1, float wide, float tall, float life, Tint a, Tint b, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.2f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 29 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), way = i & 1 ? 1.0f : -1.0f, w = wide * (0.75f + 0.5f * k) * (0.85f + 0.35f * f), h = tall * (0.75f + 0.5f * g) * (0.80f + 0.45f * f);
        const V2 o{ mix(-450.0f, 2300.0f, (i + rnd(seed + 3, n)) / count) + way * 330.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 130.0f * f };
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 8, 5, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, false);
        });
    }
}

// A soft band of light through `n` points. look(i, width, alpha, tint) is asked at each of them.
template <class F>
void Band(const Pen& p, const V2* v, int n, bool closed, float width, Tint c, float alpha, F&& look) {
    alpha *= p.show;
    if (alpha <= 0.003f || n < 2) return;
    const int cells = closed ? n : n - 1, m = cells + 1;
    const float* b = kPart[pBeam];
    const float u = (b[0] + b[2] * 0.5f) / kAtlasW, v0 = (b[1] + 1.0f) / kAtlasH, v1 = (b[1] + b[3] - 1.0f) / kAtlasH;
    p.dl->PrimReserve(cells * 6, m * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i < cells; ++i) {
        const unsigned q = base + i * 2;
        for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k);
    }
    for (int i = 0; i < m; ++i) {
        const V2 o = v[i % n], a = closed ? v[(i + n - 1) % n] : v[std::max(i - 1, 0)], z = closed ? v[(i + 1) % n] : v[std::min(i + 1, n - 1)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f);
        float w = width, e = 1.0f;
        Tint s = c;
        look(i, w, e, s);
        w *= 0.5f;
        const ImU32 col = IM_COL32(Pen::byte(s.r), Pen::byte(s.g), Pen::byte(s.b), Pen::byte(e * alpha));
        p.dl->PrimWriteVtx(p.at({ o.x - dy / d * w, o.y + dx / d * w }), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at({ o.x + dy / d * w, o.y - dx / d * w }), { u, v1 }, col);
    }
}

constexpr int kPoints = 33;
// Breaks a smooth path up into a bolt: each half is knocked aside again, half as far.
void Break(V2* v, int seed, float rough) {
    float d[kPoints] = {};
    for (int step = 16, k = 0; step >= 1; step /= 2, ++k)
        for (int i = step; i < kPoints - 1; i += step * 2)
            d[i] = 0.5f * (d[i - step] + d[i + step]) + (rnd(seed + k * 131, i) * 2.0f - 1.0f) * rough * std::pow(0.56f, (float)k);
    V2 o[kPoints];
    std::copy(v, v + kPoints, o);
    for (int i = 1; i < kPoints - 1; ++i) {
        const float dx = o[i + 1].x - o[i - 1].x, dy = o[i + 1].y - o[i - 1].y, l = std::max(std::hypot(dx, dy), 0.001f);
        v[i] = { o[i].x - dy / l * d[i], o[i].y + dx / l * d[i] };
    }
}
// One bolt with its glow. `to`: how far along it has come; `tail` thins it toward its end.
void Glow(const Pen& p, const V2* v, float size, float light, float to, bool tail) {
    float e[kPoints];
    for (int i = 0; i < kPoints; ++i) {
        const float k = (float)i / (kPoints - 1);
        e[i] = p.inside(v[i], true) * sm(to + 0.02f, to - 0.05f, k) * (tail ? 1.0f - 0.85f * k * k : sm(0.0f, 0.10f, k) * sm(1.0f, 0.90f, k));
    }
    const auto look = [&](int i, float& w, float& a, Tint&) { w *= tail ? 1.0f - 0.6f * i / (kPoints - 1) : 1.0f; a = e[i]; };
    Band(p, v, kPoints, false, 130.0f * size, kViolet, 0.20f * light, look);
    Band(p, v, kPoints, false, 50.0f * size, kRose, 0.52f * light, look);
    Band(p, v, kPoints, false, 15.0f * size, kPale, 1.00f * light, look);
}
// A strike of `life` seconds: it leaps across, breaks anew twice while it lasts, each time weaker. Branches leave it.
void Strike(const Pen& p, V2 a, V2 b, float age, float life, int seed, float size, float light, float rough, int branches) {
    if (age < 0.0f || age >= life) return;
    const float f = age / life;
    const int turn = f < 0.34f ? 0 : f < 0.66f ? 1 : 2;
    const float part = turn == 0 ? f / 0.34f : turn == 1 ? (f - 0.34f) / 0.32f : (f - 0.66f) / 0.34f;
    light *= (turn == 0 ? 1.0f : turn == 1 ? 0.78f : 0.55f) * (1.0f - (turn == 2 ? 1.0f : 0.45f) * part);
    seed += turn * 977;
    const float len = std::hypot(b.x - a.x, b.y - a.y), to = turn ? 1.1f : sm(0.0f, 0.45f, part) * 1.1f;
    V2 v[kPoints], w[kPoints];
    for (int i = 0; i < kPoints; ++i) { const float k = (float)i / (kPoints - 1); v[i] = { mix(a.x, b.x, k), mix(a.y, b.y, k) }; }
    Break(v, seed, rough * len);
    for (int j = 0; j < branches; ++j) {
        const int at = 5 + (int)(rnd(seed + 7, j) * 20.0f);
        if (to < (float)at / (kPoints - 1)) continue;
        const float way = std::atan2(b.y - a.y, b.x - a.x) + (rnd(seed + 8, j) < 0.5f ? -1.0f : 1.0f) * mix(0.35f, 0.85f, rnd(seed + 9, j)), l = len * mix(0.20f, 0.42f, rnd(seed + 10, j));
        for (int i = 0; i < kPoints; ++i) { const float k = (float)i / (kPoints - 1); w[i] = { v[at].x + std::cos(way) * l * k, v[at].y + std::sin(way) * l * k }; }
        Break(w, seed + 40 + j, 0.16f * l);
        Glow(p, w, size * 0.55f, light * 0.75f, to, true);
    }
    Glow(p, v, size, light, to, true);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.38f, t) * (1.0f - sm(0.80f, 1.0f, out)), her = 1.0f - sm(0.30f, 0.66f, out);
    const float lit = t - kShine, burst = lit < 0.0f ? 0.0f : std::exp(-lit * 3.6f), full = sm(-0.02f, 0.30f, lit), shut = sm(0.0f, 0.74f, out);
    // the ring's light: a dim breath, a few sparks of life, then all of it
    const float stir = sm(0.35f, 1.25f, t) * (0.5f + 0.5f * std::sin(t * 9.0f) * std::sin(t * 23.0f));
    const float ring = 0.15f + 0.13f * stir * (1.0f - full) + full * (0.80f + 0.05f * std::sin(t * 5.2f) + 0.04f * std::sin(t * 13.0f)) + 0.20f * burst;
    const float light = sm(0.15f, 1.0f, ring);

    Pose q;
    q.t = t;
    q.wind = 0.30f + 0.70f * full + 0.45f * burst;
    q.flow = 0.4f + t * 2.5f + 1.5f * sm(0.0f, 0.9f, lit);
    {
        const float k = cl(lit / 1.15f), rise = 1.0f - std::pow(1.0f - k, 3.0f);
        q.open = 0.10f * sm(0.2f, kShine, t) * (1.0f - k) + rise + 0.09f * std::sin(kPi * cl(lit / 1.7f)) - 0.50f * sm(0.0f, 0.7f, out);
    }
    q.sway = deg(-5.0f) + deg(5.0f) * sm(-0.1f, 1.1f, lit) + deg(2.3f) * std::sin(t * 1.75f + 0.4f);
    q.lean = deg(3.0f) * (1.0f - q.open) + deg(1.3f) * std::sin(t * 1.9f + 1.1f);
    q.swing = deg(4.4f) * std::sin(t * 2.1f + 0.2f);
    q.trail = deg(-3.2f) * sm(0.0f, 0.9f, lit) + deg(3.4f) * std::sin(t * 2.1f - 0.9f);
    q.lift = 26.0f * sm(0.0f, 1.2f, lit) + 20.0f * std::sin(t * 1.8f) + 90.0f * shut;

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.405f, 0.485f, sm(0.1f, kShine + 0.7f, t)) + 0.006f * std::max(t - 1.6f, 0.0f) + 0.012f * burst;
    p.midx = 925.0f; p.midy = 1040.0f;
    p.ox = bx; p.oy = ds.y * 0.5f;
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, { 0.030f, 0.010f, 0.024f }, dim);
    p.show = vis;
    const float ground = p.below(), radius = kRadius * (0.95f + 0.05f * full + 0.05f * burst) * (1.0f - 0.93f * shut), gone = 1.0f - sm(0.72f, 1.0f, out);
    const V2 mid{ kRing.x, kRing.y - 0.4f * q.lift };

    // ---- the light of it in the air, and the mist that gathers behind her
    p.sprite(pRound, { mid.x, mid.y + 120.0f }, 1750, 1350, 0, kCrimson, 0.17f + 0.25f * light);
    p.sprite(pRound, mid, radius * 1.95f, radius * 1.95f, 0, mix(kCrimson, kRose, 0.45f), (0.06f + 0.19f * light + 0.16f * burst) * gone);
    const float climb = sm(0.0f, 1.0f, t) * (0.36f + 0.64f * full) * (1.0f - sm(0.35f, 0.95f, out));
    Haze(p, 11, 9, t, ground - 60, ground - 760, 900, 400, 3.4f, { 0.62f, 0.07f, 0.20f }, { 0.74f, 0.20f, 0.42f }, 0.64f * climb);
    p.mist(pSmoke0, 21, 12, t, -500, 2350, ground - 60, ground - 620, 330, 260, 560, 3.0f, { 0.40f, 0.06f, 0.14f }, { 0.52f, 0.17f, 0.42f }, 0.40f * climb);
    if (full > 0.0f) {
        for (int i = 0; i < 6; ++i) {                                                                                 // beams out of it, turning slowly
            const float a = 2.0f * kPi * i / 6.0f + 0.35f * rnd(90, i) + t * 0.20f, l = 850.0f + 170.0f * std::sin(t * 1.9f + i * 2.4f), e = 0.72f + 0.28f * std::sin(t * 2.7f + i * 1.9f);
            const float* s = kPart[pShafts];
            const float c = std::cos(a), d = std::sin(a);
            p.part(pShafts, 4, 10, mix(kRose, kPale, 0.40f), (0.34f + 0.40f * burst) * e * full * gone * (1.0f - shut), [&](V2& v, float& k, Tint&) {
                const float x = ((v.x - s[4]) / (s[2] * s[6]) * 2.0f - 1.0f) * l * 0.62f, y = (v.y - s[5]) / (s[3] * s[6]) * 2.0f * l;
                v = { mid.x + c * y + d * x, mid.y + d * y - c * x };
                const ImVec2 q = p.at(v);                                                                             // none of them reaches the edge
                k = sm(0.0f, 260.0f * p.u, q.x) * sm(0.0f, 260.0f * p.u, ds.x - q.x) * sm(-20.0f * p.u, 130.0f * p.u, q.y);
            });
        }
        p.sprite(pRays, mid, 1420, 1420, t * 0.16f, kRose, 0.50f * light * full * gone * (1.0f - shut));
        p.sprite(pRays, mid, 1050, 1050, 0.6f - t * 0.22f, kRose, 0.62f * light * full * gone * (1.0f - shut));
        p.sprite(pRound, mid, 64, 1350, 0, kPale, (0.30f + 0.45f * burst) * full * gone * (1.0f - shut));           // the flares of the painting
        p.sprite(pRound, mid, 1500, 46, 0, kPale, (0.22f + 0.45f * burst) * full * gone * (1.0f - shut));
    }

    // ---- the ring: soft body, bright edge, and the colours that light breaks into
    {
        constexpr int n = 96;
        V2 v[n];
        const auto circle = [&](float r) { for (int i = 0; i < n; ++i) { const float a = 2.0f * kPi * i / n; v[i] = { mid.x + std::cos(a) * r, mid.y + std::sin(a) * r }; } };
        const auto play = [&](int i) { const float a = 2.0f * kPi * i / n; return 0.62f + 0.24f * std::sin(a * 2.0f - t * 2.1f) + 0.14f * std::sin(a * 5.0f + t * 3.1f); };
        const float thin = 1.0f - 0.55f * shut, b = ring * gone;
        circle(radius);
        Band(p, v, n, true, 620.0f * thin, kCrimson, 0.34f * b, [&](int i, float&, float& a, Tint&) { a = play(i); });
        Band(p, v, n, true, 300.0f * thin, kCrimson, 0.46f * b, [&](int i, float&, float& a, Tint&) { a = play(i); });
        Band(p, v, n, true, 120.0f * thin, kRose, 0.62f * b, [&](int i, float&, float& a, Tint&) { a = play(i); });
        Band(p, v, n, true, 58.0f * thin, kPale, 0.95f * b * b, [&](int i, float& w, float& a, Tint&) { const float k = play(i); a = 0.25f + 0.75f * k; w *= 0.35f + 0.95f * k * k; });
        circle(radius * 1.10f);
        Band(p, v, n, true, 92.0f * thin, kWhite, 0.62f * b * light, [&](int i, float&, float& a, Tint& c) {
            static constexpr Tint kBows[] = { { 1.0f, 0.80f, 0.46f }, { 1.0f, 0.46f, 0.60f }, { 0.68f, 0.40f, 1.0f }, { 0.50f, 0.72f, 1.0f }, { 0.68f, 0.40f, 1.0f }, { 1.0f, 0.46f, 0.60f } };
            const float h = 12.0f * i / n + t * 0.7f, f = std::floor(h);
            c = mix(kBows[(int)f % 6], kBows[((int)f + 1) % 6], h - f);
            a = play((i + n / 3) % n);
        });
    }

    // ---- lightning that runs round it
    for (int lane = 0; lane < 4; ++lane) {
        const float every = lane < 2 ? 0.25f : 0.33f, ph = t / every + lane * 0.37f, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 13 + lane;
        const float wake = lane == 0 ? sm(0.30f, 0.65f, t) : lane == 1 ? sm(0.75f, 1.05f, t) : full;
        const float e = wake * (0.42f + 0.58f * full) * std::pow(1.0f - f, 0.7f) * (0.72f + 0.28f * std::sin(t * 90.0f + lane * 2.0f)) * gone;
        if (e < 0.02f) continue;
        const float from = rnd(51, n) * 2.0f * kPi + f * 0.35f, span = mix(0.55f, 1.35f, rnd(52, n)) * (0.6f + 0.4f * full) * (1.0f + shut);
        V2 v[kPoints];
        for (int i = 0; i < kPoints; ++i) { const float a = from + span * i / (kPoints - 1), r = radius * (1.0f + 0.06f * std::sin(kPi * i / (kPoints - 1))); v[i] = { mid.x + std::cos(a) * r, mid.y + std::sin(a) * r }; }
        Break(v, n * 3 + (f > 0.5f ? 1 : 0), 62.0f * (1.0f - 0.7f * shut));
        Glow(p, v, 0.62f + 0.30f * full, e, 1.1f, false);
    }
    // ---- the strikes that light it, and those that leap out of it while it shines
    const float top = p.above();
    Strike(p, { mid.x + 330, top - 40 }, { mid.x + 40, mid.y - radius }, lit + 0.10f, 0.46f, 301, 1.35f, 1.0f, 0.10f, 3);
    Strike(p, { mid.x - 520, top - 40 }, { mid.x - radius * 0.80f, mid.y - radius * 0.60f }, lit - 0.03f, 0.40f, 317, 1.10f, 1.0f, 0.11f, 2);
    Strike(p, { mid.x + 1120, top - 40 }, { mid.x + radius * 0.90f, mid.y - radius * 0.42f }, lit - 0.10f, 0.42f, 331, 1.15f, 1.0f, 0.10f, 3);
    static constexpr struct { float when, way, len; } kLeaps[] = {
        { 0.24f, 176, 780 }, { 0.40f, -28, 900 }, { 0.62f, 214, 760 }, { 0.80f, 12, 820 }, { 1.02f, -62, 420 }, { 1.12f, 158, 820 },
        { 1.30f, -14, 900 }, { 1.48f, 236, 520 }, { 1.62f, 28, 800 }, { 1.76f, 188, 800 }, { 1.90f, -40, 700 },
    };
    for (int i = 0; i < (int)std::size(kLeaps); ++i) {
        const auto& l = kLeaps[i];
        const float a = deg(l.way), c = std::cos(a), s = std::sin(a);
        Strike(p, { mid.x + c * radius, mid.y + s * radius }, { mid.x + c * (radius + l.len), mid.y + s * (radius + l.len) }, lit - l.when, 0.36f, 400 + i * 17, 0.95f, 0.95f * gone, 0.13f, 2);
    }

    // ---- glass from her sleeves, thrown out by the light, turning as it drifts
    const auto glass = [&](int from, int to, float shade, float near) {
        for (int i = from; i < to; ++i) {
            const float a = rnd(71, i) * 2.0f * kPi, far_k = mix(420.0f, 1250.0f, rnd(72, i)), k = lit <= 0.0f ? 0.0f : 1.0f - std::exp(-lit * 2.3f), s = mix(26.0f, 66.0f, rnd(73, i));
            const V2 o{ mid.x + std::cos(a) * (near + far_k * k) * 1.25f, mid.y + 180.0f + std::sin(a) * (near + far_k * k) * 0.80f - 60.0f * std::max(lit, 0.0f) };
            const float flat = 0.35f + 0.65f * std::fabs(std::sin(t * mix(0.9f, 2.0f, rnd(74, i)) + i));
            const int id = i % 3 == 0 ? pShard0 : i % 3 == 1 ? pShard1 : pShard2;
            p.sprite(id, o, s * flat, s, a + t * mix(-0.8f, 0.8f, rnd(75, i)), { shade, shade, shade }, 0.85f * sm(0.0f, 0.12f, lit) * (1.0f - sm(0.1f, 0.6f, out)) * p.inside(o, true));
        }
    };
    glass(0, 11, 0.78f, 160.0f);

    // ---- she herself. The light falls on her from the ring; before it shines she is little more than a shape.
    const float dark = 0.25f + 0.10f * ring;
    const auto shade = [&](V2 at, Tint& c) {
        const float d = std::hypot(at.x - kRing.x, at.y - kRing.y), k = mix(dark, 0.70f + 0.30f * sm(1450.0f, 350.0f, d), light);
        c = { cl(k * 1.02f), cl(k * mix(0.86f, 0.99f, light)), cl(k * mix(0.98f, 1.0f, light)) };
    };
    p.part(pHairR, 28, 14, kWhite, her, [&](V2& v, float&, Tint& c) { shade(v, c); v = Her(Air(v, { 860, 560 }, q, 900, 62.0f, 0.4f), q); });
    p.part(pHairL, 16, 18, kWhite, her, [&](V2& v, float&, Tint& c) { shade(v, c); v = Her(Air(v, { 640, 560 }, q, 560, 44.0f, 2.2f), q); });
    p.part(pBack, 10, 14, kWhite, her, [&](V2& v, float&, Tint& c) {
        shade(v, c);
        const float low = sm(980.0f, 1330.0f, v.y);                                                              // darker toward the boot it goes behind
        c = { c.r * mix(0.86f, 0.42f, low), c.g * mix(0.80f, 0.62f, low), c.b * mix(0.86f, 0.90f, low) };
        const float k = sm(1130.0f, 1420.0f, v.x + (v.y - 860.0f) * 0.55f) * sm(1470.0f, 1120.0f, v.y);           // its end stays behind that boot
        v = Her(Turn(v, { 1130, 900 }, (q.trail - deg(3.0f) * (1.0f - q.open)) * k), q);
    });
    p.part(pSleeveR, 10, 12, kWhite, 0.96f * her, [&](V2& v, float&, Tint& c) { shade(v, c); v = Her(Air(v, { 1030, 790 }, q, 330, 30.0f, 1.5f), q); });
    p.part(pHip, 6, 8, kWhite, 0.96f * her, [&](V2& v, float&, Tint& c) { shade(v, c); v = Her(Air(v, { 865, 895 }, q, 230, 20.0f, 0.2f), q); });
    p.part(pBody, 18, 34, kWhite, her, [&](V2& v, float&, Tint& c) { shade(v, c); v = Her(v, q); });
    p.part(pArm, 18, 16, kWhite, her, [&](V2& v, float&, Tint& c) { shade(v, c); v = Arm(v, q); });

    // ---- her hand takes the lightning
    {
        const V2 palm = Arm(kHand, q);
        const float g = t - kGrasp, hold = sm(0.0f, 0.10f, g) * (1.0f - sm(0.75f, 1.25f, g)) * (1.0f - shut);
        const V2 rim{ mid.x - radius * 0.93f, mid.y + radius * 0.36f };
        Strike(p, rim, palm, g + 0.06f, 0.44f, 611, 0.85f, 1.0f, 0.17f, 1);
        Strike(p, rim, palm, g - 0.42f, 0.36f, 629, 0.70f, 0.9f, 0.19f, 1);
        if (hold > 0.0f) {
            const float f = 1.0f + 0.12f * std::sin(t * 31.0f);
            p.sprite(pRound, palm, 230 * f, 230 * f, 0, kRose, 0.55f * hold);
            p.sprite(pRound, palm, 78 * f, 78 * f, 0, kPale, 0.95f * hold);
            for (int i = 0; i < 4; ++i) {
                const float ph = t / 0.17f + i * 0.27f, a = rnd(640 + i, (int)std::floor(ph)) * 2.0f * kPi, l = mix(130.0f, 260.0f, rnd(650 + i, (int)std::floor(ph)));
                Strike(p, palm, { palm.x + std::cos(a) * l, palm.y + std::sin(a) * l }, (ph - std::floor(ph)) * 0.17f, 0.17f, 660 + i * 7 + (int)std::floor(ph) * 31, 0.36f, hold, 0.20f, 0);
            }
        }
    }

    // ---- what passes in front of her: glass, sparks, and mist low down
    glass(11, 17, 1.0f, 620.0f);
    for (int i = 0; i < 34; ++i) {
        const float life = mix(1.3f, 2.4f, rnd(80, i)), ph = t / life + rnd(81, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ 925 + (rnd(82, n) * 2 - 1) * 1500 + 50 * std::sin(t * 1.6f + i), mix(ground - 80, 500.0f, rnd(83, n)) - f * mix(260.0f, 620.0f, rnd(84, n)) };
        const float r = mix(4.0f, 9.0f, rnd(85, n)) * (1.0f - 0.4f * f), e = std::sin(kPi * std::pow(f, 0.7f)) * (0.25f * sm(0.3f, 1.0f, t) + 0.75f * full) * (1.0f - sm(0.4f, 0.9f, out)) * p.inside(o, true);
        p.sprite(pRound, o, r * 3.8f, r * 3.8f, 0, i % 3 ? kRose : kViolet, 0.42f * e);
        p.sprite(pRound, o, r, r, 0, kPale, 0.90f * e);
    }
    Haze(p, 37, 8, t + 5.0f, ground + 60, ground - 150, 860, 250, 2.8f, { 0.72f, 0.09f, 0.23f }, { 0.90f, 0.34f, 0.54f }, 0.74f * climb);
    p.mist(pSmoke0, 61, 8, t, -500, 2350, ground + 40, ground - 90, 150, 240, 430, 2.6f, { 0.34f, 0.05f, 0.12f }, { 0.60f, 0.20f, 0.44f }, 0.42f * climb);

    // ---- the ring closes on its middle, and the last of the light goes out there
    if (out > 0.0f) {
        const float k = sm(0.15f, 0.70f, out) * (1.0f - sm(0.72f, 1.0f, out));
        p.sprite(pRound, mid, 760 * (1.0f - 0.7f * shut), 760 * (1.0f - 0.7f * shut), 0, kRose, 0.65f * k);
        p.sprite(pRound, mid, 330 * (1.0f - 0.5f * shut), 330 * (1.0f - 0.5f * shut), 0, kPale, 0.95f * k);
        Strike(p, mid, { mid.x - 620, mid.y - 170 }, t - kLeave - 0.32f, 0.30f, 701, 0.80f, 0.9f, 0.14f, 2);
        Strike(p, mid, { mid.x + 640, mid.y + 120 }, t - kLeave - 0.36f, 0.28f, 719, 0.80f, 0.9f, 0.14f, 2);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::malbriva
