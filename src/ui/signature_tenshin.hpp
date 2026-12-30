#pragma once
// ui/signature_tenshin.hpp: Kyoshin - Ten'en no Tenshin's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::tenshin {
constexpr const char* kPicture = "cut-ins/tenshin";
constexpr float kEnd = 3.64f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
