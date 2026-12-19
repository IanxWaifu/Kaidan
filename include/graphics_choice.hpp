#pragma once
namespace kaidan::gfx {
bool UsingD3D11();   // native Direct3D 11
// DirectX 11 or Vulkan, drawn natively (no OpenGL context). See native_gpu.hpp.
bool Native();
bool NativeVulkan();   // native, and Vulkan rather than Direct3D 11
// Main Windows surface. Pass zero to stop using the display clock.
bool ConfigureRefreshWait(int hz);
bool WaitForRefresh();
// Applies only to the current window surface, never to offscreen targets.
bool TopDownSurface();
int ChoiceCount();
int Preference();
void Select(int index);
const char* Status();
}
