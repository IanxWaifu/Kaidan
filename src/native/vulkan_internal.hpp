#pragma once
// What the Vulkan ports of the GPU effects (backdrop, cut-ins) need from the
// native Vulkan device (vulkan_device.cpp). Only built with
// KAIDAN_NATIVE_VULKAN; include after nothing else that pulls in Vulkan.
#ifdef KAIDAN_NATIVE_VULKAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <volk.h>
#include <cstddef>
#include <functional>

namespace kaidan::gpu::vk {
VkDevice DeviceHandle();            // null when native Vulkan is not active
VkFormat MainFormat();              // what the main window's pass draws to
VkRenderPass MainRenderPass();      // the main window's: pipelines drawn in ImGui callbacks
// Host-visible buffer, filled from `data` when given; `map` keeps it mapped.
bool HostBuffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* data,
                VkBuffer& buffer, VkDeviceMemory& memory, void** map = nullptr);
// Device-local sampled image, filled from tightly packed `data` (`layers`
// layers one after another), left in SHADER_READ_ONLY_OPTIMAL. Waits for the
// upload. `array`: viewed as a 2D array.
bool SampledImage(int w, int h, VkFormat format, size_t texelBytes, const void* data,
                  VkImage& image, VkDeviceMemory& memory, VkImageView& view,
                  int layers = 1, bool array = false);
// Copies `data` into host memory the GPU may read (vertices, uploads) until
// the frame being recorded has finished.
bool Transient(const void* data, size_t bytes, VkBuffer& buffer, VkDeviceSize& offset);
// Runs `destroy` once every frame that may use what it frees, the one being
// recorded included, has finished. Dropped when the device is already gone.
void Defer(std::function<void()> destroy);
// Inside an ImGui draw callback on the main window: end its render pass, so
// the callback can draw into a target of its own, then pick it up again
// with what was drawn kept. False (nothing ended) anywhere else.
bool SuspendPass(VkCommandBuffer cmd);
void ResumePass(VkCommandBuffer cmd);
bool AllocateDevice(VkMemoryRequirements req, VkDeviceMemory& memory);
// Record and run commands on their own, waiting for them.
bool Immediate(const std::function<void(VkCommandBuffer)>& record);
// Inside an ImGui draw callback: the command buffer ImGui is recording.
VkCommandBuffer CallbackCommandBuffer();
// A texture of the native table (gpu::TexRef / TexDestroy) that can also be
// drawn into: RGBA8, cleared, in SHADER_READ_ONLY_OPTIMAL between uses.
unsigned TexCreateTarget(int w, int h, VkImage& image, VkImageView& view);
// Records `work` at the start of the next frame, in order with the texture
// uploads queued before it (outside any render pass). Dropped if the texture
// whose image is `image` is destroyed first.
bool QueueWork(VkImage image, std::function<void(VkCommandBuffer)> work);
void WaitIdle();
}
#endif
