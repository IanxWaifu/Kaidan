#pragma once
// ui/signature_vobingo.hpp: Poltiquette Binghoul's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::vobingo {
constexpr const char* kPicture = "cut-ins/binghoul";
constexpr float kEnd = 2.80f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
