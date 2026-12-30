#pragma once
// ui/signature_geas.hpp: Geas-Atma, Sins of Yore's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::geas {
constexpr const char* kPicture = "cut-ins/geas";
constexpr float kEnd = 2.80f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
