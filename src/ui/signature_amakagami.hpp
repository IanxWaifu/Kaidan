#pragma once
// ui/signature_amakagami.hpp: Kyoshin - Shinten no Amakagami's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::amakagami {
constexpr const char* kPicture = "cut-ins/amakagami";
constexpr float kEnd = 3.46f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
