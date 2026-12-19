// Forwards the native renderer's API to the backend chosen at startup:
// Direct3D 11 or Vulkan, as picked in Settings (or KAIDAN_DEV_NATIVE).
#include "gpu_backends.hpp"
#include "graphics_choice.hpp"

namespace kaidan::gpu {
namespace {
bool UseVulkan() { return gfx::NativeVulkan(); }
}

#define GPU_FN(ret, name, params, args) \
    ret name params { return UseVulkan() ? vk::name args : dx::name args; }
#include "gpu_api.inc"
#undef GPU_FN

bool Direct3D() { return !UseVulkan() && dx::Active(); }
bool Vulkan() { return UseVulkan() && vk::Active(); }
bool VulkanBuilt() {
#ifdef KAIDAN_NATIVE_VULKAN
    return true;
#else
    return false;
#endif
}
ID3D11Device* Device() { return UseVulkan() ? nullptr : dx::Device(); }
ID3D11DeviceContext* Context() { return UseVulkan() ? nullptr : dx::Context(); }
unsigned TexCreateTarget(int w, int h) { return UseVulkan() ? 0u : dx::TexCreateTarget(w, h); }
ID3D11RenderTargetView* TexTarget(unsigned id) { return UseVulkan() ? nullptr : dx::TexTarget(id); }
}
