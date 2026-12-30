// ui/signature_hakkai.cpp: Kegai - Hakkai Daimetsu. Far back in cold mist a dragon runs behind someone, little more than
// an amber eye. Lightning: the horned lord is near, his arm thrown up, and the dragon goes by close before us, its long
// body after it, round behind him and across his feet. It comes back to his side and draws itself together while the
// lightning runs from his hand into it; then it strikes at us. Mist takes them both, the eye last.
#include "signature_hakkai.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::hakkai {
namespace {
using namespace pen;
#include "hakkai_parts.inc"

constexpr float kRise = 0.95f;                         // he is near
constexpr float kStrike = 1.93f;                       // the dragon strikes
constexpr float kLeave = 2.86f;                        // the mist closes
constexpr V2 kHip{ 1330, 900 }, kArm{ 1185, 560 }, kHand{ 1080, 500 }, kNeck{ 2190, 1070 }, kEye{ 1817, 1426 }, kHinge{ 1890, 1470 }, kMid{ 1230, 950 };
constexpr Tint kWhite{ 1, 1, 1 }, kIce{ 0.42f, 0.80f, 1.0f }, kSnow{ 0.92f, 0.99f, 1.0f }, kAmber{ 1.0f, 0.62f, 0.14f }, kVoid{ 0.012f, 0.014f, 0.030f };

struct Pose {
    float t = 0, lean = 0, bob = 0, arm = 0, late = 0, wind = 0;
    V2 shake{};
};
// He floats, leans about his hips; his arm swings up from the shoulder with the great torn sleeve on it, the cloth last.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float d = std::hypot(at.x - kArm.x, at.y - kArm.y), arm = sm(1215.0f, 1010.0f, at.x) * sm(1000.0f, 880.0f, at.y), end = sm(140.0f, 560.0f, d);
    p = Turn(p, kArm, arm * (mix(q.arm, q.late, end) + end * (0.4f + 0.7f * q.wind) * (deg(3.2f) * std::sin(q.t * 3.9f - d * 0.010f) + deg(1.5f) * std::sin(q.t * 6.7f - d * 0.021f))));
    const float torn = sm(1580.0f, 1760.0f, at.x) * sm(980.0f, 900.0f, at.y);
    p.x += torn * (4.0f + 9.0f * q.wind) * std::sin(q.t * 5.2f - at.x * 0.02f); p.y += torn * 6.0f * std::sin(q.t * 4.4f - at.x * 0.016f);
    const float hem = sm(1080.0f, 1230.0f, at.y) * sm(1310.0f, 1350.0f, at.x) * sm(1540.0f, 1500.0f, at.x);
    p.x += hem * (5.0f + 8.0f * q.wind) * std::sin(q.t * 4.0f - at.y * 0.012f);
    p = Turn(p, kHip, q.lean * (1.0f - 0.7f * sm(950.0f, 1500.0f, at.y)));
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
// The way the dragon takes round him; z: how near to us (behind him below 0).
struct P3 { float x, y, z; };
constexpr P3 kWay[] = { { 3500, 260, -500 }, { 2300, 420, -640 }, { 1250, 700, -760 }, { 100, 800, -560 }, { -690, 1010, -80 }, { -400, 1350, 380 }, { 480, 1500, 480 }, { 1500, 1400, 420 }, { 2750, 1420, 240 }, { 3950, 1080, -60 }, { 2990, 800, -40 }, { 2190, 1070, 60 } };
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
    static constexpr float kAt[][2] = { { 0.10f, 0.0f }, { 0.42f, 1.0f }, { 0.66f, 2.0f }, { 0.84f, 3.0f }, { 0.97f, 4.0f }, { 1.05f, 5.0f }, { 1.16f, 6.0f }, { 1.27f, 7.0f }, { 1.39f, 8.0f }, { 1.50f, 9.0f }, { 1.63f, 10.0f }, { 1.82f, 11.0f } };
    float s = 0.0f;
    for (int j = -3; j <= 3; ++j) {
        const float x = t + 0.018f * j;
        int i = 0;
        while (i + 2 < (int)std::size(kAt) && x > kAt[i + 1][0]) ++i;
        s += mix(kAt[i][1], kAt[i + 1][1], cl((x - kAt[i][0]) / (kAt[i + 1][0] - kAt[i][0])));
    }
    return s / 7.0f;
}
float Near(float z) { return 1500.0f / (1500.0f - std::min(z, 1100.0f)); }
V2 Seen(P3 p) { const float k = Near(p.z); return { kMid.x + (p.x - kMid.x) * k, kMid.y + (p.y - kMid.y) * k }; }

// The head: at `o`, `size` large, turned, looking left as painted or (flip -1) right; its jaw; its mane on the wind.
struct Beast { V2 o; float size, turn, flip, jaw, wind; };
V2 Lay(V2 v, const Beast& b, float t, bool jaw) {
    if (jaw) v = Turn(v, kHinge, b.jaw);
    else {
        const float f = sm(2170.0f, 2600.0f, v.x);
        v = Turn(v, { 2060, 1080 }, f * (deg(4.0f) + deg(4.0f) * b.wind) * std::sin(t * 4.6f - v.x * 0.0065f + v.y * 0.004f));
    }
    const float x = (v.x - kNeck.x) * b.size * b.flip, y = (v.y - kNeck.y) * b.size, c = std::cos(b.turn), s = std::sin(b.turn);
    return { b.o.x + x * c - y * s, b.o.y + x * s + y * c };
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float rise = t - kRise, hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.76f, 1.0f, out)), close = sm(0.0f, 0.60f, out), live = 1.0f - sm(0.30f, 0.76f, out);
    const float flash0 = rise < -0.02f ? 0.0f : sm(-0.02f, 0.01f, rise) * std::exp(-std::max(rise, 0.0f) * 6.0f), flash = hit < -0.02f ? 0.0f : sm(-0.02f, 0.01f, hit) * std::exp(-after * 5.2f);
    const float pass = std::exp(-std::pow((t - 1.24f) / 0.13f, 2.0f)), draw = sm(0.62f, 0.92f, rise) * (1.0f - sm(-0.05f, 0.03f, hit)), lunge = sm(-0.07f, 0.06f, hit), blast = sm(-0.03f, 0.05f, hit) * std::exp(-after * 1.8f);

    Pose q;
    q.t = t;
    {
        const auto arm = [&](float x) {
            const float r = x - kRise, h = x - kStrike;
            return deg(-46.0f) * (1.0f - sm(-0.10f, 0.20f, r)) + deg(6.0f) * std::exp(-std::max(r - 0.2f, 0.0f) * 5.0f) * std::sin(std::max(r - 0.2f, 0.0f) * 13.0f) + deg(17.0f) * sm(0.45f, 0.90f, r) * (1.0f - sm(-0.07f, 0.06f, h)) - deg(13.0f) * sm(-0.07f, 0.06f, h) * (1.0f - 0.6f * sm(0.1f, 0.8f, h));
        };
        q.arm = arm(t); q.late = arm(t - 0.09f);
        q.wind = cl(0.2f + 0.7f * flash0 + 0.8f * pass + 0.9f * blast);
        q.lean = deg(-4.0f) * (1.0f - sm(-0.15f, 0.1f, rise)) - deg(2.6f) * draw + deg(3.0f) * lunge * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + deg(0.7f) * std::sin(t * 1.6f);
        q.bob = 60.0f * (1.0f - sm(-0.15f, 0.12f, rise)) + 9.0f * std::sin(t * 2.2f) + 26.0f * draw - 18.0f * lunge + 30.0f * close;
        const float s = 9.0f * flash0 * flash0 + 5.0f * pass + 13.0f * flash * flash;
        q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.285f, 0.335f, sm(0.0f, 0.9f, t)) + 0.175f * sm(-0.14f, 0.09f, rise) + 0.010f * flash0 - 0.014f * draw + 0.030f * lunge + 0.012f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.016f * close;
    p.midx = mix(1230.0f, 1440.0f, sm(0.45f, 0.95f, rise)); p.midy = 975.0f;
    p.ox = bx; p.oy = ds.y * 0.515f;
    dl->PushTexture(pic);
    const float dim = 0.94f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = p.midx - bx / (p.size * p.u), right = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- the dragon: where its head is, and its body behind it, laid out evenly
    const float u = Head(t);
    const P3 shift{ 150.0f * draw - 60.0f * lunge + 30.0f * std::sin(t * 1.9f), -90.0f * draw - 120.0f * lunge + 16.0f * std::sin(t * 2.4f), -190.0f * draw + 385.0f * lunge * (0.86f + 0.14f * std::exp(-after * 4.0f)) - 160.0f * close };
    constexpr int kFine = 190, kCoil = 72;
    constexpr float kPad = 20.0f / 1074.0f;            // the strip carries a little of itself on past both ends
    constexpr float kTile = 1034.0f, kStep = kTile / 8.0f, kLong = kStep * (kCoil - 1);
    P3 body[kCoil];
    int n = 0;
    {
        P3 last = Way(u);
        float run = 0.0f, next = 0.0f;
        for (int i = 0; i < kFine && n < kCoil; ++i) {
            const float w = u - i * 0.055f;
            if (w < 0.0f) break;
            const P3 c = Way(w);
            const float d = std::hypot(c.x - last.x, c.y - last.y, c.z - last.z);
            while (n < kCoil && next <= run + d) { const float f = d > 0.0f ? (next - run) / d : 0.0f; body[n++] = { mix(last.x, c.x, f), mix(last.y, c.y, f), mix(last.z, c.z, f) }; next += kStep; }
            run += d; last = c;
        }
        for (int i = 0; i < n; ++i) {
            const float a = i * kStep, w = sm(1500.0f, 0.0f, a), wave = sm(100.0f, 900.0f, a);
            body[i].x += shift.x * w; body[i].z += shift.z * w;
            body[i].y += shift.y * w + wave * ((body[i].z < 0.0f ? 62.0f : 28.0f) * std::sin(t * 3.4f - a * 0.0030f) + 60.0f * close);
        }
    }
    const float seen = 0.05f + 0.05f * sm(0.1f, 0.6f, t) + 0.70f * sm(-0.10f, 0.05f, rise) + 0.30f * flash0 - 0.16f * draw + 0.22f * lunge + 0.25f * flash, him = 1.0f - sm(0.52f, 0.84f, out);
    const V2 hand = Him(kHand, q);
    const float held = (0.25f * sm(-0.02f, 0.05f, rise) + 0.75f * sm(0.45f, 0.95f, rise)) * (1.0f - 0.55f * sm(0.05f, 0.5f, hit)) * (0.9f + 0.1f * std::sin(t * 31.0f)) * live;
    const auto coil = [&](bool front) {
        const float* s = kPart[pCoil];
        const float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
        const auto edge = [&](int i, V2& a, V2& b, ImU32& col) {
            const V2 o = Seen(body[i]), f = Seen(body[std::max(i - 1, 0)]), r = Seen(body[std::min(i + 1, n - 1)]);
            const float dx = r.x - f.x, dy = r.y - f.y, d = std::max(std::hypot(dx, dy), 0.001f), at = i * kStep / kLong, w = 235.0f * Near(body[i].z) * (0.80f + 0.20f * sm(0.0f, 0.08f, at)) * std::sqrt(std::max(1.0f - std::pow(at, 3.0f), 0.0f));
            a = { o.x - dy / d * w, o.y + dx / d * w }; b = { o.x + dy / d * w, o.y - dx / d * w };
            const float z = body[i].z, far_ = mix(0.34f, 1.0f, sm(-700.0f, 260.0f, z)), dh = std::hypot(o.x - hand.x, o.y - hand.y), k = (std::max(seen, 0.17f * sm(0.2f, 0.5f, t)) * far_ * 1.12f + 0.30f * held * std::exp(-dh / 420.0f) + 0.45f * flash0 * far_) * live;
            col = IM_COL32(Pen::byte(k * 0.92f), Pen::byte(k * 0.98f), Pen::byte(k * 1.06f), Pen::byte(p.show * him * p.inside(o, false) * sm(1.0f, 0.90f, at)));
        };
        for (int i = n - 2; i >= 0; --i) {
            if ((body[i].z + body[i + 1].z > 0.0f) != front) continue;
            V2 a0, b0, a1, b1; ImU32 c0, c1;
            edge(i, a0, b0, c0); edge(i + 1, a1, b1, c1);
            if ((((c0 | c1) >> IM_COL32_A_SHIFT) & 255) == 0) continue;
            const float u0 = (s[0] + 0.5f + (s[2] - 1.0f) * mix(1.0f - kPad, kPad, (i % 8) / 8.0f)) / kAtlasW, u1 = (s[0] + 0.5f + (s[2] - 1.0f) * mix(1.0f - kPad, kPad, (i % 8 + 1) / 8.0f)) / kAtlasW;
            // three strips across, so that a bend does not crease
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
    Beast b;
    {
        const bool right_ = u > 4.35f && u < 9.0f;
        P3 o = Way(u); o.x += shift.x; o.y += shift.y; o.z += shift.z;
        const P3 f = Way(u + 0.12f), r = Way(u - 0.12f);
        b.o = Seen(o); b.size = Near(o.z); b.flip = u < 8.0f ? -std::sin(kPi * 0.5f * std::clamp((u - 4.35f) / 0.40f, -1.0f, 1.0f)) : (right_ ? -1.0f : 1.0f); b.wind = cl(0.3f + pass + blast);
        const float go = std::atan2(f.y - r.y, right_ ? f.x - r.x : r.x - f.x);           // how steeply down it goes
        const float run = sm(11.0f, 10.2f, u), dip = std::clamp(go - deg(36.0f), deg(-46.0f), deg(20.0f)) * run;
        b.turn = (right_ ? dip : -dip) + deg(9.0f) * draw + deg(17.0f) * lunge + deg(1.4f) * std::sin(t * 2.1f) + deg(6.0f) * close;
        const float shut = deg(27.0f);
        b.jaw = shut * (0.6f + 0.4f * std::sin(t * 9.0f)) * (1.0f - sm(0.9f, 1.05f, t)) + deg(-6.0f) * pass + shut * sm(1.46f, 1.80f, t) * (1.0f - sm(-0.10f, 0.03f, hit)) - deg(12.0f) * lunge * (0.7f + 0.3f * std::exp(-after * 3.0f)) + deg(2.5f) * std::sin(t * 6.0f) * lunge + deg(18.0f) * close;
    }
    const float bz = Way(u).z + shift.z;
    const auto head = [&] {
        const float far_ = mix(0.40f, 1.0f, sm(-700.0f, 200.0f, bz)), k = (std::max(seen, 0.20f * sm(0.15f, 0.45f, t)) * far_ + 0.10f * lunge + 0.40f * flash0 * far_) * live;
        const auto lit = [&](V2 o, Tint& c) { const float d = std::hypot(o.x - hand.x, o.y - hand.y), e = 0.34f * held * std::exp(-d / 520.0f); c = { cl(k * 0.98f + 0.5f * e), cl(k + 0.9f * e), cl(k * 1.04f + e) }; };
        p.part(pJaw, 6, 5, kWhite, him, [&](V2& o, float& e, Tint& c) { o = Lay(o, b, t, true); lit(o, c); e = p.inside(o, false); });
        p.part(pHead, 18, 14, kWhite, him, [&](V2& o, float& e, Tint& c) { o = Lay(o, b, t, false); lit(o, c); e = p.inside(o, false); });
        const V2 e = Lay(kEye, b, t, false);
        const float stare = sm(0.12f, 0.35f, t) * (1.0f - sm(0.82f, 0.98f, out)) * p.inside(e, false) * (0.85f - 0.40f * sm(-0.1f, 0.1f, rise) + 0.30f * draw + 0.40f * flash);
        p.sprite(pRound, e, 105 * b.size, 62 * b.size, b.turn - 0.45f * b.flip, kAmber, 0.62f * stare);
        p.sprite(pRound, e, 30 * b.size, 13 * b.size, b.turn - 0.45f * b.flip, { 1.0f, 0.92f, 0.62f }, 0.80f * stare);
    };

    // ---- the air: indigo with jade in it, light behind him on the beat
    const float warm = (0.12f * sm(0.05f, 0.6f, t) + 0.30f * sm(-0.06f, 0.10f, rise) + 0.40f * flash0 - 0.10f * draw + 0.16f * lunge + 0.35f * flash) * live;
    Air(p, pRound, { 1330, 850 }, 1750, 1250, { 0.17f, 0.24f, 0.44f }, 1.25f * cl(warm));
    Air(p, pCloud0, { 500, 520 }, 1500, 950, { 0.55f, 0.95f, 1.0f }, 1.0f * cl(warm), 0.06f * t);
    Air(p, pCloud0, { 2250, 620 }, 1500, 950, { 0.50f, 0.95f, 0.95f }, 1.0f * cl(warm), -0.06f * t + 0.5f, -1.0f);
    Air(p, pCloud1, { 1300, 1650 }, 2000, 760, { 0.55f, 0.55f, 0.95f }, 0.80f * cl(warm), 0.05f * std::sin(t));
    Haze(p, 5, 7, t * 0.8f, left + 300, right - 200, 1450, top + 200, 950, 300, 3.2f, { 0.07f, 0.10f, 0.20f }, { 0.16f, 0.30f, 0.36f }, 1.15f * cl(warm), 380.0f * flash0 + 420.0f * blast, true);

    // ---- lightning
    const auto bolt = [&](V2 a, V2 z, int seed, float wide, float alpha) {
        constexpr int kN = 14;
        V2 v[kN];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 1.0f), bend = (rnd(seed, 1) - 0.5f) * 0.36f * d;
        for (int j = 0; j < kN; ++j) {
            const float k = (float)j / (kN - 1), s = std::sin(kPi * k), o = bend * s + 22.0f * s * (rnd(seed, 5 + j) - 0.5f);
            v[seed & 1 ? kN - 1 - j : j] = { a.x + dx * k - dy / d * o, a.y + dy * k + dx / d * o };
        }
        Strip(p, seed & 2 ? pBolt : pBolt2, v, kN, alpha, [&](float k, float& w, float& e) { w = wide; e = std::pow(std::sin(kPi * mix(0.05f, 0.95f, k)), 0.6f); return kWhite; });
    };
    if (rise > -0.02f && live > 0.0f) for (int i = 0; i < 4; ++i) {
        const int m = (int)(t * 15.0f + i * 0.3f);
        const float on = std::max(flash0, 0.9f * flash) * live;
        if (on > 0.12f && rnd(20 + i, m) < 0.8f) bolt({ kMid.x + (i - 1.5f) * 620.0f, top - 60.0f }, { kMid.x + (i - 1.5f) * 430.0f + 200.0f * (rnd(21 + i, m) - 0.5f), 760.0f + 380.0f * rnd(22 + i, m) }, m * 9 + i, 150.0f, cl(on * 1.4f));
    }

    // ---- the far part of the dragon, himself, the near part
    coil(false);
    const bool behind = bz < 0.0f && u < 9.0f;
    if (behind) head();
    const float glow = 0.42f + 0.42f * sm(-0.1f, 0.1f, rise) + 0.3f * blast + 0.4f * flash0;
    Haze(p, 47, 8, t, left + 200, right - 200, 1560, 1180, 820, 190, 2.7f, { 0.18f * glow, 0.28f * glow, 0.46f * glow }, { 0.40f * glow, 0.64f * glow, 0.74f * glow }, 0.72f * sm(-0.1f, 0.2f, rise) * live, 260.0f * flash0 + 220.0f * pass + 300.0f * blast);
    p.part(pLord, 28, 32, kWhite, him, [&](V2& o, float& e, Tint& c) {
        const V2 at = o;
        o = Him(o, q);
        const float d = std::hypot(o.x - hand.x, o.y - hand.y), g = 0.50f * held * std::exp(-d / 260.0f), k = seen * (1.0f - 0.30f * sm(1150.0f, 1600.0f, at.y)) * live;
        c = { cl(k * 0.98f + 0.42f * g), cl(k + 0.82f * g), cl(k * 1.05f + g) };
        e = p.inside(o, false);
    });
    if (held > 0.02f) {
        p.sprite(pRound, hand, 260, 230, 0, kIce, 0.34f * held);
        p.sprite(pRound, { hand.x, hand.y - 6 }, 60, 52, 0, kSnow, 0.55f * held * held);
        for (int i = 0; i < 4; ++i) {
            const int m = (int)(t * 14.0f + i * 0.45f);
            if (rnd(30 + i, m) > 0.35f + 0.45f * held) continue;
            const float a = -kPi * (0.05f + 0.95f * rnd(31 + i, m)), d = mix(200.0f, 470.0f, rnd(32 + i, m));
            bolt(hand, { hand.x + std::cos(a) * d, hand.y + std::sin(a) * d }, m * 7 + i, 92.0f, 0.95f * held);
        }
    }
    coil(true);
    if (!behind) {
        // from his hand it runs into the dragon and along it
        const float work = sm(0.52f, 0.70f, rise) * (1.0f - sm(0.10f, 0.45f, hit)) * live;
        if (work > 0.0f) for (int i = 0; i < 3; ++i) {
            const int m = (int)(t * 14.0f + i * 0.4f);
            if (rnd(40 + i, m) < 0.62f) bolt(hand, Lay({ 1960.0f + 260.0f * rnd(41 + i, m), 780.0f + 330.0f * rnd(42 + i, m) }, b, t, false), m * 5 + i, 110.0f, 0.85f * work);
        }
        head();
        if (work > 0.0f) for (int i = 0; i < 3; ++i) {
            const int m = (int)(t * 13.0f + i * 0.4f);
            if (rnd(50 + i, m) > 0.6f) continue;
            const float x = mix(1650.0f, 2350.0f, rnd(51 + i, m)), y = mix(820.0f, 1420.0f, rnd(52 + i, m));
            bolt(Lay({ x, y }, b, t, false), Lay({ x + 330.0f * (rnd(53 + i, m) - 0.5f), y + 330.0f * (rnd(54 + i, m) - 0.5f) }, b, t, false), m * 3 + i, 80.0f, 0.85f * work);
        }
        if (rise > 0.0f && live > 0.0f) for (int i = 0; i < 4; ++i) {
            const int m = (int)(t * 12.0f + i * 0.5f), at = 6 + (int)(rnd(60 + i, m) * 40.0f);
            if (at + 4 >= n || body[at].z < 0.0f || rnd(61 + i, m) > 0.5f) continue;
            const V2 a = Seen(body[at]), z = Seen(body[at + 4]);
            bolt({ a.x, a.y - 120.0f }, { z.x, z.y - 60.0f }, m * 13 + i, 90.0f, 0.70f * live);
        }
    }

    // ---- the strike's light, sparks of it, the mist
    if (flash > 0.01f) {
        const V2 m = Lay({ 1700, 1540 }, b, t, false);
        p.sprite(pRound, m, 1500, 1200, 0, { 0.36f, 0.66f, 0.90f }, 0.42f * flash * flash * live);
        p.sprite(pRays, Lay({ 1900, 1250 }, b, t, false), 1700, 1700, 0.1f * t, kIce, 0.24f * flash * live);
    }
    Sparks(p, 90, 30, t, { p.midx, 1250 }, 1150, 900, 520, kIce, kSnow, sm(-0.05f, 0.2f, rise) * (0.35f + 0.5f * blast + 0.3f * draw) * live);
    Haze(p, 43, 7, t * 1.1f, left + 120, right - 120, ground - 170, ground - 420, 780, 165, 2.6f, { 0.30f * glow, 0.44f * glow, 0.62f * glow }, { 0.58f * glow, 0.84f * glow, 0.94f * glow }, 0.80f * sm(-0.1f, 0.2f, rise) * live, 260.0f * flash0 + 260.0f * pass + 380.0f * blast);
    Haze(p, 31, 11, t, left, right, ground + 20, ground - 230, 850, 170, 2.8f, { 0.13f * glow, 0.18f * glow, 0.32f * glow }, { 0.30f * glow, 0.46f * glow, 0.56f * glow }, 0.78f * sm(0.0f, 0.3f, t) * live, 260.0f * flash0 + 300.0f * pass + 380.0f * blast);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 900, 360, 1.6f, { 0.05f, 0.07f, 0.13f }, { 0.10f, 0.15f, 0.22f }, 0.72f * close * live, 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::hakkai
