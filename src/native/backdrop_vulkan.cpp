// The live menu/duel backdrop drawn natively with Vulkan: the same geometry,
// textures and arithmetic as backdrop_d3d11.cpp, with its shaders in
// shaders/backdrop.glsl (SPIR-V in shaders/backdrop_spv.inc).
#include "backdrop_vulkan.hpp"

#ifdef KAIDAN_NATIVE_VULKAN
#include "vulkan_internal.hpp"
#include "imgui.h"
#include <cmath>
#include <cstring>
#include <vector>

namespace kaidan::engine { void DebugLog(const char* fmt, ...); }

namespace kaidan::gpu::backdrop_vk {
namespace {
#include "shaders/backdrop_spv.inc"

struct Params {
    float rect[4], display[4];
    float gp, margin, scale, crackBias;
    float emberBias, pad[3];
};
static_assert(sizeof(Params) == 64, "push constant block");

struct Buffer { VkBuffer buffer = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; };
struct Image { VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };

struct State {
    VkDevice device = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline bg = VK_NULL_HANDLE, crack = VK_NULL_HANDLE, ember = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet noiseSet = VK_NULL_HANDLE, spriteSet = VK_NULL_HANDLE;
    VkSampler wrap = VK_NULL_HANDLE, clamp = VK_NULL_HANDLE;
    Buffer quad, crackVerts, crackIndices, embers;
    Image noise, sprite;
    VkIndexType indexType = VK_INDEX_TYPE_UINT32;
    unsigned indexCount = 0, emberCount = 0;
} s;

VkShaderModule Module(const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo i{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    i.codeSize = bytes;
    i.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(s.device, &i, nullptr, &m);
    return m;
}

enum class Blend { Opaque, Add };

VkPipeline MakePipeline(const uint32_t* vs, size_t vsBytes, const uint32_t* fs, size_t fsBytes,
                        const VkVertexInputBindingDescription* bindings, uint32_t nb,
                        const VkVertexInputAttributeDescription* attrs, uint32_t na,
                        VkPrimitiveTopology topology, Blend blend, VkRenderPass pass) {
    VkShaderModule v = Module(vs, vsBytes), f = Module(fs, fsBytes);
    VkPipeline p = VK_NULL_HANDLE;
    if (v && f) {
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        st[0].module = v;
        st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].module = f;
        st[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = nb;
        vi.pVertexBindingDescriptions = bindings;
        vi.vertexAttributeDescriptionCount = na;
        vi.pVertexAttributeDescriptions = attrs;
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = topology;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState att{};
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (blend == Blend::Add) {
            att.blendEnable = VK_TRUE;
            att.srcColorBlendFactor = att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            att.srcAlphaBlendFactor = att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            att.colorBlendOp = att.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &att;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = 2;
        dy.pDynamicStates = dyn;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pi.stageCount = 2;
        pi.pStages = st;
        pi.pVertexInputState = &vi;
        pi.pInputAssemblyState = &ia;
        pi.pViewportState = &vp;
        pi.pRasterizationState = &rs;
        pi.pMultisampleState = &ms;
        pi.pDepthStencilState = &ds;
        pi.pColorBlendState = &cb;
        pi.pDynamicState = &dy;
        pi.layout = s.layout;
        pi.renderPass = pass;
        if (vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1, &pi, nullptr, &p) != VK_SUCCESS) p = VK_NULL_HANDLE;
    }
    if (v) vkDestroyShaderModule(s.device, v, nullptr);
    if (f) vkDestroyShaderModule(s.device, f, nullptr);
    return p;
}

bool MakeBuffer(Buffer& b, VkBufferUsageFlags usage, const void* data, size_t bytes) {
    return vk::HostBuffer(VkDeviceSize(bytes), usage, data, b.buffer, b.memory);
}

void FreeBuffer(Buffer& b) {
    if (b.buffer) vkDestroyBuffer(s.device, b.buffer, nullptr);
    if (b.memory) vkFreeMemory(s.device, b.memory, nullptr);
    b = Buffer{};
}

void FreeImage(Image& i) {
    if (i.view) vkDestroyImageView(s.device, i.view, nullptr);
    if (i.image) vkDestroyImage(s.device, i.image, nullptr);
    if (i.memory) vkFreeMemory(s.device, i.memory, nullptr);
    i = Image{};
}

VkDescriptorSet MakeSet(const Image& img, VkSampler sampler) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = s.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &s.setLayout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(s.device, &ai, &set) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkDescriptorImageInfo ii{sampler, img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(s.device, 1, &w, 0, nullptr);
    return set;
}
} // namespace

bool Setup(const backdrop::Data& in) {
    Shutdown();
    s.device = vk::DeviceHandle();
    const VkRenderPass pass = vk::MainRenderPass();
    if (!s.device || !pass || !in.crackVerts || !in.indices || !in.embers || !in.noise || !in.sprite) return false;

    VkDescriptorSetLayoutBinding b{};
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1;
    li.pBindings = &b;
    VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Params)};
    bool ok = vkCreateDescriptorSetLayout(s.device, &li, nullptr, &s.setLayout) == VK_SUCCESS;
    if (ok) {
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &s.setLayout;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pc;
        ok = vkCreatePipelineLayout(s.device, &pl, nullptr, &s.layout) == VK_SUCCESS;
    }

    const VkVertexInputBindingDescription bgB{0, 8, VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription bgA{0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
    const VkVertexInputBindingDescription crB{0, 32, VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription crA[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32_SFLOAT, 8},
        {2, 0, VK_FORMAT_R8G8B8A8_SINT, 16}, {3, 0, VK_FORMAT_R32G32B32_SFLOAT, 20}};
    const VkVertexInputBindingDescription emB[] = {
        {0, 8, VK_VERTEX_INPUT_RATE_VERTEX}, {1, 64, VK_VERTEX_INPUT_RATE_INSTANCE}};
    const VkVertexInputAttributeDescription emA[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
        {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
        {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48}};
    if (ok) {
        s.bg = MakePipeline(kVsBg, sizeof(kVsBg), kFsBg, sizeof(kFsBg), &bgB, 1, &bgA, 1,
                            VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, Blend::Opaque, pass);
        s.crack = MakePipeline(kVsCrack, sizeof(kVsCrack), kFsCrack, sizeof(kFsCrack), &crB, 1, crA, 4,
                               VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, Blend::Add, pass);
        s.ember = MakePipeline(kVsEmber, sizeof(kVsEmber), kFsEmber, sizeof(kFsEmber), emB, 2, emA, 5,
                               VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, Blend::Add, pass);
        ok = s.bg && s.crack && s.ember;
        if (!ok) engine::DebugLog("[menubg] Vulkan pipelines failed\n");
    }

    const float quad[12] = {0, 0, 3840, 0, 0, 2160, 3840, 0, 3840, 2160, 0, 2160};
    ok = ok && MakeBuffer(s.quad, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, quad, sizeof(quad)) &&
         MakeBuffer(s.crackVerts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, in.crackVerts, size_t(in.crackVertCount) * 32);
    // 16-bit indices whenever they fit, as on OpenGL.
    s.indexCount = in.indexCount;
    if (ok && in.crackVertCount <= 65535) {
        std::vector<uint16_t> compact(in.indices, in.indices + in.indexCount);
        s.indexType = VK_INDEX_TYPE_UINT16;
        ok = MakeBuffer(s.crackIndices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, compact.data(), compact.size() * 2);
    } else if (ok) {
        s.indexType = VK_INDEX_TYPE_UINT32;
        ok = MakeBuffer(s.crackIndices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, in.indices, size_t(in.indexCount) * 4);
    }
    s.emberCount = in.emberCount;
    ok = ok && MakeBuffer(s.embers, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, in.embers,
                          (8 + size_t(in.emberCount) * 16) * sizeof(float));

    // Noise: one channel, filtered, repeating. Sprite: one level, clamped.
    ok = ok && vk::SampledImage(128, 128, VK_FORMAT_R8_UNORM, 1, in.noise, s.noise.image, s.noise.memory, s.noise.view) &&
         vk::SampledImage(128, 128, VK_FORMAT_R8G8B8A8_UNORM, 4, in.sprite, s.sprite.image, s.sprite.memory, s.sprite.view);
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.maxLod = 0.0f;
    ok = ok && vkCreateSampler(s.device, &si, nullptr, &s.wrap) == VK_SUCCESS;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ok = ok && vkCreateSampler(s.device, &si, nullptr, &s.clamp) == VK_SUCCESS;

    if (ok) {
        const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 2;
        pi.poolSizeCount = 1;
        pi.pPoolSizes = &ps;
        ok = vkCreateDescriptorPool(s.device, &pi, nullptr, &s.pool) == VK_SUCCESS;
    }
    if (ok) {
        s.noiseSet = MakeSet(s.noise, s.wrap);
        s.spriteSet = MakeSet(s.sprite, s.clamp);
        ok = s.noiseSet && s.spriteSet;
    }
    if (!ok) { Shutdown(); return false; }
    return true;
}

int CalibrateLevel() {
    if (!s.device || !s.layout) return -1;
    // A 1x1 RGBA8 target of its own, with a render pass and pipeline to match.
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {1, 1, 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    Image target;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkPipeline cal = VK_NULL_HANDLE;
    Buffer readback;
    void* map = nullptr;
    bool ok = vkCreateImage(s.device, &ii, nullptr, &target.image) == VK_SUCCESS;
    if (ok) {
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(s.device, target.image, &req);
        ok = vk::AllocateDevice(req, target.memory) &&
             vkBindImageMemory(s.device, target.image, target.memory, 0) == VK_SUCCESS;
    }
    if (ok) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = target.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ok = vkCreateImageView(s.device, &vi, nullptr, &target.view) == VK_SUCCESS;
    }
    if (ok) {
        VkAttachmentDescription att{};
        att.format = VK_FORMAT_R8G8B8A8_UNORM;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        VkSubpassDependency dep{};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1;
        rp.pAttachments = &att;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 1;
        rp.pDependencies = &dep;
        ok = vkCreateRenderPass(s.device, &rp, nullptr, &pass) == VK_SUCCESS;
    }
    if (ok) {
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &target.view;
        fi.width = fi.height = fi.layers = 1;
        ok = vkCreateFramebuffer(s.device, &fi, nullptr, &fb) == VK_SUCCESS;
    }
    if (ok) {
        cal = MakePipeline(kVsCal, sizeof(kVsCal), kFsCal, sizeof(kFsCal), nullptr, 0, nullptr, 0,
                           VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, Blend::Add, pass);
        ok = cal && vk::HostBuffer(4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr, readback.buffer, readback.memory, &map);
    }
    if (ok) {
        Params p{};
        p.gp = 0.6f / 255.0f;
        ok = vk::Immediate([&](VkCommandBuffer cmd) {
            VkClearValue cv{};
            VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            bi.renderPass = pass;
            bi.framebuffer = fb;
            bi.renderArea.extent = {1, 1};
            bi.clearValueCount = 1;
            bi.pClearValues = &cv;
            vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport vp{0, 0, 1, 1, 0, 1};
            const VkRect2D sc{{0, 0}, {1, 1}};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cal);
            vkCmdPushConstants(cmd, s.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRenderPass(cmd);
            VkBufferImageCopy r{};
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.imageExtent = {1, 1, 1};
            vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &r);
        });
    }
    const int level = (ok && map) ? static_cast<const uint8_t*>(map)[0] : -1;
    if (map) vkUnmapMemory(s.device, readback.memory);
    FreeBuffer(readback);
    if (cal) vkDestroyPipeline(s.device, cal, nullptr);
    if (fb) vkDestroyFramebuffer(s.device, fb, nullptr);
    if (pass) vkDestroyRenderPass(s.device, pass, nullptr);
    FreeImage(target);
    return level;
}

void Render(const backdrop::Frame& f) {
    VkCommandBuffer cmd = vk::CallbackCommandBuffer();
    const ImDrawData* dd = ImGui::GetDrawData();
    if (!cmd || !s.bg || !dd) return;
    const float fbw = dd->DisplaySize.x * dd->FramebufferScale.x;
    const float fbh = dd->DisplaySize.y * dd->FramebufferScale.y;
    if (fbw <= 0 || fbh <= 0 || f.dispW <= 0 || f.dispH <= 0) return;
    const float sx = (f.x1 - f.x0) * (fbw / f.dispW) / 3840.0f;
    const float sy = (f.y1 - f.y0) * (fbh / f.dispH) / 2160.0f;
    const float scale = std::sqrt(sx * sy);
    if (scale <= 0) return;

    Params p{};
    p.rect[0] = f.x0; p.rect[1] = f.y0; p.rect[2] = f.x1; p.rect[3] = f.y1;
    p.display[0] = f.dispW; p.display[1] = f.dispH; p.display[2] = -1.0f; p.display[3] = fbh;
    p.gp = f.gp;
    p.margin = 1.0f / scale;
    p.scale = scale;
    p.crackBias = f.crackBias;
    p.emberBias = f.emberBias;

    // The backdrop covers its whole rectangle: no scissor (as on OpenGL).
    const VkViewport vp{0, 0, fbw, fbh, 0, 1};
    const VkRect2D sc{{0, 0}, {uint32_t(fbw), uint32_t(fbh)}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdPushConstants(cmd, s.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);

    // Backdrop: replaces what is under it.
    const VkDeviceSize zero = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.bg);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 1, &s.noiseSet, 0, nullptr);
    vkCmdBindVertexBuffers(cmd, 0, 1, &s.quad.buffer, &zero);
    vkCmdDraw(cmd, 6, 1, 0, 0);

    // Cracks and embers: added on, premultiplied.
    if (f.cracks) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.crack);
        vkCmdBindVertexBuffers(cmd, 0, 1, &s.crackVerts.buffer, &zero);
        vkCmdBindIndexBuffer(cmd, s.crackIndices.buffer, 0, s.indexType);
        vkCmdDrawIndexed(cmd, s.indexCount, 3, 0, 0, 0);
    }
    if (f.embers) {
        const VkBuffer bufs[2] = {s.embers.buffer, s.embers.buffer};
        const VkDeviceSize offs[2] = {0, 8 * sizeof(float)};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.ember);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 1, &s.spriteSet, 0, nullptr);
        vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
        vkCmdDraw(cmd, 4, s.emberCount, 0, 0);
    }
}

void Shutdown() {
    if (!s.device) { s = State{}; return; }
    vk::WaitIdle();
    for (VkPipeline* p : {&s.bg, &s.crack, &s.ember})
        if (*p) vkDestroyPipeline(s.device, *p, nullptr);
    if (s.pool) vkDestroyDescriptorPool(s.device, s.pool, nullptr);
    if (s.wrap) vkDestroySampler(s.device, s.wrap, nullptr);
    if (s.clamp) vkDestroySampler(s.device, s.clamp, nullptr);
    if (s.layout) vkDestroyPipelineLayout(s.device, s.layout, nullptr);
    if (s.setLayout) vkDestroyDescriptorSetLayout(s.device, s.setLayout, nullptr);
    FreeBuffer(s.quad);
    FreeBuffer(s.crackVerts);
    FreeBuffer(s.crackIndices);
    FreeBuffer(s.embers);
    FreeImage(s.noise);
    FreeImage(s.sprite);
    s = State{};
}
} // namespace kaidan::gpu::backdrop_vk

#else

namespace kaidan::gpu::backdrop_vk {
bool Setup(const backdrop::Data&) { return false; }
int CalibrateLevel() { return -1; }
void Render(const backdrop::Frame&) {}
void Shutdown() {}
}

#endif
