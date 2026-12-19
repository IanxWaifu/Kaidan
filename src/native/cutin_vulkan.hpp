#pragma once
// The live summon cut-ins played back natively with Vulkan: the same streams
// and calls as the Direct3D 11 version (cutin_d3d11.hpp).
#include "cutin_d3d11.hpp"

namespace kaidan::gpu::cutin_vk {
bool Setup(const float* sprites, int layers);
// Inside ImGui's renderer on the main window, or on its own outside a frame.
bool Render(const cutin::Streams& s, int w, int h, int capW, int capH);
void Draw(const cutin::Composite& c);
bool ReadBack(int w, int h, std::vector<uint16_t>& rgba);
bool HasTarget();
void FreeTarget();
void Shutdown();
// Render submits on its own and waits, even inside a draw callback.
void Standalone(bool on);
}
