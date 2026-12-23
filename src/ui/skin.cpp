// ─────────────────────────────────────────────────────────────────────────────
// skin.cpp  —  UI primitives (see skin.hpp)
//
// These now render PROCEDURALLY in the Test-Duel visual language: dark maroon
// vertical-gradient "plaques", layered gold borders, and engraved gilded text —
// the exact vocabulary used by the duel field (screen_duel.cpp). No PNG button /
// frame textures are sampled, so there is no baked glow/bloom around buttons.
// The public API is unchanged, so callers (the deck editor) need no edits.
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/skin.hpp"
#include "ui/textures.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include "audio/sfx.hpp"
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace kaidan::ui::skin {

using theme::S;

namespace {

// ── Duel palette (mirrors screen_duel.cpp's duelui namespace) ─────────────────
constexpr uint32_t GOLD_HI   = 0xFBF0C4;  // pale gold highlight
constexpr uint32_t GOLD_MID  = 0xCAA252;  // gold (mid)
constexpr uint32_t GOLD_DEEP = 0x9C742F;  // deep gold
constexpr uint32_t GOLD_BRNZ = 0xB9893B;  // bronze-gold
constexpr uint32_t GOLD_BRT  = 0xEFD79A;  // bright inner ring
constexpr uint32_t GOLD_INR  = 0x6B461B;  // dark inner ring
constexpr uint32_t ENGRAVE   = 0x241608;  // engrave outline
constexpr uint32_t ENGRAVE2  = 0x33220E;  // engrave (lighter)
constexpr uint32_t MAROON_HI = 0x2A1014;  // maroon panel top
constexpr uint32_t MAROON_LO = 0x160A0C;  // maroon panel bottom
constexpr uint32_t PANEL_BLK = 0x0E0709;  // panel black
constexpr uint32_t CRIMSON   = 0xD2242C;  // crimson accent
constexpr uint32_t PARCH     = 0xE9DCC0;  // parchment text
constexpr uint32_t PARCH_DIM = 0xCDBFA0;  // parchment dim


// Engraved gilded text: 8-way dark engrave outline + vertical gold gradient on
// the glyphs (true gradient via per-vertex shading; AA edges preserved).
// engrave_scale / engrave_alpha thin the dark rim without touching the glyph.
// Both default to the original behaviour, so every existing caller is
// bit-for-bit unchanged. They exist because the engrave is proportional to
// `size`, and at the sizes the duel's LP counters use, 0.06 x size is a 3 px
// black halo that reads as a heavy outline rather than as an engraved edge.
void GoldText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
              const char* text, uint32_t top = GOLD_HI,
              uint32_t bot = GOLD_BRNZ, bool engrave = true,
              float engrave_scale = 1.0f, float engrave_alpha = 1.0f) {
    if (!font) font = ImGui::GetFont();
    if (!text || !*text) return;
    if (engrave) {
        float o = size * 0.06f * engrave_scale; if (o < 1.0f) o = 1.0f;
        ImU32 dk = theme::U32(ENGRAVE, engrave_alpha);
        static const float dx[8] = {-1,1,0,0,-1,-1,1,1};
        static const float dy[8] = {0,0,-1,1,-1,1,-1,1};
        for (int i = 0; i < 8; ++i)
            dl->AddText(font, size, ImVec2(pos.x+dx[i]*o, pos.y+dy[i]*o), dk, text);
    }
    int v0 = dl->VtxBuffer.Size;
    dl->AddText(font, size, pos, IM_COL32_WHITE, text);
    int v1 = dl->VtxBuffer.Size;
    ImU32 ct = theme::U32(top), cb = theme::U32(bot);
    float y0 = pos.y, y1 = pos.y + size;
    int tr=(ct>>IM_COL32_R_SHIFT)&0xFF, tg=(ct>>IM_COL32_G_SHIFT)&0xFF, tb=(ct>>IM_COL32_B_SHIFT)&0xFF;
    int br=(cb>>IM_COL32_R_SHIFT)&0xFF, bg=(cb>>IM_COL32_G_SHIFT)&0xFF, bb=(cb>>IM_COL32_B_SHIFT)&0xFF;
    for (int vi = v0; vi < v1; ++vi) {
        ImDrawVert& vtx = dl->VtxBuffer[vi];
        float ty = (y1 > y0) ? (vtx.pos.y - y0) / (y1 - y0) : 0.0f;
        if (ty < 0.0f) ty = 0.0f;
        if (ty > 1.0f) ty = 1.0f;
        int r = tr + (int)((br - tr) * ty);
        int g = tg + (int)((bg - tg) * ty);
        int b = tb + (int)((bb - tb) * ty);
        int a = (vtx.col >> IM_COL32_A_SHIFT) & 0xFF;
        vtx.col = IM_COL32(r, g, b, a);
    }
}


// (A small GoldDiamond helper used to live here. Its only two callers were the
// two ornaments below, and both now draw their gem as part of the shared motif —
// crimson with a gold rim, not flat gold — so it had no remaining use.)

// ── The line-and-diamond ornament (see skin.hpp) ─────────────────────────────

// Colours read straight out of ornaments/divider.png, so the procedural fallback
// is the same ornament rather than a vaguely similar one: the rule is that gold,
// the gem is that crimson, the gem's edge is that pale gold.
constexpr uint32_t RULE_GOLD = 0xCDA54E;   // the rule itself
constexpr uint32_t GEM_FILL  = 0x7A1015;   // diamond body
constexpr uint32_t GEM_RIM   = 0xE7D190;   // diamond edge

// ── The art's own measurements ───────────────────────────────────────────────
// The PNG is 480x28. Held here so a missing texture still produces the exact
// thickness the texture would have, which is what keeps a failed asset load from
// moving anything on screen.
constexpr float RULE_W_PX   = 480.0f;
constexpr float RULE_H_PX   = 28.0f;
constexpr float RULE_ASPECT = RULE_H_PX / RULE_W_PX;

// Where the gem actually sits in that 480x28 strip, measured off the pixels:
// the diamond occupies x 231..248 (18 wide, centred on 239.5) and y 4..23 (20
// tall). The rule either side of it is a flat 4px line, which is what makes a
// clean slice possible — the seam lands on uniform pixels and cannot show.
//
// This matters because of how the ornament is drawn. Stretching the whole strip
// across a span means the horizontal and vertical scales differ whenever the
// thickness cap bites, and the gem is the only part of the art that CARES: a
// wide panel capped to a thin band squashed the diamond flat (SEARCH RESULTS at
// ~3.3x horizontal over vertical was the worst of them). So the strip is drawn
// in three pieces instead — line, gem, line — with the gem given its own true
// aspect and the two line pieces absorbing all the stretch. A straight line
// stretched lengthwise is still the same straight line; only the gem needed
// protecting.
constexpr float GEM_CX_PX   = 239.5f;   // gem centre in the strip
constexpr float GEM_HALF_PX = 12.0f;    // half-width of the slice taken for it
constexpr float GEM_W_PX    = 18.0f;    // the diamond itself, for the fallback
constexpr float GEM_H_PX    = 20.0f;

// assets/ui first, then assets/skin. The same file is present in both trees and
// different callers historically reached for different roots; trying both means
// the ornament survives whichever tree a future asset cleanup thins out.
ImTextureID RuleTexture(int* w, int* h) {
    ImTextureID t = textures::GetUI("ornaments/divider", w, h);
    return t;
}

// The strip's height-over-width, from the texture when it is loaded and from the
// measured constant when it is not.
float RuleAspect() {
    int tw = 0, th_px = 0;
    ImTextureID tex = RuleTexture(&tw, &th_px);
    return (tex && tw > 0) ? (float)th_px / (float)tw : RULE_ASPECT;
}

// How thick the ornament is for a span of `len`. Split out from the drawing so
// the public wrappers can position the band (which needs the thickness) before
// anything is drawn, without either of them re-deriving the aspect maths.
float RuleThickness(float len, float th_max) {
    if (th_max <= 0.0f) th_max = S(9.0f);
    float th = len * RuleAspect();
    if (th > th_max) th = th_max;
    if (th < 1.0f)   th = 1.0f;
    return th;
}

// p0→p1 is the ornament's CENTRE LINE. Everything else is derived from it, so
// the horizontal and vertical forms are one drawing seen at two angles instead
// of two drawings that have to be kept in agreement by hand.
void DrawRule(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float th, float alpha) {
    float dx = p1.x - p0.x, dy = p1.y - p0.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f || alpha <= 0.0f || th <= 0.0f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    float ux = dx / len, uy = dy / len;      // along the span
    float nx = -uy,      ny =  ux;           // across it

    // The gem's own thickness. Two bounds, and BOTH matter:
    //
    //   floor S(9)   the weight the ornament carries where nothing constrains it
    //                (the duel card previewer). Without this, a rule capped thin
    //                on purpose — a title underline — shrinks its gem to a speck.
    //
    //   ceiling      `natural`: the thickness this length of art asks for if
    //                nothing capped it at all. Without this, a SHORT rule gets a
    //                gem far fatter than the line it sits on, which is not a
    //                diamond any more, it is a dot. The deck editor's vertical
    //                divider is short (it spans one strip, not a panel width) and
    //                that is exactly what it turned into.
    //
    // Floor first, ceiling second, so on a short rule the ceiling wins and the
    // ornament simply draws at its natural size — the size it had before any of
    // this — while a wide-but-capped rule still gets the floor's rescue.
    const float GEM_MIN_TH = S(9.0f);
    const float natural    = len * RuleAspect();

    int tw = 0, th_px = 0;
    if (ImTextureID tex = RuleTexture(&tw, &th_px)) {
        if (tw > 0) {
            if (const ImTextureID own = textures::GetUICrisp("ornaments/divider", std::max(th, std::min(GEM_MIN_TH, natural)))) tex = own;
            ImU32 col = IM_COL32(255, 255, 255, (int)(255.0f * alpha));

            // Draws one slice of the strip: the stretch of the span between `d0`
            // and `d1` (distances along it from p0) textured with the strip's
            // [u0,u1] columns, full height. Corners are walked in the same order
            // as the UVs, so the art ROTATES with the span — AddImage can only
            // ever draw axis-aligned, which is why the vertical divider used to
            // be hand-drawn in the first place.
            auto slice = [&](float d0, float d1, float u0, float u1, float sth) {
                if (d1 - d0 < 0.25f) return;
                float qx = nx * sth * 0.5f, qy = ny * sth * 0.5f;
                ImVec2 a0(p0.x + ux * d0, p0.y + uy * d0);
                ImVec2 a1(p0.x + ux * d1, p0.y + uy * d1);
                dl->AddImageQuad(tex,
                    ImVec2(a0.x - qx, a0.y - qy), ImVec2(a1.x - qx, a1.y - qy),
                    ImVec2(a1.x + qx, a1.y + qy), ImVec2(a0.x + qx, a0.y + qy),
                    ImVec2(u0, 0), ImVec2(u1, 0), ImVec2(u1, 1), ImVec2(u0, 1),
                    col);
            };

            // The gem's slice gets exactly the length its own aspect asks for —
            // never a share of the span — which is the whole point: the diamond
            // now looks the same on a narrow rule and a wide one, and the two
            // line pieces stretch to take up the difference.
            const float uL = (GEM_CX_PX - GEM_HALF_PX) / RULE_W_PX;
            const float uR = (GEM_CX_PX + GEM_HALF_PX) / RULE_W_PX;

            // The gem is drawn at its OWN thickness (floored, then ceilinged —
            // see the two bounds above), not at the band's. It stays centred on
            // the same line either way, so nothing the caller laid out moves.
            float gth = th;
            if (gth < GEM_MIN_TH) gth = GEM_MIN_TH;
            if (gth > natural)    gth = natural;
            if (gth < th)         gth = th;
            float gem_len = (GEM_HALF_PX * 2.0f) * (gth / RULE_H_PX);
            // On a very short rule the gem would be most of it (or longer than
            // it). Cap it at 70% so there is always some line left to read as a
            // line — and pull the thickness back with it, so the shrink is the
            // gem getting smaller rather than the gem getting squashed again.
            if (gem_len > len * 0.7f) {
                gem_len = len * 0.7f;
                gth = gem_len * RULE_H_PX / (GEM_HALF_PX * 2.0f);
            }

            float g0 = (len - gem_len) * 0.5f, g1 = g0 + gem_len;
            slice(0.0f, g0,  0.0f, uL,   th);   // line, left of the gem
            slice(g0,   g1,  uL,   uR,   gth);  // the gem, at its true aspect
            slice(g1,   len, uR,   1.0f, th);   // line, right of the gem
            return;
        }
    }

    // ── Fallback: rebuild the same ornament by hand ──────────────────────────
    // The rule tapers to nothing at both ends (the PNG's alpha ramp). Drawn as
    // short segments rather than a gradient rect because AddRectFilledMultiColor
    // is axis-aligned and this has to hold up rotated as well.
    const int SEG = 28;
    float rt = th * 0.16f; if (rt < 1.0f) rt = 1.0f;
    for (int i = 0; i < SEG; ++i) {
        float u0 = (float)i / (float)SEG, u1 = (float)(i + 1) / (float)SEG;
        float um = (u0 + u1) * 0.5f;
        float k  = 1.0f - std::fabs(um * 2.0f - 1.0f);   // 0 at the ends, 1 mid
        k *= k;
        if (k < 0.004f) continue;
        dl->AddLine(ImVec2(p0.x + dx * u0, p0.y + dy * u0),
                    ImVec2(p0.x + dx * u1, p0.y + dy * u1),
                    theme::U32(RULE_GOLD, alpha * 0.85f * k), rt);
    }
    // Centre gem: rim first, body inset inside it, so the gold reads as an edge
    // around the crimson rather than as a second diamond behind it.
    //
    // Sized off the art's real 18x20 gem rather than a single radius, so the
    // fallback has the same proportions as the texture path above — the point of
    // this whole exercise was that the diamond keeps its shape, and a fallback
    // that quietly drew a different one would put the bug straight back in on
    // any machine where the texture failed to load.
    float cx = (p0.x + p1.x) * 0.5f, cy = (p0.y + p1.y) * 0.5f;
    auto gem = [&](float along, float across, uint32_t col) {
        if (along <= 0.5f || across <= 0.5f) return;
        dl->AddQuadFilled(ImVec2(cx + ux * along, cy + uy * along),
                          ImVec2(cx + nx * across, cy + ny * across),
                          ImVec2(cx - ux * along, cy - uy * along),
                          ImVec2(cx - nx * across, cy - ny * across),
                          theme::U32(col, alpha));
    };
    // Same two bounds as the texture path, so a band gets the same size gem
    // whichever path drew it.
    float fth = th;
    if (fth < GEM_MIN_TH) fth = GEM_MIN_TH;
    if (fth > natural)    fth = natural;
    if (fth < th)         fth = th;
    float gw   = fth * (GEM_W_PX / RULE_H_PX) * 0.5f;  // half-width, along
    float gh   = fth * (GEM_H_PX / RULE_H_PX) * 0.5f;  // half-height, across
    float edge = rt > S(1.4f) ? rt : S(1.4f);
    gem(gw,        gh,        GEM_RIM);
    gem(gw - edge, gh - edge, GEM_FILL);
}

} // namespace

// ── Backgrounds ──────────────────────────────────────────────────────────────
void Background(ImDrawList* dl, const ImVec2& pmin, const ImVec2& pmax) {
    // Deep maroon-black vertical gradient — the duel's mood.
    dl->AddRectFilledMultiColor(pmin, pmax,
        theme::U32(0x140A0E), theme::U32(0x140A0E),
        theme::U32(PANEL_BLK), theme::U32(PANEL_BLK));
    // Faint maroon sheen across the top.
    float h = pmax.y - pmin.y;
    ImVec2 bandmax(pmax.x, pmin.y + h * 0.22f);
    dl->AddRectFilledMultiColor(pmin, bandmax,
        theme::U32(MAROON_HI, 0.40f), theme::U32(MAROON_HI, 0.40f),
        theme::U32(MAROON_HI, 0.0f),  theme::U32(MAROON_HI, 0.0f));
}


// ── Ornaments ────────────────────────────────────────────────────────────────
float DiamondRule(ImDrawList* dl, float left, float y, float width,
                  float alpha, float thickness_max) {
    if (!dl || width < 1.0f) return 0.0f;
    float th = RuleThickness(width, thickness_max);
    float cy = y + th * 0.5f;
    DrawRule(dl, ImVec2(left, cy), ImVec2(left + width, cy), th, alpha);
    return th;
}


// Public forwarder to the file-local engraved gilded-text impl, so the deck
// editor's card-info panel can render ATK/DEF numerals identical to the duel.
void GildedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                const char* text, uint32_t top, uint32_t bot, bool engrave,
                float engrave_scale, float engrave_alpha) {
    GoldText(dl, font, size, pos, text,
             top ? top : GOLD_HI, bot ? bot : GOLD_BRNZ,
             engrave, engrave_scale, engrave_alpha);
}

// ── One-line text that shrinks instead of wrapping ───────────────────────────
// See skin.hpp for the contract. Drawn straight to the draw list rather than
// through ImGui::Text because there is no ImGui call that says "one line, but
// smaller if you must" — the widget path only knows how to wrap or to clip.
float FitTextOneLine(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                     ImU32 col, const char* text, float max_w,
                     float min_scale) {
    if (!dl || !text || !*text || max_w < 1.0f || size <= 0.0f) return 0.0f;
    if (!font) font = ImGui::GetFont();
    if (!font) return 0.0f;
    if (min_scale <= 0.0f || min_scale > 1.0f) min_scale = 0.55f;

    float full = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
    if (full <= 0.0f) return 0.0f;

    // Fits as it is. This is the overwhelmingly common path — most cards carry
    // one archetype or two — and it must be bit-identical to the old rendering,
    // so nothing is scaled, nudged, or re-measured on it.
    if (full <= max_w) {
        dl->AddText(font, size, pos, col, text);
        return full;
    }

    // Shrink by exactly the deficit and not a step more, which is the whole ask:
    // the type gets as small as it has to and no smaller. The 0.995 is a hair of
    // slack for rasterisation rounding — scaling to the precise ratio can still
    // measure a fraction of a pixel over and clip the last glyph.
    float scale = (max_w / full) * 0.995f;
    if (scale > 1.0f) scale = 1.0f;
    bool floored = false;
    if (scale < min_scale) { scale = min_scale; floored = true; }

    float tsz = size * scale;
    if (tsz < 1.0f) tsz = 1.0f;

    // Drop the smaller text down inside the full-size line so it sits on roughly
    // the same baseline as the [passcode] beside it, instead of floating at that
    // text's cap height. 0.75 of the difference approximates the ascent fraction
    // of these faces; ImFont::Ascent would be exact, but ImGui 1.92 reshuffled
    // those members (the same reason the callers read GetFontSize() rather than
    // ImFont::FontSize), and at these sizes the difference is sub-pixel.
    ImVec2 tp(pos.x, pos.y + (size - tsz) * 0.75f);

    if (!floored) {
        dl->AddText(font, tsz, tp, col, text);
        return font->CalcTextSizeA(tsz, FLT_MAX, 0.0f, text).x;
    }

    // The floor bit and it STILL overflows — a pathological string. Truncate at
    // the last glyph that fits and mark it, rather than shrinking into an
    // unreadable smear or letting the tail run out under the panel edge.
    const char* ell   = "...";
    float       ell_w = font->CalcTextSizeA(tsz, FLT_MAX, 0.0f, ell).x;
    float       room  = max_w - ell_w;
    if (room < 1.0f) room = 1.0f;

    const char* end = nullptr;
    ImVec2 cut = font->CalcTextSizeA(tsz, room, 0.0f, text, nullptr, &end);
    if (!end || end == text) {          // not even one glyph fits
        dl->AddText(font, tsz, tp, col, ell);
        return ell_w;
    }
    dl->AddText(font, tsz, tp, col, text, end);
    dl->AddText(font, tsz, ImVec2(tp.x + cut.x, tp.y), col, ell);
    return cut.x + ell_w;
}

// ═════════════════════════════════════════════════════════════════════════════
//  FORM PRIMITIVES  —  see the block comment in skin.hpp
// ═════════════════════════════════════════════════════════════════════════════

namespace {
// The interior and the wells inside it.
//
// These were a neutral near-black (0x0A0A0E and friends), which was wrong: the
// duel field and the deck editor fill their panels with the MAROON pair at the
// top of this file, and a cool grey card sitting next to a warm maroon one reads
// as a different program. The card now uses PanelFill and PanelFrame — the
// literal functions the duel and deck editor use — and the wells are a darkened
// maroon rather than a grey.

// Upper-case a caption into a fixed buffer, stopping at ImGui's "##" id marker.

// The crimson plaque both button kinds share: a vertical gradient rather than a
// flat fill, because the mockup's buttons are lit across the middle and fall off
// at the top and bottom edges. Flat crimson reads as a web button next to it.
void Plaque(ImDrawList* dl, const ImVec2& a, const ImVec2& b, bool crimson,
            bool hot, float rounding) {
    if (crimson) {
        const ImU32 edge = theme::U32(0x3A0A12, 1.0f);
        const ImU32 mid  = theme::U32(hot ? 0x8E1626 : 0x6E1220, 1.0f);
        float my = (a.y + b.y) * 0.5f;
        dl->AddRectFilledMultiColor(a, ImVec2(b.x, my), edge, edge, mid, mid);
        dl->AddRectFilledMultiColor(ImVec2(a.x, my), b, mid, mid, edge, edge);
        // Re-cut the rounded corners over the gradient, which cannot round.
        dl->AddRect(a, b, theme::U32(0x3A0A12, 1.0f), rounding, 0, S(1.6f));
    } else {
        dl->AddRectFilled(a, b, theme::U32(hot ? 0x1B1B24 : 0x121218, 1.0f), rounding);
    }
}





// ── Disabled plates ──────────────────────────────────────────────────────────
//
// `ImGui::BeginDisabled()` multiplies `style.Alpha` (by DisabledAlpha, 0.60 by
// default) and every ImGui widget drawn inside it picks that up automatically.
// The skin's plates did NOT: they are drawn to the draw list with their own
// colours, so a disabled FormButton came out at full brightness — Aimer's START
// button was a bright crimson plate that did nothing when there was nobody to
// start with, which is the interface lying about what it will do.
//
// Reading style.Alpha rather than adding an `enabled` parameter means every
// existing BeginDisabled() call site in the game gets this for free and no call
// signature changes. Returns 1.0 when nothing is disabled, so the normal path is
// unaffected.
float PlateAlpha() { return ImGui::GetStyle().Alpha; }

} // namespace

// The largest rect of the given aspect that fits inside `box`. Never grows.
ImVec2 FitAspect(const ImVec2& box, float aspect) {
    if (aspect <= 0.0f || box.x <= 0.0f || box.y <= 0.0f) return box;
    float w = box.y * aspect, h = box.y;
    if (w > box.x) { w = box.x; h = box.x / aspect; }
    return ImVec2(w, h);
}


float TrackedTextWidth(ImFont* font, float size, const char* text, float track) {
    if (!font || !text || !*text) return 0.0f;
    float w = 0.0f;
    for (const char* p = text; *p; ++p) {
        char one[2] = { *p, 0 };
        w += font->CalcTextSizeA(size, FLT_MAX, 0.0f, one).x + track;
    }
    return w > 0.0f ? w - track : 0.0f;   // no trailing gap after the last glyph
}

float TrackedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                  ImU32 col, const char* text, float track) {
    if (!dl || !font || !text || !*text) return 0.0f;
    float x = pos.x;
    for (const char* p = text; *p; ++p) {
        char one[2] = { *p, 0 };
        // A space still advances; drawing it is a wasted quad.
        if (*p != ' ') dl->AddText(font, size, ImVec2(x, pos.y), col, one);
        x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, one).x + track;
    }
    return (x - track) - pos.x;
}


void UpperCaption(const char* in, char* out, size_t cap) {
    size_t i = 0;
    for (const char* c = in; *c && i + 1 < cap; ++c) {
        if (c[0] == '#' && c[1] == '#') break;
        out[i++] = (char)((*c >= 'a' && *c <= 'z') ? *c - 32 : *c);
    }
    out[i] = 0;
}



uint32_t TagHueBanlist(const char* list) {
    if (!list || !*list) return 0x8A8AA6;
    switch (list[0]) {
        case 'T': case 't': return 0x46C47E;   // TCG   — green
        case 'O': case 'o': return 0x5AA9E6;   // OCG   — blue
        case 'C': case 'c': return theme::HEX_GOLD;  // CUSTOM — gold
        default:            return 0xA47BD4;   // N/A   — violet
    }
}

namespace {
constexpr float kChipText = 13.0f;   // was 11 — Aimer asked for bigger rows
constexpr float kChipPadX =  11.0f;
constexpr float kChipPadY =   6.0f;
} // namespace

float TagChipHeight() { return S(kChipText) + S(kChipPadY) * 2.0f; }

float TagChipAt(ImDrawList* dl, ImVec2 p, const char* text, uint32_t hue, float min_w) {
    if (!dl) return 0.0f;
    ImFont* f = fonts::Body ? fonts::Body : ImGui::GetFont();
    const float tsz = S(kChipText);
    const float padx = S(kChipPadX);

    char up[32];
    UpperCaption(text, up, sizeof(up));
    float tw = TrackedTextWidth(f, tsz, up, S(1.0f));
    float w  = tw + padx * 2.0f;
    if (w < min_w) w = min_w;
    const float h = TagChipHeight();

    ImVec2 q(p.x + w, p.y + h);
    // Low-alpha wash of the same hue rather than a solid fill: these are labels,
    // and a saturated box next to real buttons reads as something clickable.
    dl->AddRectFilled(p, q, theme::U32(hue, 0.13f), S(2.0f));
    dl->AddRect(p, q, theme::U32(hue, 0.75f), S(2.0f), 0, S(1.0f));
    TrackedText(dl, f, tsz, ImVec2(p.x + (w - tw) * 0.5f, p.y + S(kChipPadY)),
                theme::U32(hue, 1.0f), up, S(1.0f));
    return w;
}


int PingBarCount(int ms) {
    if (ms <  60) return 4;
    if (ms < 120) return 3;
    if (ms < 200) return 2;
    return 1;
}

uint32_t PingHue(int ms) {
    if (ms <  60) return theme::HEX_GREEN_LIT;
    if (ms < 120) return 0xD8C24C;
    if (ms < 200) return theme::HEX_AMBER;
    return theme::HEX_CRIMSON_GLOW;
}

void PingBars(ImDrawList* dl, ImVec2 pos, float h, int bars, ImU32 col) {
    if (!dl) return;
    const float bw  = h * 0.22f;
    const float gap = h * 0.12f;
    for (int i = 0; i < 4; ++i) {
        // Every bar is always drawn; the unlit ones stay as dim stubs so the
        // widget keeps one width and the table column cannot jitter as pings
        // change between refreshes.
        float bh = h * (0.34f + 0.22f * (float)i);
        float x  = pos.x + (bw + gap) * (float)i;
        ImVec2 a(x, pos.y + h - bh), b(x + bw, pos.y + h);
        dl->AddRectFilled(a, b, (i < bars) ? col : theme::U32(theme::HEX_BORDER_LIT, 0.9f),
                          S(1.0f));
    }
}


// ═════════════════════════════════════════════════════════════════════════════
//  DESIGN-PORT PRIMITIVES  (round 185)  —  see the header for why these exist.
// ═════════════════════════════════════════════════════════════════════════════

namespace {
// One store for every eased hover in the game. ImGuiStorage is a sorted
// key/value vector: no allocation once the ids have been seen, and no hashing
// per frame. The reference version of this used std::unordered_map, which
// allocates on first sight of each id and never evicts.
ImGuiStorage g_anim_store;
} // namespace

float Anim(ImGuiID id, bool target, float speed) {
    const float want = target ? 1.0f : 0.0f;
    float v = g_anim_store.GetFloat(id, want);
    const float dt = ImGui::GetIO().DeltaTime;
    // Exponential approach, framerate-independent. A linear step would ease at a
    // different rate on a 144Hz screen than on a 60Hz one.
    // Asymmetric: a control should light up almost at once when the pointer
    // reaches it (so it feels wired to the hand) and let go a little more
    // gently (so sweeping across a row leaves a soft trail, not a flicker).
    float k = dt * speed * (want > v ? 2.6f : 1.5f);
    if (k > 1.0f) k = 1.0f;
    if (k < 0.0f) k = 0.0f;
    v += (want - v) * k;
    if (v > 0.999f) v = 1.0f;
    if (v < 0.001f) v = 0.0f;
    g_anim_store.SetFloat(id, v);
    return v;
}

// Gold helpers are defined further down; the feel helpers below need them.
static ImU32 FeelG(float a)   { return theme::U32(theme::HEX_DP_GOLD,    a); }
static ImU32 FeelGHi(float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); }

// ── Shared button "feel" ─────────────────────────────────────────────────────
// Every skin control fires on the press edge, which is as responsive as a click
// can be — but nothing on screen used to acknowledge it: the plate looked the
// same held as hovered. Press() is a 0..1 pulse that snaps to 1 on the click,
// stays there while the button is held, and releases over ~160ms, so a control
// can sink, darken and flash for exactly as long as the hand is on it.
float Press(ImGuiID id, bool clicked, bool held) {
    const ImGuiID key = id ^ 0x50524553u;
    const float old = g_anim_store.GetFloat(key, 0.0f);
    float v = old;
    if (clicked || held) v = 1.0f;
    else if (v > 0.0f) {
        v -= ImGui::GetIO().DeltaTime * 6.0f;
        if (v < 0.0f) v = 0.0f;
    }
    if (v != old) g_anim_store.SetFloat(key, v);
    return v;
}

// True on the frame the pointer ARRIVES on a control (and plays the soft hover
// tick). Edge-detected per widget id so resting on a button is silent.
bool HoverEdge(ImGuiID id, bool hot) {
    const ImGuiID key = id ^ 0x484F5645u;
    const bool was = g_anim_store.GetBool(key, false);
    if (was != hot) g_anim_store.SetBool(key, hot);
    return hot && !was;
}

// SILENT on purpose. The click cue belongs to moving between the main menu and
// a screen (and back) — nothing else. Aimer, after it was wired to every control:
// "i dislike the clicking sfx on every single button click in settings and other
// areas like card editor. it is too much." Controls answer the hand with motion
// (lift, sink, flash), not with sound. Kept as a function so the call sites
// stay put if a quieter, dedicated tick is ever wanted.
void ClickSound() {}

// The one place the click is still meant to be heard from the skin: a screen's
// "back to the main menu" control.
void NavSound() { sfx::Play(sfx::Id::UiClick); }

// ── Eased folds ──────────────────────────────────────────────────────────────
// The alpha each easing fold fades its content by this frame, per fold child
// window. The gilded scrollbars are painted at the very end of the frame
// (DrawScrollbars), after every pushed Alpha has been popped, so on their own
// they would draw at full strength: a scrollbar inside a closing fold stayed
// solid while the text around it faded, and its top, where the thumb sits, was
// the last thing the shrinking fold clipped away. They look their window's
// folds up here instead and fade with them.
namespace {
struct FoldFade { ImGuiWindow* w; float a; };
std::vector<FoldFade> g_fold_fades;
int g_fold_fades_frame = -1;
void NoteFoldFade(float a) {
    const int f = ImGui::GetFrameCount();
    if (f != g_fold_fades_frame) { g_fold_fades.clear(); g_fold_fades_frame = f; }
    g_fold_fades.push_back({ ImGui::GetCurrentWindow(), a });
}
// The product of every fold fade between `w` and the top-level window.
float FoldFadeOf(ImGuiWindow* w) {
    if (g_fold_fades_frame != ImGui::GetFrameCount() || g_fold_fades.empty()) return 1.0f;
    float a = 1.0f;
    for (ImGuiWindow* p = w; p; p = p->ParentWindow)
        for (const FoldFade& f : g_fold_fades)
            if (f.w == p) a *= f.a;
    return a;
}
} // namespace

float FoldT(const char* id, bool open) {
    return Anim(ImGui::GetID(id) ^ 0xF01Du, open, 4.2f);
}

// How far FoldEnd must move the cursor back after the fold's child, one entry
// per open FoldBegin (folds can nest). See "One motion" in FoldBegin.
static std::vector<float> g_fold_fix;

bool FoldBegin(const char* id, bool open, bool keep, float height) {
    const ImGuiID gid = ImGui::GetID(id);
    const float t = Anim(gid ^ 0xF01Du, open, 4.2f);
    // The content's natural height: given, or measured by FoldEnd on the last
    // frame it was laid out (0 = not known yet).
    const float full = height > 0.0f ? height : g_anim_store.GetFloat(gid ^ 0xF011u, 0.0f);
    const float e = t * t * (3.0f - 2.0f * t);
    const float sp = ImGui::GetStyle().ItemSpacing.y;
    // ── One motion ───────────────────────────────────────────────────────────
    // What the block takes from the layout is its child's height PLUS the item
    // spacing ImGui adds after it. Only the child used to ease, and it could not
    // go below 1 px, so a closing fold shrank to a sliver, sat there while the
    // (exponential) ease crept the last thousandth of the way to zero — about
    // half a second — and then the sliver AND the spacing vanished in one jump:
    // "it hides, and then briefly pauses and nudges even more closed". Now the
    // whole footprint eases, from `lo` (nothing; or, for a `keep` fold, the
    // 1 px + spacing it keeps when shut) to the full block, and a fold that is
    // not kept is done the moment less than half a pixel of it is left.
    const float lo = keep ? 1.0f + sp : 0.0f;
    const float foot = lo + (full + sp - lo) * e;              // the footprint this frame
    const bool settled = (t >= 0.999f);
    if (!keep && !settled && full > 0.0f && foot < 0.5f) return false;
    if (t <= 0.001f) {
        if (!keep) return false;
        // Shut, but the caller wants the block laid out anyway: a one-pixel,
        // fully transparent child. Nothing in it can be seen or clicked.
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild(id, ImVec2(0.0f, 1.0f), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                          ImGuiWindowFlags_NoInputs);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
        NoteFoldFade(0.0f);
        g_fold_fix.push_back(0.0f);
        ImGui::PushID((int)gid);
        return true;
    }
    // Unknown height on the very first frame: start from a sliver and let the
    // measurement arrive.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    float fix = 0.0f;
    if (settled && height > 0.0f)
        ImGui::BeginChild(id, ImVec2(0.0f, height), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    else if (settled)
        ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    else {
        // The child takes the footprint less the spacing that follows it (a
        // child cannot be under 1 px); FoldEnd moves the cursor back by
        // whatever that leaves over, so the block's footprint is exactly `foot`.
        const float ch = full > 0.0f ? (foot - sp < 1.0f ? 1.0f : foot - sp) : 1.0f;
        if (full > 0.0f) fix = foot - (ch + sp);
        ImGui::BeginChild(id, ImVec2(0.0f, ch), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    }
    g_fold_fix.push_back(fix);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (settled ? 1.0f : e));
    if (!settled) NoteFoldFade(e);
    ImGui::PushID((int)gid);
    return true;
}

void FoldEnd() {
    ImGui::PopID();
    ImGui::PopStyleVar();
    // CursorMaxPos is the furthest point any item reached: the content height.
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float h = w->DC.CursorMaxPos.y - w->DC.CursorStartPos.y;
    const ImGuiID wid = w->ChildId ? w->ChildId : w->ID;
    (void)wid;
    ImGui::EndChild();
    // Keyed the same way FoldBegin reads it: the child was begun with `id` in
    // the PARENT's id scope, and GetItemID() after EndChild is that child's id.
    g_anim_store.SetFloat(ImGui::GetItemID() ^ 0xF011u, h > 0.0f ? h : 0.0f);
    // Give back what the 1 px floor and the trailing spacing took beyond this
    // frame's footprint (FoldBegin's "One motion").
    if (!g_fold_fix.empty()) {
        const float fix = g_fold_fix.back();
        g_fold_fix.pop_back();
        // Moved directly rather than with SetCursorPosY: the fix only ever
        // pulls the cursor back, and a fold that is the last thing in its
        // window would otherwise end that window right after a SetCursorPos,
        // which ImGui 1.92 reports as "uses SetCursorPos() to extend window
        // boundaries" (the card text fold in the deck editor, while closing).
        if (fix != 0.0f) ImGui::GetCurrentWindow()->DC.CursorPos.y += fix;
    }
}

void FoldChevron(ImDrawList* dl, ImVec2 c, float size, ImU32 col, float t) {
    if (!dl) return;
    const float ang = 1.5707963f * (t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t));
    const float cs = std::cos(ang), sn = std::sin(ang);
    const float d = size * 0.5f;
    // A ">" centred on c, rotated toward "v".
    const ImVec2 pts[3] = { ImVec2(-d * 0.5f, -d), ImVec2(d * 0.5f, 0.0f), ImVec2(-d * 0.5f, d) };
    ImVec2 r[3];
    for (int i = 0; i < 3; ++i)
        r[i] = ImVec2(c.x + pts[i].x * cs - pts[i].y * sn, c.y + pts[i].x * sn + pts[i].y * cs);
    dl->AddPolyline(r, 3, col, 0, S(1.5f));
}

// ── Scrollbars ───────────────────────────────────────────────────────────────
// ImGui draws a scrollbar as two flat rectangles in two style colours, and that
// is all its style can say. So the stock bar is left to do the work and is
// simply painted over, window by window, at the end of the frame: same
// rectangle, same thumb position (the arithmetic below is ImGui's own, from
// ScrollbarEx), drawn as a groove and a gilded thumb.
static void DrawOneScrollbar(ImGuiWindow* w, ImGuiAxis axis) {
    ImGuiContext& g = *GImGui;
    const ImRect frame = ImGui::GetWindowScrollbarRect(w, axis);
    if (frame.GetWidth() <= 0.0f || frame.GetHeight() <= 0.0f) return;
    const float size_visible  = w->InnerRect.Max[axis] - w->InnerRect.Min[axis];
    const float size_contents = w->ContentSize[axis] + w->WindowPadding[axis] * 2.0f;
    if (size_visible <= 0.0f) return;

    ImRect bb = frame;
    const float padding = IM_TRUNC(ImMin(g.Style.ScrollbarPadding, ImMin(frame.GetWidth(), frame.GetHeight()) * 0.5f));
    bb.Expand(-padding);
    const float len = (axis == ImGuiAxis_X) ? bb.GetWidth() : bb.GetHeight();
    if (len < 1.0f) return;
    const float win_v     = ImMax(ImMax(size_contents, size_visible), 1.0f);
    const float grab_min  = ImMin(bb.GetSize()[axis], g.Style.GrabMinSize);
    const float grab_px   = (float)(int)ImClamp(len * (size_visible / win_v), grab_min, len);
    const float scroll_mx = ImMax(1.0f, size_contents - size_visible);
    const float ratio     = ImSaturate(w->Scroll[axis] / scroll_mx);
    const float g0        = ratio * (len - grab_px);

    const ImGuiID id = ImGui::GetWindowScrollbarID(w, axis);
    const bool held = (g.ActiveId == id);
    const bool hot  = held || (g.HoveredId == id);
    const float t  = Anim(id ^ 0x5C0Bu, hot, 6.0f);
    const float ta = Anim(id ^ 0x5C0Cu, held, 9.0f);
    // Faded with any fold the window sits in (see FoldFadeOf).
    const float a  = g.Style.Alpha * FoldFadeOf(w);
    if (a <= 0.002f) return;

    ImDrawList* dl = w->DrawList;
    ImRect clip = frame;
    clip.ClipWith(w->OuterRectClipped);
    if (clip.GetWidth() <= 0.0f || clip.GetHeight() <= 0.0f) return;
    dl->PushClipRect(clip.Min, clip.Max, false);

    const bool vert = (axis == ImGuiAxis_Y);
    const float thick = vert ? frame.GetWidth() : frame.GetHeight();
    const float r = thick * 0.5f;
    // Groove: opaque, so the stock bar underneath is fully covered.
    dl->AddRectFilled(frame.Min, frame.Max, IM_COL32(34, 17, 16, (int)(255 * a)), r);
    dl->AddRectFilled(ImVec2(frame.Min.x + S(1.0f), frame.Min.y + S(1.0f)),
                      ImVec2(frame.Max.x - S(1.0f), frame.Max.y - S(1.0f)),
                      IM_COL32(0, 0, 0, (int)(40 * a)), r);
    dl->AddRect(frame.Min, frame.Max, theme::U32(theme::HEX_DP_GOLD, (0.22f + 0.20f * t) * a), r, 0, S(1.0f));

    // Thumb.
    ImVec2 ta0, ta1;
    if (vert) { ta0 = ImVec2(bb.Min.x, bb.Min.y + g0); ta1 = ImVec2(bb.Max.x, bb.Min.y + g0 + grab_px); }
    else      { ta0 = ImVec2(bb.Min.x + g0, bb.Min.y); ta1 = ImVec2(bb.Min.x + g0 + grab_px, bb.Max.y); }
    const float tr = (vert ? (ta1.x - ta0.x) : (ta1.y - ta0.y)) * 0.5f;
    // Gilded body: lit along one long edge, shaded along the other, so it reads
    // as a rounded bar rather than a flat strip. Brighter under the pointer.
    const ImU32 c_hi = LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.95f * a), theme::U32(theme::HEX_DP_GOLD_HI, a), 0.35f + 0.65f * t);
    const ImU32 c_lo = LerpCol(IM_COL32(120, 84, 40, (int)(245 * a)), theme::U32(theme::HEX_DP_GOLD, a), 0.25f * t + 0.35f * ta);
    dl->AddRectFilled(ta0, ta1, c_lo, tr);
    if (vert)
        dl->AddRectFilledMultiColor(ImVec2(ta0.x + S(1.0f), ta0.y + tr), ImVec2((ta0.x + ta1.x) * 0.5f, ta1.y - tr),
                                    c_hi, c_lo, c_lo, c_hi);
    else
        dl->AddRectFilledMultiColor(ImVec2(ta0.x + tr, ta0.y + S(1.0f)), ImVec2(ta1.x - tr, (ta0.y + ta1.y) * 0.5f),
                                    c_hi, c_hi, c_lo, c_lo);
    dl->AddRect(ta0, ta1, IM_COL32(40, 22, 10, (int)(200 * a)), tr, 0, S(1.0f));
    if (t > 0.0f)
        dl->AddRect(ImVec2(ta0.x - S(1.0f), ta0.y - S(1.0f)), ImVec2(ta1.x + S(1.0f), ta1.y + S(1.0f)),
                    theme::U32(theme::HEX_DP_GOLD_HI, 0.55f * t * a), tr + S(1.0f), 0, S(1.0f));
    // Grip: three short notches across the middle (only when there is room).
    if (grab_px > S(26.0f)) {
        const ImVec2 c((ta0.x + ta1.x) * 0.5f, (ta0.y + ta1.y) * 0.5f);
        const ImU32 nc = IM_COL32(48, 26, 12, (int)(210 * a));
        for (int i = -1; i <= 1; ++i) {
            if (vert) dl->AddLine(ImVec2(ta0.x + tr * 0.55f, c.y + i * S(3.0f)), ImVec2(ta1.x - tr * 0.55f, c.y + i * S(3.0f)), nc, S(1.0f));
            else      dl->AddLine(ImVec2(c.x + i * S(3.0f), ta0.y + tr * 0.55f), ImVec2(c.x + i * S(3.0f), ta1.y - tr * 0.55f), nc, S(1.0f));
        }
    }
    dl->PopClipRect();
}

void DrawScrollbars() {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (!ctx) return;
    for (ImGuiWindow* w : ctx->Windows) {
        if (!w || !w->Active || !w->WasActive || w->Hidden || w->SkipItems) continue;
        if (w->ScrollbarY) DrawOneScrollbar(w, ImGuiAxis_Y);
        if (w->ScrollbarX) DrawOneScrollbar(w, ImGuiAxis_X);
    }
}

// ── Toasts ───────────────────────────────────────────────────────────────────
namespace {
struct ToastItem { char msg[160]; bool error; double t0; };
ToastItem g_toasts[4];
int       g_toast_n = 0;
}

void Toast(const char* msg, bool error) {
    if (!msg || !*msg) return;
    if (g_toast_n == 4) {                       // drop the oldest
        for (int i = 1; i < 4; ++i) g_toasts[i - 1] = g_toasts[i];
        g_toast_n = 3;
    }
    ToastItem& t = g_toasts[g_toast_n++];
    std::snprintf(t.msg, sizeof(t.msg), "%s", msg);
    t.error = error;
    t.t0 = -1.0;                                // stamped on first draw
}

void RenderToasts() {
    if (g_toast_n == 0) return;
    const double now = ImGui::GetTime();
    const float  life = 3.6f;
    int keep = 0;
    for (int i = 0; i < g_toast_n; ++i) {
        if (g_toasts[i].t0 < 0.0) g_toasts[i].t0 = now;
        if (now - g_toasts[i].t0 < life) g_toasts[keep++] = g_toasts[i];
    }
    g_toast_n = keep;
    if (g_toast_n == 0) return;
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImFont* f = fonts::Body ? fonts::Body : ImGui::GetFont();
    const float tsz = S(15.0f), padx = S(18.0f), pady = S(10.0f);
    float y = ds.y - S(70.0f);
    for (int i = g_toast_n - 1; i >= 0; --i) {
        const ToastItem& t = g_toasts[i];
        const float age = (float)(now - t.t0);
        const float in  = age < 0.18f ? age / 0.18f : 1.0f;
        const float out = age > life - 0.4f ? (life - age) / 0.4f : 1.0f;
        const float a   = (1.0f - (1.0f - in) * (1.0f - in)) * (out < 0.0f ? 0.0f : out);
        float tw = f->CalcTextSizeA(tsz, FLT_MAX, 0.0f, t.msg).x;
        const float maxw = ds.x * 0.6f;
        if (tw > maxw) tw = maxw;
        const float bw = tw + padx * 2.0f + S(14.0f), bh = tsz + pady * 2.0f;
        const ImVec2 p(ds.x * 0.5f - bw * 0.5f, y - bh + (1.0f - a) * S(14.0f));
        const ImVec2 q(p.x + bw, p.y + bh);
        const uint32_t tone = t.error ? theme::HEX_DP_DANGER : theme::HEX_DP_OK;
        fg->AddRectFilled(ImVec2(p.x + S(2.0f), p.y + S(4.0f)), ImVec2(q.x + S(2.0f), q.y + S(4.0f)),
                          IM_COL32(0, 0, 0, (int)(110 * a)), bh * 0.5f);
        fg->AddRectFilled(p, q, theme::U32(0x14090C, 0.96f * a), bh * 0.5f);
        fg->AddRect(p, q, theme::U32(tone, 0.85f * a), bh * 0.5f, 0, S(1.2f));
        fg->AddCircleFilled(ImVec2(p.x + padx, p.y + bh * 0.5f), S(4.0f), theme::U32(tone, a), 12);
        fg->PushClipRect(ImVec2(p.x + padx + S(10.0f), p.y), ImVec2(q.x - padx * 0.6f, q.y), true);
        fg->AddText(f, tsz, ImVec2(p.x + padx + S(14.0f), p.y + pady),
                    theme::U32(theme::HEX_DP_INK, a), t.msg);
        fg->PopClipRect();
        y -= (bh + S(8.0f)) * (a < 1.0f && age < 0.2f ? a : 1.0f);
    }
}

// The sink / darken / flash that every pressed plate shares. `p0,q0` is the
// control's full rect, `r` its corner radius.
static void PressFx(ImDrawList* dl, const ImVec2& p0, const ImVec2& q0,
                    float press, float r, float ga) {
    if (press <= 0.0f) return;
    const float in = S(1.2f) * press;
    dl->AddRectFilled(ImVec2(p0.x + in, p0.y + in), ImVec2(q0.x - in, q0.y - in),
                      IM_COL32(0, 0, 0, (int)(58.0f * press * ga)), r);
    // Release flash: a gold rim that steps outward as the pulse decays.
    const float out = S(3.0f) * (1.0f - press);
    dl->AddRect(ImVec2(p0.x - out, p0.y - out), ImVec2(q0.x + out, q0.y + out),
                FeelGHi(0.55f * press * ga), r + out, 0, S(1.0f));
}

// Drop-in for ImGui::Button — same sizing, same layout, same release-to-fire
// behaviour, same style colours (so call sites that tint a button with
// PushStyleColor keep their tint) — but with the skin's eased hover, press
// feedback, top gloss and click sound instead of an instant colour swap.
bool Button(const char* label, const ImVec2& size_arg) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImGuiID id = window->GetID(label);
    const ImVec2 ls = ImGui::CalcTextSize(label, nullptr, true);
    const ImVec2 pos = window->DC.CursorPos;
    const ImVec2 size = ImGui::CalcItemSize(size_arg, ls.x + st.FramePadding.x * 2.0f,
                                            ls.y + st.FramePadding.y * 2.0f);
    const ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
    ImGui::ItemSize(size, st.FramePadding.y);
    if (!ImGui::ItemAdd(bb, id)) return false;
    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    const float t  = Anim(id, hovered || held);
    const float pr = Press(id, pressed, held);
    if (pressed) ClickSound();

    ImDrawList* dl = window->DrawList;
    const float ga = st.Alpha;
    const float r  = st.FrameRounding;
    const float in = S(1.0f) * pr;
    const ImVec2 a(bb.Min.x + in, bb.Min.y + in), b(bb.Max.x - in, bb.Max.y - in);
    const ImU32 base = LerpCol(ImGui::GetColorU32(ImGuiCol_Button),
                               ImGui::GetColorU32(ImGuiCol_ButtonHovered), t);
    const ImU32 fill = LerpCol(base, ImGui::GetColorU32(ImGuiCol_ButtonActive), pr);
    dl->AddRectFilled(a, b, fill, r);
    // A call site that makes its button transparent (icon buttons, the chrome
    // back arrow) wants no plate at all — so no gloss and no rim for those.
    const bool solid = ((ImGui::GetColorU32(ImGuiCol_Button) >> 24) & 0xFF) > 40;
    // Top gloss + bottom shade: a hint of volume so the plate reads as raised.
    if (solid && size.y > S(10.0f)) {
        const float mid = a.y + (b.y - a.y) * 0.5f;
        const ImU32 hi = IM_COL32(255, 255, 255, (int)((14.0f + 16.0f * t) * (1.0f - pr) * ga));
        const ImU32 lo = IM_COL32(0, 0, 0, (int)(34.0f * ga));
        const ImU32 z  = IM_COL32(255, 255, 255, 0), zb = IM_COL32(0, 0, 0, 0);
        dl->AddRectFilledMultiColor(ImVec2(a.x + r, a.y + S(1.0f)), ImVec2(b.x - r, mid), hi, hi, z, z);
        dl->AddRectFilledMultiColor(ImVec2(a.x + r, mid), ImVec2(b.x - r, b.y - S(1.0f)), zb, zb, lo, lo);
    }
    if (solid)
        dl->AddRect(a, b, LerpCol(st.FrameBorderSize > 0.0f ? ImGui::GetColorU32(ImGuiCol_Border)
                                                            : FeelG(0.22f * ga),
                                  FeelGHi(0.90f * ga), t), r, 0, S(1.0f));
    if (solid && pr > 0.0f && !held) {
        const float out = S(2.5f) * (1.0f - pr);
        dl->AddRect(ImVec2(bb.Min.x - out, bb.Min.y - out), ImVec2(bb.Max.x + out, bb.Max.y + out),
                    FeelGHi(0.45f * pr * ga), r + out, 0, S(1.0f));
    }
    ImGui::RenderTextClipped(ImVec2(a.x + st.FramePadding.x, a.y + st.FramePadding.y + in * 0.5f),
                             ImVec2(b.x - st.FramePadding.x, b.y - st.FramePadding.y + in * 0.5f),
                             label, nullptr, &ls, st.ButtonTextAlign, &bb);
    return pressed;
}

ImU32 LerpCol(ImU32 a, ImU32 b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    const int ar =  a        & 0xFF, ag = (a >>  8) & 0xFF,
              ab = (a >> 16) & 0xFF, aa = (a >> 24) & 0xFF;
    const int br =  b        & 0xFF, bg = (b >>  8) & 0xFF,
              bb = (b >> 16) & 0xFF, ba = (b >> 24) & 0xFF;
    return IM_COL32((int)(ar + (br - ar) * t), (int)(ag + (bg - ag) * t),
                    (int)(ab + (bb - ab) * t), (int)(aa + (ba - aa) * t));
}

void GradientRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b,
                  ImU32 top, ImU32 bot, float rounding) {
    if (!dl || b.x <= a.x || b.y <= a.y) return;
    // AddRectFilledMultiColor cannot round, so the ROUNDED SHAPE is laid down
    // first in the average of the two stops and the gradient is drawn strictly
    // INSIDE it — inset by the radius on every side, never touching a corner.
    //
    // The first version tried to be cleverer: a rounded fill in `top`, a
    // square-cornered gradient band across the middle, then a rounded-bottom
    // fill in `bot` starting at `b.y - r*2`. That last rect has SQUARE TOP
    // corners, and when the radius is half the height — which is exactly what a
    // pill-shaped switch asks for — it covers the whole control and its square
    // corners stick out past the pill. Aimer saw it as the red fill clipping out
    // of the button.
    //
    // The corners keeping the average rather than the endpoint is invisible at
    // the radii these controls use, and it cannot overflow at any radius.
    float r = rounding;
    const float half = ((b.x - a.x) < (b.y - a.y) ? (b.x - a.x) : (b.y - a.y)) * 0.5f;
    if (r > half) r = half;
    if (r < 0.0f) r = 0.0f;
    dl->AddRectFilled(a, b, LerpCol(top, bot, 0.5f), r);
    if (b.y - a.y > r * 2.0f && b.x - a.x > r * 2.0f)
        dl->AddRectFilledMultiColor(ImVec2(a.x + r, a.y + r), ImVec2(b.x - r, b.y - r),
                                    top, top, bot, bot);
}

void GlowRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 c,
              float spread, float rounding) {
    if (!dl || spread <= 0.0f || !(c & IM_COL32_A_MASK)) return;
    const int steps = 5;
    const int baseAlpha = (int)((c >> 24) & 0xFF);

    // ── Why the strokes OVERLAP ──────────────────────────────────────────────
    // These are concentric outlines standing in for a blur, and the rings were
    // S(1) wide at a spacing of spread/steps — S(1.6) apart on a panel. That
    // leaves a gap of bare background between every pair of rings, so at panel
    // size the "glow" resolved into a handful of separate gold lines fanning off
    // the rim. Aimer: "excess bloom and weird janky gold lines that come out of
    // the gold rim borders." Quadratic falloff was already here and could not
    // help — the rings were not too bright, they were too far apart.
    //
    // A stroke 1.9x the spacing overlaps its neighbours on both sides, so the
    // ramp is continuous and reads as light. Alpha adds up where they overlap,
    // which is what a glow does anyway, and the quadratic keeps the outermost
    // contributions near zero.
    const float gap = spread / (float)steps;
    float ring_w = gap * 1.9f;
    if (ring_w < S(1.0f)) ring_w = S(1.0f);
    const float pad = spread + ring_w + dl->_FringeScale * 2 + 2;
    const ImVec2 lo = dl->GetClipRectMin(), hi = dl->GetClipRectMax();
    if (b.x + pad < lo.x || b.y + pad < lo.y ||
        a.x - pad > hi.x || a.y - pad > hi.y) return;

    // Cache only stable outline layers. Store local indices, never draw-list
    // pointers or clip state. PrimReserve handles a 16-bit vertex base change.
    struct Layer {
        ImVec2 a, b, white;
        ImVec4 line;
        float spread, radius, width, fringe, error;
        ImDrawListFlags flags;
        ImU32 color;
        std::vector<ImDrawVert> vertices;
        std::vector<ImDrawIdx> indices;
    };
    static thread_local Layer layers[8]{};
    static thread_local unsigned next = 0;
    const auto& data = *dl->_Data;
    const ImVec2 white = data.TexUvWhitePixel;
    const int lineWidth = ring_w < 1 ? 1 : (int)ring_w;
    const ImVec4 line = data.TexUvLines && lineWidth < IM_DRAWLIST_TEX_LINES_WIDTH_MAX
        ? data.TexUvLines[lineWidth] : ImVec4();
    Layer* save = nullptr;
    for (auto& layer : layers) {
        if (layer.color != c || layer.a.x != a.x || layer.a.y != a.y ||
            layer.b.x != b.x || layer.b.y != b.y || layer.spread != spread ||
            layer.radius != rounding || layer.width != ring_w || layer.flags != dl->Flags ||
            layer.fringe != dl->_FringeScale || layer.error != data.CircleTessellationMaxError ||
            layer.white.x != white.x || layer.white.y != white.y ||
            std::memcmp(&layer.line, &line, sizeof(line)) != 0) continue;
        if (layer.vertices.empty()) { save = &layer; break; }
        dl->PrimReserve((int)layer.indices.size(), (int)layer.vertices.size());
        const unsigned base = dl->_VtxCurrentIdx;
        for (auto idx : layer.indices) dl->PrimWriteIdx((ImDrawIdx)(base + idx));
        std::memcpy(dl->_VtxWritePtr, layer.vertices.data(), layer.vertices.size()*sizeof(ImDrawVert));
        dl->_VtxWritePtr += layer.vertices.size();
        dl->_VtxCurrentIdx += (unsigned)layer.vertices.size();
        return;
    }
    // Wait for a repeat before copying geometry during an animation.
    if (!save) {
        auto& slot = layers[next++ % 8];
        slot.a = a; slot.b = b; slot.white = white; slot.line = line;
        slot.spread = spread; slot.radius = rounding; slot.width = ring_w;
        slot.fringe = dl->_FringeScale; slot.error = data.CircleTessellationMaxError;
        slot.flags = dl->Flags; slot.color = c;
        slot.vertices.clear();
        slot.indices.clear();
    }
    const int v0 = dl->VtxBuffer.Size, i0 = dl->IdxBuffer.Size;
    const unsigned base = dl->_VtxCurrentIdx;

    for (int i = steps; i >= 1; --i) {
        const float f = (float)i / (float)steps;
        const float o = spread * f;
        const int   al = (int)(baseAlpha * (1.0f - f) * (1.0f - f));
        if (al <= 0) continue;
        dl->AddRect(ImVec2(a.x - o, a.y - o), ImVec2(b.x + o, b.y + o),
                    (c & 0x00FFFFFF) | ((ImU32)al << 24),
                    rounding + o, 0, ring_w);
    }
    const int count = dl->VtxBuffer.Size - v0;
    if (save && count > 0 && count <= 1024 && dl->_VtxCurrentIdx == base + count) {
        save->vertices.assign(dl->VtxBuffer.Data + v0, dl->VtxBuffer.end());
        save->indices.assign(dl->IdxBuffer.Data + i0, dl->IdxBuffer.end());
        for (auto& idx : save->indices) idx = (ImDrawIdx)(idx - base);
    }
}

void DashedRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 c,
                float rounding, float dash, float gap, float thickness) {
    if (!dl || b.x <= a.x || b.y <= a.y) return;
    (void)rounding;   // dashes and rounded corners do not mix; corners are cut
    const float step = dash + gap;
    auto run = [&](ImVec2 p, ImVec2 q) {
        const float dx = q.x - p.x, dy = q.y - p.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len <= 0.0f) return;
        const float ux = dx / len, uy = dy / len;
        for (float t = 0.0f; t < len; t += step) {
            const float e = (t + dash < len) ? t + dash : len;
            dl->AddLine(ImVec2(p.x + ux * t, p.y + uy * t),
                        ImVec2(p.x + ux * e, p.y + uy * e), c, thickness);
        }
    };
    run(a, ImVec2(b.x, a.y));
    run(ImVec2(b.x, a.y), b);
    run(b, ImVec2(a.x, b.y));
    run(ImVec2(a.x, b.y), a);
}

void ChevronDown(ImDrawList* dl, const ImVec2& center, float size, ImU32 c) {
    if (!dl) return;
    const float w = size * 0.5f, h = size * 0.30f;
    dl->AddTriangleFilled(ImVec2(center.x - w, center.y - h),
                          ImVec2(center.x + w, center.y - h),
                          ImVec2(center.x,     center.y + h), c);
}

// ── Stepper ──────────────────────────────────────────────────────────────────
bool Stepper(const char* id, int* v, int step, int lo, int hi, float width,
             bool thousands, const char* suffix, float height) {
    if (!v) return false;
    const float h  = (height > 0.0f) ? height : ImGui::GetFrameHeight();
    const float bw = h;                      // square end caps
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* f = fonts::Body ? fonts::Body : ImGui::GetFont();

    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + width, p.y + h);

    // The two end caps are submitted FIRST so they win the hover test over the
    // whole-well item behind them — the same rule the seat rows follow.
    bool changed = false;
    auto cap = [&](const char* cid, float x, int delta, bool enabled) -> float {
        ImGui::SetCursorScreenPos(ImVec2(x, p.y));
        ImGui::InvisibleButton(cid, ImVec2(bw, h));
        const bool hot = enabled && ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        // Auto-repeat would be nice here; a plain click is what the mockup does
        // and what a bounded value of this size actually needs.
        if (hot && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            const int nv = *v + delta;
            *v = nv < lo ? lo : (nv > hi ? hi : nv);
            changed = true;
            ClickSound();
        }
        {
            const float cap_pr = Press(ImGui::GetItemID(),
                                       hot && ImGui::IsItemClicked(ImGuiMouseButton_Left),
                                       hot && ImGui::IsItemActive());
            if (cap_pr > 0.0f)
                dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + bw, p.y + h),
                                  FeelGHi(0.16f * cap_pr), S(3.0f));
        }
        return Anim(ImGui::GetItemID(), hot);
    };
    const float tl = cap("##dec", p.x,            -step, *v > lo);
    const float tr = cap("##inc", q.x - bw,       +step, *v < hi);

    // The well itself, submitted last so it takes the leftover area for layout
    // without stealing the caps' clicks.
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width, h));

    dl->AddRectFilled(p, q, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));
    dl->AddRect(p, q, theme::U32(theme::HEX_DP_GOLD, 0.25f), S(3.0f), 0, S(1.0f));

    // Cap washes and their separators.
    const ImU32 wash = theme::U32(theme::HEX_DP_GOLD, 0.14f);
    if (tl > 0.0f)
        dl->AddRectFilled(ImVec2(p.x + S(1.0f), p.y + S(1.0f)),
                          ImVec2(p.x + bw, q.y - S(1.0f)),
                          (wash & 0x00FFFFFF) | ((ImU32)(0x24 * tl) << 24),
                          S(3.0f), ImDrawFlags_RoundCornersLeft);
    if (tr > 0.0f)
        dl->AddRectFilled(ImVec2(q.x - bw, p.y + S(1.0f)),
                          ImVec2(q.x - S(1.0f), q.y - S(1.0f)),
                          (wash & 0x00FFFFFF) | ((ImU32)(0x24 * tr) << 24),
                          S(3.0f), ImDrawFlags_RoundCornersRight);
    dl->AddLine(ImVec2(p.x + bw, p.y + S(3.0f)), ImVec2(p.x + bw, q.y - S(3.0f)),
                theme::U32(theme::HEX_DP_GOLD, 0.15f), S(1.0f));
    dl->AddLine(ImVec2(q.x - bw, p.y + S(3.0f)), ImVec2(q.x - bw, q.y - S(3.0f)),
                theme::U32(theme::HEX_DP_GOLD, 0.15f), S(1.0f));

    // Signs. Drawn as rules rather than typed, so they stay optically centred
    // and identical in weight at every scale.
    const float sw = bw * 0.26f, st = S(1.6f);
    const float cy = (p.y + q.y) * 0.5f;
    const ImU32 lc = *v > lo ? LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.95f),
                                       theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), tl)
                             : theme::U32(theme::HEX_DP_GOLD, 0.28f);
    const ImU32 rc = *v < hi ? LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.95f),
                                       theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), tr)
                             : theme::U32(theme::HEX_DP_GOLD, 0.28f);
    const float lx = p.x + bw * 0.5f, rx = q.x - bw * 0.5f;
    dl->AddLine(ImVec2(lx - sw, cy), ImVec2(lx + sw, cy), lc, st);
    dl->AddLine(ImVec2(rx - sw, cy), ImVec2(rx + sw, cy), rc, st);
    dl->AddLine(ImVec2(rx, cy - sw), ImVec2(rx, cy + sw), rc, st);

    // Value, centred between the caps.
    char buf[48];
    if (thousands) {
        char n[24]; std::snprintf(n, sizeof(n), "%d", *v < 0 ? -*v : *v);
        const int len = (int)std::strlen(n);
        int o = 0;
        if (*v < 0 && o + 1 < (int)sizeof(buf)) buf[o++] = '-';
        for (int i = 0; i < len && o + 2 < (int)sizeof(buf); ++i) {
            if (i > 0 && (len - i) % 3 == 0) buf[o++] = ',';
            buf[o++] = n[i];
        }
        buf[o] = 0;
        if (suffix) std::snprintf(buf + o, sizeof(buf) - (size_t)o, "%s", suffix);
    } else {
        std::snprintf(buf, sizeof(buf), "%d%s", *v, suffix ? suffix : "");
    }
    const float tsz = S(15.0f);
    const float tw  = f->CalcTextSizeA(tsz, FLT_MAX, 0.0f, buf).x;
    dl->AddText(f, tsz, ImVec2((p.x + q.x) * 0.5f - tw * 0.5f,
                               cy - tsz * 0.5f),
                theme::U32(theme::HEX_DP_INK, 0.96f), buf);
    ImGui::PopID();
    return changed;
}

// ── Switch ───────────────────────────────────────────────────────────────────
float SwitchHeight() { return S(24.0f); }
float SwitchWidth()  { return S(46.0f); }

bool Switch(const char* id, bool* v) {
    if (!v) return false;
    const float w = SwitchWidth(), h = SwitchHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##sw", ImVec2(w, h));
    const bool hot     = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (clicked) { *v = !*v; ClickSound(); }
    // The knob EASES between the two ends — the animation is the whole point of
    // a switch over a checkbox: it shows you which way it just went.
    const float t  = Anim(ImGui::GetItemID(), *v, 5.0f);
    const float ht = Anim(ImGui::GetItemID() ^ 0x1u, hot);
    const float pr = Press(ImGui::GetItemID(), clicked, ImGui::IsItemActive());
    ImGui::PopID();

    const ImVec2 q(p.x + w, p.y + h);
    const float  r = h * 0.5f;
    // BeginDisabled() multiplies style.Alpha, and this plate is drawn to the DRAW
    // LIST, which does not pick that up on its own — see PlateAlpha. Without it a
    // disabled row's caption dimmed (ImGui drew that) while the switch beside it
    // stayed at full crimson and gold, so the row read as half-disabled. Round 223.
    const float ga = PlateAlpha();

    if (*v) GradientRect(dl, p, q, theme::U32(theme::HEX_DP_RED_T, ga),
                                   theme::U32(theme::HEX_DP_RED_B, ga), r);
    else    dl->AddRectFilled(p, q, theme::U32(theme::HEX_DP_FIELD, ga), r);
    dl->AddRect(p, q, LerpCol(theme::U32(theme::HEX_DP_GOLD, (0.28f + 0.30f * ht) * ga),
                              theme::U32(theme::HEX_DP_GOLD, ga), t), r, 0, S(1.0f));

    // The knob swells slightly under the pointer and squashes while pressed.
    const float kr = (r - S(3.5f)) * (1.0f + 0.10f * ht - 0.14f * pr);
    const float kx = p.x + r + (w - r * 2.0f) * t;
    if (ht > 0.0f)
        dl->AddCircleFilled(ImVec2(kx, p.y + r), kr + S(3.0f),
                            FeelGHi(0.14f * ht * ga), 20);
    dl->AddCircleFilled(ImVec2(kx, p.y + r), kr,
                        theme::U32(*v ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_MUTED,
                                   (*v ? 1.0f : 0.90f) * ga), 20);
    return clicked;
}

// ── Design-port form vocabulary (rounds 185+) ────────────────────────────────

namespace {
ImU32 DpG(float a)   { return theme::U32(theme::HEX_DP_GOLD,    a); }
ImU32 DpGHi(float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); }
ImU32 DpInk(float a) { return theme::U32(theme::HEX_DP_INK,     a); }
ImU32 DpMut(float a) { return theme::U32(theme::HEX_DP_MUTED,   a); }
ImFont* DpBody() { return fonts::Body  ? fonts::Body  : ImGui::GetFont(); }
ImFont* DpHead() { return fonts::Label ? fonts::Label : ImGui::GetFont(); }
} // namespace

// A bounded clamp for the combo's index. Local, because skin has no business
// exposing an int clamp.
namespace { int DpClampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); } }

// The field well every input shares: fill, gold hairline, focus/hover lift.
void DpFieldWell(ImDrawList* dl, ImVec2 a, ImVec2 b, float t, bool focused) {
    // Honours BeginDisabled (PlateAlpha), which every text field and every combo
    // in the game inherits from here. The deck editor greys RACE, TYPE and
    // ATTRIBUTE on a non-monster search and had to paint a black scrim over each
    // one afterwards precisely because the well underneath stayed bright; the
    // card editor's disabled fields had the same tell. Round 223.
    const float ga = PlateAlpha();
    dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_FIELD, ga), S(3.0f));
    if (focused) {
        // The mockup's focus ring: a soft gold halo, not a second border.
        GlowRect(dl, a, b, DpGHi(0.28f * ga), S(4.0f), S(3.0f));
        dl->AddRect(a, b, DpGHi(ga), S(3.0f), 0, S(1.0f));
    } else {
        dl->AddRect(a, b, LerpCol(DpG(0.25f * ga), DpGHi(0.60f * ga), t),
                    S(3.0f), 0, S(1.0f));
    }
}

// Dropdown. ImGui's own combo machinery does the popup — click-outside, z-order
// and keyboard are not worth re-implementing — but the closed box is drawn here
// so it is the mockup's well with a geometric chevron rather than ImGui's frame.
//
// The whole thing is written as an OPEN pair (Begin / Item / End) with DpCombo
// as the convenience wrapper over it, because a dropdown whose rows come from a
// std::vector — the deck editor's DECK list, its REPO and CDB lists — cannot be
// expressed as the `const char* const*` DpCombo takes, and a screen that has to
// drive ImGui's combo itself would otherwise hand-roll the well, the chevron and
// these twenty style pushes a second time. One copy, every caller.
namespace {
struct DpComboFrame {
    ImVec2 p, q;
    float  h    = 0.0f;
    float  t    = 0.0f;
    bool   open = false;
    bool   hot  = false;
    bool   keys = false;       // this one has the arrow keys (see DpComboKeys)
    char   preview[128] = {0};
    char   right[64]    = {0};
};
// Depth 4 is generous: a combo popup cannot contain another combo, so the real
// depth is one. The clamp is here so a mispaired End can never index out.
DpComboFrame g_dpcombo[4];
int          g_dpcombo_n = 0;

// Who has the arrow keys (see DpComboKeys).
bool    g_ck_on    = false;
ImGuiID g_ck_owner = 0;
int     g_ck_frame = 0;        // last frame the owner was drawn
int     g_ck_step  = 0;
bool    g_ck_open  = false;

int ArrowStep() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl || io.KeyAlt || io.KeySuper) return 0;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) return 1;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true))   return -1;
    return 0;
}
}

void DpComboKeys(bool on) { g_ck_on = on; }
int  DpComboStep()        { return g_ck_step; }
bool DpComboWasOpen()     { return g_ck_open; }

// The list's rows show at most this many before the list scrolls.
static constexpr int kDpComboMaxRows = 10;

float DpComboListWidth(const char* const* labels, int count, const char* const* right) {
    float widest = 0.0f;
    for (int i = 0; i < count; ++i) {
        float lw = TrackedTextWidth(DpBody(), S(15.0f), labels[i] ? labels[i] : "", S(0.6f));
        if (right && right[i] && *right[i])
            lw += S(24.0f) + TrackedTextWidth(DpBody(), S(13.0f), right[i], S(0.6f));
        if (lw > widest) widest = lw;
    }
    // ImGui pads a combo list by the frame padding (S(14), DpComboBegin) on
    // each side, and DpComboItem insets its text another S(14) inside the row;
    // plus the scrollbar when the list is long enough to need one.
    float w = widest + S(14.0f) * 4.0f + S(8.0f);
    if (count > kDpComboMaxRows) w += S(12.0f);
    return w;
}

bool DpComboBegin(const char* id, const char* preview, float w, float h,
                  const char* right_text, float list_w, int rows) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + w, p.y + h);

    ImGui::PushID(id);
    // The combo itself is invisible: transparent frame, no arrow, no text. It is
    // here for its BEHAVIOUR only.
    ImGui::PushStyleColor(ImGuiCol_FrameBg,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,  ImVec4(0, 0, 0, 0));
    // Border stays GOLD and the closed frame is silenced with FrameBorderSize
    // instead. Pushing Border transparent — which is what this did — also
    // silenced the POPUP's border, because the popup window is opened while
    // these pushes are live: the dropdown had no box-rim at all.
    ImGui::PushStyleColor(ImGuiCol_Border,         theme::Col(theme::HEX_DP_GOLD, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_Text,           ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg,
                          theme::Col(theme::HEX_DP_MENU, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Header,         theme::Col(theme::HEX_DP_GOLD, 0.16f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,  theme::Col(theme::HEX_DP_GOLD, 0.12f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,   theme::Col(theme::HEX_DP_GOLD, 0.22f));
    // The list scrolls when there are more rows than fit, and ImGui's stock
    // scrollbar is a blue that belongs to no part of this game.
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,          ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,   0.0f);
    float cpad = (h - ImGui::GetFontSize()) * 0.5f;
    if (cpad < S(2.0f)) cpad = S(2.0f);   // never negative, whatever the font is
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(14.0f), cpad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(0, S(4.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,    S(12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,    S(3.0f));

    ImGui::SetNextItemWidth(w);
    // The open list's size. Left to ImGui it is exactly the box's width (the
    // rows' text is drawn by hand, so it never counts toward the popup's size)
    // and about eight lines of the CURRENT font tall — four of our S(34) rows.
    // In the deck editor's quarter-column filters that left "Cat", "Mon",
    // "Spe" beside a scrollbar. Wide enough for the longest row, capped so a
    // long file name cannot cross the whole screen; ImGui moves the list left
    // when it would run off the window.
    {
        // A list that fits in kDpComboMaxRows gets the height of its rows plus
        // a few pixels: ImGui's own fit rounds a hair under the content and
        // showed a scrollbar on a four-row list. A longer or unknown one stops
        // at kDpComboMaxRows and scrolls.
        const bool  fits = rows > 0 && rows <= kDpComboMaxRows;
        const float minw = std::min(std::max(w, list_w), S(560.0f));
        const float pad  = S(4.0f) * 2.0f + S(4.0f);
        const float minh = fits ? DpComboItemHeight() * (float)rows + pad : 0.0f;
        const float maxh = fits ? minh : DpComboItemHeight() * (float)kDpComboMaxRows + pad;
        ImGui::SetNextWindowSizeConstraints(ImVec2(std::max(w, minw), minh),
                                            ImVec2(FLT_MAX, maxh));
    }
    // The list eases in (~110ms) instead of appearing between two frames. The
    // alpha is pushed only around the popup itself: the closed box below is
    // drawn with explicit colours and reads style.Alpha for the disabled look,
    // so it must not inherit this.
    const ImGuiID ck = ImGui::GetID("##c") ^ 0xC0B0u;
    const float   ca = Anim(ck, g_anim_store.GetBool(ck ^ 1u, false), 7.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.25f + 0.75f * ca));
    const bool open = ImGui::BeginCombo("##c", preview ? preview : "",
                                        ImGuiComboFlags_NoArrowButton);
    const bool was_open = g_anim_store.GetBool(ck ^ 1u, false);
    g_anim_store.SetBool(ck ^ 1u, open);
    // Opening it takes the arrow keys, and it keeps them (clicking a card in the deck
    // is not a reason to lose them) until another one is opened, or for a frame it is
    // not drawn at all: a folded section, another screen.
    if (g_ck_on) {
        const int fr = ImGui::GetFrameCount();
        if (g_ck_owner == ck && fr - g_ck_frame > 1) g_ck_owner = 0;
        if (open && !was_open) g_ck_owner = ck;
    }
    if (g_ck_owner == ck) g_ck_frame = ImGui::GetFrameCount();
    if (!open) ImGui::PopStyleVar();        // open: popped in DpComboEnd, after EndCombo
    const bool hot  = ImGui::IsItemHovered();
    const float t   = Anim(ImGui::GetItemID(), hot || open);
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    if (open) {
        // The rows are drawn with real Selectables so keyboard and hover come
        // for free; only the type is ours.
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(15.0f)));
    }

    const int i = (g_dpcombo_n < 4) ? g_dpcombo_n : 3;
    DpComboFrame& f = g_dpcombo[i];
    f.p = p; f.q = q; f.h = h; f.t = t; f.open = open; f.hot = hot;
    f.keys = g_ck_on && g_ck_owner == ck;
    std::snprintf(f.preview, sizeof(f.preview), "%s", preview ? preview : "");
    std::snprintf(f.right,   sizeof(f.right),   "%s", right_text ? right_text : "");
    ++g_dpcombo_n;
    return open;
}

float DpComboItemHeight() { return S(34.0f); }

bool DpComboItem(int idx, const char* label, bool selected,
                 const char* right, bool divider) {
    const float rowh = DpComboItemHeight();
    ImGui::PushID(idx);
    const ImVec2 ip = ImGui::GetCursorScreenPos();
    const bool picked = ImGui::Selectable("##it", selected, 0, ImVec2(0, rowh));
    const bool ih = ImGui::IsItemHovered();
    ImDrawList* pd = ImGui::GetWindowDrawList();
    const float iw = ImGui::GetItemRectSize().x;
    TrackedText(pd, DpBody(), S(15.0f),
                ImVec2(ip.x + S(14.0f), ip.y + (rowh - S(15.0f)) * 0.5f),
                ih ? DpGHi(1.0f) : DpInk(1.0f), label ? label : "", S(0.6f));
    if (right && *right) {
        const float rw = TrackedTextWidth(DpBody(), S(13.0f), right, S(0.6f));
        TrackedText(pd, DpBody(), S(13.0f),
                    ImVec2(ip.x + iw - S(14.0f) - rw, ip.y + (rowh - S(13.0f)) * 0.5f),
                    DpMut(1.0f), right, S(0.6f));
    }
    if (divider)
        pd->AddLine(ImVec2(ip.x, ip.y + rowh), ImVec2(ip.x + iw, ip.y + rowh),
                    DpG(0.12f), S(1.0f));
    ImGui::PopID();
    return picked;
}

void DpComboEnd() {
    if (g_dpcombo_n <= 0) return;          // mispaired call — do nothing rather
                                           // than unbalance ImGui's stacks
    int i = --g_dpcombo_n;
    if (i > 3) i = 3;
    DpComboFrame& f = g_dpcombo[i];

    if (f.open) {
        ImGui::PopFont();
        ImGui::PopStyleColor();
        ImGui::EndCombo();
        ImGui::PopStyleVar();               // the popup's fade (see DpComboBegin)
    }
    ImGui::PopStyleVar(7);
    ImGui::PopStyleColor(13);
    ImGui::PopID();

    g_ck_open = f.open;
    g_ck_step = 0;
    if (f.keys && !f.open && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
        !(ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        g_ck_step = ArrowStep();

    // Now the box, over the invisible widget.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DpFieldWell(dl, f.p, f.q, f.t, f.keys);

    // Work out where the chevron sits FIRST, because that is what bounds the
    // caption. (It used to be worked out after the caption was already drawn,
    // which is why a long one — "Sort: Standard", a repo folder, a .cdb
    // filename — ran straight under the chevron and out of the well.)
    // The left inset scales down on a narrow box. S(14) is right for a combo
    // that is half a dialog wide and is a sixth of the whole well once four of
    // them share a column — room the caption needs more than the margin does.
    const float boxw = f.q.x - f.p.x;
    float lpad = S(14.0f);
    if (lpad > boxw * 0.10f) lpad = boxw * 0.10f;
    if (lpad < S(5.0f))      lpad = S(5.0f);
    float chev_x = f.q.x - S(16.0f);
    float right_w = 0.0f;
    const float rsz = S(13.0f);
    if (f.right[0]) {
        right_w = TrackedTextWidth(DpBody(), rsz, f.right, S(0.6f));
        chev_x  = f.q.x - S(14.0f) - right_w - S(16.0f);
    }

    // The caption FITS. A combo's width is decided by the column it lives in and
    // its options come from disk — repo folders, .cdb filenames — so no fixed
    // type size can be guaranteed to clear the chevron. Shrink to fit, with a
    // floor: past S(11.5) the caption stops being readable and clipping would be
    // the more honest failure.
    float vsz = S(16.0f);
    const float room = (chev_x - S(6.0f)) - (f.p.x + lpad);
    if (room > 0.0f) {
        const float natural = TrackedTextWidth(DpBody(), vsz, f.preview, S(0.6f));
        if (natural > room) {
            vsz *= room / natural;
            const float floor_sz = S(11.5f);
            if (vsz < floor_sz) vsz = floor_sz;
        }
    }
    // ...and it CLIPS, as well as shrinking. The shrink has a floor, and at a
    // quarter-column width a caption can still be wider than the well at that
    // floor — which is what Aimer's round-222 screenshot caught: "ATTRIBUTE" drawn
    // straight across the gold rim and out the other side. A clip rect ending at
    // the chevron makes the overflow disappear BEHIND the box instead, which is
    // the failure he asked for ("the remainder can clip behind and not be seen in
    // the boxes obviously") and the only one that cannot look broken.
    // A value cut off behind the chevron shows in full on hover.
    if (f.hot && !f.open && room > 0.0f &&
        TrackedTextWidth(DpBody(), vsz, f.preview, S(0.6f)) > room + S(1.0f))
        ImGui::SetTooltip("%s", f.preview);
    dl->PushClipRect(ImVec2(f.p.x + S(2.0f), f.p.y),
                     ImVec2(chev_x - S(4.0f), f.q.y), true);
    TrackedText(dl, DpBody(), vsz,
                ImVec2(f.p.x + lpad, f.p.y + (f.h - vsz) * 0.5f),
                DpInk(0.98f), f.preview, S(0.6f));
    dl->PopClipRect();
    if (f.right[0])
        TrackedText(dl, DpBody(), rsz,
                    ImVec2(f.q.x - S(14.0f) - right_w, f.p.y + (f.h - rsz) * 0.5f),
                    DpMut(1.0f), f.right, S(0.6f));

    ChevronDown(dl, ImVec2(chev_x, (f.p.y + f.q.y) * 0.5f), S(9.0f),
                LerpCol(DpG(1.0f), DpGHi(1.0f), f.t));
}

bool DpCombo(const char* id, int* v, const char* const* items, int count,
             float w, float h, const char* const* right_text,
             const char* caption) {
    if (!v || count <= 0) return false;
    *v = DpClampi(*v, 0, count - 1);
    bool changed = false;
    // `caption` is the CLOSED box's text only; the list still shows items[0] in
    // full. That split exists because the two have completely different amounts
    // of room: the deck editor's filter combos are a quarter of a narrow column
    // wide and self-label while they sit at "All", so the closed box says CATEG
    // and ATTRI while the row you open reads Category and Attribute.
    const char* preview = (caption && *caption && *v == 0) ? caption : items[*v];
    if (DpComboBegin(id, preview, w, h,
                     right_text ? right_text[*v] : nullptr,
                     DpComboListWidth(items, count, right_text), count)) {
        bool moved = false;
        if (g_ck_on) {
            const int nv = DpClampi(*v + ArrowStep(), 0, count - 1);
            if (nv != *v) { *v = nv; changed = moved = true; }
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
                ImGui::CloseCurrentPopup();
        }
        for (int i = 0; i < count; ++i) {
            if (DpComboItem(i, items[i], i == *v,
                            right_text ? right_text[i] : nullptr, i + 1 < count)) {
                *v = i; changed = true;
            }
            if (i == *v) ImGui::SetItemDefaultFocus();
            if (moved && i == *v) ImGui::SetScrollHereY(0.5f);
        }
    }
    DpComboEnd();
    const int nv = DpClampi(*v + g_ck_step, 0, count - 1);
    if (nv != *v) { *v = nv; changed = true; }
    return changed;
}

// A text field in the mockup's well. ImGui owns the caret and selection; the
// frame is ours.
bool DpTextField(const char* id, char* buf, size_t cap, float w, float h,
                 ImGuiInputTextFlags flags, const char* hint, bool dim) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + w, p.y + h);

    ImGui::PushID(id);
    // ── The typed text is sized from the FIELD, not from the ambient font ─────
    //
    // It inherited whatever the screen happened to push — S(14) in the card
    // maker — so a 34-point-tall well held 14-point type with a wall of padding
    // above and below it. Aimer: "the typing font size is ridiculously small."
    //
    // Derived from the well's own height, which is what a field's type should
    // track: a taller box is a more important field. Pushed BEFORE the padding
    // is computed below, so the vertical centring uses the size actually drawn.
    // 0.50, not 0.46: the wells got snugger across the screens (Aimer: "tons of
    // extra padding and overheight sized UI"), and a fixed ratio would have taken
    // the typed text down with them. A half-height glyph in a well leaves a
    // quarter of the box as padding above and below, which is the tightest a
    // field can read without the descenders touching the rim.
    float tsz = h * 0.50f;
    if (tsz < S(13.0f)) tsz = S(13.0f);
    if (tsz > S(22.0f)) tsz = S(22.0f);
    ImGui::PushFont(nullptr, theme::FS(tsz));

    // The well is drawn BEFORE the widget, not after.
    //
    // InputText renders its own text into this same draw list during its call,
    // so a filled rect submitted afterwards paints over the glyphs — the field
    // looks empty and the caret vanishes. Hover and focus are therefore worked
    // out without an item to ask: the rect against the mouse, and the id against
    // ImGui's active id. Both are exact, and neither needs the widget to exist
    // yet.
    // Focus comes from LAST frame, kept in the window's own state storage:
    // ImGui::GetActiveID() lives in imgui_internal.h and this file has no
    // business reaching in there for one bool. A frame of lag on a focus ring is
    // not visible; a dependency on ImGui's internals is a thing that breaks on
    // the next upgrade.
    const ImGuiID fid   = ImGui::GetID("##t");
    ImGuiStorage* st    = ImGui::GetStateStorage();
    const bool    focus = st->GetBool(fid, false);
    const bool    hover = ImGui::IsMouseHoveringRect(p, q);
    DpFieldWell(dl, p, q, Anim(fid, hover), focus);

    ImGui::PushStyleColor(ImGuiCol_FrameBg,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,  ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,         ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text,
        theme::Col(dim ? theme::HEX_DP_MUTED : theme::HEX_DP_INK, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, theme::Col(theme::HEX_DP_GOLD, 0.30f));
    float tpad = (h - ImGui::GetFontSize()) * 0.5f;
    if (tpad < S(2.0f)) tpad = S(2.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(13.0f), tpad));
    ImGui::SetNextItemWidth(w);
    // The widget's own return is what carries ImGuiInputTextFlags_EnterReturnsTrue
    // back to the caller — the deck editor's search box runs on Enter — so it is
    // passed through rather than dropped on the floor.
    bool submitted;
    if (hint && *hint) submitted = ImGui::InputTextWithHint("##t", hint, buf, cap, flags);
    else               submitted = ImGui::InputText("##t", buf, cap, flags);
    st->SetBool(fid, ImGui::IsItemActive());
    if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(6);
    ImGui::PopFont();
    ImGui::PopID();
    return submitted;
}


void DpPanel(ImDrawList* dl, const ImVec2& a, const ImVec2& b) {
    if (!dl || b.x <= a.x || b.y <= a.y) return;
    const float h   = b.y - a.y;
    const float mid = a.y + h * 0.45f;   // where the gradient's middle stop sits

    // Body. Two flat caps carry the rounded corners; the two gradients between
    // them are inset past the radius so a multi-colour rect (which cannot round)
    // never shows a square corner outside the cap.
    dl->AddRectFilled(a, ImVec2(b.x, mid), theme::U32(theme::HEX_DP_PANEL_T, 1.0f),
                      S(4.0f), ImDrawFlags_RoundCornersTop);
    dl->AddRectFilledMultiColor(ImVec2(a.x, a.y + S(4.0f)), ImVec2(b.x, mid),
                                theme::U32(theme::HEX_DP_PANEL_T, 1.0f),
                                theme::U32(theme::HEX_DP_PANEL_T, 1.0f),
                                theme::U32(theme::HEX_DP_PANEL_M, 1.0f),
                                theme::U32(theme::HEX_DP_PANEL_M, 1.0f));
    dl->AddRectFilled(ImVec2(a.x, mid), b, theme::U32(theme::HEX_DP_PANEL_B, 1.0f),
                      S(4.0f), ImDrawFlags_RoundCornersBottom);
    dl->AddRectFilledMultiColor(ImVec2(a.x, mid), ImVec2(b.x, b.y - S(4.0f)),
                                theme::U32(theme::HEX_DP_PANEL_M, 1.0f),
                                theme::U32(theme::HEX_DP_PANEL_M, 1.0f),
                                theme::U32(theme::HEX_DP_PANEL_B, 1.0f),
                                theme::U32(theme::HEX_DP_PANEL_B, 1.0f));

    // ── The rim: ONE gold line, and a dark seat under it ─────────────────────
    //
    // This was FIVE concentric lines — a seat, the gold rim, a gold-hi
    // highlight, a dark shadow, and the mockup's inset hairline nine points in.
    // Together they read as a stack of borders rather than as an edge, and the
    // innermost one ran ACROSS the content near the corners, which is Aimer's
    // "way too many gold lines and they clip into stuff".
    //
    // Round 186 asked for a PROMINENT rim and got a bevel; prominence is the
    // stroke's weight, not the number of strokes beside it. One 2.6-point gold
    // line on a dark seat, with the glow outside it, is the same rim with four
    // fewer things happening.
    //
    // Drawn under a widened clip: a rect at exactly a..b is halved or dropped by
    // ImGui's own clip (rounds 177 and 186).
    {
        const float bleed = S(10.0f);
        dl->PushClipRect(ImVec2(a.x - bleed, a.y - bleed),
                         ImVec2(b.x + bleed, b.y + bleed), false);
        // Half the reach and a little under two-thirds the strength it had. A
        // panel rim is a hairline with a hint of light behind it, not a lamp;
        // S(8) of spread at 0.30 put a visible gold wash S(16) out from every
        // panel edge, and with three panels side by side those washes met in the
        // gaps between them.
        GlowRect(dl, a, b, DpG(0.18f), S(4.0f), S(4.0f));
        dl->AddRect(a, b, theme::U32(theme::HEX_DP_PANEL_B, 1.0f), S(4.0f), 0, S(1.0f));
        dl->AddRect(ImVec2(a.x + S(1.0f), a.y + S(1.0f)),
                    ImVec2(b.x - S(1.0f), b.y - S(1.0f)),
                    DpG(1.0f), S(4.0f), 0, S(2.6f));
        dl->PopClipRect();
    }
}

float DpCheckHeight()               { return S(26.0f); }
// ── Escape ownership ─────────────────────────────────────────────────────────
namespace { bool g_escape_claimed = false; }
void ClaimEscape()      { g_escape_claimed = true; }
bool EscapeClaimed()    { return g_escape_claimed; }
void ResetEscapeClaim() { g_escape_claimed = false; }

// ── The design-port modal ────────────────────────────────────────────────────
bool DpModalBegin(const char* id, bool& open, float w, float sw, float sh,
                  float* body_w, bool escape_closes) {
    // Every dialog eases in: it fades up and settles a few points downward into
    // place over ~150ms, and the dim behind it deepens with it, instead of the
    // whole thing appearing between two frames.
    const ImGuiID mkey = ImGui::GetID(id) ^ 0x4D0Du;
    if (!open) { g_anim_store.SetFloat(mkey, 0.0f); return false; }
    const float mt = Anim(mkey, true, 4.6f);
    const float me = 1.0f - (1.0f - mt) * (1.0f - mt);
    const float padx = S(24.0f);
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    ImGui::SetNextWindowPos(ImVec2(sw * 0.5f, sh * 0.5f - (1.0f - me) * S(16.0f)), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    // The window itself is transparent and borderless: DpPanel draws the body
    // and the rim, so every modal in the game is the same object at different
    // sizes.
    ImGui::PushStyleColor(ImGuiCol_WindowBg,         ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,           ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0, 0, 0.66f * me));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.15f + 0.85f * me));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(padx, S(20.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(S(10.0f), S(11.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool vis = ImGui::BeginPopupModal(id, nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    if (!vis) {
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(3);
        // ImGui closed it under us (a click on another modal, a focus loss):
        // drop the flag too, or it re-opens next frame.
        open = false;
        return false;
    }
    // The panel is drawn from the window rect, which AlwaysAutoResize only
    // knows AFTER the content is submitted — so it is drawn from LAST frame's
    // size, which is what every auto-resizing design-port panel does. A
    // one-frame-stale rim on a modal that fades in is invisible.
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        DpPanel(ImGui::GetWindowDrawList(), wp, ImVec2(wp.x + ws.x, wp.y + ws.y));
    }
    if (escape_closes && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        open = false;
        ImGui::CloseCurrentPopup();
        ClaimEscape();
    }
    *body_w = w - padx * 2.0f;
    return true;
}

void DpModalClose(bool& open) { open = false; ImGui::CloseCurrentPopup(); }

void DpModalEnd() {
    ImGui::EndPopup();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(3);
}

int DpModalFoot(float body_w, const char* ghost, const char* plate) {
    DpRule(body_w);
    ImGui::Dummy(ImVec2(body_w, S(2.0f)));
    const float bh  = DpButtonH();
    const float gap = S(10.0f);
    const float gw  = (body_w - gap) * 0.40f;
    int r = 0;
    if (DpButton("##mghost", ghost, gw, bh, false)) r = -1;
    ImGui::SameLine(0, gap);
    if (DpButton("##mplate", plate, body_w - gw - gap, bh, true)) r = 1;
    return r;
}


void DpModalLabel(float body_w, const char* text) {
    const ImVec2 lp = ImGui::GetCursorScreenPos();
    ImFont* lf = fonts::Body ? fonts::Body : ImGui::GetFont();
    ImGui::GetWindowDrawList()->AddText(lf, S(12.0f), lp,
                                        theme::U32(theme::HEX_DP_MUTED, 1.0f), text);
    ImGui::Dummy(ImVec2(body_w, S(13.0f)));
}

float DpFieldH()      { return S(34.0f); }
float DpFieldHDense() { return S(24.0f); }
float DpButtonH()     { return S(34.0f); }
float DpFootH()       { return S(42.0f); }

float DpCheckWidth(const char* label) {
    char up[48]; UpperCaption(label, up, sizeof(up));
    return S(15.0f) + S(9.0f) + TrackedTextWidth(DpBody(), S(12.0f), up, S(1.6f));
}

static bool DpCheckOn(ImDrawList* dl, ImVec2 p, const char* id, const char* label,
                      bool* v, float h);

bool DpCheck(const char* id, const char* label, bool* v, float h) {
    return DpCheckOn(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), id, label, v, h);
}

// The tick box drawn on a given list at a given place: DpPrompt paints on the
// foreground list, which a window's own list would sit under.
static bool DpCheckOn(ImDrawList* dl, ImVec2 p, const char* id, const char* label,
                      bool* v, float h) {
    if (!v) return false;
    if (h <= 0.0f) h = DpCheckHeight();
    const float  w = DpCheckWidth(label);
    ImGui::SetCursorScreenPos(p);

    // ONE item for the box and the caption together. A 15-pixel square is a
    // cruel click target on its own, and the word beside it is what the eye
    // aims at anyway.
    ImGui::PushID(id);
    ImGui::InvisibleButton("##c", ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const bool hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const float ht = Anim(ImGui::GetItemID(), hot);
    const float pr = Press(ImGui::GetItemID(), hit, ImGui::IsItemActive());
    ImGui::PopID();
    if (hit) { *v = !*v; ClickSound(); }

    const float bx = S(15.0f);
    const ImVec2 ba(p.x, p.y + (h - bx) * 0.5f), bb(ba.x + bx, ba.y + bx);
    dl->AddRectFilled(ba, bb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(2.0f));
    if (ht > 0.0f) dl->AddRectFilled(ba, bb, DpGHi(0.10f * ht), S(2.0f));
    dl->AddRect(ba, bb, DpG(0.45f + 0.45f * ht), S(2.0f), 0, S(1.0f));
    PressFx(dl, ba, bb, pr, S(2.0f), 1.0f);
    if (*v) {
        // ONE polyline, not two AddLine calls.
        //
        // Two lines are two independent quads, each with a butt cap, so at the
        // elbow the outer corner is simply missing — a notch in the fold of the
        // tick that gets wider with thickness and with UI scale. Aimer: "there is a
        // divit gap where the two lines meet on the checkmark and i want it to be
        // one line like a proper checkmark."
        //
        // AddPolyline joins its segments, which is the whole difference: the
        // corner is mitred and the stroke reads as one continuous mark. The
        // three points are unchanged, so the tick is the same tick.
        const ImU32 c = DpGHi(1.0f);
        const ImVec2 tick[3] = {
            ImVec2(ba.x + bx * 0.22f, ba.y + bx * 0.52f),
            ImVec2(ba.x + bx * 0.44f, ba.y + bx * 0.76f),
            ImVec2(ba.x + bx * 0.82f, ba.y + bx * 0.22f),
        };
        dl->AddPolyline(tick, 3, c, ImDrawFlags_None, S(2.0f));
    }
    const float lsz = S(12.0f);
    char up[48]; UpperCaption(label, up, sizeof(up));
    TrackedText(dl, DpBody(), lsz, ImVec2(bb.x + S(9.0f), ba.y + (bx - lsz) * 0.5f),
                hot ? DpGHi(1.0f) : DpMut(1.0f), up, S(1.6f));
    return hit;
}

void DpSectionHead(float w, const char* text, const char* right, float scale) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (scale <= 0.0f) scale = 1.0f;
    // `scale` shrinks the TITLE and the band it costs, not the readout beside it.
    // The deck editor's search column passes 0.8 — Aimer, round 221: "we can shrink
    // the words 'Card Search' and 'Results' in that area too by about 20% which
    // will also make more space" — and in a column where every row saved is a row
    // of results gained, the two headings are the least load-bearing type on it.
    // Every other caller keeps 1.0, so the rest of the design port is untouched.
    const float sz  = S(16.25f) * scale;   // the mockup's 13, +25% (round 187)
    const float rsz = S(13.0f);   // the readout is a VALUE; it stays put
    char up[64]; UpperCaption(text, up, sizeof(up));
    TrackedText(dl, DpHead(), sz, p, DpG(1.0f), up, S(3.1f) * scale);
    if (right && *right) {
        char ru[64]; UpperCaption(right, ru, sizeof(ru));
        const float rw = TrackedTextWidth(DpBody(), rsz, ru, S(1.3f));
        TrackedText(dl, DpBody(), rsz, ImVec2(p.x + w - rw, p.y + (sz - rsz) * 0.5f),
                    DpMut(1.0f), ru, S(1.3f));
    }
    // 1.15, not 1.25: the heading's own cap height plus a breath. The extra
    // tenth was a blank band under every section title in every design-port
    // screen, and it bought nothing that the rhythm between items does not.
    ImGui::Dummy(ImVec2(w, sz * 1.15f));
}

void DpRule(float w) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddRectFilledMultiColor(p, ImVec2(p.x + w, p.y + S(1.0f)),
                                DpG(0.40f), DpG(0.05f), DpG(0.05f), DpG(0.40f));
    ImGui::Dummy(ImVec2(w, S(1.0f)));
}

// The face DpButton drew last (it rises on hover and sinks when pressed), for a
// caller that draws its own glyph on an unlabelled plate. See DpLastButtonFace.
static ImVec2 g_dp_face_p, g_dp_face_q;

bool DpButton(const char* id, const char* label, float w, float h, bool primary) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 q0(p0.x + w, p0.y + h);

    ImGui::PushID(id);
    ImGui::InvisibleButton("##b", ImVec2(w, h));
    const bool hot     = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const bool held    = ImGui::IsItemActive();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const ImGuiID iid = ImGui::GetItemID();
    const float t  = Anim(iid, hot);
    const float pr = Press(iid, clicked, held);
    HoverEdge(iid, hot);
    if (clicked) ClickSound();
    ImGui::PopID();

    // ── A plate that sits ON the panel ───────────────────────────────────────
    // The button is a raised key: it rests a couple of points above the surface
    // (its shadow shows beneath it), RISES a little as the pointer arrives, and
    // is pushed down flush onto the surface when pressed. That travel is what makes
    // it read as something to click rather than as a labelled outline.
    const float rest = S(2.0f);                        // height above the panel
    const float rise = rest + S(1.2f) * t * (1.0f - pr);
    const float dy   = -rise * (1.0f - pr) + S(0.5f) * pr;
    const ImVec2 p(p0.x, p0.y + rest + dy);
    const ImVec2 q(q0.x, q0.y + dy);
    {
        // Only a soft shadow under it, fading downward — no solid base. There
        // used to be a "lip": a plate the button's own size and shape, under it.
        // As the button rose on hover that plate showed below it as a second
        // copy of the button. Aimer: "you can see another copy of the button
        // underneath". The lift reads from the shadow lengthening instead.
        const float ga0 = ImGui::GetStyle().Alpha;
        const float sh_top = q.y - S(2.0f);
        const float sh_bot = q.y + S(1.5f) + (rise - rest) * 1.5f + (1.0f - pr) * S(1.5f);
        const int   sa = (int)(95.0f * (1.0f - pr * 0.7f) * ga0);
        if (sa > 0 && sh_bot > sh_top)
            dl->AddRectFilledMultiColor(ImVec2(p0.x + S(3.0f), sh_top), ImVec2(q0.x - S(3.0f), sh_bot),
                                        IM_COL32(0, 0, 0, sa), IM_COL32(0, 0, 0, sa),
                                        IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
    }

    // BeginDisabled() multiplies style.Alpha, and these plates are drawn to the
    // draw list, so they have to read it themselves — the same rule the older
    // Form* plates follow (see PlateAlpha).
    const float ga = ImGui::GetStyle().Alpha;
    if (primary) {
        // ── The glow is a HOVER response, not part of the button ─────────────
        // It was 0.18 alpha at rest over S(9) of spread, so every primary plate
        // in the game — SEARCH, CONFIRM, SAVE — sat inside a permanent gold
        // haze S(18) across. Aimer: "an immensely ugly multi layered glow on the
        // search button ... the bad glow is also on the confirm button."
        //
        // Two things were wrong. It never turned off, so it read as a smear the
        // button was painted on rather than as light; and at S(9) it reached far
        // enough to be clipped by whatever child window the button sat in, which
        // cut the halo off square on one side and is where "multi layered" comes
        // from — a stack of rings with their ends chopped.
        //
        // Zero at rest, S(4) of reach when hovered. The plate itself is what the
        // eye should find; the rim brightening on hover already says it is live.
        if (t > 0.0f) GlowRect(dl, p, q, DpG(0.24f * t * ga), S(4.0f), S(3.0f));
        GradientRect(dl, p, q, theme::U32(theme::HEX_DP_RED_T, ga),
                     theme::U32(theme::HEX_DP_RED_B, ga), S(3.0f));
        dl->AddLine(ImVec2(p.x + S(2.0f), p.y + S(1.0f)),
                    ImVec2(q.x - S(2.0f), p.y + S(1.0f)),
                    IM_COL32(255, 255, 255, (int)(34 * ga)), S(1.0f));
        // Hover gloss: the upper half catches a little light as the pointer
        // arrives, so the plate brightens as a surface instead of only at its rim.
        if (t > 0.0f && h > S(12.0f)) {
            const ImU32 hi = IM_COL32(255, 255, 255, (int)(26.0f * t * (1.0f - pr) * ga));
            const ImU32 z  = IM_COL32(255, 255, 255, 0);
            dl->AddRectFilledMultiColor(ImVec2(p.x + S(2.0f), p.y + S(2.0f)),
                                        ImVec2(q.x - S(2.0f), p.y + (q.y - p.y) * 0.58f),
                                        hi, hi, z, z);
        }
        dl->AddRect(p, q, LerpCol(DpG(ga), DpGHi(ga), t), S(3.0f), 0, S(1.0f));
    } else {
        // A real face, not an outline: a dark plate a shade lighter than the
        // panel at the top and darker at the bottom, with a hairline of light
        // along its upper edge.
        GradientRect(dl, p, q, IM_COL32(66, 30, 33, (int)(245 * ga)),
                     IM_COL32(34, 14, 17, (int)(245 * ga)), S(3.0f));
        dl->AddLine(ImVec2(p.x + S(2.0f), p.y + S(1.0f)),
                    ImVec2(q.x - S(2.0f), p.y + S(1.0f)),
                    IM_COL32(255, 235, 200, (int)((22.0f + 26.0f * t) * ga)), S(1.0f));
        if (t > 0.0f) dl->AddRectFilled(p, q, DpGHi(0.10f * t * ga), S(3.0f));
        dl->AddRect(p, q, LerpCol(DpG(0.55f * ga), DpGHi(ga), t), S(3.0f), 0, S(1.0f));
    }
    if (pr > 0.0f) {
        dl->AddRectFilled(p, q, IM_COL32(0, 0, 0, (int)(52.0f * pr * ga)), S(3.0f));
        if (!held) {
            const float out = S(3.0f) * (1.0f - pr);
            dl->AddRect(ImVec2(p.x - out, p.y - out), ImVec2(q.x + out, q.y + out),
                        DpGHi(0.50f * pr * ga), S(3.0f) + out, 0, S(1.0f));
        }
    }
    // The label FITS, and then it CLIPS. The plate's width comes from the
    // layout and the caption from the caller, and until round 223 nothing
    // reconciled the two: tw was computed only to centre the text, never compared
    // with w, with no clip rect and no shrink. So "CONFIRM RESET" in the docked
    // settings panel ran out through both gold rims. Every sibling already did
    // one or the other — DpComboEnd shrinks and clips, DpSeg falls back to
    // FitTextOneLine — and settings_overlay hand-rolled a ghost button twenty
    // lines above that call site purely so it could measure the caption itself
    // and swap in a shorter word. This is that logic, once, where it belongs.
    float tsz = S(14.0f);
    char up[48]; UpperCaption(label, up, sizeof(up));
    {
        const float room = w - S(16.0f);
        const float nat  = TrackedTextWidth(DpHead(), tsz, up, S(2.8f));
        if (nat > room && nat > 0.0f) {
            tsz *= room / nat;
            const float floor_sz = S(10.5f);   // past this, clipping is honester
            if (tsz < floor_sz) tsz = floor_sz;
        }
    }
    const float tw = TrackedTextWidth(DpHead(), tsz, up, S(2.8f));
    dl->PushClipRect(ImVec2(p.x + S(2.0f), p.y), ImVec2(q.x - S(2.0f), q.y), true);
    TrackedText(dl, DpHead(), tsz,
                ImVec2((p.x + q.x) * 0.5f - tw * 0.5f, p.y + ((q.y - p.y) - tsz) * 0.5f),
                primary ? DpInk(ga) : LerpCol(DpInk(0.92f * ga), DpGHi(ga), t), up, S(2.8f));
    dl->PopClipRect();
    g_dp_face_p = p;
    g_dp_face_q = q;
    return clicked;
}

void DpLastButtonFace(ImVec2* p, ImVec2* q) {
    if (p) *p = g_dp_face_p;
    if (q) *q = g_dp_face_q;
}

float DpSegWidth(const char* const* items, int count, float h) {
    if (!items || count <= 0) return 0.0f;
    const float tsz = h * 0.42f;
    float w = 0.0f;
    for (int i = 0; i < count; ++i) {
        char up[40]; UpperCaption(items[i] ? items[i] : "", up, sizeof(up));
        float seg = TrackedTextWidth(DpBody(), tsz, up, S(1.6f)) + h * 0.95f;
        const float smin = h * 1.9f;
        if (seg < smin) seg = smin;
        w += seg;
    }
    return w;
}

bool DpSeg(const char* id, const char* const* items, int count, int* v, float h,
           float max_w) {
    if (!items || count <= 0 || !v) return false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    float w = DpSegWidth(items, count, h);
    // A ceiling, honoured by SHRINKING rather than by clipping. `k` scales every
    // segment together so the group keeps its proportions, and the captions
    // below fit themselves into whatever is left.
    float k = 1.0f;
    if (max_w > 0.0f && w > max_w) { k = max_w / w; w = max_w; }
    const ImVec2 q(p.x + w, p.y + h);
    const float tsz = h * 0.42f;

    // The box first: one well behind all the segments, so the group reads as one
    // control rather than as N buttons that happen to be adjacent.
    dl->AddRectFilled(p, q, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));

    bool changed = false;
    ImGui::PushID(id);
    float x = p.x;
    for (int i = 0; i < count; ++i) {
        char up[40]; UpperCaption(items[i] ? items[i] : "", up, sizeof(up));
        const float tw = TrackedTextWidth(DpBody(), tsz, up, S(1.6f));
        float sw = tw + h * 0.95f;
        const float smin = h * 1.9f;
        if (sw < smin) sw = smin;
        sw *= k;
        // The LAST segment takes whatever rounding left over, so the lit plate
        // always reaches the box's own right edge.
        if (i == count - 1) sw = q.x - x;

        ImGui::SetCursorScreenPos(ImVec2(x, p.y));
        ImGui::PushID(i);
        ImGui::InvisibleButton("##s", ImVec2(sw, h));
        const bool hot = ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && *v != i) {
            *v = i;
            changed = true;
            ClickSound();
        }
        const float seg_ht = Anim(ImGui::GetItemID(), hot && *v != i);
        ImGui::PopID();
        if (seg_ht > 0.0f)
            dl->AddRectFilled(ImVec2(x + S(1.0f), p.y + S(1.0f)),
                              ImVec2(x + sw - S(1.0f), p.y + h - S(1.0f)),
                              DpGHi(0.09f * seg_ht), S(2.0f));

        const bool on = (*v == i);
        const ImVec2 sa(x, p.y), sb(x + sw, p.y + h);
        if (on) {
            // Rounded only on the outer corners it actually owns, so a lit
            // middle segment does not carve two notches out of the box.
            ImDrawFlags fl = ImDrawFlags_RoundCornersNone;
            if (count == 1)          fl = ImDrawFlags_RoundCornersAll;
            else if (i == 0)         fl = ImDrawFlags_RoundCornersLeft;
            else if (i == count - 1) fl = ImDrawFlags_RoundCornersRight;
            dl->AddRectFilled(sa, sb, LerpCol(theme::U32(theme::HEX_DP_RED_T, 1.0f),
                                              theme::U32(theme::HEX_DP_RED_B, 1.0f), 0.5f),
                              S(3.0f), fl);
            dl->AddRectFilledMultiColor(ImVec2(sa.x, sa.y + S(3.0f)),
                                        ImVec2(sb.x, sb.y - S(3.0f)),
                                        theme::U32(theme::HEX_DP_RED_T, 1.0f),
                                        theme::U32(theme::HEX_DP_RED_T, 1.0f),
                                        theme::U32(theme::HEX_DP_RED_B, 1.0f),
                                        theme::U32(theme::HEX_DP_RED_B, 1.0f));
            dl->AddLine(ImVec2(sa.x + S(1.0f), sa.y + S(1.0f)),
                        ImVec2(sb.x - S(1.0f), sa.y + S(1.0f)),
                        IM_COL32(255, 255, 255, 30), S(1.0f));
        } else if (hot) {
            dl->AddRectFilled(sa, sb, DpGHi(0.08f), S(2.0f));
        }
        const ImU32 tc = on ? DpInk(1.0f) : (hot ? DpGHi(1.0f) : DpMut(1.0f));
        if (tw <= sw - S(6.0f)) {
            TrackedText(dl, DpBody(), tsz,
                        ImVec2(x + (sw - tw) * 0.5f, p.y + (h - tsz) * 0.5f), tc, up, S(1.6f));
        } else {
            // Squeezed: fit it rather than let it run into its neighbour. The
            // segment is still the full hit target — only the word gets smaller.
            FitTextOneLine(dl, DpBody(), tsz, ImVec2(x + S(3.0f), p.y + (h - tsz) * 0.5f),
                           tc, up, sw - S(6.0f));
        }
        x += sw;
    }
    ImGui::PopID();

    // The rim last, over the segment fills, so a lit end segment cannot paint
    // across it.
    dl->AddRect(p, q, DpG(0.25f), S(3.0f), 0, S(1.0f));
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
    return changed;
}

float DpChipHeight() { return S(30.0f); }

float DpChipWidth(const char* label) {
    char up[48]; UpperCaption(label ? label : "", up, sizeof(up));
    float w = TrackedTextWidth(DpBody(), S(13.0f), up, S(1.4f)) + S(30.0f);
    const float wmin = S(44.0f);
    return w < wmin ? wmin : w;
}

bool DpChip(const char* id, const char* label, bool active) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float  w = DpChipWidth(label), h = DpChipHeight();
    const ImVec2 q(p.x + w, p.y + h);

    ImGui::PushID(id);
    ImGui::InvisibleButton("##c", ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    const bool hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float t = Anim(ImGui::GetItemID(), hot);
    const float chip_pr = Press(ImGui::GetItemID(), hit, ImGui::IsItemActive());
    if (hit) ClickSound();
    ImGui::PopID();
    PressFx(dl, p, q, chip_pr, h * 0.5f, ImGui::GetStyle().Alpha);

    // Fully rounded — the mockup's border-radius: 999. A chip and a button must
    // not look alike: one is a state you can hold several of, the other is an
    // action, and the pill shape is the whole of that distinction here.
    const float r = h * 0.5f;
    const float ga = ImGui::GetStyle().Alpha;   // BeginDisabled multiplies this
    if (active) {
        dl->AddRectFilled(p, q, DpG(0.16f * ga), r);
        dl->AddRect(p, q, DpGHi(ga), r, 0, S(1.0f));
    } else {
        dl->AddRectFilled(p, q, IM_COL32(0, 0, 0, (int)(56.0f * ga)), r);
        if (t > 0.0f) dl->AddRectFilled(p, q, DpGHi(0.09f * t * ga), r);
        dl->AddRect(p, q, LerpCol(theme::U32(theme::HEX_DP_MUTED, 0.50f * ga),
                                  DpGHi(0.85f * ga), t), r, 0, S(1.0f));
    }
    char up[48]; UpperCaption(label ? label : "", up, sizeof(up));
    const float tsz = S(13.0f);
    const float tw  = TrackedTextWidth(DpBody(), tsz, up, S(1.4f));
    TrackedText(dl, DpBody(), tsz, ImVec2(p.x + (w - tw) * 0.5f, p.y + (h - tsz) * 0.5f),
                active ? DpGHi(ga) : LerpCol(DpMut(ga), DpGHi(ga), t), up, S(1.4f));
    return hit;
}

float DpSliderHeight() { return S(26.0f); }

bool DpSlider(const char* id, int* v, int lo, int hi, float w, bool on) {
    if (!v || hi <= lo) return false;
    if (w < S(40.0f)) w = S(40.0f);
    const float h = DpSliderHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();

    ImGui::PushID(id);
    // Past both ends by the knob's half width: at 0% and 100% half of the knob
    // hangs off the track, and that half has to be grabbable too.
    const float over = S(9.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x - over, p.y));
    ImGui::InvisibleButton("##sl", ImVec2(w + over * 2.0f, h));
    const bool hot = ImGui::IsItemHovered();
    const bool act = ImGui::IsItemActive();
    if ((hot || act) && on) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::PopID();

    bool changed = false;
    // While HELD the value follows the mouse even outside the track. A slider
    // that lets go the moment the pointer leaves its own rectangle feels
    // attached to the rectangle rather than to the hand.
    if (on && act && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        float t = (ImGui::GetIO().MousePos.x - p.x) / w;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        const int nv = lo + (int)(t * (float)(hi - lo) + 0.5f);
        if (nv != *v) { *v = nv; changed = true; }
    }

    const float cy   = p.y + h * 0.5f;
    const float frac = (float)(*v - lo) / (float)(hi - lo);
    const float kx   = p.x + w * frac;
    const float tt   = S(2.6f);                       // half the track thickness

    // The knob is a square on its corner — the mockup's rotate(45deg). Sized
    // BEFORE the track, because the track is cut around it.
    // Eased, not swapped: the knob swells as the pointer reaches the track and a
    // little more while it is held.
    const float sl_ht = Anim(ImGui::GetID(id), (hot || act) && on);
    const float sl_at = Anim(ImGui::GetID(id) ^ 0x2u, act && on);
    const float d = S(7.0f) * (1.0f + 0.08f * sl_ht + 0.10f * sl_at);
    if (sl_ht > 0.0f)
        dl->AddCircleFilled(ImVec2(p.x + w * ((float)(*v - lo) / (float)(hi - lo)), p.y + h * 0.5f),
                            d + S(4.0f), DpGHi(0.10f * sl_ht + 0.08f * sl_at), 20);

    // ── One item, not two ────────────────────────────────────────────────────
    //
    // The track used to run the full width with the knob laid on top of it, and
    // the knob is a DIAMOND: at its left and right points it is one pixel tall,
    // so the bar carried on straight through the gap between its upper and lower
    // edges and came out the other side. Aimer, round 221: "you can see the bar
    // underneath the diamond shape which looks ugly ... we need this fixed so it
    // is always one item instead of two."
    //
    // So the track is cut where the knob sits — filled bar, knob, empty bar, with
    // nothing running through the knob. A diamond bridging two stubs reads as one
    // control; a diamond sitting on an unbroken line reads as a bead on a wire.
    //
    // Each stub runs in under the diamond until its corners sit just inside the
    // diamond's slanted edges: the diamond is exactly as tall as the track at
    // d - tt from its centre, and a pixel further in covers the corners' soft
    // edges too. Stopping short of that (it used to stop at 0.86 d, where the
    // diamond is far thinner than the track) left a dark sliver above and below
    // each point where the track met the knob. Recomputed from d every frame, so
    // it holds while the knob grows on hover and press.
    const float cut  = ImMax(d - tt - S(1.0f), 0.0f);
    const float lcut = kx - cut, rcut = kx + cut;

    if (rcut < p.x + w - 0.5f)
        dl->AddRectFilled(ImVec2(rcut, cy - tt), ImVec2(p.x + w, cy + tt),
                          theme::U32(theme::HEX_DP_FIELD, 1.0f), tt);
    if (lcut > p.x + 0.5f) {
        // Crimson at the left, gold at the value: the fill says how far along it
        // is by its colour as well as its length.
        if (on) dl->AddRectFilledMultiColor(ImVec2(p.x, cy - tt), ImVec2(lcut, cy + tt),
                                            theme::U32(0x8A2A30, 1.0f), DpG(1.0f),
                                            DpG(1.0f), theme::U32(0x8A2A30, 1.0f));
        else    dl->AddRectFilled(ImVec2(p.x, cy - tt), ImVec2(lcut, cy + tt),
                                  theme::U32(theme::HEX_DP_DIM, 0.55f), tt);
    }

    const ImVec2 quad[4] = { ImVec2(kx, cy - d), ImVec2(kx + d, cy),
                             ImVec2(kx, cy + d), ImVec2(kx - d, cy) };
    if (on) {
        GlowRect(dl, ImVec2(kx - d, cy - d), ImVec2(kx + d, cy + d),
                 DpGHi((hot || act) ? 0.40f : 0.0f), S(4.0f), d);
        dl->AddConvexPolyFilled(quad, 4, DpGHi(1.0f));
        dl->AddPolyline(quad, 4, DpInk(1.0f), ImDrawFlags_Closed, S(1.0f));
    } else {
        dl->AddConvexPolyFilled(quad, 4, theme::U32(theme::HEX_DP_MUTED, 0.75f));
    }
    // Quarter marks under the track: a slider you can aim at "about half".
    for (int q = 1; q <= 3; ++q) {
        const float qx = p.x + w * 0.25f * (float)q;
        dl->AddLine(ImVec2(qx, cy + tt + S(3.0f)), ImVec2(qx, cy + tt + S(6.0f)),
                    theme::U32(theme::HEX_DP_GOLD, on ? 0.30f : 0.14f), S(1.0f));
    }
    // While the knob is held, its value rides above it in a small plate, so the
    // number is where the eye already is instead of off at the row's end.
    if (on && sl_at > 0.02f) {
        char vb[16]; std::snprintf(vb, sizeof(vb), "%d", *v);
        ImFont* bf = DpBody();
        const float bsz = S(12.0f);
        const ImVec2 ts = bf->CalcTextSizeA(bsz, FLT_MAX, 0.0f, vb);
        const float bw = ts.x + S(12.0f), bh = bsz + S(7.0f);
        const float by = cy - d - S(7.0f) - bh - S(3.0f) * (1.0f - sl_at);
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const ImVec2 a(kx - bw * 0.5f, by), b(kx + bw * 0.5f, by + bh);
        fg->AddRectFilled(a, b, theme::U32(0x14090C, 0.95f * sl_at), S(3.0f));
        fg->AddRect(a, b, DpGHi(0.85f * sl_at), S(3.0f), 0, S(1.0f));
        fg->AddTriangleFilled(ImVec2(kx - S(4.0f), by + bh), ImVec2(kx + S(4.0f), by + bh),
                              ImVec2(kx, by + bh + S(4.0f)), DpGHi(0.85f * sl_at));
        fg->AddText(bf, bsz, ImVec2(kx - ts.x * 0.5f, by + (bh - bsz) * 0.5f),
                    DpInk(sl_at), vb);
    }
    return changed;
}

float DpPillHeight() { return S(11.0f) + S(5.0f) * 2.0f; }

float DpPillWidth(const char* text) {
    char up[48]; UpperCaption(text, up, sizeof(up));
    return TrackedTextWidth(DpBody(), S(11.0f), up, S(1.5f)) + S(9.0f) * 2.0f;
}

void DpPill(ImDrawList* dl, ImVec2 pos, const char* text,
            ImU32 fill, ImU32 border, ImU32 ink) {
    if (!dl) return;
    const float h = DpPillHeight(), w = DpPillWidth(text);
    const ImVec2 q(pos.x + w, pos.y + h);
    const float r = h * 0.5f;
    if ((fill   >> 24) != 0) dl->AddRectFilled(pos, q, fill,   r);
    if ((border >> 24) != 0) dl->AddRect      (pos, q, border, r, 0, S(1.0f));
    char up[48]; UpperCaption(text, up, sizeof(up));
    TrackedText(dl, DpBody(), S(11.0f),
                ImVec2(pos.x + S(9.0f), pos.y + S(5.0f)), ink, up, S(1.5f));
}

// ── DpPrompt — the plaque confirm, made shareable ────────────────────────────
//
// This is the duel's "Forfeit the Duel?" prompt lifted out of screen_duel.cpp,
// which Aimer asked for in round 219: "reuse the forfeit duel UI for when you quit
// the game and for when you get prompted to save or proceed without saving in
// deck edit. this ui window is better than the current ones."
//
// Two things it does that the old DpModal did not, and both are the reason it
// looks settled where the other did not:
//
//   • The plaque is SIZED FROM ITS CONTENT and then centred, rather than being
//     a fixed S(420) x S(170) box with the title pinned S(24) from the top and
//     the buttons S(22) from the bottom. That fixed box left a S(58) dead band
//     across the middle with the text crammed against the top rim, which is the
//     "yes/no ui needs to be centered on screen, it isnt centered currently"
//     from the same round. Deriving the height from the content makes the top
//     and bottom margins equal by construction.
//   • The full-screen hit-blocker is submitted LAST. ImGui hit-tests overlapping
//     items FIRST-come, so a blocker submitted before the buttons claims every
//     click on them — which is exactly what made the forfeit YES/NO dead in
//     round 218. Last, it can only ever catch what the buttons did not.
//
// Returns the index of the button clicked this frame, or -1 for none. Escape is
// deliberately NOT handled here: what it means differs per prompt (No on the
// forfeit, Cancel in the deck editor), so it stays with the caller.
static bool DpCheckOn(ImDrawList* dl, ImVec2 p, const char* id, const char* label,
                      bool* v, float h);

int DpPrompt(const char* id, const char* title, const char* body,
             const char* const* labels, int nlabels, int danger, float center_x,
             bool* check, const char* check_label) {
    if (nlabels < 1) return -1;
    if (nlabels > 4) nlabels = 4;
    ImGuiIO& io = ImGui::GetIO();

    // Painted to the foreground list, so it sits over every window regardless of
    // which one owns the items.
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, theme::U32(theme::HEX_BLACK, 0.62f));

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin(id, nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);

    ImFont* tf = fonts::Serif ? fonts::Serif : DpHead();
    ImFont* sf = DpBody();
    ImFont* bf = DpHead();
    const float tsz = S(22.0f), ssz = S(15.0f), bsz = S(15.0f);
    const float btn_h = S(44.0f), bgap = S(18.0f);

    // ── Measure ──────────────────────────────────────────────────────────────
    float btn_w = S(150.0f);
    for (int i = 0; i < nlabels; ++i) {
        char up[48]; UpperCaption(labels[i], up, sizeof(up));
        const float w = TrackedTextWidth(bf, bsz, up, S(2.0f)) + S(44.0f);
        if (w > btn_w) btn_w = w;
    }
    const float row_w = (float)nlabels * btn_w + (float)(nlabels - 1) * bgap;

    const ImVec2 tts = tf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, title);
    const bool   has_body = (body && *body);
    const ImVec2 bts = has_body ? sf->CalcTextSizeA(ssz, FLT_MAX, 0.0f, body)
                                : ImVec2(0, 0);

    const float side = S(40.0f);
    float pw = row_w;
    if (tts.x > pw) pw = tts.x;
    if (bts.x > pw) pw = bts.x;
    pw += side * 2.0f;
    if (pw < S(420.0f)) pw = S(420.0f);
    if (pw > io.DisplaySize.x - S(40.0f)) pw = io.DisplaySize.x - S(40.0f);

    const float gap_title_body = has_body ? S(14.0f) : 0.0f;
    const float gap_body_btns  = S(26.0f);
    const float vpad = S(30.0f);
    // The tick box gets a row of its own under the buttons, in the corner.
    const bool  has_check = check && check_label;
    const float chk_h = has_check ? DpCheckHeight() : 0.0f;
    const float bottom = has_check ? S(12.0f) + chk_h + S(12.0f) : vpad;
    const float ph = vpad + tts.y + gap_title_body + bts.y + gap_body_btns
                   + btn_h + bottom;

    // Horizontal centre: the window's, unless the caller names one. In the duel
    // it names the MAT's, because every other panel on that screen is placed from
    // mat_x_ + mat_w_ * 0.5f and the board sits right of a sidebar — so a prompt
    // on the window's centre is measurably centred and still reads as shoved
    // left, which is round 220's "forfeit duel is still not centered on screen".
    // Clamped so a caller's centre can never push the plaque off an edge.
    float cxw = (center_x > 0.0f) ? center_x : io.DisplaySize.x * 0.5f;
    if (cxw < pw * 0.5f + S(8.0f))                   cxw = pw * 0.5f + S(8.0f);
    if (cxw > io.DisplaySize.x - pw * 0.5f - S(8.0f)) cxw = io.DisplaySize.x - pw * 0.5f - S(8.0f);

    const ImVec2 pmn(cxw - pw * 0.5f, (io.DisplaySize.y - ph) * 0.5f);
    const ImVec2 pmx(pmn.x + pw, pmn.y + ph);
    const float  cx = (pmn.x + pmx.x) * 0.5f;

    // ── Paint ────────────────────────────────────────────────────────────────
    Plaque(dl, pmn, pmx, true, false, S(8.0f));
    dl->AddRect(pmn, pmx, DpGHi(0.85f), S(8.0f), 0, S(2.0f));

    float y = pmn.y + vpad;
    // A one-pixel dark under-shadow is what gives the gilded title its weight;
    // the duel's GoldText does the same thing with a gradient this cannot reach
    // from here.
    dl->AddText(tf, tsz, ImVec2(cx - tts.x * 0.5f + S(1.0f), y + S(1.0f)),
                theme::U32(0x1A0508, 0.75f), title);
    dl->AddText(tf, tsz, ImVec2(cx - tts.x * 0.5f, y), DpGHi(1.0f), title);
    y += tts.y + gap_title_body;
    if (has_body) {
        dl->AddText(sf, ssz, ImVec2(cx - bts.x * 0.5f, y),
                    theme::U32(theme::HEX_DP_INK, 0.88f), body);
        y += bts.y;
    }
    y += gap_body_btns;

    // ── The buttons ──────────────────────────────────────────────────────────
    int hit = -1;
    const float bx0 = cx - row_w * 0.5f;
    for (int i = 0; i < nlabels; ++i) {
        const float bx = bx0 + (float)i * (btn_w + bgap);
        const ImVec2 b0(bx, y), b1(bx + btn_w, y + btn_h);
        ImGui::SetCursorScreenPos(b0);
        ImGui::PushID(i);
        const bool clicked = ImGui::InvisibleButton("##dpp", ImVec2(btn_w, btn_h));
        const bool hov     = ImGui::IsItemHovered();
        const float pht = Anim(ImGui::GetItemID(), hov);
        const float ppr = Press(ImGui::GetItemID(), false, ImGui::IsItemActive());
        HoverEdge(ImGui::GetItemID(), hov);
        if (clicked) ClickSound();
        ImGui::PopID();
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const uint32_t base = (i == danger) ? 0xC0182Cu : 0x361016u;
        dl->AddRectFilled(b0, b1, theme::U32(base, 0.85f + 0.15f * pht), S(5.0f));
        dl->AddRect(b0, b1,
                    LerpCol(theme::U32(theme::HEX_CRIMSON, 0.45f), DpGHi(0.95f), pht),
                    S(5.0f), 0, S(1.0f) + S(1.0f) * pht);
        PressFx(dl, b0, b1, ppr, S(5.0f), 1.0f);
        char up[48]; UpperCaption(labels[i], up, sizeof(up));
        const float lw = TrackedTextWidth(bf, bsz, up, S(2.0f));
        TrackedText(dl, bf, bsz,
                    ImVec2((b0.x + b1.x) * 0.5f - lw * 0.5f,
                           (b0.y + b1.y) * 0.5f - bsz * 0.5f),
                    hov ? DpGHi(1.0f) : DpG(1.0f), up, S(2.0f));
        if (clicked) hit = i;
    }

    if (has_check) {
        const float cw = DpCheckWidth(check_label);
        DpCheckOn(dl, ImVec2(pmx.x - S(20.0f) - cw, pmx.y - S(12.0f) - chk_h),
                  "##dpp_check", check_label, check, chk_h);
    }

    // The hit-blocker, LAST. See the note at the top of this function.
    ImGui::SetCursorScreenPos(ImVec2(0, 0));
    ImGui::PushID(0x7710);
    ImGui::InvisibleButton("##dpp_block", io.DisplaySize);
    ImGui::PopID();

    ImGui::End();
    ImGui::PopStyleVar();
    return hit;
}

// ── Middle-click autoscroll ──────────────────────────────────────────────────
void MiddleAutoscroll(Autoscroll& st) {
    const ImVec2 mp = ImGui::GetIO().MousePos;
    const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem |
                                            ImGuiHoveredFlags_ChildWindows);

    // Start. Only over the list, and only when there is something to scroll:
    // latching autoscroll onto "NO MATCHES" would leave a marker on screen
    // with no way to discover what turns it off.
    if (over && !st.on && ImGui::IsMouseClicked(ImGuiMouseButton_Middle) &&
        ImGui::GetScrollMaxY() > 0.0f) {
        st.on    = true;
        st.held  = true;
        st.moved = false;
        st.ax    = mp.x;
        st.ay    = mp.y;
    } else if (st.on) {
        const float dy   = mp.y - st.ay;
        const float dead = S(14.0f);

        if (st.held) {
            if (std::fabs(dy) > dead || std::fabs(mp.x - st.ax) > dead)
                st.moved = true;
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
                st.held = false;
                // Released after a drag: that was the drag mode, and it ends
                // here. Released without moving: that was a click, and it
                // stays on until the next one.
                if (st.moved) st.on = false;
            }
        } else {
            // Latched. Any click at all ends it — the same "whatever you
            // press, this goes away first" rule the duel's restriction
            // reader follows, and for the same reason: a mode you cannot
            // leave by clicking is a mode people get stuck in.
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) ||
                ImGui::IsMouseClicked(ImGuiMouseButton_Left)   ||
                ImGui::IsMouseClicked(ImGuiMouseButton_Right)  ||
                ImGui::GetIO().MouseWheel != 0.0f)
                st.on = false;
        }

        if (st.on) {
            // Rate from the distance past the dead zone, slightly faster
            // than linear so a small drift creeps and a big one moves —
            // which is what makes the gesture feel like Windows' rather than
            // like a constant-speed conveyor. Capped, because the curve has
            // no natural ceiling and a cursor flung to the bottom of a
            // 4K screen would otherwise jump the whole list in a frame.
            const float mag = std::fabs(dy) - dead;
            if (mag > 0.0f) {
                float v = std::pow(mag / S(110.0f), 1.45f) * S(900.0f);
                const float vmax = S(2600.0f);
                if (v > vmax) v = vmax;
                if (dy < 0.0f) v = -v;
                float step = ImGui::GetIO().DeltaTime;
                if (step > 0.1f) step = 0.1f;     // a hitch must not teleport
                ImGui::SetScrollY(ImGui::GetScrollY() + v * step);
            }
            // The anchor marker, on the foreground list so the rows cannot
            // draw over it. Two arrowheads and a hub — the shape is what
            // says "this is the origin", not any one part of it.
            ImDrawList* fdl = ImGui::GetForegroundDrawList();
            const ImVec2 a(st.ax, st.ay);
            const float  r = S(11.0f);
            fdl->AddCircleFilled(a, r, theme::U32(theme::HEX_BLACK, 0.55f), 20);
            fdl->AddCircle(a, r, theme::U32(theme::HEX_DP_GOLD, 0.85f), 20, S(1.4f));
            fdl->AddCircleFilled(a, S(2.2f), theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), 10);
            const ImU32 ac = theme::U32(theme::HEX_DP_GOLD_HI, 0.9f);
            const float ay0 = a.y - S(5.0f), ay1 = a.y + S(5.0f), ah = S(4.0f);
            fdl->AddTriangleFilled(ImVec2(a.x, ay0 - ah),
                                   ImVec2(a.x - ah, ay0), ImVec2(a.x + ah, ay0), ac);
            fdl->AddTriangleFilled(ImVec2(a.x, ay1 + ah),
                                   ImVec2(a.x - ah, ay1), ImVec2(a.x + ah, ay1), ac);
        }
    }
}

} // namespace kaidan::ui::skin
