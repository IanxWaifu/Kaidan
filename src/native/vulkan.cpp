#include "replay.hpp"
#include <SDL.h>
#include <SDL_syswm.h>
#define VK_USE_PLATFORM_WIN32_KHR
#define VOLK_IMPLEMENTATION
#include <volk.h>
#include "imgui_impl_vulkan.h"
#include <string>

namespace kaidan::native {
namespace {
void Check(VkResult result) {
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
        throw std::runtime_error("Vulkan result " + std::to_string(result));
}

struct Session {
    ImDrawData& data;
    VkInstance instance{};
    VkDevice device{};
    VkSurfaceKHR surface{};
    VkPhysicalDevice gpu{};
    VkQueue queue{};
    uint32_t family{};
    ImGui_ImplVulkanH_Window window;
    VkBuffer copy{};
    VkDeviceMemory memory{};
    void* pixels{};
    bool ready = false;

    ~Session() {
        if (device) {
            vkDeviceWaitIdle(device);
            if (ready) {
                for (auto* tex : *data.Textures) if (tex->BackendUserData) {
                    tex->UnusedFrames = window.ImageCount;
                    tex->SetStatus(ImTextureStatus_WantDestroy);
                    ImGui_ImplVulkan_UpdateTexture(tex);
                }
                ImGui_ImplVulkan_Shutdown();
            }
            if (pixels) vkUnmapMemory(device, memory);
            if (copy) vkDestroyBuffer(device, copy, nullptr);
            if (memory) vkFreeMemory(device, memory, nullptr);
            if (window.Swapchain) ImGui_ImplVulkanH_DestroyWindow(instance, device, &window, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void Start(SDL_Window* target, int width, int height) {
        Check(volkInitialize());
        SDL_SysWMinfo wm{};
        SDL_VERSION(&wm.version);
        Require(SDL_GetWindowWMInfo(target, &wm) == SDL_TRUE, "SDL window handle");
        const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
        VkInstanceCreateInfo app{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        app.enabledExtensionCount = 2;
        app.ppEnabledExtensionNames = extensions;
        Check(vkCreateInstance(&app, nullptr, &instance));
        volkLoadInstance(instance);
        VkWin32SurfaceCreateInfoKHR win{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        win.hinstance = wm.info.win.hinstance;
        win.hwnd = wm.info.win.window;
        Check(vkCreateWin32SurfaceKHR(instance, &win, nullptr, &surface));
        gpu = ImGui_ImplVulkanH_SelectPhysicalDevice(instance);
        Require(gpu != VK_NULL_HANDLE, "no Vulkan device");
        family = ImGui_ImplVulkanH_SelectQueueFamilyIndex(gpu);
        Require(family != UINT32_MAX, "no graphics queue");
        VkBool32 supported{};
        Check(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, family, surface, &supported));
        Require(supported, "no Vulkan presentation support");
        float priority = 1;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex = family;
        q.queueCount = 1;
        q.pQueuePriorities = &priority;
        const char* swap = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &q;
        info.enabledExtensionCount = 1;
        info.ppEnabledExtensionNames = &swap;
        Check(vkCreateDevice(gpu, &info, nullptr, &device));
        volkLoadDevice(device);
        vkGetDeviceQueue(device, family, 0, &queue);
        VkSurfaceCapabilitiesKHR caps{};
        Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
        Require(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT, "swapchain readback unsupported");
        window.Surface = surface;
        const VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
        window.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(gpu, surface, &format, 1, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
        Require(window.SurfaceFormat.format == format, "BGRA swapchain unsupported");
        window.PresentMode = VK_PRESENT_MODE_FIFO_KHR;
        window.ClearValue.color.float32[3] = 1;
        ImGui_ImplVulkanH_CreateOrResizeWindow(instance, gpu, device, &window, family, nullptr,
            width, height, 2, VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        Require(window.Width == width && window.Height == height && window.ImageCount >= 2, "swapchain dimensions");
        ImGui_ImplVulkan_InitInfo ui{};
        ui.ApiVersion = VK_API_VERSION_1_0;
        ui.Instance = instance;
        ui.PhysicalDevice = gpu;
        ui.Device = device;
        ui.QueueFamily = family;
        ui.Queue = queue;
        ui.MinImageCount = 2;
        ui.ImageCount = window.ImageCount;
        ui.DescriptorPoolSize = 32 + data.Textures->Size;
        ui.PipelineInfoMain.RenderPass = window.RenderPass;
        ui.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        ui.CheckVkResultFn = Check;
        ready = ImGui_ImplVulkan_Init(&ui);
        Require(ready, "Vulkan UI");
        VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer.size = VkDeviceSize(width) * height * 4;
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        Check(vkCreateBuffer(device, &buffer, nullptr, &copy));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device, copy, &req);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(gpu, &properties);
        constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = req.size;
        auto& index = allocation.memoryTypeIndex;
        for (; index < properties.memoryTypeCount; ++index)
            if ((req.memoryTypeBits & (1u << index)) &&
                (properties.memoryTypes[index].propertyFlags & flags) == flags) break;
        Require(index < properties.memoryTypeCount, "Vulkan staging memory");
        Check(vkAllocateMemory(device, &allocation, nullptr, &memory));
        Check(vkBindBufferMemory(device, copy, memory, 0));
    }

    void Capture(VkCommandBuffer cmd, VkImage image) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.image = image;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {(uint32_t)window.Width, (uint32_t)window.Height, 1};
        vkCmdCopyImageToBuffer(cmd, image, barrier.newLayout, copy, 1, &region);
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = 0;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0, 0, nullptr, 0, nullptr, 1, &barrier);
    }

    void Draw(bool capture) {
        ImGui_ImplVulkan_NewFrame();
        auto acquired = window.FrameSemaphores[window.SemaphoreIndex].ImageAcquiredSemaphore;
        uint32_t index{};
        constexpr uint64_t timeout = 5000000000ull;
        Check(vkAcquireNextImageKHR(device, window.Swapchain, timeout, acquired, VK_NULL_HANDLE, &index));
        // Presentation can outlive the submit fence. Reuse the present semaphore
        // only after reacquiring its corresponding swapchain image.
        auto finished = window.FrameSemaphores[index].RenderCompleteSemaphore;
        auto& f = window.Frames[index];
        Check(vkWaitForFences(device, 1, &f.Fence, VK_TRUE, timeout));
        Check(vkResetFences(device, 1, &f.Fence));
        Check(vkResetCommandPool(device, f.CommandPool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(vkBeginCommandBuffer(f.CommandBuffer, &begin));
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass = window.RenderPass;
        pass.framebuffer = f.Framebuffer;
        pass.renderArea.extent = {(uint32_t)window.Width, (uint32_t)window.Height};
        pass.clearValueCount = 1;
        pass.pClearValues = &window.ClearValue;
        vkCmdBeginRenderPass(f.CommandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
        ImGui_ImplVulkan_RenderDrawData(&data, f.CommandBuffer);
        vkCmdEndRenderPass(f.CommandBuffer);
        if (capture) Capture(f.CommandBuffer, f.Backbuffer);
        Check(vkEndCommandBuffer(f.CommandBuffer));
        VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount = submit.commandBufferCount = submit.signalSemaphoreCount = 1;
        submit.pWaitSemaphores = &acquired;
        submit.pWaitDstStageMask = &wait;
        submit.pCommandBuffers = &f.CommandBuffer;
        submit.pSignalSemaphores = &finished;
        Check(vkQueueSubmit(queue, 1, &submit, f.Fence));
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = present.swapchainCount = 1;
        present.pWaitSemaphores = &finished;
        present.pSwapchains = &window.Swapchain;
        present.pImageIndices = &index;
        Check(vkQueuePresentKHR(queue, &present));
        window.SemaphoreIndex = (window.SemaphoreIndex + 1) % window.SemaphoreCount;
    }
};
}

void Vulkan(SDL_Window* target, ImDrawData& frame, int width, int height) {
    Session session{frame};
    session.Start(target, width, height);
    for (int i = 0; i < 8; ++i) session.Draw(i == 7);
    Check(vkDeviceWaitIdle(session.device));
    Check(vkMapMemory(session.device, session.memory, 0, VK_WHOLE_SIZE, 0, &session.pixels));
    Save("native-vulkan.bmp", session.pixels, width, height, width * 4);
}
}
