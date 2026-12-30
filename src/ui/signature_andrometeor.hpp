#pragma once
// ui/signature_andrometeor.hpp: Andrometeor's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::andrometeor {
constexpr const char* kPicture = "cut-ins/andrometeor";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the screen (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
