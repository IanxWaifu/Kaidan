#pragma once
// ui/signature_gilgamesh.hpp: CXyz Gilgamesh the First True King's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::gilgamesh {
constexpr const char* kPicture = "cut-ins/gilgamesh";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
