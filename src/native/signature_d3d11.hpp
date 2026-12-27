#pragma once
// The single cards' cut-ins (ui/signature_fx.cpp) drawn natively: one shader
// pass over the duel, one picture, eight vec4s of numbers.
#include "imgui.h"

namespace kaidan::gpu::signature {
constexpr int kNumbers = 8;                       // vec4s
// Safe on another thread: a driver can take a quarter of a second over the shader.
bool Setup();
// Draws inside ImGui's renderer; ImGui's reset callback restores its state.
void Draw(const float (&v)[kNumbers][4], ImTextureID picture, int fbw, int fbh);
void Shutdown();
}
namespace kaidan::gpu::signature_vk {
bool Setup();
void Draw(const float (&v)[signature::kNumbers][4], ImTextureID picture, int fbw, int fbh);
void Shutdown();
}
