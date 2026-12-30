#pragma once
// ui/signature_pen.hpp: what the two Kyoshin Fusions' cut-ins draw with: pieces of one picture as bent meshes, soft
// lights, feathers, mist. The numbers of a piece: atlas x, y, w, h; the painting's x, y at its corner; painting pixels
// to one of the picture's.
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kaidan::signature_fx::pen {

constexpr float kPi = 3.14159265f;
struct V2 { float x, y; };
struct Tint { float r, g, b; };

inline float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }
inline float mix(float a, float b, float k) { return a + (b - a) * k; }
inline Tint mix(Tint a, Tint b, float k) { return { mix(a.r, b.r, k), mix(a.g, b.g, k), mix(a.b, b.b, k) }; }
constexpr float deg(float d) { return d * kPi / 180.0f; }
// The same "random" 0..1 for the same two numbers.
inline float rnd(int a, int b) {
    uint32_t h = (uint32_t)a * 374761393u + (uint32_t)b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFF) / 16777215.0f;
}
inline V2 Turn(V2 p, V2 o, float a) {
    const float c = std::cos(a), s = std::sin(a), x = p.x - o.x, y = p.y - o.y;
    return { o.x + x * c - y * s, o.y + x * s + y * c };
}

// Where a mesh is finer: `nx` and `ny` of its cells lie between these two points of the painting.
struct Fine { V2 from, to; int nx, ny; };

// Where a picture lies when it is not flat on the screen: on the duel mat, or on its way up from it.
struct Stage {
    ImVec2 (*place)(const Stage&, V2 p, ImVec2 flat) = nullptr;      // where a point of the painting is
    float  (*seen)(const Stage&, V2 p, float flat) = nullptr;        // how much of it is seen there
    const void* of = nullptr;
};

struct Pen {
    ImDrawList* dl = nullptr;
    const float (*parts)[7] = nullptr;
    float aw = 1, ah = 1;                              // the picture's size
    float ox = 0, oy = 0, u = 1, size = 1, show = 1, bottom = 0;
    float midx = 0, midy = 0;                          // the point of the painting that stands at ox, oy
    float tone = 1;                                    // all its colours by this
    const Stage* stage = nullptr;                      // null: flat on the screen

    ImVec2 flat(V2 p) const { return { ox + (p.x - midx) * size * u, oy + (p.y - midy) * size * u }; }
    ImVec2 at(V2 p) const { return stage ? stage->place(*stage, p, flat(p)) : flat(p); }
    float below() const { return midy + (bottom - oy) / (u * size); }            // the painting's y at the foot of the screen
    float above() const { return midy - oy / (u * size); }                       // and at its head
    // 1 inside the screen, going out softly toward its left, right and upper edge (`head` false: not that one).
    float inside(V2 p, bool head) const { return stage ? 1.0f : within(p, head); }          // on a stage `rim` has the say
    float rim(V2 p) const { return stage ? stage->seen(*stage, p, within(p, true)) : 1.0f; }
    float within(V2 p, bool head) const {
        const ImVec2 q = flat(p);
        return sm(0.0f, 110.0f * u, q.x) * sm(0.0f, 110.0f * u, ImGui::GetIO().DisplaySize.x - q.x) * (head ? sm(-30.0f * u, 60.0f * u, q.y) : 1.0f);
    }
    static int byte(float x) { return (int)(cl(x) * 255.0f + 0.5f); }

    // Where line i of n lies on a length of w, with `fine` of the cells between lo and hi.
    static float line(int i, int n, float w, float lo, float hi, int fine) {
        const int rest = n - fine, first = (int)(rest * lo / (w - hi + lo) + 0.5f);
        if (i <= first) return first ? lo * i / first : lo;
        if (i <= first + fine) return lo + (hi - lo) * (i - first) / fine;
        return hi + (w - hi) * (i - first - fine) / (rest - first);
    }
    // One piece as nx by ny cells. move(p, a, shade) puts each corner where it belongs.
    template <class F>
    void part(int id, int nx, int ny, Tint c, float alpha, F&& move, const Fine* fine = nullptr) const {
        alpha *= show;
        if (alpha <= 0.003f) return;
        const float* p = parts[id];
        dl->PrimReserve(nx * ny * 6, (nx + 1) * (ny + 1));
        const unsigned base = dl->_VtxCurrentIdx;
        for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
            const unsigned q = base + j * (nx + 1) + i, d = q + nx + 1;
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(d + 1));
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(d + 1)); dl->PrimWriteIdx((ImDrawIdx)d);
        }
        for (int j = 0; j <= ny; ++j) for (int i = 0; i <= nx; ++i) {
            const float fx = fine ? line(i, nx, p[2], (fine->from.x - p[4]) / p[6], (fine->to.x - p[4]) / p[6], fine->nx) : p[2] * i / nx;
            const float fy = fine ? line(j, ny, p[3], (fine->from.y - p[5]) / p[6], (fine->to.y - p[5]) / p[6], fine->ny) : p[3] * j / ny;
            V2 v{ p[4] + fx * p[6], p[5] + fy * p[6] };
            float a = 1.0f;
            Tint s = c;
            move(v, a, s);
            if (stage) a *= rim(v);
            dl->PrimWriteVtx(at(v), { (p[0] + fx) / aw, (p[1] + fy) / ah }, IM_COL32(byte(s.r * tone), byte(s.g * tone), byte(s.b * tone), byte(a * alpha)));
        }
    }
    // A light, a puff or a feather round a point of the painting.
    void sprite(int id, V2 o, float rx, float ry, float turn, Tint c, float alpha) const {
        const float* p = parts[id];
        const float ca = std::cos(turn), sa = std::sin(turn);
        part(id, 1, 1, c, alpha, [&](V2& v, float&, Tint&) {
            const float a = ((v.x - p[4]) / (p[2] * p[6]) * 2 - 1) * rx, b = ((v.y - p[5]) / (p[3] * p[6]) * 2 - 1) * ry;
            v = { o.x + a * ca - b * sa, o.y + a * sa + b * ca };
        });
    }
    // One veil of the red mist: it stands on `root`, leans by `turn`, sways, and is `tall` by `wide`. Waves run up it.
    void veil(int id, V2 root, float wide, float tall, float turn, float t, float phase, Tint c, float alpha) const {
        const float* p = parts[id];
        const float ca = std::cos(turn), sa = std::sin(turn), flip = phase - std::floor(phase * 0.5f) * 2.0f < 1.0f ? 1.0f : -1.0f;
        part(id, 6, 12, c, alpha, [&](V2& v, float& a, Tint&) {
            const float h = 1.0f - (v.y - p[5]) / (p[3] * p[6]);
            float x = ((v.x - p[4]) / (p[2] * p[6]) - 0.5f) * wide * flip, y = -h * tall;
            x += h * wide * (0.17f * std::sin(t * 2.1f - h * 4.6f + phase * 2.4f) + 0.07f * std::sin(t * 3.7f - h * 8.5f + phase * 4.1f));
            y += h * tall * 0.05f * std::sin(t * 1.6f + x / wide * 4.0f + phase);
            v = { root.x + x * ca - y * sa, root.y + x * sa + y * ca };
            a = sm(bottom + 40.0f * u, bottom - 90.0f * u, at(v).y) * inside(v, false);
        });
    }
    // The same mist, always rising: `count` veils round `root` that come up, thin out and are followed by others.
    void breath(int id, int kinds, int seed, int count, V2 root, float spread, float wide, float tall, float turn, float life, float t, Tint c, float alpha) const {
        if (alpha <= 0.003f) return;
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + (float)i / count + 0.13f * rnd(seed, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 17 + i;
            const float k = rnd(seed + 1, n), g = rnd(seed + 2, n);
            veil(id + n % kinds, { root.x + (g - 0.5f) * spread, root.y - tall * 0.16f * f }, wide * (0.80f + 0.45f * k) * (0.85f + 0.35f * f), tall * (0.62f + 0.48f * f) * (0.85f + 0.3f * g),
                 turn + (k - 0.5f) * 0.22f, t, (float)n * 1.7f, c, alpha * std::pow(std::sin(kPi * f), 0.8f));
        }
    }
    // The dark behind it all, over the whole screen. `round` is the soft light, whose middle is plain white.
    void dark(int round, Tint c, float alpha) const {
        const float* r = parts[round];
        const ImVec2 mid((r[0] + r[2] * 0.5f) / aw, (r[1] + r[3] * 0.5f) / ah);
        dl->PrimReserve(6, 4);
        dl->PrimRectUV({ 0, 0 }, ImGui::GetIO().DisplaySize, mid, mid, IM_COL32(byte(c.r), byte(c.g), byte(c.b), byte(alpha)));
    }
    // Mist. Every puff rises, turns, swells and thins, then starts again somewhere else. smoke, smoke + 1: its two pictures.
    void mist(int smoke, int seed, int count, float t, float x0, float x1, float y0, float y1, float rise, float r0, float r1, float life, Tint a, Tint b, float alpha) const {
        for (int i = 0; i < count; ++i) {
            const float ph = t / life + rnd(seed, i * 7), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 31 + i * 7;
            const float k = rnd(seed + 3, n), r = mix(r0, r1, std::sqrt(f)) * (0.8f + 0.4f * k);
            sprite(smoke + (n & 1), { mix(x0, x1, (i + rnd(seed + 1, n)) / count) + 90.0f * (k - 0.4f) * f, mix(y0, y1, rnd(seed + 2, n)) - rise * f * (0.7f + 0.6f * k) }, r * 1.15f, r, k * 6.3f + (k - 0.5f) * 1.1f * f,
                   mix(a, b, k), alpha * std::sin(kPi * std::pow(f, 0.7f)));
        }
    }
};
} // namespace kaidan::signature_fx::pen
