#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// fonts.hpp  —  Global access to the loaded Cinzel font set.
// Populated once in App::Init(). Any screen can use these handles.
// ─────────────────────────────────────────────────────────────────────────────

struct ImFont;

namespace kaidan::fonts {

// Body / UI text  (Cinzel regular, ~18px)
extern ImFont* Body;

// Section labels / menu items  (Cinzel semibold, ~20px)
extern ImFont* Label;

// Large display logo  (Cinzel Decorative, ~64px)
extern ImFont* Display;

// Small caption / version text  (Cinzel regular, ~13px)
extern ImFont* Caption;

// Body / rules / metadata serif  (EB Garamond regular, ~17px). Falls back to
// Body (Cinzel) if the EB Garamond .ttf isn't present.
extern ImFont* Serif;

// Large gilded numerals  (Cinzel SemiBold, ~26px) — LP / ATK / DEF / Level.
extern ImFont* Numeral;

// ── Symbol coverage ──────────────────────────────────────────────────────────
// Merge circled numerals (①②③ …), roman numerals, arrows, bullets and the other
// punctuation card text actually uses INTO THE FONT THAT WAS JUST ADDED.
//
// Cinzel and the card fonts are Latin faces: they have no glyph for U+2460 and
// friends, which is why an effect written with ① renders as a row of question
// marks. ImGui's merge mode layers a second face over the first for exactly the
// codepoints the first is missing, so the text keeps its own typeface and only
// the symbols come from elsewhere.
//
// Call it IMMEDIATELY after each AddFontFromFileTTF, before the atlas is built,
// and pass the same pixel size. `base` is that font's handle: if it is null the
// add failed and merging would silently attach the symbols to whatever font came
// before it, so the call is skipped. Returns `base` for chaining.
//
// Source face, first that exists: assets/fonts/KaidanSymbols.ttf (drop one in to
// override), then Windows' Segoe UI Symbol, then a few common fallbacks. If none
// is found the call does nothing and the glyphs stay missing — no crash.
ImFont* MergeSymbols(ImFont* base, float px);

} // namespace kaidan::fonts
