// ui/signature_accursed.cpp: Poltiquette, Accursed Lord. The figure of his art, cut out and in pieces:
// he comes with his cloak held shut, throws it open on all he has taken, plants his foot, raises his
// glass, and his eyes catch the light. The eyes on his clothes never rest.
#include "signature_accursed.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::accursed {
namespace {
#include "accursed_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kOpen = 0.80f, kSnap = 0.33f;          // the cloak is thrown open, and how long that takes
constexpr float kPlant = 0.92f, kStomp = 1.28f;        // his raised foot comes down, and lands
constexpr float kToast = 1.10f, kHigh = 1.68f;         // the glass goes up, and is as high as it goes
constexpr float kGlint = 1.76f;                        // his eyes catch the light, and his head turns
constexpr float kLeave = 2.87f;                        // he goes

struct V2 { float x, y; };
struct Tint { float r, g, b; };
constexpr Tint kWhite{ 1, 1, 1 };

float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }
float mix(float a, float b, float k) { return a + (b - a) * k; }
float dist(V2 a, V2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
// The same "random" 0..1 for the same two numbers.
float rnd(int a, int b) {
    uint32_t h = (uint32_t)a * 374761393u + (uint32_t)b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFF) / 16777215.0f;
}
// Smooth noise, about -1..1, one cell to a unit.
float noise(float x, float y, int seed) {
    const int i = (int)std::floor(x), j = (int)std::floor(y);
    float u = x - i, v = y - j;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    auto at = [&](int a, int b) { return rnd(i + a + seed * 57, (j + b) * 131 + seed * 7) * 2.0f - 1.0f; };
    return (at(0, 0) * (1 - u) + at(1, 0) * u) * (1 - v) + (at(0, 1) * (1 - u) + at(1, 1) * u) * v;
}
V2 Turn(V2 p, V2 o, float a) {
    const float c = std::cos(a), s = std::sin(a), x = p.x - o.x, y = p.y - o.y;
    return { o.x + x * c - y * s, o.y + x * s + y * c };
}

// How he stands at one moment.
struct Pose { float t = 0, plant = 0, toast = 0, look = 0, tuck = 0; };       // `tuck`: 1 drawn in under the cloak

// ---- the cloak. It hangs from behind his shoulder; `s` runs along it to the edge he holds, `r` down it.
// Shut, it goes round him to his other side and shows its black outside; open, it is as painted.
constexpr float kFrom = 640.0f, kTop = 540.0f, kLong = 1270.0f, kEye = 2700.0f;
constexpr int kAcross = 30, kDown = 15;
float Edge(float y) {                                  // the painted edge, a little beyond it
    constexpr V2 e[] = { { 527, 1338 }, { 640, 1342 }, { 730, 1356 }, { 830, 1385 }, { 920, 1430 }, { 1010, 1480 }, { 1130, 1504 }, { 1560, 1504 }, { 1650, 1498 }, { 1692, 1478 }, { 1732, 1430 }, { 1781, 1380 }, { 1812, 1316 } };
    if (y <= e[0].x) return e[0].y;
    for (int i = 1; i < 13; ++i) if (y < e[i].x) return mix(e[i - 1].y, e[i].y, (y - e[i - 1].x) / (e[i].x - e[i - 1].x));
    return e[12].y;
}
float Opened(float t, float r) {                       // he flings it: the hem whips after the hand, swings too far, and settles
    const float u = t - kOpen - 0.07f * r, k = 1.0f - std::pow(cl(u / kSnap), 1.35f), a = u - 0.72f * kSnap;
    return 1.0f - k * k * k + (a > 0.0f ? 0.10f * std::sin(a * 12.0f) * std::exp(-a * 5.0f) : 0.0f) - 0.02f * std::sin(kPi * cl((t - kOpen + 0.26f) / 0.30f));
}
struct Cloth {
    V2 at[kDown + 1][kAcross + 1];
    float close[kDown + 1][kAcross + 1];               // how much larger it is for being nearer to us
    float face[kDown + 1][kAcross + 1];                // cosine of how it is turned: 1 its lining at us, -1 its outside
    explicit Cloth(float t) {
        for (int j = 0; j <= kDown; ++j) {
            const float r = (float)j / kDown, e = Opened(t, r), shut = 1.0f - e, y = kTop + kLong * r;
            // Shut, it goes out over the end of his shoulder and falls from there, and it stays there until the side he holds has gone by.
            const float falls = mix(765.0f, 1375.0f, std::pow(r, 1.45f)), over = 838.0f - falls, wide = 0.5f * (over + std::sqrt(over * over + 900.0f));
            const float stays = mix(cl(shut) * cl(shut) * cl(shut), sm(0.42f, 0.57f, shut), sm(0.65f, 0.15f, r));
            const float len = mix(Edge(y) - kFrom, mix(745.0f, 1585.0f, std::pow(r, 1.05f)) + 1.45f * wide, cl(shut)), x0 = mix(kFrom, falls + wide, stays);
            float x = x0, z = 0.0f;
            for (int i = 0; i <= kAcross; ++i) {
                const float s = (float)i / kAcross, a = kPi * 1.02f * sm(0.0f, 0.34f, s) * shut;
                if (i) { x += std::cos(a) * len / kAcross; z += std::sin(a) * len / kAcross; }
                const float round = (x - 600.0f) / 300.0f, top = 512.0f + 34.0f * std::exp(-(x - 600.0f) * (x - 600.0f) / 9000.0f) + (round < 0.0f ? 92.0f : 58.0f) * round * round, hem = mix(1740.0f, 2190.0f, cl(shut) * cl(shut) * cl(shut)) - 22.0f * std::cos(s * 9.0f);
                float px = x, py = mix(y, mix(top, hem, r), cl(shut));
                const float loose = r * (0.35f + 0.65f * s) * (0.5f + 0.5f * e);                     // it is never still
                px += loose * 13.0f * std::sin(t * 1.9f - r * 2.6f + s * 3.0f);
                py += loose * 9.0f * std::sin(t * 1.6f + s * 4.0f);
                const float gust = std::sin(kPi * cl((t - kOpen - 0.04f) / 0.80f));
                px += gust * r * 36.0f * std::sin(s * 8.0f - t * 17.0f) * s; py -= gust * 46.0f * r * s * s;
                // Open, the side he holds comes towards us: furthest as it is flung out, and it stays a little nearer.
                const float out_z = cl(e) * std::pow(s, 1.4f) * (300.0f + 380.0f * std::sin(kPi * cl((t - kOpen - 0.06f) / 0.70f)) + 22.0f * std::sin(t * 1.5f));
                const float near_k = kEye / (kEye - std::min(z + out_z, 1000.0f));
                py += 150.0f * (1.0f - r) * (1.0f - r) * s * std::sin(kPi * cl(e));                 // his hand passes below his collar
                close[j][i] = near_k;
                at[j][i] = { 640.0f + (px - 640.0f) * near_k, 900.0f + (py - 900.0f) * near_k };
                face[j][i] = std::cos(a);
            }
        }
    }
    template <class T, class F> static T blend(const F& get, float s, float r, T (*lerp)(T, T, float)) {
        const float u = cl(s) * kAcross, v = cl(r) * kDown; const int i = std::min((int)u, kAcross - 1), j = std::min((int)v, kDown - 1);
        return lerp(lerp(get(j, i), get(j, i + 1), u - i), lerp(get(j + 1, i), get(j + 1, i + 1), u - i), v - j);
    }
    V2 where(float s, float r) const {
        return blend<V2>([&](int j, int i) { return at[j][i]; }, s, r, [](V2 a, V2 b, float k) { return V2{ mix(a.x, b.x, k), mix(a.y, b.y, k) }; });
    }
    float turned(float s, float r) const { return blend<float>([&](int j, int i) { return face[j][i]; }, s, r, [](float a, float b, float k) { return mix(a, b, k); }); }
    float nearer(float s, float r) const { return blend<float>([&](int j, int i) { return close[j][i]; }, s, r, [](float a, float b, float k) { return mix(a, b, k); }); }
    V2 painted(V2 p) const { return { (p.x - kFrom) / (Edge(p.y) - kFrom), (p.y - kTop) / kLong }; }   // a point of the painting, as s and r
};

// ---- the raised leg. Its boot is one strip from top to ankle, bent at the knee as it is painted and all but
// straight when he stands on it; the foot goes on from its end, and the heel stands by itself.
constexpr int kSects = 24;
constexpr float kLegLong = 1000.0f, kLegWide = 320.0f;
struct Sect { float fx, fy, bx, by; };                 // a cross section, as painted: its front and its back
constexpr Sect kSect[kSects + 1] = {
    { 175.0f, 1068.0f, 304.0f, 1292.0f }, { 146.1f, 1107.5f, 287.3f, 1299.7f }, { 117.6f, 1146.9f, 270.4f, 1307.6f },
    { 91.7f, 1184.5f, 251.6f, 1317.9f }, { 68.7f, 1219.9f, 230.5f, 1331.0f }, { 49.7f, 1259.9f, 211.5f, 1344.3f },
    { 36.8f, 1306.5f, 196.8f, 1357.2f }, { 25.7f, 1359.7f, 188.7f, 1366.6f }, { 20.7f, 1413.5f, 187.5f, 1377.9f },
    { 28.2f, 1463.6f, 194.1f, 1391.2f }, { 57.5f, 1505.7f, 206.7f, 1398.9f }, { 98.5f, 1528.5f, 224.9f, 1403.2f },
    { 141.5f, 1539.4f, 246.1f, 1405.5f }, { 183.3f, 1544.8f, 269.5f, 1406.8f }, { 224.7f, 1548.0f, 293.5f, 1407.0f },
    { 266.1f, 1549.4f, 317.7f, 1406.3f }, { 305.5f, 1551.3f, 343.9f, 1404.8f }, { 343.0f, 1553.3f, 372.0f, 1404.0f },
    { 379.2f, 1556.3f, 401.4f, 1401.4f }, { 413.3f, 1563.9f, 432.7f, 1391.7f }, { 444.8f, 1578.4f, 466.6f, 1371.0f },
    { 472.7f, 1593.3f, 503.9f, 1350.2f }, { 497.7f, 1606.4f, 544.4f, 1333.1f }, { 521.3f, 1619.2f, 586.2f, 1316.5f },
    { 545.0f, 1632.0f, 628.0f, 1300.0f }
};
constexpr V2 kAnkle{ 588, 1462 }, kHeel{ 690, 1410 };
struct Leg {
    V2 mid[kSects + 1], half[kSects + 1], from{}, to{};
    float turn = 0, k = 1, ankle = 0, heel = 0;
    explicit Leg(const Pose& q) {
        auto m = [](int i) { return V2{ (kSect[i].fx + kSect[i].bx) * 0.5f, (kSect[i].fy + kSect[i].by) * 0.5f }; };
        k = mix(1.0f, 0.91f, q.plant) - 0.12f * q.tuck; ankle = -0.35f * q.plant; heel = -0.49f * q.plant;
        V2 at = Turn(m(0), { 262, 1130 }, -0.56f * q.tuck);
        at.x += 14.0f * q.plant; at.y -= 6.0f * q.plant;
        for (int i = 0; i <= kSects; ++i) {
            const V2 a = m(std::max(i - 1, 0)), b = m(std::min(i + 1, kSects));
            const float way = std::atan2(b.y - a.y, b.x - a.x);
            const float f = (float)i / kSects, stand = mix(1.68f, 1.62f, sm(0.2f, 0.6f, f)), hx = (kSect[i].fx - kSect[i].bx) * 0.5f, hy = (kSect[i].fy - kSect[i].by) * 0.5f;
            const float now = mix(way, stand, q.plant) - 0.56f * q.tuck - 0.25f * q.tuck * sm(0.25f, 0.55f, f), off = std::atan2(hy * std::cos(way) - hx * std::sin(way), hx * std::cos(way) + hy * std::sin(way));
            const float across = now + mix(off, kPi * 0.5f, q.plant * 0.85f), w = std::hypot(hx, hy) * k;
            if (i) { const V2 p = m(i - 1), n = m(i); const float d = dist(p, n) * k, chord = std::atan2(n.y - p.y, n.x - p.x), bend = mix(chord, stand, q.plant) - 0.56f * q.tuck - 0.25f * q.tuck * sm(0.25f, 0.55f, f); at.x += d * std::cos(bend); at.y += d * std::sin(bend); }
            mid[i] = at; half[i] = { w * std::cos(across), w * std::sin(across) };
            turn = now - way;
        }
        from = m(kSects); to = at;
    }
    V2 strip(V2 p) const {                             // a point of the strip
        const float s = std::clamp(p.x / kLegLong, 0.0f, 1.0f) * kSects, n = 1.0f - 2.0f * p.y / kLegWide; const int i = std::min((int)s, kSects - 1);
        const float f = s - i;
        return { mix(mid[i].x, mid[i + 1].x, f) + n * mix(half[i].x, half[i + 1].x, f), mix(mid[i].y, mid[i + 1].y, f) + n * mix(half[i].y, half[i + 1].y, f) };
    }
    V2 foot(V2 p) const {                              // a point of the painted foot
        const V2 o = Turn(Turn(p, kAnkle, ankle), from, turn);
        return { to.x + (o.x - from.x) * k, to.y + (o.y - from.y) * k };
    }
    V2 spike(V2 p) const { return foot(Turn(p, kHeel, heel)); }
};
// ---- his other foot stands on its heel, its sole to us. It is painted with the toe straight up: the toe comes
// down towards us, so the sole is shorter and its tip broader; the heel stays where it is.
V2 Toe(V2 p) {
    const float across = sm(985.0f, 1062.0f, p.x) * (1.0f - sm(1238.0f, 1275.0f, p.x)), down = sm(1880.0f, 1945.0f, p.y) * (1.0f - cl((p.y - 1945.0f) / 295.0f));
    return { p.x + (p.x - 1140.0f) * 0.16f * across * down, p.y + 92.0f * across * down };
}
// ---- the arm with the glass: his elbow is behind him, and the forearm comes up from it.
constexpr V2 kWrist{ 288, 888 }, kFoot{ 196, 802 };    // the wrist; the foot of the glass, on his hand
V2 Hand(V2 p, const Pose& q, V2* elbow = nullptr) {
    const float a = 0.72f * q.toast, len = 117.0f + 98.0f * std::max(q.toast, 0.0f);
    const V2 e{ mix(405.0f, 392.0f, q.toast) + 215.0f * q.tuck, mix(908.0f, 722.0f, q.toast) + 60.0f * q.tuck }, d = Turn({ -0.985f, -0.171f }, { 0, 0 }, a), w{ e.x + d.x * len, e.y + d.y * len };
    if (elbow) *elbow = { e.x - 52.0f * q.toast, e.y + 26.0f * q.toast };               // the sleeve bends a little further out
    const V2 o = Turn(p, kWrist, a);
    return { o.x - kWrist.x + w.x, o.y - kWrist.y + w.y };
}
V2 Glass(V2 p, const Pose& q) {                        // it stays nearly upright in his hand
    const V2 f = Hand(kFoot, q), o = Turn(p, kFoot, 0.12f * q.toast + 0.02f * std::sin(q.t * 2.2f));
    return { o.x - kFoot.x + f.x, o.y - kFoot.y + f.y };
}
// ---- his head turns to his glass. The plumes and the wing of his hat go after it.
V2 Head(V2 p, const Pose& q) {
    const float t = q.t, face = std::exp(-((p.x - 655) * (p.x - 655) + (p.y - 420) * (p.y - 420)) / (2 * 95.0f * 95.0f));
    p.x -= 13.0f * q.look * face; p.y += 4.0f * q.look * face;
    const float plume = sm(265.0f, 60.0f, p.y) * (1.0f - sm(715.0f, 760.0f, p.x)), wing = sm(740.0f, 920.0f, p.x) * sm(400.0f, 240.0f, p.y);
    p.x += plume * (13.0f * std::sin(t * 2.1f + p.y * 0.012f) + 16.0f * q.look) + wing * 5.0f * std::sin(t * 1.7f + 1.0f);
    p.y += wing * 7.0f * std::sin(t * 1.9f) + plume * 4.0f * std::sin(t * 2.6f);
    return Turn(p, { 655, 500 }, -0.105f * q.look + 0.010f * std::sin(t * 1.5f));
}
V2 Breath(V2 p, float t) { p.y -= 3.2f * std::sin(t * 2.0f) * sm(1000.0f, 560.0f, p.y); return p; }

// The things he has taken: each hangs by itself, turning a little, up and down.
struct Thing { int part; V2 at; float beat; };
constexpr Thing kHeld[] = {                            // on the lining
    { pCutlery, { 770, 920 }, 0.4f }, { pPlate1, { 1007, 984 }, 2.1f }, { pBookG, { 1255, 990 }, 3.7f }, { pBookB, { 845, 1180 }, 5.0f }, { pMaskR, { 1020, 1205 }, 1.2f },
    { pTumbler, { 1185, 1225 }, 2.9f }, { pShard1, { 1365, 1215 }, 4.3f }, { pPlate2, { 932, 1410 }, 0.9f }, { pScissors, { 1145, 1425 }, 5.6f }, { pKnife, { 1325, 1365 }, 2.4f }, { pBookO, { 1285, 1585 }, 3.3f },
};
constexpr Thing kBehind[] = { { pTumblerP, { 349, 1280 }, 1.7f }, { pShard2, { 490, 1222 }, 3.1f }, { pKnifeL, { 70, 1170 }, 4.6f }, { pMaskB, { 670, 1328 }, 0.2f } };
V2 Hang(V2 p, const Thing& k, float t, float free) {
    p = Turn(p, k.at, free * (0.075f * std::sin(t * 1.5f + k.beat) + 0.03f * std::sin(t * 2.7f + k.beat * 2.0f)));
    return { p.x + free * 8.0f * std::sin(t * 1.1f + k.beat * 1.7f), p.y + free * 13.0f * std::sin(t * 1.8f + k.beat) };
}

// Where an eye looks: along its opening (-1..1) and across it. It holds, then darts, and trembles all the while; each in its own time.
V2 Dart(int k, float t) {
    const float pace = mix(3.0f, 6.2f, rnd(k, 401)), ph = t * pace + rnd(k, 402) * 9.0f + 0.45f * std::sin(t * mix(1.3f, 2.9f, rnd(k, 403)) + k), f = ph - std::floor(ph);
    const int n = (int)std::floor(ph);
    auto spot = [&](int i) { const float a = rnd(k * 31 + 7, i) * 2 - 1, far_k = rnd(k * 17 + 3, i) < 0.24f ? 0.15f : 1.0f; return V2{ (a < 0 ? -1.0f : 1.0f) * std::pow(std::fabs(a), 0.6f) * far_k, rnd(k * 13 + 5, i) * 2 - 1 }; };
    const V2 a = spot(n - 1), b = spot(n);
    const float go = sm(0.0f, 0.055f * pace, f), over = 0.10f * std::sin(kPi * cl(f / (0.12f * pace)));
    return { mix(a.x, b.x, go + over) + 0.10f * noise(t * 23.0f, (float)k, 61), mix(a.y, b.y, go) + 0.22f * noise(t * 27.0f, (float)k, 62) };
}

struct Pen {
    ImDrawList* dl;
    float ox, oy, u, size, cr, sr, show, bottom;
    float midx, midy;
    ImVec2 at(V2 p) const {
        const float x = (p.x - midx) * size, y = (p.y - midy) * size;
        return { ox + (x * cr - y * sr) * u, oy + (x * sr + y * cr) * u };
    }
    // One piece as nx by ny cells. move(p, a, shade) puts each corner where it belongs.
    // `lines(f, across)` may gather the cells: f 0..1 along the piece in, 0..1 out.
    static float even(float f, bool) { return f; }
    template <class F, class G = float (*)(float, bool)>
    void part(int id, int nx, int ny, Tint c, float alpha, F&& move, G&& lines = even, bool sinks = true) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        const float* p = kPart[id];
        dl->PrimReserve(nx * ny * 6, (nx + 1) * (ny + 1));
        const unsigned base = dl->_VtxCurrentIdx;
        for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
            const unsigned q = base + j * (nx + 1) + i, d = q + nx + 1;
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(d + 1));
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
        auto byte = [](float x) { return (int)(cl(x) * 255.0f + 0.5f); };
        for (int j = 0; j <= ny; ++j) for (int i = 0; i <= nx; ++i) {
            const float fx = p[2] * lines((float)i / nx, true), fy = p[3] * lines((float)j / ny, false);
            V2 v{ p[4] + fx * p[6], p[5] + fy * p[6] };
            float a = 1.0f, s = 1.0f;
            move(v, a, s);
            const ImVec2 o = at(v);
            if (sinks) a *= sm(0.0f, 30.0f * u, bottom - o.y);                   // no hard cut at the foot of the screen: he goes into the mist
            dl->PrimWriteVtx(o, { (p[0] + fx) / kAtlasW, (p[1] + fy) / kAtlasH }, IM_COL32(byte(c.r * s), byte(c.g * s), byte(c.b * s), byte(a * alpha)));
        }
    }
    // A puff of smoke or a soft light round a point of his.
    void sprite(int id, V2 o, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = kPart[id];
        const float ca = std::cos(turn), sa = std::sin(turn);
        part(id, 1, 1, c, alpha, [&](V2& v, float&, float&) {
            const float a = ((v.x - p[4]) / p[2] * 2 - 1) * rx, b = ((v.y - p[5]) / p[3] * 2 - 1) * ry;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
        }, even, false);
    }
    // A long thin light, gone before it meets the edge of the screen.
    void ray(V2 o, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = kPart[pRound];
        const float ca = std::cos(turn), sa = std::sin(turn), w = ImGui::GetIO().DisplaySize.x;
        part(pRound, 16, 1, c, alpha, [&](V2& v, float& s, float&) {
            const float a = ((v.x - p[4]) / p[2] * 2 - 1) * rx, b = ((v.y - p[5]) / p[3] * 2 - 1) * ry;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
            const ImVec2 q = at({ o.x + a * ca, o.y + a * sa });
            s = sm(0.0f, 130.0f * u, std::min(std::min(q.x, w - q.x), std::min(q.y, bottom - q.y)));
        }, even, false);
    }
    // Any four-cornered cell of a piece.
    struct Corner { V2 p; float u, v, a; Tint c; };
    void cell(const Corner (&k)[4], float alpha) const {
        dl->PrimReserve(6, 4);
        const unsigned b = dl->_VtxCurrentIdx;
        for (int i : { 0, 1, 2, 0, 2, 3 }) dl->PrimWriteIdx((ImDrawIdx)(b + i));
        auto byte = [](float x) { return (int)(cl(x) * 255.0f + 0.5f); };
        for (const Corner& c : k) dl->PrimWriteVtx(at(c.p), { c.u, c.v }, IM_COL32(byte(c.c.r), byte(c.c.g), byte(c.c.b), byte(c.a * alpha * show)));
    }
};
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.20f, 1.0f, out));
    const float open = cl(Opened(t, 0.4f)), burst = t > kOpen + 0.14f ? std::exp(-(t - kOpen - 0.14f) / 0.36f) : 0.0f, stomp = t > kStomp ? std::exp(-(t - kStomp) / 0.13f) : 0.0f;
    const float after = t - kGlint, flash = after > 0.0f ? std::exp(-after / 0.20f) : 0.0f, awake = sm(-0.10f, 0.16f, after) * (1.0f - out);
    // Once the cloak is open his power fills the place: more mist pours off him, and all of it trembles.
    const float power = sm(kOpen + 0.12f, kOpen + 0.40f, t) * (1.0f - sm(kLeave - 0.10f, kLeave + 0.25f, t)), quake = power * (0.40f + 0.75f * burst + 0.45f * flash);

    Pose q;
    q.t = t;
    {
        const float k = cl((t - kPlant) / (kStomp - kPlant));
        q.plant = k * k * (1.6f - 0.6f * k) + 0.018f * stomp * std::sin((t - kStomp) * 40.0f);
        const float g = cl((t - kToast) / (kHigh - kToast)), e = g * g * g * (g * (g * 6.0f - 15.0f) + 10.0f);
        q.toast = -0.22f * (1.0f - sm(kOpen, kToast, t)) + e - 0.05f * std::sin(kPi * cl((t - kToast + 0.10f) / 0.30f)) + 0.045f * std::sin(kPi * cl((t - kHigh + 0.16f) / 0.40f)) + 0.018f * std::sin(t * 2.0f) * e;
        q.tuck = 1.0f - sm(kOpen + 0.03f, kOpen + 0.24f, t);
        q.look = sm(kGlint - 0.06f, kGlint + 0.36f, t);
    }
    const Cloth cloth(t);

    // He stands far back in the dark, and comes nearer as the cloak goes open. He is in the middle of the mat, head to foot.
    Pen p{};
    const float near_k = 1.0f - cl((t - kOpen - 0.03f) / 0.50f), come_on = 1.0f - near_k * near_k * near_k, seen = sm(kOpen + 0.03f, kOpen + 0.21f, t);
    p.dl = dl; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.285f + 0.020f * t, 0.440f, come_on) + 0.0022f * std::max(t - 1.8f, 0.0f) - 0.012f * std::sin(kPi * cl((t - kOpen + 0.28f) / 0.33f));      // he draws himself in first
    p.midx = mix(630.0f, 655.0f, come_on); p.midy = mix(1130.0f, 1085.0f, come_on);
    const float roll = 0.004f * std::sin(t * 1.4f);
    p.cr = std::cos(roll); p.sr = std::sin(roll);
    p.ox = bx + p.u * (6.0f * stomp * noise(t * 33.0f, 0, 3) + 6.0f * quake * noise(t * 31.0f, 0, 5));
    p.oy = ds.y * 0.485f + p.u * (9.0f * stomp * noise(t * 31.0f, 9, 4) + 6.0f * quake * noise(t * 31.0f, 9, 6) + 30.0f * (1.0f - sm(0.0f, 0.6f, t)) + 3.0f * std::sin(t * 1.9f) * (1.0f - q.plant));
    p.show = 1.0f;
    dl->PushTexture(pic);

    const float dim = 0.80f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(8, 2, 12, (int)(dim * 255.0f)));
    }
    p.show = vis;
    constexpr Tint kDeep{ 0.22f, 0.05f, 0.40f }, kViolet{ 0.50f, 0.16f, 0.82f }, kRose{ 0.96f, 0.30f, 0.72f }, kPale{ 1.0f, 0.74f, 0.96f };
    const float come = sm(0.0f, 0.55f, t), glow = come * (0.32f + 0.50f * come_on + 0.35f * burst + 0.25f * flash);
    const float ground = p.midy + (p.bottom - p.oy) / (p.u * p.size), wide = 0.440f / p.size;            // the foot of the screen, in the painting

    // The light behind him.
    p.sprite(pRound, { 660, 1000 }, 2100, 1500, 0, { 0.30f, 0.06f, 0.50f }, 0.42f * glow);
    p.sprite(pRound, { 680, 820 }, 1050, 1150, 0, { 0.62f, 0.16f, 0.80f }, 0.50f * glow);
    p.sprite(pRound, { 660, 560 }, 560, 640, 0, { 1.0f, 0.46f, 0.86f }, 0.30f * glow + 0.30f * burst * open);

    // Mist. Every puff rises, turns, swells and thins, then starts again somewhere else.
    auto mist = [&](int id, int seed, int count, float x0, float x1, float y0, float y1, float rise, float drift, float r0, float r1, float life, Tint a, Tint b, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + rnd(seed, i * 7), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i * 7;
            const float x = mix(x0, x1, (i + rnd(seed + 1, n)) / count), y = mix(y0, y1, rnd(seed + 2, n));
            const float sway = noise(t * 0.7f + i, (float)i, seed) * 42.0f, k = rnd(seed + 3, n);
            const float r = mix(r0, r1, std::sqrt(f)) * (0.8f + 0.4f * k), e = std::sin(kPi * std::pow(f, 0.7f));
            p.sprite(id + (n & 1), { x + sway + drift * (k - 0.35f) * f, y - rise * f * (0.7f + 0.6f * k) }, r * 1.1f, r, k * 6.3f + (k - 0.5f) * 1.4f * f,
                     { mix(a.r, b.r, k), mix(a.g, b.g, k), mix(a.b, b.b, k) }, alpha * e);
        }
    };
    mist(pSmoke0, 11, 10, -1050, 2450, 700, 1950, 190, 260, 480, 820, 2.6f, kDeep, kViolet, 0.42f * come);
    mist(pFire0, 17, 9, -800, 2200, 900, 1950, 420, 160, 320, 560, 1.7f, kWhite, kPale, 0.46f * glow);
    // His aura: it pours up off him from his feet to over his shoulders.
    for (int i = 0; i < 26; ++i) {
        constexpr V2 kSide[8] = { { 420, 1550 }, { 330, 1180 }, { 300, 780 }, { 400, 480 }, { 980, 1600 }, { 930, 1150 }, { 960, 760 }, { 860, 430 } };
        const float life = 0.85f + 0.5f * rnd(111, i), ph = t / life + rnd(112, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 19 + i * 3;
        const V2 s = kSide[i % 8];
        const float k = rnd(113, n), away = s.x < 650.0f ? -1.0f : 1.0f, r = mix(110.0f, 210.0f, k) * (0.7f + 0.8f * f) * (1.0f + 0.3f * burst);
        p.sprite(pFire0 + (n & 1), { s.x + away * (40.0f * rnd(114, n) + 60.0f * f), s.y + 60.0f - 330.0f * f }, r * 0.80f, r * 1.75f, away * (0.15f + 0.3f * k), { 1.0f, 0.86f, 1.0f }, 0.95f * glow * sm(0.0f, 0.2f, f) * (1.0f - f) * (1.0f - f * 0.3f));
    }
    // With the cloak open: taller tongues of it at his sides and over his shoulders, and dark billows rolling away behind.
    if (power > 0.0f) {
        mist(pSmoke0, 211, 12, -700, 2050, 500, 1900, 330, 420, 330, 640, 1.9f, kViolet, kRose, 0.62f * power);
        for (int i = 0; i < 22; ++i) {
            const float life = 0.75f + 0.5f * rnd(221, i), ph = t / life + rnd(222, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 17 + i * 5;
            const float k = rnd(223, n), a = (i + k) / 22.0f * 2.0f * kPi, x = std::cos(a), y = std::sin(a), rr = mix(150.0f, 270.0f, k) * (0.7f + 0.8f * f);
            p.sprite(pFire0 + (n & 1), { 680.0f + x * (400.0f + 150.0f * f), 900.0f + y * 620.0f - 420.0f * f }, rr * 0.85f, rr * 1.9f, x * (0.2f + 0.25f * k), i % 3 ? kPale : kRose, 0.85f * power * sm(0.0f, 0.2f, f) * (1.0f - f) * (1.0f + 0.4f * flash));
        }
    }
    // As the cloak flies open, mist is thrown out from under it, all round.
    if (t > kOpen + 0.08f) for (int i = 0; i < 16; ++i) {
        const float u = t - kOpen - 0.08f - 0.07f * rnd(150, i), life = 0.75f + 0.55f * rnd(151, i), f = u / life;
        if (f <= 0.0f || f >= 1.0f) continue;
        const float a = (i + rnd(152, i)) / 16.0f * 2.0f * kPi, d = (260.0f + 780.0f * rnd(153, i)) * (1.0f - (1.0f - f) * (1.0f - f)), r = 190.0f + 330.0f * f;
        p.sprite((i & 1 ? pFire0 : pSmoke0) + (i >> 1 & 1), { 800.0f + d * std::cos(a), 1080.0f + d * 0.72f * std::sin(a) }, r, r, a + f, i & 1 ? kPale : kViolet, 0.75f * (1.0f - f) * (1.0f - f) * sm(0.0f, 0.12f, f));
    }

    mist(pSmoke0, 47, 18, p.midx - 2000 * wide, p.midx + 2000 * wide, ground - 130 * wide, ground + 60 * wide, 150, 220, 230, 430, 2.2f, kViolet, kRose, 0.78f * glow);     // most of it lies behind him, so his boots stay clear

    // ---- him. A dark shape until the cloak is open.
    p.show = sm(0.04f, 0.36f, t) * (1.0f - sm(0.10f, 0.85f, out));
    const float base = 0.13f + 0.07f * sm(0.3f, 0.8f, t) + 0.72f * seen + 0.12f * burst;
    const Tint lit{ base * mix(0.82f, 1.0f, seen), base * mix(0.70f, 0.98f, seen), base };
    auto shine = [&](V2 v, float& s) { s = 0.90f + 0.10f * sm(1900.0f, 700.0f, v.y); };

    // The eyes on a piece: the pupil, drawn only inside the eye's own opening, carried along with the piece.
    auto eyes = [&](int on, Tint c, float alpha, auto&& move) {
        for (int k = 0; k < (int)(sizeof(kEyes) / sizeof(kEyes[0])); ++k) {
            const Eye& e = kEyes[k];
            if (e.on != on) continue;
            const V2 d = Dart(k, t);
            const float ca = std::cos(e.slant), sa = std::sin(e.slant), r = e.r * 1.06f, a = d.x * std::max(e.len * 0.80f - r * 0.72f, 2.0f), b = d.y * e.wide * 0.18f;
            const float* q0 = kPart[e.iris];
            p.part(e.iris, 8, 8, c, alpha, [&](V2& v, float& see, float&) {
                const float x = ((v.x - q0[4]) / (q0[2] * q0[6]) * 2 - 1) * 1.12f * r, y = ((v.y - q0[5]) / (q0[3] * q0[6]) * 2 - 1) * 1.12f * r, u = a + x, w = b + y;
                const float l = u / e.len, gap = (1.0f - l * l) * e.wide - std::fabs(w);                // how far inside the opening
                see = sm(-1.2f, 1.6f, gap);
                v = { e.x + u * ca - w * sa, e.y + u * sa + w * ca };
                float dummy_a = 1.0f, dummy_s = 1.0f;
                move(v, dummy_a, dummy_s);
            }, Pen::even, false);
        }
    };

    // The lining behind him, drawn in under the cloak while it is shut, and what hangs there.
    const float spread = mix(0.40f, 1.0f, sm(0.15f, 1.0f, open));
    auto behind = [&](V2 v) { v.x = 640.0f + (v.x - 640.0f) * spread; const float w = sm(560.0f, 60.0f, v.x); return V2{ v.x + 9.0f * w * std::sin(t * 1.7f + v.y * 0.006f), v.y + 10.0f * w * std::sin(t * 1.4f + 1.0f) }; };
    const float shown = sm(0.10f, 0.45f, open);
    p.part(pCloakL, 12, 8, lit, shown, [&](V2& v, float&, float& s) { v = behind(v); s = 0.86f; });

    // The cloak, cell by cell: what has its lining to us now, what its outside after he is drawn.
    auto weave = [&](bool outside) {
        const float* k = kPart[outside ? pOut : pCloak];
        for (int j = 0; j < kDown; ++j) for (int i = 0; i < kAcross; ++i) {
            const V2 a = cloth.at[j][i], b = cloth.at[j][i + 1], c = cloth.at[j + 1][i + 1], d = cloth.at[j + 1][i];
            const bool over = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x) < 0.0f;
            if (over != outside) continue;
            const float full = outside ? mix(1.0f, sm(450.0f, 1500.0f, std::fabs((b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x))), sm(0.45f, 0.60f, open)) : 1.0f;      // edge on, it is no hard line
            Pen::Corner q4[4];
            const V2 at[4] = { a, b, c, d };
            for (int m = 0; m < 4; ++m) {
                const int ii = i + (m == 1 || m == 2), jj = j + (m >= 2);
                const float s = (float)ii / kAcross, r = (float)jj / kDown, f = cloth.face[jj][ii];
                float u, v;
                if (outside) { u = k[0] + s * k[2]; v = k[1] + r * k[3]; }
                else {
                    const float y = kTop + kLong * r, x = kFrom + s * (Edge(y) - kFrom);
                    u = k[0] + std::clamp((x - k[4]) / k[6], 0.5f, k[2] - 0.5f); v = k[1] + std::clamp((y - k[5]) / k[6], 0.5f, k[3] - 0.5f);
                }
                const float light = outside ? 0.62f + 0.75f * std::fabs(f) + 0.35f * come_on : 0.42f + 0.58f * std::fabs(f);
                const float lift = outside ? 1.35f : 1.0f;
                q4[m] = { at[m], u / kAtlasW, v / kAtlasH, sm(0.0f, 30.0f * p.u, p.bottom - p.at(at[m]).y), { lit.r * light * lift, lit.g * light * lift, lit.b * light * lift } };
            }
            p.cell(q4, full);
        }
    };
    weave(false);

    // What hangs in it: each a little in front of the cloth, with its shadow on it.
    const float free_k = sm(0.5f, 1.0f, open);
    auto things = [&](const Thing& k, auto&& to, float seen) {
        if (seen <= 0.0f) return;
        const V2 c = to(Hang(k.at, k, t, free_k));
        const float* b = kPart[k.part];
        const float w = b[2] * b[6] * 0.5f, h = b[3] * b[6] * 0.5f;
        p.sprite(pRound, { c.x + 14.0f, c.y + 24.0f }, w * 1.15f, h * 1.15f, 0, { 0.05f, 0.0f, 0.03f }, 0.62f * seen);
        auto move = [&](V2& v, float&, float&) { v = to(Hang(v, k, t, free_k)); };
        const Tint c2{ lit.r * 1.03f, lit.g * 1.03f, lit.b * 1.03f };
        p.part(k.part, 6, 6, c2, seen, move);
        eyes(k.part, c2, seen, move);
    };
    for (const Thing& k : kBehind) things(k, behind, shown);
    auto on_cloth = [&](V2 v) { const V2 s = cloth.painted(v); return cloth.where(s.x, s.y); };
    for (const Thing& k : kHeld) { const V2 s = cloth.painted(k.at); things(k, on_cloth, sm(0.12f, 0.40f, cloth.turned(s.x, s.y))); }

    // His hair.
    auto hair = [&](V2& v, float&, float& s) {
        const float w = v.x < 650.0f ? sm(480.0f, 270.0f, v.x) : sm(860.0f, 1170.0f, v.x), far_y = sm(400.0f, 720.0f, v.y);
        const float blow = 1.0f + 1.6f * burst;
        v.x += w * blow * (10.0f * std::sin(t * 2.3f - v.y * 0.011f + v.x * 0.004f) + 6.0f * far_y * std::sin(t * 1.3f));
        v.y += w * blow * 11.0f * std::sin(t * 2.0f - std::fabs(v.x - 650.0f) * 0.012f);
        v = Breath(v, t); shine(v, s);
    };
    p.part(pHairL, 12, 14, lit, 1.0f, hair);
    p.part(pHairR, 14, 10, lit, 1.0f, hair);

    // Until he has faded in, what the shut cloak hides is left out, or it would show through.
    const float seen_him = p.show, seen_under = t < 0.37f ? 0.0f : seen_him;

    // The dark about his waist, and his legs.
    p.show = seen_under;
    p.part(pSkirt, 16, 12, lit, 1.0f, [&](V2& v, float&, float&) {
        const float w = sm(150.0f, 330.0f, std::fabs(v.x - 500.0f));
        v.x = 500.0f + (v.x - 500.0f) * mix(0.78f, 1.0f, sm(0.1f, 0.9f, open)) + w * 12.0f * std::sin(t * 2.4f + v.y * 0.012f); v.y += w * 9.0f * std::sin(t * 2.0f + v.x * 0.01f);
    });
    const Leg leg(q);
    auto shin = [&](V2& v, float&, float& s) { v = leg.foot(v); shine(v, s); };
    p.part(pHeel, 5, 5, lit, 1.0f, [&](V2& v, float&, float& s) { v = leg.spike(v); shine(v, s); });
    p.part(pShin, 8, 8, lit, 1.0f, shin);
    eyes(pShin, lit, 1.0f, shin);
    p.part(pLeg, 36, 5, lit, 1.0f, [&](V2& v, float&, float& s) { v = leg.strip(v); shine(v, s); });
    p.part(pLegR, 18, 56, lit, 1.0f, [&](V2& v, float&, float& s) { v = Toe(v); shine(v, s); });
    eyes(pLegR, lit, 1.0f, [](V2& v, float&, float&) { v = Toe(v); });
    p.show = seen_him;

    // The arm that holds the cloak goes wherever its edge goes.
    constexpr V2 kArm{ 775, 540 }, kHold{ 1240, 600 };
    const V2 grip = cloth.painted(kHold), hold = cloth.where(grip.x, grip.y);
    const float turned = cloth.turned(grip.x, grip.y);
    const float held = cloth.nearer(grip.x, grip.y);
    {
        // While the cloak is shut it hangs from his shoulder, out of sight but for that; then it swings out after the hand.
        const float ax = kHold.x - kArm.x, ay = kHold.y - kArm.y, len2 = ax * ax + ay * ay, swung = sm(540.0f, 960.0f, hold.x), big = mix(1.0f, held * mix(1.12f, 1.0f, cl(turned)), swung);
        const V2 aim{ mix(755.0f, hold.x, swung), mix(865.0f, hold.y, swung) };
        const float reach = dist(aim, kArm) / std::sqrt(len2), swing = std::atan2(aim.y - kArm.y, aim.x - kArm.x) - std::atan2(ay, ax);
        auto arm = [&](V2& v, float& a, float& s) {
            const float d = ((v.x - kArm.x) * ax + (v.y - kArm.y) * ay) / len2;
            if (d > 0.0f) {
                const V2 on{ kArm.x + ax * d, kArm.y + ay * d };
                const float g = mix(1.0f, big, cl(d)), along = d * mix(1.0f, reach, sm(0.0f, 1.0f, d));
                v = { kArm.x + ax * along + (v.x - on.x) * g, kArm.y + ay * along + (v.y - on.y) * g };
            }
            v = Turn(v, kArm, swing * sm(-0.05f, 0.40f, d));
            if (seen_under <= 0.0f) a *= 1.0f - sm(545.0f, 590.0f, v.y);
            v = Breath(v, t); shine(v, s);
        };
        p.part(pArmR, 24, 12, lit, 1.0f, arm);
        eyes(pArmR, lit, 1.0f, arm);
    }

    // The arm with the glass.
    {
        V2 elbow;
        const V2 wrist = Hand(kWrist, q, &elbow);
        const V2 shoulder = Breath({ 436, 566 }, t);
        // Each part of the sleeve lies level in the picture, from x 100 on; its middle at `y0`.
        auto sleeve = [&](int id, V2 from, V2 to, float y0, float length, float wide_k, int nx) {
            const float dx = to.x - from.x, dy = to.y - from.y, l2 = std::max(std::hypot(dx, dy), 1.0f), cx = dx / l2, cy = dy / l2;
            p.part(id, nx, 6, lit, 1.0f, [&](V2& v, float&, float& s) {
                const float u = v.x - 100.0f, d = u < 0.0f ? u * wide_k : u > length ? l2 + (u - length) * wide_k : u / length * l2, h = (v.y - y0) * wide_k;
                v = { from.x + cx * d + cy * h, from.y + cy * d - cx * h }; shine(v, s);
            });
        };
        sleeve(pUpper, shoulder, elbow, 140.0f, 300.0f, 1.0f, 12);
        p.show = seen_under;
        sleeve(pFore, elbow, wrist, 300.0f, 230.0f, 1.0f, 10);
        auto cuff = [&](V2& v, float&, float& s) { v = Hand(v, q); shine(v, s); };
        p.part(pCuff, 5, 5, lit, 1.0f, cuff);
        eyes(pCuff, lit, 1.0f, cuff);
        p.show = seen_him;
    }

    // His head, and over it his collar and his body.
    auto head = [&](V2& v, float&, float& s) { v = Breath(Head(v, q), t); shine(v, s); };
    p.part(pHead, 22, 22, lit, 1.0f, head);
    eyes(pHead, lit, 1.0f, head);
    auto trunk = [&](V2& v, float&, float& s) { v = Breath(v, t); shine(v, s); };
    if (seen_under <= 0.0f) p.part(pCollar, 8, 6, lit, 1.0f, trunk);
    p.show = seen_under;
    p.part(pTorso, 10, 16, lit, 1.0f, trunk);
    eyes(pTorso, lit, 1.0f, trunk);

    p.part(pGHand, 6, 6, lit, 1.0f, [&](V2& v, float&, float& s) { v = Hand(v, q); shine(v, s); });
    const V2 cup = Glass({ 166, 690 }, q);
    const float high = sm(0.55f, 1.0f, q.toast) * (1.0f - out);
    p.sprite(pRound, cup, 230, 230, 0, { 1.0f, 0.42f, 0.84f }, 0.46f * high);
    p.part(pGlass, 5, 8, lit, 1.0f, [&](V2& v, float&, float& s) { v = Glass(v, q); s = 1.0f; });
    p.show = seen_him;

    if (open < 0.999f) {                                                            // the cloak over him, and over the foot of his collar
        weave(true);
    }
    if (turned > 0.0f) {                                                            // his thumb is on its lining: out of sight until that is turned to us
        const float c = std::max(turned, 0.40f), big = held;
        p.part(pHand, 5, 5, { lit.r * 1.12f, lit.g * 1.12f, lit.b * 1.12f }, sm(0.0f, 0.25f, turned), [&](V2& v, float&, float&) { v = { hold.x + (v.x - kHold.x) * c * big, hold.y + (v.y - kHold.y) * big }; });
    }
    if (open < 0.999f) {                                                            // the cloak passes before his body, but behind his face
        p.part(pHead, 22, 22, lit, 1.0f, head);
        eyes(pHead, lit, 1.0f, head);
    }

    // His own eyes, under the hat: lit from the start, and then they catch the light.
    constexpr V2 kSight[2] = { { 620, 436 }, { 675, 442 } };
    for (int i = 0; i < 2; ++i) {
        const V2 e = Breath(Head(kSight[i], q), t);
        const float slant = (i ? -0.32f : 0.42f) - 0.1f * q.look, burn = come * (0.42f + 0.10f * std::sin(t * 7.0f + i)) * (1.0f - out) + 0.58f * awake + 0.20f * power;
        p.sprite(pRound, e, 58, 38, slant, { 1.0f, 0.16f, 0.62f }, 0.52f * burn);
        p.sprite(pRound, e, 27, 10, slant, { 1.0f, 0.52f, 0.88f }, 0.95f * burn);
        p.sprite(pRound, e, 12, 5, slant, { 1.0f, 0.94f, 1.0f }, burn);
// They flare as the cloak comes open, hardest as his head turns, and again while he stands there.
        constexpr float kFlare[4][3] = { { kOpen + 0.26f, 0.34f, 0.70f }, { kGlint - 0.02f, 0.62f, 1.45f }, { kGlint + 0.50f, 0.38f, 0.95f }, { kGlint + 0.80f, 0.40f, 1.10f } };
        for (const auto& fl : kFlare) {
            const float g = cl((t - fl[0] - 0.07f * i) / fl[1]), star = std::sin(kPi * std::pow(g, 0.55f)) * fl[2] * (1.0f - out);
            if (g <= 0.0f || g >= 1.0f) continue;
            const float turn = 0.5f * g - 0.2f, on = std::min(star, 1.0f);
            p.sprite(pRound, e, 135 * star, 92 * star, slant, { 1.0f, 0.24f, 0.72f }, 0.50f * on);
            p.sprite(pStar, { e.x, e.y - 2.0f }, 128 * star + 6, 88 * star + 5, turn, { 1.0f, 0.86f, 0.98f }, on);
            p.sprite(pRound, { e.x, e.y - 1.0f }, 20 * star, 13 * star, slant, kWhite, on);
        }
    }

    // ---- sparkles: a point of metal or glass catches the light, one here, then one there.
    auto twinkle = [&](V2 at, int seed, float size, Tint c, float k) {
        const float life = mix(0.85f, 1.7f, rnd(seed, 501)), ph = t / life + rnd(seed, 502), f = (ph - std::floor(ph)) / 0.34f;
        const int n = (int)std::floor(ph);
        if (f >= 1.0f || rnd(seed, 510 + n) < 0.40f) return;
        const float e = std::sin(kPi * std::pow(f, 0.6f)) * k, r = size * (0.35f + 0.65f * e) * (0.8f + 0.4f * rnd(seed, 530 + n));
        p.sprite(pRound, at, r * 0.75f, r * 0.75f, 0, c, 0.42f * e);
        p.sprite(pStar, at, r, r, 0.25f * (f - 0.5f), kWhite, e);
    };
    const float sp = sm(0.55f, 0.95f, open) * (1.0f - out);
    constexpr Tint kGold{ 1.0f, 0.78f, 0.36f }, kCold{ 0.78f, 0.80f, 1.0f }, kPink{ 1.0f, 0.56f, 0.90f };
    if (sp > 0.0f) {
        constexpr V2 kBoot[] = { { 738, 1160 }, { 664, 1196 }, { 800, 1185 }, { 872, 1500 }, { 1010, 1740 }, { 1096, 1828 } };
        for (int i = 0; i < 6; ++i) twinkle(kBoot[i], 20 + i, 74, kGold, sp);
        constexpr V2 kStrip[] = { { 30, 120 }, { 300, 170 }, { 560, 170 }, { 830, 120 }, { 955, 130 } }, kFootAt[] = { { 612, 1470 }, { 742, 1645 } };
        for (int i = 0; i < 5; ++i) twinkle(leg.strip(kStrip[i]), 30 + i, 70, kGold, sp);
        for (int i = 0; i < 2; ++i) twinkle(leg.foot(kFootAt[i]), 36 + i, 70, kGold, sp);
        constexpr V2 kHat[] = { { 442, 287 }, { 648, 430 }, { 610, 385 }, { 905, 176 }, { 925, 250 }, { 760, 345 } };
        for (int i = 0; i < 6; ++i) twinkle(Breath(Head(kHat[i], q), t), 42 + i, 70, kGold, sp);
        constexpr V2 kTrim[] = { { 552, 470 }, { 628, 528 }, { 516, 566 }, { 680, 541 }, { 575, 625 }, { 694, 832 }, { 398, 1040 }, { 521, 1045 }, { 640, 790 } };
        for (int i = 0; i < 9; ++i) twinkle(Breath(kTrim[i], t), 52 + i, 62, kGold, sp);
        constexpr V2 kRim[] = { { 116, 650 }, { 214, 646 }, { 214, 730 }, { 238, 782 } };
        for (int i = 0; i < 4; ++i) twinkle(Glass(kRim[i], q), 64 + i, 86, kPink, sp);
        struct Spark { int thing; V2 at; };
        constexpr Spark kSpark[] = { { 0, { 836, 842 } }, { 0, { 672, 874 } }, { 1, { 935, 905 } }, { 2, { 1150, 950 } }, { 4, { 975, 1155 } }, { 5, { 1200, 1160 } }, { 6, { 1330, 1158 } }, { 7, { 1005, 1390 } }, { 8, { 1078, 1510 } }, { 8, { 1208, 1505 } }, { 8, { 1080, 1335 } }, { 9, { 1390, 1330 } }, { 9, { 1262, 1385 } }, { 10, { 1280, 1475 } } };
        for (int i = 0; i < 14; ++i) twinkle(on_cloth(Hang(kSpark[i].at, kHeld[kSpark[i].thing], t, free_k)), 70 + i, 84, i % 3 ? kCold : kPink, sp);
        twinkle(behind(Hang({ 352, 1240 }, kBehind[0], t, free_k)), 90, 80, kCold, sp);
        twinkle(behind(Hang({ 512, 1190 }, kBehind[1], t, free_k)), 91, 80, kCold, sp);
    }
    if (high > 0.0f) {                                                              // the glass, held high, answers
        const float g = cl((t - kHigh + 0.10f) / 0.60f), e = std::sin(kPi * std::pow(g, 0.5f));
        if (g < 1.0f) { p.sprite(pRound, Glass({ 205, 645 }, q), 240 * e, 240 * e, 0, kPink, 0.55f * e); p.sprite(pStar, Glass({ 205, 645 }, q), 210 * e, 210 * e, 0.3f * g, kWhite, e); }
    }
    // Dust of the same light, hanging in the air about him.
    for (int i = 0; i < 34; ++i) {
        const float life = 1.6f + 1.4f * rnd(601, i), ph = t / life + rnd(602, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 23 + i * 5;
        const float blink = 0.35f + 0.65f * std::pow(0.5f + 0.5f * std::sin(t * mix(5.0f, 11.0f, rnd(603, i)) + i), 3.0f), k = rnd(604, n), r = 5.0f + 8.0f * k * k;
        const V2 at{ mix(-250.0f, 1650.0f, rnd(605, n)) + 40.0f * std::sin(t * 0.8f + i), mix(250.0f, 1950.0f, rnd(606, n)) - 170.0f * f };
        p.sprite(pRound, at, r * 2.6f, r * 2.6f, 0, k > 0.5f ? kPink : kViolet, 0.40f * come * blink * std::sin(kPi * f) * (0.35f + 0.65f * come_on));
        p.sprite(pRound, at, r * 0.8f, r * 0.8f, 0, kPale, 0.95f * come * blink * std::sin(kPi * f) * (0.35f + 0.65f * come_on));
    }

    // ---- the mist he stands in, burning low along the ground.
    p.show = vis;
    for (int i = 0; i < 14; ++i) {
        const float way = i & 1 ? 1.0f : -1.0f, x = (std::fmod(rnd(81, i) + i / 14.0f + way * t * 0.018f + 2.0f, 1.0f) * 2.0f - 1.0f) * 2000.0f;
        const float live = 0.76f + 0.24f * noise(t * 0.9f + i * 3.0f, (float)i, 83), h = mix(170.0f, 300.0f, rnd(82, i));
        p.sprite(pRound, { p.midx + x * wide, ground + 20.0f * wide }, 560.0f * wide, h * 1.25f * wide, 0, { 0.46f, 0.08f, 0.72f }, 0.50f * glow * live);
        p.sprite(pRound, { p.midx + (x + 60.0f * way) * wide, ground + 40.0f * wide }, 330.0f * wide, h * 0.66f * wide, 0, { 0.94f, 0.34f, 0.84f }, 0.52f * glow * live);
    }
    mist(pSmoke0, 48, 12, p.midx - 2000 * wide, p.midx + 2000 * wide, ground + 40 * wide, ground + 130 * wide, 60, 220, 200, 330, 2.2f, kViolet, kRose, 0.60f * glow);
    mist(pSmoke0, 53, 9, -260, 1560, 2190, 2270, 40, 160, 120, 200, 1.9f, kViolet, kRose, 0.34f * glow);         // and about his feet
    mist(pSmoke0, 59, 4, 960, 1290, 2270, 2300, 25, 60, 90, 150, 1.7f, kDeep, kViolet, 0.40f * come);
    if (t > kStomp - 0.02f) for (int i = 0; i < 9; ++i) {                            // his foot comes down in it
        const float f = (t - kStomp + 0.02f) / (0.55f + 0.35f * rnd(161, i)), a = (i + rnd(162, i)) / 9.0f * 2.0f - 1.0f;
        if (f >= 1.0f) continue;
        const V2 foot = leg.foot({ 720, 1650 });
        const float r = 80.0f + 170.0f * f;
        p.sprite(pSmoke0 + (i & 1), { foot.x + 60.0f + a * 330.0f * std::sqrt(f), foot.y + 10.0f - 90.0f * f * (1.0f - std::fabs(a) * 0.6f) }, r * 1.2f, r * 0.8f, a * 2.0f + f, i & 1 ? kPale : kRose, 0.62f * (1.0f - f) * (1.0f - f));
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::accursed
