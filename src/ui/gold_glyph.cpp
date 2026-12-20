// gold_glyph.cpp  —  see gold_glyph.hpp
#include "ui/gold_glyph.hpp"
#include "imgui_internal.h"   // ImGui::ShadeVertsLinearColorGradientKeepAlpha

#include <cmath>
#include <cstring>
#include <vector>

namespace kaidan::ui::glyph {
namespace {

// Everything is laid out in the old PNGs' 96-unit box, so the shapes sit where
// those images put them and the button code did not have to change its sizes.
constexpr float kBox    = 96.0f;
constexpr float kStroke = 4.8f;            // the PNGs' stroke, in box units
constexpr float kPi     = 3.14159265f;

// Sampled from the PNGs: light at the top, deep bronze at the bottom.
constexpr ImU32 kGoldTop = IM_COL32(219, 196, 138, 255);
constexpr ImU32 kGoldBot = IM_COL32(160, 126,  58, 255);

struct Path {
    std::vector<ImVec2> pts;
    bool closed = false;
    bool filled = false;   // a solid convex shape (an arrowhead), not a stroke
};

void Arc(std::vector<ImVec2>& out, float cx, float cy, float r, float a0, float a1, int n) {
    for (int i = 0; i <= n; ++i) {
        const float a = (a0 + (a1 - a0) * (float)i / (float)n) * kPi / 180.0f;
        out.push_back(ImVec2(cx + r * std::cos(a), cy + r * std::sin(a)));
    }
}

void Bezier(std::vector<ImVec2>& out, ImVec2 p0, ImVec2 p1, ImVec2 p2, ImVec2 p3, int n) {
    for (int i = 1; i <= n; ++i) {      // p0 is already the path's last point
        const float t = (float)i / (float)n, u = 1.0f - t;
        out.push_back(ImVec2(u*u*u*p0.x + 3*u*u*t*p1.x + 3*u*t*t*p2.x + t*t*t*p3.x,
                             u*u*u*p0.y + 3*u*u*t*p1.y + 3*u*t*t*p2.y + t*t*t*p3.y));
    }
}

// An open arrowhead: two arms swept back from `tip`, against direction `d`.
Path Head(ImVec2 tip, ImVec2 d, float len, float deg) {
    const float n = std::sqrt(d.x * d.x + d.y * d.y);
    const float bx = -d.x / n, by = -d.y / n, a = deg * kPi / 180.0f;
    const float c = std::cos(a), s = std::sin(a);
    Path p;
    p.pts = { ImVec2(tip.x + (bx * c - by * s) * len, tip.y + (bx * s + by * c) * len),
              tip,
              ImVec2(tip.x + (bx * c + by * s) * len, tip.y + (-bx * s + by * c) * len) };
    return p;
}

Path RoundRect(float x0, float y0, float x1, float y1, float r) {
    Path p; p.closed = true;
    Arc(p.pts, x1 - r, y0 + r, r, -90.0f,   0.0f, 8);
    Arc(p.pts, x1 - r, y1 - r, r,   0.0f,  90.0f, 8);
    Arc(p.pts, x0 + r, y1 - r, r,  90.0f, 180.0f, 8);
    Arc(p.pts, x0 + r, y0 + r, r, 180.0f, 270.0f, 8);
    return p;
}

std::vector<Path> Shapes(Glyph g) {
    std::vector<Path> v;
    switch (g) {
    case Glyph::Draw: {
        v.push_back(RoundRect(34.0f, 43.5f, 62.0f, 81.5f, 4.5f));
        Path shaft; shaft.pts = { ImVec2(48.0f, 37.5f), ImVec2(48.0f, 12.5f) };
        v.push_back(shaft);
        v.push_back(Head(ImVec2(48.0f, 12.0f), ImVec2(0.0f, -1.0f), 11.0f, 42.0f));
        break;
    }
    case Glyph::Exit: {
        // The old PNG with its arrow pointing right, mirrored so it leaves to
        // the left, and recentred (x -> 106 - x) since the arrow made it lopsided.
        auto mx = [](float x) { return 106.0f - x; };
        Path arch;
        arch.pts = { ImVec2(mx(47.0f), 78.0f), ImVec2(mx(30.0f), 78.0f), ImVec2(mx(30.0f), 37.0f) };
        std::vector<ImVec2> top;
        Arc(top, 47.5f, 37.0f, 17.5f, 180.0f, 360.0f, 32);
        for (const ImVec2& q : top) arch.pts.push_back(ImVec2(mx(q.x), q.y));
        arch.pts.push_back(ImVec2(mx(65.0f), 49.0f));
        v.push_back(arch);
        Path shaft; shaft.pts = { ImVec2(mx(50.0f), 58.0f), ImVec2(mx(86.0f), 58.0f) };
        v.push_back(shaft);
        v.push_back(Head(ImVec2(mx(87.0f), 58.0f), ImVec2(-1.0f, 0.0f), 13.0f, 38.0f));
        break;
    }
    case Glyph::Restart: {
        // A plain refresh symbol: a circle open at the top right, with a solid
        // arrowhead on its end heading clockwise into the gap.
        const float cx = 48.0f, cy = 49.0f, r = 23.0f;
        const float a_end = 250.0f;                 // where the head sits
        Path ring;
        Arc(ring.pts, cx, cy, r, -28.0f, a_end - 4.0f, 96);   // tucks under the head
        v.push_back(ring);
        const float a  = a_end * kPi / 180.0f;
        const ImVec2 n(std::cos(a), std::sin(a));          // outward
        const ImVec2 t(-std::sin(a), std::cos(a));         // clockwise
        const ImVec2 b(cx + n.x * r, cy + n.y * r);
        const float  half = 8.0f, len = 12.0f;
        Path head; head.filled = true;
        head.pts = { ImVec2(b.x + n.x * half, b.y + n.y * half),
                     ImVec2(b.x + t.x * len,  b.y + t.y * len),
                     ImVec2(b.x - n.x * half, b.y - n.y * half) };
        v.push_back(head);
        break;
    }
    case Glyph::Shuffle: {
        Path a; a.pts = { ImVec2(18.0f, 32.0f), ImVec2(37.0f, 32.0f) };
        Bezier(a.pts, ImVec2(37.0f, 32.0f), ImVec2(55.0f, 32.0f), ImVec2(59.0f, 61.0f), ImVec2(73.0f, 65.5f), 32);
        Path b; b.pts = { ImVec2(18.0f, 64.0f), ImVec2(37.0f, 64.0f) };
        Bezier(b.pts, ImVec2(37.0f, 64.0f), ImVec2(55.0f, 64.0f), ImVec2(59.0f, 35.0f), ImVec2(73.0f, 30.5f), 32);
        v.push_back(a);
        v.push_back(b);
        v.push_back(Head(ImVec2(74.0f, 66.0f), ImVec2(1.0f,  0.42f), 10.5f, 44.0f));
        v.push_back(Head(ImVec2(74.0f, 30.0f), ImVec2(1.0f, -0.42f), 10.5f, 44.0f));
        break;
    }
    }
    return v;
}

// One stroke pass over every path, round caps on the open ends.
void Stroke(ImDrawList* dl, const std::vector<Path>& paths, ImVec2 o, float k,
            ImVec2 off, ImU32 col, float thick) {
    std::vector<ImVec2> pts;
    for (const Path& p : paths) {
        pts.clear();
        for (const ImVec2& q : p.pts) {
            const ImVec2 s(o.x + q.x * k + off.x, o.y + q.y * k + off.y);
            // A repeated point is a zero-length segment, which AddPolyline
            // draws as a stray notch (where a straight leg meets its arc).
            if (!pts.empty() && std::fabs(s.x - pts.back().x) < 0.01f &&
                                std::fabs(s.y - pts.back().y) < 0.01f) continue;
            pts.push_back(s);
        }
        if (p.filled) {
            dl->AddConvexPolyFilled(pts.data(), (int)pts.size(), col);
            continue;
        }
        dl->AddPolyline(pts.data(), (int)pts.size(), col,
                        p.closed ? ImDrawFlags_Closed : ImDrawFlags_None, thick);
        if (!p.closed) {
            dl->AddCircleFilled(pts.front(), thick * 0.5f, col, 12);
            dl->AddCircleFilled(pts.back(),  thick * 0.5f, col, 12);
        }
    }
}

} // namespace

void Draw(ImDrawList* dl, Glyph g, ImVec2 min, float size, float alpha) {
    if (!dl || size <= 0.0f || alpha <= 0.0f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    const float k = size / kBox;
    const float t = kStroke * k;
    const std::vector<Path> paths = Shapes(g);

    // The drop shadow, down and to the right like the PNGs'.
    Stroke(dl, paths, min, k, ImVec2(1.3f * k, 1.7f * k),
           IM_COL32(0, 0, 0, (int)(140.0f * alpha)), t + 0.6f * k);

    // The gold, drawn white and then shaded top to bottom in one go, so every
    // stroke shares the same light whatever its own height.
    const int v0 = dl->VtxBuffer.Size;
    Stroke(dl, paths, min, k, ImVec2(0, 0), IM_COL32(255, 255, 255, (int)(255.0f * alpha)), t);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size,
        ImVec2(0.0f, min.y + 10.0f * k), ImVec2(0.0f, min.y + 86.0f * k), kGoldTop, kGoldBot);
}

void Label(ImDrawList* dl, ImFont* font, float font_px, ImVec2 center,
           const char* text, float alpha, float tracking) {
    if (!dl || !font || !text || !*text || font_px <= 0.0f || alpha <= 0.0f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    ImVec2 ts = font->CalcTextSizeA(font_px, FLT_MAX, 0.0f, text);
    // Letter by letter when spaced out: each letter's own width plus the gap.
    const float gap = font_px * tracking;
    const size_t n = std::strlen(text);
    if (gap != 0.0f && n > 1) ts.x += gap * (float)(n - 1);
    const ImVec2 p(std::floor(center.x - ts.x * 0.5f + 0.5f),
                   std::floor(center.y - ts.y * 0.5f + 0.5f));
    auto put = [&](ImVec2 at, ImU32 col) {
        if (gap == 0.0f || n < 2) { dl->AddText(font, font_px, at, col, text); return; }
        float x = at.x;
        for (size_t i = 0; i < n; ++i) {
            const char c[2] = { text[i], 0 };
            dl->AddText(font, font_px, ImVec2(x, at.y), col, c);
            x += font->CalcTextSizeA(font_px, FLT_MAX, 0.0f, c).x + gap;
        }
    };
    const float sh = font_px * 0.07f;
    put(ImVec2(p.x + sh, p.y + sh * 1.3f), IM_COL32(0, 0, 0, (int)(150.0f * alpha)));
    // White, then shaded over the letters' own height, as Draw does its strokes.
    const int v0 = dl->VtxBuffer.Size;
    put(p, IM_COL32(255, 255, 255, (int)(255.0f * alpha)));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size,
        ImVec2(0.0f, p.y + ts.y * 0.2f), ImVec2(0.0f, p.y + ts.y * 0.85f), kGoldTop, kGoldBot);
}

} // namespace kaidan::ui::glyph
