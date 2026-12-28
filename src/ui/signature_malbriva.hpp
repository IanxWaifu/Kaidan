#pragma once
// ui/signature_malbriva.hpp: Genosynx Malbriva's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::malbriva {
constexpr const char* kPicture = "cut-ins/malbriva";
constexpr float kEnd = 4.25f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
