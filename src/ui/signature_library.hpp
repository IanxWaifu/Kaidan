#pragma once
// ui/signature_library.hpp: Revelatian Interstellar Library's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::library {
constexpr const char* kPicture = "cut-ins/library";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
