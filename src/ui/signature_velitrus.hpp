#pragma once
// ui/signature_velitrus.hpp: Azhimaou - Archdaemon Velitrus's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::velitrus {
constexpr const char* kPicture = "cut-ins/velitrus";
constexpr float kEnd = 2.88f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
