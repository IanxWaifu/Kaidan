#pragma once
// ui/signature_plagrixva.hpp: Genosynx Plagrixva's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::plagrixva {
constexpr const char* kPicture = "cut-ins/plagrixva2";
constexpr float kEnd = 3.06f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
