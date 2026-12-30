// ui/signature_amalgamation.cpp: Genosynx Amalgamation. The painting itself, made to live. On the duel mat its light runs
// along the painted streams, out of the star and round it, her hair and sash wave, she sways and now and then shuts her
// eyes, and the rocks hang and drift. As her effect is activated all of it comes up off the table and stands before the
// board, spirits run into the star, it bursts and the vortex is let loose round her; then she goes back down into the
// mat. `Draw` is the same where there is no mat.
#include "signature_amalgamation.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::amalgamation {
namespace {
using namespace pen;
#include "amalgamation_parts.inc"

constexpr V2 kHead{ 712, 775 }, kStar{ 752, 386 };
constexpr Tint kWhite{ 1, 1, 1 }, kBlue{ 0.24f, 0.56f, 1.0f }, kPale{ 0.78f, 0.92f, 1.0f }, kVoid{ 0.006f, 0.009f, 0.020f };
constexpr int kStreams[] = { pStreamA, pStreamD, pStreamC, pStreamB };
constexpr float kWide[] = { 235, 215, 205, 150 };

// Wide light that is gone before it reaches the sides of the screen.
void Air(const Pen& p, int id, V2 o, float rx, float ry, Tint c, float alpha, float turn = 0.0f, float flip = 1.0f) {
    const float *m = kPart[id], w = ImGui::GetIO().DisplaySize.x, ca = std::cos(turn), sa = std::sin(turn);
    p.part(id, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
        const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * flip, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
        v = { o.x + (x * ca - y * sa) * rx, o.y + (x * sa + y * ca) * ry };
        const float at = p.at(v).x;
        if (!p.stage) a = sm(0.0f, 0.16f * w, at) * sm(w, 0.84f * w, at);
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
    constexpr int kRows = 5;                           // across it too, or the picture breaks at each cell of a bend
    p.dl->PrimReserve((n - 1) * kRows * 6, n * (kRows + 1));
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i + 1 < n; ++i) for (int j = 0; j < kRows; ++j) {
        const unsigned q = base + i * (kRows + 1) + j, e = q + kRows + 1;
        for (unsigned k : { q, q + 1, e + 1, q, e + 1, e }) p.dl->PrimWriteIdx((ImDrawIdx)k);
    }
    for (int i = 0; i < n; ++i) {
        const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, n - 1)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / (n - 1);
        float w = 1.0f, e = 1.0f;
        const Tint c = tint(k, w, e);
        const ImU32 col = IM_COL32(Pen::byte(c.r * p.tone), Pen::byte(c.g * p.tone), Pen::byte(c.b * p.tone), Pen::byte(alpha * e * (fade ? p.inside(v[i], true) : 1.0f) * p.rim(v[i])));
        const float u = (s[0] + 0.5f + (s[2] - 1.0f) * k) / kAtlasW;
        w *= 0.5f;
        // In a tight bend the inner edge stops short of the bend's middle, or the strip would fold over itself.
        const V2 m = v[i];
        const float cross = (m.x - a.x) * (z.y - m.y) - (m.y - a.y) * (z.x - m.x), dot = (m.x - a.x) * (z.x - m.x) + (m.y - a.y) * (z.y - m.y), bend = std::fabs(std::atan2(cross, dot));
        const float room = i && i + 1 < n && bend > 0.001f ? 0.40f * d / bend : 1e6f, l = cross < 0.0f ? std::min(w, room) : w, r = cross > 0.0f ? std::min(w, room) : w;
        for (int j = 0; j <= kRows; ++j) {
            const float y = (float)j / kRows, off = mix(l, -r, y);
            p.dl->PrimWriteVtx(p.at({ m.x + dy / d * off, m.y - dx / d * off }), { u, mix(v0, v1, y) }, col);
        }
    }
}
// A piece whose numbers are measured from its own middle or root: set down at `o`, turned, `size` times as large.
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }

// The rune ring, turned by `spin` in its own plane; the plane is tipped (`flat`: 1 seen full, 0 on edge) along `axis`.
void Ring(const Pen& p, V2 o, float spin, float axis, float flat, float size, Tint c, float alpha) {
    const float ca = std::cos(axis), sa = std::sin(axis), cs = std::cos(spin), ss = std::sin(spin);
    p.part(pRing, 8, 8, c, alpha, [&](V2& v, float&, Tint&) {
        const float x = (v.x * cs - v.y * ss) * size, y = (v.x * ss + v.y * cs) * size * flat;
        v = { o.x + x * ca - y * sa, o.y + x * sa + y * ca };
    });
}
// Where stream i of the whirl is, k from its far end (0) to the star (1); `deep` tells whether it is behind her (-1) or before her (1).
V2 Whirl(int i, float k, float t, V2 star, float reach, float spin, float& deep) {
    const float far_ = 1.0f - k, r = std::pow(far_, 0.85f) * reach * (900.0f + 330.0f * rnd(12, i)), a = i * 0.8976f + 0.35f * rnd(13, i) - spin - 2.1f * far_, wave = 26.0f * far_ * std::sin(t * 3.4f + k * 9.0f + i * 1.7f);
    deep = std::sin(a);
    return { star.x + std::cos(a) * (r * 1.20f + wave), star.y + deep * (r * 0.50f + wave) + 430.0f * far_ * far_ * reach * (0.55f + 0.45f * rnd(14, i)) };
}
// The vortex: seven streams that stand in the star and fall round her, and five shorter, quicker ones in its throat.
// Drawn once behind her and once, where they come forward, before her.
struct Flow { float t, reach, spin, throat, wake, blast; V2 star, face; };
void Vortex(const Pen& p, const Flow& f, bool front) {
    if (f.wake <= 0.0f || f.reach <= 0.01f) return;
    constexpr int N = 44;
    for (int i = 0; i < 7; ++i) {
        V2 v[N]; float deep[N];
        for (int j = 0; j < N; ++j) v[j] = Whirl(i, (float)j / (N - 1), f.t, f.star, f.reach, f.spin, deep[j]);
        Strip(p, kStreams[i % 4], v, N, front ? 0.72f : 0.95f, [&](float k, float& w, float& e) {
            const int j = std::min((int)(k * (N - 1) + 0.5f), N - 1);
            const float d = deep[j], glow = 0.46f + 0.18f * d + 0.36f * k * k + 0.25f * f.blast;
            w = kWide[i % 4] * (0.25f + 0.75f * f.reach) * (1.0f + 0.22f * d) * mix(1.25f, 0.42f, k * k) * (1.0f + 0.10f * std::sin(f.t * 6.0f - k * 11.0f + i));
            e = f.wake * sm(0.0f, 0.10f, f.reach);
            if (front) e *= sm(0.05f, 0.45f, d) * sm(230.0f, 460.0f, std::hypot(v[j].x - f.face.x, (v[j].y - f.face.y - 60.0f) * 0.75f));
            return Tint{ glow, glow, glow };
        });
    }
    // a second, tighter whirl inside it turns faster and burns brighter: the throat of the vortex
    for (int i = 0; i < 5; ++i) {
        V2 v[N]; float deep[N];
        for (int j = 0; j < N; ++j) {
            const float far_ = 1.0f - (float)j / (N - 1), a = i * 1.2566f - f.throat - 3.3f * far_, r = std::pow(far_, 0.8f) * f.reach * (430.0f + 150.0f * rnd(15, i));
            deep[j] = std::sin(a);
            v[j] = { f.star.x + std::cos(a) * r * 1.25f, f.star.y + deep[j] * r * 0.52f + 150.0f * far_ * far_ * f.reach };
        }
        Strip(p, kStreams[(i + 1) % 4], v, N, front ? 0.55f : 0.90f, [&](float k, float& w, float& e) {
            const int j_ = std::min((int)(k * (N - 1) + 0.5f), N - 1);
            const float d = deep[j_], glow = 0.70f + 0.20f * d + 0.30f * k + 0.25f * f.blast;
            w = 120.0f * (0.3f + 0.7f * f.reach) * mix(1.1f, 0.35f, k * k);
            e = f.wake * sm(0.0f, 0.10f, f.reach) * (front ? sm(0.05f, 0.45f, d) * sm(170.0f, 330.0f, std::hypot(v[j_].x - f.face.x, v[j_].y - f.face.y)) : 1.0f);
            return Tint{ cl(glow * 0.86f), cl(glow), cl(glow * 1.12f) };
        });
    }
}
// Six spirits: they rise out of the dark below her, wind round her and run into the star. `from`: seconds since the first.
void Spirits(const Pen& p, float from, V2 star, V2 face, float ground, bool front) {
    for (int i = 0; i < 6; ++i) {
        const float f = (from - 0.055f * i) / 0.52f;
        if (f <= 0.0f || f >= 1.0f || (i % 2 == 0) != front) continue;
        const float s = i & 1 ? 1.0f : -1.0f, r = 330.0f + 210.0f * rnd(41, i);
        const V2 path[] = { { face.x + s * (r + 330.0f), ground + 160.0f }, { face.x + s * (r + 60.0f), 1180 }, { face.x - s * 0.25f * r, 1190.0f - 60.0f * rnd(42, i) }, { face.x - s * r, 900 }, { face.x - s * 0.62f * r, 560 }, star };
        const float e0 = f * f * (3.0f - 2.0f * f), head = 1.10f * e0, tail = std::max(head - 0.42f, 0.0f);
        constexpr int N = 22;
        V2 v[N];
        for (int j = 0; j < N; ++j) v[j] = Along(path, (int)std::size(path), mix(tail, std::min(head, 1.0f), (float)j / (N - 1)));
        Strip(p, kStreams[(i * 3 + 3) % 4], v, N, 0.85f * sm(0.0f, 0.15f, f) * sm(1.0f, 0.86f, f), [&](float k, float& w, float& e) {
            w = 120.0f * (0.5f + 0.5f * std::sin(kPi * k)) * mix(1.0f, 0.55f, e0);
            e = sm(1.0f, 0.90f, k);
            const float g = 0.45f + 0.35f * k;
            return Tint{ g, g, g };
        });
    }
}
} // namespace

namespace {
constexpr float kTop = 206.0f, kTall = 1290.0f, kMid = 693.0f, kBroad = kTall * 2000.0f / 1620.0f;          // the piece of the painting that covers the mat
constexpr float kWidth = 1386.0f, kFrom = 100.0f, kHigh = 1440.0f;                                         // the painting's own picture
// How far it has come up (r: 0 on the mat, 1 before the board). It keeps the mat's own slant all the way: the same plane,
// larger and nearer. `from`: where the point it turns about lies on the mat; `to`: where that point goes.
struct Up { const Mat* mat; float r, zoom; ImVec2 from, to; };
constexpr V2 kFocus{ 735, 800 };
V2 OnTable(V2 p) { return { 0.5f + (p.x - kMid) / kBroad, (p.y - kTop) / kTall }; }
ImVec2 Place(const Stage& s, V2 p, ImVec2) {
    const Up& u = *(const Up*)s.of;
    const V2 n = OnTable(p);
    const ImVec2 q = u.mat->at(n.x, n.y);
    if (u.r <= 0.0f) return q;
    const float k = mix(1.0f, u.zoom, u.r);
    return { mix(u.from.x, u.to.x, u.r) + (q.x - u.from.x) * k, mix(u.from.y, u.to.y, u.r) + (q.y - u.from.y) * k };
}
// The mat's edge, or the screen's.
float Seen(const Stage& s, V2 p, float) {
    const Up& u = *(const Up*)s.of;
    const V2 n = OnTable(p);
    const auto in = [](float a, float x) { return sm(a, a + 0.078f, x); };
    const float mat = u.r >= 1.0f ? 0.0f : u.r <= 0.0f && u.mat->seen ? u.mat->seen(n.x, n.y) : in(0.050f, n.x) * in(0.050f, 1.0f - n.x) * in(0.045f, n.y) * in(0.045f, 1.0f - n.y);
    if (u.r <= 0.0f) return mat;
    const ImVec2 q = Place(s, p, {}), ds = ImGui::GetIO().DisplaySize;
    const float a = 0.10f * ds.y;
    return mix(mat, sm(0.0f, a, q.x) * sm(0.0f, a, ds.x - q.x) * sm(-0.3f * a, 0.5f * a, q.y), u.r);
}
// All that moves in her scene at one moment.
struct Life {
    float t = 0;                                       // the loop's own clock: it never stops
    float run = 0, turn = 0, spin = 0, throat = 0;     // how far the light has run, the rings and the whirl have turned
    float wind = 0.20f, kindle = 0.55f;
    float reach = 0, storm = 0;                        // the vortex that is let loose
    float gather = 0, burst = 0, flash = 0, blast = 0, after = 0, spirits = -1, shut = 0, up = 0;
};
// How the painting moves at a point: the light's way, and how freely it waves.
struct Go { float x, y, free; };
Go Moves(V2 p) {
    const float x = std::clamp(p.x / kWidth, 0.0f, 0.9999f) * kAcross, y = std::clamp((p.y - kFrom) / kHigh, 0.0f, 0.9999f) * kDown;
    const int i = (int)x, j = (int)y;
    const float fx = x - i, fy = y - j;
    const signed char (*m)[3] = kMove + j * (kAcross + 1) + i;
    const auto one = [&](int k) { return mix(mix(m[0][k], m[1][k], fx), mix(m[kAcross + 1][k], m[kAcross + 2][k], fx), fy) / 127.0f; };
    return { one(0), one(1), one(2) };
}
// Where a point of the painting is now. She sways whole, her face never bends; round her the air gives way softly.
V2 Now(V2 p, const Life& s) {
    const V2 a{ 712, 760 }, b{ 690, 1300 };
    const float along = cl(((p.x - a.x) * (b.x - a.x) + (p.y - a.y) * (b.y - a.y)) / ((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)));
    const float off = std::hypot(p.x - mix(a.x, b.x, along), p.y - mix(a.y, b.y, along)), hers = 1.0f - sm(150.0f, 520.0f, off), t = s.t;
    const Go g = Moves(p);
    const float air = (5.0f + 7.0f * s.burst) * (1.0f - hers), x = p.x, y = p.y;
    V2 q = p;
    q.x += air * std::sin(0.0083f * y + 0.0051f * x + 0.62f * t);                    // the rocks and clouds hang, each a little after the next
    q.y += 1.5f * air * std::sin(0.0091f * x - 0.0047f * y + 0.80f * t);
    const float wave = (7.0f + 24.0f * s.wind) * g.free, far_ = std::hypot(x - kHead.x, y - kHead.y);
    q.x += wave * std::sin(3.0f * t - 0.0135f * far_ + 0.004f * y);
    q.y += 0.85f * wave * std::sin(2.5f * t - 0.0120f * far_ + 0.003f * x + 1.0f) - 16.0f * s.blast * g.free;
    const V2 w = Turn(q, { 725, 1000 }, hers * (deg(1.1f) * std::sin(t * 0.62f) - deg(1.4f) * s.burst));
    const float shake = 9.0f * s.flash * s.flash + 1.4f * s.burst;
    return { w.x + shake * std::sin(t * 83.0f), w.y + hers * (9.0f * std::sin(t * 0.85f) - 16.0f * s.burst + 6.0f * s.gather) + shake * std::sin(t * 97.0f + 1.0f) };
}
// Her eyes: open for a few seconds, shut for a moment, sometimes twice.
float Blink(float t) {
    const float beat = 4.6f, n = std::floor(t / beat), at = t - n * beat - 1.0f - 2.2f * rnd(71, (int)n);
    const auto lid = [](float x) { return sm(0.0f, 0.07f, x) * (1.0f - sm(0.12f, 0.24f, x)); };
    return std::max(lid(at), rnd(72, (int)n) > 0.65f ? lid(at - 0.34f) : 0.0f);
}
// The painting. Its light runs: the same picture twice, each a little way along the painted streams, one always fading
// out while it jumps back.
void Painting(const Pen& p, const Life& s) {
    constexpr int NX = kAcross, NY = kDown, N = (NX + 1) * (NY + 1);
    struct At { ImVec2 at; Go g; float a; ImU32 rgb; };
    static At v[N];
    const float edge = 1.0f + 1.4f * s.up;
    for (int j = 0, k = 0; j <= NY; ++j) for (int i = 0; i <= NX; ++i, ++k) {
        const V2 o{ kWidth * i / NX, kFrom + kHigh * j / NY };
        const V2 q = Now(o, s);
        At& c = v[k];
        c.at = p.at(q);
        c.g = Moves(o);
        c.a = p.rim(q) * sm(0.0f, 95.0f * edge, o.x) * sm(kWidth, kWidth - 95.0f * edge, o.x);
        const float d = std::hypot(o.x - kStar.x, o.y - kStar.y), dim = 1.0f - s.up * (0.10f + 0.34f * sm(380.0f, 900.0f, std::hypot(o.x - 735.0f, 0.8f * (o.y - 800.0f))) * (1.0f - 0.5f * s.burst)) - 0.22f * s.gather * sm(250.0f, 700.0f, d), g = p.tone * (dim + 0.20f * s.flash);
        c.rgb = IM_COL32(Pen::byte(g * (1.0f - 0.06f * s.up)), Pen::byte(g), Pen::byte(g * (1.0f + 0.10f * s.up)), 0);
    }
    const float* a = kPart[pPaint];
    const float f0 = s.run - std::floor(s.run), length = 105.0f + 90.0f * s.burst;
    for (int pass = 0; pass < 2; ++pass) {
        float f = f0 + 0.5f * pass;
        f -= std::floor(f);
        const float far_ = -length * (f - 0.5f), much = pass ? std::fabs(2.0f * f0 - 1.0f) : 1.0f;
        if (much <= 0.004f) continue;
        p.dl->PrimReserve(NX * NY * 6, N);
        const unsigned base = p.dl->_VtxCurrentIdx;
        for (int j = 0; j < NY; ++j) for (int i = 0; i < NX; ++i) {
            const unsigned q = base + j * (NX + 1) + i, d = q + NX + 1;
            for (unsigned k : { q, q + 1, d + 1, q, d + 1, d }) p.dl->PrimWriteIdx((ImDrawIdx)k);
        }
        for (int j = 0, k = 0; j <= NY; ++j) for (int i = 0; i <= NX; ++i, ++k) {
            const At& c = v[k];
            const V2 o{ kWidth * i / NX, kFrom + kHigh * j / NY };
            const Go half = Moves({ o.x + 0.5f * far_ * c.g.x, o.y + 0.5f * far_ * c.g.y });       // a bent way, not a straight one
            const float strong = std::hypot(c.g.x, c.g.y), hs = std::max(std::hypot(half.x, half.y), 0.001f), k2 = strong / std::max(hs, strong);
            const float ux = std::clamp(o.x + far_ * half.x * k2, 1.0f, kWidth - 1.0f), uy = std::clamp(o.y - kFrom + far_ * half.y * k2, 1.0f, kHigh - 1.0f);
            p.dl->PrimWriteVtx(c.at, { (a[0] + ux) / kAtlasW, (a[1] + uy) / kAtlasH }, c.rgb | (ImU32)Pen::byte(c.a * much * p.show) << IM_COL32_A_SHIFT);
        }
    }
}
// Loose rocks of the painting that hang in the air beside her; the burst throws them out.
void Rocks(const Pen& p, const Life& s, bool near_) {
    for (int i = near_ ? 14 : 0; i < (near_ ? 20 : 14); ++i) {
        const float side = i & 1 ? 1.0f : -1.0f, k = rnd(51, i), deep = near_ ? 1.35f : 0.45f + 0.65f * rnd(52, i);
        const float wide = near_ ? 760.0f + 380.0f * k : 560.0f + 560.0f * k;
        const V2 o{ kMid + side * (wide + 150.0f * s.blast * deep) + 16.0f * std::sin(s.t * 0.5f + i * 2.1f), 380.0f + 960.0f * rnd(53, i) - 26.0f * s.gather * deep + 14.0f * std::sin(s.t * (0.55f + 0.4f * k) + i * 1.3f) - 40.0f * s.blast * deep };
        const float turn = 6.3f * rnd(54, i) + 0.25f * side * std::sin(s.t * 0.33f + i) + side * 0.9f * s.blast + 0.18f * s.after * side, size = deep * (0.75f + 0.6f * rnd(55, i)) * 1.15f;
        const float lit = (near_ ? 0.72f : 0.55f + 0.5f * deep) * (0.85f + 0.5f * s.burst);
        Set(p, pRock0 + i % 11, o, turn, size, { lit * 0.95f, lit, lit * 1.10f }, (near_ ? s.up * 0.95f : mix(0.75f, 1.0f, s.up)));
    }
}
void Live(const Pen& p, const Life& s) {
    const float t = s.t;
    const V2 star = Now(kStar, s), face = Now(kHead, s);
    const float beat = 0.93f + 0.05f * std::sin(t * 2.3f) + 0.02f * std::sin(t * 5.1f);
    const float left = kMid - 0.5f * kBroad * (1.0f + 0.7f * s.up), right = 2.0f * kMid - left;

    // the soft sides, then the painting on them
    {
        const float g = 1.0f - 0.50f * s.up + 0.12f * s.burst + 0.40f * s.flash, wide = 1.0f + 0.10f * s.up;
        const float* a = kPart[pWide];
        p.part(pWide, 28, 16, { g * (1.0f - 0.10f * s.up), g, g * (1.0f + 0.12f * s.up) }, 1.0f, [&](V2& v, float& e, Tint&) {
            const float x = (v.x - a[4]) / (a[2] * a[6]) * 2.0f - 1.0f;
            e = 1.0f - s.up * sm(0.42f, 0.90f, std::fabs(x));
            v = { kMid + (v.x - kMid) * wide, v.y };
        });
    }
    Painting(p, s);
    Rocks(p, s, false);

    if (s.burst > 0.0f || s.flash > 0.0f) {
        Air(p, pRound, { star.x, star.y + 60.0f }, 1150, 680, { 0.20f, 0.46f, 1.0f }, 0.34f * s.burst * beat);
        p.sprite(pRays, star, 1450, 1200, -0.5f * s.throat, kBlue, 0.40f * s.burst + 0.45f * s.flash);
    }
    const Flow flow{ t, s.reach, s.spin, s.throat, s.storm, 1.1f * s.blast + 0.45f * s.burst, star, face };
    Vortex(p, flow, false);
    if (s.spirits > 0.0f) Spirits(p, s.spirits, star, face, 1400, false);

    // the ring round the star; as it bursts, rings of light run out
    const float open = 0.62f + 0.36f * s.burst - 0.14f * s.gather, g = 0.80f + 0.20f * s.burst, ringed = mix(0.42f, 1.0f, std::max(s.gather, s.burst));
    Ring(p, star, -s.turn, 0.5f, 0.34f + 0.08f * std::sin(t * 0.8f), 1.02f * open, { 0.6f * g, 0.7f * g, 0.8f * g }, 0.55f * ringed);
    Ring(p, star, s.turn, -0.35f, 0.90f, 0.79f * open, { g, g, g }, 0.95f * ringed);
    Ring(p, star, -2.0f * s.turn, 0.2f, 0.82f, 0.44f * open, { g, g, g }, 0.75f * ringed);
    if (s.after > 0.0f) for (int i = 0; i < 3; ++i) {
        const float f = (s.after - 0.24f * i) / 0.80f;
        if (f > 0.0f && f < 1.0f) Ring(p, star, 0.6f * i + 0.8f * f, -0.10f, 0.46f, 0.7f + 4.6f * (1.0f - (1.0f - f) * (1.0f - f)), { 0.45f, 0.75f, 1.0f }, 0.55f * (1.0f - f) * (1.0f - f));
    }

    // she again, over what whirls behind her: the same picture in the same place
    if (s.storm > 0.0f || s.up > 0.0f || s.shut > 0.01f) {
        const auto shade = [&](V2 at) {
            const float d = std::hypot(at.x - kStar.x, at.y - kStar.y), r = (0.32f * s.blast + 0.16f * s.burst) * std::exp(-d / 560.0f) + 0.14f * s.flash, k = 1.0f - 0.06f * s.up;
            return Tint{ cl(k + 0.7f * r), cl(k + 0.9f * r), cl(k * 1.04f + 1.1f * r) };
        };
        if (s.storm > 0.0f || s.up > 0.0f) p.part(pHer, 30, 28, kWhite, std::max(s.storm, s.up), [&](V2& o, float&, Tint& c) { c = shade(o); o = Now(o, s); });
        if (s.shut > 0.01f) p.part(pLids, 2, 2, kWhite, s.shut, [&](V2& o, float&, Tint& c) { o = { 676.0f + o.x / 3.0f, 755.0f + o.y / 3.0f }; c = shade(o); o = Now(o, s); });
    }

    p.sprite(pRound, star, 560, 520, 0, kBlue, (0.05f + 0.34f * s.kindle * std::max(s.up, 0.35f)) * beat);
    p.sprite(pRound, star, 150, 150, 0, kPale, cl(0.10f + 0.70f * s.kindle) * beat);
    p.sprite(pRound, star, 60, 60, 0, kWhite, cl(0.20f + 1.0f * s.kindle));
    for (int i = 0; i < 4; ++i) p.sprite(pRound, star, (420.0f + 800.0f * s.flash) * (0.35f + 0.65f * s.kindle) * (i < 2 ? 1.0f : 0.5f), 8.0f, 0.18f + 0.04f * std::sin(t * 0.5f) + i * 0.5f * kPi + (i < 2 ? 0.0f : 0.785f), kPale, 0.42f * s.kindle * beat);
    if (s.flash > 0.01f) p.sprite(pRound, star, 1600, 1400, 0, { 0.55f, 0.75f, 1.0f }, 0.36f * s.flash * s.flash);
    if (s.spirits > 0.0f) Spirits(p, s.spirits, star, face, 1400, true);
    Vortex(p, flow, true);
    if (s.up > 0.0f) Rocks(p, s, true);

    // sparks: a few drift into the star; many as it gathers, and out of it as it bursts
    const int n = s.gather > 0.02f ? 44 : 14;
    for (int i = 0; i < n; ++i) {
        const float life = (0.42f + 0.20f * rnd(7, i)) * (i < 14 ? 4.0f : 1.0f), ph = (t + 4.0f * rnd(8, i)) / life, f = ph - std::floor(ph);
        const int m = (int)std::floor(ph) * 41 + i;
        const float a = rnd(9, m) * 2 * kPi + 1.9f * f, r = mix(480.0f + 520.0f * rnd(10, m), 40.0f, f * f), z = 5.0f + 4.0f * rnd(11, m);
        const V2 o{ star.x + std::cos(a) * r, star.y + std::sin(a) * r * 0.8f };
        p.sprite(pRound, o, z * (1.4f + 3.0f * f * s.gather), z * 0.8f, a + 1.15f, i % 3 ? kBlue : kPale, 0.9f * (i < 14 ? std::max(0.35f, s.gather) : s.gather) * sm(0.0f, 0.25f, f) * sm(1.0f, 0.85f, f));
    }
    if (s.after > 0.0f) for (int i = 0; i < 90; ++i) {
        const float b = rnd(31, i) * 2 * kPi - 1.6f * s.after, go = (0.35f + 0.9f * rnd(32, i)) * (1.0f - std::exp(-s.after * 2.8f));
        const V2 o{ star.x + std::cos(b) * (60.0f + 1150.0f * go), star.y + std::sin(b) * (50.0f + 850.0f * go) + 60.0f * s.after * s.after };
        p.sprite(pRound, o, 5.0f + 24.0f * std::exp(-s.after * 6.0f), 5.0f, b, i % 3 ? kBlue : kPale, 0.85f * sm(0.0f, 0.05f, s.after) * (1.0f - sm(0.5f + 0.5f * rnd(33, i), 1.3f, s.after)) * sm(90.0f, 200.0f, std::hypot(o.x - face.x, o.y - face.y)));
    }
    if (s.up > 0.0f) Haze(p, 31, 7, t, left, right, 1370, 1470, 800, 150, 2.6f, { 0.08f, 0.13f, 0.30f }, { 0.20f, 0.32f, 0.62f }, 0.55f * s.up, 380.0f * s.blast);
}
Pen Hold(ImDrawList* dl) {
    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ImGui::GetIO().DisplaySize.y / 1080.0f; p.bottom = ImGui::GetIO().DisplaySize.y;
    return p;
}
Life Rest(float clock) {
    Life s;
    s.t = clock; s.run = 0.38f * clock; s.turn = 0.40f * clock; s.spin = 0.34f * clock; s.throat = 0.62f * clock;
    s.wind = 0.20f + 0.06f * std::sin(clock * 0.55f); s.shut = Blink(clock);
    return s;
}
// The finish, `t` seconds in. up: how far it stands before the board.
constexpr float kHit = 1.10f, kAgain = 1.78f, kDown_ = 2.52f;
Life Finish(float clock, float t, float up) {
    const float hit = t - kHit, after = std::max(hit, 0.0f), more = std::max(t - kAgain, 0.0f), calm = 1.0f - sm(kDown_ - 0.12f, kRise - 0.18f, t);
    Life s = Rest(clock);
    const float whole = sm(0.15f, kRise - 0.10f, t);                    // whole turns, so the loop goes on where it was
    s.up = up;
    s.run += 7.0f * whole; s.spin += 4.0f * kPi * whole; s.throat += 8.0f * kPi * whole; s.turn += 4.0f * kPi * whole;
    s.gather = sm(0.30f, 0.90f, t) * (1.0f - sm(-0.05f, 0.03f, hit));
    s.burst = sm(-0.03f, 0.06f, hit) * calm;
    s.flash = sm(-0.02f, 0.03f, hit) * std::exp(-after * 5.0f) + 0.62f * sm(kAgain - 0.03f, kAgain + 0.03f, t) * std::exp(-more * 5.5f);
    s.blast = (sm(-0.03f, 0.08f, hit) * std::exp(-after * 1.5f) + 0.55f * sm(kAgain - 0.03f, kAgain + 0.08f, t) * std::exp(-more * 1.8f)) * calm;
    s.after = after * (calm > 0.0f ? 1.0f : 0.0f);
    s.spirits = t - 0.34f;
    s.storm = sm(0.45f, 0.95f, t) * calm;
    s.reach = 0.40f * sm(0.40f, 1.00f, t) + 0.56f * (1.0f - std::exp(-after * 5.0f)) + 0.10f * (1.0f - std::exp(-more * 5.0f));
    s.kindle = mix(s.kindle, 1.0f, std::max(s.gather, s.burst));
    s.wind += 0.18f * s.gather + 0.70f * s.blast + 0.35f * s.burst;
    s.shut *= 1.0f - up;
    return s;
}
} // namespace

void OnMat(ImDrawList* dl, ImTextureID pic, const Mat& mat, float clock, float show) {
    const Up up{ &mat, 0.0f, 1.0f, {}, {} };
    const Stage stage{ Place, Seen, &up };
    Pen p = Hold(dl);
    p.stage = &stage; p.tone = mat.light; p.show = show;
    dl->PushTexture(pic);
    Live(p, Rest(clock));
    dl->PopTexture();
}

float Rise(ImDrawList* dl, ImTextureID pic, const Mat& mat, float clock, float t, float bx, float /*by*/, float& here) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    here = sm(0.0f, 0.16f, t) * (1.0f - sm(kRise - 0.20f, kRise - 0.02f, t));
    const float r = sm(0.10f, 0.74f, t) * (1.0f - sm(kDown_, kRise - 0.16f, t));
    const Life s = Finish(clock, t, r);
    const V2 n = OnTable(kFocus);
    const float tall = std::max(mat.at(0.5f, 1.0f).y - mat.at(0.5f, 0.0f).y, 1.0f);
    const Up up{ &mat, r, 1.24f * ds.y / tall * (1.0f + 0.05f * s.burst + 0.03f * s.flash), mat.at(n.x, n.y), { bx, 0.485f * ds.y } };
    const Stage stage{ Place, Seen, &up };
    Pen p = Hold(dl);
    p.stage = &stage; p.show = here; p.tone = mix(mat.light, 1.0f, r);
    const float dim = 0.93f * r * here;
    dl->PushTexture(pic);
    Hold(dl).dark(pRound, kVoid, dim);
    Live(p, s);
    dl->PopTexture();
    return dim;
}

// Where there is no duel mat: on one of its own, seen from above.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float by) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    Mat flat;
    flat.h = 0.75f * ds.y; flat.w = flat.h * 2000.0f / 1620.0f; flat.x = bx - 0.5f * flat.w; flat.y = 0.125f * ds.y;
    float here = 0.0f;
    return Rise(dl, pic, flat, 1.0f + t, t, bx, by, here);
}
} // namespace kaidan::signature_fx::amalgamation
