// ui/signature_yosai.cpp: Kijin, Kemono Gaido Yosai. Far down a dusky road someone stands alone in the mist. Near, still
// alone, with a bell in one hand; it rings, and they come running out of the right as one pack: the fox, up onto her
// shoulder; the white wolf, round behind her; the black dog; and the great masked wolf, that shakes the ground. Then all of
// them are there and there is time: it grows golden, she is lifted by it and rings her bells, tails wave, and they go on
// together at an easy pace until the mist closes over the road.
#include "signature_yosai.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::yosai {
namespace {
using namespace pen;
#include "yosai_parts.inc"

constexpr float kRise = 0.60f;                         // she is near
constexpr float kStrike = 1.34f;                       // the last of them is there
constexpr float kLeave = 2.84f;                        // the mist closes
constexpr float kTurn = 1.30f;                         // eyes shut, at the lowest point of a small nod, she looks from their side to the painted view
constexpr V2 kHip{ 800, 640 }, kBells{ 601, 292 };
constexpr Tint kWhite{ 1, 1, 1 }, kEmber{ 1.0f, 0.46f, 0.14f }, kHot{ 1.0f, 0.88f, 0.62f }, kGlow{ 0.36f, 0.95f, 0.84f }, kVoid{ 0.022f, 0.013f, 0.010f };

struct Pose {
    float t = 0, lean = 0, wind = 0, bell = 0, bob = 0, face = 1, swing = 0, nod = 0;
    V2 shake{};
};
// She by herself: bells, sleeve and skirt follow the wind and her step.
V2 Girl(V2 p, const Pose& q) {
    const V2 at = p;
    const float w = 0.45f + 0.75f * q.wind;
    const float arm = sm(672.0f, 610.0f, at.x) * sm(222.0f, 250.0f, at.y) * sm(436.0f, 404.0f, at.y);
    p = Turn(p, { 668, 392 }, q.bell * arm);
    const float sleeve = sm(980.0f, 1370.0f, at.x) * sm(500.0f, 430.0f, at.y) * sm(215.0f, 285.0f, at.y), hem = sm(600.0f, 900.0f, at.y);
    p.y += sleeve * (w * 20.0f * std::sin(q.t * 5.2f - at.x * 0.010f) - 16.0f * q.wind);
    p.x += hem * (w * 9.0f * std::sin(q.t * 4.6f - at.y * 0.010f + at.x * 0.006f) + 7.0f * q.wind) + sleeve * 14.0f * q.wind;
    p.y += hem * w * 5.0f * std::sin(q.t * 4.0f + at.x * 0.014f);
    p = Turn(p, kHip, q.lean);
    return { p.x + q.shake.x, p.y + q.bob + q.shake.y };
}

// Her head on the neck's own line: first it looks the other way, toward them. The face is never bent; only loose hair swings.
V2 Head(V2 p, const Pose& q) {
    const float hair = sm(150.0f, 215.0f, p.y) * (sm(738.0f, 726.0f, p.x) + sm(792.0f, 806.0f, p.x));
    p.x = 778.0f + (p.x - 778.0f) * q.face + q.swing * hair + 9.0f * q.nod * q.face;                     // chin and hair line meet where it changes
    p = Turn(p, { 778, 214 }, deg(-3.8f) * q.nod);
    p.y += 7.0f * q.nod;
    return Girl(p, q);
}
// Her other foot, a step behind: it hangs from the knee under the skirt.
V2 Foot(V2 p, const Pose& q) { return Girl(Turn(p, { 770, 760 }, deg(2.2f) * std::sin(q.t * 3.6f + 0.6f)), q); }

// One that runs in. Its stride is measured by the way it has gone, so its feet do not slide; `gait` 0 is as painted.
struct Kind { V2 mid; float len, stride, bend, leap, from, time, head; };
constexpr Kind kKind[4] = {
    { { 745, 180 }, 150, 640, 17, 46, 0.70f, 0.40f, 540 },     // the fox
    { { 440, 810 }, 190, 760, 15, 54, 0.78f, 0.40f, 240 },     // the white wolf
    { { 1060, 850 }, 190, 720, 15, 50, 0.87f, 0.37f, 820 },    // the black dog
    { { 790, 520 }, 420, 1250, 9, 60, 0.95f, 0.39f, 20 },      // the great wolf
};
struct Run { const Kind* k; float u, gait, ph, pitch, size; V2 off; };
float Way(const Kind& k, float t) { const float u = cl((t - k.from) / k.time); return std::pow(1.0f - u, 1.55f); }     // what is left of the way
float Gather(const Run& r, float late) { return r.gait * (0.5f - 0.5f * std::cos(r.ph + late)); }
// Its back arches when its legs come together and stretches when they fly apart; head and shoulders keep their shape.
V2 Body(V2 p, const Run& r) {
    const V2 o = r.k->mid;
    const float g = Gather(r, 0.0f), k = (p.x - o.x) / r.k->len, a = deg(r.k->bend) * g;
    p = Turn(p, o, a * (sm(0.0f, 1.0f, k) - sm(0.0f, 1.0f, -k)));
    p.x = o.x + (p.x - o.x) * (1.0f - 0.07f * g);
    p = Turn(p, o, r.pitch);
    return { o.x + (p.x - o.x) * r.size + r.off.x, o.y + (p.y - o.y) * r.size + r.off.y };
}
// A leg on its root `o`: as painted when stretched, under the belly when gathered; the paw comes later than the knee.
V2 Leg(V2 p, const Run& r, V2 o, float swing, float late) {
    const float d = std::hypot(p.x - o.x, p.y - o.y);
    return Body(Turn(p, o, deg(swing) * Gather(r, late - 0.0040f * d)), r);
}
V2 Set(V2 p, V2 root, V2 to, float k) { return { to.x + (p.x - root.x) * k, to.y + (p.y - root.y) * k }; }
constexpr V2 kDogHind{ 1165, 870 }, kDogHind2{ 1175, 885 }, kDogFore{ 1010, 900 };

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
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float rise = t - kRise, hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.76f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.76f, out);
    const float burst = sm(-0.20f, 0.05f, rise), blow = rise < -0.08f ? 0.0f : sm(-0.08f, 0.04f, rise) * std::exp(-std::max(rise, 0.0f) * 3.4f), thud = hit < 0.0f ? 0.0f : std::exp(-hit * 6.0f), blast = sm(-0.05f, 0.06f, hit) * std::exp(-after * 1.5f), glad = sm(-0.10f, 0.42f, hit), bask = sm(0.05f, 1.10f, hit);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float wide = sm(0.70f, 1.22f, t);
    p.size = mix(0.40f, 0.48f, sm(0.0f, 0.58f, t)) + 0.36f * sm(-0.20f, 0.08f, rise) + 0.016f * blow - 0.105f * wide  + 0.022f * sm(0.0f, 1.5f, hit) - 0.03f * close;
    p.midx = mix(850.0f, 790.0f, wide); p.midy = mix(600.0f, 558.0f, burst);
    p.ox = bx; p.oy = ds.y * 0.505f;
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- each of the four: how far it still has to run, its stride, its bounce
    Run run[4];
    float land = 0.0f;                                 // what she feels of their coming
    for (int i = 0; i < 4; ++i) {
        const Kind& k = kKind[i];
        const float d0 = 1850.0f - k.head, rest = Way(k, t), u = cl((t - k.from) / k.time), there = sm(0.74f, 1.0f, u), since = std::max(t - k.from - k.time, 0.0f), dip = t < k.from + k.time - 0.05f ? 0.0f : sm(-0.05f, 0.03f, t - k.from - k.time) * std::exp(-since * 6.0f) * std::cos(since * 15.0f);
        Run r;
        r.k = &k; r.u = u; r.gait = mix(1.0f, 0.24f + 0.06f * glad, there);
        r.ph = 2.0f * kPi * d0 * (1.0f - rest) / k.stride + 9.2f * std::min(t, kStrike) + 6.2f * after + i * 1.3f;
        r.size = 1.0f;
        r.pitch = deg(i == 3 ? 3.0f : 5.0f) * r.gait * std::sin(r.ph) - deg(i == 3 ? 1.6f : 3.0f) * dip;
        // they are glad too: a hop each, one after another
        const float hop = std::max(std::sin(kPi * cl((hit - 0.16f - 0.085f * i) / 0.30f)), 0.0f);
        r.off = { d0 * rest, -k.leap * r.gait * (0.5f + 0.5f * std::cos(r.ph)) * (1.0f - 0.6f * there) + k.leap * 0.45f * dip - (i == 3 ? 20.0f : 30.0f) * hop + 26.0f * close };
        r.pitch += deg(i == 3 ? 1.4f : 3.0f) * hop;
        if (i == 0) {                                  // the fox: over the ground, then up to her shoulder in one leap
            const float up = sm(0.38f, 0.98f, u);
            r.off.y += 760.0f * (1.0f - up) - 170.0f * std::sin(kPi * cl((u - 0.38f) / 0.62f));
            r.pitch += deg(24.0f) * std::sin(kPi * cl((u - 0.34f) / 0.62f));
            r.gait *= 1.0f - 0.75f * there;
            r.size = mix(1.22f, 1.0f, up);
        }
        if (i == 1) r.off.y += 60.0f * (1.0f - there);
        land += dip * (i == 3 ? 1.0f : 0.45f);
        run[i] = r;
    }

    Pose q;
    q.t = t;
    {
        q.wind = cl(0.20f + 0.70f * blow + 0.35f * std::abs(land) + 0.55f * blast + 0.22f * glad);
        q.lean = deg(0.7f) * std::sin(t * 2.0f) + deg(0.9f) * land + deg(2.4f) * glad * (0.80f + 0.20f * std::sin(after * 4.2f));
        q.bob = 34.0f * (1.0f - burst) + 6.0f * std::sin(t * 2.6f) * (1.0f - glad) + 13.0f * land - glad * (28.0f + 12.0f * std::sin(after * 6.2f)) + 26.0f * close;
        const float call = sm(-0.02f, 0.05f, rise) * sm(0.42f, 0.20f, rise);
        q.bell = deg(3.0f) * std::sin(t * 5.0f) + deg(8.0f) * std::sin(t * 33.0f) * call - deg(9.0f) * glad + deg(6.0f) * std::sin(t * 30.0f) * glad * (std::exp(-after * 3.0f) + std::exp(-std::pow((after - 0.80f) / 0.16f, 2.0f)));
        // the head is only ever seen as it is painted, or that mirrored: it changes in one frame, at the lowest point of the nod
        const float past = std::max(t - kTurn, 0.0f);
        q.face = t < kTurn ? -1.0f : 1.0f;
        q.nod = t < kTurn ? sm(-0.140f, -0.004f, t - kTurn) : 1.0f - sm(0.004f, 0.215f, t - kTurn);
        q.swing = 4.0f * q.wind * std::sin(t * 5.4f) + (t < kTurn ? 0.0f : 11.0f * sm(0.0f, 0.07f, past) * std::exp(-past * 5.0f) * std::cos(past * 13.0f - 0.9f));
        q.lean += deg(1.6f) * sm(0.10f, 0.30f, rise) * (1.0f - sm(-0.10f, 0.12f, t - kTurn));        // toward them
        const float s = 2.0f * blow * blow + 5.0f * thud * thud;
        q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) };
        for (Run& r : run) { r.off.x += q.shake.x; r.off.y += q.shake.y; }
    }

    dl->PushTexture(pic);
    const float dim = 0.94f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;

    const float come = sm(0.66f, 1.30f, t);            // their light, before them
    // ---- the dusk; it grows warm when they are all there
    const float warm = (0.12f * sm(0.05f, 0.6f, t) + 0.17f * burst + 0.06f * blow + 0.12f * come + 0.28f * glad + 0.16f * bask) * live;
    Air(p, pRound, { 830, 480 }, 1300, 900, mix({ 0.36f, 0.19f, 0.10f }, { 0.84f, 0.47f, 0.18f }, glad), 1.35f * cl(warm));
    Air(p, pMist0, { 260, 330 }, 1150, 520, { 0.40f, 0.19f, 0.10f }, 0.80f * cl(warm), 0.10f);
    Air(p, pMist1, { 1400, 420 }, 1150, 560, { 0.50f, 0.28f, 0.13f }, 0.80f * cl(warm), -0.12f, -1.0f);
    p.sprite(pRays, { 800, 420 }, 1300, 1300, 0.07f * t, { 1.0f, 0.66f, 0.34f }, (0.16f * glad + 0.14f * bask) * live);
    Air(p, pRound, { right - 60.0f, 620 }, 900, 760, { 0.92f, 0.50f, 0.20f }, 0.62f * come * (1.0f - 0.7f * glad) * live);
    Haze(p, 5, 8, t * 0.9f, left + 200, right - 160, 1000, top + 160, 700, 220, 3.0f, { 0.19f, 0.09f, 0.045f }, { 0.40f, 0.24f, 0.13f }, 0.85f * cl(warm), 240.0f * blow + 260.0f * blast, true);

    // mist that streams back past them: slowly while she is alone, fast once they run together
    const float x_ = std::max(t - 0.70f, 0.0f), gone = 420.0f * t + 1050.0f * x_ * x_ / (x_ + 0.40f);
    const auto rush = [&](int seed, int count, float y0, float y1, float wd, float tall, float speed, float alpha, Tint a, Tint b) {
        const float x0 = left - wd, span = right - left + 2.0f * wd;
        for (int i = 0; i < count; ++i) {
            const float ph = gone * speed / span * mix(0.8f, 1.25f, rnd(seed, i)) + (i + 0.6f * rnd(seed + 1, i)) / count, f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i, id = pMist0 + (n + i) % 3;
            const float k = rnd(seed + 2, n), w = wd * mix(0.7f, 1.2f, rnd(seed + 3, n)), h = tall * mix(0.7f, 1.2f, k);
            const V2 o{ x0 + span * f, mix(y0, y1, rnd(seed + 4, n)) - 40.0f * std::sin(kPi * f) };
            const float* m = kPart[id];
            p.part(id, 7, 4, mix(a, b, k), alpha, [&](V2& v, float& e, Tint&) {
                const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
                v = { o.x + x * w, o.y + y * h + 0.14f * h * std::sin(t * 1.6f + x * 2.6f + i * 1.9f) };
                e = p.inside(v, false);
            });
        }
    };
    const float glow = 0.36f + 0.14f * burst + 0.20f * come + 0.22f * blast + 0.26f * glad;
    const Tint da{ 0.36f * glow, 0.20f * glow, 0.115f * glow }, db{ 0.72f * glow, 0.50f * glow, 0.32f * glow };
    // the aura: wisps that stand up out of the mist behind them
    const auto aura = [&](int seed, int count, float y0, float up, float wd, float alpha, Tint a, Tint b) {
        for (int i = 0; i < count; ++i) {
            const float life = mix(0.9f, 1.4f, rnd(seed, i)), ph = t / life + rnd(seed + 1, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 37 + i, id = pWisp0 + (n & 1);
            const float *m = kPart[id], k = rnd(seed + 2, n), side = ((i + rnd(seed + 3, n)) / count) * 2.0f - 1.0f, w = mix(130.0f, 220.0f, rnd(seed + 4, n)) * (0.7f + 0.5f * f), h = mix(220.0f, 360.0f, rnd(seed + 5, n)) * (0.6f + 0.6f * f);
            const V2 o{ 815.0f + side * wd + side * 170.0f * blast + 90.0f * f * wide, y0 - up * f };
            p.part(id, 5, 7, mix(a, b, k), alpha * live * std::pow(std::sin(kPi * f), 1.1f), [&](V2& v, float& e, Tint&) {
                const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * (k < 0.5f ? 1.0f : -1.0f), y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
                v = { o.x + x * w - 0.35f * w * y * wide + 0.28f * w * std::sin(t * 2.4f + y * 2.6f + i), o.y + y * h };
                e = p.inside(v, true);
            });
        }
    };
    aura(21, 14, 980.0f, 620.0f, 760.0f, 0.92f * (0.22f * burst + 0.78f * glad), { 0.72f, 0.42f, 0.20f }, { 1.0f, 0.84f, 0.60f });
    aura(27, 7, 900.0f, 620.0f, 420.0f, 0.66f * (0.35f * burst + 0.65f * glad), { 0.80f, 0.55f, 0.30f }, { 0.50f, 0.86f, 0.78f });
    rush(11, 6, ground - 190, ground - 330, 620, 150, 0.75f, 0.55f * sm(0.05f, 0.4f, t) * live, da, db);

    // ---- what light falls on them
    const float seen = 0.030f + 0.035f * sm(0.1f, 0.7f, t) + 0.050f * sm(-0.18f, 0.06f, rise) + 0.46f * sm(0.84f, kStrike, t) + 0.48f * glad, him = 1.0f - sm(0.52f, 0.84f, out);
    const V2 bells = Girl(kBells, q);
    const float ring = (0.34f * sm(-0.04f, 0.05f, rise) * sm(0.80f, 0.25f, rise) + 0.08f * burst + 0.40f * glad + 0.35f * glad * (std::exp(-after * 3.0f) + std::exp(-std::pow((after - 0.80f) / 0.22f, 2.0f)))) * live;
    const auto shade = [&](V2 at, Tint& c, float far_) {
        const float d = std::hypot(at.x - bells.x, at.y - bells.y), e = 0.20f * ring * std::exp(-d / 260.0f) + 0.16f * glad * sm(1000.0f, 200.0f, at.y);
        const float k = (seen + 0.22f * come * (1.0f - glad) * sm(780.0f, 1500.0f, at.x)) * far_ * (1.0f - 0.22f * sm(760.0f, 1120.0f, at.y));
        c = { cl((k * 1.04f + 1.0f * e) * live), cl((k * 0.98f + 0.74f * e) * live), cl((k * 0.94f + 0.46f * e) * live) };
    };
    const auto put = [&](int id, int nx, int ny, float alpha, float far_, auto&& move) { if (alpha > 0.0f) p.part(id, nx, ny, kWhite, alpha, [&](V2& o, float& e, Tint& c) { o = move(o); shade(o, c, far_); e = p.inside(o, false); }); };
    // what their feet throw up: it stays where they were and drifts off behind
    const auto kick = [&](int i, float y, float big, float alpha) {
        const Kind& k = kKind[i];
        for (int j = 0; j < 11; ++j) {
            const float born = k.from + k.time * (0.10f + 0.95f * j / 10.0f), age = t - born;
            if (age < 0.0f || age > 0.75f || (i == 0 && j > 4)) continue;
            const float f = age / 0.75f, x = k.mid.x + (1850.0f - k.head) * Way(k, born) + (rnd(70 + i, j) - 0.3f) * k.len + 340.0f * f * (0.5f + rnd(74 + i, j)), r = big * (0.55f + 1.1f * std::sqrt(f)) * mix(0.8f, 1.25f, rnd(78 + i, j));
            const V2 o{ x, y - (70.0f + 90.0f * rnd(82 + i, j)) * std::sqrt(f) };
            p.sprite(pSmoke0 + (j & 1), o, r * 1.25f, r * 0.85f, 0.7f * j + 0.9f * f, mix({ 0.52f, 0.33f, 0.20f }, { 0.86f, 0.68f, 0.48f }, rnd(86 + i, j)), alpha * sm(0.0f, 0.06f, age) * std::pow(1.0f - f, 1.3f) * p.inside(o, false) * live);
        }
    };

    // ---- the great wolf, behind all of them; its tail streams after it and comes to ride high
    const Run &fox = run[0], &pale = run[1], &dog = run[2], &wolf = run[3];
    if (wolf.u > 0.0f) {
        const float fly = 1.0f - sm(0.70f, 1.0f, wolf.u), w0 = 0.7f + 0.5f * q.wind;
        static constexpr V2 kRest[7] = { { 1040, 545 }, { 1120, 415 }, { 1205, 285 }, { 1310, 205 }, { 1420, 215 }, { 1470, 330 }, { 1425, 470 } };
        static constexpr V2 kOut[7] = { { 1040, 520 }, { 1170, 465 }, { 1320, 430 }, { 1490, 430 }, { 1660, 460 }, { 1830, 500 }, { 1990, 560 } };
        V2 c[7], v[34];
        for (int i = 0; i < 7; ++i) {
            const float k = i / 6.0f, w = w0 * k;
            c[i] = Body({ mix(kRest[i].x, kOut[i].x, fly) + w * 30.0f * std::sin(t * 4.2f - k * 4.0f), mix(kRest[i].y, kOut[i].y, fly) + w * 48.0f * std::sin(t * 4.8f - k * 4.6f + 1.0f) }, wolf);
        }
        for (int i = 0; i < 34; ++i) v[i] = Along(c, 7, i / 33.0f);
        Strip(p, pTail, v, 34, him, [&](float k, float& w, float& e) { w = 265.0f * mix(0.52f, 1.0f, sm(0.0f, 0.42f, k)); Tint s; shade(Along(c, 7, k), s, mix(0.76f, 1.0f, k)); e = 1.0f; return s; }, false);
        put(pFore2, 8, 12, him, 0.74f, [&](V2 o) { return Leg(o, wolf, { 400, 640 }, -40.0f, 0.7f); });
        put(pHind2, 14, 10, him, 0.82f, [&](V2 o) { return Leg(o, wolf, { 1040, 620 }, 42.0f, 0.6f); });
        put(pHind1, 16, 8, him, 0.92f, [&](V2 o) { return Leg(o, wolf, { 1040, 560 }, 46.0f, 0.0f); });
        put(pWolf, 36, 26, him, 1.0f, [&](V2 o) {
            const V2 at = o;
            const float w = 0.6f + 0.7f * q.wind, s = wolf.ph;                                        // the tassels at its rope
            o = Turn(o, { 140, 488 }, deg(10.0f) * w * std::sin(s - 1.0f) * sm(490.0f, 540.0f, at.y) * sm(172.0f, 150.0f, at.x) * sm(660.0f, 630.0f, at.y));
            o = Turn(o, { 222, 448 }, deg(7.0f) * w * std::sin(s - 1.5f) * sm(455.0f, 510.0f, at.y) * sm(232.0f, 212.0f, at.x) * sm(160.0f, 176.0f, at.x) * sm(640.0f, 615.0f, at.y));
            return Body(o, wolf);
        });
        put(pWolfF1, 16, 10, him, 1.0f, [&](V2 o) { return Leg(o, wolf, { 470, 615 }, -34.0f, 0.0f); });
        const float stare = (0.50f + 0.30f * fly) * live * him;
        for (const V2& e : { V2{ 87, 217 }, V2{ 122, 208 } }) {
            const V2 o = Body(e, wolf);
            const float in = p.inside(o, false);
            p.sprite(pRound, o, 58, 34, -0.2f, kGlow, 0.40f * stare * in);
            p.sprite(pRound, o, 13, 7, -0.2f, { 0.80f, 1.0f, 0.95f }, 0.65f * stare * in);
        }
        kick(3, 1060.0f, 270.0f, 0.85f);
    }

    // ---- the white wolf: past behind her
    if (pale.u > 0.0f) {
        const float legs = him * (1.0f - sm(0.93f, 1.0f, pale.u));                                    // her skirt covers its hind legs then
        put(pWhiteH2, 8, 9, legs, 0.84f, [&](V2 o) { return Leg(Set(o, kDogHind2, { 585, 835 }, 1.4f), pale, { 585, 835 }, 58.0f, 0.7f); });
        put(pWhiteH1, 10, 6, legs, 0.94f, [&](V2 o) { return Leg(Set(o, kDogHind, { 590, 820 }, 1.4f), pale, { 590, 820 }, 72.0f, 0.0f); });
        put(pWhiteF2, 6, 9, him, 0.92f, [&](V2 o) { return Leg(o, pale, { 315, 950 }, -46.0f, 0.7f); });
        put(pWhiteF1, 6, 10, him, 1.0f, [&](V2 o) { return Leg(o, pale, { 340, 950 }, -52.0f, 0.0f); });
        p.part(pWhite, 24, 20, kWhite, him, [&](V2& o, float& e, Tint& c) {
            const float under = 1.0f - sm(838.0f, 872.0f, o.y) * sm(470.0f, 520.0f, o.x) * sm(0.93f, 1.0f, pale.u);          // nothing of its haunch hangs out below her skirt
            o = Turn(o, { 540, 780 }, deg(7.0f) * std::sin(pale.ph - 0.8f) * sm(560.0f, 640.0f, o.x) * sm(780.0f, 740.0f, o.y));
            o = Body(o, pale); shade(o, c, 1.0f); e = under * p.inside(o, false);
        });
        kick(1, 1070.0f, 185.0f, 0.85f);
    }

    // ---- the fox, up from behind her
    const auto flower = [&] { put(pFlower, 1, 1, him * sm(0.90f, 1.0f, fox.u), 1.0f, [&](V2 o) { return Body(o, fox); }); };
    if (fox.u > 0.0f) {
        const float legs = him * (1.0f - sm(0.80f, 0.97f, fox.u));
        for (int j = 0; j < 2; ++j) put(pFoxL1, 8, 5, legs, 0.80f + 0.16f * j, [&](V2 o) { return Leg(Set(o, kDogHind, { 850.0f - 10.0f * j, 198 }, 0.95f), fox, { 850.0f - 10.0f * j, 198 }, 74.0f, 0.8f - 0.8f * j); });
        for (int j = 0; j < 2; ++j) put(pFoxL2, 6, 9, legs, 0.80f + 0.16f * j, [&](V2 o) { return Leg(Set(o, kDogFore, { 665.0f + 12.0f * j, 200 }, 0.90f), fox, { 665.0f + 12.0f * j, 200 }, -62.0f, 0.8f - 0.8f * j); });
        put(pFox, 24, 9, him, 1.0f, [&](V2 o) {
            const float brush = sm(890.0f, 1120.0f, o.x);
            o.y += brush * (0.5f + 0.7f * q.wind) * (9.0f + 8.0f * glad) * std::sin(t * 4.4f - o.x * 0.014f);
            return Body(o, fox);
        });
        kick(0, 1045.0f, 130.0f, 0.80f);
    }

    // she: dark against the dusk with a line of light along her edges, until it is golden
    const float line = (0.10f * sm(0.1f, 0.5f, t) + 0.34f * burst + 0.40f * come) * (1.0f - 0.80f * glad) * him * live;
    const auto edge = [&](int id, int nx, int ny, float a, auto&& move) { if (a > 0.0f) p.part(id, nx, ny, { 1.0f, 0.68f, 0.38f }, a, [&](V2& o, float& e, Tint&) { o = move(o); e = p.inside(o, false) * mix(0.45f, 1.0f, sm(640.0f, 900.0f, o.x)); }); };
    put(pFoot, 6, 8, him, 0.96f, [&](V2 o) { return Foot(o, q); });
    put(pGirl, 32, 34, him, 1.04f, [&](V2 o) { return Girl(o, q); });
    edge(pRim, 32, 34, line, [&](V2 o) { return Girl(o, q); });
    put(pHead, 14, 16, him, 1.04f, [&](V2 o) { return Head(o, q); });
    {
        const float blink = sm(-0.095f, -0.050f, t - kTurn) * sm(0.105f, 0.060f, t - kTurn) + sm(0.64f, 0.675f, after) * sm(1.10f, 1.065f, after);                      // open or shut, never half seen through; again when she is glad
        put(pLids, 4, 3, blink > 0.5f ? him : 0.0f, 1.04f, [&](V2 o) { return Head(o, q); });
    }
    edge(pRimh, 14, 16, 1.15f * line, [&](V2 o) { return Head(o, q); });
    flower();

    // ---- the black dog, before her
    if (dog.u > 0.0f) {
        put(pDogH2, 6, 9, him, 0.84f, [&](V2 o) { return Leg(o, dog, kDogHind2, 40.0f, 0.7f); });
        put(pDogH1, 10, 6, him, 0.95f, [&](V2 o) { return Leg(o, dog, kDogHind, 74.0f, 0.0f); });
        put(pDogF2, 8, 6, him, 0.90f, [&](V2 o) { return Leg(o, dog, { 985, 920 }, -66.0f, 0.7f); });
        put(pDogF1, 6, 10, him, 1.0f, [&](V2 o) { return Leg(o, dog, kDogFore, -38.0f, 0.0f); });
        put(pDog, 24, 14, him, 1.0f, [&](V2 o) {
            o = Turn(o, { 1190, 790 }, deg(8.0f + 7.0f * glad) * std::sin(t * 11.0f - o.x * 0.004f) * sm(1190.0f, 1330.0f, o.x) * sm(830.0f, 800.0f, o.y));
            return Body(o, dog);
        });
        kick(2, 1060.0f, 185.0f, 0.85f);
    }

    // ---- warm light when they are all there, sparks, the mist of the road
    Sparks(p, 90, 34, t, { 820, 820 }, 900, 620, 420, kEmber, kHot, sm(-0.05f, 0.2f, rise) * (0.30f + 0.4f * blast + 0.40f * glad) * live);
    // it lies deepest at the left, over the great wolf's far paw
    for (int i = 0; i < 3; ++i) p.sprite(pMist0 + i, { 90.0f + 130.0f * i + wolf.off.x, 1062.0f + 18.0f * i + 20.0f * std::sin(t * 1.5f + i * 2.0f) }, 330, 125, 0.06f * std::sin(t + i), mix(da, db, 0.35f + 0.2f * i), 0.80f * sm(0.5f, 1.0f, wolf.u) * him);
    rush(31, 9, ground + 10, ground - 140, 640, 150, 1.0f, 0.84f * sm(0.0f, 0.3f, t) * live, da, db);
    rush(51, 4, ground + 60, ground - 40, 760, 150, 1.4f, 0.58f * burst * live, da, db);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 160, right - 160, ground - 80, top + 180, 760, 300, 1.6f, { 0.11f, 0.055f, 0.028f }, { 0.22f, 0.125f, 0.065f }, 0.74f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::yosai
