#pragma once
// ui/signature_zorga.hpp: Zorga, Necromancer of Woe's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::zorga {
constexpr const char* kPicture = "cut-ins/zorga";
constexpr float kEnd = 2.97f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
