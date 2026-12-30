// ui/signature_zorgaalt.cpp: Zorga, Necromancer of Woe, on his throne. He sits large in a dark red room, and only the cross on
// his staff glimmers. He lifts it, and all the mist of the room is wheeled round into the cross until it blazes. Then he
// strikes it down: a wave of cold light bursts over the floor and through the room, mist is thrown to every side, and the
// souls of the dead tower up round the throne in great winding columns. The mist takes him, the cross last.
#include "signature_zorgaalt.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::zorgaalt {
namespace {
using namespace pen;
#include "zorgaalt_parts.inc"

constexpr float kNear = 0.92f;                         // he is near
constexpr float kStrike = 1.62f;                       // the staff comes down
constexpr float kLeave = 2.88f;                        // the mist closes
constexpr V2 kSeat{ 470, 1080 }, kCross{ 378, 350 }, kFoot{ 178, 1545 }, kAxis{ -0.165f, 0.986f };
constexpr Tint kRed{ 0.62f, 0.06f, 0.12f }, kIce{ 0.74f, 0.94f, 1.0f };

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
    float bob = 0, lean = 0, lift = 0, tilt = 0;       // he and the throne; how far the staff is up along itself, and its turn on its foot
    V2 shake{};
};
V2 Throne(V2 p, const Pose& q) { return { p.x + q.shake.x, p.y + q.shake.y }; }
// He is one solid piece in his seat and only leans a little.
V2 Him(V2 p, const Pose& q) {
    const float up = sm(1130.0f, 760.0f, p.y);
    p = Turn(p, kSeat, q.lean * up);
    return Throne({ p.x, p.y + q.bob * up }, q);
}
// The staff with the hand that holds it.
V2 Staff(V2 p, const Pose& q) {
    p = Turn(p, kFoot, q.tilt);
    return Throne({ p.x - kAxis.x * q.lift, p.y - kAxis.y * q.lift }, q);
}
// The souls of the dead: a great column of them leaves the floor beside the throne, winds up round it and leans in over his head.
void Soul(const Pen& p, int i, float f, float t, V2 foot, V2 to, float wide, Tint a, Tint b, float alpha) {
    if (f <= 0.02f || alpha <= 0.004f) return;
    const float side = foot.x > to.x ? 1.0f : -1.0f, r = std::fabs(foot.x - to.x), up = 1.0f - std::pow(1.0f - cl(f), 2.2f);
    const V2 way[] = { { foot.x, foot.y + 160.0f }, { foot.x + side * 90.0f, foot.y - 200.0f }, { foot.x - side * 30.0f, foot.y - 560.0f }, { to.x + side * (0.80f * r + 40.0f), to.y + 260.0f }, { to.x + side * 0.62f * r, to.y - 90.0f }, { to.x + side * 0.30f * r, to.y - 330.0f } };
    // it is made of rolling mist, puff on puff, that climbs and turns; two strands wind through it
    for (int k = 0; k < 15; ++k) {
        const float ph = k / 15.0f + t * 0.60f, g = ph - std::floor(ph), e = g * up, w = std::sin(e * 9.0f - t * 5.0f + i * 1.3f) * wide * 0.30f;
        const int n = (int)std::floor(ph) * 17 + k;
        V2 o = Along(way, 6, e); o.x += w;
        const float near_ = std::exp(-std::hypot(o.x - 378.0f, o.y - 350.0f) / 620.0f), r = wide * mix(1.35f, 0.85f, e) * (0.75f + 0.5f * rnd(83, n));
        p.sprite(pCloud0 + n % 3, o, r, r * 0.95f, 6.28f * rnd(84, n) + side * 1.6f * g, mix(a, b, cl(1.75f * near_ * (0.55f + 0.6f * rnd(85, n)))), alpha * (0.40f + 0.42f * near_) * sm(0.0f, 0.10f, g) * sm(1.0f, 0.70f, g) * sm(0.02f, 0.2f, f));
    }
    for (int s = 0; s < 2; ++s) {
        constexpr int kN = 30;
        V2 v[kN];
        for (int k = 0; k < kN; ++k) {
            const float e = up * k / (kN - 1), w = std::sin(e * 11.0f - t * 6.5f + s * 2.1f + i * 1.3f) * (0.20f + 0.80f * e);
            v[k] = Along(way, 6, e); v[k].x += w * wide * 0.42f; v[k].y += 24.0f * std::cos(e * 8.0f - t * 5.0f + s);
        }
        Strip(p, pVeil, v, kN, alpha * sm(0.02f, 0.15f, f) * 0.52f, [&](float k, float& wd, float& e) {
            const float run = 0.5f + 0.5f * std::sin(k * 9.0f - t * 13.0f + s * 2.0f + i);
            wd = wide * (s ? 0.62f : 0.85f) * mix(1.0f, 0.55f, k) * (0.82f + 0.30f * run); e = sm(0.0f, 0.10f, k) * sm(0.0f, 0.34f, 1.0f - k) * (0.62f + 0.38f * run);
            return mix(a, b, 0.30f + 0.70f * run * k);
        }, false);
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kStrike, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.72f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.78f, out);
    const float come = sm(0.12f, kNear, t), lift = sm(kNear + 0.02f, kStrike - 0.20f, t), down = sm(-0.10f, 0.0f, hit), draw = lift * (1.0f - down), flash = hit > 0.0f ? std::exp(-hit * 4.6f) : 0.0f, burn = sm(0.0f, 0.13f, hit);
    float beat = 0.0f;
    for (const float at : { 0.10f, 0.25f, 0.62f, 0.78f, 1.14f, 1.30f }) if (t > at) beat = std::max(beat, sm(0.0f, 0.05f, t - at) * std::exp(-(t - at - 0.05f) * 6.0f));
    const float last = 1.0f - sm(0.78f, 0.98f, out), him = 1.0f - sm(0.50f, 0.86f, out);

    Pose q;
    q.t = t;
    {
        const float settle = std::exp(-after * 5.0f) * std::sin(after * 16.0f), quake = 1.2f * draw * draw + 11.0f * flash * flash;
        q.bob = 1.6f * std::sin(t * 2.2f) - 3.0f * draw + 4.0f * settle;
        q.lean = deg(0.35f) * std::sin(t * 1.4f) + deg(1.1f) * draw - deg(0.8f) * burn * std::exp(-after * 2.4f);
        q.lift = 62.0f * lift * (1.0f - std::pow(down, 1.6f)) + 3.0f * std::sin(t * 2.0f) * (1.0f - down) * come + 7.0f * std::max(settle, 0.0f);
        q.tilt = deg(1.9f) * draw + deg(0.7f) * settle;
        q.shake = { 0.6f * quake * std::sin(t * 83.0f), quake * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.660f + 0.060f * come - 0.022f * draw * draw + 0.095f * sm(-0.05f, 0.09f, hit) + 0.030f * flash + 0.018f * sm(0.0f, 1.2f, hit) - 0.026f * close;
    p.midx = 440.0f; p.midy = mix(745.0f, 690.0f, sm(-0.05f, 0.10f, hit));
    p.ox = bx; p.oy = ds.y * 0.5f;
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, kNight, dim);
    p.show = vis;

    const V2 cross = Staff(kCross, q), foot = Staff(kFoot, q);
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- his room: dark red, sinking as he draws, and turned blue by the blow
    const float room = (0.20f + 0.26f * sm(0.05f, 0.6f, t) + 0.44f * come) * (1.0f - 0.45f * draw) * (1.0f - 0.72f * burn) * live, cold = (0.10f + 0.16f * come + 0.16f * draw + 0.26f * burn) * live;
    Air(p, pRound, { 450, 760 }, 2000, 1500, kRed, 0.40f * room);
    Air(p, pRound, { 450, 520 }, 1000, 900, { 0.80f, 0.12f, 0.16f }, 0.26f * room);
    Air(p, pRound, { 450, 900 }, 2100, 1500, { 0.05f, 0.18f, 0.48f }, 0.62f * cold);
    Air(p, pRound, { 430, 560 }, 1150, 1000, { 0.10f, 0.34f, 0.86f }, (0.16f * burn + 0.38f * flash) * live);
    Haze(p, 5, 8, t * 0.8f, left + 170, right - 170, ground - 450, top + 180, 820, 260, 3.2f, mix({ 0.16f, 0.02f, 0.05f }, kDeep, burn), mix({ 0.40f, 0.05f, 0.10f }, mix(kDeep, kBlue, 0.5f), burn), 0.42f * std::max(room, cold), 300.0f * flash, true);
    Shafts(p, 311, 12, cross, after, 1300, { 0.24f, 0.62f, 1.0f }, 0.38f * burn * (1.0f - 0.50f * sm(0.5f, 1.2f, hit)) * live);
    Ground(p, t, bx, 0.30f * cold + 0.16f * come * live + 0.55f * burn * live, live, 260.0f * flash, false);
    const Tint dusky = mix({ 0.15f, 0.025f, 0.06f }, { 0.03f, 0.10f, 0.28f }, cl(burn + 0.6f * lift)), lit = mix({ 0.55f, 0.10f, 0.16f }, { 0.28f, 0.62f, 1.0f }, cl(burn + 0.8f * lift));
    const float blaze = (0.30f * come + 0.45f * draw + 0.70f * burn + 0.45f * flash) * live;
    Billow(p, 21, 15, t, { 440, 760 }, 1250, 600, 290, 560, 2.4f, { 0, -190 }, cross, 700, blaze, dusky, lit, (0.44f + 0.36f * come) * (1.0f - 0.72f * sm(0.05f, 0.45f, hit)) * live);
    Blast(p, 501, 22, (hit - 0.02f) / 0.90f, cross, 1650, 0.74f, 430, { 0.34f, 0.66f, 1.0f }, 0.62f);
    // the dead tower up behind the throne
    const auto souls = [&](int from, int to, float alpha) {
        static constexpr float kAt[7][2] = { { 560, 215 }, { -560, 215 }, { 1010, 250 }, { -1010, 250 }, { 340, 260 }, { -340, 260 }, { 1240, 300 } };
        for (int i = from; i < to; ++i) Soul(p, i, (hit - 0.03f - 0.035f * i) / 0.42f, t, { 440.0f + kAt[i][0], ground - 20.0f }, { 440.0f, 120.0f }, kAt[i][1], { 0.06f, 0.20f, 0.56f }, lit, alpha * live * (1.0f - 0.4f * close));
    };
    souls(0, 4, 0.95f);

    // ---- what light falls on him: the red room, a little of the night, and the cross
    const float seen = 0.13f + 0.08f * sm(0.1f, 0.6f, t) + 0.46f * come - 0.20f * draw + 0.24f * burn + 0.14f * flash;
    const float fire = (0.12f + 0.30f * beat * (1.0f - lift) + 0.16f * come + 0.52f * draw * (0.86f + 0.14f * std::sin(t * 23.0f)) + burn * (0.66f + 0.05f * std::sin(t * 11.0f))) * sm(0.02f, 0.2f, t);
    const auto shade = [&](V2 at, Tint& c, float dark) {
        const float d = std::hypot(at.x - cross.x, at.y - cross.y), g = (0.62f * fire * std::exp(-d / 340.0f) + 0.50f * flash * std::exp(-d / 620.0f) + 0.16f * burn * sm(1000.0f, 1560.0f, at.y)) * live;
        const float k = seen * (1.0f - 0.20f * sm(1100.0f, 1560.0f, at.y)), warm = 1.0f - burn;
        c = { cl((k * mix(0.92f, 1.08f, warm) + 0.42f * g) * dark * live), cl((k * mix(1.02f, 0.90f, warm) + 0.82f * g) * dark * live), cl((k * mix(1.18f, 1.00f, warm) + 1.10f * g) * dark * live) };
    };
    const auto draws = [&](int id, int nx, int ny, float dark, float alpha, auto&& move) { p.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, dark); }); };
    p.sprite(pRound, Throne({ 450, 760 }, q), 760, 1250, 0, mix({ 0.55f, 0.07f, 0.12f }, { 0.08f, 0.32f, 0.88f }, burn), 0.30f * std::max(room, cold));   // the throne stands out against the dark
    { const float e = std::min(1.3f, fire * (1.0f + 0.5f * flash)) * last; p.sprite(pRound, cross, 1150, 1100, 0, { 0.05f, 0.22f, 0.72f }, 0.52f * e); p.sprite(pRound, cross, 620, 600, 0, kBlue, 0.60f * e); p.sprite(pRound, cross, 330, 330, 0, kPale, 0.60f * e); }
    draws(pThrone, 8, 14, 0.84f, 1.0f, [&](V2 o) { return Throne(o, q); });
    draws(pArm, 3, 5, 1.0f, 1.0f, [&](V2 o) { return Staff(o, q); });
    draws(pBody, 8, 18, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });
    if (hit > -0.10f && hit < 0.05f) {                                           // it falls so fast that it leaves its shadow
        Pose b = q; b.lift += 34.0f * (1.0f - sm(-0.02f, 0.05f, hit));
        draws(pStaff, 5, 16, 0.8f, 0.26f, [&](V2 o) { return Staff(o, b); });
    }
    draws(pStaff, 6, 20, 1.0f, 1.0f, [&](V2 o) { return Staff(o, q); });
    draws(pFoot, 4, 3, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });

    // ---- the cross
    p.part(pCross, 6, 8, kWhite, cl(fire) * last, [&](V2& o, float&, Tint& c) { o = Staff(o, q); c = { cl(0.80f + flash), 1.0f, 1.0f }; });
    const float shine = std::min(1.3f, fire * (1.0f + 0.5f * flash)) * last;
    p.sprite(pRound, cross, 210, 210, 0, kPale, 0.46f * shine); p.sprite(pRound, cross, 72, 72, 0, { 0.92f, 0.99f, 1.0f }, 0.80f * shine);
    for (int i = 0; i < 4; ++i) {
        const float a = deg(99.0f) + i * kPi * 0.5f + q.tilt, l = (i == 0 ? 420.0f : 300.0f) * (0.45f + 0.80f * flash + 0.05f * std::sin(t * 9.0f + i));
        p.sprite(pRound, { cross.x + std::cos(a) * l * 0.38f, cross.y + std::sin(a) * l * 0.38f }, l, 44, a, kPale, 0.46f * (burn + 0.5f * draw) * shine);
    }
    // while he holds it up the whole room is wheeled round into it
    {
        const float since = std::max(0.0f, t - kNear + 0.06f), run = since * (0.9f + 1.2f * since), call = sm(0.0f, 0.22f, since) * (1.0f - sm(-0.10f, 0.0f, hit));
        Drawn(p, 401, 15, 1.0f + run, cross, 1700, 50, 2.0f, 1.0f, 320, dusky, lit, 0.66f * call);
        Drawn(p, 411, 14, 1.3f + 1.2f * run, cross, 1600, 16, 1.7f, 1.0f, 130, kBlue, kPale, 0.74f * call);
        Drawn(p, 431, 8, 0.62f * after + 0.4f, cross, 900, 170, 3.2f, 1.0f, 190, { 0.08f, 0.26f, 0.62f }, lit, 0.46f * sm(0.10f, 0.45f, hit) * live);          // and after the blow it wheels round it still
    }

    // ---- the blow: light bursts from the staff's foot and runs out over the floor
    if (hit > 0.0f && hit < 0.75f) {
        const float f = hit / 0.75f, far = 1.0f - (1.0f - f) * (1.0f - f), fade = (1.0f - f) * (1.0f - f);
        const V2 o{ foot.x + 60.0f, std::min(foot.y, ground - 30.0f) };
        Air(p, pRound, o, mix(300.0f, 2900.0f, far), mix(160.0f, 620.0f, far), { 0.30f, 0.70f, 1.0f }, 0.62f * fade);
        Air(p, pRound, cross, mix(200.0f, 1700.0f, far), mix(200.0f, 1500.0f, far), { 0.26f, 0.64f, 1.0f }, 0.34f * fade);
        for (int i = 0; i < 9; ++i) {
            const float way = i & 1 ? 1.0f : -1.0f, d = (90.0f + 90.0f * i) * far;
            p.sprite(pMist0 + i % 3, { o.x + way * d, o.y - 40.0f - 190.0f * std::sin(kPi * 0.6f * f) * (0.5f + 0.5f * rnd(71, i + 40)) }, 240.0f + 260.0f * f, 130.0f + 130.0f * f, way * 0.25f, mix(kBlue, kPale, 0.4f), 0.50f * std::sin(kPi * std::min(1.0f, f * 1.05f)));
        }
        for (int i = 0; i < 30; ++i) {
            const float a = -kPi * (0.08f + 0.84f * rnd(61, i)), d = (110.0f + 760.0f * rnd(62, i)) * (1.0f - std::exp(-f * 3.4f));
            const V2 s{ o.x + std::cos(a) * d, o.y + std::sin(a) * d * 0.8f + 120.0f * f * f };
            p.sprite(pRound, s, 9, 9, 0, i % 3 ? kPale : kIce, 0.85f * sm(0.02f, 0.14f, f) * (1.0f - f) * p.inside(s, true));
        }
    }
    Blast(p, 521, 16, hit / 1.0f, { foot.x + 120.0f, ground - 70.0f }, 1900, 0.26f, 500, { 0.30f, 0.62f, 1.0f }, 0.62f);
    Billow(p, 81, 12, t * 1.1f, { 440, ground - 60.0f }, 1300, 130, 260, 480, 2.1f, { 160, -80 }, { 440, ground - 150.0f }, 900, 0.9f * blaze, dusky, lit, (0.36f + 0.24f * come) * live);
    Ground(p, t, bx, 0.24f * cold + 0.14f * come * live + 0.46f * burn * live, sm(0.0f, 0.3f, t) * live, 380.0f * flash, true);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 170, right - 170, ground - 90, top + 210, 800, 350, 1.6f, { 0.02f, 0.06f, 0.18f }, { 0.05f, 0.14f, 0.36f }, 0.72f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::zorgaalt
