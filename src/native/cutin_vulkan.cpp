// The live summon cut-ins played back natively with Vulkan: the same streams,
// target and arithmetic as cutin_d3d11.cpp, with its shaders in
// shaders/cutin.glsl (SPIR-V in shaders/cutin_spv.inc).
//
// Drawn from inside ImGui's renderer, as on Direct3D 11: the callback steps
// out of the main window's render pass, plays the streams into the 16-bit
// target in a pass of its own, and steps back in to composite it. Outside a
// frame (the dev frame dump) the playback is submitted on its own.
#include "cutin_vulkan.hpp"

#ifdef KAIDAN_NATIVE_VULKAN
#include "vulkan_internal.hpp"
#include "duel_engine.hpp"
#include <algorithm>
#include <cstring>

namespace kaidan::gpu::cutin_vk {
using cutin::Batch;
using cutin::Composite;
using cutin::Streams;

namespace {
#include "shaders/cutin_spv.inc"

constexpr int kGradTexels = 8;
constexpr uint32_t kVtxBytes = 64, kDotBytes = 32, kSegBytes = 48;
constexpr VkFormat kTargetFormat = VK_FORMAT_R16G16B16A16_UNORM;
constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

struct Push {
    float rect[4], win[4];
    int off[2]; int key; float flipHeight;
    float size[2]; float edge; float pad;
};
static_assert(sizeof(Push) == 64, "push constant block");

struct State {
    VkDevice device = VK_NULL_HANDLE;
    unsigned gen = 0;                      // sets freed late belong to this state only
    VkDescriptorSetLayout drawSetLayout = VK_NULL_HANDLE, compSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout drawLayout = VK_NULL_HANDLE, compLayout = VK_NULL_HANDLE;
    VkRenderPass pass = VK_NULL_HANDLE;    // the target's
    VkPipeline draw[3][2] = {};            // [main, dot, seg][over, lighter]
    VkPipeline comp = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkSampler linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;
    VkBuffer corners = VK_NULL_HANDLE; VkDeviceMemory cornersMem = VK_NULL_HANDLE;
    VkImage spr = VK_NULL_HANDLE; VkDeviceMemory sprMem = VK_NULL_HANDLE; VkImageView sprView = VK_NULL_HANDLE;
    VkImage grads = VK_NULL_HANDLE; VkDeviceMemory gradsMem = VK_NULL_HANDLE; VkImageView gradsView = VK_NULL_HANDLE;
    bool gradsFresh = false;               // no rows written since it was made
    int gradRows = 0;
    std::vector<float> gradsUploaded;
    VkDescriptorSet drawSet = VK_NULL_HANDLE;
    VkImage target = VK_NULL_HANDLE; VkDeviceMemory targetMem = VK_NULL_HANDLE; VkImageView targetView = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkDescriptorSet targetSet = VK_NULL_HANDLE;
    int tw = 0, th = 0;
} s;
unsigned generation = 0;
bool standalone = false;

uint16_t Half(float f) {   // as cutin_d3d11.cpp: round to nearest even
    uint32_t x; std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t mant = x & 0x7FFFFFu;
    int exp = int((x >> 23) & 0xFF);
    if (exp == 0xFF) return uint16_t(sign | 0x7C00u | (mant ? 0x200u : 0u));
    exp = exp - 127 + 15;
    if (exp >= 0x1F) return uint16_t(sign | 0x7C00u);
    if (exp <= 0) {
        if (exp < -10) return uint16_t(sign);
        mant |= 0x800000u;
        const int shift = 14 - exp;
        uint32_t h = mant >> shift;
        const uint32_t rem = mant & ((1u << shift) - 1), half = 1u << (shift - 1);
        if (rem > half || (rem == half && (h & 1u))) ++h;
        return uint16_t(sign | h);
    }
    uint32_t h = (uint32_t(exp) << 10) | (mant >> 13);
    const uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;
    return uint16_t(sign | h);
}

void Barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
             VkAccessFlags srcAccess, VkAccessFlags dstAccess,
             VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = from;
    b.newLayout = to;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

VkShaderModule Module(const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo i{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    i.codeSize = bytes;
    i.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(s.device, &i, nullptr, &m);
    return m;
}

VkPipeline MakePipeline(const uint32_t* vs, size_t vsBytes, const uint32_t* fs, size_t fsBytes,
                        const VkVertexInputBindingDescription* bindings, uint32_t nb,
                        const VkVertexInputAttributeDescription* attrs, uint32_t na,
                        bool lighter, VkPipelineLayout layout, VkRenderPass pass) {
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
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        // Premultiplied: "over" keeps (1 - src alpha) of what is there, "lighter" all of it.
        VkPipelineColorBlendAttachmentState att{};
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = att.dstAlphaBlendFactor =
            lighter ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.colorBlendOp = att.alphaBlendOp = VK_BLEND_OP_ADD;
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
        pi.layout = layout;
        pi.renderPass = pass;
        if (vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1, &pi, nullptr, &p) != VK_SUCCESS) p = VK_NULL_HANDLE;
    }
    if (v) vkDestroyShaderModule(s.device, v, nullptr);
    if (f) vkDestroyShaderModule(s.device, f, nullptr);
    return p;
}

VkDescriptorSetLayout SetLayout(uint32_t bindings) {
    VkDescriptorSetLayoutBinding b[2]{};
    for (uint32_t i = 0; i < bindings; ++i) {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = bindings;
    li.pBindings = b;
    VkDescriptorSetLayout l = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(s.device, &li, nullptr, &l);
    return l;
}

VkPipelineLayout PipelineLayout(VkDescriptorSetLayout set) {
    const VkPushConstantRange pc{kStages, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &set;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pc;
    VkPipelineLayout l = VK_NULL_HANDLE;
    vkCreatePipelineLayout(s.device, &pl, nullptr, &l);
    return l;
}

VkDescriptorSet AllocateSet(VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = s.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(s.device, &ai, &set) != VK_SUCCESS) return VK_NULL_HANDLE;
    return set;
}

void WriteImage(VkDescriptorSet set, uint32_t binding, VkImageView view, VkSampler sampler) {
    VkDescriptorImageInfo ii{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(s.device, 1, &w, 0, nullptr);
}

// Frees a descriptor set once frames using it are done, unless the pool it
// came from has gone with the state by then.
void RetireSet(VkDescriptorSet set) {
    if (!set) return;
    const VkDevice dev = s.device;
    const VkDescriptorPool pool = s.pool;
    const unsigned gen = s.gen;
    vk::Defer([dev, pool, set, gen] { if (s.gen == gen && s.pool == pool) vkFreeDescriptorSets(dev, pool, 1, &set); });
}

void RetireImage(VkImage image, VkDeviceMemory memory, VkImageView view, VkFramebuffer fb = VK_NULL_HANDLE) {
    const VkDevice dev = s.device;
    vk::Defer([dev, image, memory, view, fb] {
        if (fb) vkDestroyFramebuffer(dev, fb, nullptr);
        if (view) vkDestroyImageView(dev, view, nullptr);
        if (image) vkDestroyImage(dev, image, nullptr);
        if (memory) vkFreeMemory(dev, memory, nullptr);
    });
}

bool MakeImage(int w, int h, VkFormat format, VkImageUsageFlags usage,
               VkImage& image, VkDeviceMemory& memory, VkImageView& view) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = {uint32_t(w), uint32_t(h), 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    bool ok = vkCreateImage(s.device, &ii, nullptr, &image) == VK_SUCCESS;
    if (ok) {
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(s.device, image, &req);
        ok = vk::AllocateDevice(req, memory) && vkBindImageMemory(s.device, image, memory, 0) == VK_SUCCESS;
    }
    if (ok) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ok = vkCreateImageView(s.device, &vi, nullptr, &view) == VK_SUCCESS;
    }
    if (!ok) {
        if (view) vkDestroyImageView(s.device, view, nullptr);
        if (image) vkDestroyImage(s.device, image, nullptr);
        if (memory) vkFreeMemory(s.device, memory, nullptr);
        image = VK_NULL_HANDLE; memory = VK_NULL_HANDLE; view = VK_NULL_HANDLE;
    }
    return ok;
}

// The gradient table: 8 RGBA32F texels a row, at least `rows` rows. A new
// one is filled in full by the next playback.
bool EnsureGrads(int rows) {
    if (s.grads && s.gradRows >= rows) return true;
    if (s.grads) RetireImage(s.grads, s.gradsMem, s.gradsView);
    s.grads = VK_NULL_HANDLE; s.gradsMem = VK_NULL_HANDLE; s.gradsView = VK_NULL_HANDLE;
    s.gradsUploaded.clear();
    s.gradRows = 0;
    if (!MakeImage(kGradTexels, rows, VK_FORMAT_R32G32B32A32_SFLOAT,
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, s.grads, s.gradsMem, s.gradsView))
        return false;
    s.gradRows = rows;
    s.gradsFresh = true;
    // A new set for it: the old one may be in a frame not yet submitted.
    RetireSet(s.drawSet);
    s.drawSet = AllocateSet(s.drawSetLayout);
    if (!s.drawSet) return false;
    WriteImage(s.drawSet, 0, s.sprView, s.linear);
    WriteImage(s.drawSet, 1, s.gradsView, s.nearest);
    return true;
}

// A 16-bit target at least w x h, grown with headroom as on OpenGL.
bool EnsureTarget(int w, int h, int capW, int capH) {
    if (s.target && s.tw >= w && s.th >= h) return true;
    const int nw = std::min(std::max(w, int(w * 1.3f)), std::max(w, capW));
    const int nh = std::min(std::max(h, int(h * 1.3f)), std::max(h, capH));
    FreeTarget();
    bool ok = MakeImage(nw, nh, kTargetFormat,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                        s.target, s.targetMem, s.targetView);
    if (ok) {
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = s.pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &s.targetView;
        fi.width = uint32_t(nw);
        fi.height = uint32_t(nh);
        fi.layers = 1;
        ok = vkCreateFramebuffer(s.device, &fi, nullptr, &s.framebuffer) == VK_SUCCESS;
    }
    if (ok) {
        s.targetSet = AllocateSet(s.compSetLayout);
        ok = s.targetSet != VK_NULL_HANDLE;
        if (ok) WriteImage(s.targetSet, 0, s.targetView, s.nearest);
    }
    s.tw = nw; s.th = nh;
    if (!ok) {
        engine::DebugLog("[cutin] offscreen target %dx%d failed\n", nw, nh);
        FreeTarget();
    }
    return ok;
}

bool MakePass() {
    VkAttachmentDescription att{};
    att.format = kTargetFormat;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency deps[2]{};
    // After the last composite (or dev readback) of the target has read it...
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    // ...and before this one is read.
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = 1;
    rp.pAttachments = &att;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;
    return vkCreateRenderPass(s.device, &rp, nullptr, &s.pass) == VK_SUCCESS;
}

// The gradient rows that changed since the last playback, as on OpenGL.
// Recorded outside any render pass.
bool RecordGrads(VkCommandBuffer cmd, const Streams& in) {
    if (in.gradRows <= 0) return true;
    if (in.gradRows > s.gradRows && !EnsureGrads(in.gradRows + in.gradRows / 2)) return false;
    const size_t rowFloats = size_t(kGradTexels) * 4;
    size_t first = 0, end = size_t(in.gradRows) * rowFloats;
    if (s.gradsUploaded.size() == end) {
        auto same = [&](size_t o) {
            return std::memcmp(s.gradsUploaded.data() + o, in.grads + o, rowFloats * sizeof(float)) == 0;
        };
        while (first < end && same(first)) first += rowFloats;
        while (end > first && same(end - rowFloats)) end -= rowFloats;
    }
    if (first == end) return true;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceSize off = 0;
    if (!vk::Transient(in.grads + first, (end - first) * sizeof(float), buf, off)) return false;
    // Earlier frames may still be reading the rows: wait for that, not for more.
    Barrier(cmd, s.grads, s.gradsFresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy r{};
    r.bufferOffset = off;
    r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.imageOffset = {0, int32_t(first / rowFloats), 0};
    r.imageExtent = {uint32_t(kGradTexels), uint32_t((end - first) / rowFloats), 1};
    vkCmdCopyBufferToImage(cmd, buf, s.grads, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    Barrier(cmd, s.grads, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    s.gradsFresh = false;
    s.gradsUploaded.assign(in.grads, in.grads + size_t(in.gradRows) * rowFloats);
    return true;
}
} // namespace

bool Setup(const float* sprites, int layers) {
    Shutdown();
    s.device = vk::DeviceHandle();
    const VkRenderPass mainPass = vk::MainRenderPass();
    if (!s.device || !mainPass || !sprites || layers <= 0) { s = State{}; return false; }
    s.gen = ++generation;

    s.drawSetLayout = SetLayout(2);
    s.compSetLayout = SetLayout(1);
    bool ok = s.drawSetLayout && s.compSetLayout;
    if (ok) {
        s.drawLayout = PipelineLayout(s.drawSetLayout);
        s.compLayout = PipelineLayout(s.compSetLayout);
        ok = s.drawLayout && s.compLayout && MakePass();
    }
    if (ok) {
        const VkVertexInputBindingDescription mainB{0, kVtxBytes, VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription mainA[] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 8},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 24}, {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 40},
            {4, 0, VK_FORMAT_R32G32_SFLOAT, 56}};
        const VkVertexInputBindingDescription dotB[] = {
            {0, 8, VK_VERTEX_INPUT_RATE_VERTEX}, {1, kDotBytes, VK_VERTEX_INPUT_RATE_INSTANCE}};
        const VkVertexInputAttributeDescription dotA[] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
            {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16}};
        const VkVertexInputBindingDescription segB[] = {
            {0, 8, VK_VERTEX_INPUT_RATE_VERTEX}, {1, kSegBytes, VK_VERTEX_INPUT_RATE_INSTANCE}};
        const VkVertexInputAttributeDescription segA[] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
            {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32}};
        for (int blend = 0; blend < 2 && ok; ++blend) {
            s.draw[0][blend] = MakePipeline(kVsMain, sizeof(kVsMain), kFsMain, sizeof(kFsMain), &mainB, 1, mainA, 5,
                                            blend == 1, s.drawLayout, s.pass);
            s.draw[1][blend] = MakePipeline(kVsDot, sizeof(kVsDot), kFsDot, sizeof(kFsDot), dotB, 2, dotA, 3,
                                            blend == 1, s.drawLayout, s.pass);
            s.draw[2][blend] = MakePipeline(kVsSeg, sizeof(kVsSeg), kFsSeg, sizeof(kFsSeg), segB, 2, segA, 4,
                                            blend == 1, s.drawLayout, s.pass);
            ok = s.draw[0][blend] && s.draw[1][blend] && s.draw[2][blend];
        }
        s.comp = ok ? MakePipeline(kVsComp, sizeof(kVsComp), kFsComp, sizeof(kFsComp), nullptr, 0, nullptr, 0,
                                   false, s.compLayout, mainPass) : VK_NULL_HANDLE;
        ok = ok && s.comp;
        if (!ok) engine::DebugLog("[cutin] Vulkan pipelines failed\n");
    }
    if (ok) {
        const float corners[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
        ok = vk::HostBuffer(sizeof(corners), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, corners, s.corners, s.cornersMem);
    }
    if (ok) {
        std::vector<uint16_t> half(size_t(64) * 64 * 4 * layers);
        for (size_t i = 0; i < half.size(); ++i) half[i] = Half(sprites[i]);
        ok = vk::SampledImage(64, 64, VK_FORMAT_R16G16B16A16_SFLOAT, 8, half.data(),
                              s.spr, s.sprMem, s.sprView, layers, true);
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = VK_LOD_CLAMP_NONE;
    ok = ok && vkCreateSampler(s.device, &si, nullptr, &s.linear) == VK_SUCCESS;
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ok = ok && vkCreateSampler(s.device, &si, nullptr, &s.nearest) == VK_SUCCESS;
    if (ok) {
        const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pi.maxSets = 32;
        pi.poolSizeCount = 1;
        pi.pPoolSizes = &ps;
        ok = vkCreateDescriptorPool(s.device, &pi, nullptr, &s.pool) == VK_SUCCESS;
    }
    ok = ok && EnsureGrads(64);
    // A gradient table never written must still be in the layout its set says.
    ok = ok && vk::Immediate([](VkCommandBuffer cmd) {
        Barrier(cmd, s.grads, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    s.gradsFresh = false;
    // The 16-bit target, proven once, as the OpenGL path does.
    ok = ok && EnsureTarget(8, 8, 8, 8);
    FreeTarget();
    if (!ok) { Shutdown(); return false; }
    return true;
}

bool Render(const Streams& in, int w, int h, int capW, int capH) {
    if (!s.comp || w <= 0 || h <= 0 || !EnsureTarget(w, h, capW, capH)) return false;
    VkBuffer verts = VK_NULL_HANDLE, dots = VK_NULL_HANDLE, segs = VK_NULL_HANDLE;
    VkDeviceSize vOff = 0, dOff = 0, sOff = 0;
    if ((in.vertCount > 0 && !vk::Transient(in.verts, size_t(in.vertCount) * kVtxBytes, verts, vOff)) ||
        (in.dotCount > 0 && !vk::Transient(in.dots, size_t(in.dotCount) * kDotBytes, dots, dOff)) ||
        (in.segCount > 0 && !vk::Transient(in.segs, size_t(in.segCount) * kSegBytes, segs, sOff)))
        return false;
    // Grown before anything is recorded: a new table gets a new set.
    if (in.gradRows > s.gradRows && !EnsureGrads(in.gradRows + in.gradRows / 2)) return false;

    bool ok = true;
    auto record = [&](VkCommandBuffer cmd) {
        if (!RecordGrads(cmd, in)) { ok = false; return; }
        VkClearValue cv{};
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = s.pass;
        bi.framebuffer = s.framebuffer;
        bi.renderArea.extent = {uint32_t(w), uint32_t(h)};
        bi.clearValueCount = 1;
        bi.pClearValues = &cv;
        vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport vp{0, 0, float(w), float(h), 0, 1};
        const VkRect2D sc{{0, 0}, {uint32_t(w), uint32_t(h)}};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        Push p{};
        p.size[0] = float(w); p.size[1] = float(h);
        vkCmdPushConstants(cmd, s.drawLayout, kStages, 0, sizeof(p), &p);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.drawLayout, 0, 1, &s.drawSet, 0, nullptr);
        int cur = -1, lastBlend = -1;
        for (int k = 0; k < in.batchCount; ++k) {
            const Batch& b = in.batches[k];
            if (b.count <= 0 || b.type < 0 || b.type > 2) continue;
            const int blend = b.blend == 1 ? 1 : 0;
            if (b.type != cur || blend != lastBlend)
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.draw[b.type][blend]);
            if (b.type != cur) {
                if (b.type == 0) {
                    vkCmdBindVertexBuffers(cmd, 0, 1, &verts, &vOff);
                } else {
                    const VkBuffer bufs[2] = {s.corners, b.type == 1 ? dots : segs};
                    const VkDeviceSize offs[2] = {0, b.type == 1 ? dOff : sOff};
                    vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
                }
            }
            cur = b.type;
            lastBlend = blend;
            if (b.type == 0) vkCmdDraw(cmd, uint32_t(b.count), 1, uint32_t(b.first), 0);
            else vkCmdDraw(cmd, 6, uint32_t(b.count), 0, uint32_t(b.first));
        }
        vkCmdEndRenderPass(cmd);
    };

    if (VkCommandBuffer cmd = standalone ? VK_NULL_HANDLE : vk::CallbackCommandBuffer()) {
        if (!vk::SuspendPass(cmd)) return false;   // not on the main window: nothing to draw into
        record(cmd);
        vk::ResumePass(cmd);
        return ok;
    }
    return vk::Immediate(record) && ok;
}

void Draw(const Composite& c) {
    VkCommandBuffer cmd = vk::CallbackCommandBuffer();
    if (!cmd || !s.targetSet || c.fbw <= 0 || c.fbh <= 0) return;
    Push p{};
    p.rect[0] = float(c.rx0 / double(c.fbw) * 2 - 1);
    p.rect[1] = float(c.ry0 / double(c.fbh) * 2 - 1);
    p.rect[2] = float(c.rx1 / double(c.fbw) * 2 - 1);
    p.rect[3] = float(c.ry1 / double(c.fbh) * 2 - 1);
    p.win[0] = c.winX; p.win[1] = c.winY; p.win[2] = c.winW; p.win[3] = c.winH;
    p.off[0] = c.rx0; p.off[1] = c.ry0;
    p.key = c.keyed ? 1 : 0;
    p.flipHeight = float(c.fbh);
    p.edge = c.edge;
    const VkViewport vp{0, 0, float(c.fbw), float(c.fbh), 0, 1};
    const VkRect2D sc{{0, 0}, {uint32_t(c.fbw), uint32_t(c.fbh)}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.comp);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.compLayout, 0, 1, &s.targetSet, 0, nullptr);
    vkCmdPushConstants(cmd, s.compLayout, kStages, 0, sizeof(p), &p);
    vkCmdDraw(cmd, 6, 1, 0, 0);
}

bool ReadBack(int w, int h, std::vector<uint16_t>& rgba) {
    if (!s.target || w <= 0 || h <= 0 || w > s.tw || h > s.th) return false;
    const VkDeviceSize bytes = VkDeviceSize(w) * h * 8;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* map = nullptr;
    if (!vk::HostBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr, buf, mem, &map)) return false;
    const bool ok = vk::Immediate([&](VkCommandBuffer cmd) {
        Barrier(cmd, s.target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {uint32_t(w), uint32_t(h), 1};
        vkCmdCopyImageToBuffer(cmd, s.target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &r);
        Barrier(cmd, s.target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    if (ok) {
        rgba.resize(size_t(w) * h * 4);
        std::memcpy(rgba.data(), map, size_t(bytes));
    }
    vkUnmapMemory(s.device, mem);
    vkDestroyBuffer(s.device, buf, nullptr);
    vkFreeMemory(s.device, mem, nullptr);
    return ok;
}

bool HasTarget() { return s.target != VK_NULL_HANDLE; }

void Standalone(bool on) { standalone = on; }

void FreeTarget() {
    if (s.target || s.framebuffer) RetireImage(s.target, s.targetMem, s.targetView, s.framebuffer);
    RetireSet(s.targetSet);
    s.target = VK_NULL_HANDLE; s.targetMem = VK_NULL_HANDLE; s.targetView = VK_NULL_HANDLE;
    s.framebuffer = VK_NULL_HANDLE; s.targetSet = VK_NULL_HANDLE;
    s.tw = s.th = 0;
}

void Shutdown() {
    if (!s.device) { s = State{}; return; }
    vk::WaitIdle();
    const VkDevice d = s.device;
    for (auto& row : s.draw)
        for (VkPipeline p : row)
            if (p) vkDestroyPipeline(d, p, nullptr);
    if (s.comp) vkDestroyPipeline(d, s.comp, nullptr);
    if (s.framebuffer) vkDestroyFramebuffer(d, s.framebuffer, nullptr);
    for (VkImageView v : {s.targetView, s.gradsView, s.sprView})
        if (v) vkDestroyImageView(d, v, nullptr);
    for (VkImage i : {s.target, s.grads, s.spr})
        if (i) vkDestroyImage(d, i, nullptr);
    if (s.corners) vkDestroyBuffer(d, s.corners, nullptr);
    for (VkDeviceMemory m : {s.targetMem, s.gradsMem, s.sprMem, s.cornersMem})
        if (m) vkFreeMemory(d, m, nullptr);
    if (s.pool) vkDestroyDescriptorPool(d, s.pool, nullptr);   // its sets with it
    if (s.linear) vkDestroySampler(d, s.linear, nullptr);
    if (s.nearest) vkDestroySampler(d, s.nearest, nullptr);
    if (s.pass) vkDestroyRenderPass(d, s.pass, nullptr);
    if (s.drawLayout) vkDestroyPipelineLayout(d, s.drawLayout, nullptr);
    if (s.compLayout) vkDestroyPipelineLayout(d, s.compLayout, nullptr);
    if (s.drawSetLayout) vkDestroyDescriptorSetLayout(d, s.drawSetLayout, nullptr);
    if (s.compSetLayout) vkDestroyDescriptorSetLayout(d, s.compSetLayout, nullptr);
    s = State{};
}
} // namespace kaidan::gpu::cutin_vk

#else

namespace kaidan::gpu::cutin_vk {
bool Setup(const float*, int) { return false; }
bool Render(const cutin::Streams&, int, int, int, int) { return false; }
void Draw(const cutin::Composite&) {}
bool ReadBack(int, int, std::vector<uint16_t>&) { return false; }
bool HasTarget() { return false; }
void FreeTarget() {}
void Shutdown() {}
void Standalone(bool) {}
}

#endif
