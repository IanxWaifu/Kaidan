// ui/signature_kokuka.cpp: Kegai - Kokuka Daisosei. Pale eyes far back in the dark, and one long body that runs behind
// someone. He is near, his sleeves thrown open, and the greatest of his serpents goes by close before us, its long body after
// it, and round behind him again, while the others rise at his back. He draws in, they draw their heads back, it goes dark
// but for their eyes; then he throws his arms wide and all of them strike, the great one round from below. They sway there,
// jaws open, in rolling mist, until it closes, the eyes last.
#include "signature_kokuka.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::kokuka {
namespace {
using namespace pen;
#include "kokuka_parts.inc"

constexpr float kRise = 0.94f;                         // he is near
constexpr float kStrike = 1.90f;                       // they strike
constexpr float kLeave = 2.84f;                        // the mist closes
constexpr V2 kWaist{ 745, 555 }, kLeft{ 640, 470 }, kRight{ 850, 462 }, kLifted{ 834, 425 }, kSkull{ 826, 318 };
constexpr Tint kWhite{ 1, 1, 1 }, kViolet{ 0.62f, 0.40f, 1.0f }, kPale{ 0.96f, 0.90f, 1.0f }, kVoid{ 0.013f, 0.012f, 0.032f };

struct Pose {
    float t = 0, lean = 0, bob = 0, wind = 0;
    float arm[2]{}, late[2]{};                         // the sleeves, up below 0; `late`: a moment ago, for the serpents they end in
    float lift = 0;                                    // the arm with the skull
    V2 shake{};
};
// He floats and leans about his waist. A sleeve turns about its shoulder, the serpent at its end comes after and winds.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float w = 0.45f + 0.75f * q.wind;
    const float lifted = sm(428.0f, 398.0f, at.y) * sm(780.0f, 800.0f, at.x) * sm(885.0f, 858.0f, at.x);
    for (int i = 0; i < 2; ++i) {
        const V2 o = i ? kRight : kLeft;
        const float way = i ? 1.0f : -1.0f, out = (at.x - o.x) * way, d = std::hypot(at.x - o.x, at.y - o.y);
        const float on = sm(-30.0f, 90.0f, out) * (i ? sm(560.0f, 520.0f, at.y) + sm(985.0f, 1020.0f, at.x) * sm(655.0f, 600.0f, at.y) : 1.0f) * (1.0f - lifted);
        if (on <= 0.0f) continue;
        const float end = sm(130.0f, 420.0f, d);
        p = Turn(p, o, cl(on) * way * (mix(q.arm[i], q.late[i], end) + end * w * (deg(4.6f) * std::sin(q.t * 3.6f - d * 0.0105f + i * 1.5f) + deg(2.0f) * std::sin(q.t * 6.1f - d * 0.021f + i))));
    }
    p = Turn(p, kLifted, lifted * q.lift);
    // the skirt, and the two sashes with their tassels
    const float hem = sm(620.0f, 860.0f, at.y) * sm(660.0f, 700.0f, at.x) * sm(1060.0f, 1000.0f, at.x), sash = sm(900.0f, 1120.0f, at.x) * sm(590.0f, 612.0f, at.y), tail = sm(620.0f, 780.0f, at.y) * sm(712.0f, 690.0f, at.x) * sm(600.0f, 612.0f, at.x);
    p.x += hem * w * (9.0f * std::sin(q.t * 3.1f - at.y * 0.013f + at.x * 0.006f)) - 10.0f * hem * q.wind;
    p.y += hem * w * 4.0f * std::sin(q.t * 2.7f + at.x * 0.016f) + sash * (w * 17.0f * std::sin(q.t * 3.8f - at.x * 0.014f) - 20.0f * q.wind);
    p.x += tail * w * 10.0f * std::sin(q.t * 3.4f - at.y * 0.014f);
    p = Turn(p, kWaist, q.lean);
    return { p.x + q.shake.x, p.y + q.bob + q.shake.y };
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
        o.x += push * (o.x < p.midx ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
}
// Small soft sparks that rise round `o`.
void Sparks(const Pen& p, int seed, int count, float t, V2 o, float wide, float tall, float rise, Tint c, Tint hot, float alpha) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float life = mix(1.1f, 2.2f, rnd(seed, i)), ph = t / life + rnd(seed + 1, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 v{ o.x + (rnd(seed + 2, n) * 2.0f - 1.0f) * wide + 50.0f * std::sin(t * 1.7f + i), o.y + (rnd(seed + 3, n) - 0.5f) * tall - rise * f };
        const float r = mix(3.5f, 7.5f, rnd(seed + 4, n)) * (1.0f - 0.5f * f) * 0.52f / p.size, e = alpha * std::sin(kPi * std::pow(f, 0.6f)) * (0.7f + 0.3f * std::sin(t * 11.0f + i * 2.0f)) * p.inside(v, true);
        p.sprite(pRound, v, r * 3.4f, r * 3.4f, 0, c, 0.50f * e);
        p.sprite(pRound, v, r, r, 0, hot, 0.90f * e);
    }
}
// One of the four: its piece of the picture; where its neck begins and which way that runs; how thick the neck is; the jaw's
// hinge and between which angles the lower jaw lies. Then where it is: risen, drawn back, struck out (neck, size, turned).
struct Place { float x, y, size, turn; };
struct Kind {
    int part, body;
    V2 neck; float run, thick;
    V2 hinge; float jaw0, jaw1;
    float flip;
    Place up, back, out;
    V2 from; V2 bend;                                  // where its body starts behind him, and which way it sets out
    float reach, late;
};
constexpr Kind kKind[4] = {
    { pH1, pBodyA, { 252, 172 }, -0.20f, 150, { 285, 190 }, 0.10f, 0.95f, -1, { 420, 330, 0.80f, -0.10f }, { 500, 390, 0.74f, 0.20f }, { 345, 348, 1.10f, -0.14f }, { 720, 640 }, { -120, 330 }, 330, 0.00f },
    { pH2, pBodyF, { 1000, 212 }, -0.62f, 122, { 1206, 180 }, 0.12f, 0.85f, 1, { 1000, 330, 0.84f, 0.10f }, { 930, 400, 0.78f, -0.20f }, { 1010, 322, 1.00f, 0.04f }, { 770, 640 }, { 190, 200 }, 300, 0.03f },
    { pH4, pBodyF, { 1152, 556 }, 0.02f, 108, { 0, 0 }, 9.0f, 9.5f, 1, { 1080, 480, 0.74f, 0.05f }, { 1040, 520, 0.68f, 0.16f }, { 1130, 630, 0.90f, -0.06f }, { 800, 700 }, { 260, -160 }, 240, 0.05f },
    { pH3, pBodyA, { 285, 1078 }, 0.04f, 186, { 560, 1096 }, -0.02f, 0.40f, 1, { -10, 900, 0.66f, -0.30f }, { -120, 850, 0.66f, -0.08f }, { -20, 985, 1.24f, -0.06f }, { 690, 720 }, { -900, -120 }, 420, 0.02f },
};
constexpr V2 kEyes[4][3] = { { { 337, 120 }, { 370, 102 }, { 402, 91 } }, { { 1303, 113 }, { 0, 0 }, { 0, 0 } }, { { 1228, 935 }, { 1322, 935 }, { 0, 0 } }, { { 605, 1014 }, { 0, 0 }, { 0, 0 } } };
struct Beast { V2 o; float size, turn, jaw, flip; };
V2 Lay(V2 v, const Kind& k, const Beast& b) {
    const float a = std::atan2(v.y - k.hinge.y, v.x - k.hinge.x);
    if (k.jaw0 < 5.0f && a > k.jaw0) v = Turn(v, k.hinge, b.jaw * sm(k.jaw0, k.jaw1, a) * sm(2.75f, 2.1f, a));
    const float x = (v.x - k.neck.x) * b.size, y = (v.y - k.neck.y) * b.size, c = std::cos(b.turn), s = std::sin(b.turn);
    return { b.o.x + (x * c - y * s) * b.flip, b.o.y + x * s + y * c };
}
// The way the great one takes round him; z: how near to us (behind him below 0).
struct P3 { float x, y, z; };
constexpr V2 kMid{ 760, 600 };
constexpr P3 kWay[] = { { 2300, 250, -420 }, { 1450, 330, -520 }, { 760, 450, -600 }, { 60, 540, -460 }, { -720, 670, -60 }, { -260, 830, 340 }, { 300, 905, 520 }, { 900, 885, 480 }, { 1650, 860, 290 }, { 2250, 690, 0 }, { 1800, 380, -400 }, { 800, 420, -560 }, { 0, 560, -360 }, { -800, 770, 40 }, { 131, 910, 290 } };
constexpr int kWays = (int)std::size(kWay);
P3 Way(float u) {
    u = std::clamp(u, 0.0f, kWays - 1.0f);
    const int i = std::min((int)u, kWays - 2);
    const float f = u - i;
    const P3 a = kWay[std::max(i - 1, 0)], b = kWay[i], c = kWay[i + 1], d = kWay[std::min(i + 2, kWays - 1)];
    const auto one = [f](float a, float b, float c, float d) { return 0.5f * (2 * b + (c - a) * f + (2 * a - 5 * b + 4 * c - d) * f * f + (3 * b - a - 3 * c + d) * f * f * f); };
    return { one(a.x, b.x, c.x, d.x), one(a.y, b.y, c.y, d.y), one(a.z, b.z, c.z, d.z) };
}
// How far along it the head is.
float Head(float t) {
    static constexpr float kAt[][2] = { { 0.10f, 0.0f }, { 0.40f, 1.0f }, { 0.62f, 2.0f }, { 0.81f, 3.0f }, { 0.95f, 4.0f }, { 1.05f, 5.0f }, { 1.16f, 6.0f }, { 1.27f, 7.0f }, { 1.39f, 8.0f }, { 1.48f, 9.0f }, { 1.57f, 10.0f }, { 1.68f, 11.0f }, { 1.77f, 12.0f }, { 1.86f, 13.0f }, { 1.96f, 14.0f } };
    float s = 0.0f;
    for (int j = -3; j <= 3; ++j) {
        const float x = t + 0.016f * j;
        int i = 0;
        while (i + 2 < (int)std::size(kAt) && x > kAt[i + 1][0]) ++i;
        s += mix(kAt[i][1], kAt[i + 1][1], cl((x - kAt[i][0]) / (kAt[i + 1][0] - kAt[i][0])));
    }
    return s / 7.0f;
}
float Near(float z) { return 1500.0f / (1500.0f - std::min(z, 1000.0f)); }
V2 Seen(P3 p) { const float k = Near(p.z); return { kMid.x + (p.x - kMid.x) * k, kMid.y + (p.y - kMid.y) * k }; }
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float rise = t - kRise, hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.76f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.76f, out);
    const float burst = sm(-0.18f, 0.05f, rise), blow = rise < -0.08f ? 0.0f : sm(-0.08f, 0.04f, rise) * std::exp(-std::max(rise, 0.0f) * 3.4f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.0f), blast = sm(-0.04f, 0.06f, hit) * std::exp(-after * 1.6f);
    const float draw = sm(0.52f, 0.84f, rise) * (1.0f - sm(-0.05f, 0.03f, hit)), lunge = sm(-0.07f, 0.08f, hit), pass = std::exp(-std::pow((t - 1.22f) / 0.14f, 2.0f));

    Pose q;
    q.t = t;
    {
        const auto arm = [&](float x) {
            const float r = x - kRise, h = x - kStrike;
            return deg(26.0f) * (1.0f - sm(-0.20f, 0.10f, r)) - deg(5.0f) * std::exp(-std::max(r - 0.1f, 0.0f) * 5.0f) * std::sin(std::max(r - 0.1f, 0.0f) * 13.0f) + deg(17.0f) * sm(0.46f, 0.88f, r) * (1.0f - sm(-0.08f, 0.07f, h)) - deg(9.0f) * sm(-0.08f, 0.07f, h) * (1.0f - 0.55f * sm(0.1f, 0.8f, h));
        };
        for (int i = 0; i < 2; ++i) { q.arm[i] = arm(t - 0.02f * i); q.late[i] = arm(t - 0.02f * i - 0.10f); }
        q.wind = cl(0.18f + 0.80f * blow + 0.70f * pass + 0.95f * blast);
        q.lean = deg(-3.0f) * (1.0f - burst) - deg(2.4f) * draw + deg(2.6f) * lunge * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(0.8f) * std::sin(t * 1.6f);
        q.lift = deg(9.0f) * (1.0f - burst) + deg(8.0f) * draw - deg(5.0f) * lunge * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(1.0f) * std::sin(t * 2.3f);
        q.bob = 34.0f * (1.0f - burst) + 7.0f * std::sin(t * 2.2f) + 20.0f * draw - 16.0f * lunge + 24.0f * close;
        const float s = 2.6f * blow * blow + 3.2f * pass + 7.0f * flash * flash + 0.9f * draw * draw;
        q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.54f, 0.64f, sm(0.0f, 0.9f, t)) + 0.30f * sm(-0.18f, 0.09f, rise) + 0.018f * blow - 0.030f * draw + 0.050f * lunge + 0.020f * flash + 0.012f * sm(0.0f, 0.9f, hit) - 0.03f * close;
    p.midx = 785.0f; p.midy = 625.0f;
    p.ox = bx; p.oy = ds.y * 0.51f;
    dl->PushTexture(pic);
    const float dim = 0.94f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);
    const V2 skull = Him(kSkull, q);

    // ---- the air: deep blue, violet behind him
    const float warm = (0.12f * sm(0.05f, 0.6f, t) + 0.33f * sm(-0.10f, 0.12f, rise) + 0.18f * blow - 0.18f * draw + 0.14f * lunge + 0.30f * flash) * live;
    Air(p, pRound, { 740, 560 }, 1050, 760, { 0.24f, 0.17f, 0.50f }, 1.2f * cl(warm));
    Air(p, pCloud0, { 240, 380 }, 900, 620, { 0.62f, 0.52f, 0.95f }, 0.85f * cl(warm), 0.07f * t);
    Air(p, pCloud0, { 1280, 420 }, 900, 620, { 0.46f, 0.52f, 1.0f }, 0.85f * cl(warm), -0.06f * t + 0.5f, -1.0f);
    Air(p, pCloud1, { 740, 1040 }, 1200, 460, { 0.60f, 0.62f, 1.0f }, 0.70f * cl(warm), 0.05f * std::sin(t));
    Haze(p, 5, 7, t * 0.8f, left + 160, right - 120, 900, top + 120, 560, 190, 3.2f, { 0.09f, 0.08f, 0.22f }, { 0.24f, 0.17f, 0.42f }, 0.90f * cl(warm), 220.0f * blow + 300.0f * blast, true);
    if (hit > -0.01f) p.sprite(pRays, { 750, 520 }, 1100, 1100, 0.08f * t, { 0.62f, 0.48f, 1.0f }, 0.30f * flash * live);

    // ---- where the four are
    const float seen = 0.05f + 0.05f * sm(0.1f, 0.7f, t) + 0.70f * sm(-0.16f, 0.06f, rise) + 0.16f * blow - 0.30f * draw + 0.24f * sm(-0.02f, 0.08f, hit), him = 1.0f - sm(0.52f, 0.84f, out);
    Beast beast[4];
    float there[4], far_[4];
    for (int i = 0; i < 4; ++i) {
        const Kind& k = kKind[i];
        const float r = rise - 0.20f - 0.085f * i, h = hit - k.late, come = sm(-0.10f, 0.26f, r), go = sm(-0.05f, 0.09f, h), over = h > 0.0f ? std::exp(-h * 5.5f) * std::sin(h * 17.0f) : 0.0f, pull = sm(0.50f + 0.02f * i, 0.84f, rise);
        // before he comes they only pass behind him, small and dark
        const float roam = 1.0f - come, s1 = std::sin(t * 2.3f + i * 1.9f), s2 = std::sin(t * 1.7f + i * 2.6f);
        Place a = k.up;
        a.x = mix(a.x, k.back.x, pull); a.y = mix(a.y, k.back.y, pull); a.size = mix(a.size, k.back.size, pull); a.turn = mix(a.turn, k.back.turn, pull);
        a.x = mix(a.x, k.out.x, go); a.y = mix(a.y, k.out.y, go); a.size = mix(a.size, k.out.size, go); a.turn = mix(a.turn, k.out.turn, go);
        const float sway = 1.0f - 0.7f * pull * (1.0f - go);
        beast[i].o = { mix(a.x, 740.0f + (a.x - 740.0f) * 0.55f, roam) + sway * 24.0f * s1 + k.flip * 34.0f * over, mix(a.y, a.y + 210.0f, roam) + sway * 18.0f * s2 + 60.0f * close };
        beast[i].size = a.size * mix(1.0f, 0.62f, roam) * (1.0f + 0.05f * over) + 0.012f * s2 - 0.10f * close;
        beast[i].turn = a.turn + 0.30f * roam + sway * 0.055f * s2 - 0.07f * over + 0.12f * close;
        beast[i].jaw = -deg(23.0f) * (1.0f - go) * mix(0.75f + 0.25f * std::sin(t * 5.0f + i * 2.0f), 1.0f, pull) + deg(5.0f) * go * std::exp(-after * 3.0f) - deg(7.0f) * go * sm(0.1f, 0.6f, h) * (0.5f + 0.5f * std::sin(t * 5.0f + i * 1.7f)) - deg(12.0f) * close;
        beast[i].flip = k.flip;
        there[i] = sm(0.10f, 0.45f, t); far_[i] = mix(0.52f, mix(0.66f, 1.0f, go), come);
    }
    // the great one: where its head is on its way, and its body behind it, laid out evenly
    constexpr int kCoil = 50, kFine = 230, kTurnIn = 12;
    constexpr float kTile = 875.0f, kStep = kTile / kTurnIn, kLong = kStep * (kCoil - 1);
    const float u3 = Head(t);
    P3 coil3[kCoil];
    int n3 = 0;
    {
        const Kind& k = kKind[3];
        const float go = sm(-0.05f, 0.12f, hit), over = hit > 0.06f ? std::exp(-(hit - 0.06f) * 5.0f) * std::sin((hit - 0.06f) * 16.0f) : 0.0f, set = sm(13.0f, 14.0f, u3);
        const P3 shift{ set * (20.0f * std::sin(t * 2.1f) + 34.0f * over), set * (14.0f * std::sin(t * 2.5f)) + 30.0f * close, set * (70.0f * over) - 120.0f * close };
        P3 o = Way(u3);
        o.x += shift.x; o.y += shift.y; o.z += shift.z;
        const P3 f = Way(u3 + 0.12f), b = Way(u3 - 0.12f);
        const bool right_ = (u3 > 4.0f && u3 < 9.1f) || u3 > 13.0f;
        const float slope = std::atan2(f.y - b.y, right_ ? f.x - b.x : b.x - f.x), at = std::clamp(slope, deg(-40.0f), deg(40.0f));
        Beast& e = beast[3];
        e.o = Seen(o); e.size = Near(o.z);
        e.flip = u3 < 6.0f ? -std::sin(kPi * 0.5f * std::clamp((4.0f - u3) / 0.35f, -1.0f, 1.0f)) : (u3 < 11.0f ? (u3 < 9.1f ? 1.0f : -1.0f) : -std::sin(kPi * 0.5f * std::clamp((13.0f - u3) / 0.30f, -1.0f, 1.0f)));
        e.turn = mix(at, k.out.turn, set) - k.run * (1.0f - set) + set * 0.045f * std::sin(t * 1.7f + 1.0f) - 0.06f * over + 0.12f * close;
        e.jaw = -deg(23.0f) * (0.55f + 0.45f * std::sin(t * 8.0f)) * (1.0f - pass) * (1.0f - go) + deg(5.0f) * go * std::exp(-after * 3.0f) - deg(7.0f) * go * sm(0.1f, 0.6f, hit) * (0.5f + 0.5f * std::sin(t * 5.0f + 5.1f)) - deg(12.0f) * close;
        far_[3] = mix(0.40f, 1.0f, sm(-560.0f, 160.0f, o.z));
        there[3] = sm(0.10f, 0.30f, t);
        // it starts a little inside the head, which grows softly out of it
        const float a = e.turn + k.run;
        P3 last{ Way(u3).x + 56.0f * std::cos(a) * e.flip, Way(u3).y + 56.0f * std::sin(a), Way(u3).z };
        float run = 0.0f, next = 0.0f;
        for (int i = 0; i < kFine && n3 < kCoil; ++i) {
            const float w = u3 - i * 0.05f;
            if (w < 0.0f) break;
            const P3 c = Way(w);
            const float d = std::hypot(c.x - last.x, c.y - last.y, c.z - last.z);
            while (n3 < kCoil && next <= run + d) { const float g = d > 0.0f ? (next - run) / d : 0.0f; coil3[n3++] = { mix(last.x, c.x, g), mix(last.y, c.y, g), mix(last.z, c.z, g) }; next += kStep; }
            run += d; last = c;
        }
        for (int i = 0; i < n3; ++i) {
            const float l = i * kStep, w = sm(1100.0f, 0.0f, l);
            coil3[i].x += shift.x * w; coil3[i].z += shift.z * w;
            coil3[i].y += shift.y * w + sm(120.0f, 700.0f, l) * ((coil3[i].z < 0.0f ? 36.0f : 17.0f) * std::sin(t * 3.4f - l * 0.0056f) + 40.0f * close);
        }
    }
    const float z3 = Way(u3).z;
    const auto light = [&](V2 o, float k) {
        const float d = std::hypot(o.x - skull.x, o.y - skull.y), e = 0.12f * burst * std::exp(-d / 260.0f) + 0.16f * flash;
        return Tint{ cl((k * 0.98f + 0.8f * e) * live), cl((k * 0.96f + 0.7f * e) * live), cl((k * 1.05f + 1.1f * e) * live) };
    };
    // a serpent's body, from behind him to its neck; k0..k1: which part of its length
    const auto body = [&](int i, float k0, float k1) {
        const Kind& k = kKind[i];
        const Beast& b = beast[i];
        const float a = k.run + b.turn, l = k.reach * (0.55f + 0.45f * b.size), dx = std::cos(a) * k.flip, dy = std::sin(a);
        const V2 p0 = Him(k.from, q), p3{ b.o.x + dx * (i > 1 ? 56.0f : 26.0f) * b.size, b.o.y + dy * (i > 1 ? 56.0f : 26.0f) * b.size }, p1{ p0.x + k.bend.x, p0.y + k.bend.y }, p2{ b.o.x - dx * l, b.o.y - dy * l };
        const auto on = [&](float s) {
            const float r = 1.0f - s, e = std::sin(kPi * s);
            return V2{ r * r * r * p0.x + 3 * r * r * s * p1.x + 3 * r * s * s * p2.x + s * s * s * p3.x, r * r * r * p0.y + 3 * r * r * s * p1.y + 3 * r * s * s * p2.y + s * s * s * p3.y + e * 15.0f * std::sin(t * 2.6f - s * 5.0f + i * 1.8f) };
        };
        const float* m = kPart[k.body];
        const bool turned = k.flip < 0.0f;
        p.part(k.body, 30, 4, kWhite, him * there[i], [&](V2& o, float& e, Tint& c) {
            const float x = (o.x - m[4]) / (m[2] * m[6]), y = (o.y - m[5]) / (m[3] * m[6]) - 0.5f, s = mix(k0, k1, x);
            const V2 v = on(s), f = on(std::max(s - 0.01f, 0.0f)), r = on(std::min(s + 0.01f, 1.0f));
            const float ex = r.x - f.x, ey = r.y - f.y, d = std::max(std::hypot(ex, ey), 0.001f), w = k.thick * b.size * mix(0.60f, 1.0f, sm(0.0f, 0.8f, s)) * (turned ? -1.0f : 1.0f);
            o = { v.x - ey / d * w * y, v.y + ex / d * w * y };
            const float dark = far_[i] * mix(0.34f, 1.0f, sm(0.10f, 0.95f, s)) * (1.0f - 0.25f * std::abs(y) * 2.0f);
            c = light(o, std::max(seen, 0.10f) * dark);
            e = p.inside(o, false);
        });
    };
    // the great one's body: the part of it behind him, or the part before him
    const auto great = [&](bool front) {
        const float* s = kPart[pBodyA];
        const float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
        const auto edge = [&](int i, V2& a, V2& b, ImU32& col) {
            const V2 o = Seen(coil3[i]), f = Seen(coil3[std::max(i - 1, 0)]), r = Seen(coil3[std::min(i + 1, n3 - 1)]);
            const float dx = r.x - f.x, dy = r.y - f.y, d = std::max(std::hypot(dx, dy), 0.001f), at = i * kStep / kLong, w = 0.5f * kKind[3].thick * Near(coil3[i].z) * std::sqrt(std::max(1.0f - std::pow(at, 3.0f), 0.0f));
            a = { o.x - dy / d * w, o.y + dx / d * w }; b = { o.x + dy / d * w, o.y - dx / d * w };
            if (dx < 0.0f || (front && coil3[i].z > 0.0f)) std::swap(a, b);
            const Tint c = light(o, std::max(seen, 0.16f * sm(0.2f, 0.5f, t)) * mix(0.36f, 1.0f, sm(-560.0f, 200.0f, coil3[i].z)));
            col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(p.show * him * there[3] * p.inside(o, false) * sm(1.0f, 0.88f, at)));
        };
        for (int i = n3 - 2; i >= 0; --i) {
            if ((coil3[i].z + coil3[i + 1].z > 0.0f) != front) continue;
            V2 a0, b0, a1, b1; ImU32 c0, c1;
            edge(i, a0, b0, c0); edge(i + 1, a1, b1, c1);
            if ((((c0 | c1) >> IM_COL32_A_SHIFT) & 255) == 0) continue;
            const float u0 = (s[0] + 3.0f + (s[2] - 6.0f) * (1.0f - (i % kTurnIn) / (float)kTurnIn)) / kAtlasW, u1 = (s[0] + 3.0f + (s[2] - 6.0f) * (1.0f - (i % kTurnIn + 1) / (float)kTurnIn)) / kAtlasW;
            dl->PrimReserve(18, 8);
            const unsigned base = dl->_VtxCurrentIdx;
            for (unsigned j = 0; j < 3; ++j) for (unsigned k : { 0u, 1u, 3u, 0u, 3u, 2u }) dl->PrimWriteIdx((ImDrawIdx)(base + j * 2 + k));
            for (int j = 0; j < 4; ++j) {
                const float f = j / 3.0f, v = mix(v0, v1, f);
                dl->PrimWriteVtx(p.at({ mix(a0.x, b0.x, f), mix(a0.y, b0.y, f) }), { u0, v }, c0);
                dl->PrimWriteVtx(p.at({ mix(a1.x, b1.x, f), mix(a1.y, b1.y, f) }), { u1, v }, c1);
            }
        }
    };
    const auto head = [&](int i) {
        const Kind& k = kKind[i];
        const Beast& b = beast[i];
        p.part(k.part, i > 1 ? 34 : 16, 14, kWhite, him * there[i], [&](V2& o, float& e, Tint& c) {
            // the two that come forward grow softly out of their bodies
            const float root = i > 1 ? sm(k.neck.x - 18.0f, k.neck.x + 40.0f, o.x) : 1.0f;
            o = Lay(o, k, b); c = light(o, std::max(seen, 0.10f) * far_[i]); e = root * p.inside(o, false);
        });
        for (const V2& v : kEyes[i]) {
            if (v.x == 0.0f) continue;
            const V2 o = Lay(v, k, b);
            const float stare = there[i] * (1.0f - sm(0.82f, 0.98f, out)) * p.inside(o, false) * (0.62f - 0.30f * burst + 0.42f * draw + 0.35f * flash), r = (i == 0 ? 0.6f : 1.0f) * b.size;
            p.sprite(pRound, o, 44 * r, 30 * r, b.turn * b.flip, kViolet, 0.60f * stare);
            p.sprite(pRound, o, 11 * r, 8 * r, b.turn * b.flip, kPale, 0.85f * stare);
        }
    };
    // mist that comes off him and rolls up behind him, driven off by the strike
    const auto wisps = [&](int seed, int count, float y0, float up, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float life = mix(1.1f, 1.6f, rnd(seed, i)), ph = t / life + rnd(seed + 1, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 37 + i, id = pWisp0 + (n & 1);
            const float *m = kPart[id], k = rnd(seed + 2, n), side = ((i + rnd(seed + 3, n)) / count) * 2.0f - 1.0f, w = mix(120.0f, 210.0f, rnd(seed + 4, n)) * (0.7f + 0.6f * f), h = mix(180.0f, 280.0f, rnd(seed + 5, n)) * (0.6f + 0.6f * f);
            V2 o{ 740.0f + side * 460.0f * (1.0f + 0.35f * f) + 30.0f * std::sin(t * 1.3f + i * 2.0f), y0 - up * f };
            const float ox = o.x - 740.0f, oy = o.y - 600.0f, d = std::max(std::hypot(ox, oy), 1.0f), off = 130.0f * blow + 420.0f * blast;
            o.x += ox / d * off; o.y += oy / d * off * 0.5f;
            p.part(id, 5, 7, mix({ 0.30f, 0.26f, 0.66f }, { 0.62f, 0.44f, 0.94f }, k), alpha * live * std::pow(std::sin(kPi * f), 1.1f), [&](V2& v, float& e, Tint&) {
                const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * (k < 0.5f ? 1.0f : -1.0f), y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
                v = { o.x + x * w + 0.30f * w * std::sin(t * 2.2f + y * 2.6f + i), o.y + y * h + 0.08f * h * std::sin(t * 1.9f + x * 2.2f + i) };
                e = p.inside(v, true);
            });
        }
    };

    // ---- behind him: the bodies, three of the heads until they strike; then he; the great one always comes round before him
    wisps(21, 15, 920.0f, 540.0f, 0.80f * (0.25f + 0.75f * burst) * (1.0f - 0.5f * draw));
    const bool struck = hit > kKind[2].late;
    great(false);
    if (z3 < 0.0f) head(3);
    for (int i : { 1, 0, 2 }) { if (i == 2 && struck) { body(i, 0.0f, 0.70f); continue; } body(i, 0.0f, 1.0f); head(i); }
    p.part(pLord, 34, 28, kWhite, him, [&](V2& o, float& e, Tint& c) {
        const V2 at = o;
        o = Him(o, q);
        c = light(o, seen * 1.06f * (1.0f - 0.24f * sm(720.0f, 960.0f, at.y)));
        e = p.inside(o, false);
    });
    {
        const float held = (0.25f * burst + 0.75f * sm(0.46f, 0.92f, rise)) * (1.0f - 0.6f * sm(0.05f, 0.5f, hit)) * (0.92f + 0.08f * std::sin(t * 27.0f)) * live;
        p.sprite(pRound, skull, 150, 140, 0, kViolet, 0.42f * held);
        p.sprite(pRound, { skull.x - 6, skull.y - 4 }, 26, 22, 0, kPale, 0.38f * held * held);
        for (const V2& v : { V2{ 352, 637 }, V2{ 1114, 570 }, V2{ 548, 818 } }) { const V2 o = Him(v, q); p.sprite(pRound, o, 26, 20, 0, kViolet, 0.45f * (0.4f + 0.6f * draw + 0.5f * flash) * live * sm(0.1f, 0.5f, t)); }
    }
    if (struck) { body(2, 0.70f, 1.0f); head(2); }
    // the nearer mist lies behind the great one, so that its head stands clear
    const float glow = 0.42f + 0.42f * sm(-0.1f, 0.1f, rise) + 0.3f * blast;
    Haze(p, 43, 7, t * 1.15f, left + 60, right - 60, ground - 60, ground - 300, 500, 125, 2.4f, { 0.14f * glow, 0.13f * glow, 0.34f * glow }, { 0.44f * glow, 0.36f * glow, 0.72f * glow }, 0.85f * burst * live, 160.0f * blow + 120.0f * pass + 260.0f * blast);
    wisps(27, 9, 1130.0f, 300.0f, 0.50f * (0.2f + 0.8f * burst) * (1.0f - 0.35f * draw));
    great(true);
    if (z3 >= 0.0f) head(3);
    // mist torn along by it as it goes by
    for (int i = 0; i < 9; ++i) {
        const int at = 3 + i * 5;
        if (at >= n3 || coil3[at].z < 40.0f) continue;
        const V2 o = Seen(coil3[at]);
        const float g = (190.0f + 90.0f * rnd(66, i)) * Near(coil3[at].z);
        p.sprite(pSmoke0 + (i & 1), { o.x - 60.0f, o.y + (i & 1 ? 95.0f : -70.0f) }, g * 1.5f, g * 0.75f, 0.8f * i + 1.4f * t, mix({ 0.34f, 0.32f, 0.70f }, { 0.68f, 0.56f, 0.96f }, rnd(67, i)), 0.42f * sm(1.0f, 1.12f, t) * p.inside(o, false) * live);
    }

    // ---- the strike's light, motes, the mist
    if (flash > 0.01f) p.sprite(pRound, { 740, 560 }, 1000, 800, 0, { 0.52f, 0.42f, 0.95f }, 0.30f * flash * flash * live);
    Sparks(p, 90, 28, t, { 740, 780 }, 680, 560, 330, kViolet, kPale, sm(-0.05f, 0.2f, rise) * (0.35f + 0.5f * blast + 0.3f * draw) * live);
    Haze(p, 31, 12, t, left, right, ground + 60, ground - 50, 540, 105, 2.8f, { 0.14f * glow, 0.14f * glow, 0.34f * glow }, { 0.40f * glow, 0.34f * glow, 0.66f * glow }, 0.88f * sm(0.0f, 0.3f, t) * live, 160.0f * blow + 140.0f * pass + 240.0f * blast);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 120, right - 120, ground - 60, top + 150, 540, 220, 1.6f, { 0.05f, 0.05f, 0.14f }, { 0.12f, 0.10f, 0.25f }, 0.74f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::kokuka
