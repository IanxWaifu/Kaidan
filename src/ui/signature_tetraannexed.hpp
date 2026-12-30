#pragma once
// ui/signature_tetraannexed.hpp: Full Tetra Annexed's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::tetraannexed {
constexpr const char* kPicture = "cut-ins/tetraannexed";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the screen (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
