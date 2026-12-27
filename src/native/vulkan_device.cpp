// Native Vulkan renderer (KAIDAN_DEV_NATIVE=vulkan): the same interface as
// d3d11_device.cpp, drawn with Vulkan directly. See NATIVE_RENDERER.md.
//
// Textures are uploaded through a staging arena and recorded at the start of
// the next command buffer submitted, so creating or writing one never waits on
// the GPU. Anything the GPU may still be reading (a destroyed texture, a used
// staging chunk) is kept until the submit that last used it has completed;
// every submit gets a serial, and the fence waits say which have finished.
#include "gpu_backends.hpp"

#ifdef KAIDAN_NATIVE_VULKAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define VK_USE_PLATFORM_WIN32_KHR
#ifndef KAIDAN_NATIVE_REPLAY   // native replay (src/native/vulkan.cpp) defines it there
#define VOLK_IMPLEMENTATION
#endif
#include <volk.h>
#include "imgui_impl_vulkan.h"
#include "vulkan_internal.hpp"
#include <SDL_syswm.h>
#include <algorithm>
#include <functional>
#include <cstring>
#include <memory>
#include <unordered_map>

namespace kaidan::engine { void DebugLog(const char* fmt, ...); }

namespace kaidan::gpu::vk {
namespace {
struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    size_t bytes = 0;
};

// A pending upload: copy `src` (or clear, when src is null) into a region.
// `first` brings the image out of UNDEFINED.
struct Op {
    VkImage image;
    VkBuffer src;
    VkDeviceSize offset;
    int x, y, w, h;
    bool first;
    // Instead of a copy: commands of an effect's own (QueueWork), e.g. the
    // video's conversion pass into `image`, recorded in order with the rest.
    std::function<void(VkCommandBuffer)> work = nullptr;
};

struct Chunk {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    unsigned char* map = nullptr;
    VkDeviceSize size = 0, used = 0;
    // 0: still filling. kTokenBase and up: recorded into a command buffer
    // not yet submitted (that recording's token). Else the submit reading it.
    uint64_t serial = 0;
};

// Destroyed once the submit that may use it has finished. kPending: the
// frame being recorded (or the next one) uses it; the next window submit
// names its serial. A one-shot submit in between does not.
constexpr uint64_t kPending = ~0ull;
struct Garbage {
    uint64_t serial;
    Texture tex;
    std::function<void()> destroy;
};

struct Win {
    SDL_Window* window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    ImGui_ImplVulkanH_Window wd;
    std::vector<uint64_t> slotSerial;   // per swapchain image: its last submit
    uint64_t token = 0;                 // the frame being recorded's uploads
    uint32_t image = 0;
    bool held = false;       // an image is acquired (and its last use finished), not yet drawn
    bool acquired = false;   // an image is drawn and submitted, not yet presented
    bool rebuild = false;
    int interval = 1;
};

VkInstance instance = VK_NULL_HANDLE;
VkPhysicalDevice physical = VK_NULL_HANDLE;
VkDevice device = VK_NULL_HANDLE;
VkQueue queue = VK_NULL_HANDLE;
uint32_t family = 0;
VkPhysicalDeviceMemoryProperties memProps{};
VkImageUsageFlags swapUsage = 0;   // TRANSFER_SRC when captures are possible
bool presentMailbox = false, presentImmediate = false;

std::unique_ptr<Win> mainWin;
std::vector<std::unique_ptr<Win>> extras;

VkDescriptorPool uiPool = VK_NULL_HANDLE;   // every ImGui backend instance shares it
VkDescriptorSetLayout texLayout = VK_NULL_HANDLE;
std::vector<VkDescriptorPool> texPools;
VkCommandPool oneShotPool = VK_NULL_HANDLE;

std::vector<Texture> textures(1);   // slot 0 is never used: id 0 means "none"
std::vector<unsigned> freeIds;
std::unordered_map<uint64_t, unsigned> idOfSet;
size_t textureBytes = 0;

std::vector<Op> ops;
std::vector<Chunk> chunks;
std::vector<Garbage> garbage;
uint64_t submitted = 0, completed = 0;

VkQueryPool queryPool = VK_NULL_HANDLE;
float timestampPeriod = 0.0f;
uint32_t timestampBits = 0;
int openTimer = -1;
std::vector<uint64_t> timerSerial;   // 0: never recorded

bool active = false;
bool uiReady = false;
bool lost = false;

constexpr VkDeviceSize kChunkSize = 8ull << 20;
constexpr uint64_t kTokenBase = 1ull << 62;
uint64_t nextToken = kTokenBase;
// The main window's pass while ImGui draws into it, so an effect drawn in a
// callback can step out to its own target and back.
VkCommandBuffer passCmd = VK_NULL_HANDLE;
VkFramebuffer passFramebuffer = VK_NULL_HANDLE;
VkExtent2D passExtent{};
VkRenderPass resumePass = VK_NULL_HANDLE;   // the main pass's twin that keeps what is drawn
VkFormat resumeFormat = VK_FORMAT_UNDEFINED;
constexpr uint32_t kSetsPerPool = 1024;

void Log(const char* what, VkResult r) {
    engine::DebugLog("[gpu] vulkan: %s failed (%d)\n", what, int(r));
}

bool Lost(VkResult r) {
    if (r == VK_ERROR_DEVICE_LOST) {
        if (!lost) engine::DebugLog("[gpu] vulkan: device lost\n");
        lost = true;
    }
    return lost;
}

uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

bool Allocate(VkMemoryRequirements req, VkMemoryPropertyFlags want, VkDeviceMemory& out) {
    VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    a.allocationSize = req.size;
    a.memoryTypeIndex = MemoryType(req.memoryTypeBits, want);
    if (a.memoryTypeIndex == UINT32_MAX) return false;
    return vkAllocateMemory(device, &a, nullptr, &out) == VK_SUCCESS;
}

bool MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buf, VkDeviceMemory& mem, void** map) {
    VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    b.size = size;
    b.usage = usage;
    if (vkCreateBuffer(device, &b, nullptr, &buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device, buf, &req);
    if (!Allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, mem) ||
        vkBindBufferMemory(device, buf, mem, 0) != VK_SUCCESS ||
        (map && vkMapMemory(device, mem, 0, VK_WHOLE_SIZE, 0, map) != VK_SUCCESS)) {
        vkDestroyBuffer(device, buf, nullptr);
        if (mem) vkFreeMemory(device, mem, nullptr);
        buf = VK_NULL_HANDLE; mem = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

void FreeTexture(Texture& t) {
    if (t.set) vkFreeDescriptorSets(device, t.pool, 1, &t.set);
    if (t.view) vkDestroyImageView(device, t.view, nullptr);
    if (t.image) vkDestroyImage(device, t.image, nullptr);
    if (t.memory) vkFreeMemory(device, t.memory, nullptr);
    t = Texture{};
}

void Collect() {
    for (size_t i = 0; i < garbage.size();) {
        if (garbage[i].serial <= completed) {
            FreeTexture(garbage[i].tex);
            if (garbage[i].destroy) garbage[i].destroy();
            garbage[i] = garbage.back();
            garbage.pop_back();
        } else {
            ++i;
        }
    }
    size_t idle = 0;
    for (size_t i = 0; i < chunks.size();) {
        Chunk& c = chunks[i];
        if (c.serial && c.serial < kTokenBase && c.serial <= completed) { c.serial = 0; c.used = 0; }
        // Keep two idle chunks; a burst of uploads should not pin its memory.
        if (!c.serial && !c.used && ++idle > 2) {
            vkDestroyBuffer(device, c.buffer, nullptr);
            vkFreeMemory(device, c.memory, nullptr);
            chunks.erase(chunks.begin() + std::ptrdiff_t(i));
            continue;
        }
        ++i;
    }
}

// Every swapchain image's fence that has signalled since: non-blocking.
void Poll() {
    auto poll = [](Win* w) {
        if (!w) return;
        for (uint32_t i = 0; i < w->wd.ImageCount && i < w->slotSerial.size(); ++i)
            if (w->slotSerial[i] > completed && vkGetFenceStatus(device, w->wd.Frames[i].Fence) == VK_SUCCESS)
                completed = w->slotSerial[i];
    };
    poll(mainWin.get());
    for (auto& e : extras) poll(e.get());
}

void IdleWait() {
    if (!device) return;
    if (Lost(vkDeviceWaitIdle(device))) return;
    completed = submitted;
    Collect();
}

// Host memory the GPU reads from: uploads, and vertices drawn this frame.
// A chunk is reused only once every submit that read it has finished.
bool StageBytes(const void* data, VkDeviceSize need, VkBuffer& buf, VkDeviceSize& off) {
    Chunk* c = nullptr;
    for (auto& k : chunks)
        if (!k.serial && k.size - k.used >= need) { c = &k; break; }
    if (!c) {
        Chunk k;
        k.size = std::max(kChunkSize, (need + 0xFFFF) & ~VkDeviceSize(0xFFFF));
        void* map = nullptr;
        if (!MakeBuffer(k.size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        k.buffer, k.memory, &map)) return false;
        k.map = static_cast<unsigned char*>(map);
        chunks.push_back(k);
        c = &chunks.back();
    }
    off = c->used;
    std::memcpy(c->map + off, data, size_t(need));
    c->used = (off + need + 15) & ~VkDeviceSize(15);
    buf = c->buffer;
    return true;
}

bool Stage(const void* rgba, int w, int h, VkBuffer& buf, VkDeviceSize& off) {
    return StageBytes(rgba, VkDeviceSize(w) * VkDeviceSize(h) * 4, buf, off);
}

void BarrierLayers(VkCommandBuffer cmd, VkImage image, uint32_t layers, VkImageLayout from, VkImageLayout to,
                   VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                   VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = from;
    b.newLayout = to;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void Barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
             VkAccessFlags srcAccess, VkAccessFlags dstAccess,
             VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    BarrierLayers(cmd, image, 1, from, to, srcAccess, dstAccess, srcStage, dstStage);
}

// The uploads queued since the last submit, ahead of anything that draws.
// Returns the recording's token: the staging chunks it reads belong to the
// command buffer from here on, and Resolve names the submit once it happens
// (another submit may come first: a one-shot from inside a draw callback).
uint64_t RecordOps(VkCommandBuffer cmd) {
    const uint64_t token = nextToken++;
    for (auto& c : chunks)
        if (!c.serial && c.used) c.serial = token;
    for (const Op& op : ops) {
        if (op.work) { op.work(cmd); continue; }
        Barrier(cmd, op.image,
                op.first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                op.first ? 0 : VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                op.first ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);
        if (op.src) {
            VkBufferImageCopy r{};
            r.bufferOffset = op.offset;
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.imageOffset = {op.x, op.y, 0};
            r.imageExtent = {uint32_t(op.w), uint32_t(op.h), 1};
            vkCmdCopyBufferToImage(cmd, op.src, op.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        } else {
            const VkClearColorValue zero{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cmd, op.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &all);
        }
        Barrier(cmd, op.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    ops.clear();
    return token;
}

// Token 0 is a one-shot that recorded no uploads. It must name nothing: 0 is
// also the serial of a chunk still waiting to be recorded, and stamping that one
// let it be reused or freed with its uploads still queued.
void Resolve(uint64_t token, uint64_t serial) {
    if (!token) return;
    for (auto& c : chunks)
        if (c.serial == token) c.serial = serial;
}

VkPresentModeKHR ModeFor(int interval) {
    if (interval > 0) return VK_PRESENT_MODE_FIFO_KHR;
    if (presentMailbox) return VK_PRESENT_MODE_MAILBOX_KHR;
    if (presentImmediate) return VK_PRESENT_MODE_IMMEDIATE_KHR;
    return VK_PRESENT_MODE_FIFO_KHR;
}

bool Rebuild(Win& w, int pw, int ph) {
    IdleWait();
    if (lost) return false;
    w.wd.PresentMode = ModeFor(w.interval);
    const int minImages = std::max(2, ImGui_ImplVulkanH_GetMinImageCountFromPresentMode(w.wd.PresentMode));
    ImGui_ImplVulkanH_CreateOrResizeWindow(instance, physical, device, &w.wd, family, nullptr, pw, ph,
                                           uint32_t(minImages), swapUsage);
    w.slotSerial.assign(w.wd.ImageCount, 0);
    w.wd.SemaphoreIndex = 0;
    w.held = false;
    w.rebuild = false;
    return w.wd.Swapchain != VK_NULL_HANDLE;
}

bool Usable(Win& w, int& pw, int& ph) {
    SDL_GetWindowSizeInPixels(w.window, &pw, &ph);
    return pw > 0 && ph > 0 && !(SDL_GetWindowFlags(w.window) & SDL_WINDOW_MINIMIZED);
}

bool Matches(const Win& w, int pw, int ph) {
    return !w.rebuild && pw == w.wd.Width && ph == w.wd.Height && ModeFor(w.interval) == w.wd.PresentMode;
}

// Acquire the next image and wait out its last use. This is where a frame
// waits for the display, so it runs at the end of Present (as Direct3D's
// Present is where its wait is), not between the limiter and the drawing.
bool Acquire(Win& w, int pw, int ph) {
    VkResult r = VK_ERROR_OUT_OF_DATE_KHR;
    for (int attempt = 0; attempt < 2; ++attempt) {
        VkSemaphore sem = w.wd.FrameSemaphores[w.wd.SemaphoreIndex].ImageAcquiredSemaphore;
        r = vkAcquireNextImageKHR(device, w.wd.Swapchain, UINT64_MAX, sem, VK_NULL_HANDLE, &w.image);
        if (r != VK_ERROR_OUT_OF_DATE_KHR) break;
        if (!Rebuild(w, pw, ph)) return false;
    }
    if (r == VK_SUBOPTIMAL_KHR) { w.rebuild = true; r = VK_SUCCESS; }
    if (r != VK_SUCCESS) { if (!Lost(r)) Log("vkAcquireNextImageKHR", r); return false; }
    ImGui_ImplVulkanH_Frame& f = w.wd.Frames[w.image];
    if (Lost(vkWaitForFences(device, 1, &f.Fence, VK_TRUE, UINT64_MAX))) return false;
    completed = std::max(completed, w.slotSerial[w.image]);
    w.held = true;
    return true;
}

// Begin the held (or a newly acquired) image's command buffer. False, with
// nothing acquired, when there is nothing to draw into.
bool BeginWindowFrame(Win& w) {
    if (!active || lost) return false;
    int pw = 0, ph = 0;
    if (!Usable(w, pw, ph)) return false;
    if (w.held) {
        // Resized since Present acquired it: draw this one frame at the old
        // size (the image is the swapchain's), rebuild for the next.
        if (!Matches(w, pw, ph)) w.rebuild = true;
    } else {
        if (!Matches(w, pw, ph) && !Rebuild(w, pw, ph)) return false;
        if (!Acquire(w, pw, ph)) return false;
    }
    ImGui_ImplVulkanH_Frame& f = w.wd.Frames[w.image];
    vkResetFences(device, 1, &f.Fence);
    vkResetCommandPool(device, f.CommandPool, 0);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.CommandBuffer, &begin);
    w.held = false;
    w.acquired = true;
    return true;
}

void BeginPass(Win& w, const float* clear) {
    ImGui_ImplVulkanH_Frame& f = w.wd.Frames[w.image];
    VkClearValue cv{};
    if (clear) std::memcpy(cv.color.float32, clear, sizeof(float) * 4);
    else cv.color.float32[3] = 1.0f;
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = w.wd.RenderPass;
    pass.framebuffer = f.Framebuffer;
    pass.renderArea.extent = {uint32_t(w.wd.Width), uint32_t(w.wd.Height)};
    pass.clearValueCount = 1;
    pass.pClearValues = &cv;
    vkCmdBeginRenderPass(f.CommandBuffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
}

void Submit(Win& w) {
    ImGui_ImplVulkanH_Frame& f = w.wd.Frames[w.image];
    vkEndCommandBuffer(f.CommandBuffer);
    VkSemaphore acquiredSem = w.wd.FrameSemaphores[w.wd.SemaphoreIndex].ImageAcquiredSemaphore;
    VkSemaphore doneSem = w.wd.FrameSemaphores[w.image].RenderCompleteSemaphore;
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.waitSemaphoreCount = 1;
    s.pWaitSemaphores = &acquiredSem;
    s.pWaitDstStageMask = &stage;
    s.commandBufferCount = 1;
    s.pCommandBuffers = &f.CommandBuffer;
    s.signalSemaphoreCount = 1;
    s.pSignalSemaphores = &doneSem;
    const VkResult r = vkQueueSubmit(queue, 1, &s, f.Fence);
    if (r != VK_SUCCESS) { if (!Lost(r)) Log("vkQueueSubmit", r); return; }
    ++submitted;
    Resolve(w.token, submitted);
    for (auto& g : garbage)
        if (g.serial == kPending) g.serial = submitted;
    w.slotSerial[w.image] = submitted;
}

bool PresentWin(Win& w, int interval) {
    w.interval = interval;
    if (!active || lost) return false;
    if (!w.acquired) return true;   // nothing was drawn (minimized)
    w.acquired = false;
    VkSemaphore doneSem = w.wd.FrameSemaphores[w.image].RenderCompleteSemaphore;
    VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    p.waitSemaphoreCount = 1;
    p.pWaitSemaphores = &doneSem;
    p.swapchainCount = 1;
    p.pSwapchains = &w.wd.Swapchain;
    p.pImageIndices = &w.image;
    const VkResult r = vkQueuePresentKHR(queue, &p);
    w.wd.SemaphoreIndex = (w.wd.SemaphoreIndex + 1) % w.wd.SemaphoreCount;
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) w.rebuild = true;
    else if (r != VK_SUCCESS) { if (Lost(r)) return false; Log("vkQueuePresentKHR", r); }
    // The next frame's image, now: see Acquire.
    int pw = 0, ph = 0;
    if (Usable(w, pw, ph) && Matches(w, pw, ph)) Acquire(w, pw, ph);
    Poll();
    Collect();
    return !lost;
}

// Submit `record`'s commands on their own and wait for them. `record`
// returns the token of any uploads it recorded (0 if none).
template <class F> bool OneShot(F record) {
    VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    a.commandPool = oneShotPool;
    a.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    a.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device, &a, &cmd) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin);
    const uint64_t token = record(cmd);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &cmd;
    VkResult r = vkQueueSubmit(queue, 1, &s, VK_NULL_HANDLE);
    if (r == VK_SUCCESS) { ++submitted; Resolve(token, submitted); }
    IdleWait();
    vkFreeCommandBuffers(device, oneShotPool, 1, &cmd);
    return r == VK_SUCCESS && !lost;
}

// Read back a swapchain image just submitted (not yet presented), top-down RGBA.
bool ReadImage(VkImage image, VkFormat format, int w, int h, VkImageLayout layout,
               std::vector<unsigned char>& rgba) {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* map = nullptr;
    if (!MakeBuffer(VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, buf, mem, &map)) return false;
    const bool ok = OneShot([&](VkCommandBuffer cmd) {
        Barrier(cmd, image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {uint32_t(w), uint32_t(h), 1};
        vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &r);
        Barrier(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout,
                VK_ACCESS_TRANSFER_READ_BIT, 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        return uint64_t(0);
    });
    if (ok) {
        rgba.resize(size_t(w) * h * 4);
        std::memcpy(rgba.data(), map, rgba.size());
        if (format == VK_FORMAT_B8G8R8A8_UNORM)
            for (size_t i = 0; i < rgba.size(); i += 4) std::swap(rgba[i], rgba[i + 2]);
    }
    vkUnmapMemory(device, mem);
    vkDestroyBuffer(device, buf, nullptr);
    vkFreeMemory(device, mem, nullptr);
    return ok;
}

bool CaptureWin(Win& w, std::vector<unsigned char>& rgba, int& wo, int& ho, bool opaque) {
    if (!active || lost || !w.acquired || !(swapUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return false;
    wo = w.wd.Width;
    ho = w.wd.Height;
    if (!ReadImage(w.wd.Frames[w.image].Backbuffer, w.wd.SurfaceFormat.format, wo, ho,
                   VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, rgba)) return false;
    if (opaque) for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    return true;
}

bool MakeSurface(SDL_Window* window, VkSurfaceKHR& out) {
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(window, &wm) || wm.subsystem != SDL_SYSWM_WINDOWS) return false;
    VkWin32SurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    info.hinstance = wm.info.win.hinstance;
    info.hwnd = wm.info.win.window;
    const VkResult r = vkCreateWin32SurfaceKHR(instance, &info, nullptr, &out);
    if (r != VK_SUCCESS) { Log("vkCreateWin32SurfaceKHR", r); return false; }
    VkBool32 ok = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, out, &ok);
    if (!ok) { vkDestroySurfaceKHR(instance, out, nullptr); out = VK_NULL_HANDLE; return false; }
    return true;
}

bool OpenWin(Win& w, SDL_Window* window, VkSurfaceKHR surface) {
    w.window = window;
    w.surface = surface;
    w.wd.Surface = surface;
    const VkFormat formats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
    w.wd.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(physical, surface, formats, 2,
                                                               VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
    if (w.wd.SurfaceFormat.format != VK_FORMAT_B8G8R8A8_UNORM &&
        w.wd.SurfaceFormat.format != VK_FORMAT_R8G8B8A8_UNORM) {
        engine::DebugLog("[gpu] vulkan: no 8-bit UNORM swapchain format\n");
        return false;
    }
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    return Rebuild(w, std::max(pw, 1), std::max(ph, 1));
}

void CloseWin(Win& w) {
    IdleWait();
    if (w.wd.Swapchain || w.wd.RenderPass) ImGui_ImplVulkanH_DestroyWindow(instance, device, &w.wd, nullptr);
    if (w.surface) vkDestroySurfaceKHR(instance, w.surface, nullptr);
    w.surface = VK_NULL_HANDLE;
}

Win* ExtraFor(SDL_Window* w) {
    for (auto& e : extras) if (e->window == w) return e.get();
    return nullptr;
}

bool InitBackend() {
    ImGui_ImplVulkan_InitInfo ui{};
    ui.ApiVersion = VK_API_VERSION_1_0;
    ui.Instance = instance;
    ui.PhysicalDevice = physical;
    ui.Device = device;
    ui.QueueFamily = family;
    ui.Queue = queue;
    ui.DescriptorPool = uiPool;
    ui.MinImageCount = 2;
    // Its vertex buffers are a ring this long: past any swapchain's image
    // count, so a buffer is never refilled while a frame still reads it.
    ui.ImageCount = 8;
    ui.PipelineInfoMain.RenderPass = mainWin->wd.RenderPass;
    ui.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    return ImGui_ImplVulkan_Init(&ui);
}
} // namespace

bool Active() { return active; }

bool Init(SDL_Window* window) {
    if (active) return true;
    VkResult r = volkInitialize();
    if (r != VK_SUCCESS) { engine::DebugLog("[gpu] vulkan: no Vulkan loader\n"); return false; }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Kaidan TCG";
    app.apiVersion = VK_API_VERSION_1_0;
    const char* instExt[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &app;
    ii.enabledExtensionCount = 2;
    ii.ppEnabledExtensionNames = instExt;
    r = vkCreateInstance(&ii, nullptr, &instance);
    if (r != VK_SUCCESS) { Log("vkCreateInstance", r); return false; }
    volkLoadInstance(instance);

    auto fail = [](const char* why) {
        engine::DebugLog("[gpu] vulkan: %s\n", why);
        Shutdown();
        return false;
    };
    physical = ImGui_ImplVulkanH_SelectPhysicalDevice(instance);
    if (!physical) return fail("no device");
    family = ImGui_ImplVulkanH_SelectQueueFamilyIndex(physical);
    if (family == UINT32_MAX) return fail("no graphics queue");
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!MakeSurface(window, surface)) return fail("cannot present to this window");

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = family;
    q.queueCount = 1;
    q.pQueuePriorities = &priority;
    const char* devExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &q;
    di.enabledExtensionCount = 1;
    di.ppEnabledExtensionNames = &devExt;
    r = vkCreateDevice(physical, &di, nullptr, &device);
    if (r != VK_SUCCESS) { vkDestroySurfaceKHR(instance, surface, nullptr); Log("vkCreateDevice", r); return fail("no device"); }
    volkLoadDevice(device);
    vkGetDeviceQueue(device, family, 0, &queue);
    vkGetPhysicalDeviceMemoryProperties(physical, &memProps);
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physical, &props);
    timestampPeriod = props.limits.timestampPeriod;
    uint32_t nfam = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &nfam, nullptr);
    std::vector<VkQueueFamilyProperties> fams(nfam);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &nfam, fams.data());
    timestampBits = family < nfam ? fams[family].timestampValidBits : 0;

    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps);
    swapUsage = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0;
    uint32_t nmodes = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &nmodes, nullptr);
    std::vector<VkPresentModeKHR> modes(nmodes);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &nmodes, modes.data());
    for (auto m : modes) {
        if (m == VK_PRESENT_MODE_MAILBOX_KHR) presentMailbox = true;
        if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) presentImmediate = true;
    }

    const VkDescriptorPoolSize ui[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 256}, {VK_DESCRIPTOR_TYPE_SAMPLER, 256}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pi.maxSets = 512;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = ui;
    // The same layout as ImGui's texture set (one sampled image, fragment
    // stage), so these sets bind to its pipeline: identically defined layouts
    // are compatible.
    VkDescriptorSetLayoutBinding binding{};
    binding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1;
    li.pBindings = &binding;
    VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    ci.queueFamilyIndex = family;
    if (vkCreateDescriptorPool(device, &pi, nullptr, &uiPool) != VK_SUCCESS ||
        vkCreateDescriptorSetLayout(device, &li, nullptr, &texLayout) != VK_SUCCESS ||
        vkCreateCommandPool(device, &ci, nullptr, &oneShotPool) != VK_SUCCESS) {
        vkDestroySurfaceKHR(instance, surface, nullptr);
        return fail("descriptor pools");
    }

    active = true;   // the helpers below check it
    mainWin = std::make_unique<Win>();
    if (!OpenWin(*mainWin, window, surface)) { active = false; return fail("swapchain"); }
    engine::DebugLog("[graphics] Native Vulkan on %s, %u swapchain images%s\n", props.deviceName,
                     mainWin->wd.ImageCount, swapUsage ? "" : " (no captures)");
    return true;
}

bool InitUI() {
    if (!active || uiReady) return uiReady;
    uiReady = InitBackend();
    return uiReady;
}

void ShutdownUI() {
    if (!uiReady) return;
    IdleWait();
    ImGui_ImplVulkan_Shutdown();
    uiReady = false;
}

void Shutdown() {
    if (device) IdleWait();
    if (uiReady) { ImGui_ImplVulkan_Shutdown(); uiReady = false; }
    if (device) {
        for (auto& e : extras) CloseWin(*e);
        extras.clear();
        for (auto& t : textures) FreeTexture(t);
        for (auto& g : garbage) { FreeTexture(g.tex); if (g.destroy) g.destroy(); }
        for (auto& c : chunks) { vkDestroyBuffer(device, c.buffer, nullptr); vkFreeMemory(device, c.memory, nullptr); }
        for (auto p : texPools) vkDestroyDescriptorPool(device, p, nullptr);
        if (queryPool) vkDestroyQueryPool(device, queryPool, nullptr);
        if (oneShotPool) vkDestroyCommandPool(device, oneShotPool, nullptr);
        if (texLayout) vkDestroyDescriptorSetLayout(device, texLayout, nullptr);
        if (uiPool) vkDestroyDescriptorPool(device, uiPool, nullptr);
        if (mainWin) CloseWin(*mainWin);
        if (resumePass) vkDestroyRenderPass(device, resumePass, nullptr);
        vkDestroyDevice(device, nullptr);
    }
    if (instance) vkDestroyInstance(instance, nullptr);
    mainWin.reset();
    textures.assign(1, Texture{});
    freeIds.clear(); idOfSet.clear(); garbage.clear(); chunks.clear(); ops.clear(); texPools.clear();
    timerSerial.clear();
    textureBytes = 0; submitted = completed = 0; openTimer = -1;
    queryPool = VK_NULL_HANDLE; oneShotPool = VK_NULL_HANDLE; texLayout = VK_NULL_HANDLE; uiPool = VK_NULL_HANDLE;
    resumePass = VK_NULL_HANDLE; resumeFormat = VK_FORMAT_UNDEFINED; passCmd = VK_NULL_HANDLE;
    device = VK_NULL_HANDLE; instance = VK_NULL_HANDLE; physical = VK_NULL_HANDLE; queue = VK_NULL_HANDLE;
    active = lost = false;
}

void NewFrame() { if (uiReady) ImGui_ImplVulkan_NewFrame(); }

void Render(ImDrawData* data, const float* clear) {
    if (!mainWin || !BeginWindowFrame(*mainWin)) return;
    VkCommandBuffer cmd = mainWin->wd.Frames[mainWin->image].CommandBuffer;
    const int timer = (queryPool && openTimer >= 0) ? openTimer : -1;
    if (timer >= 0) {
        vkCmdResetQueryPool(cmd, queryPool, uint32_t(timer) * 2, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queryPool, uint32_t(timer) * 2);
    }
    mainWin->token = RecordOps(cmd);
    BeginPass(*mainWin, clear);
    passCmd = cmd;
    passFramebuffer = mainWin->wd.Frames[mainWin->image].Framebuffer;
    passExtent = {uint32_t(mainWin->wd.Width), uint32_t(mainWin->wd.Height)};
    if (data && uiReady) ImGui_ImplVulkan_RenderDrawData(data, cmd);
    passCmd = VK_NULL_HANDLE;
    vkCmdEndRenderPass(cmd);
    if (timer >= 0) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queryPool, uint32_t(timer) * 2 + 1);
    Submit(*mainWin);
    if (timer >= 0) timerSerial[size_t(timer)] = submitted;
}

bool Present(int interval) { return mainWin ? PresentWin(*mainWin, interval) : false; }

bool Capture(std::vector<unsigned char>& rgba, int& w, int& h) {
    return mainWin && CaptureWin(*mainWin, rgba, w, h, true);
}

bool OpenWindow(SDL_Window* window) {
    if (!active || lost || ExtraFor(window)) return false;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!MakeSurface(window, surface)) return false;
    auto e = std::make_unique<Win>();
    e->interval = 0;
    if (!OpenWin(*e, window, surface)) { CloseWin(*e); return false; }
    extras.push_back(std::move(e));
    return true;
}

void CloseWindow(SDL_Window* window) {
    for (size_t i = 0; i < extras.size(); ++i) {
        if (extras[i]->window != window) continue;
        CloseWin(*extras[i]);
        extras.erase(extras.begin() + std::ptrdiff_t(i));
        return;
    }
}

bool InitWindowUI() { return active && mainWin && InitBackend(); }
void ShutdownWindowUI() {
    if (!ImGui::GetIO().BackendRendererUserData) return;
    IdleWait();
    ImGui_ImplVulkan_Shutdown();
}
void WindowNewFrame() { if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplVulkan_NewFrame(); }

void RenderWindow(SDL_Window* window, ImDrawData* data, const float* clear) {
    Win* e = ExtraFor(window);
    if (!e || !BeginWindowFrame(*e)) return;
    VkCommandBuffer cmd = e->wd.Frames[e->image].CommandBuffer;
    e->token = RecordOps(cmd);
    BeginPass(*e, clear);
    if (data && ImGui::GetIO().BackendRendererUserData) ImGui_ImplVulkan_RenderDrawData(data, cmd);
    vkCmdEndRenderPass(cmd);
    Submit(*e);
}

bool PresentWindow(SDL_Window* window, int interval) {
    Win* e = ExtraFor(window);
    return e ? PresentWin(*e, interval) : false;
}

bool TimerInit(int slots) {
    if (!active || slots <= 0 || timestampBits == 0 || timestampPeriod <= 0.0f) return false;
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = uint32_t(slots) * 2;
    if (vkCreateQueryPool(device, &qi, nullptr, &queryPool) != VK_SUCCESS) { queryPool = VK_NULL_HANDLE; return false; }
    timerSerial.assign(size_t(slots), 0);
    return true;
}

// The pair is written by the next Render; TimerEnd closes the window for it.
void TimerBegin(int slot) {
    if (!queryPool || slot < 0 || size_t(slot) >= timerSerial.size()) return;
    timerSerial[size_t(slot)] = 0;
    openTimer = slot;
}
void TimerEnd(int) { openTimer = -1; }

int TimerResult(int slot, unsigned long long& ns) {
    if (!queryPool || slot < 0 || size_t(slot) >= timerSerial.size()) return -1;
    const uint64_t serial = timerSerial[size_t(slot)];
    if (serial == 0) return -1;   // the frame drew nothing
    if (serial > completed) Poll();
    // Until its submit has finished the pair may still hold the previous use's
    // values, so read only after that.
    if (serial > completed) return 0;
    uint64_t t[2] = {0, 0};
    const VkResult r = vkGetQueryPoolResults(device, queryPool, uint32_t(slot) * 2, 2, sizeof(t), t,
                                             sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    if (r == VK_NOT_READY) return 0;
    if (r != VK_SUCCESS) return -1;
    const uint64_t mask = timestampBits >= 64 ? ~0ull : ((1ull << timestampBits) - 1);
    const uint64_t a = t[0] & mask, b = t[1] & mask;
    if (b < a) return -1;
    ns = (unsigned long long)(double(b - a) * double(timestampPeriod));
    return 1;
}

void TimerShutdown() {
    if (queryPool) { IdleWait(); vkDestroyQueryPool(device, queryPool, nullptr); }
    queryPool = VK_NULL_HANDLE;
    timerSerial.clear();
    openTimer = -1;
}

bool RenderOffscreen(ImDrawData* data, int w, int h, std::vector<unsigned char>& rgba) {
    if (!active || lost || !mainWin || !data || w <= 0 || h <= 0 || !ImGui::GetIO().BackendRendererUserData)
        return false;
    // The backend's vertex ring assumes one draw per frame; an extra one now
    // must not refill a buffer an in-flight frame still reads.
    IdleWait();
    const VkFormat format = mainWin->wd.SurfaceFormat.format;   // render-pass compatible with ImGui's pipeline
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = {uint32_t(w), uint32_t(h), 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    Texture t;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    bool ok = vkCreateImage(device, &ii, nullptr, &t.image) == VK_SUCCESS;
    if (ok) {
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, t.image, &req);
        ok = Allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.memory) &&
             vkBindImageMemory(device, t.image, t.memory, 0) == VK_SUCCESS;
    }
    if (ok) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = t.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ok = vkCreateImageView(device, &vi, nullptr, &t.view) == VK_SUCCESS;
    }
    if (ok) {
        VkAttachmentDescription att{};
        att.format = format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        VkRenderPassCreateInfo pi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        pi.attachmentCount = 1;
        pi.pAttachments = &att;
        pi.subpassCount = 1;
        pi.pSubpasses = &sub;
        ok = vkCreateRenderPass(device, &pi, nullptr, &pass) == VK_SUCCESS;
    }
    if (ok) {
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &t.view;
        fi.width = uint32_t(w);
        fi.height = uint32_t(h);
        fi.layers = 1;
        ok = vkCreateFramebuffer(device, &fi, nullptr, &fb) == VK_SUCCESS;
    }
    if (ok) {
        ok = OneShot([&](VkCommandBuffer cmd) {
            const uint64_t token = RecordOps(cmd);   // a card art loaded for this export may still be pending
            VkClearValue cv{};
            VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            bi.renderPass = pass;
            bi.framebuffer = fb;
            bi.renderArea.extent = {uint32_t(w), uint32_t(h)};
            bi.clearValueCount = 1;
            bi.pClearValues = &cv;
            vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
            ImGui_ImplVulkan_RenderDrawData(data, cmd);
            vkCmdEndRenderPass(cmd);
            return token;
        });
    }
    // Straight alpha, as the blend left it: no forcing opaque.
    if (ok) ok = ReadImage(t.image, format, w, h, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, rgba);
    if (fb) vkDestroyFramebuffer(device, fb, nullptr);
    if (pass) vkDestroyRenderPass(device, pass, nullptr);
    FreeTexture(t);
    return ok;
}

bool CaptureWindow(SDL_Window* window, std::vector<unsigned char>& rgba, int& w, int& h) {
    Win* e = ExtraFor(window);
    return e && CaptureWin(*e, rgba, w, h, true);
}

void SetAdditive(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (active) ImGui_ImplVulkan_SetAdditive(list, cmd);
}

void SetMultiply(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (active) ImGui_ImplVulkan_SetMultiply(list, cmd);
}

unsigned TexCreateUsage(int w, int h, const void* rgba, VkImageUsageFlags extra) {
    if (!active || lost || w <= 0 || h <= 0 || w > 16384 || h > 16384) return 0;
    Texture t;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {uint32_t(w), uint32_t(h), 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | extra;
    bool ok = vkCreateImage(device, &ii, nullptr, &t.image) == VK_SUCCESS;
    if (ok) {
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, t.image, &req);
        ok = Allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.memory) &&
             vkBindImageMemory(device, t.image, t.memory, 0) == VK_SUCCESS;
    }
    if (ok) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = t.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ok = vkCreateImageView(device, &vi, nullptr, &t.view) == VK_SUCCESS;
    }
    if (ok) {
        ok = false;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &texLayout;
        for (size_t i = texPools.size(); i-- > 0 && !ok;) {
            ai.descriptorPool = texPools[i];
            if (vkAllocateDescriptorSets(device, &ai, &t.set) == VK_SUCCESS) { t.pool = texPools[i]; ok = true; }
        }
        if (!ok) {
            const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSetsPerPool};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
            pi.maxSets = kSetsPerPool;
            pi.poolSizeCount = 1;
            pi.pPoolSizes = &size;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            if (vkCreateDescriptorPool(device, &pi, nullptr, &pool) == VK_SUCCESS) {
                texPools.push_back(pool);
                ai.descriptorPool = pool;
                if (vkAllocateDescriptorSets(device, &ai, &t.set) == VK_SUCCESS) { t.pool = pool; ok = true; }
            }
        }
    }
    if (ok) {
        VkDescriptorImageInfo di{};
        di.imageView = t.view;
        di.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet = t.set;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(device, 1, &wr, 0, nullptr);
        Op op{t.image, VK_NULL_HANDLE, 0, 0, 0, w, h, true};
        if (rgba) ok = Stage(rgba, w, h, op.src, op.offset);
        if (ok) ops.push_back(op);
    }
    if (!ok) {
        engine::DebugLog("[tex] UPLOAD FAILED vulkan (%dx%d, %.1fMB)\n", w, h,
                         double(size_t(w) * h * 4) / (1024.0 * 1024.0));
        FreeTexture(t);
        return 0;
    }
    t.bytes = size_t(w) * h * 4;
    textureBytes += t.bytes;
    unsigned id;
    if (!freeIds.empty()) { id = freeIds.back(); freeIds.pop_back(); }
    else { id = unsigned(textures.size()); textures.emplace_back(); }
    idOfSet[(uint64_t)t.set] = id;
    textures[id] = t;
    return id;
}

unsigned TexCreate(int w, int h, const void* rgba) { return TexCreateUsage(w, h, rgba, 0); }

unsigned TexCreateTarget(int w, int h, VkImage& image, VkImageView& view) {
    const unsigned id = TexCreateUsage(w, h, nullptr, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    image = id ? textures[id].image : VK_NULL_HANDLE;
    view = id ? textures[id].view : VK_NULL_HANDLE;
    return id;
}

bool QueueWork(VkImage image, std::function<void(VkCommandBuffer)> work) {
    if (!active || lost || !image || !work) return false;
    Op op{image, VK_NULL_HANDLE, 0, 0, 0, 0, 0, false};
    op.work = std::move(work);
    ops.push_back(std::move(op));
    return true;
}

bool TexWrite(unsigned id, int x, int y, int w, int h, const void* rgba) {
    if (!active || lost || id == 0 || id >= textures.size() || !textures[id].image || !rgba || w <= 0 || h <= 0)
        return false;
    Op op{textures[id].image, VK_NULL_HANDLE, 0, x, y, w, h, false};
    if (!Stage(rgba, w, h, op.src, op.offset)) return false;
    ops.push_back(op);
    return true;
}

void TexDestroy(unsigned id) {
    if (id == 0 || id >= textures.size() || !textures[id].image) return;
    idOfSet.erase((uint64_t)textures[id].set);
    textureBytes -= textures[id].bytes;
    // An upload still queued for it is moot now.
    const VkImage image = textures[id].image;
    ops.erase(std::remove_if(ops.begin(), ops.end(), [&](const Op& o) { return o.image == image; }), ops.end());
    // Kept until frames in flight, and the one being recorded, are done with it.
    garbage.push_back({kPending, textures[id], nullptr});
    textures[id] = Texture{};
    freeIds.push_back(id);
}

ImTextureID TexRef(unsigned id) {
    if (id == 0 || id >= textures.size() || !textures[id].set) return ImTextureID_Invalid;
    return (ImTextureID)(uint64_t)textures[id].set;
}

unsigned TexId(ImTextureID ref) {
    auto it = idOfSet.find((uint64_t)ref);
    return it == idOfSet.end() ? 0 : it->second;
}

size_t TexBytes() { return textureBytes; }

// ?????? For the effect ports (vulkan_internal.hpp) ????????????????????????????????????????????????????????????????????????????????????
VkDevice DeviceHandle() { return active ? device : VK_NULL_HANDLE; }
VkFormat MainFormat() { return active && mainWin ? mainWin->wd.SurfaceFormat.format : VK_FORMAT_UNDEFINED; }
VkRenderPass MainRenderPass() { return active && mainWin ? mainWin->wd.RenderPass : VK_NULL_HANDLE; }

bool HostBuffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* data,
                VkBuffer& buffer, VkDeviceMemory& memory, void** map) {
    if (!active || size == 0) return false;
    void* p = nullptr;
    if (!MakeBuffer(size, usage, buffer, memory, &p)) return false;
    if (data) std::memcpy(p, data, size_t(size));
    if (map) *map = p;
    else vkUnmapMemory(device, memory);
    return true;
}

bool AllocateDevice(VkMemoryRequirements req, VkDeviceMemory& memory) {
    return active && Allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memory);
}

bool Immediate(const std::function<void(VkCommandBuffer)>& record) {
    if (!active || lost) return false;
    return OneShot([&](VkCommandBuffer cmd) { record(cmd); return uint64_t(0); });
}

bool SampledImage(int w, int h, VkFormat format, size_t texelBytes, const void* data,
                  VkImage& image, VkDeviceMemory& memory, VkImageView& view, int layers, bool array) {
    if (!active || lost || w <= 0 || h <= 0 || layers <= 0 || !data) return false;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = {uint32_t(w), uint32_t(h), 1};
    ii.mipLevels = 1;
    ii.arrayLayers = uint32_t(layers);
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(device, &ii, nullptr, &image) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device, image, &req);
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, uint32_t(layers)};
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    bool ok = Allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memory) &&
              vkBindImageMemory(device, image, memory, 0) == VK_SUCCESS &&
              vkCreateImageView(device, &vi, nullptr, &view) == VK_SUCCESS &&
              HostBuffer(VkDeviceSize(w) * h * texelBytes * layers, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, data, staging, stagingMem);
    if (ok) {
        ok = Immediate([&](VkCommandBuffer cmd) {
            BarrierLayers(cmd, image, uint32_t(layers), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy r{};
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, uint32_t(layers)};
            r.imageExtent = {uint32_t(w), uint32_t(h), 1};
            vkCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
            BarrierLayers(cmd, image, uint32_t(layers), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        });
    }
    if (staging) vkDestroyBuffer(device, staging, nullptr);
    if (stagingMem) vkFreeMemory(device, stagingMem, nullptr);
    if (!ok) {
        if (view) vkDestroyImageView(device, view, nullptr);
        if (image) vkDestroyImage(device, image, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
        view = VK_NULL_HANDLE; image = VK_NULL_HANDLE; memory = VK_NULL_HANDLE;
    }
    return ok;
}

bool Transient(const void* data, size_t bytes, VkBuffer& buffer, VkDeviceSize& offset) {
    return active && !lost && bytes && StageBytes(data, VkDeviceSize(bytes), buffer, offset);
}

void Defer(std::function<void()> destroy) {
    // With no device, what it would free went with the device (a video
    // player torn down at exit, after Shutdown): nothing to do, nothing safe.
    if (!destroy || !active) return;
    garbage.push_back({kPending, Texture{}, std::move(destroy)});
}

bool SuspendPass(VkCommandBuffer cmd) {
    if (!active || lost || !cmd || cmd != passCmd || !mainWin) return false;
    const VkFormat format = mainWin->wd.SurfaceFormat.format;
    if (!resumePass || resumeFormat != format) {
        if (resumePass) { IdleWait(); vkDestroyRenderPass(device, resumePass, nullptr); resumePass = VK_NULL_HANDLE; }
        VkAttachmentDescription att{};
        att.format = format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;   // where the main pass leaves it
        att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1;
        rp.pAttachments = &att;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 1;
        rp.pDependencies = &dep;
        if (vkCreateRenderPass(device, &rp, nullptr, &resumePass) != VK_SUCCESS) { resumePass = VK_NULL_HANDLE; return false; }
        resumeFormat = format;
    }
    vkCmdEndRenderPass(cmd);
    return true;
}

void ResumePass(VkCommandBuffer cmd) {
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = resumePass;
    pass.framebuffer = passFramebuffer;
    pass.renderArea.extent = passExtent;
    vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
}

VkCommandBuffer CallbackCommandBuffer() {
    auto* rs = static_cast<ImGui_ImplVulkan_RenderState*>(ImGui::GetPlatformIO().Renderer_RenderState);
    return rs ? rs->CommandBuffer : VK_NULL_HANDLE;
}

} // namespace kaidan::gpu::vk

namespace kaidan::gpu::vk {
void WaitIdle() { IdleWait(); }
}

#else   // built without the Vulkan headers: the backend is never available

namespace kaidan::gpu::vk {
bool Active() { return false; }
bool Init(SDL_Window*) { return false; }
bool InitUI() { return false; }
void ShutdownUI() {}
void Shutdown() {}
void NewFrame() {}
void Render(ImDrawData*, const float*) {}
bool Present(int) { return false; }
bool Capture(std::vector<unsigned char>&, int&, int&) { return false; }
bool OpenWindow(SDL_Window*) { return false; }
void CloseWindow(SDL_Window*) {}
bool InitWindowUI() { return false; }
void ShutdownWindowUI() {}
void WindowNewFrame() {}
void RenderWindow(SDL_Window*, ImDrawData*, const float*) {}
bool PresentWindow(SDL_Window*, int) { return false; }
bool TimerInit(int) { return false; }
void TimerBegin(int) {}
void TimerEnd(int) {}
int TimerResult(int, unsigned long long&) { return -1; }
void TimerShutdown() {}
bool RenderOffscreen(ImDrawData*, int, int, std::vector<unsigned char>&) { return false; }
bool CaptureWindow(SDL_Window*, std::vector<unsigned char>&, int&, int&) { return false; }
void SetAdditive(const ImDrawList*, const ImDrawCmd*) {}
void SetMultiply(const ImDrawList*, const ImDrawCmd*) {}
unsigned TexCreate(int, int, const void*) { return 0; }
bool TexWrite(unsigned, int, int, int, int, const void*) { return false; }
void TexDestroy(unsigned) {}
ImTextureID TexRef(unsigned) { return ImTextureID_Invalid; }
unsigned TexId(ImTextureID) { return 0; }
size_t TexBytes() { return 0; }
}

#endif
