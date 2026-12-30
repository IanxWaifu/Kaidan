// ui/signature_wraithlord.cpp: Zorga, Wraithlord of Invictus. He hangs huge and black in the mist, only the ember in his hood
// alight, and great chains run from him out into the night. He drinks through them: light and mist are torn in along every
// link, and he bows under it. Then he hauls. All of it breaks out of him, his mantle of mist rears up behind him, the mist
// bursts with violet light where his chains go down into it, and wraiths of torn smoke rise at his back. The mist takes him, the ember last.
#include "signature_wraithlord.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::wraithlord {
namespace {
using namespace pen;
#include "wraithlord_parts.inc"

constexpr float kDrink = 0.42f;                        // the chains begin to feed him
constexpr float kHaul = 1.50f;                         // he hauls
constexpr float kLeave = 2.86f;                        // the mist closes
constexpr V2 kHip{ 690, 620 }, kElbow{ 712, 322 }, kShoulder{ 285, 470 };
constexpr V2 kFist[2] = { { 648, 106 }, { 414, 744 } };                          // the raised one, the low one
constexpr V2 kEmber{ 416, 244 };
constexpr Tint kViolet{ 0.60f, 0.16f, 0.98f }, kPink{ 0.98f, 0.30f, 0.92f }, kHot{ 1.0f, 0.86f, 1.0f };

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

// The colours the necromancer's cards share: black-blue night, and cold spirit light.
constexpr Tint kWhite{ 1, 1, 1 }, kNight{ 0.004f, 0.016f, 0.047f }, kDeep{ 0.05f, 0.16f, 0.46f }, kBlue{ 0.12f, 0.42f, 0.92f }, kPale{ 0.40f, 0.74f, 1.0f };
// Their ground: a bank of mist right across the screen that burns from within, slowly rolling. `push` throws it aside.
void Ground(const Pen& p, float t, float bx, float light, float alpha, float push, bool front) {
    if (alpha <= 0.003f) return;
    const float ds = ImGui::GetIO().DisplaySize.x, k = p.size * p.u, left = p.midx - bx / k, right = p.midx + (ds - bx) / k, foot = p.below(), w = 0.418f / p.size;
    if (!front) Haze(p, 47, 11, t, left, right, foot + 20 * w, foot - 270 * w, 760 * w, 230 * w, 2.6f, mix(kNight, kDeep, 0.35f + 0.65f * light), mix(kDeep, kBlue, 0.75f * light), 0.85f * alpha, push);
    for (int i = 0; i < 14; ++i) {
        if (front != (i % 4 == 1)) continue;
        const float way = i & 1 ? 1.0f : -1.0f, f = rnd(81, i) + i / 14.0f + way * t * 0.018f + 2.0f, x = mix(left - 200 * w, right + 200 * w, f - std::floor(f)), live = 0.78f + 0.22f * std::sin(t * 1.9f + i * 2.3f), h = mix(190.0f, 350.0f, rnd(82, i)) * (0.85f + 0.30f * live) * w;
        const float e = sm(left, left + 260 * w, x) * sm(right, right - 260 * w, x);
        p.sprite(pRound, { x, foot + 30 * w }, 560 * w, h * 1.35f, 0, { 0.05f, 0.34f, 1.0f }, 0.52f * light * live * e * alpha);
        p.sprite(pRound, { x + 60 * way * w, foot + 50 * w }, 330 * w, h * 0.72f, 0, { 0.24f, 0.68f, 1.0f }, 0.62f * light * live * e * alpha);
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
struct Pose {
    float t = 0;
    float rise = 0, sway = 0, lean = 0, breath = 0, wild = 0;
    float arm[2]{};                                    // turned from the painted pose
    V2 shake{};
};
// Him: he hangs in the air. Head, chest and mantle are one solid piece; below the hip he trails like smoke.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float low = sm(640.0f, 1440.0f, at.y), rag = sm(240.0f, 80.0f, at.x) * sm(400.0f, 330.0f, at.y);
    p.y += rag * (7.0f + 12.0f * q.wild) * std::sin(q.t * 5.0f - at.x * 0.030f); p.x += rag * 5.0f * std::sin(q.t * 4.2f - at.y * 0.04f);
    p = Turn(p, kHip, q.lean * (1.0f - 1.9f * low));
    p.x += low * low * (46.0f * std::sin(q.t * 2.3f - low * 1.5f) - 60.0f * q.lean / deg(6.0f)) + q.sway;
    p.y += q.rise - 6.0f * q.breath * sm(560.0f, 300.0f, at.y);
    return { p.x + q.shake.x, p.y + q.shake.y };
}
V2 Held(V2 p, V2 root, float turn, const Pose& q) {
    const V2 o = Him(root, q);
    p = Turn(p, root, turn + q.lean);
    return { o.x + p.x - root.x, o.y + p.y - root.y };
}
// The arms: hand and forearm are solid, the long rags of the sleeves come after them.
V2 Arm(V2 p, const Pose& q, int i) {
    const V2 root = i ? kShoulder : kElbow;
    const float d = i ? sm(170.0f, -230.0f, p.x) : sm(800.0f, 1250.0f, p.x);
    p.y += d * (13.0f + 26.0f * q.wild) * std::sin(q.t * 4.4f - std::fabs(p.x - root.x) * 0.0075f) + (i ? 30.0f : -30.0f) * d * d * q.wild;
    return Held(p, root, q.arm[i], q);
}


// A chain along the n points of `v`: every link lies along it as one hard thing. `light(s)` is how brightly it burns s along it.
template <class F>
void Chain(const Pen& p, const V2* v, int n, float size, float phase, float seen, float alpha, bool large, bool fade, F&& light) {
    if (alpha <= 0.004f) return;
    const float pitch = 142.0f * size;
    for (int over = 0; over < 2; ++over) {                                       // the links seen from the side lie over the open ones
        float gone = 0.0f, next = pitch * (0.5f + phase);
        int k = 0;
        for (int i = 0; i + 1 < n; ++i) {
            const float dx = v[i + 1].x - v[i].x, dy = v[i + 1].y - v[i].y, d = std::hypot(dx, dy);
            while (d > 0.01f && next <= gone + d) {
                const float f = (next - gone) / d;
                const V2 o{ v[i].x + dx * f, v[i].y + dy * f };
                if ((k & 1) == over) {
                    const float b = cl(light(next)), a = fade ? p.inside(o, true) : 1.0f, turn = std::atan2(dy, dx) + 0.10f * (rnd(k, 7) - 0.5f), s = seen * (0.90f + 0.2f * rnd(k, 3));
                    const Tint c = mix({ 0.50f * s, 0.55f * s, 0.86f * s }, { 1.0f, 0.90f, 1.0f }, b);
                    if (b > 0.05f && k % 3 == 1) p.sprite(pRound, o, pitch * 2.6f, pitch * 1.25f, turn, kViolet, 0.50f * b * a * alpha);
                    Set(p, large ? (over ? pSideL : pRingL) : (over ? pSide : pRing), o, turn, size, c, alpha * a);
                }
                next += pitch; ++k;
            }
            gone += d;
        }
    }
}
// How a chain hangs from a to b: `sag` down, and a wave that runs along it.
void Hang(V2* v, int n, V2 a, V2 b, float sag, float wave, float t) {
    const float dx = b.x - a.x, dy = b.y - a.y, d = std::max(std::hypot(dx, dy), 1.0f);
    for (int i = 0; i < n; ++i) {
        const float k = (float)i / (n - 1), h = std::sin(kPi * k), w = wave * h * std::sin(k * 9.0f - t * 13.0f);
        v[i] = { a.x + dx * k - dy / d * w, a.y + dy * k + dx / d * w + 4.0f * sag * k * (1.0f - k) };
    }
}
// A wraith: one tall torn cloth of smoke. It hangs from its crest, and slow waves run down it that grow toward the ragged foot. Nothing is in it.
void Wraith(const Pen& p, int id, V2 o, float tall, float wide, float t, float seed, Tint c, float alpha) {
    if (alpha <= 0.004f) return;
    const float w = kPart[id][2] * kPart[id][6], h = kPart[id][3] * kPart[id][6];
    const auto cloth = [&](float grow, float a, Tint tone) {
        p.part(id, 8, 16, tone, a, [&](V2& v, float& e, Tint&) {
            const float x = (v.x - kPart[id][4]) / w - 0.5f, y = (v.y - kPart[id][5]) / h, wave = std::sin(t * 2.3f - y * 4.2f + seed), side = std::sin(t * 1.5f - y * 6.0f + x * 3.0f + 2.0f * seed);
            v = { o.x + x * wide * grow * (1.0f + 0.16f * y * side) + wide * 0.26f * y * y * wave, o.y + (y - 0.06f) * tall * grow + 0.035f * tall * y * side };
            e = p.inside(v, false);
        });
    };
    cloth(1.0f, alpha, c); cloth(1.10f, 0.35f * alpha, c);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kHaul, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.74f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.80f, out);
    const float wake = sm(0.05f, 0.60f, t), strain = sm(kDrink, kHaul - 0.10f, t) * (1.0f - sm(-0.04f, 0.03f, hit)), pull = sm(-0.07f, 0.12f, hit), flash = hit > 0.0f ? std::exp(-hit * 4.2f) : 0.0f, burn = sm(0.0f, 0.12f, hit);
    // The ember in the hood beats, faster as he fills, and blazes as he hauls.
    float beat = 0.0f;
    for (const float at : { 0.10f, 0.25f, 0.56f, 0.69f, 0.94f, 1.05f, 1.22f, 1.32f }) if (t > at) beat = std::max(beat, sm(0.0f, 0.04f, t - at) * std::exp(-(t - at - 0.04f) * 7.0f));
    const float ember = (0.34f * sm(0.03f, 0.25f, t) + 0.50f * beat * (1.0f - burn) + 0.30f * strain + burn * (0.70f + 0.42f * flash + 0.07f * std::sin(t * 17.0f))) * (1.0f - sm(0.80f, 0.98f, out));

    Pose q;
    q.t = t;
    {
        const float settle = std::exp(-after * 4.2f) * std::sin(after * 13.0f), quake = 4.0f * strain * strain * strain + 17.0f * flash * flash + 0.8f * burn * live;
        q.breath = std::sin(t * 2.5f) + 2.5f * strain;
        q.rise = 40.0f + 70.0f * strain - 66.0f * pull + 14.0f * settle + 9.0f * std::sin(t * 1.9f) + 40.0f * close;
        q.sway = -20.0f * strain + 12.0f * pull + 6.0f * std::sin(t * 1.5f);
        q.lean = deg(2.0f) * (1.0f - pull) + deg(6.0f) * strain - deg(4.0f) * pull * (0.55f + 0.45f * std::exp(-after * 2.5f)) + deg(0.8f) * std::sin(t * 1.7f) + deg(1.4f) * settle;
        // Both fists are dragged down while the chains strain, then the one is thrown up and the other out.
        q.arm[0] = deg(82.0f) * (1.0f - pull) + deg(18.0f) * strain - deg(8.0f) * settle - deg(4.0f) * pull + deg(1.4f) * std::sin(t * 2.2f) + deg(14.0f) * close + deg(0.9f) * strain * std::sin(t * 61.0f);
        q.arm[1] = -deg(20.0f) * (1.0f - pull) - deg(14.0f) * strain + deg(15.0f) * pull * (0.6f + 0.4f * std::exp(-after * 3.0f)) + deg(6.0f) * settle + deg(1.5f) * std::sin(t * 2.0f + 1.0f) - deg(10.0f) * close;
        q.wild = 0.35f + 0.25f * strain + 1.1f * sm(-0.06f, 0.05f, hit) * std::exp(-after * 1.3f);
        q.shake = { quake * std::sin(t * 83.0f), quake * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.610f + 0.105f * sm(0.0f, 1.40f, t) - 0.022f * strain * strain + 0.200f * sm(-0.05f, 0.10f, hit) + 0.040f * flash + 0.032f * sm(0.0f, 1.3f, hit) - 0.030f * close;
    p.midx = 590.0f; p.midy = mix(735.0f, 556.0f, sm(-0.05f, 0.14f, hit));
    p.ox = bx; p.oy = ds.y * 0.5f;
    dl->PushTexture(pic);
    const float dim = 0.94f * vis;
    p.dark(pRound, kNight, dim);
    p.show = vis;

    const V2 fist[2] = { Arm(kFist[0], q, 0), Arm(kFist[1], q, 1) }, eye = Him(kEmber, q), core = Him({ 455, 400 }, q);
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);
    const Tint lit = mix(kBlue, { 0.62f, 0.34f, 1.0f }, 0.35f + 0.40f * burn), dusky{ 0.035f, 0.075f, 0.22f };

    // ---- the night behind him; what he has drunk breaks out of him in violet
    const float dusk = (0.22f + 0.26f * wake + 0.22f * strain + 0.26f * burn) * live;
    Air(p, pRound, { 600, 720 }, 1650, 1200, { 0.05f, 0.16f, 0.46f }, 0.66f * dusk);
    Air(p, pRound, core, 860, 820, { 0.14f, 0.26f, 0.86f }, (0.30f * wake + 0.40f * strain + 0.18f * burn) * live);
    Air(p, pRound, core, 1350, 1100, { 0.36f, 0.10f, 0.74f }, (0.20f * burn + 0.36f * flash) * live);
    Billow(p, 21, 13, t, { 600, 620 }, 900, 480, 210, 420, 2.4f, { 0, -130 }, core, 520, 0.62f * wake + 0.55f * strain + 0.34f * burn + 0.5f * flash, dusky, lit, (0.46f + 0.34f * wake) * live);
    Shafts(p, 131, 11, core, after, 1300, { 0.52f, 0.24f, 1.0f }, 0.34f * burn * (1.0f - 0.55f * sm(0.5f, 1.2f, hit)) * live);

    // ---- his mantle of mist: long tatters off his shoulders, that rear up behind him when he hauls
    for (int i = 0; i < 12; ++i) {
        static constexpr float kOut[12][3] = { { -172, 1050, 300 }, { -8, 1080, 300 }, { -148, 1180, 340 }, { -30, 1200, 340 }, { -126, 1080, 360 }, { -54, 1100, 360 }, { -106, 860, 300 }, { -74, 880, 300 }, { 166, 900, 280 }, { 12, 920, 280 }, { -138, 900, 240 }, { -42, 900, 240 } };
        const float way = i & 1 ? 1.0f : -1.0f, late = 0.022f * (i / 2), up = sm(-0.04f + late, 0.34f + late, hit), low = deg(74.0f) * way * (1.0f - up) * -1.0f;
        const V2 from = Him({ i & 1 ? 610.0f : 330.0f, 300.0f + 26.0f * (i / 2) }, q);
        const float open = (0.26f + 0.16f * wake + 0.12f * strain) * (1.0f - up) + up * (1.0f + 0.10f * flash - 0.12f * close);
        Tatter(p, from, deg(kOut[i][0]) + low * -0.55f, kOut[i][1], kOut[i][2] * (0.75f + 0.35f * up), way * -0.55f * up + way * 0.35f * (1.0f - up), t, rnd(301, i), open, dusky, lit, (0.60f * wake + 0.24f * strain + 0.16f * burn) * live * (1.0f - 0.5f * close));
    }

    Blast(p, 501, 22, hit / 0.90f, core, 1200, 0.74f, 330, mix(kBlue, { 0.66f, 0.40f, 1.0f }, 0.7f), 0.62f);              // behind him: he stands black before it

    // ---- three wraiths come up slowly behind him
    for (int i = 0; i < 3; ++i) {
        static constexpr float kUp[3][5] = { { 60, 20, 1180, 800, 0.03f }, { 1090, 90, 1150, 760, 0.10f }, { -330, 230, 980, 640, 0.20f } };
        const float x = hit - kUp[i][4], e = sm(0.0f, 0.40f, x) * live * (1.0f - 0.5f * close), climb = 1.0f - std::exp(-std::max(x, 0.0f) * 3.0f);
        Wraith(p, pShroud0 + i, { kUp[i][0] + 30.0f * std::sin(t * 1.3f + 2.0f * i), mix(ground + 60.0f, kUp[i][1], climb) - 50.0f * std::max(x, 0.0f) }, kUp[i][2], kUp[i][3], t, 1.7f * i, i == 2 ? Tint{ 0.34f, 0.36f, 1.0f } : Tint{ 0.50f, 0.36f, 1.0f }, (i == 2 ? 0.66f : 0.84f) * e);
    }

    // ---- the great chains that run into his back. Through them he drinks from his dead; when he hauls it all goes back out
    for (int i = 0; i < 5; ++i) {
        constexpr int kN = 46;
        static constexpr float kFar[5][5] = { { -1, 60, 60, 0.50f, 380 }, { 1, 40, 70, 0.50f, 420 }, { -1, 1080, 110, 0.60f, 520 }, { 1, 1130, 120, 0.60f, 560 }, { 1, 560, 60, 0.42f, 470 } };
        V2 v[kN];
        const bool west = kFar[i][0] < 0;
        const V2 far{ west ? left - 90.0f : right + 90.0f, kFar[i][1] + 26.0f * std::sin(t * 1.3f + i) }, back = Him({ west ? 455.0f : 530.0f, kFar[i][4] - (west ? 70.0f : 0.0f) }, q);
        const float ring = 7.0f * strain + 58.0f * std::exp(-after * 3.4f) * sm(-0.05f, 0.05f, hit), len = std::hypot(far.x - back.x, far.y - back.y);
        Hang(v, kN, far, back, kFar[i][2] * (1.0f - 0.80f * strain) * (1.0f - 0.35f * burn) + 12.0f, ring + 5.0f, west ? t : -t);
        Chain(p, v, kN, kFar[i][3], 0.23f * i, 0.24f + 0.22f * wake + 0.16f * burn, vis * live, true, false, [&](float s) {
            const float in = (t - kDrink) * 1.55f + 0.21f * i, run = (in - std::floor(in)) * (len + 500.0f), gone = len - after * 3400.0f;
            return 0.92f * strain * std::exp(-std::pow((s - run) / 260.0f, 2.0f)) + burn * (0.95f * std::exp(-std::pow((s - gone) / 420.0f, 2.0f)) + 0.34f * sm(gone - 100.0f, gone + 300.0f, s) + 0.10f * std::sin(t * 9.0f - s * 0.004f)) + 0.20f * strain * sm(0.3f * len, len, s);
        });
    }
    Drawn(p, 401, 18, t, core, 1300, 90, 1.3f, 1.35f, 230, kDeep, mix(kPale, { 0.80f, 0.50f, 1.0f }, 0.5f), 1.0f * sm(kDrink, kDrink + 0.35f, t) * (1.0f - sm(-0.06f, 0.02f, hit)));
    Ground(p, t, bx, 0.36f * dusk + 0.20f * wake * live + 0.42f * burn * live, live, 260.0f * flash, false);

    // ---- what light falls on him: the night, the ember, and the power in him and in his chains
    const float seen = 0.22f + 0.26f * wake + 0.18f * strain + 0.38f * burn + 0.20f * flash, him = 1.0f - sm(0.50f, 0.86f, out);
    const auto shade = [&](V2 at, Tint& c, float dark) {
        const float de = std::hypot(at.x - eye.x, at.y - eye.y), warm = 0.44f * ember * std::exp(-de * de / (270.0f * 270.0f));
        float hold = 0.0f;
        for (int i = 0; i < 2; ++i) { const float d = std::hypot(at.x - fist[i].x, at.y - fist[i].y); hold += std::exp(-d / 300.0f); }
        hold = hold * (0.14f * strain + 0.36f * burn + 0.44f * flash) + 0.22f * strain * std::exp(-std::hypot(at.x - core.x, at.y - core.y) / 300.0f);
        const float k = seen * (1.0f - 0.45f * sm(760.0f, 1350.0f, at.y));
        c = { cl((k * 0.98f + 0.80f * warm + 0.66f * hold) * dark * live), cl((k * 1.00f + 0.28f * warm + 0.40f * hold) * dark * live), cl((k * 1.20f + 0.80f * warm + 1.00f * hold) * dark * live) };
    };
    const auto body = [&](int id, int nx, int ny, float dark, float alpha, auto&& move) { p.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, dark); }); };

    // ---- where the chains out of his fists go down into the mist, and it bursts with their light
    const V2 deep[2] = { { 1390.0f, ground + 210.0f }, { -190.0f, ground + 210.0f } }, sunk[2] = { { mix(fist[0].x, deep[0].x, 0.78f), ground - 130.0f }, { mix(fist[1].x, deep[1].x, 0.62f), ground - 130.0f } };
    for (int i = 0; i < 2; ++i) {
        const float x = hit - 0.10f - 0.05f * i, e = sm(0.0f, 0.06f, x) * (0.42f + 0.62f * std::exp(-std::max(x, 0.0f) * 3.4f) + 0.05f * std::sin(t * 11.0f + i)) * live;
        Air(p, pRound, sunk[i], 760, 520, { 0.50f, 0.16f, 1.0f }, 0.85f * e); Air(p, pRound, sunk[i], 360, 280, { 0.78f, 0.36f, 1.0f }, 0.80f * e); Air(p, pRound, sunk[i], 130, 105, kHot, 0.70f * e);
        Blast(p, 541 + i, 12, x / 0.85f, sunk[i], 560, 0.72f, 260, { 0.70f, 0.42f, 1.0f }, 0.66f);
    }

    // ---- himself, and the chains out of his fists
    constexpr int kN = 34;
    V2 way[kN];
    const float jerk = 60.0f * sm(-0.05f, 0.03f, hit) * std::exp(-after * 5.0f), hum = 4.0f + 8.0f * strain;
    const auto run = [&](float late) { return [=](float s) { const float at = (after - late) * 3600.0f, in = 1700.0f - 2300.0f * ((t - kDrink) * 1.7f - std::floor((t - kDrink) * 1.7f)); return ((hit > late ? 0.95f * std::exp(-std::pow(std::max(s - at, 0.0f) / 160.0f, 2.0f)) * (0.46f + 0.54f * std::exp(-std::max(at - s, 0.0f) / 1500.0f)) : 0.0f) + 0.95f * strain * std::exp(-std::pow((s - in) / 210.0f, 2.0f)) + 0.24f * strain * std::exp(-s / 260.0f)) * live; }; };
    const float iron = 0.30f + 0.18f * wake + 0.22f * burn;
    p.sprite(pRound, Him({ 540, 560 }, q), 620, 860, 0, mix({ 0.08f, 0.24f, 0.80f }, { 0.36f, 0.20f, 0.95f }, burn), 0.34f * dusk + 0.16f * flash);                 // he stands out against the night
    body(pBody, 16, 26, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });
    {
        const V2 foot[2] = { { mix(1230.0f, deep[0].x, pull), ground + 260.0f }, { mix(40.0f, deep[1].x, pull), ground + 260.0f } };
        for (int i = 0; i < 2; ++i) {
            Hang(way, kN, fist[i], foot[i], 90.0f * (1.0f - strain) * (1.0f - pull) + 8.0f, hum + jerk, t + i);
            Chain(p, way, kN, 0.42f, 0.0f, iron, him, false, false, run(0.0f));
        }
        const float slack = 190.0f - 130.0f * pull + 60.0f * strain;             // the one he wears across him, from fist to fist
        Hang(way, kN, fist[0], fist[1], slack, hum * 0.6f + 0.6f * jerk, -t);
        Chain(p, way, kN, 0.36f, 0.0f, iron, him, false, false, run(0.05f));
    }
    body(pArmL, 14, 9, 1.0f, 1.0f, [&](V2 o) { return Arm(o, q, 1); });
    if (hit > -0.07f && hit < 0.12f) {                                           // it goes up so fast that it leaves its shadow
        Pose b = q; b.arm[0] += deg(26.0f) * (1.0f - sm(0.02f, 0.12f, hit));
        body(pArmR, 12, 8, 0.8f, 0.30f, [&](V2 o) { return Arm(o, b, 0); });
    }
    body(pArmR, 16, 10, 1.0f, 1.0f, [&](V2 o) { return Arm(o, q, 0); });
    for (int i = 0; i < 2; ++i) {
        const float e = (0.34f * strain + 0.46f * burn + 0.70f * flash) * live;
        p.sprite(pRound, fist[i], 260, 250, 0, kViolet, 0.62f * e); p.sprite(pRound, fist[i], 96, 92, 0, kHot, 0.46f * e * e);
    }
    // the ember in his hood
    p.sprite(pRound, eye, 330, 350, 0, { 0.80f, 0.12f, 0.62f }, 0.36f * ember);
    p.sprite(pRound, eye, 104, 132, 0.25f, kPink, 0.66f * ember);
    p.sprite(pRound, { eye.x - 3, eye.y - 4 }, 46, 62, 0.25f, kHot, 0.54f * ember * ember);

    // ---- the haul: all that mist breaks out of him at once, and rolls away over the floor
    if (hit > 0.0f && hit < 1.0f) {
        const float f = hit / 0.80f, r = mix(200.0f, 1300.0f, 1.0f - (1.0f - cl(f)) * (1.0f - cl(f)));
        Air(p, pRound, core, r, r * 0.86f, { 0.66f, 0.36f, 1.0f }, 0.22f * (1.0f - cl(f)) * (1.0f - cl(f)));
        Blast(p, 521, 14, hit / 1.0f, { 600, ground - 60.0f }, 1300, 0.26f, 380, mix(kBlue, { 0.60f, 0.40f, 1.0f }, 0.45f), 0.50f);
        for (int i = 0; i < 40; ++i) {
            const float g = cl(hit / 0.8f), a = 2.0f * kPi * rnd(61, i), d = (120.0f + 900.0f * rnd(62, i)) * (1.0f - std::exp(-g * 3.6f));
            const V2 o{ mix(fist[i & 1].x, sunk[i & 1].x, rnd(63, i)) + std::cos(a) * d * 0.7f, mix(fist[i & 1].y, sunk[i & 1].y, rnd(63, i)) + std::sin(a) * d * 0.6f + 200.0f * g * g };
            p.sprite(pRound, o, 8, 8, 0, i % 3 ? kPink : kHot, 0.85f * sm(0.0f, 0.1f, g) * (1.0f - g) * p.inside(o, true));
        }
    }

    // ---- mist before him: he goes over into it from the hip down
    Billow(p, 81, 12, t * 1.1f, { 640, ground - 70.0f }, 950, 110, 200, 380, 2.1f, { 130, -60 }, { core.x, ground - 200.0f }, 800, 0.30f * wake + 0.20f * strain + 0.62f * burn + 0.4f * flash, dusky, lit, (0.50f + 0.24f * wake) * live);
    Ground(p, t, bx, 0.30f * dusk + 0.18f * wake * live + 0.32f * burn * live, sm(0.0f, 0.3f, t) * live, 380.0f * flash, true);
    if (close > 0.0f) { Haze(p, 57, 10, t * 1.3f, left + 160, right - 160, ground - 80, top + 200, 720, 320, 1.6f, { 0.02f, 0.06f, 0.18f }, { 0.07f, 0.10f, 0.32f }, 0.66f * close * live, 0.0f, true); Billow(p, 91, 10, t * 1.4f, { 600, 620 }, 620, 440, 220, 420, 1.3f, { 0, -120 }, eye, 420, 0.8f, dusky, lit, 0.62f * close * live); }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::wraithlord
