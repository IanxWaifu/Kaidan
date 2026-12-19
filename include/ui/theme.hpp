#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// theme.hpp  —  Centralised colour palette and ImGui style helpers
// Mirrors the CSS design tokens from the HTML prototype exactly.
// ─────────────────────────────────────────────────────────────────────────────

#include "imgui.h"
#include <cstdint>

namespace kaidan::theme {

// ── Global UI scale ───────────────────────────────────────────────────────────
// One multiplier that scales fonts, spacing, and layout sizes across every
// screen. It's now a RUNTIME value updated each frame from the window size, so
// the whole UI scales proportionally as the window is resized.
//
// The reference height is 1440: g_ui_scale == 2.0 means the window is 1440 tall,
// so S(1) is one "mockup pixel" at 1440p and every design-port metric in the game
// is written in those units. (This note used to say 1600x900 / "reference height
// of 900". theme.cpp has said `kRefHeight = 1440.0f` for a long time, and every
// other comment in the tree — chrome.cpp, settings_overlay.cpp, screen_main_menu
// .cpp, skin.cpp — assumes 1440; only the header was stale, and a stale reference
// height is a 1.6x error for anyone computing an S() equivalent by hand.
// Round 223.)
extern float g_ui_scale;

// Base scale the fonts were rasterized at (fonts can't be re-rasterized cheaply,
// so we keep this fixed and let ImGui's FontGlobalScale handle the difference).
constexpr float UI_SCALE = 2.0f;

// Update the live scale from the current window dimensions. HEIGHT is what
// decides the scale; the width is accepted so callers can pass the window they
// have without unpacking it, and so a future ultrawide rule has somewhere to
// live, but it is not read today (theme.cpp names the parameter out).
void SetUIScaleFromWindow(float win_w, float win_h);

// The two halves of that curve, exposed as PURE functions so nothing has to
// restate them.
//
// ScaleForHeight is what SetUIScaleFromWindow assigns; WithUserScale applies the
// Interface Scale multiplier on top and re-clamps against the widened ceiling
// that a deliberate user choice is allowed to reach.
//
// They are separate from the setter because App's [video] diagnostic needs the
// NUMBER without touching the global — it runs once at startup, before any frame
// has set it. That line exists to end guesswork about why the picture looks the
// way it does, so a hand-copied formula drifting out of step with the real one
// would make it worse than not logging at all. Five magic numbers in three
// places is how that happens, so now there is one.
float ScaleForHeight(float win_h);
float WithUserScale(float base, float user_k);

// Helper: scale a base pixel value by the live UI scale (for LAYOUT: positions,
// paddings, widths, heights).
inline float S(float v) { return v * g_ui_scale; }

// A size for ImGui::PushFont(nullptr, size) that comes out at `px` on screen.
//
// PushFont's size is multiplied by io.FontGlobalScale (= g_ui_scale / UI_SCALE)
// before it is used, unlike the explicit-size AddText overload, which is not.
// Passing S(v) straight in therefore scales the text TWICE: once by S, once by
// FontGlobalScale. The error is ~5% at the reference window and so went
// unnoticed, but at half the window size the text is half the size it should
// be — typed text in every field shrank faster than the box around it. FS
// divides the second factor back out. Use FS for PushFont, S for AddText.
float FontGlobalScaleNow();
inline float FS(float px) { const float g = FontGlobalScaleNow(); return g > 0.01f ? px / g : px; }

// DO NOT USE THIS FOR DRAW-LIST TEXT. Kept only so the constant has a name.
//
// This was documented as the helper for font sizes passed to AddText /
// CalcTextSizeA, on the theory that fonts are rasterized at the fixed 2x
// reference and FontGlobalScale (= g_ui_scale / UI_SCALE) then brings them to
// their final size, so manual text should be sized at the 2x base and let that
// multiplier finish the job.
//
// That theory is wrong, and it cost two separate bug reports. FontGlobalScale
// is applied where ImGui picks the current font size — for widgets, and for the
// DEFAULT ImDrawList::AddText overload. The EXPLICIT-size overload,
// AddText(font, size, ...), renders at exactly `size` pixels and ignores it
// completely. SB(v) has no window-size term in it at all, so text sized this
// way simply never scales: it holds one pixel size while the layout around it,
// all of which is on S(), grows and shrinks with the window.
//
// The error hides at the reference height, where g_ui_scale == 2.0 and
// SB(v) == S(v) exactly. It only shows up once the window leaves 1440p — which
// is why it survived in the main menu, and then in the shared chrome bar, long
// after both looked correct on the machine they were written on.
//
// Size draw-list text with S(v), and measure it at that same S(v) with no
// correction factor, so rendering and measurement agree by construction.
//
// SB(v) ITSELF IS GONE (round 223). It had no callers left anywhere in the tree —
// the last one, ChromeBar, was converted long ago — and the only thing keeping it
// was this note. The note is what mattered, so the note stays and the trap does
// not: a helper that is wrong to call, still callable, is an invitation. Five
// files point here with "see the note on SB() in theme.hpp"; they still resolve.

// ── Raw hex palette ───────────────────────────────────────────────────────────
// Format: 0xRRGGBB  (alpha added via Col() helper)
constexpr uint32_t HEX_BLACK        = 0x08080C;
constexpr uint32_t HEX_DEEP         = 0x0E0E14;
constexpr uint32_t HEX_PANEL        = 0x13131A;
constexpr uint32_t HEX_BORDER       = 0x1E1E2A;
constexpr uint32_t HEX_BORDER_LIT   = 0x2A2A3A;
constexpr uint32_t HEX_CRIMSON      = 0xC0182C;
constexpr uint32_t HEX_CRIMSON_GLOW = 0xE8203A;
constexpr uint32_t HEX_CRIMSON_DIM  = 0x6B0F1A;
constexpr uint32_t HEX_GOLD         = 0xD8B85C;
constexpr uint32_t HEX_GOLD_PALE    = 0xF0DCA0;
constexpr uint32_t HEX_ASH          = 0x6A6A82;
constexpr uint32_t HEX_MIST         = 0xA8A8C8;
constexpr uint32_t HEX_WHITE        = 0xF2F2FA;
constexpr uint32_t HEX_GREEN_LIT    = 0x46C47E;
// The game's one "attention, but not an error" colour: a ping that is getting
// long, a player who has not readied, a deck outside the legal sizes. It already
// existed as a bare 0xE08A3C inside skin's PingHue; naming it stops the second
// place that needs an amber from picking a slightly different one.
constexpr uint32_t HEX_AMBER        = 0xE08A3C;

// ── Lifted text tints ────────────────────────────────────────────────────────
// ASH and MIST double as line/ornament colours and as body-text colours, and the
// value that reads as a tasteful hairline is far too dark to read as TEXT over a
// near-black backdrop — the menu labels and captions came out grey. These are the
// same two hues pulled up toward WHITE, for TEXT ONLY. Deliberately additive:
// ASH and MIST keep their original values so every rule, border and accent bar
// that uses them is untouched, and nothing outside the screens that opt in moves.
// ── Design-port palette (round 185) ───────────────────────────────────────────
//
// The design mockups' hexes, verbatim. ADDITIVE and currently used only
// by the Duel Settings dialog and the widgets it needs — nothing else in the
// game reads them, so this block can be deleted with that experiment.
//
// The difference from the palette above is temperature. Ours is cool: ASH is
// 0x6A6A82 and WHITE 0xF2F2FA, both blue-tinted, which is why label text over
// maroon has always read a little like a generic tool. The mockups' neutrals are
// warm greys pulled from the gold, so the type sits IN the panel rather than on
// top of it.
constexpr uint32_t HEX_DP_GOLD      = 0xC5A059;   // gold, a touch deeper than ours
constexpr uint32_t HEX_DP_GOLD_HI   = 0xE6C67B;   // hover / focus gold
// Lifted from the mockup's 0xF1E8D9. Warm bone reads as parchment on a white
// browser page; on a maroon panel it just reads as dirty. Same hue, ~20%
// closer to white, so it still belongs to the palette without going grey.
constexpr uint32_t HEX_DP_INK       = 0xFCF8F2;   // primary text
// Both of these were lifted ~20% in round 195. The mockup's #8C7B6B and #6B5C50
// were chosen against a browser's sRGB on a bright monitor; in the game, on the
// near-black panel and through the fit scale, they fell below what Aimer could
// read at a glance — "it isnt bright enough and is too dim to see". Raising the
// TOKEN rather than the call sites is the point: every label, caption, column
// header and read-out on every design-port screen moves together, which is what
// "standardized across the UIs" has to mean.
constexpr uint32_t HEX_DP_MUTED     = 0xA89480;   // labels, captions
constexpr uint32_t HEX_DP_DIM       = 0x806E60;   // disabled
constexpr uint32_t HEX_DP_FIELD     = 0x140808;   // inputs / wells
constexpr uint32_t HEX_DP_MENU      = 0x1A0D0D;   // dropdown body
constexpr uint32_t HEX_DP_PANEL_T   = 0x331816;   // panel gradient, top
constexpr uint32_t HEX_DP_PANEL_M   = 0x2A1212;   //                mid
constexpr uint32_t HEX_DP_PANEL_B   = 0x200D0D;   //                bottom
// Brightened from the mockup's 0x6E1F24 / 0x4A1318. On a browser at 100% those
// read as a lit plate; in the game, over a maroon panel and at the fitted
// scale, they sank into the background and an ACTIVE segment did not look
// active. This pair keeps the hue and lifts the value.
constexpr uint32_t HEX_DP_RED_T     = 0xC33A44;   // primary button / active seg
constexpr uint32_t HEX_DP_RED_B     = 0x7E2129;
constexpr uint32_t HEX_DP_DANGER    = 0xD65A5A;
constexpr uint32_t HEX_DP_OK        = 0xA8CC9C;

constexpr uint32_t HEX_MIST_LIT     = 0xE4E4F2;   // was MIST for primary text
constexpr uint32_t HEX_ASH_LIT      = 0xBEBED4;   // was ASH  for secondary text

// ── Helper: hex + alpha  →  ImVec4 ───────────────────────────────────────────
inline ImVec4 Col(uint32_t hex, float a = 1.0f) {
    float r = ((hex >> 16) & 0xFF) / 255.0f;
    float g = ((hex >>  8) & 0xFF) / 255.0f;
    float b = ((hex      ) & 0xFF) / 255.0f;
    return ImVec4(r, g, b, a);
}

// ── Convenient named colours ──────────────────────────────────────────────────
// Only the ones something actually calls. Deep(), Panel(), CrimsonGlow(),
// CrimsonDim(), GoldPale(), GreenLit() and HEX_PANEL_RAISED were removed in round
// 223 with zero callers between them; the HEX_* constants those six wrapped are
// still here and still used directly through Col()/U32(), which is how the rest
// of the game reaches the palette.
inline ImVec4 Black()       { return Col(HEX_BLACK); }
inline ImVec4 Border()      { return Col(HEX_BORDER); }
inline ImVec4 Crimson()     { return Col(HEX_CRIMSON); }
inline ImVec4 Gold()        { return Col(HEX_GOLD); }
inline ImVec4 Ash()         { return Col(HEX_ASH); }
inline ImVec4 Mist()        { return Col(HEX_MIST); }
inline ImVec4 White()       { return Col(HEX_WHITE); }

// ── ImU32 versions (for ImDrawList low-level drawing) ────────────────────────
inline ImU32 U32(uint32_t hex, float a = 1.0f) {
    ImVec4 c = Col(hex, a);
    return ImGui::ColorConvertFloat4ToU32(c);
}

// ── Apply the global Kaidan ImGui style ──────────────────────────────────────
//    Call once after ImGui::CreateContext()
void Apply();

// ── The Settings-panel look, as a style ──────────────────────────────────────
// Apply() is the game's base ImGui style and has been since long before the
// Settings panel was rebuilt. That rebuild introduced a warmer, tighter palette
// — near-black MAROON rather than neutral dark grey, gold rules, crimson for
// anything that answers the mouse, thin scrollbars — and it lived as a stack of
// PushStyleColor calls inside settings_overlay.cpp, which is fine for one panel
// and useless to every other window that wants to look like it.
//
// This is that palette as a reusable style. Call it AFTER Apply(), on whichever
// ImGui context should wear it — the Card Editor's own context does, so the
// editor window matches the Settings panel rather than looking like a tool from
// a different program.
//
// Deliberately not folded into Apply() itself: that would restyle every window in
// the game in one step, including screens whose art was tuned against the old
// palette, and that is a change to make on purpose rather than as a side effect.
void ApplyPanelStyle();

} // namespace kaidan::theme
