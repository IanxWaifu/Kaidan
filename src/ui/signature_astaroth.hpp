#pragma once
// ui/signature_astaroth.hpp: Daemon Astaroth, Solomon's Key's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::astaroth {
constexpr const char* kPicture = "cut-ins/astaroth";
constexpr float kEnd = 4.46f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
