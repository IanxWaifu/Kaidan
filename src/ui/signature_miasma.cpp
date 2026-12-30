// ui/signature_miasma.cpp: Stellarius, Miasma of Impiety, the Queen of Impiety. Out of the dark only her eyes look at us.
// Then, beat by beat like a heart, violet light climbs up her from her seat until the whole of her towers over the board; the
// smoke crawls to her and the fires on the ground bow down before her. She draws them in, everything goes dark but her eyes -
// and she thrusts the weapon up: rolling miasma with violet fire inside heaves up on both sides, higher
// than the screen, and closes over her head like a crown; a wave of it rolls out over the ground. It goes on seething round her. At the end the dark takes everything back, her eyes last.
#include "signature_miasma.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::miasma {
namespace {
using namespace pen;
#include "miasma_parts.inc"

constexpr float kBeat[] = { 0.52f, 0.90f, 1.24f };     // the beats that light her
constexpr float kThrust = 1.80f;                       // she thrusts the weapon up
constexpr float kLeave = 2.84f;                        // the dark takes it back
constexpr V2 kSeat{ 720, 1300 }, kShoulder{ 950, 665 }, kCore{ 1130, 90 }, kTip{ 1212, -205 }, kHand{ 850, 1330 }, kEyeL{ 644, 432 }, kEyeR{ 736, 415 };
constexpr Tint kWhite{ 1, 1, 1 }, kViolet{ 0.56f, 0.30f, 1.0f }, kBlue{ 0.36f, 0.62f, 1.0f }, kPale{ 0.80f, 0.84f, 1.0f }, kSoot{ 0.075f, 0.060f, 0.095f }, kGlow{ 0.26f, 0.13f, 0.42f }, kVoid{ 0.010f, 0.007f, 0.016f };

struct Pose {
    float t = 0;
    float lean = 0, rise = 0, breath = 0;              // she herself, from her seat
    float arm = 0, reach = 0;                          // the raised arm: turned at the shoulder, and pushed up
    V2 shake{};
};
V2 Her(V2 p, const Pose& q) {
    const float up = cl((1300.0f - p.y) / 700.0f);                                                                      // her seat stays where it is
    p.y -= 5.0f * q.breath * up;
    p = Turn(p, kSeat, q.lean * up);
    return { p.x + q.shake.x, p.y + q.rise + q.shake.y };
}
V2 Arm(V2 p, const Pose& q) {
    const float d = std::hypot(p.x - kShoulder.x, p.y - kShoulder.y), k = sm(20.0f, 190.0f, d);
    p = Turn(p, kShoulder, q.arm * mix(0.35f, 1.0f, k));
    p.y -= q.reach * k;
    return Her(p, q);
}
// Fire that hangs on her: steady at its root, and it lashes the more the farther out.
V2 Lick(V2 p, V2 root, float t, float phase, float wild) {
    const float x = p.x - root.x, y = p.y - root.y, k = std::hypot(x, y) / 190.0f, s = 1.0f + wild * k * (0.10f * std::sin(t * 11.0f + phase) + 0.12f);
    return Turn({ root.x + x * s, root.y + y * s }, root, k * k * wild * (0.10f * std::sin(t * 7.3f - k * 3.0f + phase) + 0.06f * std::sin(t * 12.7f - k * 5.0f + phase * 2.0f)));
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
        o.x += push * (o.x < 1000.0f ? -1.0f : 1.0f);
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

// A body of rolling miasma with fire inside it round `o`, `w` wide and `h` high (1: as painted): it swells and turns slowly over.
void Billow(const Pen& p, int i, V2 o, float turn, float w, float h, float t, float alpha, Tint c) {
    if (alpha <= 0.004f || w <= 0.02f) return;
    constexpr int kIds[] = { pBillow0, pBillow1, pBillow2 };
    const float side = rnd(64, i) < 0.5f ? -1.0f : 1.0f, ca = std::cos(turn), sa = std::sin(turn);
    p.part(kIds[i % 3], 8, 7, c, alpha, [&](V2& v, float& e, Tint& l) {
        const float x = side * v.x, y = v.y, a = std::sin(t * 1.9f + i * 2.3f + y * 0.012f), b = std::sin(t * 2.3f + i * 1.3f + x * 0.013f), px = (x + 22.0f * a) * w, py = (y + 20.0f * b) * h;
        v = { o.x + px * ca - py * sa, o.y + px * sa + py * ca };
        const float near_ = std::exp(-std::pow(std::hypot(v.x - 735.0f, (v.y - 430.0f) * 1.15f) / 820.0f, 2.0f)), k = 0.17f + 1.0f * near_;         // the light comes from her: dark toward the corners
        l = { cl(c.r * k), cl(c.g * k * (0.75f + 0.35f * near_)), cl(c.b * (k + 0.05f)) };
        e = p.inside(v, false);
    });
}
// The way her crown of miasma grows, for one side (-1 or 1): up from the ground outside her, over, and in above her head.
V2 Crown(float u, float side) {
    constexpr V2 kWay[] = { { 800, 1480 }, { 960, 1180 }, { 1090, 820 }, { 1100, 440 }, { 980, 90 }, { 720, -140 }, { 450, -240 }, { 190, -200 }, { 20, -90 } };
    constexpr int N = (int)std::size(kWay) - 1;
    const float x = cl(u) * N; const int i = std::min((int)x, N - 1); const float f = x - i;
    const V2 a = kWay[std::max(i - 1, 0)], b = kWay[i], c = kWay[i + 1], d = kWay[std::min(i + 2, N)];
    const auto go = [&](float pa, float pb, float pc, float pd) { return 0.5f * (2.0f * pb + (pc - pa) * f + (2.0f * pa - 5.0f * pb + 4.0f * pc - pd) * f * f + (3.0f * pb - 3.0f * pc + pd - pa) * f * f * f); };
    return { 735.0f + side * go(a.x, b.x, c.x, d.x), go(a.y, b.y, c.y, d.y) };
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kThrust, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.86f, 1.0f, out)), live = 1.0f - sm(0.08f, 0.62f, out);
    const float flash = sm(-0.02f, 0.03f, hit) * std::exp(-after * 5.0f), blast = sm(-0.03f, 0.07f, hit) * std::exp(-after * 1.8f), burn = sm(-0.02f, 0.10f, hit), thrust = sm(-0.08f, 0.06f, hit);
    float risen = 0.0f, beat = 0.0f;                                                                                     // how much of her is lit, and the heart's beat
    for (float at : kBeat) { risen += sm(at - 0.03f, at + 0.16f, t) / 3.0f; beat += sm(at - 0.03f, at + 0.03f, t) * std::exp(-std::max(t - at, 0.0f) * 6.5f); }
    const float draw = sm(1.36f, 1.76f, t) * (1.0f - sm(-0.05f, 0.02f, hit));                                           // she draws it all in

    Pose q;
    q.t = t;
    q.breath = std::sin(t * 2.2f) + 1.6f * draw - 1.2f * beat;
    q.lean = deg(1.2f) * draw + deg(0.8f) * (1.0f - risen) - deg(2.2f) * thrust * (1.0f - 0.55f * sm(0.1f, 0.8f, hit)) + deg(0.45f) * std::sin(t * 1.5f);
    q.rise = 22.0f * (1.0f - risen) + 14.0f * draw - 8.0f * beat - 18.0f * thrust * (1.0f - 0.5f * sm(0.1f, 0.6f, hit)) + 3.0f * std::sin(t * 1.9f);
    q.arm = deg(15.0f) - deg(6.0f) * risen + deg(6.0f) * draw - deg(14.0f) * thrust * (1.0f - 0.20f * sm(0.12f, 0.8f, hit)) + deg(0.9f) * std::sin(t * 1.9f + 1.0f);
    q.reach = -24.0f * draw + 8.0f * thrust * (1.0f - 0.5f * sm(0.1f, 0.7f, hit));
    { const float s = 3.0f * beat * beat + 12.0f * flash * flash; q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) }; }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.556f + 0.042f * sm(0.1f, kThrust, t) + 0.010f * beat - 0.012f * draw + 0.036f * thrust + 0.014f * flash + 0.008f * sm(0.0f, 1.0f, hit) + 0.03f * out;
    p.midx = 735.0f; p.midy = 590.0f;
    p.ox = bx; p.oy = ds.y * 0.522f;
    dl->PushTexture(pic);
    const float dim = 0.96f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float wide = p.size * p.u, ground = p.below(), top = p.above(), left = p.midx - bx / wide, right = p.midx + (ds.x - bx) / wide, unit = 0.56f / p.size;
    const float heat = (0.05f * sm(0.05f, 0.4f, t) + 0.30f * risen + 0.24f * beat - 0.24f * draw + 0.44f * burn + 0.22f * blast) * live;
    const V2 core = Arm(kCore, q), tip = Arm(kTip, q);
    const float fl = 0.84f + 0.10f * std::sin(t * 13.0f) + 0.06f * std::sin(t * 21.0f + 1.0f);

    // ---- the dark behind her, lit from inside
    Air(p, pRound, { 735, 720 }, 1750 * unit, 1250 * unit, { 0.20f, 0.08f, 0.38f }, 0.80f * cl(heat * 1.15f));
    Air(p, pRound, { 735, 460 }, 900 * unit, 820 * unit, { 0.36f, 0.20f, 0.74f }, 0.40f * cl(0.7f * beat + blast + 0.45f * burn) * live);
    Haze(p, 5, 10, t * 0.9f, left, right, top + 100, 1150, 980 * unit, 300 * unit, 2.8f, kSoot, { 0.17f, 0.10f, 0.29f }, 0.85f * cl(0.30f + heat) * (1.0f - 0.7f * (1.0f - live)), -190.0f * draw + 90.0f * beat + 520.0f * blast, true);
    if (hit > -0.03f) p.sprite(pRays, { 735, 520 }, 2300, 2300, 0.07f * t, kViolet, (0.36f * flash + 0.12f * burn) * live);

    // ---- the miasma behind her: low and bowed to her at first; with the thrust it heaves up and closes over her like a crown
    const Tint deep{ 0.40f, 0.34f, 0.50f }, mid{ 0.74f, 0.66f, 0.84f };
    for (int i = 0; i < 11; ++i) {                                                                                      // low banks on the ground, they crawl to her
        const float sd = i & 1 ? 1.0f : -1.0f, x = 260.0f + 118.0f * i, s = 0.95f + 0.30f * rnd(81, i) + 0.16f * beat;
        const V2 o{ 735.0f + sd * (x - 150.0f * draw * (x / 1100.0f)), 1270.0f + 60.0f * rnd(82, i) + 40.0f * draw };
        Billow(p, i, o, -0.10f * sd, s * 1.25f, s * (0.80f - 0.25f * draw), t, (0.62f * risen + 0.25f * beat - 0.30f * draw) * (1.0f - 0.4f * burn) * live, mix(deep, mid, cl(0.2f + beat)));
    }
    const float flood = sm(-0.02f, 0.34f, hit);
    if (hit > -0.02f) {
        for (int i = 0; i < 15; ++i) {                                                                                  // the farther mass, all over the back
            const float x = mix(left + 60.0f, right - 60.0f, ((i % 5) + 0.5f) / 5.0f) + 160.0f * (rnd(85, i) - 0.5f), y = 1120.0f - 480.0f * (i / 5) - 60.0f * rnd(86, i), up = sm(0.02f + 0.07f * (i / 5), 0.30f + 0.07f * (i / 5), hit);
            Billow(p, 20 + i, { x, y + 420.0f * (1.0f - up) - 60.0f * after }, 0.5f * (rnd(87, i) - 0.5f) + 0.12f * t, 2.5f * (0.6f + 0.4f * up), 2.2f * (0.6f + 0.4f * up), t * 0.7f, 0.62f * up * live, mix({ 0.17f, 0.13f, 0.24f }, mid, 0.30f * blast));
        }
        for (int layer = 0; layer < 2; ++layer) for (int i = 0; i < 26; ++i) {                                          // the crown: two layers of bodies that roll on upward
            const float side = i & 1 ? 1.0f : -1.0f, run = (i / 2 + 0.5f * layer) / 13.0f + 0.10f * after, u = run - std::floor(run), head = 1.12f * sm(-0.03f, 0.40f, hit - 0.02f * (side > 0.0f)) , in = sm(head, head - 0.14f, u) * sm(0.0f, 0.07f, u) * (1.0f - sm(0.86f, 1.0f, u));
            if (in <= 0.01f) continue;
            const int n = 40 + layer * 30 + i;
            const V2 a = Crown(u, side), b = Crown(u + 0.02f, side);
            const float dir = std::atan2(b.x - a.x, a.y - b.y), s = mix(1.55f, 1.05f, u) * (0.85f + 0.30f * rnd(88, n)) * (0.55f + 0.45f * in) * (1.0f + 0.10f * blast), off = (layer ? 60.0f : -40.0f) + 130.0f * (rnd(89, n) - 0.5f);
            const V2 o{ a.x + std::cos(dir) * off * side, a.y + std::sin(dir) * off * side };
            if (!layer && i % 4 < 2) p.sprite(pRound, a, 760.0f * s, 700.0f * s, 0, kViolet, 0.30f * in * (0.7f + 0.6f * blast) * fl * live);          // the fire deep inside
            const float hot = cl(0.50f + 0.5f * blast + 0.18f * std::sin(t * 3.1f + n * 1.7f));
            Billow(p, n, o, dir + 0.5f * (rnd(90, n) - 0.5f) + side * 0.25f * after, s * 1.35f, s * 1.30f, t, (layer ? 0.92f : 0.80f) * in * live, layer ? mix({ 0.62f, 0.54f, 0.74f }, kWhite, hot) : mix(deep, mid, hot));
        }
    }
    if (hit > 0.0f) for (int i = 0; i < 10; ++i) {                                                                      // where the crown opens to her its fire lies bare
        const float side = i & 1 ? 1.0f : -1.0f, run = (i / 2) / 5.0f + 0.16f * after, u = 0.16f + 0.80f * (run - std::floor(run)), in = sm(1.05f * sm(0.0f, 0.42f, hit), 1.05f * sm(0.0f, 0.42f, hit) - 0.14f, u) * std::sin(kPi * cl((u - 0.16f) / 0.80f));
        const V2 a = Crown(u, side), o{ mix(a.x, 735.0f, 0.20f), mix(a.y, 480.0f, 0.20f) };
        p.sprite(pRound, o, 900, 820, 0, { 0.66f, 0.34f, 1.0f }, (0.10f + 0.18f * blast) * in * fl * live);
        const float core_ = (0.13f + 0.30f * blast) * (0.75f + 0.25f * std::sin(t * 5.0f + i * 1.9f)) * in * live;      // white-violet at its very heart, the smoke lies over it
        p.sprite(pRound, o, 400, 330, i * 0.7f, { 0.92f, 0.62f, 1.0f }, core_);
        Billow(p, 150 + i, o, side * (0.4f + 1.4f * u), 1.05f, 1.05f, t * 1.3f, (0.52f + 0.2f * blast) * in * live, kWhite);
    }
    {                                                                                                                   // and it burns round her blade
        const float up = sm(-0.02f, 0.10f, hit) * live, dx = tip.x - core.x, dy = tip.y - core.y, dir = std::atan2(dx, -dy);
        if (up > 0.0f) for (int i = 0; i < 7; ++i) {
            const float ph = t * 1.5f + i / 7.0f, f = ph - std::floor(ph), k = mix(0.05f, 0.92f, f), s = mix(0.62f, 0.26f, f) * (1.0f + 0.35f * blast);
            Billow(p, 100 + i, { core.x + dx * k + 16.0f * std::sin(ph * 6.0f), core.y + dy * k }, dir, s, s * 1.25f, t, 0.95f * std::sin(kPi * std::pow(f, 0.7f)) * up, kWhite);
        }
    }

    // ---- a wave of it rolls out over the ground
    const auto nova = [&](bool front) {
        const float x = hit;
        if (x <= 0.0f || x > 0.95f) return;
        const float go = 1.0f - std::exp(-x * 3.0f), rad = 200.0f + 1500.0f * go;
        for (int i = 0; i < 22; ++i) {
            const float a = (i + 0.5f * rnd(83, i)) * 2.0f * kPi / 22.0f, s = std::sin(a);
            if ((s > 0.0f) != front) continue;
            const V2 o{ 735.0f + std::cos(a) * rad, 1300.0f + s * rad * 0.20f };
            const float z = (0.55f + 0.75f * go) * (0.85f + 0.4f * rnd(84, i));
            Billow(p, 120 + i, o, 0.5f * std::cos(a) + 1.2f * x * (std::cos(a) > 0.0f ? 1.0f : -1.0f), z * 1.2f, z * 0.85f, t, 0.9f * sm(0.0f, 0.06f, x) * (1.0f - sm(0.40f, 0.95f, x)) * live, mix(mid, kWhite, blast));
        }
    };
    nova(false);

    // ---- the light on her: it climbs from her seat, and the weapon's fire falls on her from above
    const float edge = mix(1560.0f, -420.0f, risen), seen = 0.56f + 0.16f * beat - 0.40f * draw + 0.28f * burn, body = 1.0f - sm(0.40f, 0.80f, out);
    const auto shade = [&](V2 at) {
        const float lit = sm(edge - 260.0f, edge + 160.0f, at.y), rim = std::exp(-std::pow((at.y - edge) / 190.0f, 2.0f)) * (1.0f - sm(0.94f, 1.0f, risen));
        const float low = 1.0f - 0.50f * sm(1050.0f, 1400.0f, at.y), k = (0.018f + seen * lit) * low, side = std::exp(-std::hypot(at.x - 1130.0f, at.y - 90.0f) / 620.0f), r = (0.16f * draw + 0.44f * flash + 0.20f * blast + 0.05f * burn) * side + 0.12f * flash + 0.34f * rim;
        const float foot = 0.22f * (risen + beat) * sm(700.0f, 1300.0f, at.y) * (1.0f - draw);                           // fire at her feet
        return Tint{ cl((k + 0.70f * r + 0.7f * foot) * live), cl((k * 0.96f + 0.52f * r + 0.40f * foot) * live), cl((k * 1.06f + 1.15f * r + 1.1f * foot) * live) };
    };
    const auto piece = [&](int id, int nx, int ny, float a, auto&& move, auto&& tint) {
        p.part(id, nx, ny, kWhite, a, [&](V2& o, float& e, Tint& c) { c = tint(o); e = sm(1445.0f, 1345.0f, o.y); o = move(o); e *= p.inside(o, true); });
    };
    const float glow = cl((0.10f + 0.74f * risen + 0.30f * beat + 0.12f * burn) * fl) * live, wild = 0.7f + 0.9f * beat + 0.9f * draw + 1.8f * blast + 0.4f * burn;
    const auto fire = [&](V2 at) { const float g = glow * sm(edge - 260.0f, edge + 160.0f, at.y) * (1.0f - 0.35f * draw); return Tint{ g, g, g }; };
    // the wings of cold fire: they beat with the heart and flare wide with the thrust
    const float beats = 0.12f * (1.0f - risen) - 0.05f * beat + 0.06f * draw - 0.11f * blast + 0.02f * std::sin(t * 2.1f);
    for (int i = 0; i < 2; ++i) {
        const V2 root = i ? V2{ 1010, 980 } : V2{ 190, 900 };
        piece(i ? pWingR : pWingL, 9, 12, body * risen, [&](V2 o) {
            const float d = std::hypot(o.x - root.x, o.y - root.y) / 500.0f, s = 1.0f + 0.16f * burn + 0.10f * blast;
            return Her(Turn({ root.x + (o.x - root.x) * s, root.y + (o.y - root.y) * s }, root, (i ? 1.0f : -1.0f) * (beats * d + 0.035f * d * std::sin(t * 6.0f - 5.0f * d))), q);
        }, fire);
    }

    // ---- she herself, and the raised arm behind her collar
    piece(pArmW, 9, 22, body, [&](V2 o) { return Arm(o, q); }, [&](V2 o) {
        const Tint c = shade(o);
        const float in = (0.35f * draw + 0.30f * burn + 0.5f * flash) * sm(330.0f, 60.0f, o.y) * live * (0.85f + 0.15f * std::sin(t * 17.0f));      // the fire inside the blade
        return Tint{ cl(c.r + 0.8f * in), cl(c.g + 0.7f * in), cl(c.b + in) };
    });
    const auto rim_light = [&](V2 o) { const float g = cl((0.10f * risen + 0.35f * beat + 0.92f * burn + 0.5f * flash - 0.5f * draw) * fl) * live * sm(edge - 260.0f, edge + 160.0f, o.y); return Tint{ g, g, g }; };
    const float rimmed = cl(0.25f * risen + 0.5f * beat + burn - 0.5f * draw) * body;
    piece(pArmRim, 9, 22, rimmed, [&](V2 o) { return Arm(o, q); }, rim_light);
    piece(pFireR, 6, 12, body, [&](V2 o) { return Her(Lick(o, { 948, 960 }, t, 2.0f, 0.45f * wild), q); }, fire);
    piece(pFireL, 5, 10, body, [&](V2 o) { return Her(Lick(o, { 590, 990 }, t, 1.0f, 0.7f * wild), q); }, fire);
    piece(pWispL, 9, 5, body, [&](V2 o) { return Her(Lick(o, { 575, 430 }, t, 0.0f, wild), q); }, fire);
    piece(pWispR, 9, 8, body, [&](V2 o) { return Her(Lick(o, { 800, 395 }, t, 4.0f, wild), q); }, fire);
    piece(pTassel, 5, 5, body, [&](V2 o) {                                                                              // the ribbon under her horn swings after her
        const float d = std::hypot(o.x - 530.0f, o.y - 332.0f) / 130.0f;
        return Her(Turn(o, { 530, 332 }, d * (0.10f * std::sin(t * 3.4f - 1.5f * d) - 5.0f * q.lean + 0.16f * blast * std::sin(t * 13.0f))), q);
    }, shade);
    piece(pHer, 20, 20, body, [&](V2 o) { return Her(o, q); }, shade);
    piece(pHerRim, 20, 20, rimmed, [&](V2 o) { return Her(o, q); }, rim_light);
    {                                                                                                                   // her eyes: the first of her we see and the last
        const float open = sm(0.10f, 0.26f, t), last = 1.0f - sm(0.70f, 0.95f, out), k = open * last * cl(0.95f - 0.70f * risen + 0.62f * draw + 0.34f * flash + 0.25f * beat + 0.9f * sm(0.1f, 0.5f, out));
        for (int i = 0; i < 2; ++i) {
            const V2 e = Her(i ? kEyeR : kEyeL, q);
            p.sprite(pRound, e, 54, 26, i ? -0.18f : 0.18f, kViolet, 0.50f * k * fl);
            p.sprite(pRound, e, 19, 13, 0, kBlue, 0.75f * k);
            p.sprite(pRound, e, 8, 8, 0, kPale, 0.80f * k);
        }
    }
    {                                                                                                                   // under her reaching hand something kindles
        const V2 h = Her(kHand, q);
        const float k = (0.75f * risen + 0.25f * burn) * live;
        p.sprite(pRound, { h.x, h.y + 70 }, 300, 110, 0, kViolet, 0.40f * k * fl);
        for (int i = 0; i < 3; ++i) Billow(p, 200 + i, { h.x - 60.0f + 60.0f * i, h.y + 70.0f }, 0.18f * std::sin(t * 3.0f + i), 0.50f + 0.2f * blast, 0.42f + 0.2f * blast, t, 0.60f * k, kWhite);
    }

    // ---- the weapon: it drinks the fire, then stands in it
    p.sprite(pRound, core, 380, 340, 0, kViolet, (0.25f * sm(0.8f, 1.0f, risen) + 0.55f * draw + 0.45f * burn) * fl * live * 0.85f);
    p.sprite(pRound, core, 120, 130, 0.2f, kPale, (0.34f * draw + 0.6f * flash) * fl * live);
    if (draw > 0.02f) for (int i = 0; i < 70; ++i) {
        const float life = 0.36f + 0.20f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 71 + i;
        const float a = rnd(9, n) * 2 * kPi + 2.0f * f, r = mix(700.0f + 900.0f * rnd(10, n), 50.0f, f * f), s = 7.0f + 6.0f * rnd(11, n);
        const V2 o{ core.x + std::cos(a) * r, core.y + 60.0f + std::sin(a) * r * 0.85f };
        p.sprite(pRound, o, s * (1.6f + 4.5f * f), s * 0.6f, a + 1.15f, i % 3 ? kViolet : kBlue, 0.85f * draw * sm(0.0f, 0.25f, f) * sm(1.0f, 0.85f, f) * p.inside(o, true));
    }
    if (draw > 0.02f) for (int i = 0; i < 12; ++i) {                                                                    // the ground's fire torn loose and drunk by it
        const float ph = (t * 1.0f + rnd(65, i)) / 0.40f, f = ph - std::floor(ph), sd = i & 1 ? 1.0f : -1.0f, g = f * f;
        const V2 from{ 735.0f + sd * (420.0f + 620.0f * rnd(66, i)), 1350.0f }, o{ mix(from.x, core.x, g) + sd * 260.0f * std::sin(kPi * g), mix(from.y, core.y, g) };
        const float gone = sm(140.0f, 300.0f, std::hypot(o.x - 690.0f, o.y - 420.0f));
        Billow(p, 210 + i, o, std::atan2(core.x - o.x, o.y - core.y), 0.70f - 0.45f * g, 1.0f - 0.55f * g, t, 0.85f * draw * std::sin(kPi * f) * gone, kWhite);
    }
    if (burn > 0.0f) {
        for (int i = 0; i < 90; ++i) {
            const float a = rnd(31, i) * 2 * kPi, go = (0.4f + 0.9f * rnd(32, i)) * (1.0f - std::exp(-after * 3.6f));
            const V2 o{ core.x + std::cos(a) * (60.0f + 1500.0f * go), core.y + 80.0f + std::sin(a) * (60.0f + 1100.0f * go) + 220.0f * after * after };
            p.sprite(pRound, o, 7.0f + 34.0f * std::exp(-after * 7.0f), 6.0f, a, i % 3 ? kViolet : kPale, 0.85f * sm(0.0f, 0.05f, hit) * (1.0f - sm(0.30f + 0.4f * rnd(33, i), 0.95f, hit)) * p.inside(o, true) * live);
        }
        p.sprite(pRound, core, 1900, 1600, 0, { 0.62f, 0.46f, 1.0f }, 0.24f * flash * flash * live);
    }
    nova(true);
    for (int i = 0; i < 9; ++i) {                                                                                       // it seethes low before her seat
        const float x = mix(-330.0f, 1800.0f, (i + 0.6f * rnd(90, i)) / 9.0f), off = (x - 735.0f) / 1060.0f, s = 0.85f + 0.35f * rnd(92, i) + 0.12f * beat + 0.35f * burn * std::fabs(off);
        Billow(p, 90 + i, { x - 120.0f * off * draw, 1400.0f - 130.0f * std::fabs(off) + 18.0f * std::sin(t * 1.7f + i) }, 0.12f * off, s * 1.25f, s * 0.75f, t, 0.75f * (risen - 0.5f * draw) * live, mix(mid, kWhite, cl(0.8f * beat + blast)));
    }
    for (int i = 0; i < 60; ++i) {                                                                                      // sparks that rise
        const float life = 1.0f + 0.8f * rnd(21, i), ph = t / life + rnd(22, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ mix(left + 150, right - 150, rnd(23, n)) + 22.0f * std::sin(t * 3.0f + n), mix(1450.0f, 300.0f, rnd(24, n)) - (260.0f + 420.0f * burn) * f };
        p.sprite(pRound, o, 4.5f + 4.0f * rnd(25, n), 4.5f, 0, i % 3 ? kViolet : kBlue, 0.75f * cl(0.10f + heat * 1.3f) * std::sin(kPi * f) * p.inside(o, true));
    }

    // ---- miasma in layers: it crawls to her over the ground, is thrown off by the thrust and closes over her at the end
    const Tint lit = mix(kSoot, kGlow, cl(heat));
    Haze(p, 31, 11, t, left, right, 1400, ground + 60, 900 * unit, 190 * unit, 2.4f, kSoot, lit, 0.95f * sm(0.0f, 0.3f, t) * (0.25f + 0.75f * live), -160.0f * draw + 420.0f * blast);
    Haze(p, 37, 7, t * 1.5f, left, right, 1150, 1420, 780 * unit, 90 * unit, 1.8f, mix(kSoot, kGlow, 0.35f), { 0.30f, 0.15f, 0.50f }, 0.34f * cl(risen + burn) * live, -260.0f * draw + 520.0f * blast);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::miasma
