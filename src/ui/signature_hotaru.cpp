// ui/signature_hotaru.cpp: Kyoshin - Enrei no Hotaru. The figure of her art, whole, bent as one mesh so that nothing of
// her ever comes apart: her hair, her cloth and her tails drift on a slow wind. The fire of the art burns behind her,
// close to her body. She stands with her head bowed in the dark; the fire wakes, she looks up, it burns a little higher
// for a moment, and it dies down again. Nothing strikes and nothing shakes: she mourns.
#include "signature_hotaru.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::hotaru {
namespace {
#include "hotaru_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kWake = 0.30f;                         // the first of the fire
constexpr float kApex = 1.95f;                         // where it burns highest
constexpr float kLeave = 2.70f;                        // she goes
constexpr float kMiddle = 1222.0f;                     // of her: it stands on the middle of the mat

struct V2 { float x, y; };
struct Tint { float r, g, b; };
constexpr Tint kWhite{ 1, 1, 1 };

float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }
float mix(float a, float b, float k) { return a + (b - a) * k; }
// The same "random" 0..1 for the same two numbers.
float rnd(int a, int b) {
    uint32_t h = (uint32_t)a * 374761393u + (uint32_t)b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFF) / 16777215.0f;
}
V2 Turn(V2 p, V2 o, float a) {
    const float c = std::cos(a), s = std::sin(a), x = p.x - o.x, y = p.y - o.y;
    return { o.x + x * c - y * s, o.y + x * s + y * c };
}
constexpr float deg(float d) { return d * kPi / 180.0f; }

// How she stands at one moment.
struct Pose {
    float t = 0;
    float flow = 0;                                    // how far the wind has carried her cloth
    float wind = 0;                                    // how much of it there is, 0..1
    float bow = 0;                                     // of her head: 1 bowed, 0 as painted
    float away = 0;                                    // her face: 1 turned from us, 0 looking at us
    float arm = 0;                                     // her arm on our right, and its sleeve: 0 hanging, 1 a little lifted
    float ear_l = 0, ear_r = 0;                        // a flick of each
    float breath = 0;
};

// An ear turns about its root; the tip goes furthest, and nothing beside it moves.
V2 Ear(V2 p, V2 root, V2 tip, float wide, float a) {
    if (a == 0.0f) return p;
    const float ax = tip.x - root.x, ay = tip.y - root.y, l = std::hypot(ax, ay), x = p.x - root.x, y = p.y - root.y;
    const float along = (x * ax + y * ay) / (l * l), off = std::fabs(x * ay - y * ax) / l;
    const float w = sm(0.0f, 0.75f, along) * sm(wide * 1.5f, wide * 0.8f, off);
    return w > 0.0f ? Turn(p, root, a * w) : p;
}

// Where a point of the painting is at this moment. One rule for all of her, smooth everywhere.
V2 Her(V2 p, const Pose& q, bool hand = false) {
    const V2 at = p;
    const float f = q.flow, big = 0.45f + 0.55f * q.wind;

    p = Ear(p, { 1172, 872 }, { 1103, 832 }, 34.0f, q.ear_l);
    p = Ear(p, { 1287, 812 }, { 1247, 729 }, 40.0f, q.ear_r);

    // her face turns on the ball of her head: what is painted on the front of it goes the furthest and closes up toward the
    // far side, the back of it opens. Her neck takes up the rest.
    if (q.away != 0.0f) {
        const float w = q.away * sm(1062.0f, 998.0f, at.y), u = (at.x - 1258.0f) / 134.0f, v = std::clamp((at.y - 895.0f) / 150.0f, -1.0f, 1.0f);
        const float round = u > 0.0f ? std::max(1.0f - u * u, 0.0f) : std::max(1.0f - u * u / 3.4f, 0.0f);
        p.x += w * 45.0f * round;
        p.y += w * 13.0f * (1.0f - v * v) * (u > 0.0f ? std::max(1.0f - 0.6f * u * u, 0.0f) : round);
    }

    // her head, on her neck, and the hair that falls from it
    const float head = sm(1075.0f, 950.0f, at.y);
    if (head > 0.0f) p = Turn(p, { 1262, 1035 }, (deg(7.5f) * q.bow + deg(0.7f) * std::sin(q.t * 1.5f)) * head);
    const float pins = head * sm(1165.0f, 1060.0f, at.x) * sm(880.0f, 960.0f, at.y);                    // the pins behind her head hang and swing
    p.x += pins * 5.0f * std::sin(q.t * 2.3f); p.y += pins * 4.0f * std::sin(q.t * 2.3f + 1.2f);

    // she breathes
    const float above = sm(1560.0f, 1150.0f, at.y);
    p.y -= above * 5.0f * q.breath; p.x += above * 3.0f * std::sin(q.t * 1.2f);

    // the loose ends of her hair, on our left
    const float hair = sm(1010.0f, 720.0f, at.x) * sm(1040.0f, 1130.0f, at.y) * sm(1640.0f, 1480.0f, at.y);
    p.y += hair * big * (17.0f * std::sin(f * 1.5f - (1010.0f - at.x) * 0.013f + at.y * 0.004f) + 6.0f * std::sin(f * 2.9f - (1010.0f - at.x) * 0.024f));
    p.x += hair * big * 9.0f * std::sin(f * 1.2f + at.y * 0.012f);

    // her arm on our right: sleeve and hand, from the elbow
    const float arm = hand ? 1.0f : sm(1370.0f, 1600.0f, at.x) * sm(1230.0f, 1420.0f, at.y) * sm(1840.0f, 1690.0f, at.y) * sm(1755.0f, 1690.0f, at.x)
                    * sm(-48.0f, -88.0f, at.y - 1711.0f + (at.x < 1695.0f ? 0.88f : 0.52f) * (at.x - 1695.0f));                    // the tail beside her hand stays out of it
    if (arm > 0.0f) {
        const V2 elbow{ 1370, 1290 };
        const float a = (deg(-6.4f) * q.arm + deg(1.7f) * std::sin(q.t * 1.9f + 0.6f)) * arm;
        p = Turn(p, elbow, a);
        if (hand) p = Turn(p, Turn({ 1590, 1592 }, elbow, a), deg(-9.0f) * q.arm + deg(6.0f) * std::sin(q.t * 2.4f - 0.5f));          // and it turns at the wrist
    }
    // the other arm, in its dark sleeve on our left
    const float sleeve = sm(1060.0f, 900.0f, at.x) * sm(1190.0f, 1390.0f, at.y) * sm(1800.0f, 1560.0f, at.y) * sm(700.0f, 830.0f, at.x);
    if (sleeve > 0.0f) p = Turn(p, { 1050, 1220 }, (deg(4.6f) * q.arm + deg(1.6f) * std::sin(q.t * 1.7f + 2.2f)) * sleeve);
    // and the fingers on her shoulder
    const float rest = sm(1305.0f, 1350.0f, at.x) * sm(1024.0f, 1040.0f, at.y) * sm(1100.0f, 1078.0f, at.y);
    p.y -= rest * 4.0f * (0.5f + 0.5f * std::sin(q.t * 2.6f + 1.0f));

    // her cloth and her tails: held where she stands, and the further out the more the wind has them. The tails lift and fall.
    const float dx = at.x - 1230.0f, side = dx < 0.0f ? -1.0f : 1.0f, d = std::hypot(dx, (at.y - 1500.0f) * 0.7f);
    const float w = sm(170.0f, 1180.0f, d) * sm(1330.0f, 1640.0f, at.y + 0.42f * std::fabs(dx)), lift = side < 0.0f ? 0.0f : 1.7f;
    p.y += w * big * (34.0f * std::sin(f * 1.05f - d * 0.0046f + lift) + 10.0f * std::sin(f * 2.1f - d * 0.0105f + lift)) - w * w * 26.0f * q.wind;
    p.x += w * big * 20.0f * std::sin(f * 0.9f - d * 0.0040f + lift + 1.1f);
    const float tip = sm(520.0f, 1150.0f, std::fabs(dx)) * sm(2050.0f, 1500.0f, at.y);                    // and their ends curl over
    p.x += side * tip * big * 24.0f * std::sin(f * 1.3f - at.y * 0.0052f + lift);
    // the folds that hang before her
    const float skirt = sm(1480.0f, 2050.0f, at.y) * sm(560.0f, 240.0f, std::fabs(dx));
    p.x += skirt * big * (12.0f * std::sin(f * 1.15f - at.y * 0.0075f + at.x * 0.0040f) + 4.0f * std::sin(f * 2.3f - at.y * 0.014f));

    // her tails are wide: what lies far out is drawn in a little, so that all of it is on the mat
    const float far_x = std::fabs(p.x - 1230.0f) - 560.0f;
    if (far_x > 0.0f) p.x -= (p.x < 1230.0f ? -1.0f : 1.0f) * far_x * 0.16f * sm(0.0f, 200.0f, far_x);
    return p;
}

struct Pen {
    ImDrawList* dl;
    float ox, oy, u, size, show, bottom;
    float midx, midy;
    ImVec2 at(V2 p) const { return { ox + (p.x - midx) * size * u, oy + (p.y - midy) * size * u }; }
    static int byte(float x) { return (int)(cl(x) * 255.0f + 0.5f); }
    // One piece as nx by ny cells. move(p, a, shade) puts each corner where it belongs.
    template <class F>
    void part(int id, int nx, int ny, Tint c, float alpha, F&& move) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        const float* p = kPart[id];
        dl->PrimReserve(nx * ny * 6, (nx + 1) * (ny + 1));
        const unsigned base = dl->_VtxCurrentIdx;
        for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
            const unsigned q = base + j * (nx + 1) + i, d = q + nx + 1;
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(d + 1));
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
        for (int j = 0; j <= ny; ++j) for (int i = 0; i <= nx; ++i) {
            const float fx = p[2] * i / nx, fy = p[3] * j / ny;
            V2 v{ p[4] + fx * p[6], p[5] + fy * p[6] };
            float a = 1.0f;
            Tint s = c;
            move(v, a, s);
            dl->PrimWriteVtx(at(v), { (p[0] + fx) / kAtlasW, (p[1] + fy) / kAtlasH }, IM_COL32(byte(s.r), byte(s.g), byte(s.b), byte(a * alpha)));
        }
    }
    // A puff of smoke, a petal or a soft light round a point of the painting.
    void sprite(int id, V2 o, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = kPart[id];
        const float ca = std::cos(turn), sa = std::sin(turn);
        part(id, 1, 1, c, alpha, [&](V2& v, float&, Tint&) {
            const float a = ((v.x - p[4]) / (p[2] * p[6]) * 2 - 1) * rx, b = ((v.y - p[5]) / (p[3] * p[6]) * 2 - 1) * ry;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
        });
    }
};
// A quick flick there and back, twice, from `at`.
float Flick(float t, float at) {
    auto one = [](float s) { return s <= 0.0f || s >= 0.17f ? 0.0f : std::sin(kPi * std::pow(s / 0.17f, 0.7f)); };
    return one(t - at) + 0.65f * one(t - at - 0.20f);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.35f, t) * (1.0f - sm(0.45f, 1.0f, out));
    // the fire: it wakes, grows with her, burns up once, slowly, and dies before she does
    const float wake = sm(kWake, kWake + 1.15f, t), high = sm(kApex - 0.34f, kApex + 0.08f, t) * (1.0f - 0.55f * sm(kApex + 0.35f, kApex + 1.25f, t));
    const float fire = (0.62f * wake + 0.54f * high) * (1.0f - 0.85f * sm(0.0f, 0.85f, out));
    const float flicker = 1.0f + 0.05f * std::sin(t * 13.0f) + 0.035f * std::sin(t * 21.7f + 1.0f);

    Pose q;
    q.t = t;
    q.wind = 0.35f * wake + 0.65f * high;
    q.flow = t * 2.3f + 0.9f * sm(kApex - 0.5f, kApex + 0.7f, t);
    q.bow = 1.0f - 0.94f * sm(0.95f, kApex + 0.05f, t) + 0.80f * sm(kLeave - 0.55f, kEnd - 0.10f, t);
    q.away = 1.0f - sm(1.02f, kApex + 0.12f, t);
    q.arm = sm(1.15f, kApex + 0.25f, t) - 0.7f * sm(kLeave - 0.45f, kEnd, t);
    q.ear_l = deg(-19.0f) * Flick(t, 0.98f) + deg(-13.0f) * Flick(t, 2.62f);
    q.ear_r = deg(14.0f) * Flick(t, 1.10f) + deg(11.0f) * Flick(t, 2.70f);
    q.breath = std::sin(t * 2.0f - 0.8f) + 0.8f * high;

    Pen p{};
    const float near_k = sm(0.25f, kApex + 0.15f, t);
    p.dl = dl; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.440f, 0.620f, near_k) + 0.006f * std::max(t - kApex, 0.0f) - 0.012f * out;
    p.midx = kMiddle; p.midy = mix(1300.0f, 1272.0f, near_k);
    p.ox = bx; p.oy = ds.y * 0.5f + p.u * (14.0f * (1.0f - sm(0.0f, 1.2f, t)) + 10.0f * out);
    p.show = 1.0f;
    dl->PushTexture(pic);

    const float dim = 0.86f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(9, 5, 6, (int)(dim * 255.0f)));
    }
    p.show = vis;
    constexpr Tint kDusk{ 0.24f, 0.07f, 0.05f }, kEmber{ 0.80f, 0.26f, 0.08f }, kGold{ 1.0f, 0.62f, 0.24f }, kPale{ 1.0f, 0.90f, 0.68f };
    const float ground = p.midy + (p.bottom - p.oy) / (p.u * p.size), top = p.midy - p.oy / (p.u * p.size);
    auto below = [&](float y) { return sm(top + 6.0f, top + 190.0f, y); };                  // fire goes out before the head of the screen

    // Mist. Every puff rises, turns, swells and thins, then starts again somewhere else.
    auto mist = [&](int seed, int count, float x0, float x1, float y0, float y1, float rise, float r0, float r1, float life, Tint a, Tint b, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + rnd(seed, i * 7), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i * 7;
            const float k = rnd(seed + 3, n), r = mix(r0, r1, std::sqrt(f)) * (0.8f + 0.4f * k);
            p.sprite(pSmoke0 + (n & 1), { mix(x0, x1, (i + rnd(seed + 1, n)) / count) + 90.0f * (k - 0.4f) * f, mix(y0, y1, rnd(seed + 2, n)) - rise * f * (0.7f + 0.6f * k) }, r * 1.15f, r, k * 6.3f + (k - 0.5f) * 1.1f * f,
                     { mix(a.r, b.r, k), mix(a.g, b.g, k), mix(a.b, b.b, k) }, alpha * std::sin(kPi * std::pow(f, 0.7f)));
        }
    };
    const float come = sm(0.0f, 0.7f, t);
    p.sprite(pRound, { kMiddle, 1500 }, 1750, 1250, 0, kDusk, 0.80f * come);
    p.sprite(pRound, { kMiddle, 1430 }, 1080, 1000, 0, kEmber, 0.40f * fire * flicker);
    mist(11, 9, -500, 2900, 1000, 2100, 200, 420, 760, 3.0f, { 0.10f, 0.045f, 0.05f }, { 0.30f, 0.10f, 0.06f }, 0.55f * come);

    // ---- the fire of the art, behind her and close to her. Each sheet of it is his painting, rising: it comes up from its
    // foot, stretches, wavers more the higher it is, and thins out as the next one comes.
    const float* fp = kPart[pFire];
    auto sheet = [&](int seed, float cx, float foot, float scale, bool mirror, float alpha, float life) {
        for (int g = 0; g < 3; ++g) {
            const float ph = t / life + g / 3.0f + rnd(seed, 1), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 3 + g;
            const float a = std::sin(kPi * f), seen = alpha * a * std::sqrt(a);
            if (seen <= 0.004f) continue;
            const float tall = scale * (0.74f + 0.42f * f) * (0.68f + 0.54f * fire), wide = scale * mix(0.94f, 1.14f, rnd(seed + 1, n)), sx = cx + 70.0f * (rnd(seed + 2, n) - 0.5f), base = foot - 90.0f * f, w0 = rnd(seed + 3, n) * 6.0f;
            p.part(pFire, 7, 13, kWhite, 1.0f, [&](V2& v, float& al, Tint& c) {
                const float k = 1.0f - (v.y - fp[5]) / fp[3];                                         // 0 at its foot, 1 at its top
                float x = ((v.x - fp[4]) / fp[2] - 0.5f) * fp[2] * wide;
                if (mirror) x = -x;
                x += k * (34.0f * std::sin(t * 4.6f - k * 5.2f + w0) + 14.0f * std::sin(t * 8.3f - k * 9.0f + w0 * 2.0f)) * scale;
                v = { sx + x, base - k * fp[3] * tall };
                al = cl(seen) * below(v.y) * (1.0f - 0.25f * k);
                const float warm = sm(0.36f, 0.04f, k);                                              // its foot is painted nearly white
                c = { 1.0f, 1.0f - 0.34f * warm, 1.0f - 0.66f * warm };
            });
        }
    };
    if (fire > 0.004f) {
        // light first, so that the gaps between the sheets glow
        for (int s = -1; s <= 1; s += 2) p.sprite(pRound, { kMiddle + s * 330.0f, 1420 }, 620, 760, 0, kEmber, 0.55f * fire * flicker);
        p.sprite(pRound, { kMiddle, 1260 }, 560, 760, 0, kGold, 0.26f * fire * flicker);
        p.sprite(pRound, { 1470, 1770 }, 330, 270, 0, kGold, 0.62f * fire * flicker);                    // seen through the opening beside her skirt
        for (int s = 0; s < 2; ++s) {
            const bool right = s == 1;
            const float way = right ? 1.0f : -1.0f;
            auto x = [&](float d) { return kMiddle + way * d; };
            sheet(100 + s, x(800), 2110, 1.16f, right, 0.70f * fire, 1.60f);                          // far out, behind her tails
            sheet(120 + s, x(150), 1700, 1.42f, right, 0.80f * fire, 1.45f);                          // right behind her back
            sheet(140 + s, x(545), 1980, 1.46f, right, 0.95f * fire, 1.35f);
            sheet(160 + s, x(350), 1900, 1.40f, right, 1.00f * fire, 1.20f);                          // against her body
        }
        // and smaller sheets of the same fire along the backs of her tails and her train, so that it follows the whole line of her
        constexpr struct { float x, y, scale; } kLine[] = { { 60, 1720, 0.50f }, { 330, 1800, 0.62f }, { 2010, 1660, 0.60f }, { 2260, 1900, 0.58f } };
        for (int i = 0; i < 4; ++i) {
            const V2 o = Her({ kLine[i].x, kLine[i].y }, q);
            sheet(200 + i * 10, o.x, o.y, kLine[i].scale, i > 1, 0.74f * fire * sm(kWake + 0.4f, kApex, t), 1.20f + 0.1f * i);
        }
    }

    // ---- her. The fire is all the light there is: without it she is a shape in the dark.
    const float lit = mix(0.17f, 0.74f, sm(kWake, kWake + 1.35f, t)) + 0.26f * high * flicker, base = lit * (1.0f - 0.62f * sm(0.05f, 0.75f, out)) + 0.02f * (flicker - 1.0f);
    const float her = sm(0.05f, 0.55f, t);
    auto draw = [&](int id, int nx, int ny) {
        p.part(id, nx, ny, kWhite, her, [&](V2& v, float& a, Tint& s) {
            const V2 o = v;
            v = Her(o, q, id == pHand);
            const float far_k = sm(650.0f, 1300.0f, std::fabs(o.x - 1230.0f)), l = base * (1.0f - 0.18f * far_k);
            s = { l, l * mix(0.90f, 1.0f, cl(lit)), l * mix(0.92f, 1.0f, cl(lit)) };
            a = sm(2160.0f, 2030.0f, o.y) * sm(0.0f, 30.0f * p.u, p.bottom - p.at(v).y);                // no hard cut where the painting ends: she goes into the mist
        });
    };
    draw(pHand, 6, 6);
    draw(pAll, 72, 30);
    draw(pBust, 30, 38);

    // ---- before her: petals fall, slowly, and sparks go up. The higher the fire, the more of them.
    for (int i = 0; i < 44; ++i) {
        const float life = mix(1.6f, 2.8f, rnd(300, i)), ph = t / life + rnd(301, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const float x = kMiddle + (rnd(302, n) * 2.0f - 1.0f) * 1050.0f + 60.0f * std::sin(t * 1.7f + i), y = mix(1950.0f, 1500.0f, rnd(303, n)) - f * mix(420.0f, 900.0f, rnd(304, n)), r = mix(4.0f, 8.5f, rnd(305, n)) * (1.0f - 0.5f * f);
        const float e = std::sin(kPi * std::pow(f, 0.6f)) * (i < 26 ? std::min(fire, 1.0f) : high * vis) * below(y) * (0.7f + 0.3f * std::sin(t * 11.0f + i * 2.0f));
        p.sprite(pRound, { x, y }, r * 3.4f, r * 3.4f, 0, kEmber, 0.55f * e);
        p.sprite(pRound, { x, y }, r, r, 0, kPale, 0.95f * e);
    }
    for (int i = 0; i < 15; ++i) {
        const float life = mix(3.0f, 4.6f, rnd(320, i)), ph = t / life + rnd(321, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 43 + i;
        const float swing = t * mix(1.3f, 2.2f, rnd(322, i)) + i * 2.1f, size = mix(17.0f, 31.0f, rnd(323, i));
        const V2 o{ kMiddle + (((i + rnd(324, n)) / 15.0f) * 2.0f - 1.0f) * 1130.0f + 70.0f * std::sin(swing) + 60.0f * f, mix(top + 80.0f, ground - 60.0f, f) };
        const float e = sm(0.0f, 0.14f, f) * sm(1.0f, 0.82f, f) * sm(0.25f, 0.9f, t), l = mix(0.45f, 1.0f, cl(fire));
        p.sprite(pPetal0 + (i & 1), o, size * 1.35f, size * mix(0.35f, 1.0f, 0.5f + 0.5f * std::sin(swing * 1.3f)), 0.7f * std::sin(swing) + i, { l, 0.86f * l, 0.78f * l }, 0.88f * e);
    }

    // ---- the mist she stands in.
    for (int i = 0; i < 12; ++i) {
        const float way = i & 1 ? 1.0f : -1.0f, x = kMiddle + (std::fmod(rnd(81, i) + i / 12.0f + way * t * 0.016f + 2.0f, 1.0f) * 2.0f - 1.0f) * 1700.0f, live = 0.8f + 0.2f * std::sin(t * 0.9f + i * 2.0f);
        p.sprite(pRound, { x, ground + 30.0f }, 480.0f, 210.0f, 0, { 0.17f, 0.065f, 0.06f }, 0.62f * come * live);
        p.sprite(pRound, { x + 60.0f, ground + 40.0f }, 300.0f, 110.0f, 0, kEmber, 0.22f * fire * live);
    }
    mist(47, 13, kMiddle - 1700, kMiddle + 1700, ground - 50, ground + 80, 120, 190, 340, 2.6f, { 0.16f, 0.075f, 0.075f }, { 0.46f, 0.20f, 0.12f }, 0.58f * come);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::hotaru
