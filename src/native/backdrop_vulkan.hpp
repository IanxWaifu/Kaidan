#pragma once
// The live menu/duel backdrop drawn natively with Vulkan: the same Data and
// Frame as the Direct3D 11 version (backdrop_d3d11.hpp), the same calls.
#include "backdrop_d3d11.hpp"

namespace kaidan::gpu::backdrop_vk {
bool Setup(const backdrop::Data& data);
int CalibrateLevel();
void Render(const backdrop::Frame& f);   // inside ImGui's renderer, like the D3D11 one
void Shutdown();
}
