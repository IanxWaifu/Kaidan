// ─────────────────────────────────────────────────────────────────────────────
// fonts.cpp  —  Storage for the global font pointers declared in fonts.hpp,
//               plus the symbol-fallback merge used by every font we load.
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/fonts.hpp"

#include "imgui.h"

#include <cstdio>

namespace kaidan::fonts {

ImFont* Body    = nullptr;
ImFont* Label   = nullptr;
ImFont* Display = nullptr;
ImFont* Caption = nullptr;
ImFont* Serif   = nullptr;
ImFont* Numeral = nullptr;

namespace {

// The codepoints card text actually reaches for outside Latin-1, and NOTHING
// ELSE. Every glyph here is rasterised into the shared atlas once per font, and
// this merge runs over ten fonts — four of them the card faces at 76 / 44 / 40px.
// The first cut of this list took whole blocks (all of 2460-24FF, all of
// 25A0-25FF, the arrows, the fractions) and put 16MB on the atlas for glyphs no
// card will ever contain. Add to this list one codepoint at a time, with a card
// in mind.
//
//   2010-2015  dashes            2018-201D  curly quotes
//   2022 bullet   2026 ellipsis  203B reference mark ((*))
//   2190-2193  arrows            2460-2473  ①..⑳  the effect-numbering glyphs
//   25A0 25B2 25BC 25C6 25CB 25CF  effect bullets      2605-2606  stars
const ImWchar* SymbolRanges() {
    static const ImWchar kRanges[] = {
        0x2010, 0x2015,
        0x2018, 0x201D,
        0x2022, 0x2022,
        0x2026, 0x2026,
        0x203B, 0x203B,
        0x2190, 0x2193,
        0x2460, 0x2473,
        0x25A0, 0x25A0,
        0x25B2, 0x25B2,
        0x25BC, 0x25BC,
        0x25C6, 0x25C6,
        0x25CB, 0x25CB,
        0x25CF, 0x25CF,
        0x2605, 0x2606,
        0,
    };
    return kRanges;
}

bool FileExists(const char* p) {
    if (!p || !*p) return false;
    if (std::FILE* f = std::fopen(p, "rb")) { std::fclose(f); return true; }
    return false;
}

// First readable candidate, resolved once. A drop-in asset wins so the look can
// be controlled without touching code; after that it is whatever the OS ships.
const char* SymbolFontPath() {
    static const char* cached = nullptr;
    static bool        tried  = false;
    if (tried) return cached;
    tried = true;
    static const char* kCandidates[] = {
        "assets/fonts/KaidanSymbols.ttf",       // drop-in override
        "C:/Windows/Fonts/seguisym.ttf",        // Segoe UI Symbol — the reliable one
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arialuni.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    for (const char* c : kCandidates) if (FileExists(c)) { cached = c; break; }
    return cached;
}

} // namespace

ImFont* MergeSymbols(ImFont* base, float px) {
    // No base means the primary AddFontFromFileTTF failed. Merging now would
    // attach these glyphs to whichever font happens to be last in the atlas,
    // which is worse than leaving them missing.
    if (!base) return base;
    const char* path = SymbolFontPath();
    if (!path) return base;

    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.MergeMode  = true;      // layer onto `base` rather than making a new font
    cfg.PixelSnapH = true;
    // Symbol faces tend to sit a touch high against a serif's baseline.
    cfg.GlyphOffset = ImVec2(0.0f, 1.0f);
    io.Fonts->AddFontFromFileTTF(path, px, &cfg, SymbolRanges());
    return base;
}

} // namespace kaidan::fonts
