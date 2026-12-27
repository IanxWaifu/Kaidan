// ui/signature_vobingo.cpp: the bingo card with teeth.
//
// He swings in dark. The letters of BINGO jump out of the ones printed on him,
// one at a time, each with a small arc; they go out together, and then the
// whole word lights at once and every bolt strikes with it.
//
// All of him is pieces of one picture (vobingo_parts.inc), drawn as small
// meshes in his painting's own pixels and turned as one card in space. No
// shader of its own, so it costs next to nothing and looks the same on every
// renderer. Light is laid over what is behind it, not added.
#include "signature_vobingo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::vobingo {
namespace {
#include "vobingo_parts.inc"

constexpr float kPi = 3.14159265f;
constexpr float kLeave = 2.74f;
constexpr float kPop[5] = { 0.42f, 0.58f, 0.74f, 0.90f, 1.06f };       // a letter jumps out...
constexpr float kArc = 0.13f;                                          // ...and its arc strikes, this much later
constexpr float kDark = 1.44f, kFull = 1.74f;                          // the word goes out; the word and all the bolts together
constexpr float kMidX = 560.0f, kMidY = 705.0f;                        // what he turns about

struct V2 { float x, y; };
struct Tint { float r, g, b; };
constexpr Tint kWhite{ 1, 1, 1 }, kGold{ 1.0f, 0.745f, 0.235f };

float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }
float sq(float x) { return x * x; }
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

// How far outside him a point is, in his own pixels (below 0: over him).
float Outside(float x, float y) {
    static constexpr V2 k[] = { { 276, 413 }, { 943, 122 }, { 1012, 915 }, { 250, 1175 }, { 48, 1290 }, { 16, 1278 }, { 200, 850 } };
    constexpr int n = 7;
    float best = 1e9f;
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        const float ex = k[j].x - k[i].x, ey = k[j].y - k[i].y, wx = x - k[i].x, wy = y - k[i].y;
        const float h = cl((wx * ex + wy * ey) / (ex * ex + ey * ey));
        best = std::min(best, sq(wx - ex * h) + sq(wy - ey * h));
        if ((k[i].y > y) != (k[j].y > y) && x < ex * wy / ey + k[i].x) in = !in;
    }
    best = std::sqrt(best);
    return in ? -best : best;
}

// The card in space, and the pen that draws his pieces on it.
struct Pen {
    ImDrawList* dl;
    float ox, oy, u;                              // his middle on the screen, and pixels to one of a 1080-line duel
    float size, cr, sr, cy, sy, ct, st, show;

    ImVec2 at(float x, float y) const {
        x = (x - kMidX) * size; y = (y - kMidY) * size;
        const float a = x * cr - y * sr, b = x * sr + y * cr, k = 2300.0f / (2300.0f + a * sy + b * st);
        return { ox + a * cy * k * u, oy + b * ct * k * u };
    }
    // A rectangle of the picture (x, y, w, h in his pixels, inside `part`) as nx by ny cells.
    // move(x, y, a) shifts each corner and scales its alpha.
    template <class F>
    void piece(int part, float x, float y, float w, float h, int nx, int ny, Tint c, float alpha, F&& move) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        const float* p = kPart[part];
        const int r = (int)(cl(c.r) * 255.0f + 0.5f), g = (int)(cl(c.g) * 255.0f + 0.5f), b = (int)(cl(c.b) * 255.0f + 0.5f);
        dl->PrimReserve(nx * ny * 6, (nx + 1) * (ny + 1));
        const unsigned base = dl->_VtxCurrentIdx;
        for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
            const unsigned q = base + j * (nx + 1) + i, d = q + nx + 1;
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(d + 1));
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
        for (int j = 0; j <= ny; ++j) for (int i = 0; i <= nx; ++i) {
            float vx = x + w * i / nx, vy = y + h * j / ny, a = 1.0f;
            const ImVec2 uv((p[0] + (vx - p[4]) / p[6]) / kAtlasW, (p[1] + (vy - p[5]) / p[6]) / kAtlasH);
            move(vx, vy, a);
            dl->PrimWriteVtx(at(vx, vy), uv, IM_COL32(r, g, b, (int)(cl(a * alpha) * 255.0f + 0.5f)));
        }
    }
    template <class F>
    void part(int id, int nx, int ny, Tint c, float alpha, F&& move) const {
        const float* p = kPart[id];
        piece(id, p[4], p[5], p[2] * p[6], p[3] * p[6], nx, ny, c, alpha, move);
    }
    // One of the plain sprites (a soft round light, a star), laid round a point of his.
    void sprite(int id, float x, float y, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = kPart[id];
        const float ca = std::cos(turn), sa = std::sin(turn);
        piece(id, p[4], p[5], p[2], p[3], 1, 1, c, alpha, [&](float& vx, float& vy, float&) {
            const float a = ((vx - p[4]) / p[2] * 2 - 1) * rx, b = ((vy - p[5]) / p[3] * 2 - 1) * ry;
            vx = x + a * ca - b * sa; vy = y + a * sa + b * ca;
        });
    }
};

// The bolts: the part, and whose small arc it is (the letter, or -1). The I has the G's, moved over to it.
struct Bolt { int part, letter; float dx, dy; };
constexpr Bolt kBolts[] = {
    { pBoltL, 0, 0, 0 }, { pBoltT, 1, -318, 140 }, { pBoltTL, 2, 0, 0 }, { pBoltT, 3, 0, 0 }, { pBoltR, 4, 0, 0 },
    { pBoltBR, -1, 0, 0 }, { pBoltBL, -1, 0, 0 }, { pBoltSL, -1, 0, 0 }, { pBoltSR, -1, 0, 0 },
};
constexpr int kBoltCount = (int)(sizeof(kBolts) / sizeof(kBolts[0])), kOnlyArc = 1;
struct Strike { float v = 0, age = 0, size = 1; };     // how bright, how long since it left him, how far it reaches

Strike StrikeOf(int k, float t) {
    Strike s;
    const int tick = (int)(t * 60.0f + 0.01f);
    const int l = kBolts[k].letter;
    if (l >= 0) {
        const float u = t - kPop[l] - kArc;
        if (u >= 0.0f && u < 0.17f) s = { std::min(1.0f, 1.5f * std::exp(-sq(u / 0.11f))) * ((int)(u * 60.0f) % 5 != 3 ? 1.0f : 0.5f), u, 0.93f };
    }
    const float u = t - kFull;
    if (u >= 0.0f && k != kOnlyArc) {
        // It strikes again and again, never quite where the others do.
        float from = 0.0f;
        int i = 0;
        for (;; ++i) { const float next = from + 0.10f + 0.17f * rnd(k + 40, i); if (next > u) break; from = next; }
        const float a = i == 0 ? 1.0f : 0.72f + 0.28f * rnd(k + 80, i);
        float v = std::min(1.0f, 1.9f * std::exp(-(u - from) / (i == 0 ? 0.17f : 0.085f))) * a * (tick % 4 == 1 ? 0.75f : 1.0f);
        if (v < 0.26f) v = 0.0f;
        s = { std::max(s.v, v), u, i == 0 ? 1.0f : 1.0f + 0.13f * rnd(k + 120, i) };
    }
    s.v *= 1.0f - sm(kLeave - 0.06f, kLeave, t);
    return s;
}

// Where he looks: at each letter as it jumps, at us as they all light, and never still for long.
V2 Look(float t) {
    struct Key { float t, x, y; };
    static constexpr Key k[] = { { 0, 0, 2 }, { 0.36f, -5, 1 },
        { kPop[0], -6.5f, -3 }, { kPop[1], -4.5f, -4 }, { kPop[2], -1.5f, -4.5f }, { kPop[3], 2, -4.5f }, { kPop[4], 4.5f, -5 },
        { 1.26f, 0, 1.5f }, { 1.36f, -5, 0.5f }, { kDark + 0.05f, -4, -4 }, { kDark + 0.16f, 3.5f, -4 }, { kFull - 0.05f, 0, 0 },
        { kFull + 0.30f, -5, 1.5f }, { kFull + 0.42f, 3.5f, -1 }, { kFull + 0.56f, -2, 2 }, { kFull + 0.70f, 4, 1 }, { kFull + 0.86f, -4, 0 } };
    V2 p{ 0, 2 };
    for (size_t i = 1; i < sizeof(k) / sizeof(k[0]); ++i) {
        const float s = sm(k[i].t, k[i].t + 0.045f, t);
        p.x += (k[i].x - k[i - 1].x) * s; p.y += (k[i].y - k[i - 1].y) * s;
    }
    // A twitch every few frames on top.
    const float beat = 0.078f, b = t / beat;
    const int i = (int)b;
    auto twitch = [&](int n, int axis) { return rnd(n, 300 + axis * 9) < 0.25f ? 0.0f : (rnd(n, 310 + axis * 9) * 2 - 1) * (axis ? 1.7f : 2.6f); };
    const float s = sm(0.0f, 0.33f, b - i) * sm(0.30f, 0.42f, t);
    p.x += twitch(i - 1, 0) * (1 - s) + twitch(i, 0) * s;
    p.y += twitch(i - 1, 1) * (1 - s) + twitch(i, 1) * s;
    return { std::clamp(p.x, -8.0f, 6.5f), std::clamp(p.y, -6.0f, 5.0f) };
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float by) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    by = std::min(by, ds.y * 0.475f);                                 // the board lies lower from straight above: his bolts would leave the screen
    const float full = t - kFull, after = std::max(full, 0.0f), hit = full >= 0.0f;
    const float big = std::exp(-after / 0.22f) * hit, out = cl((t - kLeave) / (kEnd - kLeave)), live = 1.0f - sm(0.0f, 0.8f, out);
    const float awake = sm(0.30f, 0.55f, t);
    const float vis = sm(0.0f, 0.10f, t) * (1.0f - sm(0.15f, 1.0f, out));

    Strike st[kBoltCount];
    float top = 0.0f, second = 0.0f;
    for (int k = 0; k < kBoltCount; ++k) {
        st[k] = StrikeOf(k, t);
        if (st[k].v > top) { second = top; top = st[k].v; } else second = std::max(second, st[k].v);
    }
    const float zap = (top + second) * 0.5f;

    // He swings in, lands, hangs there swaying, and jolts as it all strikes.
    const float q = cl(t / 0.36f) - 1.0f, in = 1.0f + 2.7f * q * q * q + 1.7f * q * q;
    const float land = t > 0.36f ? std::exp(-(t - 0.36f) * 9.0f) * std::sin((t - 0.36f) * 30.0f) : 0.0f;
    const float yaw = 0.096f * std::sin(t * 2.1f + 0.4f) * awake, tilt = 0.0524f * std::sin(t * 1.6f + 1.2f) * awake;
    const float roll = -0.2618f * (1.0f - in) + 0.0157f * std::sin(t * 1.7f) * awake + 0.0209f * big * std::sin(after * 42.0f);
    const float turn = yaw - 0.803f * (1.0f - in);
    Pen p{};
    p.dl = dl; p.u = ds.y / 1080.0f;
    p.size = 0.70f * (0.50f + 0.50f * in + 0.028f * t / kEnd + 0.012f * land + 0.030f * big + 0.05f * out * out);
    p.cr = std::cos(roll); p.sr = std::sin(roll); p.cy = std::cos(turn); p.sy = std::sin(turn); p.ct = std::cos(tilt); p.st = std::sin(tilt);
    p.ox = bx + p.u * 4.0f * big * std::cos(after * 78.0f);
    p.oy = by + p.u * (27.0f + 5.0f * std::sin(t * 2.3f) * awake - 30.0f * out * out + 40.0f * (1.0f - in) + 5.0f * big * std::sin(after * 64.0f));
    p.show = 1.0f;

    dl->PushTexture(pic);
    auto still = [](float&, float&, float&) {};

    // The duel goes dark, in a violet light. Neither turns with him.
    const float dim = 0.76f * vis;
    {
        const float* r = kPart[pRound];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / kAtlasW, (r[1] + r[3] * 0.5f) / kAtlasH);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ds, mid, mid, IM_COL32(0, 0, 0, (int)(dim * 255.0f)));
        const float a = std::min((0.30f * sm(0.1f, 0.5f, t) + 0.30f * zap + 0.60f * big) * vis * 0.42f, 1.0f);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ bx - 1587.0f * p.u, by + (27.0f - 1086.0f) * p.u }, { bx + 1587.0f * p.u, by + (27.0f + 1086.0f) * p.u },
                       { r[0] / kAtlasW, r[1] / kAtlasH }, { (r[0] + r[2]) / kAtlasW, (r[1] + r[3]) / kAtlasH }, IM_COL32(174, 67, 250, (int)(a * 255.0f)));
    }
    p.show = sm(0.0f, 0.09f, t) * (1.0f - sm(0.05f, 0.92f, out));

    // His glow: a breath of it, a little more with each letter, all of it at the end.
    float pw = 0.20f * sm(0.22f, 0.5f, t) * (1.0f - 0.6f * sm(kDark, kDark + 0.05f, t) * (t < kFull));
    if (t < kDark) for (float k : kPop) if (t >= k + kArc) pw += 0.10f * std::exp(-(t - k - kArc) / 0.12f);
    pw = std::min((pw + (0.52f + 0.33f * zap) * sm(0.0f, 0.03f, full)) * live, 1.0f);
    p.part(pGlowPink, 8, 8, kWhite, pw * 0.85f + 0.10f * sm(0.2f, 0.4f, t) * live, still);
    p.part(pGlowWhite, 8, 8, kWhite, pw * 1.05f, still);

    // The bolts, from behind him, bent a new way every third frame.
    const int jag = (int)(t * 60.0f + 0.01f) / 3;
    for (int k = 0; k < kBoltCount; ++k) {
        const Strike& s = st[k];
        if (s.v < 0.02f) continue;
        const Bolt& b = kBolts[k];
        const float* r = kPart[b.part];
        const bool small = t < kFull;
        const float front = small ? s.age / 0.05f * 420.0f + 10.0f : s.age / 0.026f * 420.0f + 90.0f;
        const int nx = std::max(4, (int)(r[2] / 26.0f)), ny = std::max(4, (int)(r[3] / 26.0f));
        const float hot = cl(s.v * 1.6f - 0.15f);                      // white, and violet as it dies: never grey
        p.part(b.part, nx, ny, { 0.60f + 0.40f * hot, 0.22f + 0.78f * hot, 1.0f }, std::pow(std::min(1.0f, s.v * 1.35f), 0.85f), [&](float& x, float& y, float& a) {
            x += b.dx; y += b.dy;
            if (front < 900.0f) a = 1.0f - sm(front - 60.0f, front, Outside(x, y));
            x = kMidX + (x - kMidX) * s.size; y = kMidY + (y - kMidY) * s.size;
            const float jx = noise(x / 70.0f, y / 70.0f, jag) * 14.0f + noise(x / 28.0f, y / 28.0f, jag + 50) * 6.0f;
            y += noise(x / 70.0f, y / 70.0f, jag + 100) * 14.0f + noise(x / 28.0f, y / 28.0f, jag + 150) * 6.0f;
            x += jx;
            const float sy = p.at(x, y).y;
            a *= sm(0.0f, 26.0f * p.u, std::min(sy, ds.y - sy));             // no hard cut at the edge of the screen
        });
    }

    // Each letter: out of its dark spot, up and over to its own, then out and lit again with the rest.
    struct Letter { bool on = false; float dx = 0, dy = 0, size = 1, bright = 0, flash = 0, in = 0, up = 0; } let[5];
    for (int i = 0; i < 5; ++i) {
        const float a = (t - kPop[i]) / 0.25f;
        if (a <= 0.0f) continue;
        Letter& l = let[i];
        const float e = std::min(a, 1.0f), z = e - 1.0f, arc = std::sin(kPi * e);
        l.on = true;
        l.up = 1.0f + 2.4f * z * z * z + 1.4f * z * z;
        l.size = 1.0f + 0.24f * arc;
        l.bright = sm(0.10f, 0.62f, e);
        l.flash = std::exp(-sq((t - kPop[i] - 0.17f) / 0.05f)) * 0.55f;
        l.in = sm(0.0f, 0.12f, e);
        if (t >= kDark) {
            const float v = t - kDark;
            l.bright = v < 0.035f ? 0.0f : v < 0.065f ? 0.7f : v < 0.095f ? 0.0f : v < 0.12f ? 0.35f : 0.0f;
            if (hit > 0.0f) {
                l.bright = 1.0f;
                l.flash = std::exp(-std::max(after - 0.03f, 0.0f) / 0.13f);
                l.size = 1.0f + 0.15f * std::exp(-after / 0.10f) * sm(0.0f, 0.03f, after);
            }
        }
        l.dx = kLetter[i][2] * (1.0f - l.up) + 72.0f * std::sin(yaw) * l.up;
        l.dy = kLetter[i][3] * (1.0f - l.up) - 48.0f * std::sin(tilt) * l.up - 30.0f * arc;
    }
    auto letter = [&](int i, int part, Tint c, float alpha, float ex, float ey, int cells, bool on_him) {
        const Letter& l = let[i];
        p.part(part, cells, cells, c, alpha, [&](float& x, float& y, float& a) {
            x = kLetter[i][0] + (x - kLetter[i][0]) * l.size + l.dx + ex; y = kLetter[i][1] + (y - kLetter[i][1]) * l.size + l.dy + ey;
            if (on_him) a = sm(8.0f, -14.0f, Outside(x, y));
        });
    };
    constexpr Tint kShine{ 1.0f, 0.62f, 0.133f };
    auto shine = [&](int i) { const Letter& l = let[i]; return std::min(1.0f, 0.85f * (l.bright * (0.62f + 0.07f * std::sin(t * 9.0f + i)) + 1.1f * l.flash)) * live; };
    for (int i = 0; i < 5; ++i) if (let[i].on) letter(i, pSoftB + i, kShine, shine(i) * (1.0f - 0.5f * pw), 0, 0, 2, false);

    // Him, his eyes, his teeth.
    p.part(pBody, 12, 14, kWhite, 1.0f, still);
    V2 look = Look(t);
    const float hold = 1.0f - sm(0.0f, 0.2f, out);                     // straight again before he turns see-through
    look.x *= hold; look.y *= hold;
    struct Eye { float x, y, in, out; };
    static constexpr Eye kEyes[2] = { { 449, 644, 20, 34 }, { 755, 517, 23, 38 } };
    if (hold > 0.0f) for (const Eye& e : kEyes) {
        // The same spot again with the pupil pushed over: the yellow round it takes up the slack.
        const float* r = kPart[pBody];
        const float x0 = e.x - e.out, y0 = e.y - e.out, w = e.out * 2.0f;
        constexpr int n = 16;
        dl->PrimReserve(n * n * 6, (n + 1) * (n + 1));
        const unsigned base = dl->_VtxCurrentIdx;
        for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
            const unsigned a = base + j * (n + 1) + i, d = a + n + 1;
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(a + 1)); dl->PrimWriteIdx((ImDrawIdx)(d + 1));
            dl->PrimWriteIdx((ImDrawIdx)a); dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
        const ImU32 col = IM_COL32(255, 255, 255, (int)(p.show * 255.0f));
        for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) {
            const float x = x0 + w * i / n, y = y0 + w * j / n, d = std::hypot(x - e.x, y - e.y);
            const float k = (1.0f - sm(e.in - 1.0f, e.out, d)) * (1.0f + 0.35f * (1.0f - sm(6.0f, 16.0f, d)));
            dl->PrimWriteVtx(p.at(x, y), { (r[0] + x - look.x * k - r[4]) / kAtlasW, (r[1] + y - look.y * k - r[5]) / kAtlasH }, col);
        }
    }
    for (int n = 0; n < 16; ++n) {
        const float rx = kTooth[n][0], ry = kTooth[n][1], ax = kTooth[n][2] - rx, ay = kTooth[n][3] - ry, len = std::hypot(ax, ay);
        const float cx = ax / len, cy = ay / len, ph = n * 1.9f;
        const float e = (0.056f * std::sin(t * 12.4f + ph) + 0.032f * std::sin(t * 20.0f + ph * 2.3f) + 0.02f) * awake
                      + 0.13f * std::exp(-after * 4.0f) * hit * std::cos(after * 15.0f) - 0.05f * sm(kFull - 0.16f, kFull - 0.02f, t) * (1.0f - hit);
        const float su = 1.0f + e, sv = 1.0f + 0.30f * e, ro = 0.030f * std::sin(t * 9.2f + ph * 1.3f) * awake, cr = std::cos(ro), sr = std::sin(ro);
        p.part(pTooth0 + n, 2, 2, kWhite, 1.0f, [&](float& x, float& y, float&) {
            const float dx = x - rx, dy = y - ry, a = (dx * cx + dy * cy) * su, b = (dy * cx - dx * cy) * sv;        // along it, across it
            const float gx = a * cx - b * cy, gy = a * cy + b * cx;
            x = rx + gx * cr - gy * sr; y = ry + gx * sr + gy * cr;
        });
    }
    static constexpr V2 kAway[3] = { { 1.0f, -0.35f }, { -1.0f, 0.05f }, { 0.25f, 1.0f } };
    const float fly = 19.8f * std::exp(-after * 1.1f) * (1.0f - std::exp(-after * 22.0f)) * hit;
    for (int k = 0; k < 3; ++k)
        p.part(pShard0 + k, 1, 1, kWhite, 1.0f, [&](float& x, float& y, float&) {
            x += kAway[k].x * fly + 2.5f * std::sin(t * 2.6f + k * 2.0f); y += kAway[k].y * fly + 3.5f * std::sin(t * 2.1f + k * 2.4f);
        });
    if (big > 0.02f) p.part(pGlowWhite, 8, 8, kWhite, 0.13f * big, still);

    // The letters over him.
    for (int i = 0; i < 5; ++i) {
        const Letter& l = let[i];
        if (!l.on) continue;
        const float b = l.bright;
        letter(i, pSoftB + i, { 0, 0, 0 }, 0.46f * l.up * l.in, 7.0f * l.up, 9.0f * l.up, 6, true);
        letter(i, pLetterB + i, { 0.50f + 0.50f * b, 0.40f + 0.60f * b, 0.62f + 0.38f * b }, l.in, 0, 0, 2, false);
        if (l.flash > 0.01f) letter(i, pWhiteB + i, { 0.98f, 0.98f, 1.0f }, std::min(l.flash, 1.0f) * 0.66f * l.in, 0, 0, 2, false);
        letter(i, pSoftB + i, kShine, shine(i) * 0.24f, 0, 0, 2, false);
    }

    // A warm light in his eyes, and now and then a glint.
    struct Glint { float t, lasts, k; };
    static constexpr Glint kGlints[] = { { 0.62f, 0.15f, 0.70f }, { kFull + 0.02f, 0.26f, 1.0f }, { kFull + 0.60f, 0.15f, 0.62f } };
    for (int j = 0; j < 2; ++j) {
        const float ex = kEyes[j].x + look.x, ey = kEyes[j].y + look.y;
        p.sprite(pRound, ex, ey, 90.0f, 90.0f, 0.0f, kGold, (0.08f * awake + 0.30f * big + 0.08f * zap * hit) * live);
        for (const Glint& g : kGlints) {
            const float v = (t - g.t - 0.07f * j) / g.lasts;
            if (v <= 0.0f || v >= 1.0f) continue;
            const float e = std::sin(kPi * std::pow(v, 0.6f)) * g.k, r = 80.0f * (20.0f * e + 3.0f) / 19.0f;
            p.sprite(pStar, ex - (j ? 15.0f : 13.0f), ey - (j ? 18.0f : 17.0f), r, r, 0.35f + 0.5f * v, kWhite, std::min(e * 1.25f, 1.0f));
        }
    }
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::vobingo
