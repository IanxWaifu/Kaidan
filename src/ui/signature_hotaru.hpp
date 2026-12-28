#pragma once
// ui/signature_hotaru.hpp: Kyoshin - Enrei no Hotaru's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::hotaru {
constexpr const char* kPicture = "cut-ins/hotaru";
constexpr float kEnd = 4.05f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
