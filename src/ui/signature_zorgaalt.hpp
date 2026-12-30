#pragma once
// ui/signature_zorgaalt.hpp: Zorga, Necromancer of Woe's (on his throne) cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::zorgaalt {
constexpr const char* kPicture = "cut-ins/zorgaalt";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
