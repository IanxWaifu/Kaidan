// ui/signature_ledger.cpp: Ledger of Perdigrim. A grimoire hangs asleep in the dark, bound over and over with chains.
// Something in it stirs: it strains against them, once, twice, its boards parting by a hand and pulled shut again. At the
// third pull the chains burst, the book flies open and green mist breaks out of it, and its eyes are open. The pen that is a skeleton comes down over our shoulder, poises, and drives its nib
// into the cover: light roars out of eyes, teeth and pages. Then it draws all of it back in, the eyes last.
#include "signature_ledger.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::ledger {
namespace {
using namespace pen;
#include "ledger_parts.inc"

constexpr float kTug[3] = { 0.34f, 0.60f, 0.88f };     // it wrenches at the chains
constexpr float kBreak = 0.93f;
constexpr float kPen = 1.14f;                          // the pen comes past us
constexpr float kStab = 1.88f;
constexpr float kLeave = 2.74f;
constexpr V2 kMid{ 840, 1190 }, kNib{ 1289, 1136 }, kEyes[2] = { { 736, 824 }, { 979, 764 } }, kMouth{ 900, 1220 };
constexpr float kPenTurn = deg(-63.8f);
constexpr Tint kWhite{ 1, 1, 1 }, kCyan{ 0.16f, 0.78f, 1.0f }, kHot{ 0.84f, 0.98f, 1.0f }, kTeal{ 0.05f, 0.62f, 0.52f }, kDeep{ 0.03f, 0.13f, 0.30f }, kViolet{ 0.22f, 0.12f, 0.46f }, kVoid{ 0.006f, 0.010f, 0.026f };

struct Pose { V2 off{}; float turn = 0, big = 1; };
V2 Book(V2 p, const Pose& q) {
    p = { kMid.x + (p.x - kMid.x) * q.big, kMid.y + (p.y - kMid.y) * q.big };
    p = Turn(p, kMid, q.turn);
    return { p.x + q.off.x, p.y + q.off.y };
}

// The lower leaves and the back board, as they are painted (shut = 0) or swung up on the spine until the book is shut (1).
V2 Under(V2 o, float shut) {
    constexpr V2 kHinge{ 626, 1989 };
    const V2 d{ o.x - kHinge.x, o.y - kHinge.y };
    const float far_ = std::hypot(d.x, d.y), a = -deg(25.0f) * shut * sm(0.0f, 170.0f, far_), l = 1.0f + 0.17f * shut * sm(60.0f, 700.0f, d.x);
    return { kHinge.x + (d.x * std::cos(a) - d.y * std::sin(a)) * l, kHinge.y + (d.x * std::sin(a) + d.y * std::cos(a)) * l };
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
        o.x += push * (o.x < 850.0f ? -1.0f : 1.0f);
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

// A chain along the n points of `v`: links turn by turn face on and on edge, each hanging in the next. `shake` rattles it.
template <class F>
void Chain(const Pen& p, const V2* v, int n, float size, float alpha, float shake, float t, int seed, F&& shade) {
    float len = 0.0f;
    V2 was = v[0];
    for (int i = 1; i <= 40; ++i) { const V2 at = Along(v, n, i / 40.0f); len += std::hypot(at.x - was.x, at.y - was.y); was = at; }
    const int links = std::clamp((int)(len / (64.0f * size) + 0.5f), 2, 90);
    for (int pass = 0; pass < 2; ++pass) for (int i = pass; i < links; i += 2) {                                          // those face on first, then those on edge that hold them
        const V2 a = Along(v, n, (float)i / links), b = Along(v, n, (float)(i + 1) / links);
        const float dx = b.x - a.x, dy = b.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), j = shake * std::sin(t * 90.0f + i * 1.7f + seed);
        const V2 o{ (a.x + b.x) * 0.5f - dy / d * j, (a.y + b.y) * 0.5f + dx / d * j };
        const float in = p.inside(o, true), ca = dx / d, sa = dy / d, long_ = d / 64.0f;
        if (in <= 0.0f) continue;
        p.part(pass ? pEdge : pLink, 1, 1, shade(o, pass ? 0.92f : 1.0f), alpha * in, [&](V2& w, float&, Tint&) { const float x = w.x * long_, y = w.y * size; w = { o.x + x * ca - y * sa, o.y + x * sa + y * ca }; });
    }
}
float Beat(float t) {                                  // the glow behind its teeth while it sleeps
    float v = 0.0f;
    for (const float at : { 0.12f, 0.34f, 0.60f, 0.88f }) if (t > at) v = std::max(v, sm(0.0f, 0.04f, t - at) * std::exp(-(t - at - 0.04f) * 6.0f));
    return v;
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float free_ = t - kBreak, hit = t - kStab, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.34f, 0.76f, out), live = 1.0f - black;
    const float burst = sm(-0.01f, 0.05f, free_), blow = free_ < 0.0f ? 0.0f : std::exp(-free_ * 5.0f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.4f), over = sm(-0.01f, 0.05f, hit);
    const float gather = sm(1.52f, 1.84f, t) * (1.0f - over), beat = Beat(t);
    float tug = 0.0f, side = 0.0f;
    for (int i = 0; i < 3; ++i) if (t > kTug[i]) { const float x = t - kTug[i], e = std::exp(-x * 11.0f) * (0.55f + 0.30f * i); tug += e * std::sin(std::min(x * 40.0f, kPi * 0.5f)); side += e * std::sin(x * 46.0f) * (i & 1 ? -1.0f : 1.0f); }
    tug *= 1.0f - burst; side *= 1.0f - burst;

    const float shut = free_ < 0.0f ? 1.0f - 0.34f * tug : std::exp(-free_ * 7.5f) * std::cos(free_ * 21.0f);        // how far the book is closed

    Pose q;
    const float hang = 1.0f - burst, live_ = std::sin(t * 1.9f), ring = hit > 0.0f ? std::exp(-after * 7.0f) * std::cos(after * 34.0f) : 0.0f;
    q.turn = deg(19.0f) * hang + deg(7.0f) * side - deg(9.0f) * std::sin(kPi * cl(free_ / 0.55f)) * burst + deg(1.8f) * live_ * burst + deg(4.5f) * gather + deg(3.2f) * ring - deg(7.0f) * sm(0.0f, 0.9f, out);
    q.off = { 26.0f * side + 7.0f * std::sin(t * 1.4f), 40.0f * hang - 62.0f * tug - 46.0f * blow * burst + 13.0f * std::sin(t * 2.2f) * burst - 24.0f * gather + 34.0f * ring + 60.0f * sm(0.0f, 1.0f, out) };
    q.big = 1.0f + 0.05f * tug;
    const float s = 9.0f * blow * blow + 18.0f * flash * flash + 5.0f * tug * tug + 2.5f * gather;
    q.off.x += s * std::sin(t * 83.0f); q.off.y += s * std::sin(t * 97.0f + 1.0f);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.310f, 0.335f, sm(0.0f, 0.85f, t)) + 0.025f * sm(-0.02f, 0.08f, free_) + 0.012f * blow - 0.022f * gather + 0.076f * sm(-0.04f, 0.05f, hit) + 0.016f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.045f * sm(0.0f, 0.9f, out);
    p.midx = 880.0f; p.midy = 1180.0f; p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = 880.0f - bx / (p.size * p.u), right = 880.0f + (ds.x - bx) / (p.size * p.u);
    const V2 eye[2] = { Book(kEyes[0], q), Book(kEyes[1], q) }, mouth = Book(kMouth, q);
    // the light in it
    const float pulse = 0.93f + 0.07f * std::sin(t * 27.0f), drawn = 1.0f - sm(0.05f, 0.58f, out), light = cl(0.62f * beat * hang + (0.60f + 0.30f * blow + 0.10f * gather + 0.40f * over) * burst) * pulse * drawn, stare = burst * (1.0f - sm(0.80f, 0.97f, out));

    // ---- behind it: cold light of the painting's window, teal smoke that goes by
    const float storm = (0.26f * sm(0.05f, 0.4f, t) + 0.20f * beat * hang + 0.42f * burst + 0.18f * blow + 0.32f * over) * (1.0f - 0.30f * gather) * live;
    Air(p, pRound, { 880, 1150 }, 2600, 1800, mix({ 0.03f, 0.09f, 0.24f }, { 0.04f, 0.22f, 0.36f }, over), 0.95f * cl(storm * 1.7f));
    Air(p, pRound, { 900, 1150 }, 1500, 1250, kCyan, (0.10f * beat * hang + 0.16f * burst + 0.26f * over + 0.10f * gather) * live);
    Haze(p, 5, 10, t * 0.8f, left + 300, right - 200, 1700, top + 100, 1050, 340, 3.2f, mix(kTeal, kDeep, 0.35f), mix(kViolet, kDeep, 0.4f), 0.72f * storm, 420.0f * blow + 520.0f * blast, true);
    if (hit > -0.01f) p.sprite(pRays, mouth, 2300, 2300, 0.12f * t, { 0.45f, 0.92f, 1.0f }, 0.50f * flash);

    const float seen = 0.16f + 0.26f * sm(0.05f, 0.35f, t) + 0.22f * tug + 0.32f * burst + 0.22f * blow - 0.14f * gather + 0.24f * over, him = 1.0f - sm(0.60f, 0.90f, out), wave = after * 4600.0f;
    const auto shade = [&](V2 at, float far) {
        const float dm = std::hypot(at.x - mouth.x, at.y - mouth.y), glow = 0.34f * light * std::exp(-dm / 520.0f) * far, run = hit > 0.0f ? std::exp(-std::pow((dm - wave) / 460.0f, 2.0f)) * std::exp(-hit * 1.8f) : 0.0f, k = seen * far * (1.0f - 0.5f * sm(0.1f, 0.6f, out));
        return Tint{ cl((k * 0.96f + 0.25f * glow + 0.26f * run) * live), cl((k * 1.00f + 0.85f * glow + 0.46f * run) * live), cl((k * 1.06f + 1.05f * glow + 0.54f * run) * live) };
    };
    const auto body = [&](int id, int nx, int ny, float alpha, auto&& move) { p.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float&, Tint& c) { o = move(o); c = shade(o, 1.0f); }); };

    // ---- green mist that seeps out between its pages: it wells from the two gaps, spills over the edges, sinks and spreads.
    // None of it while the book is shut; it bursts out with the chains and pours from then on. Half of it lies behind the book.
    const float seep = (0.82f + 0.90f * blow + 0.45f * blast + 0.20f * over) * burst * drawn;
    const auto leak = [&](int which) {
        if (seep <= 0.0f) return;
        for (int i = which; i < 44; i += 2) {
            const float life = 1.15f + 0.6f * rnd(40, i), ph = t / life + rnd(44, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 53 + i;
            const float k = rnd(41, n), g = rnd(42, n), z = rnd(43, n);
            const V2 gap = i % 3 ? V2{ mix(860.0f, 1560.0f, k), mix(1945.0f, 1680.0f, k) } : V2{ mix(700.0f, 1380.0f, k), mix(2035.0f, 2110.0f, k) };
            const V2 o0 = Book(gap, q);
            // a thread out of the gap first, over the edge, then it sinks, curls and widens
            const float reach = (150.0f + 520.0f * g + 420.0f * blast + 1100.0f * blow) * f * (0.30f + 0.9f * k), sink = 30.0f * f + (230.0f + 260.0f * z) * f * f, sway = 46.0f * f * std::sin(t * 2.1f + i * 1.9f + f * 5.0f);
            const V2 o{ o0.x + reach + sway, o0.y + sink };
            const float lean = std::atan2(30.0f + 2.0f * (230.0f + 260.0f * z) * f, (150.0f + 520.0f * g) * (0.30f + 0.9f * k)) + 0.35f * std::sin(t * 1.6f + i), r = mix(80.0f, 330.0f + 150.0f * z, std::sqrt(f)), wide = mix(0.16f, 0.44f, f);
            const float e = std::pow(std::sin(kPi * std::pow(f, 0.50f)), 1.2f) * p.inside(o, true);
            const Tint c = mix(Tint{ 0.30f, 1.00f, 0.78f }, Tint{ 0.02f, 0.38f, 0.30f }, sm(0.0f, 0.75f, f) * (0.55f + 0.45f * z));
            p.sprite(pMist0 + n % 3, o, r * 1.25f, r * wide, lean, c, mix(0.62f, 0.34f, f) * seep * e);
            if (i % 4 < 2) p.sprite(pSmoke0 + (n & 1), o, r * 0.62f, r * 0.50f, k * 6.3f + (g - 0.5f) * 1.6f * f, c, 0.20f * seep * e);
        }
        p.sprite(pRound, Book({ 1230, 1815 }, q), 390, 80, -0.36f + q.turn, { 0.20f, 1.0f, 0.76f }, 0.26f * seep);           // it glows in the gap
    };
    leak(0);
    const auto iron = [&](V2 at, float far) { const Tint c = shade(at, far); return Tint{ cl(c.r * 1.7f), cl(c.g * 1.7f), cl(c.b * 1.7f) }; };
    if (burst > 0.0f) {
        const float grow = sm(0.05f, 0.60f, free_), w = std::sin(t * 1.7f), u = std::cos(t * 1.4f), whip = 160.0f * std::exp(-std::max(free_, 0.0f) * 4.0f) * std::sin(free_ * 26.0f) + 70.0f * ring;
        const auto at = [&](V2 o, float x, float y) { const V2 b = Book(o, q); return V2{ b.x + x, b.y + y }; };
        const V2 a[] = { at({ 70, 650 }, 0, 0), at({ 210, 330 }, -30 * w, whip), at({ 430, 205 }, 20 * u, 30 * w + whip), at({ 620, 270 }, 26 * w, 20 * u), at({ 735, 440 }, 0, 0) };
        const V2 b[] = { at({ 285, 1390 }, 0, 0), at({ 130, 1690 }, -40 * u, 20 * w), at({ 160, 1960 }, -30 * u - whip, 34 * w), at({ 330, 2130 }, 24 * w, 30 * u + whip), at({ 520, 2085 }, 0, 0) };
        Chain(p, a, 5, 1.05f, him * grow, 0, t, 1, [&](V2 o, float f) { return iron(o, 1.05f * f); });
        Chain(p, b, 5, 1.05f, him * grow, 0, t, 2, [&](V2 o, float f) { return iron(o, 1.05f * f); });
    }

    // ---- the book: asleep, and over it its face with the light in it
    p.part(pUnder, 16, 9, kWhite, him, [&](V2& o, float&, Tint& c) { const float g = cl(shut) * sm(1000.0f, 1250.0f, o.x); o = Book(Under(o, shut), q); c = shade(o, 1.0f - 0.35f * cl(shut)); c.g *= 1.0f - 0.55f * g; c.b *= 1.0f - 0.42f * g; });
    leak(1);
    body(pRibbon, 6, 9, 1.0f, [&](V2 o) { const V2 hung = Under({ 950, 2140 }, shut); o.x += hung.x - 950.0f; o.y += hung.y - 2140.0f; const float d = sm(2110.0f, 2360.0f, o.y); o.x += d * (26.0f * std::sin(t * 3.1f - d * 2.4f) - 260.0f * q.turn); o.y -= d * 26.0f * std::sin(t * 2.3f); return Book(o, q); });
    body(pBook, 6, 8, 1.0f, [&](V2 o) { return Book(o, q); });
    p.part(pLit, 5, 9, { cl(0.35f + 0.65f * light), cl(0.45f + 0.55f * light), cl(0.5f + 0.5f * light) }, cl(light * 1.15f) * him, [&](V2& o, float& a, Tint&) { a = mix(sm(960.0f, 1130.0f, o.y), 1.0f, burst); o = Book(o, q); });   // asleep, only its throat glows
    if (light > 0.01f) p.sprite(pRound, mouth, 430 + 160 * over, 520 + 180 * over, 0.35f, kCyan, 0.34f * light * live);
    for (int i = 0; i < 2; ++i) {
        const float n = i ? 0.84f : 1.0f, e = stare * (0.75f + 0.25f * pulse) * (0.80f + 0.40f * flash + 0.2f * gather);
        p.sprite(pRound, eye[i], 250 * n, 230 * n, 0, kCyan, 0.55f * e); p.sprite(pRound, eye[i], 96 * n, 100 * n, 0, kHot, 0.95f * e);
    }

    // ---- the chains that bind it, taut from the dark, and how they burst
    // Two run out into the dark, two lie round the book itself and hold it shut
    static constexpr struct { V2 from, over, to; float late, size; bool round; } kBind[] = {
        { { 165, 1030 }, { 760, 850 }, { 1190, 712 }, 0.03f, 1.75f, true }, { { 385, 1600 }, { 1010, 1385 }, { 1440, 1240 }, 0.04f, 1.75f, true },
        { { -900, 260 }, { 800, 1080 }, { 2560, 1930 }, 0.0f, 2.05f, false }, { { 2560, 160 }, { 900, 1180 }, { -860, 2260 }, 0.02f, 2.05f, false } };
    const float hot = free_ < 0.0f ? cl(1.1f * tug * sm(0.55f, 0.95f, t)) : 1.0f;
    for (int i = 0; i < (int)std::size(kBind); ++i) {
        const auto& c = kBind[i];
        const float x = free_ - c.late * 0.5f, gone = sm(0.02f, 0.30f, x), fly = x > 0.0f ? x : 0.0f;
        if (gone >= 1.0f) continue;
        const V2 o = Book(c.over, q);
        const auto dark = [&](int half, float w) {                                                                         // its shadow on the book, then the chain
            const V2 way = half ? c.to : c.from, end = c.round ? Book(way, q) : V2{ kMid.x + (way.x - kMid.x) * 1.9f, kMid.y + (way.y - kMid.y) * 1.9f };
            const float dx = end.x - o.x, dy = end.y - o.y, d = std::hypot(dx, dy), nx = -dy / d, ny = dx / d, lash = (half ? 1.0f : -1.0f) * 460.0f * std::sin(std::min(fly * 11.0f, 3.0f)), rip = 5200.0f * fly * fly + 1100.0f * fly;
            V2 v[6];
            for (int j = 0; j < 6; ++j) { const float k = j / 5.0f, back = (1.0f - k) * (1.0f - k), sag = c.round ? -26.0f * tug * (1.0f - k) : 46.0f * std::sin(kPi * k) * (1.0f - tug); v[j] = { o.x + dx * k + dx / d * rip * (c.round ? 1.0f : 1.0f - k) + nx * lash * back + nx * 9.0f * side * std::sin(kPi * k) + w * 0.6f, o.y + dy * k + dy / d * rip * (c.round ? 1.0f : 1.0f - k) + ny * lash * back + sag + w }; }
            if (w > 0.0f) { Strip(p, pThread, v, 6, 0.75f * (1.0f - gone) * (1.0f - burst), [&](float k, float& wide, float& e) { wide = 190.0f * c.size * 0.62f; e = c.round ? 1.0f : 1.0f - sm(700.0f, 900.0f, k * d); return Tint{ 0.0f, 0.004f, 0.012f }; }); return; }
            Chain(p, v, 6, c.size, 1.0f - gone, 2.0f + 15.0f * tug, t, i * 2 + half, [&](V2 at, float f) {
                const float m = std::hypot(at.x - o.x, at.y - o.y), near_ = std::exp(-std::hypot(at.x - 880.0f, at.y - 1150.0f) / 1300.0f), glow = hot * std::exp(-m / 300.0f), end_ = c.round ? 1.0f - 0.75f * sm(0.86f, 1.0f, m / d) : 1.0f, l = (0.30f + 0.62f * near_ + 0.30f * tug + 0.20f * beat) * f * end_;
                return Tint{ cl(l * 0.94f + 0.55f * glow), cl(l + 0.95f * glow), cl(l * 1.12f + 1.0f * glow) };
            });
        };
        for (int half = 0; half < 2; ++half) dark(half, 34.0f);
        for (int half = 0; half < 2; ++half) dark(half, 0.0f);
        if (hot > 0.02f && free_ < 0.10f) p.sprite(pRound, o, 300, 300, 0, kCyan, 0.40f * hot * (1.0f - sm(0.0f, 0.10f, free_)));
    }
    if (free_ > 0.0f && free_ < 0.9f) for (int i = 0; i < 26; ++i) {                                                      // single links, spinning away from it
        const float a = rnd(51, i) * 2 * kPi, v = 900.0f + 1500.0f * rnd(52, i), x = free_, r = 260.0f + v * (1.0f - std::exp(-x * 3.2f)), z = 0.95f + (0.6f + 1.8f * rnd(53, i)) * x, e = 1.0f - sm(0.45f, 0.85f, x), roll = std::cos(x * (9.0f + 12.0f * rnd(54, i)) + i);
        const V2 o{ mouth.x + std::cos(a) * r, mouth.y + std::sin(a) * r * 0.8f + 700.0f * x * x };
        const float turn = x * (rnd(55, i) - 0.5f) * 26.0f + i, ca = std::cos(turn), sa = std::sin(turn);
        const Tint c = iron(o, 0.65f + 0.35f * std::fabs(roll));
        p.part(pLink, 1, 1, c, e * p.inside(o, true), [&](V2& w, float&, Tint&) { const float X = w.x * z * 1.2f, Y = w.y * z * 1.2f * mix(0.34f, 1.0f, std::fabs(roll)); w = { o.x + X * ca - Y * sa, o.y + X * sa + Y * ca }; });
    }

    // ---- the pen. It comes from behind our shoulder, large, turns in the air, waits, and strikes
    if (t > kPen) {
        const float x = t - kPen, come = 1.0f - std::pow(1.0f - cl(x / 0.46f), 2.6f), wait = sm(0.40f, 0.62f, x), stab = sm(-0.055f, 0.0f, hit), back = sm(1.70f, 1.84f, t) * (1.0f - stab);
        const V2 nib = Book(kNib, q), poise{ nib.x + 250.0f + 14.0f * std::sin(t * 3.0f), nib.y - 330.0f + 18.0f * std::sin(t * 2.3f) };
        const V2 from{ right + 900.0f, ground + 900.0f };
        V2 o{ mix(from.x, poise.x, come) + 300.0f * std::sin(kPi * come), mix(from.y, poise.y, come) - 260.0f * std::sin(kPi * come) };
        o.x += 130.0f * back; o.y -= 200.0f * back;
        o = { mix(o.x, nib.x, stab), mix(o.y, nib.y, stab) };
        const float size = mix(4.2f, 1.0f, come) * (1.0f + 0.08f * back) + 0.02f * ring, turn = kPenTurn + deg(118.0f) * (1.0f - come) + deg(5.0f) * std::sin(t * 2.6f) * wait * (1.0f - stab) - deg(16.0f) * back + deg(3.0f) * ring * 1.4f + (q.turn - deg(1.8f) * live_) * stab - deg(20.0f) * sm(0.05f, 0.7f, out);
        const float ca = std::cos(turn) * size, sa = std::sin(turn) * size, near_ = sm(2.6f, 1.1f, size);
        if (stab > 0.0f && hit < 0.03f) for (int i = 1; i < 4; ++i) p.part(pPen, 1, 1, { 0.30f, 0.62f, 0.72f }, 0.20f * him, [&](V2& v, float&, Tint&) { const float lag = 60.0f * i; v = { o.x + lag * 0.44f + v.x * ca - v.y * sa, o.y - lag * 0.9f + v.x * sa + v.y * ca }; });
        const auto pen_ = [&](V2 v) { return V2{ o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; };
        p.part(pPen, 8, 2, kWhite, him * sm(0.0f, 0.06f, x), [&](V2& v, float&, Tint& c) { v = pen_(v); c = mix(Tint{ 0.24f, 0.30f, 0.40f }, shade(v, 1.0f), near_); });
        // its one eye, and the glow at the nib
        const V2 e = pen_({ 934.0f, -23.0f });
        p.sprite(pRound, e, 46 * size, 46 * size, 0, kCyan, 0.8f * near_ * stare); p.sprite(pRound, e, 15 * size, 15 * size, 0, kHot, 0.95f * near_ * stare);
        const float ink = (0.55f * gather + 0.9f * over) * drawn;
        p.sprite(pRound, o, 190 + 160 * flash, 190 + 160 * flash, 0, kCyan, 0.75f * ink); p.sprite(pRound, o, 56, 56, 0, kHot, 0.9f * ink);
        // the chain that holds it to the book
        if (come >= 1.0f || x > 0.40f) {
            const V2 r0 = pen_({ 560.0f, 40.0f }), r1 = Book({ 1450, 1270 }, q);
            const float w = std::sin(t * 1.8f), swing = 90.0f * back + 60.0f * ring;
            const V2 d[] = { r0, { r0.x + 170.0f + 20.0f * w, r0.y + 160.0f + swing }, { mix(r0.x, r1.x, 0.45f) + 230.0f + 26.0f * w, mix(r0.y, r1.y, 0.62f) + 40.0f }, { r1.x + 120.0f, r1.y - 60.0f + 14.0f * w }, r1 };
            Chain(p, d, 5, 1.10f, him * sm(0.38f, 0.60f, x), 0, t, 5, [&](V2 at, float f) { return iron(at, 0.95f * f); });
        }
    }

    // ---- all light is dragged to the nib, and the blow
    if (gather > 0.01f) for (int i = 0; i < 40; ++i) {
        const float life = 0.36f + 0.2f * rnd(7, i), ph = (t + rnd(8, i)) / life, f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const float a = rnd(9, n) * 2 * kPi + 1.6f * f, r = mix(560.0f + 560.0f * rnd(10, n), 30.0f, f * f), len = (24.0f + 50.0f * f) * (0.6f + 0.7f * rnd(11, n));
        const V2 c = Book(kNib, q), o{ c.x + 210.0f + std::cos(a) * r, c.y - 300.0f + std::sin(a) * r };
        p.sprite(pRound, o, len, 11.0f + 8.0f * rnd(12, n), a + 0.40f, i % 3 ? kCyan : kHot, 0.8f * gather * sm(0.0f, 0.25f, f) * p.inside(o, true));
    }
    if (hit > -0.02f) {
        const V2 o = Book(kNib, q);
        p.sprite(pRound, o, 1700, 1500, 0, { 0.40f, 0.86f, 1.0f }, 0.62f * flash * flash * live); p.sprite(pRound, o, 560, 560, 0, kHot, 0.85f * flash * flash * live);
        for (int i = 0; i < 26; ++i) {
            const float a = -1.25f + 2.7f * (rnd(61, i) - 0.5f), v = 500.0f + 1300.0f * rnd(62, i), x = after, r = v * (1.0f - std::exp(-x * 3.4f)), e = (1.0f - sm(0.25f, 0.85f, x)) * live;
            const V2 k{ o.x + std::cos(a) * r, o.y + std::sin(a) * r + 620.0f * x * x };
            p.sprite(pRound, k, 34.0f * (0.5f + rnd(63, i)), 9.0f, a, i % 2 ? kHot : kCyan, 0.85f * e * p.inside(k, true));
        }
    }

    // ---- mist on the ground, thrown aside by burst and blow, over all of it at the end
    const float lit = 0.32f + 0.42f * burst + 0.26f * over;
    Haze(p, 31, 9, t, left, right, ground + 30, ground - 330, 900, 210, 2.8f, { 0.05f * lit, 0.36f * lit, 0.50f * lit }, { 0.18f * lit, 0.14f * lit, 0.46f * lit }, 0.80f * sm(0.0f, 0.3f, t) * live, 340.0f * blow + 420.0f * blast);
    const float close = sm(0.10f, 0.62f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 900, 380, 1.6f, { 0.03f, 0.07f, 0.16f }, { 0.07f, 0.04f, 0.17f }, 0.70f * close * (1.0f - 0.6f * black), 0.0f, true);

    // ---- torn links go by, close before us
    if (free_ > 0.02f && free_ < 0.72f) {
        Pen n = p;
        n.size = 1.0f; n.midx = n.midy = 0.0f; n.ox = bx; n.oy = ds.y * 0.5f; n.show = vis;
        static constexpr struct { float a, v, late, size, spin; } kNear[] = { { 2.62f, 2500, 0.00f, 3.6f, 6.0f }, { 0.30f, 2700, 0.03f, 4.0f, -7.0f }, { -0.85f, 2300, 0.07f, 2.9f, -5.0f } };
        for (int i = 0; i < (int)std::size(kNear); ++i) {
            const auto& c = kNear[i];
            const float x = free_ - c.late;
            if (x <= 0.0f) continue;
            const V2 o{ std::cos(c.a) * c.v * x, std::sin(c.a) * c.v * 0.72f * x + 500.0f * x * x };
            const float z = c.size * (0.25f + 2.4f * x), turn = c.a + c.spin * x, roll = std::cos(x * 13.0f + i * 1.3f), e = sm(0.0f, 0.05f, x);
            for (int k = 0; k < 2; ++k) {                                                                                 // two that still hold each other
                const float at = turn + k * 0.9f, ca = std::cos(at), sa = std::sin(at), r = std::fabs(k ? std::sin(x * 13.0f + i * 1.3f) : roll);
                const V2 m{ o.x + k * 46.0f * z * std::cos(turn + 0.45f), o.y + k * 46.0f * z * std::sin(turn + 0.45f) };
                n.part(k ? pEdge : pLink, 1, 1, { 0.80f, 0.92f, 1.0f }, 0.97f * e, [&](V2& w, float&, Tint&) { const float X = w.x * z * 0.8f, Y = w.y * z * 0.8f * (k ? 1.0f : mix(0.45f, 1.0f, r)); w = { m.x + X * ca - Y * sa, m.y + X * sa + Y * ca }; });
            }
        }
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::ledger
