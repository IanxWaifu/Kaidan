// ui/signature_divineeye.cpp: Divine-Eye's Awakening. The eye is a seal: it never opens or closes. Out of the dark comes the
// whole round eye, cold as stone, its slit turned away. Fire catches at one point of its rim, runs round it and meets itself,
// and the ball lights up as it goes. Then the ball turns, stops dead on us, the slit narrows and the fire flares out all round.
// It dies down, the seal sinks back into the dark, and the glow of the slit goes last.
#include "signature_divineeye.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::divineeye {
namespace {
using namespace pen;
#include "divineeye_parts.inc"

constexpr float kCatch = 0.46f;                        // the fire catches
constexpr float kMeet = 1.10f;                         // it has run all round
constexpr float kTurn = 1.30f;                         // the ball begins to turn
constexpr float kFlare = 1.86f;                        // it has found us
constexpr float kLeave = 2.80f;                        // the fire dies down
constexpr float kCatchAt = 2.62f;                      // where on the rim: low on its left
constexpr V2 kEye{ 488, 411 }, kSlit{ 527, 405 };
constexpr Tint kWhite{ 1, 1, 1 }, kFire{ 1.0f, 0.46f, 0.13f }, kRed{ 0.86f, 0.09f, 0.05f }, kHot{ 1.0f, 0.86f, 0.62f }, kVoid{ 0.012f, 0.006f, 0.008f }, kSoot{ 0.10f, 0.07f, 0.075f }, kEmber{ 0.34f, 0.07f, 0.03f };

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
// The eye's outline as painted, from its left corner over the top (or under it) to the right one.
constexpr int kRimN = 25;
constexpr V2 kUpper[kRimN] = { { 335, 411 }, { 335, 391 }, { 340, 371 }, { 347, 353 }, { 358, 336 }, { 372, 322 }, { 387, 310 }, { 402, 299 }, { 419, 291 }, { 435, 284 }, { 452, 278 }, { 470, 274 }, { 488, 271 }, { 506, 272 }, { 524, 277 }, { 541, 284 }, { 556, 293 }, { 571, 303 }, { 584, 315 }, { 597, 327 }, { 608, 341 }, { 619, 357 }, { 628, 373 }, { 635, 392 }, { 639, 411 } };
constexpr V2 kLower[kRimN] = { { 335, 411 }, { 342, 430 }, { 351, 448 }, { 361, 464 }, { 371, 478 }, { 383, 491 }, { 395, 504 }, { 408, 516 }, { 420, 528 }, { 435, 539 }, { 452, 545 }, { 470, 547 }, { 488, 549 }, { 506, 550 }, { 525, 550 }, { 544, 546 }, { 562, 540 }, { 580, 531 }, { 597, 520 }, { 612, 506 }, { 624, 489 }, { 632, 471 }, { 638, 451 }, { 640, 431 }, { 639, 411 } };
// How a point of the ball moves when the ball is turned by `look`: most in the middle, not at all at its edge.
V2 OnBall(V2 p, float look) {
    const float x = (p.x - 488.0f) / 156.0f, y = (p.y - kEye.y) / 142.0f;
    return { p.x + look * std::max(1.0f - x * x - y * y, 0.0f), p.y };
}
// The fire on the rim: it catches at one point and runs both ways round until it meets itself. 0 to 1 for an angle.
struct Ring {
    float run = 0, all = 0;                            // how far round it has come (0 to 1), and how strong it burns
    float at(float a) const {
        float d = std::fabs(a - kCatchAt);
        d = d > kPi ? 2.0f * kPi - d : d;
        const float front = run * (kPi + 0.5f);
        return all * sm(front, front - 0.45f, d);
    }
};
// An empty mesh of nx by ny cells: its corners are written next, row by row.
void Cells(const Pen& p, int nx, int ny) {
    p.dl->PrimReserve(nx * ny * 6, (nx + 1) * (ny + 1));
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
        const unsigned q = base + j * (nx + 1) + i, d = q + nx + 1;
        for (unsigned k : { q, q + 1, d + 1, q, d + 1, d }) p.dl->PrimWriteIdx((ImDrawIdx)k);
    }
}
// One half of the rim's fire. Its tongues lick outward and are never still.
void Rim(const Pen& p, bool upper, const Ring& ring, float t, float tall, float alpha) {
    constexpr int kN = 80, kM = 5;
    alpha *= p.show;
    if (alpha * ring.all <= 0.003f) return;
    const float* m = kPart[upper ? pRimUp : pRimLow];
    V2 v[kN + 1];
    for (int i = 0; i <= kN; ++i) v[i] = Along(upper ? kUpper : kLower, kRimN, (float)i / kN);
    Cells(p, kN, kM);
    for (int j = 0; j <= kM; ++j) for (int i = 0; i <= kN; ++i) {
        const V2 a = v[std::max(i - 2, 0)], z = v[std::min(i + 2, kN)];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / kN, f = (float)j / kM;      // f: from inside the eye to the tongues' tips
        const float lit = ring.at(std::atan2(v[i].y - kEye.y, v[i].x - kEye.x));
        const float out = -38.0f * (1.0f - std::min(f / 0.3167f, 1.0f)) + 82.0f * std::max(f - 0.3167f, 0.0f) / 0.6833f * tall * mix(0.35f, 1.0f, lit) * (1.0f + 0.22f * std::sin(t * 9.0f + k * 21.0f) + 0.16f * std::sin(t * 14.3f - k * 37.0f));
        const float side = 9.0f * f * f * std::sin(t * 7.0f - f * 3.0f + k * 26.0f), s = upper ? 1.0f : -1.0f, h = 0.70f + 0.30f * lit;
        const V2 q{ v[i].x + s * dy / d * out + dx / d * side, v[i].y - s * dx / d * out + dy / d * side };
        p.dl->PrimWriteVtx(p.at(q), { (m[0] + 0.5f + (m[2] - 1.0f) * k) / kAtlasW, (m[1] + 0.5f + (m[3] - 1.0f) * (upper ? 1.0f - f : f)) / kAtlasH }, IM_COL32(Pen::byte(h), Pen::byte(h * 0.95f), Pen::byte(h * 0.9f), Pen::byte(alpha * lit)));
    }
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kFlare, after = std::max(hit, 0.0f), meet = t - kMeet;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.26f, t) * (1.0f - sm(0.84f, 1.0f, out)), die = sm(0.0f, 0.50f, out);
    const float burst = sm(-0.04f, 0.05f, hit) * std::exp(-after * 2.4f), flash = sm(-0.02f, 0.03f, hit) * std::exp(-after * 6.0f), whole = sm(-0.05f, 0.05f, meet) * std::exp(-std::max(meet, 0.0f) * 5.0f);
    const float hush = sm(kTurn - 0.05f, kFlare - 0.10f, t) * (1.0f - sm(-0.03f, 0.03f, hit));                          // the fire holds its breath while the ball turns

    Ring ring;
    ring.run = std::pow(cl((t - kCatch) / (kMeet - kCatch)), 1.35f);
    ring.all = sm(kCatch - 0.03f, kCatch + 0.10f, t) * (1.0f - 0.22f * hush) * (1.0f - die);
    const float front = ring.run * (kPi + 0.5f) - 0.30f;                                                                // where the fire has got to, either way
    // The ball turns with some weight: slowly off, fast, a little too far, and stands.
    const float go = cl((t - kTurn) / (kFlare - kTurn - 0.05f)), turned = go * go * go * (go * (6.0f * go - 15.0f) + 10.0f), over = sm(0.72f, 0.92f, go) * (1.0f - sm(0.92f, 1.0f, go));
    const float look = mix(74.0f, -10.0f, turned) - 7.0f * over + 1.6f * std::sin(t * 1.7f) * (1.0f - go);
    const float slit = mix(1.18f, 0.60f + 0.04f * std::sin(t * 5.0f) - 0.10f * std::exp(-after * 8.0f), sm(-0.07f, 0.02f, hit)) + 0.10f * std::sin(kPi * go) + 0.10f * sm(0.2f, 0.9f, hit);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.60f, 0.68f, sm(0.0f, 0.60f, t)) + 0.12f * sm(kCatch, kMeet, t) + 0.03f * whole - 0.05f * hush + 0.42f * sm(-0.05f, 0.06f, hit) + 0.07f * flash + 0.05f * sm(0.0f, 0.95f, hit) - 0.20f * sm(0.0f, 1.0f, out);
    p.midx = kEye.x; p.midy = kEye.y + 6.0f;
    const float s = 9.0f * flash + 2.5f * whole;
    p.ox = bx + s * std::sin(t * 83.0f) * p.u; p.oy = ds.y * 0.475f + s * std::sin(t * 97.0f + 1.0f) * p.u;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float wide = p.u * p.size, left = kEye.x - bx / wide, right = kEye.x + (ds.x - bx) / wide, ground = p.below(), top = p.above(), far_ = 1.0f / p.size;      // far_: what keeps its own distance
    const float round_ = sm(0.0f, 1.0f, ring.run) * ring.all, heat = 0.40f * round_ + 0.16f * whole + (0.44f * sm(-0.03f, 0.05f, hit) + 0.20f * burst) * (1.0f - die);

    // ---- the smoke of the painting round it: black at first, lit from inside once it burns
    const float air = (0.30f + 0.58f * heat) * (1.0f - 0.8f * sm(0.3f, 0.9f, out));
    Air(p, pRound, kEye, 900 * far_, 640 * far_, { 0.30f, 0.05f, 0.03f }, 0.80f * cl(heat * 1.3f));
    Air(p, pRound, kEye, 420 * far_, 330 * far_, { 0.09f, 0.11f, 0.15f }, 0.55f * sm(0.05f, 0.5f, t) * (1.0f - cl(heat * 1.6f)) * (1.0f - out));      // a cold breath of light behind the stone
    Air(p, pSmoke2, { kEye.x - 520 * far_, kEye.y - 230 * far_ }, 560 * far_, 470 * far_, mix(kSoot, { 0.62f, 0.58f, 0.62f }, heat), air, 0.10f * t);
    Air(p, pSmoke3, { kEye.x + 560 * far_, kEye.y - 190 * far_ }, 470 * far_, 560 * far_, mix(kSoot, { 0.62f, 0.58f, 0.62f }, heat), air, -0.09f * t);
    Air(p, pSmoke4, { kEye.x - 420 * far_, kEye.y + 330 * far_ }, 640 * far_, 420 * far_, mix(kSoot, { 0.9f, 0.7f, 0.66f }, heat), air, 0.07f * t + 0.3f);
    Air(p, pSmoke4, { kEye.x + 460 * far_, kEye.y + 350 * far_ }, 640 * far_, 420 * far_, mix(kSoot, { 0.9f, 0.7f, 0.66f }, heat), air, -0.08f * t, -1.0f);
    {
        const float w = 1.0f + 0.20f * sm(0.0f, 1.0f, hit) + 0.10f * burst, e = 0.78f * sm(0.30f, 0.80f, heat);
        Air(p, pBlaze0, { kEye.x + 500 * far_ * w, kEye.y + 330 * far_ * w }, 440 * far_, 300 * far_, kWhite, e, 0.05f * std::sin(t * 1.3f));
        Air(p, pBlaze1, { kEye.x - 480 * far_ * w, kEye.y + 340 * far_ * w }, 460 * far_, 330 * far_, kWhite, e, 0.06f * std::sin(t * 1.1f + 1.0f));
        Air(p, pBlaze2, { kEye.x + 470 * far_ * w, kEye.y - 350 * far_ * w }, 400 * far_, 260 * far_, kWhite, 0.8f * e, 0.05f * std::sin(t * 1.2f + 2.0f));
        Air(p, pBlaze2, { kEye.x - 500 * far_ * w, kEye.y - 330 * far_ * w }, 380 * far_, 250 * far_, kWhite, 0.6f * e, -0.05f * std::sin(t * 1.4f), -1.0f);
    }
    Haze(p, 5, 8, t * 0.9f, left, right, top + 60 * far_, kEye.y + 60 * far_, 620 * far_, 170 * far_, 2.6f, kSoot, kEmber, 0.55f * (0.45f + 0.55f * heat) * (1.0f - 0.7f * out), 150.0f * far_ * burst, true);
    if (hit > -0.03f) p.sprite(pRays, kEye, 900, 900, 0.10f * t, kFire, 0.42f * flash);
    p.sprite(pRound, kEye, 420, 330, 0, kRed, 0.50f * cl(heat));

    // ---- the corona: low and close while only the ring burns, thrown out with the flare; it burns outward all the time
    const float flare = sm(-0.03f, 0.05f, hit);
    const auto corona = [&](float grow, float phase, float alpha) {
        p.part(pFire, 26, 22, kWhite, alpha, [&](V2& v, float& a, Tint& c) {
            const float x = v.x - kEye.x, y = v.y - kEye.y, d = std::hypot(x / 153.0f, y / 139.0f), far = cl((d - 1.0f) / 1.5f), an = std::atan2(y, x);
            const float lick = far * (0.10f * std::sin(an * 5.0f + phase - t * 7.0f) + 0.07f * std::sin(an * 9.0f - t * 11.0f + phase * 2.0f)), g = 1.0f + (grow - 0.40f * (1.0f - flare) - 0.12f * hush) * far + lick, turn = far * (0.07f * std::sin(t * 3.1f - d * 3.4f + phase) + 0.05f * std::sin(t * 5.3f + an * 4.0f));
            const V2 o = Turn({ x * g, y * g }, { 0, 0 }, turn);
            v = { kEye.x + o.x, kEye.y + o.y };
            a = p.inside(v, true) * ring.at(an) * mix(1.0f - 0.75f * far, 1.0f, flare);
            const float h = 0.80f + 0.20f * std::sin(t * 13.0f + an * 6.0f);
            c = { h, h * 0.95f, h * 0.9f };
        });
    };
    const float burn = 0.62f + 0.38f * flare - 0.15f * hush;
    for (int i = 0; i < 3; ++i) { const float ph = t / 0.62f + i / 3.0f, f = ph - std::floor(ph); corona(0.10f + (0.42f + 0.5f * burst) * f, i * 2.1f + std::floor(ph), 0.55f * burn * std::pow(std::sin(kPi * f), 1.2f)); }
    corona(0.03f * std::sin(t * 8.0f) + 0.40f * flash, 0.0f, burn);

    // ---- the ball. Unlit it is stone; where the ring burns beside it, its red comes up, from the rim inward
    const auto light = [&](V2 at) {
        const float x = (at.x - kEye.x) / 153.0f, y = (at.y - kEye.y) / 139.0f, d = std::min(std::hypot(x, y), 1.0f), a = std::atan2(y, x);
        const float near_ = 0.5f * ring.at(a) + 0.25f * (ring.at(a > kPi - 0.4f ? a + 0.4f - 2 * kPi : a + 0.4f) + ring.at(a < 0.4f - kPi ? a - 0.4f + 2 * kPi : a - 0.4f));
        return mix(round_ * round_, near_, sm(0.15f, 0.95f, d));
    };
    const float cold = 0.20f + 0.30f * sm(0.05f, 0.40f, t);
    p.part(pStone, 22, 20, kWhite, 1.0f - 0.85f * sm(0.62f, 0.95f, out), [&](V2& v, float&, Tint& c) {
        const float x = (v.x - kEye.x) / 153.0f, y = (v.y - kEye.y) / 139.0f, up = cl(0.72f - 0.34f * x - 0.46f * y), k = cold * (0.45f + 0.95f * up) * (1.0f - 0.7f * out);      // cold light from above, a dark underside: a round thing
        v = OnBall(v, look); c = { k * 0.92f, k, k * 1.12f };
    });
    p.part(pBall, 24, 22, kWhite, 1.0f, [&](V2& v, float& a, Tint& c) {
        const float l = light(v), glow = 0.60f + 0.16f * round_ + 0.10f * whole - 0.10f * hush + 0.26f * sm(-0.03f, 0.05f, hit), d = std::fabs(v.x - kSlit.x) / 170.0f, k = glow * (1.10f - 0.30f * d * d);
        v = OnBall(v, look); a = l; c = { k, k * 0.94f, k * 0.94f };
    });
    const V2 eye = OnBall(kSlit, look);
    {
        const float ember = 0.34f * sm(0.35f, 0.55f, out) + 0.10f * sm(0.10f, 0.40f, t), lit = std::max(round_, 0.0f), narrow = 1.0f - 0.45f * cl((eye.x - 540.0f) / 60.0f);
        p.sprite(pRound, eye, 90, 118, 0, { 1.0f, 0.20f, 0.16f }, (0.10f + 0.26f * sm(-0.02f, 0.06f, hit)) * lit + ember * (1.0f - lit));
        p.sprite(pRound, eye, 46 * slit * narrow, 130, 0, { 0.24f, 0.0f, 0.01f }, 0.72f * lit);                             // the shade the slit lies in
        p.part(pPupil, 6, 18, kWhite, 1.0f - sm(0.86f, 1.0f, out), [&](V2& v, float&, Tint&) {
            v.x = kSlit.x + (v.x - kSlit.x) * slit * narrow;
            v = OnBall(v, look);
        });
        // the slit's own glow, along both its sides: the last thing seen
        const float last = sm(0.25f, 0.50f, out) * (1.0f - sm(0.72f, 0.97f, out)) + 0.30f * flash;
        for (int i = 0; i < 2; ++i) p.sprite(pRound, { eye.x + (i ? 13.0f : -13.0f) * slit, eye.y }, 11, 104, 0.02f, kFire, 0.70f * last);
    }

    // ---- the ring of fire
    Rim(p, true, ring, t, 0.52f + 0.30f * whole + 0.60f * burst - 0.18f * hush + 0.12f * flare, 1.0f);
    Rim(p, false, ring, t + 3.0f, 0.52f + 0.30f * whole + 0.60f * burst - 0.18f * hush + 0.12f * flare, 1.0f);
    if (t > kCatch - 0.05f && t < kMeet + 0.12f) for (int side = 0; side < 2; ++side) {                                   // the two heads of the running fire
        const float a = kCatchAt + (side ? 1.0f : -1.0f) * std::min(std::max(front, 0.0f), kPi), e = sm(kCatch - 0.05f, kCatch + 0.02f, t) * (1.0f - sm(kMeet, kMeet + 0.12f, t));
        const V2 o{ kEye.x + 156.0f * std::cos(a), kEye.y + 141.0f * std::sin(a) };
        p.sprite(pRound, o, 74, 52, a + 1.57f, kFire, 0.50f * e);
        p.sprite(pRound, o, 26, 15, a + 1.57f, kHot, 0.90f * e);
        for (int i = 0; i < 16; ++i) {
            const float life = 0.22f + 0.2f * rnd(41, i), ph = t / life + rnd(42, i + 20 * side), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i + 500 * side;
            const float b = a - (side ? 1.0f : -1.0f) * 0.55f * f, r = 1.0f + (0.10f + 0.55f * rnd(43, n)) * f;
            p.sprite(pRound, { kEye.x + 156.0f * r * std::cos(b), kEye.y + 141.0f * r * std::sin(b) - 24.0f * f }, 4.0f + 4.0f * rnd(44, n), 3.0f, b + 1.57f, i % 3 ? kFire : kHot, 0.9f * e * (1.0f - f));
        }
    }
    // ---- sparks: a few that rise, and those the flare throws
    for (int i = 0; i < 44; ++i) {
        const float life = 0.9f + 0.7f * rnd(21, i), ph = t / life + rnd(22, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 53 + i;
        const float a = rnd(23, n) * 2 * kPi - kPi, r = 1.05f + (0.3f + (0.4f + 1.4f * flare) * rnd(24, n)) * f;
        const V2 o{ kEye.x + std::cos(a) * r * 160.0f + 14.0f * std::sin(t * 4.0f + n), kEye.y + std::sin(a) * r * 145.0f - 120.0f * f * f };
        p.sprite(pRound, o, 2.4f + 2.6f * rnd(25, n), 2.4f + 2.0f * rnd(26, n), 0, i % 4 ? kFire : kHot, 0.85f * ring.at(a) * std::sin(kPi * std::sqrt(f)) * p.inside(o, true));
    }
    if (hit > 0.0f && hit < 0.8f) for (int i = 0; i < 46; ++i) {
        const float a = rnd(31, i) * 2 * kPi, far = (260.0f + 560.0f * rnd(32, i)) * (1.0f - std::exp(-after * 5.0f)), e = 1.0f - sm(0.25f + 0.3f * rnd(33, i), 0.8f, hit);
        const V2 o{ kEye.x + std::cos(a) * (150.0f + far), kEye.y + std::sin(a) * (135.0f + far * 0.8f) + 90.0f * after * after };
        p.sprite(pRound, o, 6.0f + 26.0f * std::exp(-after * 7.0f), 4.0f, a, i % 3 ? kFire : kHot, 0.9f * e * p.inside(o, true));
    }
    p.sprite(pRound, kEye, 760, 600, 0, kFire, 0.22f * flash * flash);

    // ---- smoke in front, low: thrown aside by the flare, and over the seal at the end
    Haze(p, 31, 8, t, left, right, kEye.y + 290 * far_, ground + 20 * far_, 560 * far_, 130 * far_, 2.6f, mix(kSoot, kEmber, 0.4f * heat), mix(kSoot, kEmber, heat), 0.80f * sm(0.0f, 0.25f, t) * (1.0f - 0.7f * out), 240.0f * far_ * burst);
    Haze(p, 47, 6, t * 1.2f, kEye.x - 520 * far_, kEye.x + 520 * far_, kEye.y - 170 * far_, kEye.y + 190 * far_, 430 * far_, 110 * far_, 1.5f, kSoot, { 0.05f, 0.04f, 0.045f }, 0.42f * std::max(1.0f - sm(0.25f, 0.55f, t), sm(0.2f, 0.7f, out)), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::divineeye
