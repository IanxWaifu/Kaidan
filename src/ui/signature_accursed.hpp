#pragma once
// ui/signature_accursed.hpp: Poltiquette, Accursed Lord's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::accursed {
constexpr const char* kPicture = "cut-ins/accursed";
constexpr float kEnd = 3.47f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
