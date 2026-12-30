#pragma once
// ui/signature_temporis.hpp: Revelatia - Sidereum Temporis's cut-in (see signature_fx.hpp).
#include "imgui.h"

namespace kaidan::signature_fx::temporis {
constexpr const char* kPicture = "cut-ins/temporis";
constexpr float kEnd = 3.36f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
}
