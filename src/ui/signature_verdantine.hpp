#pragma once
// ui/signature_verdantine.hpp: Sylvestrie, The Vile Verdantine's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::verdantine {
constexpr const char* kPicture = "cut-ins/verdantine";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
