#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// gold_glyph.hpp  —  the duel's small gold button symbols, drawn in code
// ─────────────────────────────────────────────────────────────────────────────
//
// Exit, Restart, Draw and Shuffle on the duel's button row used to be 96 px
// PNGs. They are simple stroked shapes, so they are drawn here instead: sharp
// at any UI scale, no files to ship, and the same look as before. Round-capped
// strokes in a vertical gold gradient over a thin drop shadow.
// ─────────────────────────────────────────────────────────────────────────────
#include "imgui.h"

namespace kaidan::ui::glyph {

enum class Glyph {
    Draw,      // a card with an arrow rising out of it
    Exit,      // an arch with an arrow leaving to the left
    Restart,   // a refresh symbol: an open circle with an arrowhead
    Shuffle,   // two crossing arrows
};

// Draws the glyph into the square [min, min + size]. The shapes are laid out
// the way the old PNGs were, so a box that held one of those holds this the
// same size. `alpha` fades the whole glyph.
void Draw(ImDrawList* dl, Glyph g, ImVec2 min, float size, float alpha = 1.0f);

// A short word in the same gold (light at the top, bronze at the bottom, thin
// drop shadow), centred on `center`. For a button whose symbol is a word, such
// as the test duel's SYS button.
// `tracking` adds space between the letters, as a fraction of font_px.
void Label(ImDrawList* dl, ImFont* font, float font_px, ImVec2 center,
           const char* text, float alpha = 1.0f, float tracking = 0.0f);

} // namespace kaidan::ui::glyph
