// ui/signature_library.cpp: Revelatian Interstellar Library. A dark hall. One candle before us takes light, then the rows
// behind it, all round to the back; they show a great orrery hanging there. The shelves come out of the dark bay by bay, the
// rings begin to turn, faster and faster, and lock at one blow: the glass world in the middle shines, light runs up the shelves, the dome above is
// full of stars and comets run round. Then a breath puts the candles out, and the glass world goes last.
#include "signature_library.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::library {
namespace {
using namespace pen;
#include "library_parts.inc"

constexpr float kSpin = 0.95f, kLock = 1.86f;                // the rings begin to turn; they stand
constexpr float kLeave = 2.74f;
constexpr V2 kHeart{ 0, -170 };
constexpr float kDesk = 625.0f;
constexpr Tint kWhite{ 1, 1, 1 }, kIce{ 0.40f, 0.62f, 1.0f }, kPale{ 0.84f, 0.92f, 1.0f }, kFire{ 1.0f, 0.60f, 0.24f }, kViolet{ 0.55f, 0.42f, 0.96f }, kVoid{ 0.010f, 0.006f, 0.014f };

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
        o.x += push * (o.x < 820.0f ? -1.0f : 1.0f);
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
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }
struct V3 { float x = 0, y = 0, z = 0; };
// A ring about `o`: `lean` tips its far side up, `yaw` swings it round, `roll` turns it in the picture. +z is toward us.
struct Hoop { V2 o{}; float r = 0, lean = 0, yaw = 0, roll = 0; };
V3 On(const Hoop& h, float a) {
    const float x = std::cos(a) * h.r, d = std::sin(a) * h.r;
    const float y1 = d * std::sin(h.lean), z1 = d * std::cos(h.lean);
    const float x2 = x * std::cos(h.yaw) + z1 * std::sin(h.yaw), z2 = -x * std::sin(h.yaw) + z1 * std::cos(h.yaw);
    const float ca = std::cos(h.roll), sa = std::sin(h.roll);
    return { x2 * ca - y1 * sa, x2 * sa + y1 * ca, z2 };
}
V2 Seen(const Hoop& h, const V3& v, float& big) { big = 1700.0f / std::max(1700.0f - v.z, 330.0f); return { h.o.x + v.x * big, h.o.y + v.y * big }; }
// `half` > 0 draws what is before the glass world, < 0 what is behind it.
template <class F>
void Band(const Pen& p, int id, const Hoop& h, float phase, int pieces, float wide, float alpha, int half, F&& shade) {
    constexpr int kSeg = 14;
    for (int s = 0; s < pieces; ++s) {
        V2 v[kSeg + 1];
        float b_[kSeg + 1], z_[kSeg + 1];
        bool any = false;
        for (int i = 0; i <= kSeg; ++i) {
            const V3 o = On(h, phase + (s + (float)i / kSeg) * 2.0f * kPi / pieces);
            v[i] = Seen(h, o, b_[i]); z_[i] = o.z;
            any |= half > 0 ? o.z > -30.0f : o.z < 30.0f;
        }
        if (!any) continue;
        Strip(p, id, v, kSeg + 1, alpha, [&](float k, float& w, float& e) {
            const int i = std::min((int)(k * kSeg + 0.5f), kSeg);
            w = wide * b_[i]; e = half > 0 ? sm(-26.0f, 6.0f, z_[i]) : sm(26.0f, -6.0f, z_[i]) + sm(-6.0f, 26.0f, z_[i]) * 0.0f;
            return shade(v[i], z_[i], b_[i]);
        }, false);
    }
}

// A place on the round of the desks: k is how near it is (1 in the middle).
V2 Round(float r, float a, float& k) { k = 1.0f + 0.30f * std::sin(a) * r / 1100.0f; return { std::cos(a) * r * k, kDesk + std::sin(a) * r * 0.232f * k }; }
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kLock, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.78f, 1.0f, out));
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), over = sm(-0.02f, 0.05f, hit);
    const float u = cl((t - kSpin) / (kLock - kSpin)), woken = sm(kSpin, kLock, t), sunk = 1.0f - sm(0.25f, 0.95f, out);
    const float lit = sm(0.15f, 1.10f, t) * (1.0f - sm(0.05f, 0.42f, out));       // how much of the candlelight there is

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 15.0f * flash * flash + 3.0f * u * u * (1.0f - over);
    p.size = 0.385f + 0.055f * sm(0.0f, 1.0f, t) + 0.035f * sm(kSpin, kLock, t) + 0.050f * sm(-0.04f, 0.05f, hit) - 0.010f * sm(0.0f, 0.7f, hit) - 0.025f * sm(0.0f, 1.0f, out);
    p.midx = -s * std::sin(t * 83.0f); p.midy = 10.0f - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);
    const float sway = deg(0.8f) * std::sin(t * 1.5f) + deg(1.3f) * std::exp(-after * 7.0f) * std::sin(after * 36.0f) * over;
    const V2 heart = Turn(kHeart, { 0, -1500 }, sway);

    // ---- the hall: warm below, the dome above, and the sky in it once the rings stand
    const float sky = 0.04f + 0.10f * lit + 0.12f * woken + 0.55f * over * sunk + 0.35f * flash;
    Air(p, pRound, { 0, 520 }, 2100, 900, { 0.62f, 0.24f, 0.07f }, 0.42f * lit);
    Air(p, pRound, { 0, -500 }, 1900, 1200, mix({ 0.05f, 0.06f, 0.20f }, { 0.13f, 0.17f, 0.48f }, over), 0.80f * cl(0.25f + 0.4f * woken + 0.35f * over) * sunk);
    { const float l = cl(sky); Set(p, pDome, { 0, std::max(-720.0f, ceil_ + 330.0f) }, 0.0f, 2.35f, { cl(l * 1.02f), l, cl(l * 1.12f) }, 0.95f * sm(0.1f, 0.6f, t)); }
    for (int i = 0; i < 70; ++i) {
        const float a = kPi * (1.02f + 0.96f * rnd(41, i)) + 0.10f * after, r = 480.0f + 1350.0f * std::sqrt(rnd(42, i)), z = 6.0f + 7.0f * rnd(43, i), tw = 0.6f + 0.4f * std::sin(t * (3.0f + 5.0f * rnd(44, i)) + i * 2.0f);
        const V2 o{ std::cos(a) * r, kHeart.y + 120.0f + std::sin(a) * r * 0.85f };
        const float on = 0.10f * woken + sm(0.0f, 0.25f, hit - 0.20f * rnd(45, i)) * sunk;
        p.sprite(pRound, o, z * 1.7f, z * 1.7f, 0, i % 4 ? kPale : kViolet, 0.9f * tw * on * p.inside(o, true));
    }
    Haze(p, 5, 7, t * 0.8f, wideL + 250, wideR - 250, -150, ceil_ + 150, 950, 330, 3.2f, { 0.10f, 0.08f, 0.22f }, { 0.06f, 0.08f, 0.20f }, 0.45f * (0.5f + 0.5f * lit), 300.0f * flash, true);

    // ---- the floor: dark stone with the heavens let into it in gilt. The candles warm it ring by ring; at the great light its
    // lines take fire from the middle outward
    const float shine = after * 2600.0f;
    for (int id : { (int)pFloor, (int)pInlay }) for (int q = 0; q < 4; ++q) {
        const bool lines = id == pInlay;
        if (lines && over * sunk <= 0.0f && u <= 0.0f) break;
        p.part(id, 14, 14, kWhite, sm(0.12f, 0.55f, t), [&](V2& v, float& e, Tint& c) {
            const float x = (v.x + 330.0f) / 656.0f - 0.003f, y = (v.y + 330.0f) / 656.0f - 0.003f, r = std::hypot(x, y) * 1800.0f, a = std::atan2(y, x + 1e-5f) + q * 0.5f * kPi;
            float k; v = Round(r, a, k);
            const float ring = std::exp(-std::pow((r - 1080.0f) / 330.0f, 2.0f)) + 0.8f * std::exp(-std::pow((r - 1640.0f) / 300.0f, 2.0f)), mid = std::exp(-std::pow(r / 720.0f, 2.0f)), wave = hit > 0.0f ? std::exp(-std::pow((r - shine) / 260.0f, 2.0f)) * std::exp(-after * 1.6f) : 0.0f, near_ = 0.80f + 0.35f * std::sin(a);
            if (lines) {
                const float on = cl(0.55f * u * u * mid * (1.0f - over) + over * sunk * sm(r - 60.0f, r + 200.0f, shine) * (0.30f + 0.35f * mid + 0.12f * std::sin(t * 3.0f - r * 0.006f)) + 0.9f * wave);
                e = on * p.inside(v, true); c = mix(Tint{ 0.62f, 0.74f, 1.0f }, Tint{ 1.0f, 0.95f, 0.86f }, cl(wave));
                return;
            }
            const float warm = 0.05f + lit * (0.34f + 0.95f * ring) * near_, cold = (0.16f * woken + 0.70f * over) * mid * sunk + 0.30f * over * sunk + 0.35f * flash + 0.6f * wave;
            c = { cl(warm + 0.72f * cold), cl(0.80f * warm + 0.86f * cold), cl(0.58f * warm + 1.12f * cold) };
            e = p.inside(v, true);
        });
    }
    p.sprite(pRound, { heart.x * 0.4f, kDesk + 30.0f }, 620, 150, 0, { 0.62f, 0.74f, 1.0f }, (0.10f * woken + 0.42f * over) * sunk);       // the glass world, mirrored in it

    // ---- the shelves: three floors of them in a round wall. The candles find them bay by bay, the great light shows them all
    const auto wall = [](float turn, float up) {           // turn: 0 at the back, to +-1.6 at our sides; up: in floors
        const float k = 1.0f + 0.62f * (1.0f - std::cos(turn));
        return V2{ std::sin(turn) * 1330.0f * k, -40.0f + (448.0f - up * 415.0f) * k };
    };
    constexpr int kBays = 13;
    for (int floor = 2; floor >= 0; --floor) for (int b = 0; b < kBays; ++b) {
        const float half = 0.5f * 2.90f / kBays, mid = -1.45f + (b + 0.5f) * 2.0f * half, far_ = 1.0f - std::fabs(mid) / 1.45f, start = 0.45f + 0.50f * far_ + 0.12f * floor;
        const V2 c = wall(mid, floor + 0.5f);
        if (p.inside(c, true) < 0.02f && p.inside(wall(mid - half, floor), true) < 0.02f && p.inside(wall(mid + half, floor), true) < 0.02f) continue;
        const float found = sm(start, start + 0.22f, t) * lit, rise = sm(0.0f, 0.22f, hit - 0.07f * floor - 0.10f * std::fabs(mid) / 1.45f), full = rise * (0.80f + 0.35f * std::exp(-after * 2.5f)) * sunk;
        p.part(pShelf, 3, 2, kWhite, sm(0.15f, 0.7f, t), [&](V2& v, float& e, Tint& q) {
            const float x = v.x / 150.0f, y = 0.5f - v.y / 200.0f * 0.5f, low = 1.0f - 0.55f * (floor + y) / 3.0f;
            v = wall(mid + x * half, floor + y * 0.985f);
            const float dusk = 1.0f - sm(0.15f, 0.62f, out), warm = (0.03f + 0.42f * found * low + 0.62f * full * (0.75f + 0.25f * low)) * dusk, cold = (0.02f + 0.10f * woken + 0.30f * full + 0.25f * flash) * dusk;
            q = { cl(warm + 0.80f * cold), cl(0.80f * warm + 0.90f * cold), cl(0.62f * warm + 1.15f * cold) };
            e = p.inside(v, true);
        });
    }

    // ---- light on metal: the candles from below, the glass world from the middle
    const auto metal = [&](V2 at, float z, float big) {
        const float d = std::hypot(at.x - heart.x, at.y - heart.y), wave = hit > 0.0f ? std::exp(-std::pow((d - after * 3300.0f) / 260.0f, 2.0f)) * std::exp(-hit * 2.2f) : 0.0f;
        const float warm = lit * (0.24f + 0.60f * sm(-700.0f, 450.0f, at.y)), cold = (0.10f + 0.26f * woken + 0.62f * over) * sunk * std::exp(-d / 760.0f) + 0.30f * flash + 0.6f * wave, b = (z < 0.0f ? 0.66f : 1.0f) * (1.0f - 0.45f * sm(1.6f, 2.8f, big));
        return Tint{ cl((0.05f + warm + 0.74f * cold) * b), cl((0.05f + 0.66f * warm + 0.86f * cold) * b), cl((0.07f + 0.42f * warm + 1.10f * cold) * b) };
    };

    // ---- desks and candles, row behind row
    const float blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 4.0f);
    const auto desk = [&](float r, bool front) {
        constexpr int kN = 41;
        V2 v[kN];
        float near_[kN];
        for (int piece = 0; piece < 2; ++piece) {
            for (int i = 0; i < kN; ++i) { const float a = (front ? 0.0f : kPi) + (piece + (float)i / (kN - 1)) * 0.5f * kPi; v[kN - 1 - i] = Round(r, a, near_[kN - 1 - i]); v[kN - 1 - i].y += 34.0f * near_[kN - 1 - i]; }
            Strip(p, pDesk, v, kN, 0.95f * sm(0.1f, 0.5f, t), [&](float k, float& w, float& e) {
                const int i = std::min((int)(k * (kN - 1) + 0.5f), kN - 1); w = 74.0f * near_[i]; e = 1.0f;
                const float l = 0.05f + 0.85f * lit * (0.75f + 0.25f * std::sin(t * 9.0f + v[i].x * 0.01f)); return Tint{ cl(l), cl(l * 0.92f + 0.06f * flash), cl(l * 0.86f + 0.16f * flash) }; });
        }
    };
    const auto candles = [&](float r, int n, bool front, int seed) {
        for (int half = 0; half < 2; ++half) for (int j = 0; j < n; ++j) {
            const float w = (j + 0.5f) / n, a = 0.5f * kPi + (half ? 1.0f : -1.0f) * w * kPi;      // from the front round to the back, on both sides
            if ((std::sin(a) > 0.0f) != front) continue;
            float k; const V2 o = Round(r, a, k);
            if (p.inside({ o.x, o.y }, true) < 0.05f || o.y + 40.0f * k > ground - 10.0f) continue;
            const int id = seed + j * 2 + half;
            const float start = 0.16f + 0.86f * std::pow(w, 0.85f) + 0.05f * rnd(seed + 1, id), on = sm(start, start + 0.09f, t) * (1.0f - sm(0.10f + 0.22f * w, 0.17f + 0.22f * w, out)), pop = t > start ? std::exp(-(t - start) * 8.0f) : 0.0f;
            const float e = p.inside(o, true), flick = 0.90f + 0.07f * std::sin(t * 21.0f + id * 2.3f) + 0.05f * std::sin(t * 33.0f + id), sz = 0.80f * k, l = 0.05f + 0.35f * lit + 0.60f * on;
            Set(p, pCandle, o, 0.0f, sz, { cl(l), cl(l * 0.94f), cl(l * 0.88f) }, e * sm(0.05f, 0.4f, t));
            if (on <= 0.01f) continue;
            const V2 f{ o.x, o.y - 118.0f * sz };
            const float lean = (o.x < 0.0f ? -1.0f : 1.0f) * (0.55f * blast + 0.9f * sm(0.0f, 0.18f, out)) + 0.06f * std::sin(t * 7.0f + id * 1.7f), tall = (1.0f + 0.5f * pop + 0.25f * u * (1.0f - over)) * flick;
            if (front || r < 1500.0f) p.sprite(pRound, { o.x, o.y + 95.0f * k }, 26.0f * k, 120.0f * k, 0, kFire, 0.38f * on * flick * e);        // its light in the polished stone
            p.sprite(pRound, { f.x, f.y + 10.0f }, 250.0f * k, 250.0f * k, 0, kFire, (0.30f + 0.35f * pop) * on * flick * e);
            Set(p, pFlame, f, 0.0f, 0.80f * k * on, kWhite, 0.97f * on * e, 2, 5, [&](V2 v) { const float up = cl((80.0f - v.y) / 160.0f); return V2{ v.x * (1.0f + 0.10f * std::sin(t * 17.0f + id)) + lean * 90.0f * up * up + 5.0f * up * std::sin(t * 13.0f + id + up * 4.0f), 80.0f - (80.0f - v.y) * tall }; });
        }
    };
    desk(1640.0f, false); candles(1640.0f, 16, false, 100);
    desk(1080.0f, false); candles(1080.0f, 11, false, 200);

    // ---- the orrery. It hangs still, then every ring turns its own way until all lock as they were made to
    const float left = 1.0f - std::pow(u, 2.1f), idle = 0.22f * std::sin(t * 1.3f) * (1.0f - u);
    const Hoop great{ heart, 575.0f, deg(90.0f), idle - 2.0f * kPi * 1.0f * left, sway };
    const Hoop second{ { heart.x - 20.0f, heart.y + 10.0f }, 455.0f, deg(90.0f), deg(34.0f) - idle + 2.0f * kPi * 2.0f * left, deg(12.0f) + sway };
    const Hoop third{ { heart.x - 10.0f, heart.y + 25.0f }, 490.0f, deg(28.0f) + 2.0f * kPi * 1.0f * left, 0.0f, deg(16.0f) + sway + 0.8f * idle };
    const float seen = sm(0.15f, 0.7f, t);
    const auto rings = [&](int half) {
        Band(p, pSilver, third, 0.2f, 6, 40.0f, seen, half, metal); Band(p, pSilver, second, 0.0f, 6, 36.0f, seen, half, metal); Band(p, pBronze, great, 0.1f, 6, 50.0f, seen, half, metal);
    };
    {   // what it hangs from, with its scrolls
        const V2 top = Turn({ kHeart.x, kHeart.y - 575.0f }, { 0, -1500 }, sway), up{ 0, ceil_ - 60.0f };
        V2 v[2] = { up, top };
        Strip(p, pBronze, v, 2, seen, [&](float k, float& w, float& e) { w = 40.0f; e = sm(0.0f, 0.35f, k); return metal({ mix(up.x, top.x, k), mix(up.y, top.y, k) }, 1.0f, 1.0f); }, false);
        for (int side = -1; side <= 1; side += 2) for (int j = 0; j < 2; ++j) {
            constexpr int kN = 26;
            V2 c[kN];
            for (int i = 0; i < kN; ++i) { const float q = (float)i / (kN - 1), a = 4.9f * q * kPi * 0.62f + (j ? 0.4f : -0.3f), r = (j ? 92.0f : 74.0f) * (1.0f - 0.80f * q); c[i] = { top.x + side * (16.0f + (j ? 92.0f : 74.0f) - r * std::cos(a)), top.y - (j ? 74.0f : 215.0f) - r * std::sin(a) * (j ? -1.0f : 1.0f) }; }
            Strip(p, pBronze, c, kN, seen, [&](float k, float& w, float&) { w = 20.0f * (1.0f - 0.45f * k); return metal(c[(int)(k * (kN - 1))], 1.0f, 1.0f); }, false);
        }
    }
    // small worlds on their way about it
    const float run = 0.9f * t + 5.2f * (1.0f - left) + 0.5f * after;
    struct World { float r, lean, roll, from, speed, size; };
    static constexpr World kWorld[3] = { { 262.0f, 0.42f, -0.35f, 2.9f, 1.25f, 0.40f }, { 350.0f, 0.34f, 0.22f, 0.7f, 0.90f, 0.52f }, { 690.0f, 0.20f, -0.12f, 4.6f, 0.62f, 0.44f } };
    const auto worlds = [&](int half) {
        for (const World& w : kWorld) {
            const Hoop h{ heart, w.r, w.lean, 0.0f, w.roll };
            float big;
            const V3 q = On(h, w.from + w.speed * run);
            if ((q.z > 0.0f) != (half > 0)) continue;
            const V2 o = Seen(h, q, big);
            const Tint m = metal(o, 1.0f, 1.0f);
            const float l = cl(0.10f + 0.9f * std::max(m.r, m.b));
            Set(p, pOrb, o, 0.0f, w.size * 0.571f * big, { l, l, l }, seen);
        }
    };
    // comets: thin light on wide roads, out of the glass world's light
    const float comet = (0.55f * sm(0.35f, 1.0f, u) + 0.45f * over) * sunk;
    const auto comets = [&](int half) {
        if (comet <= 0.01f) return;
        static constexpr float kRoad[4][4] = { { 830.0f, 0.36f, 0.20f, 0.4f }, { 960.0f, 0.24f, -0.28f, 2.2f }, { 1120.0f, 0.30f, 0.10f, 3.9f }, { 740.0f, 0.52f, -0.10f, 5.3f } };
        for (int i = 0; i < 4; ++i) {
            const Hoop h{ heart, kRoad[i][0], kRoad[i][1], 0.0f, kRoad[i][2] };
            const float head = kRoad[i][3] + (i & 1 ? -1.0f : 1.0f) * (1.7f * t + 3.0f * u * u + 1.2f * after), len = (i & 1 ? 1.0f : -1.0f) * (0.7f + 1.9f * u);
            constexpr int kN = 34;
            V2 v[kN];
            float z[kN], b[kN];
            for (int j = 0; j < kN; ++j) { const V3 q = On(h, head + len * j / (kN - 1)); z[j] = q.z; v[j] = Seen(h, q, b[j]); }
            const Tint c = i == 1 ? kViolet : kIce;
            Strip(p, pTrail, v, kN, 0.85f * comet, [&](float k, float& w, float& e) { const int j = (int)(k * (kN - 1) + 0.5f); w = 26.0f * (1.0f - 0.6f * k) * b[j]; e = (1.0f - k) * (half > 0 ? sm(-20.0f, 20.0f, z[j]) : sm(20.0f, -20.0f, z[j])); return mix(kPale, c, sm(0.0f, 0.5f, k)); });
            if ((z[0] > 0.0f) == (half > 0)) { const float e = comet * p.inside(v[0], true); p.sprite(pRound, v[0], 90 * b[0], 90 * b[0], 0, c, 0.7f * e); p.sprite(pRound, v[0], 30 * b[0], 30 * b[0], 0, kPale, e); }
        }
    };
    if (over > 0.0f) p.sprite(pRays, heart, 1250 + 700 * flash, 1250 + 700 * flash, 0.07f * t, { 0.62f, 0.76f, 1.0f }, (0.24f + 0.5f * flash) * over * sunk);
    comets(-1); rings(-1); worlds(-1);
    {   // the glass world
        const float glow = (0.05f + 0.22f * woken * woken + 0.62f * over + 0.6f * flash) * sunk, l = cl(0.10f + 0.10f * lit + 0.25f * woken + 0.70f * over) * (0.15f + 0.85f * sunk), big = 0.92f * (1.0f + 0.05f * flash);
        p.sprite(pRound, heart, 900, 900, 0, kIce, 0.55f * glow); p.sprite(pRound, heart, 430, 430, 0, kPale, 0.45f * glow);
        Set(p, pGlobe, heart, sway, big, { l, l, l }, seen);
        const Hoop rim{ heart, 232.0f, deg(90.0f), 0.0f, sway };
        Band(p, pSilver, rim, 0.0f, 4, 34.0f, seen, 1, metal);
        if (flash > 0.01f) { p.sprite(pRound, heart, 620 + 900 * flash, 620 + 900 * flash, 0, kPale, 0.85f * flash * flash); }
    }
    worlds(1); rings(1); comets(1);

    // ---- the near rows
    desk(1080.0f, true); candles(1080.0f, 11, true, 200);

    // ---- dust in the light, and low mist
    for (int i = 0; i < 34; ++i) {
        const float ph = t * (0.20f + 0.18f * rnd(61, i)) + rnd(62, i), f = ph - std::floor(ph), z = 9.0f * (0.5f + rnd(63, i));
        const V2 o{ mix(-1250.0f, 1250.0f, rnd(64, i)) * (1.0f + 0.35f * (1.0f - std::exp(-after * 4.0f))) + 40.0f * std::sin(t * 1.5f + i), 760.0f - 1300.0f * f };
        p.sprite(pRound, o, z, z, 0, i % 3 ? Tint{ 1.0f, 0.74f, 0.42f } : kPale, 0.65f * std::sin(kPi * f) * (0.8f * lit + 0.3f * over * sunk) * p.inside(o, true));
    }
    Haze(p, 33, 8, t, wideL, wideR, ground + 60, ground - 130, 1000, 200, 3.0f, { 0.20f * lit + 0.03f, 0.09f * lit + 0.03f, 0.05f * lit + 0.05f }, { 0.10f * lit + 0.03f, 0.06f * lit + 0.03f, 0.10f * lit + 0.06f }, 0.70f * sm(0.0f, 0.3f, t), 260.0f * flash);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::library
