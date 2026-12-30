#pragma once
// ui/signature_crystalgon.hpp: Dragocyene Crystalgon's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::crystalgon {
constexpr const char* kPicture = "cut-ins/crystalgon";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
