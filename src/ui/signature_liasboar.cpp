// ui/signature_liasboar.cpp: Necroticrypt - Liasboar the Devourer. In teal dark two small eyes and an open maw glow. Then the
// maw begins to pull: from all sides light and mist are torn into it in one raging whirl, faster and faster, his robe and the
// whole picture are dragged along, his belly swells and the world goes dark round him. He roars, the light breaks out, and he
// feeds on: stream after stream races into the maw without a break, until the mist takes him, the maw last.
#include "signature_liasboar.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::liasboar {
namespace {
using namespace pen;
#include "liasboar_parts.inc"

constexpr float kPull = 0.34f;                         // the maw begins to pull
constexpr float kNear = 0.88f;                         // he is near
constexpr float kRoar = 1.62f;                         // he roars
constexpr float kLeave = 2.84f;                        // the mist closes
constexpr V2 kMaw{ 1093, 140 }, kHip{ 1150, 720 }, kElbowL{ 934, 470 }, kElbowR{ 1418, 296 };
constexpr Tint kIce{ 0.80f, 1.0f, 1.0f };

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

// A point on the smooth line through n points, k from 0 to 1.
V2 Along(const V2* c, int n, float k) {
    const float at = cl(k) * (n - 1);
    const int i = std::min((int)at, n - 2);
    const float f = at - i;
    const V2 a = c[std::max(i - 1, 0)], b = c[i], d = c[i + 1], e = c[std::min(i + 2, n - 1)];
    const auto one = [f](float a, float b, float c, float d) { return 0.5f * (2 * b + (c - a) * f + (2 * a - 5 * b + 4 * c - d) * f * f + (3 * b - a - 3 * c + d) * f * f * f); };
    return { one(a.x, b.x, d.x, e.x), one(a.y, b.y, d.y, e.y) };
}
// A piece whose numbers are measured from its own middle or root: set down at `o`, turned, `size` times as large.
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }

// The colours: black-teal night, and the light of souls.
constexpr Tint kWhite{ 1, 1, 1 }, kNight{ 0.003f, 0.020f, 0.032f }, kDeep{ 0.03f, 0.18f, 0.27f }, kBlue{ 0.08f, 0.52f, 0.66f }, kPale{ 0.36f, 0.90f, 0.95f };
// Their ground: a bank of mist right across the screen that burns from within, slowly rolling. `push` throws it aside.
void Ground(const Pen& p, float t, float bx, float light, float alpha, float push, bool front) {
    if (alpha <= 0.003f) return;
    const float ds = ImGui::GetIO().DisplaySize.x, k = p.size * p.u, left = p.midx - bx / k, right = p.midx + (ds - bx) / k, foot = p.below(), w = 0.418f / p.size;
    if (!front) Haze(p, 47, 11, t, left, right, foot + 20 * w, foot - 270 * w, 760 * w, 230 * w, 2.6f, mix(kNight, kDeep, 0.35f + 0.65f * light), mix(kDeep, kBlue, 0.75f * light), 0.85f * alpha, push);
    for (int i = 0; i < 14; ++i) {
        if (front != (i % 4 == 1)) continue;
        const float way = i & 1 ? 1.0f : -1.0f, f = rnd(81, i) + i / 14.0f + way * t * 0.018f + 2.0f, x = mix(left - 200 * w, right + 200 * w, f - std::floor(f)), live = 0.78f + 0.22f * std::sin(t * 1.9f + i * 2.3f), h = mix(190.0f, 350.0f, rnd(82, i)) * (0.85f + 0.30f * live) * w;
        const float e = sm(left, left + 260 * w, x) * sm(right, right - 260 * w, x);
        p.sprite(pRound, { x, foot + 30 * w }, 560 * w, h * 1.35f, 0, { 0.03f, 0.44f, 0.60f }, 0.52f * light * live * e * alpha);
        p.sprite(pRound, { x + 60 * way * w, foot + 50 * w }, 330 * w, h * 0.72f, 0, { 0.18f, 0.78f, 0.88f }, 0.62f * light * live * e * alpha);
    }
    if (front) Haze(p, 41, 8, t * 1.1f, left, right, foot + 60 * w, foot - 90 * w, 700 * w, 170 * w, 2.2f, mix(kNight, kDeep, 0.5f), mix(kDeep, kBlue, 0.45f * light), 0.60f * alpha, push);
}
// Shafts of soft light out of `o`, turning slowly: narrow there, wider and fainter the further they go.
void Shafts(const Pen& p, int seed, int count, V2 o, float t, float reach, Tint c, float alpha) {
    if (alpha <= 0.004f) return;
    const float *m = kPart[pRound], w = ImGui::GetIO().DisplaySize.x;
    for (int i = 0; i < count; ++i) {
        const float k = rnd(seed, i), a = 2.0f * kPi * (i + 0.25f + 0.5f * k) / count + 0.075f * t * (i & 1 ? 1.0f : -1.0f), live = 0.70f + 0.30f * std::sin(t * 2.1f + k * 9.0f), len = reach * mix(0.60f, 1.0f, rnd(seed + 1, i)), to = reach * mix(0.040f, 0.105f, k), ca = std::cos(a), sa = std::sin(a);
        p.part(pRound, 4, 6, c, alpha * live, [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, f = (v.y - m[5]) / (m[3] * m[6]), b = x * mix(14.0f, to, f);
            v = { o.x + ca * len * f - sa * b, o.y + sa * len * f + ca * b };
            const float q = p.at(v).x;
            e = sm(0.0f, 0.06f, f) * std::pow(1.0f - f, 1.2f) * sm(0.0f, 0.10f * w, q) * sm(w, 0.90f * w, q);
        });
    }
}
// A strip of the picture laid along the n points of `v`. tint(k, width, strength) gives how it looks there.
template <class F>
void Strip(const Pen& p, int id, const V2* v, int n, float alpha, F&& tint, bool fade = true, float from = 0.0f, float span = 1.0f) {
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
        const float u = (s[0] + 0.5f + (s[2] - 1.0f) * (from + span * k)) / kAtlasW;
        w *= 0.5f;
        p.dl->PrimWriteVtx(p.at({ v[i].x + dy / d * w, v[i].y - dx / d * w }), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at({ v[i].x - dy / d * w, v[i].y + dx / d * w }), { u, v1 }, col);
    }
}
// Billowing mist with body. Each puff is born, swells, turns and thins out; the nearer it is to `lamp`, the more of its light it takes.
void Billow(const Pen& p, int seed, int count, float t, V2 o, float rx, float ry, float r0, float r1, float life, V2 drift, V2 lamp, float reach, float burn, Tint dark, Tint lit, float alpha) {
    if (alpha <= 0.004f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.3f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 37 + i;
        const float way = rnd(seed + 1, n) < 0.5f ? -1.0f : 1.0f, r = mix(r0, r1, std::sqrt(f)) * (0.75f + 0.5f * rnd(seed + 2, n));
        const V2 at{ o.x + rx * (2.0f * rnd(seed + 3, n) - 1.0f) + drift.x * (f - 0.4f), o.y + ry * (2.0f * rnd(seed + 4, n) - 1.0f) + drift.y * (f - 0.4f) };
        const float g = cl(burn * std::exp(-std::hypot(at.x - lamp.x, at.y - lamp.y) / reach));
        p.sprite(pCloud0 + n % 3, at, r * way, r * 0.74f, 6.28f * rnd(seed + 5, n) + way * 0.7f * f, mix(dark, lit, g), alpha * std::pow(std::sin(kPi * f), 1.1f) * (0.50f + 0.50f * g));
    }
}
// Mist thrown out from `o` on every side at once: `f` 0..1 from the blow to where it is gone. `flat` presses it to the floor.
void Blast(const Pen& p, int seed, int count, float f, V2 o, float far, float flat, float r, Tint c, float alpha) {
    if (f <= 0.0f || f >= 1.0f) return;
    const float out = 1.0f - std::pow(1.0f - f, 2.6f), fade = sm(0.0f, 0.07f, f) * std::pow(1.0f - f, 1.25f);
    for (int i = 0; i < count; ++i) {
        const float a = 2.0f * kPi * (i + 0.7f * rnd(seed, i)) / count, d = far * out * (0.65f + 0.50f * rnd(seed + 1, i)), w = r * (0.6f + 0.6f * rnd(seed + 2, i)) * (0.45f + 0.85f * out);
        const V2 at{ o.x + std::cos(a) * d, o.y + std::sin(a) * d * flat };
        p.sprite(pCloud0 + i % 3, at, w * (1.0f + 0.35f * (1.0f - f)), w * 0.78f, std::atan2(std::sin(a) * flat, std::cos(a)) + 0.4f * f, c, alpha * fade);
    }
}
// Light and mist torn in toward `to` in a spiral, faster the nearer they come. `spin` is how far round they go, `speed` in runs a second.
void Drawn(const Pen& p, int seed, int count, float t, V2 to, float far, float near_, float spin, float speed, float wide, Tint a, Tint b, float alpha) {
    if (alpha <= 0.004f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t * speed + (float)i / count + 0.4f * rnd(seed, i), f = (ph - std::floor(ph)) * 1.62f;
        const int n = (int)std::floor(ph) * 41 + i;
        const float a0 = 2.0f * kPi * (i + 0.8f * rnd(seed + 1, n)) / count, w = wide * (0.55f + 0.9f * rnd(seed + 2, n)), turn = spin * (0.75f + 0.5f * rnd(seed + 3, n)), start = far * (0.80f + 0.35f * rnd(seed + 4, n));
        constexpr int kN = 24;
        V2 v[kN];
        for (int k = 0; k < kN; ++k) {
            const float g = cl(f - 0.62f * (1.0f - (float)k / (kN - 1))), r = mix(start, near_, std::pow(g, 1.7f)), h = a0 + turn * std::pow(g, 1.5f);
            v[k] = { to.x + std::cos(h) * r, to.y + std::sin(h) * r * 0.82f };
        }
        const float e0 = alpha * sm(0.04f, 0.30f, f) * (1.0f - sm(1.15f, 1.60f, f));
        Strip(p, pVeil, v, kN, e0, [&](float k, float& wd, float& e) {
            const float g = cl(f - 0.62f * (1.0f - k));
            wd = w * mix(1.9f, 0.40f, g) * mix(0.35f, 1.0f, sm(0.0f, 0.4f, k)); e = sm(0.0f, 0.45f, k) * sm(0.0f, 0.12f, 1.0f - k) * sm(0.0f, 0.22f, g) * (0.45f + 0.55f * g);
            return mix(a, b, 0.2f + 0.8f * g * k);
        }, false);
    }
}
// A long tatter of mist that streams from `o` along `angle`, curls and flutters toward its end. `open` 0..1 lets it out.
void Tatter(const Pen& p, V2 o, float angle, float len, float wide, float curl, float t, float seed, float open, Tint a, Tint b, float alpha) {
    if (open <= 0.02f || alpha <= 0.004f) return;
    constexpr int kN = 26;
    V2 v[kN];
    v[0] = o;
    for (int k = 1; k < kN; ++k) {
        const float g = (float)k / (kN - 1), h = angle + curl * g * g + (0.10f + 0.42f * g) * std::sin(t * 3.0f - g * 4.6f + seed * 6.28f), d = len * open / (kN - 1);
        v[k] = { v[k - 1].x + std::cos(h) * d, v[k - 1].y + std::sin(h) * d };
    }
    Strip(p, pVeil, v, kN, alpha, [&](float k, float& wd, float& e) {
        wd = wide * (0.35f + 0.65f * sm(0.0f, 0.35f, k)) * (1.0f - 0.45f * sm(0.6f, 1.0f, k)) * (0.6f + 0.4f * open); e = sm(0.0f, 0.12f, k) * (1.0f - sm(0.50f, 1.0f, k));
        return mix(a, b, sm(0.75f, 0.0f, k));
    }, false);
}
// Mist torn off the floor and out of the air: every puff is caught, stretched out along its way, and gone down the maw. `run` counts the rounds.
void Torn(const Pen& p, int seed, int count, float run, V2 to, float far, float spin, float wide, Tint a, Tint b, float alpha) {
    if (alpha <= 0.004f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = run + (float)i / count + 0.3f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 43 + i;
        const float a0 = 2.0f * kPi * (i + 0.8f * rnd(seed + 1, n)) / count, start = far * (0.75f + 0.45f * rnd(seed + 2, n));
        const auto at = [&](float g) { const float r = start * (1.0f - std::pow(g, 1.9f)), h = a0 + spin * std::pow(g, 1.6f); return V2{ to.x + std::cos(h) * r, to.y + std::sin(h) * r * 0.82f }; };
        const V2 o = at(f), q = at(std::min(1.0f, f + 0.02f));
        const float w = wide * (0.7f + 0.6f * rnd(seed + 3, n)) * mix(1.0f, 0.16f, f * f);
        p.sprite(pCloud0 + n % 3, o, w * (1.15f + 0.55f * f), w * mix(0.85f, 0.60f, f), std::atan2(q.y - o.y, q.x - o.x), mix(a, b, f), alpha * sm(0.0f, 0.22f, f) * sm(1.0f, 0.90f, f));
    }
}
struct Pose {
    float t = 0;
    float bob = 0, lean = 0, swell = 0, drag = 0, arm[2]{};      // the arm on our left, the raised one
    V2 shake{};
};
// Him: head, neck and shoulders are one solid piece; the belly swells, the hem of the robe swings a little.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float belly = sm(270.0f, 450.0f, at.y) * sm(800.0f, 600.0f, at.y), low = sm(680.0f, 920.0f, at.y) * sm(1000.0f, 1060.0f, at.x) * sm(1360.0f, 1290.0f, at.x);
    p.x += (at.x - 1150.0f) * 0.050f * q.swell * belly;
    p.y += 9.0f * q.swell * belly * sm(300.0f, 700.0f, at.y);
    p.x += low * 9.0f * std::sin(q.t * 2.6f - at.y * 0.012f + at.x * 0.01f);
    // The pull has his robe: it is dragged up toward the maw and beats in the draught. Head and shoulders stand.
    const float cloth = q.drag * sm(420.0f, 860.0f, at.y), side = q.drag * sm(120.0f, 330.0f, std::fabs(at.x - 1150.0f)) * sm(330.0f, 480.0f, at.y);
    p.y -= 26.0f * cloth + 16.0f * side; p.x += (1130.0f - at.x) * (0.10f * cloth + 0.05f * side) + cloth * 13.0f * std::sin(q.t * 38.0f - at.y * 0.022f + at.x * 0.013f);
    const float up = sm(860.0f, 560.0f, at.y);
    p = Turn(p, kHip, q.lean * up);
    return { p.x + q.shake.x, p.y + q.bob * up + q.shake.y };
}
V2 Arm(V2 p, const Pose& q, int i) {
    const V2 root = i ? kElbowR : kElbowL, o = Him(root, q);
    p = Turn(p, root, q.arm[i] + q.lean);
    return { o.x + p.x - root.x, o.y + p.y - root.y };
}

// The streams, each from far off to his maw: where it runs, when it comes, how wide it is.
struct Stream { V2 way[7]; float from, wide, heavy; };
constexpr Stream kStream[] = {
    { { { -460, 920 }, { 480, 540 }, { 770, 400 }, { 960, 332 }, { 1072, 296 }, { 1072, 226 }, { 1086, 160 } }, 0.66f, 86, 1.00f },
    { { { 2560, 1060 }, { 1740, 720 }, { 1500, 566 }, { 1300, 520 }, { 1120, 440 }, { 1074, 300 }, { 1088, 166 } }, 0.74f, 92, 1.00f },
    { { { 2620, 470 }, { 1760, 610 }, { 1500, 540 }, { 1330, 390 }, { 1200, 290 }, { 1124, 220 }, { 1102, 160 } }, 0.86f, 70, 0.90f },
    { { { -40, -460 }, { 560, 40 }, { 760, 210 }, { 900, 268 }, { 1010, 262 }, { 1068, 214 }, { 1088, 160 } }, 0.96f, 62, 0.80f },
    { { { 640, 1420 }, { 860, 900 }, { 985, 740 }, { 990, 560 }, { 1046, 400 }, { 1084, 260 }, { 1094, 170 } }, 0.90f, 66, 0.72f },
    { { { 2120, 1440 }, { 1620, 900 }, { 1430, 660 }, { 1290, 540 }, { 1180, 380 }, { 1112, 250 }, { 1098, 170 } }, 1.02f, 60, 0.72f },
};
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kRoar, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.72f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.78f, out), him = 1.0f - sm(0.48f, 0.84f, out), last = 1.0f - sm(0.78f, 0.98f, out);
    const float come = sm(0.14f, kNear + 0.03f, t), gorge = sm(kPull + 0.10f, kNear + 0.16f, t) * (1.0f - sm(-0.05f, 0.03f, hit)), pull = gorge * mix(0.45f, 1.0f, sm(kNear - 0.2f, kRoar - 0.08f, t)), burst = sm(-0.05f, 0.11f, hit), flash = hit > 0.0f ? std::exp(-hit * 4.4f) : 0.0f, burn = sm(0.0f, 0.13f, hit);
    float beat = 0.0f;
    for (const float at : { 0.10f, 0.25f, 0.66f, 0.82f }) if (t > at) beat = std::max(beat, sm(0.0f, 0.05f, t - at) * std::exp(-(t - at - 0.05f) * 6.0f));
    const float maw = (0.20f * sm(0.02f, 0.25f, t) + 0.36f * beat * (1.0f - gorge) + 0.20f * come + 0.42f * gorge * (0.84f + 0.16f * std::sin(t * 21.0f)) + burn * (0.46f + 0.30f * flash + 0.06f * std::sin(t * 13.0f))) * last;

    Pose q;
    q.t = t;
    {
        const float settle = std::exp(-after * 4.4f) * std::sin(after * 15.0f), quake = 6.5f * pull * pull * pull + 13.0f * flash * flash + 1.5f * burn * live, wave = std::sin(t * 2.1f);
        q.drag = pull;
        q.swell = 0.25f * wave + 1.25f * gorge - 0.55f * burst * std::exp(-after * 2.0f) + 0.5f * burn * std::sin(t * 4.2f) * 0.6f;
        q.bob = 2.5f * wave + 15.0f * gorge - 13.0f * burst + 5.0f * settle + 12.0f * close;
        q.lean = deg(0.5f) * std::sin(t * 1.3f) - deg(3.4f) * pull + deg(1.2f) * burst * std::exp(-after * 1.6f) + deg(0.5f) * settle;
        // Both arms are drawn in as he gorges himself and flung wide as he roars.
        q.arm[0] = deg(9.0f) * (1.0f - come) + deg(19.0f) * pull + deg(1.0f) * pull * std::sin(t * 47.0f) - deg(9.0f) * burst * (0.55f + 0.45f * std::exp(-after * 2.2f)) - deg(2.5f) * settle + deg(1.4f) * std::sin(t * 1.9f);
        q.arm[1] = deg(10.0f) * (1.0f - come) - deg(13.0f) * gorge + deg(9.0f) * burst * (0.55f + 0.45f * std::exp(-after * 2.2f)) + deg(2.5f) * settle + deg(1.2f) * std::sin(t * 2.1f + 1.0f);
        q.shake = { quake * std::sin(t * 83.0f), quake * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.690f + 0.240f * come + 0.125f * pull * pull + 0.070f * sm(-0.05f, 0.09f, hit) + 0.024f * flash + 0.016f * sm(0.0f, 1.2f, hit) - 0.030f * close;
    p.midx = 1150.0f; p.midy = 470.0f;
    p.ox = bx; p.oy = ds.y * (mix(0.50f, 0.525f, come) + 0.055f * pull * pull);
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, kNight, dim);
    p.show = vis;

    const V2 mouth = Him(kMaw, q);
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- the hall behind him, pale with mist, so that he stands black against it; it sinks as he feeds
    const float hall = (0.22f + 0.22f * sm(0.05f, 0.6f, t) + 0.34f * come - 0.26f * gorge + 0.34f * burn + 0.20f * flash) * live;
    Air(p, pRound, { 1150, 520 }, 1500, 1050, { 0.04f, 0.26f, 0.36f }, 0.74f * hall);
    Air(p, pRound, { 1130, 330 }, 800, 680, { 0.10f, 0.52f, 0.64f }, 0.46f * hall);
    Air(p, pRound, { 1150, 800 }, 1300, 420, { 0.12f, 0.58f, 0.70f }, 0.36f * hall);
    Haze(p, 5, 8, t * 0.8f, left + 110, right - 110, ground - 330, top + 110, 520, 165, 3.2f, kDeep, mix(kDeep, kBlue, 0.6f), 0.42f * hall, 240.0f * flash, true);
    Shafts(p, 911, 13, mouth, after, 900, { 0.30f, 0.86f, 0.94f }, 0.36f * burn * (1.0f - 0.55f * sm(0.5f, 1.2f, hit)) * live);
    Ground(p, t, bx, 0.30f * hall + 0.16f * come * live + 0.42f * burn * live, live, 190.0f * flash, false);

    // ---- the pull: everything in the hall is torn into him, in one whirl that runs faster and faster until he roars. After the
    // roar it goes on at full speed to the end. `sped` is how far it has all run.
    const float since = cl((t - kPull) / (kRoar - kPull)) * (kRoar - kPull), sped = since * (0.75f + 1.0f * since) + 2.2f * after;
    const float whirl = sm(0.0f, 0.26f, t - kPull) * (1.0f - sm(-0.07f, 0.02f, hit)), feed = sm(0.05f, 0.24f, hit) * him;
    Air(p, pRound, mouth, 900, 760, { 0.06f, 0.46f, 0.56f }, 0.34f * whirl + 0.14f * feed);
    Torn(p, 611, 24, 1.7f * sped, mouth, 1300, 2.3f, 380, mix(kDeep, kBlue, 0.55f), mix(kBlue, kPale, 0.55f), 0.36f * whirl + 0.16f * feed);
    Drawn(p, 631, 16, 1.0f + 1.7f * sped, mouth, 1450, 40, 2.3f, 1.0f, 330, kDeep, mix(kBlue, kPale, 0.4f), 0.62f * whirl + 0.26f * feed);
    Drawn(p, 641, 26, 1.0f + 1.9f * sped, mouth, 1500, 20, 2.1f, 1.0f, 120, mix(kDeep, kBlue, 0.7f), kPale, 0.86f * whirl + 0.40f * feed);

    // ---- the streams that cross before him. Each is a chain of gusts, one hard behind the other, that race down its way into the maw.
    constexpr int kCount = (int)std::size(kStream);
    const auto stream = [&](int i, float alpha) {
        constexpr int kN = 30, kGusts = 4;
        const Stream& s = kStream[i];
        if (alpha <= 0.004f) return;
        for (int j = 0; j < kGusts; ++j) {
            const float ph = 0.95f * sped + (float)j / kGusts + 0.37f * i, f = (ph - std::floor(ph)) * 1.50f;      // where its head is; the tail comes 0.5 behind
            const int n = (int)std::floor(ph) * 7 + j;
            V2 v[kN];
            for (int k = 0; k < kN; ++k) {
                const float g = cl(f - 0.50f * (1.0f - (float)k / (kN - 1))), e = g * (0.55f + 0.45f * g), free = sm(0.0f, 0.3f, 1.0f - e), on = sm(0.55f, 0.95f, e);
                const V2 o = Along(s.way, 7, e);
                v[k] = { o.x + free * (60.0f * (rnd(701 + i, n) - 0.5f) + 26.0f * std::sin(e * 9.0f + n)) + on * (mouth.x - kMaw.x), o.y + free * (90.0f * (rnd(711 + i, n) - 0.5f) + 30.0f * std::sin(e * 8.0f + 2.0f * n)) + on * (mouth.y - kMaw.y) };
            }
            Strip(p, pVeil, v, kN, alpha * s.heavy * sm(0.02f, 0.20f, f) * (1.0f - sm(1.25f, 1.48f, f)), [&](float k, float& wd, float& e) {
                const float g = cl(f - 0.50f * (1.0f - k));
                wd = s.wide * (j & 1 ? 2.0f : 1.45f) * mix(1.40f, 0.34f, g) * mix(0.30f, 1.0f, sm(0.0f, 0.5f, k)); e = sm(0.0f, 0.40f, k) * sm(0.0f, 0.28f, g) * (f < 1.0f ? sm(0.0f, 0.14f, 1.0f - k) : 1.0f) * (0.60f + 0.40f * g);
                return mix(kBlue, kIce, 0.15f + 0.70f * k * g);
            }, false);
        }
    };

    // ---- what light falls on him: a little of the hall, and the maw with all that runs into it
    const float seen = 0.10f + 0.09f * sm(0.1f, 0.6f, t) + 0.66f * come - 0.20f * gorge + 0.26f * burn + 0.14f * flash;
    const auto shade = [&](V2 at, Tint& c, float dark) {
        const float d = std::hypot(at.x - mouth.x, (at.y - mouth.y - 60.0f) * 0.75f), g = (0.55f * maw * std::exp(-d / 230.0f) + 0.40f * flash * std::exp(-d / 520.0f)) * live, k = seen * (1.0f - 0.50f * sm(430.0f, 860.0f, at.y));
        c = { cl((k * 0.96f + 0.34f * g) * dark * live), cl((k * 1.02f + 0.92f * g) * dark * live), cl((k * 1.06f + 1.00f * g) * dark * live) };
    };
    const auto draws = [&](int id, int nx, int ny, float alpha, auto&& move) { p.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float& a, Tint& c) { a *= 1.0f - 0.88f * sm(790.0f, 930.0f, o.y); o = move(o); shade(o, c, 1.0f); }); };
    draws(pArmL, 5, 4, 1.0f, [&](V2 o) { return Arm(o, q, 0); });
    draws(pBody, 18, 20, 1.0f, [&](V2 o) { return Him(o, q); });
    if (hit > -0.06f && hit < 0.10f) {                                           // the claw is flung out so fast that it leaves its shadow
        Pose b = q; b.arm[1] -= deg(9.0f) * (1.0f - sm(0.0f, 0.10f, hit));
        draws(pArmR, 4, 6, 0.26f, [&](V2 o) { return Arm(o, b, 1); });
    }
    draws(pArmR, 5, 8, 1.0f, [&](V2 o) { return Arm(o, q, 1); });

    // what he has swallowed glows through his belly
    const float full = (0.55f * gorge + 0.26f * burn + 0.30f * flash) * live;
    p.sprite(pRound, Him({ 1130, 400 }, q), 270, 240, 0, { 0.10f, 0.62f, 0.70f }, 0.40f * full);
    p.sprite(pRound, Him({ 1096, 250 }, q), 110, 170, 0, { 0.24f, 0.84f, 0.90f }, 0.34f * full);
    for (int i = 0; i < kCount; ++i) stream(i, 0.80f * (i < 3 ? std::max(whirl, feed) : whirl + 0.75f * feed));
    // some of it comes round before him, straight down his throat
    Drawn(p, 671, 11, 1.0f + 2.1f * sped, mouth, 1550, 8, 1.5f, 1.0f, 84, kBlue, kIce, 0.74f * whirl + 0.52f * feed);
    Torn(p, 681, 9, 1.8f * sped + 0.3f, mouth, 1500, 1.7f, 340, kBlue, kPale, 0.26f * whirl + 0.10f * feed);

    // ---- eyes and maw
    p.part(pMaw, 6, 8, kWhite, cl(1.25f * maw + 0.12f * come) * last, [&](V2& o, float&, Tint&) { o = Him(o, q); });
    p.sprite(pRound, mouth, 210, 230, 0, kBlue, 0.46f * maw); p.sprite(pRound, { mouth.x + 2, mouth.y + 8 }, 74, 96, 0, kPale, 0.42f * maw * maw);
    for (const V2 e : { V2{ 1057, 93 }, V2{ 1092, 78 } }) p.sprite(pRound, Him(e, q), 24, 17, 0.1f, kIce, 0.50f * maw);

    // ---- the roar: one breath of light, dust off the floor, mist thrown aside
    if (hit > 0.0f && hit < 0.75f) {
        const float f = hit / 0.75f, far = 1.0f - (1.0f - f) * (1.0f - f), fade = (1.0f - f) * (1.0f - f);
        Air(p, pRound, mouth, mix(150.0f, 1150.0f, far), mix(150.0f, 980.0f, far), { 0.34f, 0.90f, 0.96f }, 0.44f * fade);
        for (int i = 0; i < 10; ++i) {
            const float way = i & 1 ? 1.0f : -1.0f, d = (110.0f + 62.0f * i) * far;
            p.sprite(pMist0 + i % 3, { 1150.0f + way * (150.0f + d), ground - 60.0f - 170.0f * std::sin(kPi * 0.6f * f) * (0.5f + 0.5f * rnd(71, i)) }, 190.0f + 200.0f * f, 95.0f + 90.0f * f, way * 0.25f, mix(kBlue, kPale, 0.35f), 0.50f * std::sin(kPi * std::min(1.0f, f * 1.05f)));
        }
        for (int i = 0; i < 34; ++i) {
            const float a = 2.0f * kPi * rnd(61, i), d = (70.0f + 620.0f * rnd(62, i)) * (1.0f - std::exp(-f * 3.4f));
            const V2 s{ mouth.x + std::cos(a) * d, mouth.y + std::sin(a) * d * 0.8f + 130.0f * f * f };
            p.sprite(pRound, s, 6, 6, 0, i % 3 ? kPale : kIce, 0.85f * (1.0f - f) * p.inside(s, true));
        }
    }
    // his legs are lost in it
    Haze(p, 63, 9, t * 0.9f, 800, 1560, 890, 740, 330, 120, 2.8f, kDeep, mix(kDeep, kBlue, 0.55f), (0.80f + 0.14f * pull) * live, 160.0f * flash, true);
    Ground(p, t, bx, 0.26f * hall + 0.14f * come * live + 0.34f * burn * live, sm(0.0f, 0.3f, t) * live, 230.0f * flash, true);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 110, right - 110, ground - 60, top + 130, 500, 220, 1.6f, { 0.01f, 0.07f, 0.11f }, { 0.03f, 0.17f, 0.24f }, 0.72f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::liasboar
