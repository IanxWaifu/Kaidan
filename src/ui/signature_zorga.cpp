// ui/signature_zorga.cpp: Zorga, Necromancer of Woe. The figure of his art, cut out and in pieces:
// he lifts his staff, its star lights, the marks on his chest answer it, and he looks at us.
#include "signature_zorga.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::zorga {
namespace {
#include "zorga_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kReach = 0.52f, kUp = 1.23f;           // the staff comes at us, then up; it is as high as it goes
constexpr float kFist = 0.96f;                         // his free hand starts to close
constexpr float kLight = 1.32f;                        // the star lights
constexpr float kLeave = 2.38f;                        // he goes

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
struct Pose {
    float t = 0;
    float lift = 0;                               // the staff: 0 as painted, 1 raised
    float reach = 0;                              // and held out: 0 at his side, 1 before him, its head leaning at us
    float turn = 0;                               // his head: 0 as painted, 1 at us
    float fist = 0;                               // his free hand: 1 closed
};

// ---- the arm with the staff: shoulder, elbow, and where it holds the staff. It goes with it.
constexpr V2 kShoulder{ 985, 470 }, kElbow{ 1000, 745 }, kHand{ 1024, 1040 };
constexpr V2 kStar{ 1172, 375 };
constexpr float kTilt = -0.06f;
V2 HandAt(const Pose& q) { return { kHand.x + 22.0f + 150.0f * q.lift + 45.0f * q.reach, kHand.y - 345.0f * q.lift - 12.0f * q.reach }; }
// Seen as it is held out: the hand is nearer than he is, and the staff's head nearer still.
constexpr float kEye = 2100.0f, kLean = 0.92f, kOut = 215.0f;
float Out(const Pose& q) { return kOut * q.reach * (1.0f - 0.5f * q.lift); }
V2 Staff(V2 p, const Pose& q, float* scale = nullptr) {
    const V2 h = HandAt(q);
    p = Turn(p, kHand, kTilt * q.lift);
    const float up = kHand.y - p.y, lean = kLean * q.reach * mix(1.0f, 0.22f, sm(0.0f, -60.0f, up));      // only its head leans at us: below his hand it keeps its length
    const float far_up = up < 620.0f ? up : 620.0f + (up - 620.0f) * 0.15f;      // the star itself faces us
    const float k = kEye / (kEye - Out(q) - far_up * std::sin(lean));
    if (scale) *scale = k;
    return { h.x + (p.x - kHand.x) * k, h.y - (far_up * std::cos(lean) + (up - far_up)) * k };
}
// The sleeve and the forearm each lie along a line: shoulder to elbow, elbow to hand. Held out at us the arm
// is seen shorter, and larger the nearer it comes; the elbow sinks towards his side. It never lets go.
V2 Along(V2 p, V2 a0, V2 a1, V2 b0, V2 b1, float w0, float w1) {
    const float l0 = dist(a0, a1), l1 = std::max(dist(b0, b1), 1.0f);
    const V2 u{ (a1.x - a0.x) / l0, (a1.y - a0.y) / l0 }, v{ (b1.x - b0.x) / l1, (b1.y - b0.y) / l1 };
    const float f = ((p.x - a0.x) * u.x + (p.y - a0.y) * u.y) / l0, s = ((p.y - a0.y) * u.x - (p.x - a0.x) * u.y) * mix(w0, w1, cl(f));
    return { b0.x + (b1.x - b0.x) * f - v.y * s, b0.y + (b1.y - b0.y) * f + v.x * s };
}
V2 Arm(V2 p, const Pose& q, bool fore) {
    const V2 h = HandAt(q);
    const float up = dist(kShoulder, kElbow), low = dist(kElbow, kHand), d = dist(kShoulder, h), k = up / (up + low), sink = 0.32f * std::max(up + low - d, 0.0f);
    const V2 n{ -(h.y - kShoulder.y) / d, (h.x - kShoulder.x) / d }, e{ mix(kShoulder.x, h.x, k) + n.x * sink, mix(kShoulder.y, h.y, k) + n.y * sink };
    const float near_e = 1.0f + 0.05f * q.reach, near_h = kEye / (kEye - Out(q));
    if (fore) return Along(p, kElbow, kHand, e, h, near_e, near_h);
    const V2 s = Along(p, kShoulder, kElbow, kShoulder, e, 1.0f, near_e);
    const float w = sm(425.0f, 600.0f, p.y);                                    // it hangs on the shoulder
    return { mix(p.x, s.x, w), mix(p.y, s.y, w) };
}

// ---- him: he hangs in the air, breathes, and turns his head.
V2 Him(V2 p, const Pose& q) {
    const float w = 1.0f - sm(335.0f, 450.0f, p.y);
    if (w > 0.0f && q.turn != 0.0f) {
        // The face comes round inside the hood: what is nearest to us goes furthest.
        const float ex = (p.x - 831.0f) / 56.0f, ey = (p.y - 285.0f) / 84.0f, r = 1.0f - std::min(ex * ex + ey * ey, 1.0f);
        p.x -= 17.0f * q.turn * r * (2.0f - r);
        p.y += 4.0f * q.turn * r;
        p = Turn(p, { 838, 385 }, -0.185f * q.turn * w);
    }
    // His legs and the ends of the coat swing a little behind the rest of him.
    p.x += 9.0f * std::sin(q.t * 1.9f - p.y / 420.0f) * sm(700.0f, 1700.0f, p.y);
    p.x += 5.0f * noise(q.t * 1.3f, p.y / 160.0f, 5) * sm(1000.0f, 1230.0f, p.y) * (1.0f - sm(1300.0f, 1420.0f, p.y));
    p.x += (p.x - 830.0f) * 0.010f * std::sin(q.t * 2.6f) * sm(380.0f, 560.0f, p.y) * (1.0f - sm(700.0f, 900.0f, p.y));
    return p;
}
// ---- his free hand, joint by joint. A finger turns at its knuckle and again at its middle joint; what is
// past that goes in under it. In a fist the four lie side by side, the ring finger foremost, as it is painted.
constexpr V2 kPalm{ 508, 1016 };
struct Finger {
    int near_part, far_part;
    V2 root, joint;                               // its knuckle and middle joint
    float turn, fold;                             // how far each of them turns
    V2 tuck;                                      // where the knuckle goes
    float grow, wide;                             // some are seen longer, or shorter, once they are bent
    float shade, side, late;                      // side: which edge lies under its neighbour
};
constexpr Finger kFinger[4] = {
    { pIdx1, pIdx2, { 506, 1028 }, { 515, 1052 }, -0.39f, -2.83f, { 4, -23 }, 1.48f, 0.92f, 0.80f, 1, 0.00f },
    { pMid1, pMid2, { 500, 1012 }, { 505, 1055 }, -0.58f, -2.63f, { -2, -4 }, 0.98f, 0.84f, 0.90f, 1, 0.03f },
    { pPnk1, pPnk2, { 476, 1012 }, { 480, 1056 }, -0.36f, -2.95f, { 0, 5 }, 0.76f, 0.98f, 0.84f, -1, 0.09f },
    { pRng1, pRng2, { 481, 1006 }, { 484, 1055 }, -0.55f, -2.74f, { 4, 2 }, 0.90f, 1.02f, 1.00f, 0, 0.06f },
};
// `ink`: how much larger, for the dark line round it.
V2 Bend(V2 p, const Finger& f, float k, bool far_part, float& shade, float ink = 0.0f) {
    if (k == 0.0f) return p;
    const float g = std::max(k, 0.0f), len = dist(f.root, f.joint), dx = (f.joint.x - f.root.x) / len, dy = (f.joint.y - f.root.y) / len;
    if (far_part) {                               // it turns in, and away from us
        const float w = (p.x - f.joint.x) * dx + (p.y - f.joint.y) * dy, s = 0.52f * g * std::max(w, 0.0f);
        p = Turn({ p.x - dx * s, p.y - dy * s }, f.joint, f.fold * k * sm(-9.0f, 7.0f, w));
        shade *= 1.0f - 0.45f * g;
    }
    const float u = (p.x - f.root.x) * dx + (p.y - f.root.y) * dy, v = (p.y - f.root.y) * dx - (p.x - f.root.x) * dy;
    const float along = (u > 0.0f ? std::min(u, len) * mix(1.0f, f.grow, g) + std::max(u - len, 0.0f) : u) + ink * sm(len * 0.5f, len, u), across = v * mix(1.0f, f.wide, g) + ink * std::clamp(v / 5.0f, -1.0f, 1.0f);
    // Darker where its neighbour lies over it, and where it goes under.
    shade *= mix(1.0f, f.shade * (1.0f - 0.050f * std::clamp(v * f.side, 0.0f, 8.0f)) * (1.0f - 0.22f * sm(len * 0.75f, len + 8.0f, u)), g);
    const V2 q = Turn({ f.root.x + dx * along - dy * across, f.root.y + dy * along + dx * across }, f.root, f.turn * k * (far_part ? 1.0f : sm(-10.0f, 9.0f, u)));
    return { q.x + f.tuck.x * g, q.y + f.tuck.y * g };
}
V2 Thumb(V2 p, float k) {                         // it comes round and lies across them
    const float g = std::max(k, 0.0f), w = sm(990.0f, 1008.0f, p.y);
    p = Turn(p, { 541, 1014 }, 0.42f * k * sm(1010.0f, 1026.0f, p.y));
    p = Turn(p, { 537, 996 }, 0.40f * k * w);
    return { p.x - 1.0f * g * w, p.y - 1.0f * g * w };
}

// ---- the skulls: where each is, how large, and when it lights.
struct Skull { int part; V2 at; float r; float first; float beat; };
constexpr Skull kSkull[4] = {
    { pSkull1, { 585, 165 }, 84, 0.22f, 0.0f },
    { pSkull2, { 345, 470 }, 112, 0.06f, 1.7f },
    { pSkull3, { 1378, 535 }, 72, 0.32f, 3.1f },
    { pSkull4, { 1280, 1160 }, 92, 0.14f, 4.4f },
};
V2 Sway(V2 p, int k, float t) {                   // it hangs there, never still
    const Skull& s = kSkull[k];
    p = Turn(p, s.at, 0.055f * std::sin(t * 1.55f + s.beat));
    return { p.x + 11.0f * std::sin(t * 1.15f + s.beat * 1.3f), p.y + 15.0f * std::sin(t * 1.75f + s.beat) };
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
    // A shaft of light out of `o`: narrow there, wider and fainter the further it goes.
    void shaft(V2 o, float turn, float len, float from, float to, Tint c, float alpha) const {
        const float* p = kPart[pRound];
        const float ca = std::cos(turn), sa = std::sin(turn), w = ImGui::GetIO().DisplaySize.x;
        part(pRound, 4, 8, c, alpha, [&](V2& v, float& s, float&) {
            const float a = (v.x - p[4]) / p[2] * 2 - 1, f = (v.y - p[5]) / p[3] * 2 - 1, b = a * mix(from, to, f);
            v = { o.x + ca * len * f - sa * b, o.y + sa * len * f + ca * b };
            const ImVec2 q = at(v);
            s = sm(0.0f, 0.06f, f) * sm(-60.0f * u, 110.0f * u, std::min(std::min(q.x, w - q.x), std::min(q.y, bottom - q.y)));
        }, [](float f, bool across) { return across ? f : 0.5f + 0.5f * f; }, false);
    }
    // A tongue of fire standing on `o`, `h` high and `w` wide, licking to and fro.
    void flame(int k, V2 o, float w, float h, float lean, float t, float alpha, Tint c = kWhite) const {
        const int id = pFlame0 + ((k % 3) + 3) % 3;
        const float* p = kPart[id];
        part(id, 2, 6, c, alpha, [&](V2& v, float&, float&) {
            const float x = (v.x - p[4]) / p[2] * 2 - 1, f = 1 - (v.y - p[5]) / p[3];
            v = { o.x + x * w * 0.5f + (lean * f + noise(f * 2.2f - t * 3.4f, (float)k, 21) * 0.42f * f) * h * 0.55f, o.y - (f - 0.10f) * h };
        }, even, false);
    }
};
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.22f, t) * (1.0f - sm(0.20f, 1.0f, out));
    const float after = t - kLight, flash = after > 0.0f ? std::exp(-after / 0.16f) : 0.0f, wake = after > 0.0f ? std::exp(-after / 0.55f) : 0.0f;
    const float lit = sm(-0.05f, 0.10f, after) * (1.0f - 0.55f * out), beat = 0.5f + 0.5f * std::sin(after * 5.2f - 0.6f);
    const float shine = lit * (0.78f + 0.22f * beat);                            // the star, as it burns on

    Pose q;
    q.t = t;
    {
        // It is drawn back a little, comes out at us, and up as it comes; a touch too far, and it stands.
        const float o = cl((t - kReach) / 0.52f), k = cl((t - kReach - 0.16f) / (kUp - kReach - 0.16f)), e = k * k * k * (k * (k * 6.0f - 15.0f) + 10.0f);
        q.reach = 1.0f - (1.0f - o) * (1.0f - o) * (1.0f - o) * (1.0f + 1.4f * o) - 0.10f * std::sin(kPi * cl((t - kReach + 0.30f) / 0.36f)) + 0.05f * std::sin(kPi * cl((t - kUp + 0.10f) / 0.40f));
        q.lift = e - 0.07f * std::sin(kPi * cl((t - kReach + 0.26f) / 0.40f)) + 0.05f * std::sin(kPi * cl((t - kUp + 0.16f) / 0.34f)) + 0.016f * std::sin(t * 2.1f) * k;
        q.turn = sm(kLight - 0.40f, kLight + 0.30f, t);
        q.fist = sm(kFist, kFist + 0.24f, t);
    }

    // He stands well back in the dark. As the staff goes up he comes after it, nearer, into its light.
    // He is in the middle of the mat, and all of him is seen: from the star's tip to his feet.
    Pen p{};
    const float near_k = cl((t - kReach - 0.12f) / (kUp + 0.02f - kReach)), come_on = near_k * near_k * (3.0f - 2.0f * near_k);
    p.dl = dl; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.260f + 0.012f * t, 0.380f, come_on) + 0.003f * wake;
    p.midx = 818.0f; p.midy = mix(1130.0f, 838.0f, come_on);
    const float roll = 0.006f * std::sin(t * 1.4f), quake = flash;
    p.cr = std::cos(roll); p.sr = std::sin(roll);
    p.ox = bx + p.u * 5.0f * quake * noise(t * 31.0f, 0, 3);
    p.oy = ds.y * 0.47f + p.u * (5.0f * quake * noise(t * 31.0f, 9, 4) + 26.0f * (1.0f - sm(0.0f, 0.55f, t)) + 4.0f * std::sin(t * 1.9f));
    p.show = 1.0f;

    dl->PushTexture(pic);

    // The duel goes dark, with a cold light behind him that the star turns up.
    const float dim = 0.80f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(1, 4, 12, (int)(dim * 255.0f)));
    }
    p.show = vis;
    float grown = 1.0f;
    const V2 star = Staff(kStar, q, &grown);                                     // `grown`: how much larger the star is seen

    p.sprite(pRound, { 818, 950 }, 2000, 1500, 0, { 0.05f, 0.20f, 0.52f }, 0.30f * sm(0.05f, 0.6f, t) + 0.12f * come_on + 0.20f * shine);
    p.sprite(pRound, star, 1650, 1300, 0, { 0.10f, 0.42f, 0.95f }, 0.50f * shine + 0.30f * flash);

    // Mist. Every puff rises, turns, swells and thins, then starts again somewhere else. `id` is smoke, or the kind with fire in it.
    auto mist = [&](int id, int seed, int count, float x0, float x1, float y0, float y1, float rise, float drift, float r0, float r1, float life, Tint a, Tint b, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + rnd(seed, i * 7), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i * 7;
            const float x = mix(x0, x1, (i + rnd(seed + 1, n)) / count), y = mix(y0, y1, rnd(seed + 2, n));
            const float sway = noise(t * 0.7f + i, (float)i, seed) * 42.0f, k = rnd(seed + 3, n);
            const float r = mix(r0, r1, std::sqrt(f)) * (0.8f + 0.4f * k), e = std::sin(kPi * std::pow(f, 0.7f));
            p.sprite(id + (n & 1), { x + sway + drift * (k - 0.35f) * f, y - rise * f * (0.7f + 0.6f * k) }, r * (id == pFire0 ? 0.86f : 1.18f), r * (id == pFire0 ? 1.25f : 1.0f), id == pFire0 ? (k - 0.5f) * 0.7f : k * 6.3f + (k - 0.5f) * 1.4f * f,
                     { mix(a.r, b.r, k), mix(a.g, b.g, k), mix(a.b, b.b, k) }, alpha * e);
        }
    };
    constexpr Tint kDeep{ 0.05f, 0.16f, 0.46f }, kBlue{ 0.12f, 0.42f, 0.92f }, kPale{ 0.40f, 0.74f, 1.0f };
    const float come = sm(0.0f, 0.55f, t), fire = come * (0.34f + 0.26f * come_on + 0.42f * shine + 0.35f * wake);
    mist(pSmoke0, 11, 10, -1000, 2650, 900, 2000, 190, 260, 480, 800, 2.6f, kDeep, kBlue, 0.34f * come);
    mist(pFire0, 17, 10, -900, 2500, 900, 2000, 420, 160, 340, 600, 1.6f, kWhite, kPale, 0.66f * fire);

    // Great shafts of light out of the star, all round it, turning slowly. They are at their strongest as he stands at his full height.
    const float apex = sm(-0.04f, 0.22f, after) * (1.0f - 0.42f * sm(1.15f, 1.75f, after)) * (1.0f - out);
    auto shafts = [&](int seed, int count, float a0, float a1, float alpha) {
        for (int i = 0; i < count; ++i) {
            const float k = rnd(seed, i), k2 = rnd(seed + 1, i), sweep = 0.075f * after * (i & 1 ? 1.0f : -1.0f);
            const float a = mix(a0, a1, (i + 0.25f + 0.5f * k) / count) + sweep, live = 0.62f + 0.38f * noise(t * 1.5f + k * 9.0f, (float)i, seed);
            const float len = mix(1700.0f, 2900.0f, k2) * (0.55f + 0.45f * sm(-0.04f, 0.35f, after)), to = mix(110.0f, 300.0f, k);
            p.shaft(star, a, len, 16, to, { 0.10f, 0.46f, 1.0f }, alpha * apex * live);
            p.shaft(star, a + 0.012f, len * 0.72f, 7, to * 0.40f, { 0.50f, 0.84f, 1.0f }, alpha * 0.85f * apex * live);
        }
    };
    shafts(131, 17, 0.0f, 2.0f * kPi, 0.52f);

    // His own fire: it stands up behind him from his feet to his shoulders, low and dark until he comes on.
    {
        const float a = come * (0.22f + 0.34f * come_on + 0.44f * shine + 0.30f * wake);
        p.sprite(pRound, { 800, 900 }, 760, 1120, 0, { 0.06f, 0.36f, 1.0f }, 0.50f * a);
        p.sprite(pRound, { 800, 620 }, 430, 620, 0, { 0.14f, 0.56f, 1.0f }, 0.42f * a);
        for (int i = 0; i < 34; ++i) {
            constexpr V2 kSide[9] = { { 735, 1500 }, { 640, 1250 }, { 625, 960 }, { 640, 640 }, { 930, 1500 }, { 985, 1180 }, { 925, 900 }, { 705, 1700 }, { 890, 1900 } };
            const float life = 0.70f + 0.40f * rnd(111, i), ph = t / life + rnd(112, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 19 + i * 3;
            const V2 s = kSide[i % 9];
            const float k = rnd(113, n), out_x = s.x < 800.0f ? -1.0f : 1.0f, h = mix(300.0f, 540.0f, k) * (0.60f + 0.55f * f) * (1.0f + 0.25f * wake);
            p.flame(n, { s.x + out_x * 26.0f * rnd(114, n) + (rnd(115, n) - 0.5f) * 44.0f, s.y + 60.0f - 130.0f * f }, h * 0.50f, h, 0.42f * out_x, t + i, 1.05f * a * sm(0.0f, 0.22f, f) * (1.0f - f * f));
        }
    }

    // ---- fire along the ground, right across the screen.
    const float ground = p.midy + (p.bottom - p.oy) / (p.u * p.size), wide = 0.418f / p.size;      // the foot of the screen, in the painting
    // It has no tongues: a bank of mist that burns from within, brighter in places, slowly rolling along.
    auto blaze = [&](bool front) {
        for (int i = 0; i < 16; ++i) {
            if (front != (i % 4 == 1)) continue;
            const float way = i & 1 ? 1.0f : -1.0f, x = (std::fmod(rnd(81, i) + i / 16.0f + way * t * 0.018f + 2.0f, 1.0f) * 2.0f - 1.0f) * 2050.0f;
            const float live = 0.76f + 0.24f * noise(t * 0.9f + i * 3.0f, (float)i, 83), h = mix(190.0f, 360.0f, rnd(82, i)) * (0.90f + 0.25f * live);
            const float clear = front ? sm(300.0f, 700.0f, std::fabs(x)) : 1.0f;                     // never over his feet
            p.sprite(pRound, { p.midx + x * wide, ground + 20.0f * wide }, 560.0f * wide, h * 1.35f * wide, 0, { 0.05f, 0.34f, 1.0f }, 0.62f * fire * live * clear);
            p.sprite(pRound, { p.midx + (x + 60.0f * way) * wide, ground + 40.0f * wide }, 330.0f * wide, h * 0.72f * wide, 0, { 0.24f, 0.68f, 1.0f }, 0.78f * fire * live * clear);
        }
    };
    mist(pSmoke0, 47, 20, p.midx - 2100 * wide, p.midx + 2100 * wide, ground - 230 * wide, ground + 60 * wide, 190, 220, 270, 500, 2.1f, { 0.10f, 0.46f, 1.0f }, { 0.26f, 0.70f, 1.0f }, 0.95f * fire);
    blaze(false);

    // ---- chains: a slow wave runs through them, and the links knock together, hardest as the star lights.
    const float seen = 0.34f + 0.26f * come_on;
    const Tint far_lit{ seen + 0.38f * shine, seen + 0.04f + 0.38f * shine, seen + 0.16f + 0.24f * shine };
    const float knock = come * (0.30f + 0.70f * std::pow(std::max(noise(t * 2.1f, 0, 33), 0.0f), 0.7f) + 1.7f * wake);
    const int tick = (int)(t * 60.0f + 0.01f) / 2;
    auto chain = [&](int id, int nx, int ny, float wave, auto&& hold) {
        p.part(id, nx, ny, far_lit, come, [&](V2& v, float&, float&) {
            const float h = hold(v), x = v.x, y = v.y;                           // 0 where it is held fast
            const float s = t * 2.5f - (x + y * 0.6f) / 190.0f;
            v.x += h * wave * 0.55f * std::sin(s + 1.2f);
            v.y += h * wave * (std::sin(s) + 0.45f * std::sin(s * 1.7f + 2.0f));
            // Each link its own way, back and forth from one moment to the next.
            const float a = noise(x / 26.0f, y / 26.0f, 300 + tick % 97), b = noise(x / 26.0f, y / 26.0f, 500 + tick % 89);
            v.x += h * knock * 3.4f * a; v.y += h * knock * 4.6f * b;
        });
    };
    auto free = [](V2) { return 1.0f; };
    chain(pChain3, 12, 12, 13, free);
    chain(pChain4, 12, 20, 9, [](V2 v) { return sm(20.0f, 160.0f, v.y); });
    chain(pChain2, 26, 30, 15, free);
    chain(pChain1, 52, 32, 17, [](V2 v) { return 1.0f - 0.7f * sm(560.0f, 760.0f, v.x); });       // it passes behind his legs
    chain(pChain5, 6, 5, 6, free);

    // ---- skulls: each sways by itself, burning. The painted flames lick, and new ones rise off them.
    auto skull = [&](int k) {
        const Skull& s = kSkull[k];
        const float on = sm(s.first, s.first + 0.40f, t), hot = on * (0.36f + 0.24f * come_on + 0.12f * noise(t * 6.0f, s.beat, 41) + 0.33f * shine + 0.35f * wake);
        const V2 c = Sway(s.at, k, t);
        p.sprite(pRound, { c.x, c.y - s.r * 0.35f }, s.r * 3.3f, s.r * 3.1f, 0, { 0.06f, 0.42f, 1.0f }, 0.66f * hot);
        auto lick = [&](int seed, int count, float reach, float size, float alpha) {
            for (int i = 0; i < count; ++i) {
                const float life = 0.62f + 0.34f * rnd(seed + k, i), ph = t / life + rnd(seed + 9 + k, i), f = ph - std::floor(ph);
                const int n = (int)std::floor(ph) * 17 + i * 5 + k * 101;
                const float side = ((i + rnd(seed + 20, n)) / count * 2.0f - 1.0f) * reach, k2 = rnd(seed + 21, n);
                const float x = side * s.r, y = -s.r * (0.80f * std::sqrt(std::max(1.0f - side * side / (reach * reach * 1.25f), 0.0f)) - 0.35f);
                const V2 o = Sway({ s.at.x + x, s.at.y + y - s.r * 0.75f * f }, k, t);
                const float h = s.r * size * (0.7f + 0.6f * k2) * (0.45f + 0.75f * std::sqrt(f)) * (1.0f + 0.35f * wake), w = h * 0.46f * (1.0f - 0.45f * f);
                p.flame(n, o, w, h, 0.25f * side + 0.12f * std::sin(t * 1.7f + s.beat), t + i, alpha * hot * sm(0.0f, 0.18f, f) * (1.0f - f * f));
            }
        };
        lick(50, k ? 10 : 12, k ? 1.20f : 1.30f, k ? 2.25f : 2.4f, 0.95f);
        const float light = 0.42f * on + 0.58f * hot;
        p.part(s.part, 14, 14, { mix(0.35f, 1.0f, light), mix(0.42f, 1.0f, light), mix(0.55f, 1.0f, light) }, come, [&](V2& v, float&, float&) {
            const float d = dist(v, s.at) / s.r, w = sm(0.95f, 2.3f, d) * (v.y < s.at.y + s.r * 0.6f ? 1.0f : 0.35f);
            v.x += 13.0f * w * noise(v.y / 70.0f + t * 3.0f, v.x / 90.0f, 45 + k); v.y += 9.0f * w * noise(v.x / 70.0f, v.y / 80.0f + t * 2.6f, 55 + k);
            v = Sway(v, k, t);
        });
        lick(70, 5, 1.0f, 1.25f, 0.62f);
    };
    for (int k = 0; k < 4; ++k) skull(k);

    // ---- him. The star is his light: he is a dark shape until it burns.
    p.show = sm(0.04f, 0.34f, t) * (1.0f - sm(0.10f, 0.85f, out));
    const float base = 0.15f + 0.05f * sm(0.2f, 0.6f, t) + 0.30f * come_on + 0.26f * lit;
    auto shade = [&](V2 v) { return base + (0.12f * come_on + 0.38f * shine + 0.25f * flash) * (1.0f - sm(200.0f, 2300.0f, dist(v, star))); };
    const Tint skin{ 0.72f + 0.16f * come_on + 0.10f * lit, 0.86f + 0.08f * come_on + 0.06f * lit, 1.0f };
    auto lines = [](float f, bool across) {                                      // a third of the lines go to his head
        const float* b = kPart[pBody];
        const float a0 = across ? (760.0f - b[4]) / (b[2] * b[6]) : (195.0f - b[5]) / (b[3] * b[6]), a1 = across ? (900.0f - b[4]) / (b[2] * b[6]) : (440.0f - b[5]) / (b[3] * b[6]);
        const float f0 = across ? 0.25f : 0.02f, f1 = across ? 0.70f : 0.42f;
        return f < f0 ? a0 * f / f0 : f < f1 ? mix(a0, a1, (f - f0) / (f1 - f0)) : mix(a1, 1.0f, (f - f1) / (1.0f - f1));
    };
    p.part(pBody, 32, 60, skin, 1.0f, [&](V2& v, float&, float& s) { v = Him(v, q); s = shade(v); }, lines);
    p.part(pEyes, 14, 8, skin, sm(kLight - 0.26f, kLight - 0.02f, t), [&](V2& v, float&, float& s) { v = Him(v, q); s = std::min(shade(v) * 1.15f, 1.0f); });
    for (int i = 0; i < 2; ++i) {                                                // a glint of the same light in his eyes
        const V2 e = Him(i ? V2{ 859.5f, 280.5f } : V2{ 820.5f, 267.5f }, q);
        const float burn = sm(-0.04f, 0.22f, after) * (1.0f - 0.15f * sm(1.15f, 1.75f, after)) * (1.0f - out) * (0.90f + 0.10f * std::sin(t * 9.0f + i)), slant = 0.30f - 0.185f * q.turn, near_eye = i ? 0.86f : 1.0f;
        p.sprite(pRound, e, 20, 12, slant, { 0.30f, 0.80f, 1.0f }, 0.24f * lit + 0.30f * flash);
        p.sprite(pRound, e, 62 * near_eye, 40, slant, { 0.06f, 0.42f, 1.0f }, 0.55f * burn);
        p.sprite(pRound, e, 25 * near_eye, 11, slant, { 0.22f, 0.74f, 1.0f }, 0.95f * burn);
        p.sprite(pRound, e, 11 * near_eye, 5.5f, slant, { 0.85f, 0.98f, 1.0f }, 1.0f * burn);
    }

    // His free hand closes, and holds.
    {
        const float clench = t > kFist + 0.26f ? std::exp(-(t - kFist - 0.26f) / 0.14f) : 0.0f;
        // Fire comes up round it.
        const V2 at = Him({ 514, 1040 }, q);
        const float hot = q.fist * (0.40f + 0.45f * shine + 0.6f * clench) * come;
        p.sprite(pRound, at, 120, 110, 0, { 0.08f, 0.46f, 1.0f }, 0.42f * hot);
        for (int i = 0; i < 5; ++i) {
            const float ph = t / 0.55f + i * 0.2f, g = ph - std::floor(ph), k = rnd(61, i + 7 * (int)ph);
            p.flame(i + (int)ph, { at.x + (k - 0.5f) * 92.0f, at.y + 24.0f - 60.0f * g }, 52.0f * (1.0f - 0.4f * g), 150.0f * (0.6f + 0.6f * k), 0.1f, t + i, 0.62f * hot * sm(0.0f, 0.2f, g) * (1.0f - g));
        }
        // The first finger leads and the others follow, then the thumb closes over them. They open a little before that.
        const float ready = std::sin(kPi * cl((t - kFist + 0.26f) / 0.30f)) * 0.13f, tight = 0.030f * std::sin(t * 41.0f) * clench + 0.012f * std::sin(t * 17.0f) * q.fist + 0.05f * clench;
        auto squeeze = [&](V2 v) { const float w = sm(985.0f, 1020.0f, v.y) * 0.05f * clench; return Him({ mix(v.x, kPalm.x, w), mix(v.y, kPalm.y, w) }, q); };
        auto shut = [&](float late, float over) { const float g = cl((t - kFist + 0.02f - late) / 0.20f); return g * g * (3.0f - 2.0f * g) - ready + tight * over; };
        p.part(pPalm, 6, 6, skin, 1.0f, [&](V2& v, float&, float& s) { v = squeeze(v); s = shade(v); });
        p.part(pHollow, 3, 3, skin, sm(0.40f, 0.85f, shut(0.03f, 0.0f)), [&](V2& v, float&, float& s) { v = squeeze(v); s = shade(v); });
        for (int i = 0; i < 4; ++i) {
            const Finger& f = kFinger[i];
            const float k = shut(f.late, 1.0f);
            p.part(f.far_part, 4, 8, skin, 1.0f, [&](V2& v, float&, float& s) { float d = 1.0f; v = squeeze(Bend(v, f, k, true, d)); s = shade(v) * d; });
            p.part(f.near_part, 4, 8, { 0.10f, 0.07f, 0.16f }, sm(0.25f, 0.8f, k), [&](V2& v, float& a, float&) { float d = 1.0f; a = sm(1004.0f, 1020.0f, v.y); v = squeeze(Bend(v, f, k, false, d, 1.7f)); });
            p.part(f.near_part, 4, 8, skin, 1.0f, [&](V2& v, float&, float& s) { float d = 1.0f; v = squeeze(Bend(v, f, k, false, d)); s = shade(v) * d; });
        }
        const float k = shut(0.17f, 0.6f);
        p.part(pThumb, 4, 8, skin, 1.0f, [&](V2& v, float&, float& s) { v = squeeze(Thumb(v, k)); s = shade(v) * mix(1.0f, 1.18f, cl(k)); });
    }

    // The marks on his chest burn with the star, and their light runs out from them.
    {
        const float m = 0.12f * come + 0.16f * come_on + 0.72f * shine, in = 0.04f * come + 0.10f * come_on + 0.66f * shine + 0.38f * flash;
        constexpr V2 kChest{ 803, 545 };
        auto glow = [&](float grow, float alpha, Tint c) {
            p.part(pMarksGlow, 6, 10, c, alpha, [&](V2& v, float&, float&) { v = Him({ kChest.x + (v.x - kChest.x) * grow, kChest.y + (v.y - kChest.y) * grow }, q); });
        };
        p.sprite(pRound, Him(kChest, q), 330, 400, 0, { 0.08f, 0.44f, 1.0f }, 0.34f * in);
        glow(1.0f, in, { 0.45f, 0.86f, 1.0f });
        for (int i = 0; i < 3 && after > 0.0f; ++i) {
            const float f = after / 1.05f - i / 3.0f, g = f - std::floor(f);
            if (f >= 0.0f) glow(1.0f + 0.62f * g, 0.50f * shine * sm(0.0f, 0.12f, g) * (1.0f - g) * (1.0f - g), { 0.25f, 0.70f, 1.0f });
        }
        p.part(pMarks, 6, 12, kWhite, m, [&](V2& v, float&, float&) { v = Him(v, q); });
        if (flash > 0.02f) p.part(pMarks, 6, 12, kWhite, flash, [&](V2& v, float&, float&) { v = Him(v, q); });
    }

    // ---- his arm, and the staff before it.
    p.part(pArm, 8, 20, skin, 1.0f, [&](V2& v, float&, float& s) { v = Arm(Him(v, Pose{ t }), q, false); s = shade(v) * mix(1.0f, 0.90f, q.lift); });
    p.part(pFore, 6, 20, skin, 1.0f, [&](V2& v, float&, float& s) { v = Arm(v, q, true); s = shade(v); });
    const float ember = 0.26f + 0.05f * std::sin(t * 6.0f) + 0.42f * come_on;
    for (int i = 0; i < 12; ++i) {                                               // fire off the ring round it
        const float life = 0.55f + 0.30f * rnd(121, i), ph = t / life + rnd(122, i), f = ph - std::floor(ph), a = kPi * (0.04f + 0.92f * (i + rnd(123, (int)ph * 7 + i)) / 12.0f);
        const V2 o = Staff({ kStar.x - 8.0f + std::cos(a) * 165.0f, kStar.y + 40.0f + std::sin(a) * 125.0f - 90.0f * f }, q);
        const float h = (170.0f + 150.0f * rnd(124, (int)ph + i * 5)) * (0.6f + 0.5f * f) * grown;
        p.flame(i + (int)ph, o, h * 0.42f, h, 0.18f * std::cos(a), t + i, (0.10f * come + 0.30f * come_on + 0.55f * shine) * sm(0.0f, 0.2f, f) * (1.0f - f * f));
    }
    p.sprite(pRound, star, 700 * grown, 640 * grown, 0, { 0.08f, 0.45f, 1.0f }, 0.08f * come + 0.20f * come_on + 0.56f * shine + 0.25f * flash);        // the aura, behind the staff's head
    p.part(pStaff, 6, 24, skin, 1.0f, [&](V2& v, float&, float& s) { v = Staff(v, q); s = std::max(shade(v), ember * (1.0f - sm(120.0f, 330.0f, dist(v, star)))); });
    {
        const float e = std::max(ember, lit);
        p.part(pStar, 4, 4, { e, e, std::min(e * 1.1f, 1.0f) }, 1.0f, [&](V2& v, float&, float&) { v = Staff(v, q); });
    }

    // ---- the star's light, along its own four points.
    p.show = vis;
    if (lit > 0.0f) {
        const float tilt = kTilt * q.lift, swell = (0.90f + 0.10f * beat + 0.45f * flash) * (0.35f + 0.65f * grown);
        const float across = 0.117f + tilt, upright = -1.412f + tilt;
        p.ray(star, 1500 * swell, 62 * swell, across, { 0.12f, 0.52f, 1.0f }, 0.62f * shine);
        p.ray(star, 900 * swell, 58 * swell, upright, { 0.12f, 0.52f, 1.0f }, 0.62f * shine);
        for (int i = 0; i < 4; ++i) {                                            // softer rays between them, turning slowly
            const float a = 0.55f + i * 0.79f + 0.10f * after, k = 0.7f + 0.3f * std::sin(t * 3.1f + i * 1.9f);
            p.ray(star, (430 + 130 * (i & 1)) * swell * k, 44, a, { 0.16f, 0.56f, 1.0f }, 0.34f * shine * k);
        }
        p.sprite(pRound, star, 420 * swell, 400 * swell, 0, { 0.14f, 0.58f, 1.0f }, 0.66f * shine);
        p.part(pStarGlow, 4, 4, { 0.78f, 0.95f, 1.0f }, 0.62f * shine + 0.38f * flash, [&](V2& v, float&, float&) { v = Staff(v, q); });
        p.ray(star, 760 * swell, 17 * swell, across, { 0.84f, 0.97f, 1.0f }, 0.85f * shine);
        p.ray(star, 480 * swell, 17 * swell, upright, { 0.84f, 0.97f, 1.0f }, 0.85f * shine);
        p.sprite(pRound, star, 230 * swell, 220 * swell, 0, { 0.46f, 0.82f, 1.0f }, 0.62f * apex);
        p.sprite(pRound, star, 145 * swell, 140 * swell, 0, { 0.92f, 0.99f, 1.0f }, std::max(0.92f * shine, apex));
        // One breath of light goes out from it as it lights.
        if (after < 0.7f) { const float f = after / 0.7f, r = mix(260.0f, 1500.0f, 1.0f - (1.0f - f) * (1.0f - f)); p.sprite(pRound, star, r, r * 0.92f, 0, { 0.30f, 0.72f, 1.0f }, 0.50f * (1.0f - f) * (1.0f - f)); }
    }

    // Some of the star's light falls across him.
    shafts(141, 5, 1.35f, 2.75f, 0.20f);

    // A little of the mist before him, but never over his feet.
    mist(pSmoke0, 41, 12, -1000, 2650, ground - 60, ground + 160, 110, 190, 260, 420, 1.8f, kDeep, kBlue, 0.40f * come);
    blaze(true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::zorga
