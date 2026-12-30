// ui/signature_nihilazanthis.cpp: Deathrall Nihilazanthis. Far off in the dark a cold gem beats like a heart, and each beat
// shows a little more of what carries it. A bladed tail lashes past right in front of us, and behind it he is there: the
// wings burst open. He sinks down, tail raised over him like a scorpion's, and drags all light into his two hands. Then he
// comes at us: three burning orbs leave the one hand, the other cuts its arc, and the tail's blade comes down in front.
// At the end the mist takes him, his eyes and the gem last.
#include "signature_nihilazanthis.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::nihilazanthis {
namespace {
using namespace pen;
#include "nihilazanthis_parts.inc"

constexpr float kLash = 0.46f;                         // the tail goes by
constexpr float kRise = 0.90f;                         // the wings are open
constexpr float kStrike = 1.92f;                       // the orbs leave his hand
constexpr float kLeave = 2.84f;                        // the mist closes
constexpr V2 kGem{ 992, 1256 }, kHeart{ 1030, 1040 };  // the cold gem, and its fire under the skull
constexpr V2 kHip{ 1000, 1500 }, kNeck{ 1085, 800 }, kNape{ 1215, 470 };
constexpr V2 kShoulder[2] = { { 868, 765 }, { 1150, 1125 } }, kPalm[2] = { { 552, 700 }, { 1530, 1108 } };              // left and right on the screen
constexpr V2 kEyes[2] = { { 1166, 663 }, { 1212, 662 } }, kSkull[2] = { { 1040, 836 }, { 1064, 930 } };
constexpr Tint kWhite{ 1, 1, 1 }, kPink{ 1.0f, 0.36f, 0.80f }, kMagenta{ 0.78f, 0.10f, 0.56f }, kHot{ 1.0f, 0.88f, 0.98f }, kCold{ 0.22f, 0.68f, 1.0f }, kNight{ 0.10f, 0.04f, 0.17f }, kViolet{ 0.32f, 0.12f, 0.52f }, kVoid{ 0.014f, 0.006f, 0.026f };

struct Pose {
    float t = 0;
    float crouch = 0, sway = 0, lean = 0, head = 0, breath = 0;
    float open = 0, down = 0, up = 0, open_ = 0, down_ = 0;      // wings: 0 folded in, 1 spread; how far beaten down; how far raised. `_`: the same a moment ago, for the tips
    float arm[2]{}, reach[2]{};                        // turned from the painted pose; how far thrust at us
    float flare = 0;                                   // how wild the mane is
    V2 shake{};
};

// All above the feet: he stands, sinks down and leans.
V2 Him(V2 p, const Pose& q) {
    const V2 at = p;
    const float up = sm(2080.0f, 1380.0f, at.y), chest = sm(760.0f, 940.0f, at.y) * sm(1300.0f, 1080.0f, at.y);
    p.x += (at.x - 1000.0f) * 0.016f * q.breath * chest;
    p = Turn(p, kHip, q.lean * sm(1600.0f, 1080.0f, at.y));
    p.x += q.sway * up; p.y += (q.crouch - 5.0f * q.breath) * up;
    const float hang = sm(640.0f, 320.0f, at.x) * sm(1080.0f, 1160.0f, at.y) * sm(1480.0f, 1400.0f, at.y);              // the long feelers of his hip are never still
    p.y += 13.0f * hang * std::sin(q.t * 2.6f + at.x * 0.009f);
    return { p.x + q.shake.x, p.y + q.shake.y };
}
// Something carried by him at `root`, turned about it as one solid piece.
V2 Held(V2 p, V2 root, float turn, const Pose& q) {
    const V2 o = Him(root, q);
    p = Turn(p, root, turn + q.lean);
    return { o.x + p.x - root.x, o.y + p.y - root.y };
}
V2 Head(V2 p, const Pose& q) { return Held(p, kNeck, q.head, q); }
V2 Mane(V2 p, const Pose& q) {
    const float d = sm(60.0f, 460.0f, std::hypot(p.x - kNape.x, p.y - kNape.y));
    p = Turn(p, kNape, d * (deg(3.0f) * std::sin(q.t * 2.3f - d * 1.6f) - deg(5.0f) * q.flare));
    return Head(p, q);
}
V2 Arm(V2 p, const Pose& q, int i) {
    const V2 s = kShoulder[i], palm = kPalm[i];
    const float d = std::hypot(p.x - s.x, p.y - s.y), r = q.reach[i], big = 1.0f + 0.46f * r * sm(150.0f, 330.0f, d);     // what is nearer is larger
    p = { palm.x + (p.x - palm.x) * big, palm.y + (p.y - palm.y) * big };
    const float k = 1.0f + 0.10f * r * sm(60.0f, 300.0f, d);
    p = { s.x + (p.x - s.x) * k, s.y + (p.y - s.y) * k };
    return Held(p, s, q.arm[i], q);
}
void Beat(float t, float& open, float& down, float& up) {
    static constexpr struct { float t, open, down, up; } kAt[] = {
        { 0.00f, 0.05f, 0, 0.2f }, { 0.66f, 0.00f, 0, 0.7f }, { kRise + 0.03f, 1.00f, 1, 0 }, { 1.16f, 0.92f, 0.30f, 0 }, { 1.70f, 0.16f, 0, 1 }, { kStrike + 0.04f, 1.03f, 1, 0 },
        { 2.26f, 0.98f, 0.26f, 0 }, { 2.58f, 0.92f, 0, 0.22f }, { kLeave, 0.98f, 0.18f, 0 }, { kEnd, 0.30f, 0, 0.3f } };
    int i = 0;
    while (i + 2 < (int)std::size(kAt) && kAt[i + 1].t <= t) ++i;
    const auto &a = kAt[i], &b = kAt[i + 1];
    const float k = sm(a.t, b.t, t);
    open = mix(a.open, b.open, k); down = mix(a.down, b.down, k); up = mix(a.up, b.up, k);
}
// One wing. The other is the same one turned over, set higher as in the painting. The tips come after.
V2 Wing(V2 p, const Pose& q, bool left) {
    constexpr V2 root{ 1185, 1010 };
    float x = p.x - root.x, y = p.y - root.y;
    const float d = std::hypot(x, y), late = sm(180.0f, 1050.0f, d), out = sm(350.0f, 1250.0f, d);
    const float fold = 1.0f - mix(q.open, q.open_, late), down = mix(q.down, q.down_, late), live = std::sin(q.t * 2.5f - late * 1.3f + (left ? 0.7f : 0.0f));
    x *= 1.0f - 0.60f * fold - 0.10f * down; y *= 1.0f - 0.12f * fold - 0.05f * down + 0.05f * q.up;
    V2 v = Turn({ x, y }, { 0, 0 }, deg(-38.0f) * fold + deg(13.0f) * down - deg(9.0f) * q.up + deg(1.4f) * live + out * (deg(-12.0f) * fold + deg(2.4f) * live));
    if (left) v = Turn({ -v.x, v.y }, { 0, 0 }, deg(11.0f));
    const V2 at = left ? V2{ 896, 908 } : root, o = Him(at, q);
    return { o.x + v.x, o.y + v.y };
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

// The tail, from his hip round behind him to the blade: as painted, and raised over him.
constexpr int kLinks = 14, kTailJoints = 64;
constexpr V2 kPainted[kLinks] = { { 208, 1490 }, { 250, 1668 }, { 400, 1776 }, { 640, 1812 }, { 900, 1776 }, { 1130, 1660 }, { 1300, 1490 }, { 1470, 1404 }, { 1630, 1500 }, { 1718, 1700 }, { 1738, 1930 }, { 1680, 2140 }, { 1510, 2256 }, { 1294, 2262 } };
constexpr V2 kRaised[kLinks] = { { 208, 1490 }, { 256, 1674 }, { 430, 1790 }, { 700, 1826 }, { 980, 1800 }, { 1260, 1770 }, { 1530, 1700 }, { 1760, 1560 }, { 1900, 1340 }, { 1950, 1080 }, { 1910, 820 }, { 1800, 600 }, { 1650, 450 }, { 1470, 380 } };
constexpr float kBladePainted = deg(-135.2f), kBladeRaised = deg(-196.0f);

// The heart in the dark: how bright the gem is.
float Pulse(float t) {
    float v = 0.0f;
    for (const float at : { 0.10f, 0.25f, 0.56f, 0.71f, 1.18f, 1.34f, 1.56f, 1.70f }) if (t > at) v = std::max(v, sm(0.0f, 0.05f, t - at) * std::exp(-(t - at - 0.05f) * 6.5f) * (rnd(3, (int)(at * 100)) * 0.2f + 0.8f));
    return cl(v);
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float rise = t - kRise, hit = t - kStrike, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.74f, 1.0f, out)), close = sm(0.0f, 0.60f, out), black = sm(0.28f, 0.72f, out);
    const float blow = rise < -0.06f ? 0.0f : sm(-0.06f, 0.03f, rise) * std::exp(-std::max(rise, 0.0f) * 3.6f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.2f), blast = sm(-0.04f, 0.05f, hit) * std::exp(-after * 2.2f);
    const float draw = sm(0.34f, 0.86f, rise) * (1.0f - sm(-0.02f, 0.03f, hit));                                       // he drags the light in
    const float pulse = std::max(Pulse(t), 0.55f * sm(-0.05f, 0.05f, rise) + 0.35f * flash + 0.10f * std::sin(t * 7.0f) * sm(0.0f, 0.2f, rise));

    Pose q;
    q.t = t;
    {
        float none;
        Beat(t, q.open, q.down, q.up);
        Beat(t - 0.075f, q.open_, q.down_, none);
        const float lunge = sm(-0.10f, 0.05f, hit), settle = std::exp(-after * 5.0f) * std::sin(after * 15.0f), burst = sm(-0.16f, 0.02f, rise);
        q.breath = 0.6f * std::sin(t * 2.4f) + 1.8f * burst * (1.0f - sm(0.1f, 0.5f, rise)) + 1.4f * draw;
        q.crouch = mix(150.0f, 0.0f, burst) - 46.0f * std::sin(kPi * cl((rise + 0.10f) / 0.44f)) + 128.0f * draw - 44.0f * lunge * (1.0f - sm(0.15f, 0.9f, hit)) - 14.0f * q.down + 60.0f * close;
        q.sway = 24.0f * draw - 30.0f * lunge * (1.0f - 0.5f * sm(0.1f, 0.8f, hit)) + 5.0f * std::sin(t * 1.7f);
        q.lean = deg(6.0f) * (1.0f - burst) - deg(3.0f) * std::sin(kPi * cl(rise / 0.5f)) + deg(5.5f) * draw - deg(4.2f) * lunge * (1.0f - 0.65f * sm(0.1f, 0.8f, hit)) + deg(1.0f) * settle + deg(0.7f) * std::sin(t * 1.5f);
        // Head down in the dark; thrown up as the wings open; low and watching us while he gathers; then at us with the blow.
        q.head = deg(15.0f) * (1.0f - burst) - deg(9.0f) * std::sin(kPi * cl((rise + 0.06f) / 0.46f)) + deg(8.0f) * draw - deg(5.0f) * lunge * std::exp(-after * 2.6f) - deg(1.6f) * settle + deg(1.2f) * std::sin(t * 1.9f + 0.6f) + deg(7.0f) * close;
        // Hands: hanging, thrown apart, dragged in low before him, and out: one straight at us, the other round in its arc.
        const float idle = std::sin(t * 2.1f), spread = burst * (1.0f - draw) * (1.0f - lunge);
        q.arm[0] = deg(-52.0f) * (1.0f - burst) + deg(8.0f) * spread - deg(50.0f) * draw + deg(2.0f) * settle + deg(1.6f) * idle - deg(16.0f) * close;
        q.arm[1] = deg(62.0f) * (1.0f - burst) - deg(10.0f) * spread + deg(74.0f) * draw * (1.0f - lunge) - deg(4.0f) * settle + deg(1.6f) * std::sin(t * 2.1f + 1.3f) + deg(20.0f) * close;
        q.reach[0] = -0.22f * (1.0f - burst) - 0.30f * draw + 0.62f * lunge * (0.72f + 0.28f * std::exp(-after * 3.0f)) + 0.05f * settle;
        q.reach[1] = -0.20f * (1.0f - burst) - 0.18f * draw + 0.24f * lunge;
        q.flare = burst * (0.35f + 0.9f * blow) - 0.55f * draw + 0.9f * blast;
        const float s = 5.0f * blow * blow + 17.0f * flash * flash + 2.2f * draw * draw;
        q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) };
    }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.205f, 0.255f, sm(0.0f, 0.75f, t)) + 0.110f * sm(-0.16f, 0.07f, rise) + 0.012f * blow - 0.030f * draw + 0.074f * sm(-0.09f, 0.06f, hit) + 0.018f * flash + 0.008f * sm(0.0f, 0.95f, hit) - 0.020f * close;
    p.midx = 1000.0f; p.midy = 1150.0f;
    p.ox = bx; p.oy = ds.y * mix(0.47f, 0.515f, sm(-0.2f, 0.1f, rise)) + 16.0f * p.u * sm(-0.05f, 0.1f, hit);
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = 1000.0f - bx / (p.size * p.u), right = 1000.0f + (ds.x - bx) / (p.size * p.u), live = 1.0f - black;
    const V2 gem = Him(kGem, q), hand[2] = { Arm(kPalm[0], q, 0), Arm(kPalm[1], q, 1) };
    // how much light each hand holds
    const float ember = 0.20f * sm(-0.02f, 0.10f, rise), held = ember + 0.80f * std::pow(sm(0.36f, 0.98f, rise), 1.5f);
    float hold[2] = { hit < 0.0f ? held : 0.72f + 0.55f * flash, hit < 0.0f ? held * 0.92f : 0.66f + 0.45f * flash };
    for (int i = 0; i < 2; ++i) hold[i] *= (0.94f + 0.06f * std::sin(t * 31.0f + i * 2.0f)) * (1.0f - 0.92f * sm(0.05f, 0.62f, out));

    // ---- the storm of the painting, behind him: violet night first, then burning
    const float storm = (0.20f * sm(0.05f, 0.6f, t) + 0.10f * pulse * (1.0f - sm(-0.1f, 0.0f, rise)) + 0.50f * sm(-0.08f, 0.10f, rise) + 0.16f * blow + 0.30f * sm(-0.02f, 0.10f, hit)) * (1.0f - 0.38f * draw) * live;
    const float burn = sm(-0.02f, 0.12f, hit) * live;
    Air(p, pRound, { 1000, 1050 }, 2500, 1750, mix(kNight, { 0.24f, 0.05f, 0.30f }, burn), 0.95f * cl(storm * 1.7f));
    Air(p, pRound, { 940, 1250 }, 1500, 1250, { 0.50f, 0.08f, 0.46f }, 0.62f * draw * (0.45f + 0.55f * held) * live);
    Air(p, pCloud0, { 330, 640 }, 1700, 1050, mix({ 0.56f, 0.40f, 0.86f }, { 1.0f, 0.72f, 0.80f }, burn), 0.95f * storm, 0.10f * t);
    Air(p, pCloud0, { 1800, 560 }, 1700, 1100, mix({ 0.60f, 0.42f, 0.88f }, { 1.0f, 0.76f, 0.76f }, burn), 0.95f * storm, -0.08f * t + 0.5f, -1.0f);
    Air(p, pCloud1, { 1700, 1500 }, 1700, 900, mix({ 0.50f, 0.38f, 0.80f }, { 1.0f, 0.74f, 0.66f }, burn), 0.80f * storm, -0.10f * t);
    Air(p, pCloud1, { 300, 1480 }, 1700, 900, mix({ 0.50f, 0.38f, 0.80f }, { 0.96f, 0.68f, 0.68f }, burn), 0.80f * storm, 0.10f * t + 0.2f, -1.0f);
    Haze(p, 5, 9, t * 0.8f, left + 300, right - 200, 1500, top + 150, 1000, 330, 3.2f, kViolet, mix(kNight, kMagenta, 0.35f + 0.4f * burn), 0.62f * storm, 420.0f * blow + 520.0f * blast, true);
    if (hit > -0.01f) p.sprite(pRays, hand[0], 2300, 2300, 0.10f * t, { 1.0f, 0.46f, 0.86f }, 0.50f * flash);
    // the cold light of the gem on the air behind him
    p.sprite(pRound, gem, 900, 900, 0, kCold, (0.34f * pulse * (1.0f - 0.5f * sm(-0.1f, 0.1f, rise)) + 0.10f) * live);

    // ---- what light falls on him: little of its own, the gem's cold, and the hands' pink; the blow runs over him from the hand
    const float seen = 0.055f + 0.05f * sm(0.1f, 0.5f, t) + 0.64f * sm(-0.12f, 0.06f, rise) + 0.20f * blow - 0.20f * draw + 0.22f * sm(-0.02f, 0.08f, hit), wave = after * 5200.0f, him = 1.0f - sm(0.54f, 0.84f, out);
    const auto shade = [&](V2 at, Tint& c, float far) {
        const float dg = std::hypot(at.x - gem.x, (at.y - gem.y) * 0.85f), cold = (0.62f * pulse * (1.0f - 0.55f * sm(-0.1f, 0.1f, rise))) * std::exp(-dg * dg / (430.0f * 430.0f)) * far;
        float pink = 0.0f;
        for (int i = 0; i < 2; ++i) { const float d = std::hypot(at.x - hand[i].x, at.y - hand[i].y); pink += hold[i] * std::exp(-d / 420.0f); }
        const float dw = std::hypot(at.x - hand[0].x, at.y - hand[0].y), run = hit > 0.0f ? std::exp(-std::pow((dw - wave) / 460.0f, 2.0f)) * std::exp(-hit * 1.6f) : 0.0f;
        const float low = 1.0f - 0.30f * sm(1500.0f, 2150.0f, at.y), k = seen * low;
        const Tint sky = mix({ 0.86f, 0.74f, 1.16f }, { 1.06f, 0.98f, 1.06f }, sm(-0.05f, 0.1f, hit));
        pink *= 0.55f * far;
        c = { cl((k * sky.r + 0.30f * cold + 0.95f * pink + 0.50f * run) * live), cl((k * sky.g + 0.85f * cold + 0.42f * pink + 0.34f * run) * live), cl((k * sky.b + 1.15f * cold + 0.86f * pink + 0.48f * run) * live) };
    };
    const auto body = [&](const Pen& w, int id, int nx, int ny, float dark, float alpha, auto&& move) {
        w.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, 1.0f); c = { c.r * dark, c.g * dark, c.b * dark }; });
    };

    // ---- wings, far behind, darker than he is
    for (int i = 0; i < 2; ++i) p.part(pWing, 14, 14, kWhite, him, [&](V2& o, float& e, Tint& c) {
        const float d = std::hypot(o.x - 1185.0f, o.y - 1010.0f);
        o = Wing(o, q, i == 0); shade(o, c, 0.55f);
        c = { c.r * 0.74f, c.g * 0.60f, c.b * 0.76f }; e = p.inside(o, true) * mix(1.0f, 0.90f, sm(400.0f, 1200.0f, d));
    });
    Haze(p, 23, 6, t + 3.0f, left + 300, right - 300, 1700, 900, 900, 260, 3.0f, kViolet, mix(kNight, kMagenta, 0.5f), 0.34f * storm, 300.0f * blow, true);        // the air between them and him

    // ---- the tail. It is raised behind him while he gathers, and comes down round him with the blow, the blade last
    V2 tail[kTailJoints + 1]; float blade;
    {
        const auto up_ = [&](float late) { return sm(-0.10f, 0.30f, rise - late) * (1.0f - sm(-0.13f, 0.05f, hit - late * 0.5f)); };
        V2 c[kLinks];
        for (int i = 0; i < kLinks; ++i) {
            const float k = (float)i / (kLinks - 1), r = up_(0.30f * k);
            V2 v{ mix(kPainted[i].x, kRaised[i].x, r), mix(kPainted[i].y, kRaised[i].y, r) };
            const float d = sm(0.10f, 0.8f, k), low = 1.0f - r;
            v.x += (1.0f - sm(-0.4f, 0.0f, rise)) * 190.0f * d * std::sin(k * 5.0f) + d * 20.0f * std::sin(t * 2.4f - k * 6.0f) - 70.0f * d * std::exp(-after * 7.0f) * std::sin(after * 24.0f) * (hit > 0.0f ? 1.0f : 0.0f);
            v.y += d * 17.0f * std::sin(t * 2.0f - k * 5.0f + 1.0f) - 60.0f * d * draw * (1.0f - low);
            const V2 h = Held(kPainted[0], { 780, 1180 }, 0.0f, q);
            const float grip = 1.0f - sm(0.0f, 0.34f, k);
            v.x += (h.x - kPainted[0].x) * grip; v.y += (h.y - kPainted[0].y) * grip;
            c[i] = v;
        }
        for (int i = 0; i <= kTailJoints; ++i) tail[i] = Along(c, kLinks, (float)i / kTailJoints);
        blade = mix(kBladePainted, kBladeRaised, up_(0.24f)) + deg(3.0f) * std::sin(t * 2.2f) + deg(16.0f) * std::exp(-after * 6.0f) * std::sin(after * 21.0f) * (hit > 0.0f ? 1.0f : 0.0f);
    }
    // where the tail ends inside the blade's claws: `o` its last joint, `turn` and `size` the blade's
    const auto grip_ = [](V2* v, int n, V2 o, float turn, float size) {
        const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
        const V2 z{ o.x + 88.0f * ca + 40.0f * sa, o.y + 88.0f * sa - 40.0f * ca };
        for (int i = 0; i < n; ++i) { const float k = (float)(i + 1) / n; v[i] = { mix(o.x, z.x, k), mix(o.y, z.y, k) }; }
    };
    const auto tail_ = [&](float from, float to) {                                                                        // the far half goes behind him, the end with the blade in front
        const int a = (int)(from * kTailJoints), n = (int)(to * kTailJoints) - a + 1;
        constexpr int kEndN = 6;
        V2 v[kTailJoints + 1 + kEndN];
        std::copy(tail + a, tail + a + n, v);
        grip_(v + n, kEndN, tail[a + n - 1], blade, 1.0f);
        Strip(p, pTail, v, n + kEndN, him, [&](float k, float& w, float&) { const float at = mix(from, to, k); w = mix(112.0f, 92.0f, at) * (1.0f - 0.24f * sm(0.10f, 0.0f, at)) * (1.0f - 0.60f * sm(0.80f, 1.0f, at)); const float root = sm(0.22f, 0.04f, at); Tint c; shade(v[(int)(k * (n + kEndN - 1) + 0.5f)], c, 1.0f); return Tint{ c.r * mix(0.92f, 0.74f, root), c.g * mix(0.88f, 0.68f, root), c.b * mix(0.96f, 1.0f, root) }; });
    };
    const auto blade_ = [&] {
        const V2 o = tail[kTailJoints];
        p.part(pBlade, 8, 3, kWhite, him, [&](V2& v, float&, Tint& c) { const float ca = std::cos(blade), sa = std::sin(blade); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; shade(v, c, 1.0f); });
    };
    const bool over = hit > -0.05f;
    tail_(0.0f, 1.0f);
    if (!over) blade_();

    // ---- the mane: live tentacles with golden points, behind and round the painted ones
    static constexpr struct { float x, y, dir, len, curl, width, dark, late; } kHair[] = {
        { 1220, 500, -170, 690, 0.9f, 36, 0.66f, 0.0f }, { 1250, 470, -62, 440, -1.2f, 32, 0.66f, 0.9f }, { 1190, 470, -156, 640, 0.15f, 38, 0.74f, 1.7f }, { 1280, 480, -36, 440, -1.2f, 32, 0.72f, 2.4f }, { 1200, 440, -140, 600, -0.9f, 36, 0.76f, 3.1f },
        { 1270, 440, -78, 430, 0.9f, 34, 0.78f, 4.0f }, { 1170, 520, -180, 640, 0.6f, 36, 0.86f, 4.9f }, { 1300, 520, -18, 390, -0.9f, 32, 0.80f, 5.5f }, { 1185, 410, -136, 470, -0.7f, 36, 0.92f, 0.5f }, { 1225, 380, -104, 380, -1.3f, 34, 0.96f, 2.0f },
        { 1160, 430, -150, 560, 0.45f, 38, 0.98f, 3.6f } };
    for (int i = 0; i < (int)std::size(kHair); ++i) {
        const auto& h = kHair[i];
        if (i == 8) body(p, pMane, 8, 12, 0.96f, 1.0f, [&](V2 o) { return Mane(o, q); });
        constexpr int kN = 22;
        V2 v[kN];
        V2 o = Head({ h.x, h.y }, q);
        const float wild = std::max(q.flare, -0.6f), len = h.len * (0.92f + 0.16f * wild), step = len / (kN - 1);
        for (int j = 0; j < kN; ++j) {
            v[j] = o;
            const float k = (float)j / (kN - 1), swing = 0.30f * std::sin(t * 2.7f + h.late - k * 3.6f) * (0.25f + k) + 0.13f * std::sin(t * 4.6f + h.late * 2.0f - k * 6.5f) * k;
            const float a = deg(h.dir) + q.head * 0.8f + q.lean + (h.curl * (1.0f - 0.55f * std::max(wild, 0.0f))) * (k * 0.9f + 0.7f * k * k) + swing * (1.0f + 0.5f * std::fabs(wild)) + (h.dir < -90.0f ? -0.42f : 0.42f) * draw * k;
            o = { o.x + std::cos(a) * step, o.y + std::sin(a) * step };
        }
        Strip(p, pHair, v, kN, him, [&](float k, float& w, float& e) { w = h.width * mix(1.20f, 0.56f, k); e = i < 8 ? 1.0f : sm(0.02f, 0.26f, k); Tint c; shade(v[(int)(k * (kN - 1) + 0.5f)], c, 1.0f); return Tint{ c.r * h.dark, c.g * h.dark, c.b * h.dark }; });
        Tint c; shade(v[kN - 1], c, 1.0f);
        Set(p, pTip, v[kN - 1], std::atan2(v[kN - 1].y - v[kN - 3].y, v[kN - 1].x - v[kN - 3].x), h.width / 38.0f, { c.r * h.dark, c.g * h.dark, c.b * h.dark }, him * p.inside(v[kN - 1], true));
    }

    // ---- the cold fire on his other shoulder, the root of the tail, and himself
    body(p, pFlameR, 6, 6, 1.0f, 1.0f, [&](V2 o) {
        const float d = sm(1240.0f, 1480.0f, o.x);
        o.x += d * 14.0f * std::sin(t * 6.0f - o.y * 0.013f); o.y += d * 16.0f * std::sin(t * 5.0f - o.x * 0.012f) - 26.0f * d * q.flare;
        return Him(o, q);
    });
    body(p, pTailA, 8, 7, 0.90f, 1.0f, [&](V2 o) { return Held(o, { 780, 1180 }, deg(1.2f) * std::sin(t * 1.9f) * sm(700.0f, 300.0f, o.x), q); });
    body(p, pBody, 20, 22, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });

    // ---- the arc his other hand cuts: it follows the hand round, then thins away
    if (hit > -0.12f && hit < 1.0f) {
        constexpr int kN = 72;
        const float k1 = sm(-0.10f, 0.05f, hit), k0 = 0.96f * sm(0.10f, 0.95f, hit);
        if (k1 > k0 + 0.02f) {
            V2 v[kN];
            const V2 o = Him({ 1372, 1392 }, q);
            for (int j = 0; j < kN; ++j) {
                const float k = mix(k0, k1, (float)j / (kN - 1)), a = deg(mix(128.0f, -62.0f, k)), r = 372.0f + 26.0f * std::sin(k * 4.0f + t * 2.0f) + 50.0f * after;
                v[j] = { o.x + std::cos(a) * r, o.y + std::sin(a) * r };
                const float grip = sm(0.80f, 1.0f, k);
                v[j] = { mix(v[j].x, hand[1].x, grip), mix(v[j].y, hand[1].y, grip) };
            }
            const float e = (1.0f - sm(0.45f, 0.95f, hit)) * live;
            Strip(p, pRibbon, v, kN, 0.34f * e, [&](float k, float& w, float& a) { w = 190.0f * std::pow(std::sin(kPi * mix(0.04f, 0.90f, k)), 0.8f); a = sm(0.0f, 0.2f, k); return kMagenta; });
            Strip(p, pRibbon, v, kN, 0.92f * e, [&](float k, float& w, float& a) { w = 82.0f * std::pow(std::sin(kPi * mix(0.03f, 0.88f, k)), 1.1f); a = sm(0.0f, 0.3f, k) * (1.0f - sm(0.9f, 1.0f, k)); return Tint{ 1.0f, 0.94f, 1.0f }; });
        }
    }
    if (hold[1] > 0.02f) p.sprite(pRound, hand[1], 300 + 180 * hold[1], 300 + 180 * hold[1], 0, kMagenta, 0.55f * cl(hold[1]) * live);
    body(p, pArmR, 9, 5, 1.0f, 1.0f, [&](V2 o) { return Arm(o, q, 1); });
    body(p, pHead, 1, 1, 1.0f, 1.0f, [&](V2 o) { return Head(o, q); });
    if (hold[0] > 0.02f) p.sprite(pRound, hand[0], 360 + 260 * hold[0], 360 + 260 * hold[0], 0, kMagenta, 0.55f * cl(hold[0]) * live);
    if (hit > -0.09f && hit < 0.10f) {                                                                                    // the arm goes out so fast that it leaves its shadow
        Pose b = q;
        const float was = sm(-0.10f, 0.05f, hit - 0.035f);
        b.arm[0] = q.arm[0] - deg(22.0f) * (1.0f - was); b.reach[0] = 0.55f * was;
        body(p, pArmL, 10, 7, 0.9f, 0.34f, [&](V2 o) { return Arm(o, b, 0); });
    }
    body(p, pArmL, 12, 8, 1.0f, 1.0f, [&](V2 o) { return Arm(o, q, 0); });
    body(p, pSpikes, 6, 12, 1.0f, 1.0f, [&](V2 o) {
        constexpr V2 root{ 950, 800 };
        const float d = sm(120.0f, 720.0f, std::hypot(o.x - root.x, o.y - root.y));
        return Held(Turn(o, root, d * (deg(1.5f) * std::sin(t * 2.0f - d) - deg(4.0f) * q.flare)), root, 0.0f, q);
    });

    // ---- the gem, its fire, and four eyes: all that is seen of him at first and at last
    {
        const float wake = sm(0.30f, 0.46f, t) * (1.0f - sm(0.86f, 0.99f, out)), low = 1.0f - sm(-0.1f, 0.05f, rise) * (1.0f - black), beat = cl(pulse) * (1.0f - sm(0.80f, 0.97f, out));
        const V2 heart = Him(kHeart, q);
        p.sprite(pRound, gem, 150, 170, 0, kCold, (0.24f + 0.46f * low) * beat);
        p.sprite(pRound, gem, 62, 84, 0, { 0.66f, 0.95f, 1.0f }, (0.22f + 0.58f * low) * beat);
        p.sprite(pRound, heart, 130, 110, 0.4f, kCold, (0.16f + 0.26f * low) * beat);
        const float stare = wake * (0.30f + 0.62f * std::max(low, draw) + 0.30f * flash);
        for (int i = 0; i < 2; ++i) {
            const V2 e = Head(kEyes[i], q), s = Him(kSkull[i], q);
            const float n = i ? 1.0f : 0.82f;
            p.sprite(pRound, e, 58 * n, 40 * n, -0.5f, kPink, 0.80f * stare);
            p.sprite(pRound, e, 17 * n, 12 * n, -0.5f, kHot, 0.95f * stare);
            p.sprite(pRound, s, 44, 48, 0, kPink, 0.34f * stare);
        }
    }

    // ---- everything is dragged to his hands
    if (draw > 0.02f || (rise > 0.3f && hit < 0.0f)) {
        const float w = sm(0.30f, 0.55f, rise) * (1.0f - sm(-0.10f, 0.0f, hit));
        for (int i = 0; i < 46; ++i) {
            const float life = 0.42f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 41 + i, s = i & 1;
            const float a = rnd(9, n) * 2 * kPi + 1.9f * f, r = mix(620.0f + 620.0f * rnd(10, n), 40.0f, f * f), len = (26.0f + 58.0f * f) * (0.6f + 0.7f * rnd(11, n));
            const V2 o{ hand[s].x + std::cos(a) * r, hand[s].y + std::sin(a) * r };
            p.sprite(pRound, o, len, 13.0f + 9.0f * rnd(12, n), a + 0.42f, i % 3 ? kPink : kHot, 0.85f * w * sm(0.0f, 0.25f, f) * p.inside(o, true));
        }
        for (int s = 0; s < 2; ++s) for (int i = 0; i < 4; ++i) {                                                         // the mist is dragged along
            const float ph = t / 0.62f + i * 0.25f + s * 0.13f, f = ph - std::floor(ph), a = i * 1.6f + s * 2.0f + 2.2f * f + 3.0f * rnd(13, (int)ph * 9 + i), r = mix(760.0f, 60.0f, f);
            const V2 o{ hand[s].x + std::cos(a) * r, hand[s].y + std::sin(a) * r * 0.8f };
            p.sprite(pMist0 + (i + s) % 3, o, mix(460.0f, 110.0f, f), mix(170.0f, 54.0f, f), a + 1.2f, mix(kMagenta, kPink, f), 0.70f * w * std::sin(kPi * f) * p.inside(o, true));
        }
    }
    // ---- the light he holds, as painted: the white middle, the bubble round it, and its rays
    static constexpr float kRay[2][9][2] = { { { -40, 330 }, { -3, 400 }, { 78, 260 }, { 108, 370 }, { 158, 300 }, { 172, 210 }, { 205, 330 }, { 232, 230 }, { 136, 220 } }, { { -92, 270 }, { -36, 330 }, { 80, 240 }, { 132, 330 }, { 24, 210 }, { 180, 170 }, { -140, 190 }, { 52, 200 }, { -64, 170 } } };
    for (int i = 1; i >= 0; --i) {
        const float e = hold[i], s = (i ? 0.86f : 1.0f) * (0.30f + 0.78f * std::min(e, 1.35f)) * (1.0f + 0.4f * std::max(q.reach[i], 0.0f));
        if (e <= 0.02f) continue;
        for (int j = 0; j < 9; ++j) {
            const int n = (int)(t * 15.0f + j * 0.37f) * 13 + j;
            const float flick = 0.70f + 0.50f * rnd(21 + i, n), a = deg(kRay[i][j][0]) + q.arm[i] + 0.10f * (rnd(24 + i, n) - 0.5f) + 0.12f * std::sin(t * 1.3f + j), len = kRay[i][j][1] * s * flick * (0.55f + 0.45f * std::min(e, 1.0f) + 0.5f * flash);
            const V2 o{ hand[i].x + std::cos(a) * (len * 0.5f + 18.0f * s), hand[i].y + std::sin(a) * (len * 0.5f + 18.0f * s) };
            p.sprite(pSpike, o, len * 0.5f, 15.0f * s, a, kWhite, cl(1.6f * e) * 0.90f * live);
        }
        p.sprite(pRound, hand[i], 210 * s, 210 * s, 0, kPink, 0.62f * cl(e) * live);
        Set(p, i ? pStarR : pStarL, hand[i], q.arm[i] + 0.05f * std::sin(t * 9.0f), s, kWhite, cl(0.35f + e) * live);
        p.sprite(pRound, hand[i], 92 * s, 92 * s, 0, { 1.0f, 0.95f, 1.0f }, 0.92f * cl(e * 1.2f) * live);
    }

    // ---- three orbs leave it: out in a flash, a moment burning where the painting has them, and then past us
    if (hit > 0.0f && hit < 1.05f) {
        static constexpr struct { int id; float x, y, late; } kOrbs[] = { { pOrb2, -412, -92, 0.05f }, { pOrb3, -340, 322, 0.09f }, { pOrb1, -285, -400, 0.0f } };
        for (const auto& o : kOrbs) {
            const float x = hit - o.late * 0.6f;
            if (x <= 0.0f) continue;
            const float d0 = std::hypot(o.x, o.y), go = sm(0.34f, 0.86f, x), d = d0 * (1.05f * (1.0f - std::exp(-x * 13.0f)) + 0.16f * x) + 1500.0f * go * go, s = 0.42f + 0.66f * (1.0f - std::exp(-x * 11.0f)) + 1.25f * go * go, a = std::atan2(o.y, o.x);
            const V2 c{ hand[0].x + std::cos(a) * d + 6.0f * std::sin(t * 13.0f + o.x), hand[0].y + std::sin(a) * d + 6.0f * std::sin(t * 11.0f + o.y) };
            const float e = (1.0f - sm(0.62f, 0.92f, x)) * live, in = p.inside(c, false);
            // the stream it draws after it
            const float tail0 = d * sm(0.12f, 0.60f, x), len = d - tail0;
            const V2 m{ hand[0].x + std::cos(a) * (tail0 + len * 0.5f), hand[0].y + std::sin(a) * (tail0 + len * 0.5f) };
            p.sprite(pSpike, m, len * 0.5f, 46.0f * s, a + kPi, { 1.0f, 0.72f, 0.95f }, 0.70f * e * in);
            p.sprite(pRound, c, 330 * s, 300 * s, a, kMagenta, 0.55f * e * in);
            Set(p, o.id, c, a, s, kWhite, 0.96f * e * in, 9, 6, [&](V2 v) { const float back = sm(60.0f, -260.0f, v.x); return V2{ v.x * (1.0f + 0.10f * back * std::sin(t * 19.0f + v.y * 0.03f)), v.y + (4.0f + 15.0f * back) * std::sin(t * 23.0f + v.x * 0.028f + o.x) }; });
            p.sprite(pRound, c, 110 * s, 100 * s, 0, kHot, 0.30f * e * in);
        }
    }
    if (over) blade_();

    // ---- the blow's light over all of it
    if (hit > -0.02f) {
        p.sprite(pRound, hand[0], 1700, 1500, 0, { 1.0f, 0.62f, 0.92f }, 0.66f * flash * flash * live);
        p.sprite(pRound, hand[0], 620, 620, 0, kHot, 0.85f * flash * flash * live);
    }

    // ---- mist: round his feet all the time, thrown aside by wings and blow, over all of him at the end
    const float lit = 0.30f + 0.45f * sm(-0.1f, 0.1f, rise) + 0.25f * burn;
    Haze(p, 31, 9, t, left, right, ground + 30, ground - 330, 900, 210, 2.8f, { kViolet.r * lit, kViolet.g * lit, kViolet.b * lit }, { kMagenta.r * lit * 0.46f, kMagenta.g * lit * 0.8f, kMagenta.b * lit * 0.74f }, 0.80f * sm(0.0f, 0.3f, t) * live, 340.0f * blow + 420.0f * blast);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 900, 380, 1.6f, { 0.10f, 0.04f, 0.16f }, { 0.17f, 0.04f, 0.18f }, 0.75f * close * (1.0f - 0.6f * black), 0.0f, true);

    // ---- the tail goes by, close before us. It covers the change from far off to near.
    const float lash = (t - kLash) / 0.50f;
    if (lash > 0.0f && lash < 1.0f) {
        Pen n = p;
        n.size = 1.0f; n.midx = n.midy = 0.0f; n.oy = ds.y * 0.5f; n.show = vis;
        const float wide = ds.x / p.u;
        const V2 way[] = { { 0.95f * wide, 1050 }, { 0.72f * wide, 560 }, { 0.42f * wide, 150 }, { 0.10f * wide, -70 }, { -0.24f * wide, -20 }, { -0.56f * wide, 260 }, { -0.92f * wide, 720 }, { -1.35f * wide, 1300 } };
        const float at = 0.10f + 0.86f * (1.0f - std::pow(1.0f - lash, 1.5f)), lift = 900.0f * sm(0.55f, 1.0f, lash), e = 1.0f - sm(0.72f, 0.98f, lash);
        constexpr int kN = 48, kEndN = 6;
        V2 v[kN + kEndN];
        for (int i = 0; i < kN; ++i) { const float k = (float)i / (kN - 1); v[i] = Along(way, (int)std::size(way), at - 0.62f * (1.0f - k)); v[i].y -= lift * (1.0f - 0.35f * k); }
        const Tint edge{ 0.34f, 0.27f, 0.46f };
        const V2 a = v[kN - 1], b = v[kN - 3];
        const float turn = std::atan2(a.y - b.y, a.x - b.x) + deg(24.0f);
        grip_(v + kN, kEndN, a, turn, 1.42f);
        Strip(n, pTail, v, kN + kEndN, 0.98f * e, [&](float k, float& w, float&) { w = mix(230.0f, 170.0f, k) * (1.0f - 0.68f * sm(0.70f, 1.0f, k)); const float s = 0.55f + 0.45f * k; return Tint{ edge.r * s, edge.g * s, edge.b * s }; }, false);
        Set(n, pBlade, a, turn, 1.42f, { 0.50f, 0.42f, 0.62f }, 0.98f * e);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::nihilazanthis
