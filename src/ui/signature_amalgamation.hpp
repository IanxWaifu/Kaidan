#pragma once
// ui/signature_amalgamation.hpp: Genosynx Amalgamation's cut-in (see signature_fx.hpp).
#include "imgui.h"
#include "ui/signature_fx.hpp"

namespace kaidan::signature_fx::amalgamation {
constexpr const char* kPicture = "cut-ins/amalgamation";
constexpr float kEnd = 3.30f;
// Draws it `t` seconds in, centred on the board (screen pixels); returns how far it darkens the duel.
float Draw(ImDrawList* dl, ImTextureID pic, float t, float board_x, float board_y);
// She lives on the duel mat; and she comes up off it, lets the vortex loose and goes back down (see SceneOf in signature_fx.cpp).
constexpr float kRise = 3.30f;
void OnMat(ImDrawList* dl, ImTextureID pic, const Mat& mat, float clock, float show);
float Rise(ImDrawList* dl, ImTextureID pic, const Mat& mat, float clock, float t, float board_x, float board_y, float& here);
}
