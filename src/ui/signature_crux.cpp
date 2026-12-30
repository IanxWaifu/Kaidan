// ui/signature_crux.cpp: Crux of the Necromancer. In blue night a hooded man hangs in the air, arms drawn in, and the marks on
// his chest beat like a slow heart until his eyes wake. The cross in his staff kindles; mist from the whole night is drawn
// round into his palm, the marks fill and the staff burns ever brighter. Then the palm is thrown at us and the staff swings out
// and blazes: its light falls on him and through the mist, which bursts apart. He hangs there burning, mist wheeling round the
// staff. Then it takes him, the cross last.
#include "signature_crux.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::crux {
namespace {
using namespace pen;
#include "crux_parts.inc"

constexpr float kNear = 0.92f;                         // he is near
constexpr float kOpen = 1.66f;                         // he opens
constexpr float kLeave = 2.88f;                        // the mist closes
constexpr V2 kHip{ 902, 1060 }, kStaffArm{ 1080, 690 }, kHandArm{ 838, 690 }, kWrist{ 700, 655 };
constexpr V2 kPalm{ 652, 622 }, kCross{ 1408, 1246 }, kHeart{ 912, 800 }, kEyes{ 922, 512 };
constexpr Tint kIce{ 0.72f, 0.94f, 1.0f };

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
            wd = w * mix(1.9f, 0.40f, g) * mix(0.35f, 1.0f, sm(0.0f, 0.4f, k)); e = sm(0.0f, 0.45f, k) * sm(0.0f, 0.12f, 1.0f - k) * (0.45f + 0.55f * g);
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
    float staff = 0, reach = 0, arm = 0, palm = 1, open = 1;   // the staff arm's turn; how far the other arm is out, its turn, how near the palm is
    V2 shake{};
};
// Him: he hangs in the air. From the hip up he is one solid piece; the legs trail a little.
V2 Him(V2 p, const Pose& q) {
    const float low = sm(1120.0f, 1950.0f, p.y);
    p = Turn(p, kHip, q.lean * (1.0f - 1.7f * low));
    p.x += low * low * (22.0f * std::sin(q.t * 2.0f - low * 1.3f) - 40.0f * q.lean / deg(6.0f)) + q.sway;
    p.y += q.rise - 5.0f * q.breath * sm(1000.0f, 700.0f, p.y);
    return { p.x + q.shake.x, p.y + q.shake.y };
}
V2 Held(V2 p, V2 root, float turn, float size, const Pose& q) {
    const V2 o = Him(root, q);
    p = Turn(p, root, turn + q.lean);
    return { o.x + (p.x - root.x) * size, o.y + (p.y - root.y) * size };
}
// The staff, its gauntlet and that sleeve are one hard thing on the shoulder.
V2 Staff(V2 p, const Pose& q) { return Held(p, kStaffArm, q.staff, 1.0f, q); }
// The other arm comes toward us and goes back: it is shorter when it is drawn in.
V2 Sleeve(V2 p, const Pose& q) {
    const float d = sm(560.0f, 330.0f, p.x);
    p.y += d * (9.0f + 26.0f * q.wild) * std::sin(q.t * 4.6f + p.x * 0.012f);
    return Held(p, kHandArm, q.arm, q.reach, q);
}
V2 Hand(V2 p, const Pose& q) {
    const V2 o = Held(kWrist, kHandArm, q.arm, q.reach, q);
    p = Turn(p, kWrist, q.arm * 0.6f + q.lean);
    return { o.x + (p.x - kWrist.x) * q.reach * q.palm, o.y + (p.y - kWrist.y) * q.reach * q.palm };
}
// Cloth, hair and bones on his back: each hangs on its root, opens with him and flutters toward its end.
struct Loose { int part, nx, ny; V2 root; float turn, far, flutter, pace; bool staff; };
constexpr Loose kBack[] = {
    { pShredR, 9, 7, { 1160, 780 }, 0.34f, 360, 15, 4.4f, false }, { pShredL, 7, 8, { 730, 570 }, -0.20f, 270, 9, 4.0f, false },
    { pBoneA, 2, 2, { 1010, 500 }, 0.52f, 0, 0, 0, false }, { pBoneB, 2, 2, { 1040, 570 }, 0.40f, 0, 0, 0, false }, { pBoneD, 2, 2, { 752, 530 }, -0.36f, 0, 0, 0, false }, { pBoneE, 2, 2, { 1040, 620 }, 0.30f, 0, 0, 0, false },
    { pFlap, 6, 4, { 1225, 820 }, 0.42f, 190, 9, 5.2f, true }, { pTailL, 7, 7, { 830, 880 }, -0.26f, 260, 13, 3.8f, false }, { pTailR, 7, 8, { 1020, 890 }, 0.24f, 290, 13, 3.6f, false },
};
V2 Back(V2 p, const Loose& l, const Pose& q, int i) {
    const float dx = p.x - l.root.x, dy = p.y - l.root.y, d = std::hypot(dx, dy);
    if (l.far > 0.0f) {
        const float k = cl(d / l.far), w = k * k * l.flutter * (1.0f + 1.6f * q.wild) * std::sin(q.t * l.pace - k * 3.4f + i * 1.7f);
        p.x += -dy / std::max(d, 1.0f) * w; p.y += dx / std::max(d, 1.0f) * w;
    }
    const float turn = -l.turn * (1.0f - q.open) + deg(l.far > 0.0f ? 1.6f : 1.1f) * std::sin(q.t * 1.7f + i * 2.1f);
    if (!l.staff) return Held(p, l.root, turn, 1.0f, q);
    p = Turn(p, l.root, turn);
    return Staff(p, q);
}
V2 Hair(V2 p, const Pose& q) {
    const float k = sm(1010.0f, 1290.0f, p.x);
    p.y += k * (7.0f + 15.0f * q.wild) * std::sin(q.t * 4.2f - (p.x - 1000.0f) * 0.013f) - k * 26.0f * q.wild; p.x += k * 5.0f * std::sin(q.t * 3.1f - p.y * 0.01f);
    return Him(p, q);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kOpen, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.72f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.78f, out);
    const float come = sm(0.12f, kNear, t), kindle = sm(0.42f, 0.80f, t), draw = sm(kNear + 0.02f, kOpen - 0.14f, t) * (1.0f - sm(-0.09f, 0.02f, hit)), pull = sm(-0.09f, 0.13f, hit), flash = hit > 0.0f ? std::exp(-hit * 5.0f) : 0.0f, burn = sm(0.0f, 0.14f, hit);
    float beat = 0.0f;
    for (const float at : { 0.10f, 0.25f, 0.62f, 0.78f, 1.14f, 1.30f }) if (t > at) beat = std::max(beat, sm(0.0f, 0.05f, t - at) * std::exp(-(t - at - 0.05f) * 6.0f));
    const float last = 1.0f - sm(0.78f, 0.98f, out);

    Pose q;
    q.t = t;
    {
        const float settle = std::exp(-after * 4.4f) * std::sin(after * 13.0f), quake = 2.0f * draw * draw + 12.0f * flash * flash;
        q.breath = std::sin(t * 2.3f) + 2.2f * draw;
        q.rise = 20.0f * (1.0f - come) + 40.0f * draw - 30.0f * pull + 10.0f * settle + 12.0f * std::sin(t * 1.8f) + 26.0f * close;
        q.sway = 14.0f * draw - 10.0f * pull + 6.0f * std::sin(t * 1.4f);
        q.lean = deg(-1.5f) * draw + deg(1.2f) * pull + deg(0.9f) * std::sin(t * 1.5f) + deg(1.0f) * settle;
        const float in = 1.0f - pull;
        q.staff = deg(23.0f) * in + deg(5.0f) * draw - deg(3.0f) * pull * std::exp(-after * 2.2f) - deg(5.0f) * settle + deg(1.2f) * std::sin(t * 1.9f) + deg(9.0f) * close;
        q.reach = mix(0.80f, 1.0f, pull) - 0.08f * draw + 0.05f * flash - 0.08f * close;
        q.arm = -deg(20.0f) * in - deg(7.0f) * draw + deg(4.0f) * settle + deg(1.3f) * std::sin(t * 2.0f + 1.0f) - deg(8.0f) * close;
        q.palm = mix(0.84f, 1.12f, pull) - 0.07f * draw + 0.34f * flash + 0.012f * std::sin(t * 2.2f);
        q.open = pull * (1.0f - 0.35f * close) - 0.25f * draw + 0.10f * settle + 0.10f * flash;
        q.wild = 0.25f * come + 0.9f * sm(-0.06f, 0.05f, hit) * std::exp(-after * 1.7f);
        q.shake = { quake * std::sin(t * 83.0f), quake * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.480f + 0.050f * come - 0.018f * draw * draw + 0.085f * sm(-0.07f, 0.10f, hit) + 0.028f * flash + 0.020f * sm(0.0f, 1.2f, hit) - 0.024f * close;
    p.midx = 990.0f; p.midy = mix(1040.0f, 1010.0f, sm(-0.07f, 0.12f, hit));
    p.ox = bx; p.oy = ds.y * 0.5f;
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, kNight, dim);
    p.show = vis;

    const V2 palm = Hand(kPalm, q), cross = Staff(kCross, q), heart = Him(kHeart, q), eyes = Him(kEyes, q);
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- the night behind him, lit by what he holds
    const float dusk = (0.16f + 0.24f * sm(0.05f, 0.6f, t) + 0.30f * come + 0.24f * burn) * live;
    Air(p, pRound, { 940, 1150 }, 2700, 1950, { 0.05f, 0.18f, 0.48f }, 0.62f * dusk);
    Air(p, pRound, { 930, 780 }, 1250, 1250, { 0.12f, 0.38f, 0.90f }, 0.36f * dusk);
    if (burn > 0.0f) Air(p, pRound, cross, 1700, 1400, { 0.08f, 0.40f, 0.95f }, (0.12f * burn + 0.34f * flash) * live);
    // thick mist, and what burns in it lights it: first the palm, then the staff
    const V2 lamp{ mix(palm.x, cross.x, 0.6f + 0.4f * burn), mix(palm.y, cross.y, 0.6f + 0.4f * burn) };
    const float blaze = (0.55f * kindle + 0.55f * draw + burn * (0.74f + 0.05f * std::sin(t * 13.0f)) + 0.45f * flash) * live;
    const Tint dusky{ 0.03f, 0.10f, 0.28f }, lit{ 0.26f, 0.60f, 1.0f };
    Billow(p, 21, 16, t, { 990, 960 }, 1500, 760, 380, 720, 2.4f, { 0, -240 }, lamp, 760, 0.95f * blaze, dusky, lit, (0.44f + 0.34f * come) * live);
    Blast(p, 501, 22, hit / 0.90f, cross, 2100, 0.74f, 560, { 0.34f, 0.66f, 1.0f }, 0.62f);
    Haze(p, 5, 8, t * 0.8f, left + 220, right - 220, ground - 600, top + 240, 1100, 340, 3.2f, kDeep, mix(kDeep, kBlue, 0.5f), 0.40f * dusk, 420.0f * flash, true);
    Shafts(p, 211, 16, cross, after, 2500, { 0.30f, 0.68f, 1.0f }, 0.56f * burn * (1.0f - 0.50f * sm(0.5f, 1.2f, hit)) * live);
    Ground(p, t, bx, 0.40f * dusk + 0.30f * come * live + 0.25f * burn * live, live, 340.0f * flash, false);

    // ---- what light falls on him: a little of the night, and what the palm and the cross give
    const float seen = 0.14f + 0.08f * sm(0.1f, 0.6f, t) + 0.38f * come - 0.12f * draw + 0.28f * burn + 0.16f * flash, him = 1.0f - sm(0.50f, 0.86f, out);
    const float full = 0.55f * draw + burn, held = 0.30f * come * (0.5f + 0.5f * beat) + 0.75f * draw + burn * (0.80f + 0.20f * flash);
    const auto shade = [&](V2 at, Tint& c, float dark) {
        const float a = std::hypot(at.x - palm.x, at.y - palm.y), b = std::hypot(at.x - cross.x, at.y - cross.y);
        const float g = (0.34f * held * std::exp(-a / 260.0f) + (0.16f * kindle + 0.22f * draw + 0.58f * burn + 0.50f * flash) * std::exp(-b / 560.0f)) * live;
        const float k = seen * (1.0f - 0.25f * sm(1300.0f, 1950.0f, at.y));
        c = { cl((k * 0.94f + 0.34f * g) * dark * live), cl((k * 1.02f + 0.78f * g) * dark * live), cl((k * 1.20f + 1.05f * g) * dark * live) };
    };
    const auto draws = [&](int id, int nx, int ny, float dark, float alpha, auto&& move) { p.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, dark); }); };
    p.sprite(pRound, Him({ 930, 1000 }, q), 900, 1700, 0, { 0.08f, 0.32f, 0.88f }, 0.30f * dusk);                              // he stands out against the night
    // the staff shines: halo upon halo behind it, so that its horns and its cross stand dark and sharp in the light
    const float fire = (0.40f * kindle + 0.40f * draw * (0.85f + 0.15f * std::sin(t * 23.0f)) + burn * (0.90f + 0.10f * std::sin(t * 13.0f))) * last, shine = std::min(1.35f, fire * (1.0f + 0.35f * flash));
    p.sprite(pRound, cross, 1500, 1400, 0, { 0.05f, 0.22f, 0.72f }, 0.50f * shine);
    p.sprite(pRound, cross, 820, 800, 0, kBlue, 0.62f * shine); p.sprite(pRound, cross, 440, 440, 0, kPale, 0.66f * shine); p.sprite(pRound, cross, 230, 230, 0, { 0.80f, 0.95f, 1.0f }, 0.55f * shine);
    draws(pShaft, 2, 4, 0.92f, 1.0f, [&](V2 o) { return Staff(o, q); });
    for (int i = 0; i < (int)std::size(kBack); ++i) draws(kBack[i].part, kBack[i].nx, kBack[i].ny, 0.86f, 1.0f, [&](V2 o) { return Back(o, kBack[i], q, i); });
    draws(pBody, 6, 24, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });
    // the marks on his skin fill from the belly up; his eyes wake first and go last
    p.part(pMarks, 6, 14, kWhite, last, [&](V2& o, float& a, Tint& c) {
        const float up = cl((1010.0f - o.y) / 460.0f), eye = sm(566.0f, 540.0f, o.y), rise = sm(up - 0.22f, up + 0.10f, 1.32f * full), run = std::exp(-std::pow((up - 1.9f * after) / 0.16f, 2.0f)) * burn;
        const float mark = (0.20f + 0.70f * beat) * sm(0.05f, 0.2f, t) * (1.0f - 0.35f * come) + rise * (0.70f + 0.10f * std::sin(t * 5.0f - o.y * 0.02f)) + 0.4f * run;
        a = mix(cl(mark) * live, sm(0.34f, 0.44f, t) * (0.62f + 0.38f * std::max(draw, burn)), eye);
        c = { cl(0.80f + 0.4f * run), 1.0f, 1.0f };
        o = Him(o, q);
    });
    p.sprite(pRound, heart, 330, 520, 0, kBlue, (0.16f * beat * (1.0f - burn) + 0.24f * full) * live);
    // at the height of it they blaze: white-hot lines, light that stands off his skin and runs out from it in waves
    if (burn > 0.0f) {
        const float blaze = burn * live * (0.74f + 0.10f * std::sin(t * 7.0f) + 0.45f * flash);
        const auto marks = [&](int id, float grow, Tint c, float alpha) {
            p.part(id, 6, 10, c, cl(alpha), [&](V2& o, float& a, Tint&) {
                const float up = cl((965.0f - o.y) / 380.0f);
                a = sm(up - 0.10f, up + 0.12f, 1.25f * sm(-0.02f, 0.24f, hit));                       // they take light from the belly up
                o = Him({ kHeart.x + (o.x - kHeart.x) * grow, kHeart.y + (o.y - kHeart.y) * grow }, q);
            });
        };
        p.sprite(pRound, heart, 420, 560, 0, { 0.08f, 0.44f, 1.0f }, 0.26f * blaze);
        marks(pHalo, 1.0f, { 0.10f, 0.56f, 1.0f }, 0.72f * blaze);
        for (int i = 0; i < 3; ++i) {
            const float f = after / 0.95f - i / 3.0f, g = f - std::floor(f);
            if (f >= 0.0f) marks(pHalo, 1.0f + 0.70f * g, { 0.25f, 0.70f, 1.0f }, 0.60f * blaze * sm(0.0f, 0.12f, g) * (1.0f - g) * (1.0f - g));
        }
        marks(pHot, 1.0f, { 0.80f, 0.97f, 1.0f }, 1.1f * blaze);
    }
    p.sprite(pRound, eyes, 200, 84, 0, { 0.34f, 0.72f, 1.0f }, 0.40f * sm(0.34f, 0.44f, t) * (1.0f + 0.5f * flash) * last);
    draws(pHair, 10, 8, 1.0f, 1.0f, [&](V2 o) { return Hair(o, q); });
    draws(pSleeve, 12, 9, 1.0f, 1.0f, [&](V2 o) { return Sleeve(o, q); });

    // ---- the staff swings out so fast that it leaves its shadow; the cross in it takes fire
    if (hit > -0.08f && hit < 0.12f) {
        Pose b = q; b.staff += deg(13.0f) * (1.0f - sm(0.0f, 0.12f, hit));
        draws(pArm, 6, 8, 0.8f, 0.28f, [&](V2 o) { return Staff(o, b); });
    }
    draws(pArm, 8, 10, 1.0f, 1.0f, [&](V2 o) { return Staff(o, q); });
    p.part(pCross, 4, 5, kWhite, cl(fire), [&](V2& o, float&, Tint& c) { o = Staff(o, q); c = { cl(0.8f + flash), 1.0f, 1.0f }; });
    p.sprite(pRound, cross, 250, 250, 0, kPale, 0.40f * shine); p.sprite(pRound, cross, 84, 84, 0, { 0.92f, 0.99f, 1.0f }, 0.85f * shine);      // the white core
    for (int i = 0; i < 4; ++i) {                                                // light along the cross's four arms
        const float a = deg(56.0f) + i * kPi * 0.5f + q.staff + q.lean, l = (i == 0 ? 620.0f : i == 2 ? 400.0f : 340.0f) * (0.30f + 0.38f * burn + 0.70f * flash + 0.05f * std::sin(t * 9.0f + i));
        p.sprite(pRound, { cross.x + std::cos(a) * l * 0.42f, cross.y + std::sin(a) * l * 0.42f }, l, 48, a, kPale, 0.50f * shine);
    }
    // the shaft takes the light too, up to his hand
    for (int i = 1; i < 7; ++i) { const V2 o = Staff({ mix(kCross.x, 1232.0f, i / 6.0f), mix(kCross.y, 930.0f, i / 6.0f) }, q); p.sprite(pRound, o, 120 - 8 * i, 120 - 8 * i, 0, kBlue, 0.26f * shine * (1.0f - i / 8.0f)); }
    Drawn(p, 431, 9, 0.62f * after + 0.4f, cross, 1150, 190, 3.4f, 1.0f, 250, { 0.08f, 0.26f, 0.62f }, lit, 0.62f * sm(0.10f, 0.45f, hit) * live);          // mist wheels round it

    // ---- spirit light runs together into his palm; then the palm is thrown at us
    const float call = sm(kNear + 0.02f, kNear + 0.20f, t) * (1.0f - sm(-0.10f, 0.0f, hit));
    if (call > 0.0f) {
        const float since = t - kNear, run = since * (0.9f + 1.1f * since);
        Drawn(p, 401, 14, 1.0f + run, palm, 2300, 60, 1.9f, 1.0f, 420, dusky, lit, 0.90f * call);
        Drawn(p, 411, 14, 1.3f + 1.2f * run, palm, 2100, 20, 1.6f, 1.0f, 170, kBlue, kPale, 0.70f * call);
    }
    p.sprite(pRound, palm, 620, 560, 0, kBlue, 0.34f * held * live);
    draws(pHand, 9, 9, 1.0f, 1.0f, [&](V2 o) { return Hand(o, q); });
    p.part(pPalm, 7, 7, kWhite, cl(held) * him, [&](V2& o, float&, Tint& c) { o = Hand(o, q); c = { cl(0.8f + flash), 1.0f, 1.0f }; });
    p.sprite(pRound, palm, 240, 220, 0, kPale, 0.52f * held * live); p.sprite(pRound, palm, 84, 78, 0, kIce, (0.30f * draw + 0.24f * burn + 0.60f * flash) * live);
    // wisps of the same light off his fingers, shoulders and coat while he burns
    if (burn > 0.0f) for (int i = 0; i < 26; ++i) {
        static constexpr V2 kFrom[] = { { 470, 410 }, { 706, 380 }, { 440, 690 }, { 1010, 440 }, { 1150, 690 }, { 1230, 830 }, { 860, 420 }, { 350, 620 }, { 1300, 590 } };
        const float f = after * 0.9f + rnd(91, i), k = f - std::floor(f);
        const int n = i % (int)std::size(kFrom);
        const V2 r = n < 3 ? Hand(kFrom[n], q) : n == 5 ? Staff(kFrom[n], q) : Him(kFrom[n], q);
        const V2 o{ r.x + 26.0f * std::sin(k * 7.0f + i * 2.0f) + 50.0f * k * (rnd(92, i) - 0.5f), r.y - 190.0f * k };
        p.sprite(pSmoke0 + i % 2, o, 60 - 26 * k, 104 - 30 * k, 0.5f * std::sin(k * 6.0f + i), i % 3 ? kBlue : kPale, 0.55f * burn * live * std::sin(kPi * k) * (1.0f - 0.4f * k));
    }

    // ---- one breath of light goes out from the palm, with sparks
    if (hit > 0.0f && hit < 0.70f) {
        const float f = hit / 0.70f, r = mix(260.0f, 2300.0f, 1.0f - (1.0f - f) * (1.0f - f));
        Air(p, pRound, palm, r, r * 0.88f, { 0.30f, 0.70f, 1.0f }, 0.46f * (1.0f - f) * (1.0f - f));
        for (int i = 0; i < 30; ++i) {
            const V2 r0 = i & 1 ? palm : cross;
            const float a = 2.0f * kPi * rnd(61, i), d = (160.0f + 1000.0f * rnd(62, i)) * (1.0f - std::exp(-f * 3.4f));
            const V2 o{ r0.x + std::cos(a) * d, r0.y + std::sin(a) * d * 0.8f - 60.0f * f };
            p.sprite(pRound, o, 13, 13, 0, i % 3 ? kPale : kIce, 0.85f * (1.0f - f) * p.inside(o, true));
        }
    }
    Blast(p, 521, 14, hit / 1.0f, { 990, ground - 110.0f }, 2300, 0.26f, 640, { 0.30f, 0.62f, 1.0f }, 0.52f);
    Billow(p, 81, 12, t * 1.1f, { 1000, ground - 110.0f }, 1650, 190, 340, 640, 2.1f, { 220, -100 }, { lamp.x, ground - 200.0f }, 950, 0.8f * blaze, dusky, lit, (0.36f + 0.22f * come) * live);
    Ground(p, t, bx, 0.32f * dusk + 0.22f * come * live + 0.22f * burn * live, sm(0.0f, 0.3f, t) * live, 460.0f * flash, true);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 220, right - 220, ground - 120, top + 280, 1050, 460, 1.6f, { 0.02f, 0.06f, 0.18f }, { 0.05f, 0.14f, 0.36f }, 0.72f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::crux
