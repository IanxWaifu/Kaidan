// ui/signature_tennohinojoo.cpp: Kijin, Tennohinojoo. Far off in the ember dusk a thin edge of light stands on a dark
// disc, and before it someone with antlers and a long blade. Then she is near, great and still, and a wind of her own power
// streams through her hair, ribbons and robes. Masses of her power roll up about her like heavy silk, dark crimson with a
// burning hem; the light creeps over the moon and runs down the steel. She lifts the sword and sets it down with all its
// weight: the moon stands full in its fire, everything on her flies up, a wave of light runs out over the ground with
// petals of fire in it. She holds, proud, in the storm, until
// the mist closes; the edge of the disc and the blade go last.
#include "signature_tennohinojoo.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::tennohinojoo {
namespace {
using namespace pen;
#include "tennohinojoo_parts.inc"

constexpr float kRise = 0.94f;                         // she is near
constexpr float kStrike = 1.90f;                       // she sets the sword down
constexpr float kLeave = 2.84f;                        // the mist closes
constexpr V2 kHip{ 760, 1250 }, kWrist{ 958, 610 }, kLeftHair{ 610, 600 }, kRightHair{ 860, 380 }, kDisc{ 752, 600 };
constexpr Tint kWhite{ 1, 1, 1 }, kEmber{ 1.0f, 0.40f, 0.12f }, kHot{ 1.0f, 0.94f, 0.80f }, kSteel{ 0.74f, 0.88f, 1.0f }, kDusk{ 0.30f, 0.11f, 0.045f }, kRed{ 0.86f, 0.17f, 0.10f }, kVoid{ 0.026f, 0.012f, 0.010f };

struct Pose {
    float t = 0, lean = 0, bob = 0, wind = 0, arm = 0, up = 0;
    V2 shake{};
};
// She leans about her hips, all in one; only cloth and ribbons at the sides and below ride the wind.
V2 Her(V2 p, const Pose& q) {
    const V2 at = p;
    const float l = sm(430.0f, 250.0f, at.x) * sm(1420.0f, 1580.0f, at.y) * sm(1900.0f, 1780.0f, at.y), r = sm(880.0f, 1000.0f, at.x) * sm(1420.0f, 1620.0f, at.y), e = sm(960.0f, 1150.0f, at.x) * sm(1060.0f, 1140.0f, at.y), w = 0.45f + 0.75f * q.wind;
    // the pale sashes at the left, the ribbons at the right
    const float ls = 1.0f - at.x / 560.0f, rs = (at.x - 900.0f) / 360.0f;
    p.y += w * (30.0f * l * std::sin(q.t * 4.4f - ls * 3.4f) + 11.0f * l * std::sin(q.t * 7.3f - ls * 6.0f) + 26.0f * e * std::sin(q.t * 4.8f - rs * 3.2f) + 9.0f * e * std::sin(q.t * 7.9f - rs * 6.0f)) - (46.0f * q.wind + 74.0f * q.up) * l - (30.0f * q.wind + 58.0f * q.up) * e;
    p.x += w * (8.0f * l * std::sin(q.t * 3.6f + at.y * 0.01f) + 17.0f * r * std::sin(q.t * 3.9f - at.y * 0.0072f)) + q.wind * (26.0f * r - 30.0f * l + 26.0f * e);
    // her red robe billows
    const float robe = sm(250.0f, 60.0f, at.x) * sm(1010.0f, 1160.0f, at.y) * sm(1660.0f, 1540.0f, at.y);
    p.x += robe * (-34.0f * q.wind - 26.0f * q.up + w * (13.0f * std::sin(q.t * 4.0f - at.y * 0.0085f) + 6.0f * std::sin(q.t * 6.9f - at.y * 0.017f)));
    p.y += robe * w * 6.0f * std::sin(q.t * 3.3f + at.y * 0.006f);
    // the hair before her left shoulder
    const float lock = sm(600.0f, 440.0f, at.x) * sm(440.0f, 520.0f, at.y) * sm(760.0f, 700.0f, at.y);
    p.y += lock * (w * 13.0f * std::sin(q.t * 4.6f + at.x * 0.016f) - 12.0f * q.wind);
    // the dark tie at her waist
    const float tie = sm(790.0f, 830.0f, at.y) * sm(1010.0f, 960.0f, at.y) * sm(770.0f, 800.0f, at.x) * sm(870.0f, 835.0f, at.x);
    p.x += tie * w * 7.0f * std::sin(q.t * 5.0f - at.y * 0.012f);
    // the pale girl's long hair, before her
    const float g = sm(700.0f, 900.0f, at.x) * sm(1130.0f, 1180.0f, at.y) * sm(1290.0f, 1230.0f, at.y) * sm(1010.0f, 960.0f, at.x);
    p.y += w * 13.0f * g * std::sin(q.t * 4.0f - at.x * 0.012f);
    p = Turn(p, kHip, q.lean * sm(2050.0f, 1250.0f, at.y));
    return { p.x + q.shake.x, p.y + q.bob * sm(2150.0f, 1500.0f, at.y) + q.shake.y };
}
// Hair and ribbons behind her: they stay with her head at their roots, and waves run out along them.
V2 Fly(V2 p, const Pose& q) {
    const bool left = p.x < 720.0f;
    const V2 o = left ? kLeftHair : kRightHair, root = Her(o, q);
    const float d = std::hypot(p.x - o.x, p.y - o.y), f = sm(60.0f, 520.0f, d), w = 0.5f + 0.8f * q.wind, way = left ? 1.0f : -1.0f;
    p = Turn(p, o, q.lean + f * (w * (deg(7.5f) * std::sin(q.t * 4.0f - d * 0.0085f + (left ? 0.0f : 1.7f)) + deg(3.2f) * std::sin(q.t * 6.9f - d * 0.018f)) + way * deg(13.0f) * (q.wind - 0.25f)));
    const float k = 1.0f + 0.16f * f * (q.wind - 0.3f);
    return { root.x + (p.x - o.x) * k, root.y + (p.y - o.y) * k };
}
// Her fist with the sword: it turns about the wrist, heavily.
V2 Sword(V2 p, const Pose& q) {
    const V2 o = Her(kWrist, q);
    p = Turn(p, kWrist, q.arm + q.lean);
    return { o.x + p.x - kWrist.x, o.y + p.y - kWrist.y };
}

// A band laid round a middle: its x goes round `reps` times, its picture's foot lies at `r`, its head `high` further out.
template <class F> void Round(const Pen& p, int id, V2 mid, float r, float high, float flat, float spin, int reps, Tint c, float alpha, F&& seen) {
    const float* m = kPart[id];
    for (int j = 0; j < reps && alpha > 0.004f; ++j) p.part(id, 72 / reps, 3, c, alpha, [&](V2& v, float& e, Tint&) {
        const float x = (v.x - m[4]) / (m[2] * m[6]), y = 1.0f - (v.y - m[5]) / (m[3] * m[6]), a = spin + 2.0f * kPi * (x + j) / reps, d = r + high * y;
        v = { mid.x + std::cos(a) * d, mid.y + std::sin(a) * d * flat };
        e = seen(a, y) * p.inside(v, false);
    });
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
    const float burst = sm(-0.20f, 0.05f, rise), blow = rise < -0.08f ? 0.0f : sm(-0.08f, 0.04f, rise) * std::exp(-std::max(rise, 0.0f) * 3.0f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 4.4f), blast = sm(-0.03f, 0.07f, hit) * std::exp(-after * 1.3f);
    const float lift = sm(0.24f, 0.80f, rise), down = sm(-0.09f, 0.02f, hit), draw = lift * (1.0f - down), thrown = sm(-0.02f, 0.12f, hit) * std::exp(-after * 2.2f), might = 0.22f * burst + 0.38f * lift + 0.40f * sm(-0.04f, 0.12f, hit);

    Pose q;
    q.t = t; q.up = thrown;
    {
        const float ring = std::exp(-after * 6.0f) * std::sin(after * 19.0f);
        q.wind = cl(0.16f + 0.66f * blow + 0.40f * lift + 0.30f * sm(-0.03f, 0.10f, hit) + 0.42f * blast);
        q.lean = deg(-1.6f) * (1.0f - burst) - deg(1.1f) * draw + deg(0.5f) * ring + deg(0.4f) * std::sin(t * 1.5f);
        q.bob = 46.0f * (1.0f - burst) + 5.0f * std::sin(t * 2.2f) - 52.0f * draw + 14.0f * ring + 26.0f * close;
        q.arm = deg(-5.0f) * (1.0f - burst) + deg(12.0f) * draw - deg(1.6f) * ring + deg(0.5f) * std::sin(t * 2.0f);
        const float s = 3.0f * blow * blow + 10.0f * flash * flash + 1.2f * draw * draw;
        q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.270f, 0.335f, sm(0.0f, 0.85f, t)) + 0.228f * sm(-0.20f, 0.08f, rise) + 0.010f * blow + 0.016f * lift + 0.030f * flash + 0.018f * sm(0.0f, 0.9f, hit) - 0.02f * close;
    p.midx = mix(735.0f, 744.0f, burst); p.midy = mix(1000.0f, 866.0f, burst) - 26.0f * draw;
    p.ox = bx; p.oy = ds.y * 0.505f;
    dl->PushTexture(pic);
    const float dim = 0.94f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);
    const V2 disc{ kDisc.x + 0.35f * q.shake.x, kDisc.y + 150.0f * (1.0f - burst) + 40.0f * (1.0f - lift) + 0.35f * q.shake.y };
    // a point of the blade: -1 at its gold end, 1 at its tip
    const auto tip = [&](float k) { return Sword(k < 0.0f ? V2{ mix(925.0f, 806.0f, -k), mix(450.0f, 70.0f, -k) } : V2{ mix(1000.0f, 1335.0f, k) - 45.0f * std::sin(kPi * k), mix(660.0f, 1540.0f, k) }, q); };
    const float held = cl(0.40f * sm(0.05f, 0.35f, t) * (0.85f + 0.15f * std::sin(t * 5.0f)) + 0.12f * burst + 0.36f * lift + 0.50f * flash) * (1.0f - 0.95f * sm(0.45f, 0.95f, out));

    // ---- the air
    const float warm = (0.09f * sm(0.05f, 0.6f, t) + 0.26f * burst + 0.14f * blow - 0.12f * draw + 0.32f * sm(-0.03f, 0.10f, hit) + 0.30f * flash) * live;
    Air(p, pRound, disc, 1650, 1350, { 0.34f, 0.045f, 0.055f }, cl(1.4f * warm));
    Air(p, pCloud0, { 60, 560 }, 1400, 950, { 0.62f, 0.34f, 0.40f }, cl(1.0f * warm), 0.06f * t);
    Air(p, pCloud0, { 1460, 640 }, 1400, 950, { 0.56f, 0.32f, 0.44f }, cl(1.0f * warm), -0.05f * t + 0.5f, -1.0f);
    Air(p, pCloud1, { 740, 1500 }, 1500, 700, { 0.40f, 0.30f, 0.66f }, cl(0.9f * warm), 0.04f * std::sin(t));
    p.sprite(pRays, disc, 1900, 1900, 0.05f * t, { 1.0f, 0.36f, 0.22f }, (0.10f * lift * (1.0f - down) + 0.20f * sm(-0.02f, 0.10f, hit) + 0.26f * flash) * live);

    // ---- the disc: a thin edge of light first, that creeps across it until it is full
    {
        const float full = 0.07f + 0.07f * burst + 0.26f * lift + 0.60f * sm(-0.06f, 0.16f, hit), r = 640.0f + 34.0f * flash, turn = deg(-128.0f) + 0.10f * t, bright = (0.42f * sm(0.05f, 0.45f, t) + 0.30f * burst + 0.16f * sm(0.0f, 0.1f, hit) + 0.24f * flash) * (1.0f - sm(0.55f, 0.95f, out));
        const float* m = kPart[pDisc];
        p.part(pDisc, 40, 40, kWhite, sm(0.0f, 0.35f, t) * (1.0f - sm(0.60f, 0.98f, out)), [&](V2& v, float& e, Tint& c) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f, d = std::hypot(x, y);
            const float ax = x * std::cos(turn) + y * std::sin(turn), ay = -x * std::sin(turn) + y * std::cos(turn), rim = std::sqrt(std::max(1.0f - ay * ay, 0.0f));
            const float at = rim * (1.0f - 2.0f * full), lit = sm(at - 0.05f - 0.10f * full, at + 0.06f + 0.10f * full, ax), edge = sm(0.86f, 1.0f, d);
            const float k = cl(1.25f * bright * (0.92f + 0.60f * edge));
            c = mix({ 0.17f, 0.10f, 0.22f }, { k, 0.94f * k, 0.90f * k }, lit);
            v = { disc.x + x * r, disc.y + y * r };
            e = p.inside(v, false);
        });
        // clouds of red light that drift over it
        for (int i = 0; i < 7; ++i) {
            const float ph = t * 0.16f + i / 7.0f, f = ph - std::floor(ph), y0 = (rnd(101, i) * 2.0f - 1.0f) * 0.78f * r, way = i & 1 ? 1.0f : -1.0f;
            const V2 o{ disc.x + way * (f * 2.0f - 1.0f) * 1.25f * r, disc.y + y0 + 26.0f * std::sin(t * 0.9f + i * 2.0f) };
            const float* c = kPart[pMist0 + i % 3];
            const float wide = 480.0f, tall = 125.0f, on = std::sin(kPi * f) * (0.30f * burst + 0.35f * lift + 0.55f * sm(-0.04f, 0.14f, hit));
            p.part(pMist0 + i % 3, 12, 6, i % 3 != 1 ? Tint{ 0.10f, 0.012f, 0.035f } : Tint{ 0.86f, 0.26f, 0.16f }, (i % 3 != 1 ? 0.50f : 0.36f) * on * (1.0f - sm(0.5f, 0.9f, out)), [&](V2& v, float& e, Tint&) {
                const float x = (v.x - c[4]) / (c[2] * c[6]) * 2.0f - 1.0f, y = (v.y - c[5]) / (c[3] * c[6]) * 2.0f - 1.0f;
                v = { o.x + x * wide, o.y + y * tall + 0.25f * tall * std::sin(t * 1.4f + x * 3.0f + i) };
                e = sm(0.97f, 0.80f, std::hypot(v.x - disc.x, v.y - disc.y) / r) * p.inside(v, false);
            });
        }
        const float fire = (0.04f * burst + 0.22f * lift * full + 0.32f * sm(-0.05f, 0.08f, hit) + 0.55f * flash) * (1.0f - sm(0.55f, 0.95f, out)) * (0.93f + 0.07f * std::sin(t * 7.0f));
        // its fire: tongues that run outward round it, only where it is lit
        for (int w = 0; w < 3; ++w) {
            const float high = (w == 0 ? 120.0f : w == 1 ? 210.0f : 330.0f) * (0.55f + 0.45f * lift + 0.45f * sm(-0.03f, 0.10f, hit) + 0.55f * flash), spin = (w & 1 ? -0.16f : 0.22f) * t + 1.3f * w;
            const Tint ink = w == 0 ? Tint{ 1.0f, 0.92f, 0.80f } : w == 1 ? Tint{ 1.0f, 0.52f, 0.36f } : Tint{ 0.62f, 0.16f, 0.24f };
            Round(p, pCorona, disc, r * 0.992f, high, 1.0f, spin, w == 0 ? 3 : 2, ink, cl((w == 0 ? 0.95f : 0.70f) * (0.20f * burst + 0.50f * lift + 0.62f * sm(-0.05f, 0.08f, hit)) + 0.3f * fire) * (1.0f - sm(0.55f, 0.95f, out)), [&](float a, float) {
                const float ax = std::cos(a - turn), rim = std::abs(std::sin(a - turn)), at = std::sqrt(std::max(1.0f - rim * rim, 0.0f)) * (1.0f - 2.0f * full);
                return sm(at - 0.10f, at + 0.30f, ax + 0.05f * full);
            });
        }
        p.sprite(pRound, { disc.x + std::cos(turn) * r * 0.96f, disc.y + std::sin(turn) * r * 0.96f }, 420, 420, 0, { 1.0f, 0.46f, 0.24f }, 0.34f * bright);
        p.sprite(pRound, disc, 1050, 1050, 0, { 0.95f, 0.24f, 0.12f }, (0.26f * flash + 0.10f * sm(-0.04f, 0.1f, hit)) * live);
    }
    Haze(p, 5, 8, t * 0.9f, left + 250, right - 150, 1500, top + 350, 760, 210, 2.8f, { 0.15f, 0.025f, 0.04f }, { 0.30f, 0.09f, 0.16f }, cl(1.1f * warm), 300.0f * blow + 420.0f * blast, true);

    // ---- mist that goes up round her: streams of it on a wide screw, behind her and before her
    const auto streams = [&](bool front) {
        const float on = (0.10f * burst + 0.50f * lift + 0.40f * sm(-0.03f, 0.10f, hit)) * live;
        if (on <= 0.01f) return;
        for (int i = 0; i < 9; ++i) {
            const float ph = t / 1.25f + i / 9.0f, f = ph - std::floor(ph), way = i & 1 ? 1.0f : -1.0f, r0 = mix(560.0f, 760.0f, rnd(61, i)) * (1.0f + 0.30f * blast), start = i * 2.1f + way * (t * 2.6f + 1.4f * sm(-0.05f, 0.5f, hit));
            const Tint a = mix({ 0.34f, 0.22f, 0.62f }, { 0.80f, 0.12f, 0.12f }, i % 3 == 0 ? 0.20f : 0.92f);        // red as the moon, or violet as her shadow
            const float* m = kPart[pStream];
            // each is a band that stands upright on its screw, so that it cannot fold where it turns
            p.part(pStream, 30, 3, a, 0.62f * on * std::sin(kPi * f), [&](V2& v, float& e, Tint& c) {
                const float k = (v.x - m[4]) / (m[2] * m[6]), y = (v.y - m[5]) / (m[3] * m[6]) - 0.5f, u = start + way * k * 2.5f, h = f * 1.05f + k * 0.42f - 0.30f, r = r0 * (0.80f + 0.38f * h), s = std::sin(u), near_ = 1500.0f / (1500.0f - 420.0f * s);
                v = { 750.0f + std::cos(u) * r * near_ + 60.0f * y * way, 1000.0f + (780.0f - 1500.0f * h) * near_ + 70.0f * s + y * (400.0f + 90.0f * s) * (1.0f + 0.3f * blast) };
                const float l = 0.80f + 0.22f * s + 0.35f * flash;
                e = (front ? sm(-0.05f, 0.30f, s) * sm(620.0f, 1000.0f, v.y) : sm(0.10f, -0.25f, s)) * sm(0.965f, 0.70f, std::abs(std::cos(u))) * p.inside(v, true);      // nothing goes across her face
                c = { a.r * l, a.g * l, a.b * l };
            });
        }
    };
    // veils of it that climb from the ground in great slow swathes, one behind another; they leave the disc and her face free
    const auto veils = [&](int seed, int count, float y0, float wide, float tall, float spread, float life, float alpha, Tint a, Tint b, bool front) {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + (float)i / count + 0.10f * rnd(seed, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 17 + i;
            const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), side = (((i * 5) % count + rnd(seed + 3, n)) / count) * 2.0f - 1.0f, w = wide * mix(0.8f, 1.25f, k) * (0.85f + 0.30f * f), h = tall * mix(0.8f, 1.15f, g) * (0.62f + 0.42f * f) * (1.0f + 0.22f * blast);
            const V2 root{ 750.0f + side * spread * (1.0f + 0.16f * blast), y0 - 130.0f * f };
            const float* m = kPart[pVeil0 + n % 2];
            p.part(pVeil0 + n % 2, 7, 12, mix(a, b, k), alpha * live * std::pow(std::sin(kPi * f), 0.8f), [&](V2& v, float& e, Tint& c) {
                const float x = ((v.x - m[4]) / (m[2] * m[6]) - 0.5f) * (k < 0.5f ? 1.0f : -1.0f), up = 1.0f - (v.y - m[5]) / (m[3] * m[6]);
                v = { root.x + x * w + up * w * (0.24f * std::sin(t * 2.0f - up * 4.4f + n * 1.7f) + 0.09f * std::sin(t * 3.6f - up * 8.0f + n)) + side * 190.0f * up * up, root.y - up * h };
                const float dx = (v.x - 750.0f) / 470.0f, dy = (v.y - 560.0f) / 620.0f, clear = sm(0.70f, 1.35f, std::hypot(dx, dy));
                e = p.inside(v, true) * (front ? clear * sm(850.0f, 1250.0f, v.y) : mix(0.30f, 1.0f, clear));
                const float l = 0.86f + 0.30f * (1.0f - up) + 0.35f * flash;
                c = { c.r * l, c.g * l, c.b * l };
            });
        }
    };
    veils(21, 9, 1800.0f, 780.0f, 1750.0f, 1050.0f, 2.3f, 0.80f * might, { 0.34f, 0.03f, 0.05f }, { 0.62f, 0.07f, 0.08f }, false);
    veils(33, 7, 1760.0f, 620.0f, 1300.0f, 1080.0f, 1.8f, 0.62f * might, { 0.20f, 0.10f, 0.40f }, { 0.40f, 0.24f, 0.70f }, false);
    streams(false);

    // ---- the masses of it that roll up on both sides of her, heavy as silk, the far ones darker
    struct Mass { int id; float side, x, len, wide, lean, curl, late, dark; };
    static constexpr Mass kMass[] = {
        { pSilk1, -1, 520, 2500, 860, 22, -30, 0.4f, 0.52f }, { pSilk0, 1, 520, 2500, 860, 24, -30, 1.7f, 0.52f },
        { pSilk0, -1, 620, 1950, 700, 34, -34, 2.6f, 0.78f }, { pSilk1, 1, 620, 1950, 700, 36, -36, 3.9f, 0.78f },
        { pSilk1, -1, 560, 1300, 560, 54, -44, 4.6f, 1.12f }, { pSilk0, 1, 600, 1300, 560, 54, -44, 0.9f, 1.12f },
    };
    for (const Mass& m : kMass) {
        constexpr int kN = 45;
        const float grown = 0.30f * burst + 0.42f * lift + 0.28f * sm(-0.05f, 0.14f, hit);
        if (grown <= 0.01f) break;
        V2 v[kN];
        const float step = m.len * (0.30f + 0.70f * grown) * (1.0f + 0.10f * thrown) / (kN - 1);
        V2 o{ 750.0f + m.side * m.x * (1.0f + 0.12f * thrown), 1980.0f + 90.0f * (1.0f - grown) };
        for (int j = 0; j < kN; ++j) {
            const float k = j / (kN - 1.0f), roll = 25.0f * std::sin(t * 2.3f - k * 5.0f + m.late) + 9.0f * std::sin(t * 4.1f - k * 9.5f + m.late * 2.0f);
            const float a = deg(-90.0f + m.side * (m.lean + m.curl * std::sin(k * 4.4f - 0.6f) + roll * sm(0.0f, 0.3f, k) + 14.0f * thrown * k));
            v[j] = o;
            o.x += std::cos(a) * step; o.y += std::sin(a) * step;
        }
        // a sheet with many cells across it, so that its folds stay smooth where it bends
        const float* c0 = kPart[m.id];
        p.part(m.id, kN - 1, 8, kWhite, 0.96f * cl(1.25f * grown) * live, [&](V2& o, float& e, Tint& c) {
            const float k = cl((o.x - c0[4]) / (c0[2] * c0[6])), y = (o.y - c0[5]) / (c0[3] * c0[6]) - 0.5f;
            const int j = std::min((int)(k * (kN - 1) + 0.5f), kN - 1), a0 = std::max(j - 2, 0), a1 = std::min(j + 2, kN - 1);
            const V2 at = v[j], d{ v[a1].x - v[a0].x, v[a1].y - v[a0].y };
            const float dl_ = std::max(std::hypot(d.x, d.y), 1.0f), w = m.wide * m.side * (0.70f + 0.36f * std::sin(t * 2.1f - k * 5.5f + m.late + 1.0f)) * (0.75f + 0.25f * grown);
            const float dx = (at.x - 750.0f) / 420.0f, dy = (at.y - 560.0f) / 560.0f;
            o = { at.x - d.y / dl_ * w * y, at.y + d.x / dl_ * w * y };
            e = sm(0.80f, 1.30f, std::hypot(dx, dy)) * p.inside(o, true);                                 // the moon and her head stay free
            const float l = m.dark * (0.72f + 0.34f * might + 0.45f * flash) * (0.80f + 0.20f * std::sin(t * 2.3f - k * 6.0f + m.late));
            c = { cl(l), cl(0.94f * l), cl(l) };
        });
    }


    // ---- what light falls on her: the blade's, and the disc's round her edge
    const float seen = 0.035f + 0.045f * sm(0.1f, 0.7f, t) + 0.70f * sm(-0.18f, 0.06f, rise) + 0.14f * blow - 0.16f * draw + 0.18f * sm(-0.02f, 0.08f, hit), him = 1.0f - sm(0.52f, 0.84f, out);
    const V2 b0 = tip(-1.0f), b1 = tip(1.0f);
    const float bl = std::max((b1.x - b0.x) * (b1.x - b0.x) + (b1.y - b0.y) * (b1.y - b0.y), 1.0f);
    const auto shade = [&](V2 at, Tint& c, float far_) {
        const float k0 = cl(((at.x - b0.x) * (b1.x - b0.x) + (at.y - b0.y) * (b1.y - b0.y)) / bl), dx = at.x - mix(b0.x, b1.x, k0), dy = at.y - mix(b0.y, b1.y, k0);
        const float cold = 0.26f * held * std::exp(-(dx * dx + dy * dy) / (230.0f * 230.0f)) * far_, up = 0.30f * flash * std::exp(-std::pow((at.y - 1500.0f) / 700.0f, 2.0f));
        const float ex = (at.x - disc.x) / 640.0f, ey = (at.y - disc.y) / 800.0f, red = might * sm(0.35f, 1.0f, std::hypot(ex, ey)) * sm(1500.0f, 900.0f, at.y) * 0.30f, crown = (0.10f * lift + 0.30f * sm(-0.04f, 0.10f, hit) + 0.25f * flash) * sm(720.0f, 200.0f, at.y) * sm(0.10f, 0.45f, std::hypot((at.x - 690.0f) / 640.0f, (at.y - 420.0f) / 640.0f));
        const float k = seen * (1.0f - 0.34f * sm(1300.0f, 1900.0f, at.y));
        c = { cl((k * 1.02f + 0.80f * cold + up + red + crown) * live), cl((k * 0.95f + 0.94f * cold + 0.80f * up + 0.10f * red + 0.45f * crown) * live), cl((k * 0.95f + 1.10f * cold + 0.78f * up + 0.10f * red + 0.34f * crown) * live) };
    };

    // a ring of mist and light that rolls out over the ground from the point of the blade, and a second after it
    const auto ring = [&](bool front) {
        if (hit < 0.0f) return;
        const V2 from = tip(1.0f);
        for (int w = 0; w < 3; ++w) {
            const float age = after - 0.10f * w, go = 1.0f - std::exp(-std::max(age, 0.0f) * (3.6f - 0.4f * w)), on = sm(0.0f, 0.03f, age) * std::exp(-std::max(age, 0.0f) * (2.2f + 0.8f * w)) * sm(0.46f, 0.20f, age) * live;
            if (on <= 0.01f) continue;
            const float r = 90.0f + (2150.0f - 480.0f * w) * go, thick = 110.0f + 300.0f * go;
            Round(p, pWave, { mix(from.x, 790.0f, 0.85f * go), mix(1540.0f, 1500.0f, go) }, r - thick, thick, 0.20f, 0.5f * t + w, 3, w == 1 ? Tint{ 0.86f, 0.62f, 1.0f } : Tint{ 1.0f, 0.86f, 0.80f }, cl(1.7f * on), [&](float a, float y) { return front ? sm(-0.06f, 0.10f, std::sin(a)) * mix(0.30f, 1.0f, sm(0.70f, 0.92f, y)) : sm(0.10f, -0.06f, std::sin(a)); });
        }
        // on its front a wall of fire that stands up from the ground, high at first
        for (int w = 0; w < 2; ++w) {
            const float age = after - 0.05f * w, go = 1.0f - std::exp(-std::max(age, 0.0f) * (3.6f - 0.6f * w)), on = sm(0.0f, 0.03f, age) * std::exp(-std::max(age, 0.0f) * 2.4f) * sm(0.62f, 0.25f, age) * live;
            if (on <= 0.01f) continue;
            const float r = 90.0f + (2150.0f - 380.0f * w) * go, high = (w ? 300.0f : 210.0f) * (0.55f + 0.9f * go);
            const V2 mid{ mix(from.x, 790.0f, 0.85f * go), mix(1540.0f, 1500.0f, go) };
            const float* m = kPart[pCorona];
            for (int j = 0; j < 3; ++j) p.part(pCorona, 26, 3, w ? Tint{ 0.80f, 0.20f, 0.34f } : Tint{ 1.0f, 0.80f, 0.70f }, cl(1.5f * on), [&](V2& v, float& e, Tint&) {
                const float x = (v.x - m[4]) / (m[2] * m[6]), y = 1.0f - (v.y - m[5]) / (m[3] * m[6]), a = 0.6f * t + w + 2.0f * kPi * (x + j) / 3.0f, d = std::sin(a);
                v = { mid.x + std::cos(a) * r * (1.0f + 0.05f * y), mid.y + d * r * 0.20f - high * y * (1.0f + 0.25f * d) };
                e = (front ? 0.62f * sm(-0.06f, 0.10f, d) : sm(0.10f, -0.06f, d)) * p.inside(v, false);
            });
        }
        for (int w = 0; w < 2; ++w) {                 // the mist it drives before it
            const float age = after - 0.13f * w, go = 1.0f - std::exp(-std::max(age, 0.0f) * 2.7f), on = sm(0.0f, 0.05f, age) * std::exp(-std::max(age, 0.0f) * (1.7f + 0.4f * w)) * live;
            if (on <= 0.01f) continue;
            const float r0 = 80.0f + (1560.0f - 420.0f * w) * go, thick = 170.0f + 230.0f * go;
            const V2 mid{ mix(from.x, 780.0f, 0.85f * go), mix(1540.0f, 1500.0f, go) };
            for (int i = 0; i < 26; ++i) {
                const float a = 2.0f * kPi * (i + 0.6f * rnd(111 + w, i)) / 26.0f + 0.35f * t * (i & 1 ? 1.0f : -0.6f), s = std::sin(a), near_ = 1.0f + 0.30f * s, k = rnd(113 + w, i), r = r0 * mix(0.93f, 1.05f, rnd(115 + w, i));
                const float e = front ? sm(-0.12f, 0.18f, s) : sm(0.18f, -0.12f, s) * 0.9f;
                if (e <= 0.0f) continue;
                const V2 o{ mid.x + std::cos(a) * r * near_, mid.y + s * r * 0.17f * near_ - 0.22f * thick * near_ - 40.0f * k * go };
                const float l = 0.80f + 0.5f * flash;
                const Tint c = mix(w ? Tint{ 0.34f, 0.20f, 0.62f } : Tint{ 0.72f, 0.12f, 0.12f }, { 0.86f, 0.36f, 0.40f }, 0.55f * k);
                p.sprite(pMist0 + i % 3, o, (170.0f + 300.0f * go) * near_ * mix(0.8f, 1.2f, k), 0.52f * thick * near_, -0.16f * std::cos(a), { cl(c.r * l), cl(c.g * l), cl(c.b * l) }, (front ? 0.34f : 0.70f) * on * e * p.inside(o, false));
            }
        }
    };
    ring(false);

    // ---- the long hair and the ribbons that stream from behind her head: a wave starts at the root and runs out to the tip
    struct Long { int id; V2 root; float way, bend, len, wide, late, dark; };
    // one mane in one wind: it goes out to the left and lifts; on the other side only what the wind tears loose
    static constexpr Long kLong[] = {
        { pRibbon, { 830, 330 }, -30, 46, 760, 78, 2.6f, 0.78f }, { pLock1, { 830, 415 }, 0, -20, 700, 150, 2.3f, 0.66f }, { pLock0, { 840, 385 }, -15, 20, 860, 170, 2.9f, 0.86f },
        { pLock1, { 690, 395 }, 205, -26, 1130, 270, 0.00f, 0.60f }, { pRibbon, { 640, 470 }, 196, -34, 1040, 84, 0.95f, 0.80f }, { pLock0, { 670, 440 }, 192, -10, 1200, 290, 0.35f, 0.72f },
        { pLock1, { 655, 480 }, 179, 6, 1130, 270, 0.75f, 0.80f }, { pLock0, { 645, 520 }, 167, 20, 980, 230, 1.15f, 0.92f }, { pRibbon, { 610, 570 }, 170, 26, 760, 60, 1.60f, 0.94f }, { pLock1, { 640, 560 }, 155, 34, 780, 170, 1.55f, 1.00f },
        { pWisp, { 660, 430 }, 208, -34, 1250, 40, 0.60f, 0.92f }, { pWisp, { 650, 500 }, 176, -14, 1260, 36, 1.30f, 0.96f }, { pWisp, { 640, 550 }, 160, 34, 1000, 34, 1.70f, 0.96f },
    };
    for (const Long& l : kLong) {
        constexpr int kN = 26;
        V2 v[kN];
        const bool left_ = l.way > 90.0f;
        const float up = left_ ? 1.0f : -1.0f, strong = 0.42f + 0.62f * q.wind, step = l.len * (0.60f + 0.16f * burst + 0.32f * q.wind) / (kN - 1);
        V2 o = Her(l.root, q);
        for (int j = 0; j < kN; ++j) {
            const float k = j / (kN - 1.0f), wave = std::sin(t * 4.3f - k * 5.2f + l.late) * 27.0f + std::sin(t * 7.1f - k * 9.5f + l.late * 1.7f) * 11.0f;
            // slack it hangs, in the wind it stands out
            const float hang = (1.0f - cl(q.wind * 1.3f)) * 42.0f * k * -up, a = deg(l.way + l.bend * k + hang + strong * wave * sm(0.0f, 0.45f, k) + up * (13.0f * (q.wind - 0.4f) + 26.0f * thrown) * k);
            v[j] = o;
            o.x += std::cos(a) * step; o.y += std::sin(a) * step;
        }
        Strip(p, l.id, v, kN, him, [&](float k, float& w, float& e) {
            const int j = std::min((int)(k * (kN - 1) + 0.5f), kN - 1);
            w = l.wide * (left_ ? -1.0f : 1.0f); e = 1.0f;
            Tint c; shade(v[j], c, 0.6f);
            const float d = l.dark * mix(0.70f, 1.0f, sm(0.0f, 0.30f, k)), edge = 0.16f * might * sm(0.4f, 1.0f, k) * live;
            return Tint{ c.r * d + edge, c.g * d * 0.95f + 0.2f * edge, c.b * d * 1.04f + 0.35f * edge };
        }, true);
    }

    // ---- hair and ribbons, herself, the sword
    p.part(pFly, 26, 18, kWhite, him, [&](V2& o, float& e, Tint& c) { o = Fly(o, q); shade(o, c, 0.7f); c = { c.r * 0.92f, c.g * 0.90f, c.b * 0.93f }; e = p.inside(o, false); });
    p.part(pMain, 24, 44, kWhite, him, [&](V2& o, float& e, Tint& c) { const float y = o.y; o = Her(o, q); shade(o, c, 1.0f); e = p.inside(o, false) * sm(2185.0f, 1990.0f, y); });
    {
        const V2 eye = Her({ 657, 425 }, q);
        const float stare = sm(0.25f, 0.55f, t) * (0.55f - 0.30f * burst + 0.35f * draw + 0.22f * sm(0.0f, 0.1f, hit)) * live;
        p.sprite(pRound, eye, 28, 18, 0.1f, kEmber, 0.55f * stare);
        p.sprite(pRound, eye, 9, 7, 0.1f, kHot, 0.55f * stare);
    }
    // the steel; along both its edges a hot crimson light, and a white one that runs down to its point
    p.part(pArm, 5, 16, kWhite, him, [&](V2& o, float& e, Tint& c) { const float gleam = 0.30f * held * sm(600.0f, 720.0f, o.y); o = Sword(o, q); shade(o, c, 0.7f); c = { cl(c.r + gleam), cl(c.g + 0.86f * gleam), cl(c.b + 0.90f * gleam) }; e = p.inside(o, false); });
    if (held > 0.02f) for (int i = 0; i < 9; ++i) { const V2 o = tip(mix(-0.95f, 0.95f, i / 8.0f)); p.sprite(pRound, o, 180, 160, 0, { 0.95f, 0.10f, 0.12f }, 0.11f * held * held * him); }
    p.part(pBlade, 5, 26, kWhite, 1.0f - sm(0.86f, 1.0f, out), [&](V2& o, float& e, Tint&) {
        const float y = o.y, at = mix(-250.0f, 1800.0f, sm(0.10f, 0.84f, t)), glint = std::exp(-std::pow((y - at) / 190.0f, 2.0f)) * (1.0f - burst);
        o = Sword(o, q);
        e = cl(0.80f * held + glint + 0.10f * lift * std::sin(t * 9.0f - y * 0.012f)) * p.inside(o, false);
    });
    p.part(pWhite, 5, 40, kWhite, 1.0f - sm(0.80f, 1.0f, out), [&](V2& o, float& e, Tint& c) {
        const float y = o.y, run = t * 1.55f, f = run - std::floor(run), at = mix(60.0f, 1900.0f, f), early = mix(-250.0f, 1800.0f, sm(0.10f, 0.84f, t));
        o = Sword(o, q);
        e = cl(0.92f * std::exp(-std::pow((y - at) / 105.0f, 2.0f)) * (0.40f * burst + 0.60f * lift) + 0.55f * std::exp(-std::pow((y - early) / 150.0f, 2.0f)) * (1.0f - burst) + 0.92f * flash * flash) * p.inside(o, false);
        c = { 1.0f, 0.95f, 0.93f };
    });

    // light is drawn in to the blade while she lifts it, and runs down along its edge
    if (draw > 0.0f) for (int i = 0; i < 30; ++i) {
        const float life = 0.50f + 0.25f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const V2 to = tip(mix(-0.8f, 1.0f, rnd(9, n)));
        const float a = rnd(10, n) * 2.0f * kPi, d = (260.0f + 340.0f * rnd(11, n)) * (1.0f - f * f);
        const V2 o{ to.x + std::cos(a + 0.9f * f) * d, to.y + std::sin(a + 0.9f * f) * d };
        const float e = draw * std::sin(kPi * f) * p.inside(o, true);
        p.sprite(pRound, o, 22, 22, 0, i & 1 ? kEmber : Tint{ 0.62f, 0.56f, 1.0f }, 0.50f * e);
        p.sprite(pRound, o, 5, 5, 0, kHot, 0.80f * e);
    }
    if (lift > 0.0f && live > 0.0f) for (int i = 0; i < 3; ++i) {
        const float ph = t * 1.9f + i / 3.0f, f = ph - std::floor(ph);
        const V2 o = tip(mix(-0.2f, 1.0f, f));
        p.sprite(pRound, o, 90, 170, -0.22f - q.arm, { 1.0f, 0.90f, 0.86f }, 0.42f * std::sin(kPi * f) * (draw + 0.35f * sm(0.0f, 0.2f, hit)) * live);
    }

    // antlers, bells and her eye catch the light of it
    if (hit > -0.02f) {
        struct Glint { V2 at; float big, late; };
        static constexpr Glint kGlint[] = { { { 420, 30 }, 150, 0.00f }, { { 446, 112 }, 110, 0.05f }, { { 716, 60 }, 130, 0.03f }, { { 852, 20 }, 150, 0.08f }, { { 786, 232 }, 190, 0.02f }, { { 850, 232 }, 150, 0.09f }, { { 657, 425 }, 80, 0.00f }, { { 730, 672 }, 110, 0.12f }, { { 960, 690 }, 150, 0.06f } };
        for (int i = 0; i < 9; ++i) {
            const Glint& g = kGlint[i];
            const float age = after - g.late, again = std::exp(-std::pow((after - 0.62f - 0.05f * i) / 0.07f, 2.0f)) * (i % 2 ? 0.0f : 0.55f), on = (sm(0.0f, 0.04f, age) * std::exp(-std::max(age, 0.0f) * 4.2f) + again) * live;
            const V2 o = i == 8 ? Sword(g.at, q) : Her(g.at, q);
            p.sprite(pStar, o, g.big * (0.7f + 0.5f * on), g.big * (0.7f + 0.5f * on), 0.0f, i == 6 ? Tint{ 1.0f, 0.70f, 0.42f } : Tint{ 1.0f, 0.93f, 0.86f }, cl(1.1f * on));
            p.sprite(pRound, o, 0.55f * g.big, 0.55f * g.big, 0.0f, kEmber, 0.38f * on);
        }
    }

    // ---- the sword comes down: light at its point, the mist thrown out along the ground
    const V2 foot = tip(1.0f);
    if (hit > -0.01f) {
        p.sprite(pRound, { foot.x, foot.y + 30 }, 1250, 420, 0, { 1.0f, 0.62f, 0.46f }, 0.80f * flash * flash * live);
        p.sprite(pStar, { foot.x, foot.y - 10 }, 760.0f * (0.6f + 0.4f * flash), 300.0f * (0.6f + 0.4f * flash), 0.0f, { 1.0f, 0.90f, 0.84f }, cl(1.3f * flash * flash) * live);
        p.sprite(pRound, { foot.x, foot.y }, 200, 170, 0, { 1.0f, 0.95f, 0.90f }, 0.95f * flash * flash * live);
        for (int i = 0; i < 12; ++i) {
            const float a = 2.0f * kPi * (i + 0.5f * rnd(81, i)) / 12.0f, run = 1.0f - std::exp(-after * 3.2f), r = (120.0f + 1050.0f * run) * mix(0.8f, 1.2f, rnd(82, i)), g = 300.0f + 340.0f * run;
            const V2 o{ mix(foot.x, 760.0f, 0.55f) + std::cos(a) * r, 1660.0f + 0.24f * std::sin(a) * r - 120.0f * run };
            p.sprite(pSmoke0 + (i & 1), o, g, g * 0.62f, a + 0.5f * t, mix({ 0.66f, 0.46f, 0.52f }, { 0.74f, 0.70f, 0.92f }, rnd(83, i)), 0.34f * sm(0.0f, 0.05f, after) * std::exp(-after * 2.6f) * p.inside(o, false) * live);
        }
        // petals of fire: thrown up out of the wave, they turn over in the air and sink again
        for (int i = 0; i < 64; ++i) {
            const float a = 2.0f * kPi * rnd(141, i), far_ = 0.35f + 0.65f * rnd(142, i), run = 0.24f + 0.76f * (1.0f - std::exp(-after * (2.2f + 1.6f * rnd(143, i)))), s0 = std::sin(a);
            const float up = (700.0f + 900.0f * rnd(144, i)) * (1.0f - std::exp(-after * (2.6f + 2.4f * rnd(147, i)))) - 210.0f * after * after - 60.0f * after;
            const V2 o{ mix(foot.x, 780.0f, 0.5f) + std::cos(a) * 1250.0f * far_ * run + 60.0f * std::sin(t * 2.2f + i), 1600.0f + 220.0f * s0 * run - up };
            const float dx = (o.x - 700.0f) / 420.0f, dy = (o.y - 780.0f) / 760.0f, clear = sm(0.85f, 1.10f, std::hypot(dx, dy)), big = mix(20.0f, 42.0f, rnd(145, i)) * (1.0f + 0.25f * s0), over = std::cos(t * (4.0f + 4.0f * rnd(146, i)) + i);
            const float e = sm(0.0f, 0.06f, after) * (0.55f + 0.45f * std::exp(-after * 2.0f)) * clear * p.inside(o, true) * live;
            p.sprite(pRound, o, 2.6f * big, 2.6f * big, 0, { 1.0f, 0.22f, 0.12f }, 0.24f * e);
            p.sprite(pPetal, o, big * (0.25f + 0.75f * std::abs(over)), big, a + 1.6f * std::sin(t * 1.9f + i), mix({ 1.0f, 0.74f, 0.66f }, kWhite, std::abs(over)), e);
        }
    }
    ring(true);
    veils(27, 6, 2060.0f, 460.0f, 640.0f, 1150.0f, 1.7f, 0.30f * might, { 0.60f, 0.08f, 0.10f }, { 0.44f, 0.28f, 0.74f }, true);
    Sparks(p, 90, 34, t, { 750, 1300 }, 1000, 1000, 760, kEmber, kHot, sm(0.3f, 0.9f, t) * (0.35f + 0.35f * blow + 0.25f * lift + 0.45f * blast) * live);

    // ---- mist over the ground all the time, over all of her at the end
    const float glow = 0.36f + 0.34f * burst + 0.30f * blast;
    Haze(p, 31, 10, t, left, right, ground + 20, ground - 230, 760, 190, 2.8f, { 0.26f * glow, 0.05f * glow, 0.08f * glow }, { 0.42f * glow, 0.16f * glow, 0.34f * glow }, 0.72f * sm(0.0f, 0.3f, t) * live, 260.0f * blow + 420.0f * blast);
    Haze(p, 43, 7, t * 1.1f, 250, 1250, 1900, 1790, 560, 130, 2.4f, { 0.24f * glow, 0.05f * glow, 0.08f * glow }, { 0.40f * glow, 0.16f * glow, 0.32f * glow }, 0.34f * burst * live, 120.0f * blast);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 800, 330, 1.6f, { 0.10f, 0.035f, 0.03f }, { 0.20f, 0.10f, 0.12f }, 0.72f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::tennohinojoo
