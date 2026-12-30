// ui/signature_crystalgon.cpp: Dragocyene Crystalgon. Far off in blue-green cold he stands small and dark, and his tail comes
// curling toward us: its blade sweeps past close before our eyes. Behind it his wings of ice are open. The tail stands
// high over him, light gathers in his throat, and he strikes: the blade lashes across in front of us, and the cold breaks
// loose. He breathes out frost, the tail comes to rest round his feet, and the mist closes.
#include "signature_crystalgon.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::crystalgon {
namespace {
using namespace pen;
#include "crystalgon_parts.inc"

constexpr float kOpen = 0.94f, kGather = 1.28f, kCut = 1.88f, kLeave = 2.82f;
constexpr V2 kMid{ 672, 610 }, kShoulder{ 735, 690 }, kFar{ 300, 800 }, kFoot{ 560, 1180 }, kMouth{ 612, 470 }, kThroat{ 585, 470 }, kEye{ 583, 385 };
constexpr Tint kIce{ 0.62f, 0.95f, 1.0f }, kSea{ 0.10f, 0.62f, 0.62f }, kBlue{ 0.10f, 0.36f, 0.95f }, kPale{ 0.90f, 1.0f, 1.0f }, kVoid{ 0.003f, 0.010f, 0.018f };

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

// The tail: twelve points from his hip to the blade, each with how near it is to us, at the moments that matter.
struct V3 { float x, y, z; };
constexpr int kJoints = 12, kKeys = 11;
constexpr float kWhen[kKeys] = { 0.0f, 0.50f, 0.74f, 0.94f, 1.28f, 1.66f, 1.80f, 1.89f, 1.98f, 2.26f, 3.40f };
constexpr V3 kPose[kKeys][kJoints] = {
    { {1090,1000,1}, {1300,955,1}, {1500,920,1.05f}, {1700,960,1.15f}, {1880,1090,1.3f}, {2000,1330,1.6f}, {1960,1700,2.1f}, {1650,2100,2.8f}, {1000,2450,3.6f}, {0,2650,4.5f}, {-1300,2700,5.3f}, {-2900,2600,6.0f} },
    { {1090,1000,1}, {1300,955,1}, {1500,920,1.05f}, {1700,960,1.15f}, {1890,1090,1.3f}, {2050,1330,1.6f}, {2080,1680,2.1f}, {1850,2030,2.8f}, {1300,2300,3.6f}, {450,2400,4.5f}, {-700,2300,5.3f}, {-2000,2000,6.0f} },
    { {1090,1000,1}, {1300,955,1}, {1500,920,1.05f}, {1700,950,1.15f}, {1900,1060,1.3f}, {2120,1260,1.6f}, {2280,1540,2.0f}, {2280,1860,2.6f}, {2060,2080,3.3f}, {1600,2130,4.2f}, {1000,1950,5.0f}, {380,1560,5.7f} },
    { {1090,1000,1}, {1300,955,1}, {1500,910,1.05f}, {1700,920,1.15f}, {1910,990,1.3f}, {2140,1110,1.5f}, {2380,1240,1.8f}, {2640,1330,2.2f}, {2900,1330,2.7f}, {3120,1200,3.3f}, {3200,930,3.9f}, {3080,580,4.4f} },
    { {1090,1000,1}, {1290,955,1}, {1470,880,1}, {1600,750,1}, {1690,580,1}, {1740,390,1}, {1740,200,1}, {1690,20,1}, {1590,-130,1}, {1450,-240,1}, {1280,-300,1}, {1100,-300,1} },
    { {1090,1000,1}, {1290,960,1}, {1480,900,1}, {1630,780,1}, {1740,620,1}, {1810,430,1}, {1830,240,1}, {1800,50,1}, {1720,-110,1}, {1600,-230,1}, {1440,-300,1}, {1260,-300,1.05f} },
    { {1090,1000,1}, {1290,955,1}, {1480,890,1}, {1620,780,1.05f}, {1720,650,1.1f}, {1810,500,1.2f}, {1890,340,1.35f}, {1950,170,1.5f}, {1990,0,1.7f}, {1990,-160,1.9f}, {1930,-290,2.1f}, {1810,-370,2.3f} },
    { {1090,1000,1}, {1290,950,1}, {1470,870,1}, {1590,770,1.05f}, {1670,700,1.1f}, {1740,690,1.25f}, {1770,760,1.45f}, {1720,900,1.7f}, {1580,1040,2.0f}, {1360,1130,2.3f}, {1080,1140,2.6f}, {780,1070,2.9f} },
    { {1090,1000,1}, {1295,945,1}, {1480,850,1}, {1585,700,1}, {1530,590,1}, {1390,640,1.1f}, {1240,800,1.2f}, {1060,980,1.35f}, {820,1120,1.5f}, {530,1190,1.7f}, {200,1180,1.9f}, {-130,1090,2.0f} },
    { {1090,1000,1}, {1300,945,1}, {1490,850,1}, {1590,690,1}, {1500,545,1}, {1310,625,1}, {1150,775,1}, {1010,920,1}, {850,1080,1}, {650,1200,1}, {430,1237,1}, {200,1207,1} },
    { {1090,1000,1}, {1300,945,1}, {1490,850,1}, {1590,690,1}, {1500,545,1}, {1310,625,1}, {1150,775,1}, {1010,920,1}, {850,1080,1}, {650,1200,1}, {430,1237,1}, {200,1207,1} },
};
float Smooth(float a, float b, float c, float d, float ta, float tb, float tc, float td, float t) {
    const float w = tc - tb, k = (t - tb) / w, m = (c - a) / (tc - ta) * w, n = (d - b) / (td - tb) * w, k2 = k * k, k3 = k2 * k;
    return (2 * k3 - 3 * k2 + 1) * b + (k3 - 2 * k2 + k) * m + (3 * k2 - 2 * k3) * c + (k3 - k2) * n;
}
V3 Joint(int i, float t) {
    const float far = i / (kJoints - 1.0f), w = i < 3 ? 0.0f : far * far, now = t;
    t -= 0.05f * far * sm(1.0f, 1.3f, t);              // the end follows a little later
    int k = 0;
    while (k + 2 < kKeys && t >= kWhen[k + 1]) ++k;
    const int a = std::max(k - 1, 0), b = k, c = k + 1, d = std::min(k + 2, kKeys - 1);
    const float ta = a == b ? kWhen[b] - 0.3f : kWhen[a], td = d == c ? kWhen[c] + 0.3f : kWhen[d];
    t = std::clamp(t, kWhen[b], kWhen[c]);
    const auto one = [&](float V3::*m) { return Smooth(kPose[a][i].*m, kPose[b][i].*m, kPose[c][i].*m, kPose[d][i].*m, ta, kWhen[b], kWhen[c], td, t); };
    return { one(&V3::x) + 34.0f * w * std::sin(now * 3.3f - far * 4.0f), one(&V3::y) + 28.0f * w * std::sin(now * 2.7f - far * 3.4f + 1.0f), one(&V3::z) };
}
// The same tail as a fine line: where it is, how near, how far along the picture of it.
constexpr int kFineN = 80;
struct Tail { V3 v[kFineN]; float u[kFineN]; };
Tail Laid(float t) {
    V3 j[kJoints];
    for (int i = 0; i < kJoints; ++i) j[i] = Joint(i, t);
    Tail o;
    for (int i = 0; i < kFineN; ++i) {
        const float at = (float)i / (kFineN - 1) * (kJoints - 1);
        const int k = std::min((int)at, kJoints - 2), a = std::max(k - 1, 0), d = std::min(k + 2, kJoints - 1);
        const float f = at - k;
        const auto one = [&](float V3::*m) { const float A = j[a].*m, B = j[k].*m, C = j[k + 1].*m, D = j[d].*m; return 0.5f * (2 * B + (C - A) * f + (2 * A - 5 * B + 4 * C - D) * f * f + (3 * B - A - 3 * C + D) * f * f * f); };
        o.v[i] = { one(&V3::x), one(&V3::y), one(&V3::z) };
        // near parts are longer: measured as if all of it were as far off as he is
        o.u[i] = i ? o.u[i - 1] + std::hypot(o.v[i].x - o.v[i - 1].x, o.v[i].y - o.v[i - 1].y) / (0.5f * (o.v[i].z + o.v[i - 1].z)) : 0.0f;
    }
    const float all = o.u[kFineN - 1];
    for (float& u : o.u) u /= all;
    return o;
}
constexpr float kWide[24] = { 150, 151, 151, 152, 152, 153, 154, 165, 179, 165, 151, 150, 125, 90, 85, 81, 71, 68, 61, 54, 47, 44, 44, 44 };
float Wide(float k) { const float a = cl(k) * 23.0f; const int i = std::min((int)a, 22); return mix(kWide[i], kWide[i + 1], a - i); }
// A strip of a picture along n points: side(i, middle, half width, along, look) says what it is there.
template <class F>
void Band(const Pen& p, int id, int n, float alpha, F&& side) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    p.dl->PrimReserve((n - 1) * 6, n * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i + 1 < n; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i < n; ++i) {
        V2 o, way; float w, along, e = 1.0f; Tint c;
        side(i, o, way, w, along, c, e);
        const float d = std::max(std::hypot(way.x, way.y), 0.001f), nx = -way.y / d * w, ny = way.x / d * w, u = (s[0] + 0.5f + (s[2] - 1.0f) * along) / kAtlasW;
        const ImU32 col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * e));
        p.dl->PrimWriteVtx(p.at({ o.x + nx, o.y + ny }), { u, (s[1] + 0.5f) / kAtlasH }, col);
        p.dl->PrimWriteVtx(p.at({ o.x - nx, o.y - ny }), { u, (s[1] + s[3] - 0.5f) / kAtlasH }, col);
    }
}
float Spring(float x) { return x <= 0.0f ? 0.0f : 1.0f - std::exp(-x * 7.0f) * (std::cos(x * 11.0f) + 0.55f * std::sin(x * 11.0f)); }
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kCut, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.84f, 1.0f, out)), black = sm(0.40f, 0.78f, out), live = 1.0f - black, him = 1.0f - sm(0.52f, 0.84f, out);
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 6.0f), over = sm(-0.02f, 0.05f, hit), blast = over * std::exp(-after * 2.0f);
    const float open = Spring(t - kOpen), close_ = sm(kOpen - 0.10f, kOpen + 0.34f, t), gust = t > kOpen ? std::exp(-(t - kOpen) * 3.4f) : 0.0f;
    const float gather = sm(kGather, kCut - 0.12f, t) * (1.0f - over), drop = sm(-0.12f, 0.04f, hit);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 5.0f * gust * close_ + 15.0f * flash * flash + 4.0f * gather * gather;
    p.size = 0.225f + 0.030f * sm(0.0f, 0.9f, t) + 0.214f * close_ + 0.012f * sm(1.2f, 1.8f, t) - 0.022f * gather + 0.040f * drop - 0.018f * sm(0.0f, 0.8f, hit) - 0.04f * sm(0.0f, 0.95f, out);
    p.midx = kMid.x - s * std::sin(t * 83.0f); p.midy = kMid.y - 30.0f * (1.0f - close_) - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.515f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u), far_ = 1.0f / (0.45f + 0.55f * close_);

    // how he stands: his feet stay; chest, neck and head lean as one
    const float lean = deg(1.2f) * std::sin(t * 1.9f) - deg(3.2f) * gather + deg(5.0f) * drop * std::exp(-after * 1.9f) + deg(3.0f) * (1.0f - close_), sink = 7.0f * std::sin(t * 2.6f) + 26.0f * gather - 16.0f * drop * std::exp(-after * 2.4f);
    const auto stood = [&](V2 v) {
        const float w = sm(1120.0f, 720.0f, v.y);
        const V2 q = Turn(v, kFoot, lean);
        return V2{ mix(v.x, q.x, w), mix(v.y, q.y + sink, w) };
    };
    // a wing: turned about its shoulder, drawn in, its feathers trailing
    const float slow = sm(kOpen + 0.35f, kOpen + 0.75f, t) * (1.0f - gather) * (1.0f - 0.3f * drop), beat = std::sin((t - 1.25f) * 4.0f);
    const float raise = -deg(13.0f) * gather + deg(21.0f) * drop * std::exp(-after * 2.8f) + deg(3.2f) * slow * beat, in = 0.52f * (1.0f - open) + 0.07f * gather - 0.05f * slow * beat;
    const float lag = deg(16.0f) * gust * open * std::sin((t - kOpen) * 10.0f) + deg(8.0f) * gather - deg(17.0f) * drop * std::exp(-after * 3.0f) * std::cos(after * 6.0f) + deg(3.0f) * slow * std::sin((t - 1.45f) * 4.0f);
    const auto wing = [&](V2 v, float extra) {
        const float x = v.x - kShoulder.x, y = v.y - kShoulder.y, far = std::hypot(x, y), arm = sm(60.0f, 260.0f, far);
        V2 q{ kShoulder.x + x * (1.0f - in * arm), v.y };
        q = Turn(q, kShoulder, (raise + extra) * sm(0.0f, 160.0f, far) - deg(16.0f) * (1.0f - open) * arm);
        return Turn(q, kShoulder, lag * sm(300.0f, 1100.0f, far));
    };
    const V2 back = stood(kShoulder), side = stood(kFar);

    // ---- the cold behind him
    const float storm = (0.46f * sm(0.05f, 0.4f, t) + 0.30f * close_ + 0.28f * over) * live;
    Air(p, pRound, { 620, 640 }, 1950 * far_, 1350 * far_, mix({ 0.01f, 0.09f, 0.12f }, { 0.02f, 0.22f, 0.29f }, close_), 0.95f * cl(storm * 1.4f));
    Air(p, pRound, { 640, 420 }, 1050, 820, kSea, (0.18f + 0.16f * close_ + 0.10f * over) * sm(0.1f, 0.5f, t) * live);
    Haze(p, 5, 9, t * 0.9f, wideL + 250, wideR - 200, ground - 300, ceil_ + 80, 900 * far_, 330 * far_, 2.9f, { 0.03f, 0.36f, 0.42f }, { 0.03f, 0.19f, 0.46f }, 0.80f * storm, 420.0f * (blast + 0.6f * gust * close_), true);
    if (over > 0.0f) p.sprite(pRays, stood({ 640, 470 }), 1350 + 400 * flash, 1350 + 400 * flash, 0.05f * t, { 0.40f, 0.85f, 0.95f }, (0.14f + 0.42f * flash) * over * live);

    // ---- light on him
    const float seen = 0.21f + 0.13f * sm(0.1f, 0.5f, t) + 0.52f * close_ - 0.20f * gather + 0.26f * over;
    const V2 throat = stood(kThroat);
    const auto shade = [&](V2 at) {
        const float d = std::hypot(at.x - throat.x, at.y - throat.y), glow = 0.62f * gather * std::exp(-d / 330.0f) + 0.10f * over + 0.42f * flash * std::exp(-d / 1100.0f), k = seen * (1.0f - 0.75f * sm(0.0f, 0.6f, out));
        return Tint{ cl((k * 0.96f + 0.50f * glow) * live), cl((k + 0.92f * glow) * live), cl((k + glow) * live) };
    };

    // ---- the far wing, the near one
    p.part(pWing, 22, 22, kPale, him, [&](V2& o, float&, Tint& c) { V2 q = wing(o, deg(-7.0f)); q = { side.x - (q.x - kShoulder.x) * 0.90f, side.y + (q.y - kShoulder.y) * 0.94f }; c = shade(q); c = { c.r * 0.30f, c.g * 0.50f, c.b * 0.64f }; o = q; });
    p.part(pWing, 24, 24, kPale, him, [&](V2& o, float&, Tint& c) { const V2 q = wing(o, 0.0f); o = { q.x + back.x - kShoulder.x, q.y + back.y - kShoulder.y }; c = shade(o); });

    // ---- the tail behind him, himself, the tail before him. What is very near stands against the light.
    const Tail tail = Laid(t);
    const auto cold = [&](V2 at, float z) { const Tint c = shade(at); const float n = 1.0f - 0.45f * sm(1.6f, 4.5f, z), lift = 0.15f * sm(2.0f, 5.0f, z) * live; return Tint{ c.r * n + 0.2f * lift, c.g * n + 0.9f * lift, c.b * n + 1.2f * lift }; };
    const auto drawn = [&](int from, int to) {
        Band(p, pTail, to - from + 1, him, [&](int i, V2& o, V2& way, float& w, float& along, Tint& c, float& e) {
            i += from;
            const V3 a = tail.v[std::max(i - 1, 0)], z = tail.v[std::min(i + 1, kFineN - 1)], m = tail.v[i];
            o = { m.x, m.y }; way = { z.x - a.x, z.y - a.y }; w = 0.5f * Wide(tail.u[i]) * m.z * (1.0f - 0.10f * sm(0.96f, 1.0f, tail.u[i])); along = tail.u[i]; c = cold(o, m.z); e = i == kFineN - 1 ? 0.0f : 1.0f;
        });
    };
    constexpr int kSplit = 26;
    drawn(0, kSplit);
    p.part(pBody, 16, 20, kPale, him, [&](V2& o, float&, Tint& c) { o = stood(o); c = shade(o); });

    // ---- his throat and eye
    const float stare = (0.35f * close_ + 0.65f * gather + 0.5f * flash + 0.15f * over) * (1.0f - sm(0.6f, 0.9f, out)), burn = gather * (0.86f + 0.14f * std::sin(t * 43.0f)) + 0.8f * flash;
    const V2 eye = stood(kEye);
    p.sprite(pRound, eye, 62, 52, 0, kIce, 0.50f * stare); p.sprite(pRound, eye, 17, 15, 0, kPale, 0.80f * cl(stare));
    p.sprite(pRound, throat, 340 * burn, 300 * burn, 0, kBlue, 0.55f * burn); p.sprite(pRound, throat, 120 * burn, 110 * burn, 0, kIce, 0.85f * cl(burn)); p.sprite(pRound, throat, 46, 46, 0, kPale, 0.9f * cl(burn));

    // ---- the frost he breathes out
    if (hit > -0.03f) {
        const V2 m = stood(kMouth);
        for (int i = 0; i < 38; ++i) {
            const float x = hit + 0.03f - 0.019f * i, f = x / 0.80f;
            if (f <= 0.0f || f >= 1.0f) continue;
            const float a = deg(14.0f) + deg(24.0f) * (rnd(71, i) - 0.5f), far = (420.0f + 780.0f * rnd(72, i)) * (1.0f - std::exp(-x * 4.0f)), r = 46.0f + 210.0f * std::pow(f, 0.7f);
            const V2 o{ m.x + std::cos(a) * far, m.y + std::sin(a) * far - 60.0f * f * f };
            p.sprite(pRound, o, r * 1.7f, r * 1.3f, 0, { 0.16f, 0.72f, 0.90f }, 0.20f * sm(0.0f, 0.05f, f) * (1.0f - sm(0.2f, 1.0f, f)) * live * p.inside(o, true));
            p.sprite(pSmoke0 + (i & 1), o, r * 1.2f, r, i * 1.7f + 0.8f * x, mix({ 0.40f, 0.95f, 1.0f }, { 0.06f, 0.55f, 0.80f }, sm(0.1f, 0.9f, f)), 0.52f * sm(0.0f, 0.05f, f) * (1.0f - sm(0.35f, 1.0f, f)) * live * p.inside(o, true));
        }
    }

    // ---- low mist behind the blade
    const float lit = 0.34f + 0.30f * close_ + 0.26f * over;
    Haze(p, 31, 10, t, wideL, wideR, ground + 30, ground - 300 * far_, 950 * far_, 230 * far_, 2.8f, { 0.16f * lit, 0.72f * lit, 0.76f * lit }, { 0.06f * lit, 0.34f * lit, 0.72f * lit }, 0.70f * sm(0.0f, 0.3f, t) * live, 460.0f * (blast + 0.8f * gust * close_));

    // ---- the tail before him; the blade is brightest while it cuts
    const float swing = sm(1.74f, 1.84f, t) * sm(2.20f, 2.00f, t);
    drawn(kSplit, kFineN - 1);
    {
        const V3 o = tail.v[kFineN - 1], q = tail.v[kFineN - 3];
        const float turn = std::atan2(o.y - q.y, o.x - q.x) - std::atan2(-21.0f, -50.0f), ca = std::cos(turn) * o.z, sa = std::sin(turn) * o.z, edge = (0.35f * flash + 0.25f * swing) * live;
        p.part(pBlade, 6, 4, kPale, him, [&](V2& v, float&, Tint& c) { v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; c = cold(v, o.z); c = { cl(c.r + 0.6f * edge), cl(c.g + edge), cl(c.b + edge) }; });
    }

    // ---- the cold breaks loose
    if (over > 0.0f) {
        p.sprite(pRound, stood({ 640, 520 }), 1900, 1500, 0, { 0.45f, 0.92f, 1.0f }, 0.46f * flash * flash * live);
        for (int i = 0; i < 40; ++i) {
            const float a = rnd(61, i) * 2 * kPi, far = 420.0f + 1250.0f * rnd(62, i), k = 1.0f - std::exp(-after * 6.0f), z = 13.0f * (0.5f + rnd(64, i));
            const V2 o{ 640 + std::cos(a) * far * k, 560 + std::sin(a) * far * k + 150.0f * after * after };
            p.sprite(pRound, o, z, z, 0, i % 3 ? kIce : kPale, 0.85f * (1.0f - sm(0.45f, 1.05f, after)) * live * p.inside(o, true));
        }
    }
    // fine snow in the air
    for (int i = 0; i < 46; ++i) {
        const float life = 2.4f + 1.6f * rnd(52, i), f = std::fmod(t / life + rnd(51, i), 1.0f), r = 5.0f * (0.5f + rnd(53, i)) / p.size;
        const V2 o{ mix(wideL, wideR, std::fmod(rnd(54, i) + 0.10f * f * (i & 1 ? 1.0f : -1.0f) + 1.0f, 1.0f)) + 60.0f * std::sin(t * 1.3f + i), mix(ceil_, ground, f) };
        p.sprite(pRound, o, r, r, 0, kIce, 0.42f * std::sin(kPi * f) * live * p.inside(o, true));
    }

    // ---- mist round his feet, and over all of it at the end
    Haze(p, 33, 5, t * 1.1f, wideL, wideR, ground + 60, ground - 90, 900, 170, 2.6f, { 0.10f * lit, 0.50f * lit, 0.56f * lit }, { 0.04f * lit, 0.24f * lit, 0.52f * lit }, 0.55f * close_ * live, 300.0f * blast);
    const float shut = sm(0.04f, 0.56f, out);
    if (shut > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 1000, 420, 1.6f, { 0.03f, 0.20f, 0.24f }, { 0.02f, 0.10f, 0.22f }, 0.72f * shut * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::crystalgon
