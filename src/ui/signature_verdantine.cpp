// ui/signature_verdantine.cpp: Sylvestrie, The Vile Verdantine. In the dark the gold eyes among his roots open one by one, blue
// butterflies drift about them. His wings are thrown open and he stands there, vast, the red smouldering inside his roots. He
// lifts the scythe, the red in his roots flares, and he drives it down: his vile rolls out of the roots over the whole
// ground and up behind him. Whatever it reaches rots: one after the other the butterflies falter, wither and spiral down
// into the mist. The dark closes over him, his eyes last.
#include "signature_verdantine.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::verdantine {
namespace {
using namespace pen;
#include "verdantine_parts.inc"

constexpr float kNear = 0.62f;                         // the light reaches him
constexpr float kOpen = 0.74f;                         // his wings are thrown open
constexpr float kSlam = 1.86f;                         // the scythe comes down
constexpr float kLeave = 2.82f;                        // the dark closes over him
constexpr V2 kFoot{ 960, 1720 }, kWingL{ 640, 440 }, kWingR{ 1080, 450 }, kArmR{ 1095, 520 }, kGrip{ 900, 1230 }, kWheel{ 1330, 522 }, kOrb{ 997, 72 }, kHeart{ 978, 497 };
constexpr V2 kShaftTop{ 1168, 804 }, kShaftEnd{ 459, 1952 };
constexpr Tint kWhite{ 1, 1, 1 }, kGold{ 1.0f, 0.78f, 0.28f }, kBlue{ 0.36f, 0.52f, 1.0f }, kPale{ 0.80f, 0.90f, 1.0f }, kMoss{ 0.08f, 0.17f, 0.12f }, kDeep{ 0.028f, 0.075f, 0.065f }, kVoid{ 0.004f, 0.012f, 0.012f }, kEmber{ 0.80f, 0.16f, 0.06f }, kRot{ 0.50f, 0.62f, 0.20f }, kRotDark{ 0.17f, 0.21f, 0.12f };

struct Eye { V2 at; float size, turn, opens, shuts; };
constexpr Eye kEyes[] = { { { 662, 1234 }, 1.00f, 0.0f, 0.10f, 0.62f }, { { 1240, 1525 }, 1.04f, -0.35f, 0.26f, 0.40f }, { { 515, 1550 }, 0.64f, 0.25f, 0.42f, 0.28f }, { { 771, 1683 }, 0.94f, 0.12f, 0.34f, 0.20f }, { { 1493, 1562 }, 0.58f, -0.2f, 0.48f, 0.12f }, { { 1146, 1800 }, 0.60f, 0.1f, 0.54f, 0.06f } };

struct Pose {
    float t = 0;
    float rise = 0, sway = 0, lean = 0, breath = 0;
    float lift = 0, tilt = 0;                          // the scythe: raised, and leant about his shoulder
    float fold = 0, fold_ = 0;                         // wings: 1 closed about him, 0 open, below 0 thrown back. `_`: a moment ago, for the tips
    V2 shake{};
};
V2 Him(V2 p, const Pose& q) {
    const float up = sm(1700.0f, 700.0f, p.y), y = p.y;
    p.x += (p.x - 900.0f) * 0.012f * q.breath * sm(330.0f, 460.0f, y) * sm(820.0f, 640.0f, y);
    p = Turn(p, kFoot, q.lean * up);
    return { p.x + q.sway * up + q.shake.x, p.y + q.rise * sm(1850.0f, 1100.0f, y) - 4.0f * q.breath * sm(900.0f, 500.0f, y) + q.shake.y };
}
// The scythe, and with it both hands.
V2 Scythe(V2 p, const Pose& q) {
    const V2 o = Him(kArmR, q);
    p = Turn(p, kArmR, q.tilt + q.lean);
    return { o.x + p.x - kArmR.x, o.y + p.y - kArmR.y - q.lift };
}
V2 Blend(V2 a, V2 b, float k) { return { mix(a.x, b.x, k), mix(a.y, b.y, k) }; }
V2 Wing(V2 p, const Pose& q, bool right) {
    const V2 at = right ? kWingR : kWingL, o = Him(at, q);
    const float r = std::hypot(p.x - at.x, p.y - at.y), late = sm(150.0f, 700.0f, r), f = mix(q.fold, q.fold_, late), s = right ? 1.0f : -1.0f;
    p = Turn(p, at, s * (0.62f * f + 0.10f * f * late + 0.025f * std::sin(q.t * 2.2f - 1.6f * late + (right ? 0.7f : 0.0f))) + q.lean);
    return { o.x + (p.x - at.x) * (1.0f - 0.22f * std::max(f, 0.0f)), o.y + p.y - at.y };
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

// A butterfly of the wood. Its two wings beat about its body in space, and the body itself is turned (`yaw`) and tipped (`tip`)
// to us, so no two look alike. `wilt` 0 to 1: the colour drains, the wings stop, curl in and tear. `soft`: out of focus.
struct Fly { V2 at; float turn, yaw, tip, size, beat, wilt, alpha; bool big, soft; Tint lit; int i; };
void Butterfly(const Pen& p, const Fly& f) {
    if (f.alpha <= 0.004f) return;
    const float phi = mix(0.42f + 0.78f * std::sin(f.beat), 0.95f + 0.10f * std::sin(f.beat * 0.4f), f.wilt), cf = std::cos(phi), sf = std::sin(phi), cy = std::cos(f.yaw), sy = std::sin(f.yaw), ct = std::cos(f.tip), st = std::sin(f.tip), ca = std::cos(f.turn) * f.size, sa = std::sin(f.turn) * f.size, dead = sm(0.05f, 0.60f, f.wilt), curl = sm(0.2f, 1.0f, f.wilt);
    const auto shape = [&](V2& v, float& e, Tint& c) {
        const float r = std::fabs(v.x), side = v.x < 0.0f ? -1.0f : 1.0f, bend = curl * r * 0.012f;
        const float x3 = side * r * std::cos(phi + bend), z3 = r * std::sin(phi + bend), X = x3 * cy + z3 * sy, Z = z3 * cy - x3 * sy, Y = v.y * (1.0f - 0.20f * curl) + curl * 7.0f * std::sin(v.x * 0.10f + f.i * 2.0f);
        const float face = 0.62f + 0.38f * std::fabs(cf * cy - side * sf * sy);                                          // a wing turned from the light is darker
        c = { c.r * face, c.g * face, c.b * face };
        v = { f.at.x + X * ca - (Y * ct - Z * st) * sa, f.at.y + X * sa + (Y * ct - Z * st) * ca };
        (void)e;
    };
    const int live_ = f.big ? (f.soft ? pBigSoft : pBig) : f.soft ? pFlySoft : pFly, gone = f.big ? (f.soft ? pBigSoftDead : pBigDead) : f.soft ? pFlySoftDead : pFlyDead;
    if (dead < 1.0f) p.part(live_, 4, 3, { f.lit.r * (1.0f - 0.3f * dead), f.lit.g * (1.0f - 0.3f * dead), f.lit.b * (1.0f - 0.55f * dead) }, f.alpha * (1.0f - sm(0.5f, 1.0f, dead)), shape);
    const float g = (f.lit.r + f.lit.g + f.lit.b) / 3.0f;
    if (dead > 0.0f) p.part(gone, 4, 3, { cl(0.12f + 1.15f * g), cl(0.10f + 1.12f * g), cl(0.08f + 1.0f * g) }, f.alpha * sm(0.0f, 0.6f, dead), shape);
}
// A rolling body of his vile round `o`, `w` wide and `h` high: it swells and turns over. Red from his roots lies on its underside.
void Vile(const Pen& p, int i, V2 o, float turn, float w, float h, float t, float alpha, Tint c, float ember) {
    if (alpha <= 0.004f || w <= 0.02f) return;
    const float side = rnd(64, i) < 0.5f ? -1.0f : 1.0f, ca = std::cos(turn), sa = std::sin(turn);
    p.part(i & 1 ? pVile1 : pVile0, 8, 7, c, alpha, [&](V2& v, float& e, Tint& l) {
        const float x = side * v.x, y = v.y, a = std::sin(t * 1.9f + i * 2.3f + y * 0.012f), b = std::sin(t * 2.3f + i * 1.3f + x * 0.013f), px = (x + 22.0f * a) * w, py = (y + 20.0f * b) * h;
        v = { o.x + px * ca - py * sa, o.y + px * sa + py * ca };
        const float near_ = std::exp(-std::pow(std::hypot(v.x - 960.0f, (v.y - 600.0f) * 0.9f) / 1050.0f, 2.0f)), k = 0.30f + 1.0f * near_, red = ember * std::exp(-std::pow(std::hypot(v.x - 960.0f, (v.y - 1480.0f) * 1.2f) / 620.0f, 2.0f));
        l = { cl(c.r * k + 0.75f * red), cl(c.g * k + 0.12f * red), cl(c.b * k + 0.04f * red) };
        e = p.inside(v, false);
    });
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float near_ = t - kNear, open = t - kOpen, hit = t - kSlam, after = std::max(hit, 0.0f);
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.22f, 0.66f, out);
    const float come = sm(-0.10f, 0.10f, near_), burst = sm(-0.06f, 0.08f, open), blow = sm(-0.05f, 0.04f, open) * std::exp(-std::max(open, 0.0f) * 3.2f);
    const float flash = sm(-0.02f, 0.02f, hit) * std::exp(-after * 5.0f), blast = sm(-0.04f, 0.05f, hit) * std::exp(-after * 2.2f), draw = sm(0.50f, 0.98f, open) * (1.0f - sm(-0.07f, 0.01f, hit)), down = sm(-0.07f, 0.02f, hit);

    Pose q;
    q.t = t;
    const auto fold = [&](float s) {
        const float a = s - kOpen, h = s - kSlam;
        return 1.05f * (1.0f - sm(-0.06f, 0.12f, a)) - 0.24f * std::sin(kPi * cl((a + 0.02f) / 0.45f)) + 0.62f * sm(0.46f, 1.0f, a) * (1.0f - sm(-0.08f, 0.05f, h)) - 0.24f * sm(-0.05f, 0.07f, h) * std::exp(-std::max(h, 0.0f) * 2.6f) + 0.05f * std::sin(s * 2.3f) + 0.7f * sm(0.05f, 0.9f, (s - kLeave) / (kEnd - kLeave));
    };
    q.fold = fold(t); q.fold_ = fold(t - 0.08f);
    q.breath = 0.6f * std::sin(t * 2.3f) + 1.4f * burst * (1.0f - sm(0.1f, 0.5f, open)) + 1.4f * draw;
    q.rise = 40.0f * (1.0f - burst) - 34.0f * draw + 26.0f * down * std::exp(-after * 4.0f) + 5.0f * std::sin(t * 1.8f) + 30.0f * sm(0.0f, 1.0f, out);
    q.sway = 14.0f * draw - 12.0f * down * std::exp(-after * 1.5f) + 4.0f * std::sin(t * 1.4f);
    q.lean = deg(-1.6f) * draw + deg(1.6f) * down * std::exp(-after * 1.8f) + deg(0.5f) * std::sin(t * 1.5f);
    q.lift = 118.0f * draw - 30.0f * down * std::exp(-after * 3.5f) - 12.0f * down * std::exp(-after * 6.0f) * std::sin(after * 30.0f) + 5.0f * std::sin(t * 1.9f + 0.6f) * (1.0f - down);
    q.tilt = deg(5.0f) * (1.0f - burst) - deg(4.5f) * draw + deg(1.8f) * down * std::exp(-after * 3.0f) + deg(0.7f) * std::sin(t * 1.7f);
    { const float s = 3.0f * blow * blow + 13.0f * flash * flash + 1.2f * draw * draw; q.shake = { s * std::sin(t * 83.0f), s * std::sin(t * 97.0f + 1.0f) }; }

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = 0.430f + 0.022f * sm(0.0f, 0.6f, t) + 0.030f * come + 0.008f * blow - 0.014f * draw + 0.040f * sm(-0.07f, 0.05f, hit) + 0.012f * flash + 0.010f * sm(0.0f, 0.95f, hit) - 0.02f * sm(0.0f, 1.0f, out);
    p.midx = 960.0f; p.midy = 850.0f;
    p.ox = bx; p.oy = ds.y * 0.525f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float wide = p.size * p.u, ground = p.below(), top = p.above(), left = p.midx - bx / wide, right = p.midx + (ds.x - bx) / wide, live = 1.0f - black, unit = 0.5f / p.size;
    const float air = (0.08f * sm(0.1f, 0.6f, t) + 0.44f * come + 0.12f * blow - 0.14f * draw + 0.26f * down + 0.12f * blast) * live, rot = sm(0.0f, 0.55f, hit);                      // how far his vile has it all
    const float smoulder = (0.22f * come + 0.62f * draw + 1.05f * down + 0.5f * flash) * (0.86f + 0.14f * std::sin(t * 7.0f)) * live;                               // the red inside his roots

    // ---- the air of the wood behind him: cold light from above, as in the painting
    Air(p, pRound, { 960, 700 }, 2300 * unit, 1500 * unit, { 0.03f, 0.13f, 0.12f }, 0.95f * cl(air * 1.7f));
    Air(p, pRound, { 960, 330 }, 1150 * unit, 900 * unit, mix({ 0.10f, 0.34f, 0.33f }, { 0.36f, 0.44f, 0.10f }, sm(0.0f, 0.4f, hit)), 0.66f * air);
    Haze(p, 5, 9, t * 0.8f, left, right, top + 200, 1250, 900 * unit, 280 * unit, 3.2f, kDeep, { 0.06f, 0.18f, 0.16f }, 0.80f * cl(0.2f + air) * live, 300.0f * blow + 420.0f * blast, true);
    if (hit > -0.02f) p.sprite(pRays, { 960, 420 }, 1500, 1500, 0.08f * t, { 0.55f, 0.85f, 0.80f }, 0.26f * flash * live);
    p.sprite(pRound, { 960, 1500 }, 1700, 1000, 0, kEmber, 0.22f * smoulder);

    // ---- his vile: it creeps out of the roots, and with the blow it rolls over the ground and rises behind him, higher than he is
    if (hit > -0.02f) {
        for (int i = 0; i < 15; ++i) {                                                                                      // the farther mass
            const float x = mix(left + 60.0f, right - 60.0f, ((i % 5) + 0.5f) / 5.0f) + 200.0f * (rnd(85, i) - 0.5f), y = 1400.0f - 560.0f * (i / 5) - 80.0f * rnd(86, i), up = sm(0.02f + 0.09f * (i / 5) + 0.00005f * std::fabs(x - 960.0f), 0.36f + 0.09f * (i / 5) + 0.00005f * std::fabs(x - 960.0f), hit);
            Vile(p, 20 + i, { x, y + 460.0f * (1.0f - up) - 80.0f * after }, 0.5f * (rnd(87, i) - 0.5f) + 0.12f * t, 3.0f * (0.6f + 0.4f * up), 2.6f * (0.6f + 0.4f * up), t * 0.7f, 0.66f * up * live, mix(kRotDark, kRot, 0.30f + 0.5f * blast), 0.3f * smoulder);
        }
        for (int i = 0; i < 26; ++i) {                                                                                      // nearer: two arms of it that climb outside his wings and lean in over him
            const float side = i & 1 ? 1.0f : -1.0f, run = (i / 2 + 0.4f * rnd(88, i)) / 13.0f + 0.10f * after, u = run - std::floor(run), head = 1.12f * sm(0.0f, 0.55f, hit), in = sm(head, head - 0.16f, u) * sm(0.0f, 0.07f, u) * (1.0f - sm(0.80f, 1.0f, u));
            if (in <= 0.01f) continue;
            const float s = mix(2.2f, 1.25f, u) * (0.70f + 0.6f * rnd(89, i)), a = u * 1.9f;
            const V2 o{ 960.0f + side * (1420.0f * std::pow(std::cos(a * 0.62f), 0.6f) + 150.0f * std::sin(u * 7.0f + side) + (i % 4 < 2 ? 0.0f : 430.0f * (1.0f - u)) + 200.0f * (rnd(90, i) - 0.5f)), 1560.0f - 1720.0f * std::sin(a * 0.80f) };
            Vile(p, 50 + i, o, side * (0.5f - 0.9f * u) + side * 0.2f * after, s * 1.3f, s * 1.2f, t, 0.86f * in * live, mix(kRotDark, kRot, cl(0.55f + 0.45f * blast + 0.2f * std::sin(t * 3.0f + i))), 0.5f * smoulder);
        }
    }

    // ---- the light on him: none but the eyes at first. With the blow a band of it runs up through the roots
    const float seen = 0.04f + 0.07f * sm(0.1f, 0.5f, t) + 0.66f * come + 0.10f * blow - 0.24f * draw + 0.30f * down, wave = 1950.0f - after * 5200.0f, him = 1.0f - sm(0.40f, 0.80f, out);
    const auto shade = [&](V2 at, Tint& c, float deep) {
        const float run = hit > 0.0f ? std::exp(-std::pow((at.y - wave) / 330.0f, 2.0f)) * std::exp(-hit * 1.6f) : 0.0f, low = sm(1000.0f, 1500.0f, at.y);
        const float k = seen * (1.0f - 0.22f * low), hot = deep * (0.40f * smoulder * sm(950.0f, 1200.0f, at.y) + 0.10f * smoulder);
        const float o = std::hypot(at.x - kHeart.x, at.y - kHeart.y), heart = 0.22f * draw * std::exp(-o / 200.0f);
        const float under = (0.12f * come + 0.26f * smoulder) * sm(500.0f, 1500.0f, at.y), side = 0.26f * rot * sm(260.0f, 760.0f, std::fabs(at.x - 960.0f));             // red from below, his vile's sick green on his sides
        c = { cl((k * (0.98f - 0.10f * rot) + hot + 0.60f * run + heart + under + 0.75f * side) * live), cl((k * (1.0f - 0.04f * rot) + 0.10f * hot + 0.52f * run + 0.7f * heart + 0.22f * under + side) * live), cl((k * (1.02f - 0.30f * rot) + 0.30f * run + 0.2f * heart + 0.10f * under + 0.25f * side) * live) };
    };
    const auto draw_ = [&](int id, int nx, int ny, float dark, float deep, auto&& move) {
        p.part(id, nx, ny, kWhite, him, [&](V2& o, float& a, Tint& c) { shade(o, c, deep); c = { c.r * dark, c.g * dark, c.b * dark }; o = move(o); a = p.inside(o, true); });
    };
    // ---- butterflies of the wood: each flutters its own way through the air, far off, about him or nearer to us. When his vile
    // reaches one it falters, its colour drains, and it spirals down into the mist and is gone
    struct Way { V2 from, by; float size, z; };                                                                             // z: 0 far off, 1 about him, 2 near
    constexpr Way kWays[] = { { { -700, 330 }, { 420, -120 }, 1.05f, 0 }, { { -160, 960 }, { -300, -260 }, 1.50f, 1 }, { { -620, 1280 }, { 480, -260 }, 1.55f, 2 }, { { 300, 90 }, { -330, 190 }, 0.95f, 0 }, { { 40, 620 }, { 200, -330 }, 1.35f, 1 }, { { 1330, -30 }, { 330, 160 }, 0.95f, 0 }, { { 1890, 330 }, { -260, 260 }, 1.45f, 1 }, { { 1620, 1130 }, { 290, -260 }, 1.10f, 0 }, { { 2030, 900 }, { -300, 230 }, 1.50f, 2 }, { { 420, 1330 }, { -330, -160 }, 1.30f, 1 } };
    const auto butterflies = [&](int z) {
        for (int i = 0; i < (int)std::size(kWays); ++i) {
            const Way& y = kWays[i];
            if ((int)y.z != z) continue;
            const float w = 0.8f + 0.5f * rnd(61, i), a = 6.3f * rnd(62, i);
            const auto path = [&](float s) {                                                                                // a lazy line, bent and bobbing
                const float k = s / 2.6f, h = 0.75f + 0.25f * std::sin(s * 2.1f * w + a);
                return V2{ y.from.x + y.by.x * k * h + 95.0f * std::sin(s * 1.7f * w + a) + 34.0f * std::sin(s * 4.3f * w + 2.0f * a), y.from.y + y.by.y * k + 80.0f * std::sin(s * 2.3f * w + 1.7f * a) + 20.0f * std::sin(s * 8.5f * w + a) };
            };
            const V2 there = path(kSlam + 0.3f);
            const float when = kSlam + 0.06f + std::hypot(there.x - 960.0f, there.y - 1350.0f) / 4600.0f + 0.12f * rnd(66, i), x = std::max(t - when, 0.0f), s = std::min(t, when) + 0.22f * (1.0f - std::exp(-x * 4.0f)), wilt = sm(0.0f, 0.32f, x);
            V2 o = path(s);
            const V2 b = path(s - 0.04f);
            const float vx = (o.x - b.x) / 0.04f, vy = (o.y - b.y) / 0.04f, f = std::max(x - 0.10f, 0.0f), spin = f * (6.0f + 2.5f * rnd(67, i)) * (i & 1 ? 1.0f : -1.0f);
            o.x += 75.0f * std::sin(spin) * sm(0.0f, 0.3f, f); o.y += 2300.0f * f * f / (1.0f + 1.0f * f) + 26.0f * std::cos(spin * 1.3f) * sm(0.0f, 0.2f, f);
            const float light = std::exp(-std::hypot(o.x - 960.0f, o.y - 700.0f) / 900.0f), l = (z == 0 ? 0.40f : z == 1 ? 0.58f : 0.46f) + (z == 0 ? 0.22f : 0.34f) * light * (0.6f * come + 0.4f * down);
            const float glide = std::sin(t * 2.4f * w + a), beat = t * (15.0f + 4.0f * w) + a * 3.0f + 2.2f * glide;            // the beat falters into short glides
            const float gone = (1.0f - sm(0.62f, 0.95f, x)) * (1.0f - sm(1450.0f, 1780.0f, o.y)), in = sm(0.05f + 0.22f * rnd(60, i), 0.50f + 0.25f * rnd(60, i), t) * gone * p.inside(o, true) * live;
            Fly q_{ o, cl(0.5f + vx / 1600.0f) * 1.1f - 0.55f + 0.30f * std::sin(t * 2.0f * w + a) + 0.55f * spin * wilt, (vx > 0.0f ? 0.75f : -0.75f) * cl(std::fabs(vx) / 260.0f) + 0.25f * std::sin(t * 1.6f + a) + 0.8f * std::sin(spin) * wilt, 0.55f + 0.30f * std::sin(t * 1.3f * w + 2.0f * a) - cl(vy / 900.0f) * 0.3f, y.size * (z == 0 ? 0.72f : 1.0f), beat, wilt, (z == 0 ? 0.80f : 0.94f) * in, z == 2 || i % 4 == 1, z != 1, { 0.78f * l, cl(1.06f * l), cl(1.06f * l) }, i };
            if (q_.big) q_.size *= 0.62f;
            p.sprite(pRound, o, 170.0f * y.size, 150.0f * y.size, 0, { 0.16f, 0.46f, 0.70f }, 0.24f * in * (1.0f - wilt) * (0.75f + 0.25f * std::sin(beat)));
            Butterfly(p, q_);
            if (wilt > 0.0f) {                                                                                              // a breath of rot takes it, and it goes to dust
                for (int j = 0; j < 2; ++j) p.sprite(pSmoke0 + j, { o.x + 30.0f * (j * 2 - 1) * wilt, o.y - 30.0f * wilt }, 150.0f * y.size * (0.5f + wilt), 130.0f * y.size * (0.5f + wilt), i + j + x, kRotDark, 0.40f * std::sin(kPi * cl(x / 0.8f)) * live);
                for (int j = 0; j < 7; ++j) { const float u = x - 0.10f - 0.06f * j; if (u > 0.0f) p.sprite(pRound, { o.x + 80.0f * (rnd(68, i * 9 + j) - 0.5f) + 60.0f * u * std::sin(u * 5.0f + j), o.y - 60.0f * u + 40.0f * rnd(69, i * 9 + j) }, 7.0f, 4.5f, u * 6.0f + j, { 0.34f, 0.25f, 0.13f }, 0.75f * sm(0.0f, 0.08f, u) * (1.0f - sm(0.25f, 0.55f, u)) * p.inside(o, true) * live); }
            }
        }
    };
    butterflies(0);
    Haze(p, 25, 6, t * 0.9f + 1.0f, left, right, 200, 1300, 900 * unit, 260 * unit, 3.0f, kDeep, { 0.05f, 0.14f, 0.12f }, 0.46f * cl(air * 1.4f) * live, 300.0f * blast, true);
    for (int side = 1; side >= 0; --side) draw_(side ? pWingR : pWingL, 14, 14, 0.94f, 0.0f, [&](V2 o) { return Wing(o, q, side); });
    Haze(p, 23, 4, t + 3.0f, left + 200, right - 200, 1000, 500, 800 * unit, 220 * unit, 3.0f, kDeep, kMoss, 0.34f * air, 260.0f * blow, true);
    const auto scythe = [&](V2 o) { return Scythe(o, q); };
    draw_(pArmR, 12, 6, 0.90f, 0.0f, [&](V2 o) { return Blend(Him(o, q), Scythe(o, q), sm(1080.0f, 1330.0f, o.x)); });
    {                                                                                                                      // the ball of gold over his crown
        const V2 o = Him({ kOrb.x, kOrb.y - 8.0f * std::sin(t * 2.2f) - 26.0f * draw }, q);
        const float g = (0.35f * come + 0.45f * draw + 0.5f * flash + 0.2f * down) * live;
        p.sprite(pRound, o, 150, 150, 0, kGold, 0.34f * g);
        Set(p, pOrb, o, 0.12f * std::sin(t * 1.1f), 1.0f, { cl(seen + g), cl(seen + g), cl(seen + g) }, him);
    }
    draw_(pTorso, 14, 16, 1.0f, 0.3f, [&](V2 o) { return Him(o, q); });
    p.sprite(pRound, Him(kHeart, q), 90, 90, 0, kGold, 0.42f * (0.25f * come + 0.6f * draw + 0.6f * flash + 0.2f * down) * live);
    p.part(pSkirt, 18, 18, kWhite, him, [&](V2& o, float& a, Tint& c) {
        shade(o, c, 1.0f);
        a = 1.0f - sm(1560.0f, 1830.0f, o.y);
        o = Him(o, q);
    });
    // ---- the eyes among the roots
    for (const Eye& e : kEyes) {
        const float squint = 0.52f * draw, wide_ = sm(e.opens, e.opens + 0.16f, t) * (1.0f - sm(e.shuts, e.shuts + 0.16f, out)) * (1.0f - squint + 0.12f * down) * (1.0f - 0.9f * std::exp(-std::pow((t - 1.12f - 0.3f * e.opens) / 0.05f, 2.0f)));
        if (wide_ <= 0.01f) continue;
        const V2 o = Him(e.at, q);
        const float bright = cl(0.62f + 0.12f * come + 0.38f * down + 0.4f * flash), low = 1.0f - 0.8f * sm(1560.0f, 1830.0f, e.at.y);
        p.sprite(pRound, o, 170 * e.size, (60 + 100 * wide_) * e.size, e.turn, kGold, (0.16f + 0.10f * down + 0.24f * flash) * wide_ * low);
        const float* m = kPart[pEye];
        p.part(pEye, 10, 14, { bright, bright, bright }, low, [&](V2& v, float& a, Tint&) {
            const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f), y = ((v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f), h = wide_ * 1.12f * (1.0f - 0.55f * x * x) * (1.0f + 0.6f * sm(0.85f, 1.0f, wide_));
            a = sm(h + 0.05f, h - 0.10f, std::fabs(y));
            v = Turn({ o.x + x * 68.0f * e.size, o.y + y * 68.0f * e.size }, o, e.turn);
        });
    }

    // ---- the scythe with the hand that swings it; the other hand lies on its shaft
    {
        constexpr int kN = 14;
        V2 v[kN];
        for (int i = 0; i < kN; ++i) v[i] = Scythe(Blend(kShaftTop, kShaftEnd, (float)i / (kN - 1)), q);
        for (int half = 0; half < 2; ++half) Strip(p, pShaft, v + half * (kN / 2 - 1), kN / 2 + 1 - half, him, [&](float k, float& w, float& e) {
            const V2 at = Blend(kShaftTop, kShaftEnd, (half * (kN / 2 - 1) + k * (kN / 2 - half)) / (kN - 1));
            Tint c;
            shade(at, c, 0.4f);
            w = 38.0f; e = 1.0f - sm(1500.0f, 1790.0f, at.y);
            return c;
        });
        draw_(pHandR, 2, 2, 1.0f, 0.0f, scythe);
        draw_(pWheel, 6, 6, 1.0f, 0.0f, scythe);
        const V2 g0 = Him(kGrip, q), g1 = Scythe(kGrip, q), d{ g1.x - g0.x, g1.y - g0.y };
        draw_(pArm, 14, 12, 1.0f, 0.2f, [&](V2 o) {
            const float fore = sm(560.0f, 690.0f, o.y), k = mix(0.40f * sm(720.0f, 300.0f, o.x), mix(0.40f, 1.0f, sm(260.0f, 770.0f, o.x)), fore);
            const V2 h = Him(o, q);
            return V2{ h.x + d.x * k, h.y + d.y * k };
        });
        draw_(pHand, 4, 6, 1.0f, 0.6f, [&](V2 o) { const V2 h = Him(o, q); return V2{ h.x + d.x, h.y + d.y }; });
        // a glint that runs round the wheel's edge as it stops
        if (hit > 0.0f && hit < 0.5f) for (int i = 0; i < 2; ++i) {
            const float a = 1.9f - 5.5f * hit - 0.12f * i, e = std::sin(kPi * cl(hit / 0.5f));
            const V2 o = Scythe({ kWheel.x + 352.0f * std::cos(a), kWheel.y + 352.0f * std::sin(a) }, q);
            p.sprite(pRound, o, 60.0f - 24.0f * i, 24.0f - 10.0f * i, a + 1.57f, { 1.0f, 0.93f, 0.66f }, 0.55f * e);
        }
    }

    butterflies(1);
    Haze(p, 27, 5, t * 1.1f + 2.0f, left, right, 1250, 1650, 900 * unit, 170 * unit, 2.9f, kDeep, mix(kMoss, { 0.16f, 0.22f, 0.07f }, rot), 0.34f * cl(air * 1.3f) * live, 260.0f * blast);       // mist drifts before them
    butterflies(2);
    // motes of their blue, and of gold from the roots
    for (int i = 0; i < 34; ++i) {
        const float life = 1.2f + 0.9f * rnd(81, i), ph = t / life + rnd(82, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const V2 o{ 960.0f + (rnd(83, n) - 0.5f) * 2100.0f + 40.0f * std::sin(t * 2.0f + n), mix(1750.0f, 250.0f, rnd(84, n)) - (200.0f + 500.0f * blast) * f };
        const float s = 5.0f + 5.0f * rnd(85, n);
        p.sprite(pRound, o, s, s, 0, i % 3 ? mix(kPale, { 0.62f, 0.74f, 0.20f }, rot) : kGold, 0.60f * cl(0.25f + air * 1.4f) * live * std::sin(kPi * f) * p.inside(o, true));
    }

    // ---- mist round his roots, thrown aside when the scythe strikes
    const float lit = 0.35f + 0.65f * cl(air * 1.2f);
    Haze(p, 31, 10, t, left, right, ground + 40, ground - 330, 900 * unit, 200 * unit, 2.8f, { kDeep.r * lit * 1.5f, kDeep.g * lit * 1.5f, kDeep.b * lit * 1.5f }, { 0.10f * lit + 0.10f * smoulder, 0.24f * lit, 0.20f * lit }, 0.88f * sm(0.0f, 0.3f, t) * live, 260.0f * blow + 420.0f * blast);
    p.sprite(pRound, { 960, 1500 }, 1500, 800, 0, { 1.0f, 0.86f, 0.55f }, 0.24f * flash * flash * live);

    // ---- his vile seethes low before his roots; the blow rolls it outward, and at the end it closes over him
    for (int i = 0; i < 11; ++i) {
        const float x = mix(left + 100.0f, right - 100.0f, (i + 0.6f * rnd(92, i)) / 11.0f), off = (x - 960.0f) / 1100.0f, up = 0.25f * come + 0.25f * draw + 0.75f * rot, s = (1.0f + 0.4f * rnd(93, i)) * (0.75f + 0.45f * rot);
        Vile(p, 90 + i, { x + 200.0f * blast * (off > 0.0f ? 1.0f : -1.0f), 1790.0f + 40.0f * rnd(94, i) + 14.0f * std::sin(t * 1.7f + i) }, 0.12f * off, s * 1.35f, s * 0.70f, t, 0.80f * up * live, mix(kRotDark, kRot, 0.45f + 0.4f * blast), 0.8f * smoulder);
    }
    if (out > 0.0f) for (int i = 0; i < 9; ++i) {
        const float up = sm(0.05f * rnd(95, i), 0.55f, out);
        Vile(p, 110 + i, { 960.0f + ((i % 3) - 1.0f) * 640.0f, mix(1900.0f, 1350.0f - 480.0f * (i / 3), up) }, 0.4f * (rnd(96, i) - 0.5f), 2.4f, 2.2f, t, 0.75f * up * (1.0f - black), kRotDark, 0.0f);
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::verdantine
