// ui/signature_amakagami.cpp: Kyoshin - Shinten no Amakagami, the mirror of heaven. She hangs over still, black water,
// her tails trailing in it, with no light but the fire over her hand. One tear falls. Where it meets the water rings
// go out, a pale mirror wakes behind her, and its light goes out through her tails as they rise out of the water and
// open like wings. At its height the light breaks through between them. The water shows all of it upside down. When she goes, what the water shows goes last.
#include "signature_amakagami.hpp"
#include "signature_pen.hpp"

namespace kaidan::signature_fx::amakagami {
namespace {
using namespace pen;
#include "amakagami_parts.inc"

constexpr float kFalls = 0.62f, kDrop = 1.20f;         // the tear leaves her, and meets the water
constexpr float kLeave = 2.94f;                        // she goes
constexpr float kMiddle = 2200.0f, kWater = 2000.0f;   // of the painting: her middle, and where the water lies
constexpr V2 kFire{ 1790, 345 };                       // over her hand
constexpr Tint kWhite{ 1, 1, 1 };

struct Pose {
    float t = 0;
    float flow = 0, wind = 0;                          // how far the air has carried her tails, and how much of it there is
    float open = 0;                                    // her tails: 0 hanging in the water, 1 spread as painted
    float bow = 0;                                     // of her head
    float lift = 0;                                    // how high she hangs
};

// Where a point of the painting is at this moment. One rule for all of her, smooth everywhere.
V2 Her(V2 p, const Pose& q) {
    const V2 at = p;
    const float f = q.flow, big = 0.42f + 0.58f * q.wind;

    // her head sinks, and leans toward the fire
    const float hx = (at.x - 2200.0f) / 170.0f, hy = (at.y - 335.0f) / 165.0f, hr = hx * hx + hy * hy;
    if (hr < 1.0f) {
        const float k = 1.0f - hr, w = k * k * (3.0f - 2.0f * k);
        p = Turn(p, { 2200, 440 }, (deg(-13.0f) * q.bow + deg(0.8f) * std::sin(q.t * 1.3f)) * w);
        p.y += 15.0f * q.bow * w;
    }
    // the fire over her hand
    const float ex = (at.x - kFire.x) / 115.0f, ey = (at.y - 300.0f) / 170.0f, er = ex * ex + ey * ey;
    if (er < 1.0f) {
        const float w = (1.0f - er) * (1.0f - er) * sm(430.0f, 250.0f, at.y);
        p.x += w * (20.0f * std::sin(q.t * 6.2f + at.y * 0.030f) + 8.0f * std::sin(q.t * 11.0f + at.y * 0.055f));
        p.y += w * 13.0f * std::sin(q.t * 7.4f + at.x * 0.03f);
    }

    const float dx = at.x - kMiddle, dy = at.y - 820.0f, side = dx < 0.0f ? -1.0f : 1.0f, r = std::hypot(dx, dy), lag = side < 0.0f ? 0.0f : 1.3f;
    const float w = sm(330.0f, 1700.0f, std::hypot(dx, dy * 0.55f));
    // the air: long waves that run out along her tails, short ones on top of them
    p.y += w * big * (60.0f * std::sin(f - r * 0.0036f + lag) + 19.0f * std::sin(f * 1.9f - r * 0.0082f + lag * 2.0f));
    p.x += w * big * (41.0f * std::sin(f * 0.9f - r * 0.0030f + at.y * 0.0022f + lag + 1.0f) + 9.0f * std::sin(f * 2.2f + at.y * 0.0085f + lag));
    // the cloth over her arms, and what hangs from her
    const float cloth = sm(160.0f, 520.0f, std::fabs(dx)) * sm(1000.0f, 620.0f, std::fabs(dx)) * sm(560.0f, 900.0f, at.y);
    p.y += cloth * big * 19.0f * std::sin(f * 1.4f - std::fabs(dx) * 0.0085f + lag);
    const float hang = sm(1250.0f, 2050.0f, at.y) * sm(900.0f, 300.0f, std::fabs(dx));
    p.x += hang * big * (24.0f * std::sin(f * 1.05f - at.y * 0.0052f + at.x * 0.0025f) + 5.0f * std::sin(f * 2.1f - at.y * 0.0110f));

    // open or shut: everything turns about her heart, the further out the more, each side its own way
    const float shut = 1.0f - q.open;
    if (shut != 0.0f) {
        const float way = std::clamp(dx / 520.0f, -1.0f, 1.0f), far_k = sm(420.0f, 2000.0f, r);
        p = Turn(p, { kMiddle, 820 }, deg(27.0f) * shut * far_k * way * (1.5f - 0.5f * way * way));
        p.x = kMiddle + (p.x - kMiddle) * (1.0f - 0.10f * shut * far_k);
    }
    // she is wider than the mat: what lies far out is drawn in
    const float out = std::fabs(p.x - kMiddle) - 640.0f;
    if (out > 0.0f) p.x -= (p.x < kMiddle ? -1.0f : 1.0f) * out * 0.27f * sm(0.0f, 520.0f, out);
    p.y -= q.lift * sm(2150.0f, 1500.0f, at.y);
    return p;
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.40f, t) * (1.0f - sm(0.62f, 1.0f, out));
    const float wet = t - kDrop, wake = sm(0.0f, 1.2f, wet), full = sm(0.20f, 1.75f, wet);
    const float glow = 1.0f + 0.035f * std::sin(t * 4.2f) + 0.025f * std::sin(t * 7.1f + 1.0f), flick = 1.0f + 0.07f * std::sin(t * 12.0f) + 0.05f * std::sin(t * 19.0f + 1.0f);

    Pose q;
    q.t = t;
    q.wind = 0.35f + 0.65f * wake;
    q.flow = 0.6f + t * 2.4f + 0.8f * sm(0.0f, 1.3f, wet);
    {
        const float k = cl(wet / 2.05f), rise = 1.0f - std::pow(1.0f - k, 3.0f);                                 // they open, and settle a little back
        q.open = sm(0.0f, 0.22f, k) * rise + 0.05f * std::sin(kPi * cl((wet - 0.9f) / 1.2f)) - 0.55f * sm(0.0f, 1.0f, out) + 0.06f * sm(0.0f, kDrop, t) * (1.0f - k);
    }
    q.bow = 1.0f - 0.92f * sm(0.35f, 1.35f, wet) + 0.6f * sm(-0.1f, 0.6f, out);
    q.lift = 70.0f * full + 10.0f * std::sin(t * 1.35f) - 40.0f * out;

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.345f, 0.415f, sm(0.0f, 2.7f, t)) + 0.004f * std::max(t - 2.0f, 0.0f);
    p.midx = kMiddle; p.midy = mix(1265.0f, 1250.0f, full);
    p.ox = bx; p.oy = ds.y * 0.5f;
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, { 0.026f, 0.017f, 0.030f }, dim);
    p.show = vis;

    constexpr Tint kDusk{ 0.24f, 0.09f, 0.11f }, kRose{ 0.88f, 0.42f, 0.34f }, kPale{ 1.0f, 0.88f, 0.74f }, kEmber{ 1.0f, 0.50f, 0.22f }, kBlood{ 0.78f, 0.12f, 0.11f };
    const float ground = p.below(), top = p.above(), light = full * (1.0f - sm(0.10f, 0.80f, out)), depth = std::max(ground - kWater, 200.0f);
    const float she = sm(0.05f, 0.65f, t) * (1.0f - sm(0.38f, 0.72f, out)), shown = sm(0.10f, 0.80f, t) * (1.0f - sm(0.38f, 0.95f, out));

    // ---- behind her: dusk, and the mirror. It wakes from the water up.
    p.sprite(pRound, { kMiddle, 1250 }, 2300, 1300, 0, kDusk, 0.62f * sm(0.0f, 0.8f, t) * (1.0f - sm(0.2f, 0.8f, out)));
    p.mist(pSmoke0, 11, 9, t, kMiddle - 2000, kMiddle + 2000, 1200, 2000, 170, 420, 760, 3.6f, { 0.10f, 0.05f, 0.065f }, { 0.34f, 0.15f, 0.14f }, 0.40f * sm(0.0f, 0.8f, t) * (1.0f - sm(0.2f, 0.8f, out)));
    // The red mist. It smoulders low over the water in the dark; when the light comes it stands up behind her tails, and
    // opens to both sides with them.
    const float veil = sm(0.10f, 1.5f, wet) * (1.0f - sm(0.15f, 0.75f, out)), smoulder = sm(0.1f, 1.0f, t) * (1.0f - sm(0.15f, 0.75f, out));
    p.sprite(pRound, { kMiddle, 1150 }, 2500, 1500, 0, kBlood, (0.08f * smoulder + 0.10f * veil) * glow);
    for (int i = 0; i < 5; ++i)
        p.breath(pAura0, 4, 600 + i * 7, 3, { kMiddle + (i - 2) * 760.0f, kWater + 330.0f }, 650, 2200, 1150.0f + 750.0f * veil, deg(8.0f) * (i - 2), 3.0f, t, kWhite, (0.17f + 0.05f * veil) * smoulder);
    if (veil > 0.004f) for (int i = 0; i < 9; ++i) {
        const float k = (i - 4) / 4.0f;
        p.breath(pAura0, 4, 700 + i * 7, 2, { kMiddle + 560.0f * k, 1120.0f - q.lift }, 120, 880.0f * mix(0.5f, 1.0f, veil), (2250.0f - 200.0f * std::fabs(k)) * mix(0.3f, 1.0f, veil),
                 deg(96.0f) * k * mix(0.45f, 1.0f, veil) + deg(3.0f) * std::sin(t * 1.1f + i), 2.2f, t, kWhite, 0.50f * veil);
    }
    const V2 disc{ kMiddle, 700.0f - 0.55f * q.lift };
    const float plate = 830.0f, reveal = mix(disc.y + plate + 500.0f, disc.y - plate - 500.0f, sm(0.05f, 1.75f, wet));
    const float shine = sm(0.75f, 1.70f, wet) * (1.0f - sm(0.0f, 0.45f, out)), pulse = 1.0f + 0.10f * std::sin(t * 2.6f);     // at the height of it
    p.sprite(pRound, disc, 1500.0f - 180.0f * shine, 1500.0f - 180.0f * shine, 0, kPale, (0.30f * light + 0.10f * shine * pulse) * glow);
    p.sprite(pRays, disc, 2150.0f + 350.0f * shine, 2150.0f + 350.0f * shine, t * 0.07f, kPale, (0.42f * light + 0.10f * shine) * glow);
    p.sprite(pRays, disc, 1750, 1750, 0.8f - t * 0.09f, kRose, 0.50f * light);
    p.sprite(pRound, disc, 1650, 1650, 0, kRose, 0.40f * light * glow);
    const float* mp = kPart[pMirror];
    auto mirror = [&](float alpha, auto&& place) {
        p.part(pMirror, 10, 10, { 1.0f, 0.93f, 0.86f }, alpha, [&](V2& v, float& a, Tint&) {
            v = { disc.x + ((v.x - mp[4]) / mp[2] * 2 - 1) * plate, disc.y + ((v.y - mp[5]) / mp[3] * 2 - 1) * plate };
            a = sm(reveal - 260.0f, reveal + 260.0f, v.y);
            place(v, a);
        });
    };
    mirror(0.70f * (1.0f - sm(0.0f, 0.42f, out)) * glow, [](V2&, float&) {});
    if (shine > 0.004f) mirror(0.72f * shine * std::min(pulse, 1.08f), [](V2&, float&) {});                            // it shines: only the moon itself, so its edge stays clear
    p.sprite(pRound, { disc.x, disc.y - 40.0f }, 760, 760, 0, { 1.0f, 0.97f, 0.90f }, (0.20f * light + 0.42f * shine * pulse) * (1.0f - sm(0.0f, 0.42f, out)));      // it is brightest in its middle
    // The light that breaks through: out of the moon, between her tails, broad and soft. Each stream comes and goes on its own.
    auto streams = [&](int seed, int count, float alpha) {
        if (shine <= 0.004f) return;
        for (int i = 0; i < count; ++i) {
            const float side = i & 1 ? 1.0f : -1.0f, k = ((i / 2) + 0.35f + 0.3f * rnd(seed, i)) / ((count + 1) / 2), a = side * deg(k < 0.55f ? mix(30.0f, 72.0f, k / 0.55f) : mix(112.0f, 150.0f, (k - 0.55f) / 0.45f)) + deg(2.5f) * std::sin(t * 0.7f + i * 1.9f);
            const float own = 0.45f + 0.55f * std::sin(t * mix(1.3f, 2.1f, rnd(seed + 1, i)) + rnd(seed + 2, i) * 6.0f), l = mix(900.0f, 1180.0f, rnd(seed + 3, i)) * mix(0.6f, 1.0f, shine), r0 = 160.0f;
            p.sprite(pShafts, { disc.x - std::sin(a) * (l + r0), disc.y + std::cos(a) * (l + r0) }, mix(330.0f, 560.0f, rnd(seed + 4, i)) * (i % 3 ? 1.0f : -1.0f), l, a, i % 3 ? Tint{ 1.0f, 0.80f, 0.56f } : Tint{ 1.0f, 0.62f, 0.44f }, alpha * shine * std::max(own, 0.0f));
        }
    };
    streams(910, 8, 0.80f);

    // ---- her. The fire lights only what is near it; then the light comes, from the water out to the ends of her tails.
    const V2 fire = Her(kFire, q);
    const float front = mix(-400.0f, 4000.0f, sm(0.0f, 2.0f, wet));
    const float high = mix(330.0f, 60.0f, full);
    auto draw = [&](int id, int nx, int ny, bool stiff, bool below, float alpha) {
        p.part(id, nx, ny, kWhite, alpha, [&](V2& v, float& a, Tint& s) {
            const V2 o = v;
            if (stiff) v = { kMiddle + (o.x - kMiddle) * 0.985f, o.y - q.lift };
            else v = Her(o, q);
            const float from = std::hypot((o.x - kMiddle) * 0.85f, o.y - kWater), lit = sm(front, front - 1500.0f, from), near = std::hypot(o.x - kFire.x, o.y - kFire.y);
            const float l = cl(mix(0.23f, 0.94f, lit) + 0.62f * (1.0f - lit) * flick * sm(760.0f, 60.0f, near) + 0.05f * full) * (1.0f - 0.90f * sm(0.0f, 0.52f, out));
            s = { l, l * mix(0.80f, 1.0f, lit), l * mix(0.84f, 1.0f, lit) };
            // no hard cut where the painting ends: at its head and sides she goes into the dark, at its foot into the water
            a = sm(0.0f, high, o.y) * sm(0.0f, 260.0f, o.x) * sm(4320.0f, 4060.0f, o.x) * sm(kWater + 125.0f, kWater - 15.0f, v.y);
            if (below) {
                const float k = (kWater - v.y) / 2000.0f, d = kWater - v.y;                                    // how high above the water, and so how deep in it
                const float ring = std::exp(-std::max(wet, 0.0f) * 0.9f) * sm(0.0f, 0.2f, wet);
                v.y = kWater + d * 0.36f;
                v.x += (5.0f + 22.0f * ring) * (0.3f + k) * std::sin(v.y * 0.055f - t * 3.4f) + (3.0f + 9.0f * ring) * std::sin(v.y * 0.13f - t * 5.0f + o.x * 0.004f);
                a = sm(0.0f, high, o.y) * sm(0.0f, 260.0f, o.x) * sm(4320.0f, 4060.0f, o.x) * sm(-60.0f, 60.0f, d) * sm(depth * 1.04f, depth * 0.1f, v.y - kWater);
                s = { l * 0.78f, l * 0.62f, l * 0.72f };
            }
            a *= p.inside(v, true);
        });
    };
    // first the water, with her in it
    p.sprite(pRound, { kMiddle, kWater + depth * 0.5f }, 2300, depth * 1.2f, 0, { 0.035f, 0.020f, 0.032f }, 0.85f * sm(0.0f, 0.6f, t));
    mirror(0.26f * light + 0.14f * shine, [&](V2& v, float& a) {
        const float d = kWater - v.y;
        v.y = kWater + d * 0.36f; v.x += 14.0f * std::sin(v.y * 0.05f - t * 3.0f);
        a *= sm(0.0f, 60.0f, d) * sm(depth, 0.0f, v.y - kWater);
    });
    draw(pStaffL, 6, 6, true, true, 0.40f * shown);
    draw(pStaffR, 6, 6, true, true, 0.40f * shown);
    draw(pTails, 56, 40, false, true, 0.50f * shown);
    draw(pCore, 18, 24, false, true, 0.50f * shown);
    // the water has the red as well
    p.sprite(pRound, { kMiddle, kWater + depth * 0.35f }, 2000, depth * 0.75f, 0, kBlood, (0.08f * smoulder + 0.12f * veil) * glow);
    // what light there is lies on it, in broad soft patches
    for (int i = 0; i < 16; ++i) {
        const float k = rnd(500, i), y = kWater + 24.0f + depth * 0.9f * k * k, x = kMiddle + (rnd(501, i) * 2.0f - 1.0f) * mix(700.0f, 1700.0f, k) + 40.0f * std::sin(t * 0.8f + i);
        p.sprite(pRound, { x, y }, mix(240.0f, 520.0f, k), mix(16.0f, 34.0f, k), 0, i & 1 ? kRose : kPale, (0.05f + 0.15f * light) * (0.6f + 0.4f * std::sin(t * 1.7f + i * 2.3f)));
    }
    p.sprite(pRound, { kMiddle, kWater + 30.0f }, 1500, 120, 0, kPale, (0.26f * light + 0.20f * shine) * glow);
    // the rings the tear leaves
    for (int i = 0; i < 4; ++i) {
        const float a = wet - i * 0.30f;
        if (a <= 0.0f) continue;
        const float rx = 120.0f + 1750.0f * (1.0f - std::exp(-a * 0.85f)) * (1.0f - 0.10f * i);
        p.sprite(pRing, { kMiddle, kWater + 72.0f }, rx, rx * 0.150f, 0, mix(kPale, kRose, 0.25f * i), (0.62f - 0.11f * i) * sm(0.0f, 0.10f, a) * std::exp(-a * 1.05f));
    }

    // and she herself
    const V2 stars[] = { { 1522, 410 }, { 2874, 410 } };
    draw(pStaffL, 8, 6, true, false, she);
    draw(pStaffR, 8, 6, true, false, she);
    for (const V2& s : stars) {                                                                            // the hearts of the two gold stars take the light
        const V2 o{ kMiddle + (s.x - kMiddle) * 0.985f, s.y - q.lift };
        p.sprite(pRound, o, 210, 210, 0, kPale, 0.34f * light * glow); p.sprite(pRound, o, 48, 48, 0, kPale, 0.42f * light);
    }
    draw(pTails, 92, 46, false, false, she);
    streams(930, 6, 0.46f);                                                                                // over her tails, but behind her
    draw(pCore, 40, 34, false, false, she);
    streams(950, 4, 0.12f);

    // the light of the fire over her hand, and of the crown behind her head
    p.sprite(pRound, fire, 520, 520, 0, kEmber, (0.34f - 0.12f * full) * she * flick);
    p.sprite(pRound, { fire.x, fire.y + 45.0f }, 150, 170, 0, kPale, 0.34f * she * flick);
    p.sprite(pRound, { kMiddle, 250.0f - q.lift }, 420, 380, 0, kPale, 0.30f * light * glow * she);

    // ---- the tear
    {
        const V2 eye = Her({ 2168, 372 }, q);
        const float f = cl((t - kFalls) / (kDrop - kFalls)), gather = sm(kFalls - 0.35f, kFalls, t), y = mix(eye.y, kWater + 72.0f, f * f), e = gather * (wet < 0.0f ? 1.0f : 0.0f);
        const float x = mix(eye.x, kMiddle, sm(0.0f, 1.0f, f));
        p.sprite(pRound, { x, y }, 95.0f, 120.0f, 0, kPale, 0.42f * e);
        p.sprite(pRound, { x, y - 26.0f * f }, 17.0f, 22.0f + 40.0f * f, 0, kWhite, e);
        if (wet >= 0.0f) {                                                                                 // it lights where it lands, for a moment
            const float s = std::exp(-wet * 3.0f);
            p.sprite(pRound, { kMiddle, kWater + 66.0f }, 520.0f + 500.0f * (1.0f - s), 105.0f + 60.0f * (1.0f - s), 0, kPale, 0.80f * s);
        }
    }

    // ---- embers of her tails, going up without hurry; the water has each of them too.
    for (int i = 0; i < 46; ++i) {
        const float life = mix(2.4f, 4.2f, rnd(300, i)), ph = t / life + rnd(301, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const float x = kMiddle + (rnd(302, n) * 2.0f - 1.0f) * 1650.0f + 70.0f * std::sin(t * 1.1f + i), y = mix(kWater - 60.0f, 1100.0f, rnd(303, n)) - f * mix(420.0f, 950.0f, rnd(304, n)), r = mix(4.5f, 10.0f, rnd(305, n)) * (1.0f - 0.4f * f);
        const float e = std::sin(kPi * std::pow(f, 0.7f)) * (i < 12 ? sm(0.3f, 1.0f, t) * 0.8f : wake) * (1.0f - sm(0.3f, 0.9f, out)) * sm(top + 10.0f, top + 180.0f, y) * (0.75f + 0.25f * std::sin(t * 5.0f + i * 2.0f));
        p.sprite(pRound, { x, y }, r * 3.6f, r * 3.6f, 0, kEmber, 0.42f * e);
        p.sprite(pRound, { x, y }, r, r, 0, kPale, 0.90f * e);
        const float d = kWater + (kWater - y) * 0.36f;
        if (i % 2 == 0 && d < ground) p.sprite(pRound, { x, d }, r * 3.0f, r * 1.4f, 0, kRose, 0.35f * e);
    }
    // a little mist lies on the water
    p.mist(pSmoke0, 47, 9, t, kMiddle - 1900, kMiddle + 1900, kWater - 10, kWater + 60, 70, 220, 420, 3.4f, { 0.16f, 0.085f, 0.10f }, { 0.62f, 0.36f, 0.32f }, (0.13f + 0.12f * light) * sm(0.0f, 0.7f, t));
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::amakagami
