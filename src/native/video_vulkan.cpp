// See video_vulkan.hpp. The shaders are shaders/video.glsl.
#include "video_vulkan.hpp"

#ifdef KAIDAN_NATIVE_VULKAN
#include "vulkan_internal.hpp"
#include "native_gpu.hpp"
#include "duel_engine.hpp"
#include <memory>

namespace kaidan::gpu::video_vk {
namespace {
#include "shaders/video_spv.inc"

struct Params { float off[4], col0[4], col1[4], col2[4]; };

// Shared by every clip; made with the first and freed with the last.
struct Pass {
    VkDevice device = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    int users = 0;
} pass;

void FreePass() {
    const VkDevice d = pass.device;
    if (d) {
        if (pass.pipeline) vkDestroyPipeline(d, pass.pipeline, nullptr);
        if (pass.pass) vkDestroyRenderPass(d, pass.pass, nullptr);
        if (pass.layout) vkDestroyPipelineLayout(d, pass.layout, nullptr);
        if (pass.setLayout) vkDestroyDescriptorSetLayout(d, pass.setLayout, nullptr);
        if (pass.sampler) vkDestroySampler(d, pass.sampler, nullptr);
    }
    pass = Pass{};
}

VkShaderModule Module(VkDevice d, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo i{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    i.codeSize = bytes;
    i.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(d, &i, nullptr, &m);
    return m;
}

bool EnsurePass() {
    const VkDevice d = vk::DeviceHandle();
    if (!d) return false;
    if (pass.device == d && pass.pipeline) return true;
    if (pass.device && pass.device != d) pass = Pass{};   // a device gone: its objects with it
    pass.device = d;
    VkDescriptorSetLayoutBinding b[3]{};
    for (uint32_t i = 0; i < 3; ++i) {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 3;
    li.pBindings = b;
    bool ok = vkCreateDescriptorSetLayout(d, &li, nullptr, &pass.setLayout) == VK_SUCCESS;
    if (ok) {
        const VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Params)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &pass.setLayout;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pc;
        ok = vkCreatePipelineLayout(d, &pl, nullptr, &pass.layout) == VK_SUCCESS;
    }
    if (ok) {
        // Every pixel is written: nothing to keep from before.
        VkAttachmentDescription att{};
        att.format = VK_FORMAT_R8G8B8A8_UNORM;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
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
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;   // after earlier frames have drawn the target
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;                     // before this frame draws it
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1;
        rp.pAttachments = &att;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        ok = vkCreateRenderPass(d, &rp, nullptr, &pass.pass) == VK_SUCCESS;
    }
    if (ok) {
        VkShaderModule v = Module(d, kVsVideo, sizeof(kVsVideo)), f = Module(d, kFsVideo, sizeof(kFsVideo));
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        st[0].module = v;
        st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].module = f;
        st[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState att{};
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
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
        pi.layout = pass.layout;
        pi.renderPass = pass.pass;
        ok = v && f && vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &pi, nullptr, &pass.pipeline) == VK_SUCCESS;
        if (v) vkDestroyShaderModule(d, v, nullptr);
        if (f) vkDestroyShaderModule(d, f, nullptr);
    }
    if (ok) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = VK_LOD_CLAMP_NONE;
        ok = vkCreateSampler(d, &si, nullptr, &pass.sampler) == VK_SUCCESS;
    }
    if (!ok) {
        engine::DebugLog("[video] Vulkan conversion pass failed\n");
        FreePass();
    }
    return ok;
}

// What a queued conversion needs. Held by the queue as well as the handle,
// and inert once the handle is destroyed.
struct Clip {
    bool alive = true;
    bool fresh = true;                       // planes not yet written
    int w = 0, h = 0, cw = 0, ch = 0;
    VkImage plane[3] = {};
    VkDeviceMemory planeMem[3] = {};
    VkImageView planeView[3] = {};
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkImage targetImage = VK_NULL_HANDLE;
};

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
} // namespace

struct Yuv {
    std::shared_ptr<Clip> clip;
    unsigned target = 0;
};

Yuv* Create(int w, int h) {
    if (w <= 0 || h <= 0 || !EnsurePass()) return nullptr;
    const VkDevice d = pass.device;
    auto c = std::make_shared<Clip>();
    c->w = w; c->h = h; c->cw = (w + 1) / 2; c->ch = (h + 1) / 2;
    ++pass.users;
    Yuv* y = new Yuv;
    y->clip = c;
    bool ok = true;
    for (int i = 0; i < 3 && ok; ++i) {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = VK_FORMAT_R8_UNORM;
        ii.extent = {uint32_t(i == 0 ? w : c->cw), uint32_t(i == 0 ? h : c->ch), 1};
        ii.mipLevels = ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ok = vkCreateImage(d, &ii, nullptr, &c->plane[i]) == VK_SUCCESS;
        if (ok) {
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(d, c->plane[i], &req);
            ok = vk::AllocateDevice(req, c->planeMem[i]) &&
                 vkBindImageMemory(d, c->plane[i], c->planeMem[i], 0) == VK_SUCCESS;
        }
        if (ok) {
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = c->plane[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = VK_FORMAT_R8_UNORM;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            ok = vkCreateImageView(d, &vi, nullptr, &c->planeView[i]) == VK_SUCCESS;
        }
    }
    if (ok) {
        const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 1;
        pi.poolSizeCount = 1;
        pi.pPoolSizes = &ps;
        ok = vkCreateDescriptorPool(d, &pi, nullptr, &c->pool) == VK_SUCCESS;
    }
    if (ok) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = c->pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &pass.setLayout;
        ok = vkAllocateDescriptorSets(d, &ai, &c->set) == VK_SUCCESS;
    }
    if (ok) {
        VkDescriptorImageInfo ii[3];
        VkWriteDescriptorSet wr[3];
        for (uint32_t i = 0; i < 3; ++i) {
            ii[i] = {pass.sampler, c->planeView[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            wr[i] = VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            wr[i].dstSet = c->set;
            wr[i].dstBinding = i;
            wr[i].descriptorCount = 1;
            wr[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            wr[i].pImageInfo = &ii[i];
        }
        vkUpdateDescriptorSets(d, 3, wr, 0, nullptr);
        VkImageView targetView = VK_NULL_HANDLE;
        y->target = vk::TexCreateTarget(w, h, c->targetImage, targetView);
        ok = y->target != 0;
        if (ok) {
            VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fi.renderPass = pass.pass;
            fi.attachmentCount = 1;
            fi.pAttachments = &targetView;
            fi.width = uint32_t(w);
            fi.height = uint32_t(h);
            fi.layers = 1;
            ok = vkCreateFramebuffer(d, &fi, nullptr, &c->framebuffer) == VK_SUCCESS;
        }
    }
    if (!ok) {
        // The target, if made, is not handed out: free it here.
        if (y->target) TexDestroy(y->target);
        y->target = 0;
        Destroy(y);
        return nullptr;
    }
    return y;
}

unsigned Target(const Yuv* y) { return y ? y->target : 0; }

bool Convert(Yuv* y, const unsigned char* const planes[3], const int pitch[3],
             const float off[3], const float mat[9]) {
    if (!y || !y->clip || !pass.pipeline) return false;
    std::shared_ptr<Clip> c = y->clip;
    VkBuffer buf[3] = {};
    VkDeviceSize at[3] = {};
    for (int i = 0; i < 3; ++i) {
        const int rows = i == 0 ? c->h : c->ch, cols = i == 0 ? c->w : c->cw;
        if (!planes[i] || pitch[i] < cols) return false;
        // Rows as the decoder left them, `pitch` bytes apart.
        const size_t bytes = size_t(pitch[i]) * size_t(rows - 1) + size_t(cols);
        if (!vk::Transient(planes[i], bytes, buf[i], at[i])) return false;
    }
    const Params p{{off[0], off[1], off[2], 0},
                   {mat[0], mat[1], mat[2], 0}, {mat[3], mat[4], mat[5], 0}, {mat[6], mat[7], mat[8], 0}};
    const int rowLen[3] = {pitch[0], pitch[1], pitch[2]};
    return vk::QueueWork(c->targetImage, [c, p, rowLen, buf0 = buf[0], buf1 = buf[1], buf2 = buf[2],
                                          at0 = at[0], at1 = at[1], at2 = at[2]](VkCommandBuffer cmd) {
        if (!c->alive) return;
        const VkBuffer bufs[3] = {buf0, buf1, buf2};
        const VkDeviceSize ats[3] = {at0, at1, at2};
        for (int i = 0; i < 3; ++i) {
            // Earlier frames' conversions may still be reading the plane.
            Barrier(cmd, c->plane[i], c->fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy r{};
            r.bufferOffset = ats[i];
            r.bufferRowLength = uint32_t(rowLen[i]);
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.imageExtent = {uint32_t(i == 0 ? c->w : c->cw), uint32_t(i == 0 ? c->h : c->ch), 1};
            vkCmdCopyBufferToImage(cmd, bufs[i], c->plane[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
            Barrier(cmd, c->plane[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }
        c->fresh = false;
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = pass.pass;
        bi.framebuffer = c->framebuffer;
        bi.renderArea.extent = {uint32_t(c->w), uint32_t(c->h)};
        vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport vp{0, 0, float(c->w), float(c->h), 0, 1};
        const VkRect2D sc{{0, 0}, {uint32_t(c->w), uint32_t(c->h)}};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass.pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass.layout, 0, 1, &c->set, 0, nullptr);
        vkCmdPushConstants(cmd, pass.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
    });
}

void Destroy(Yuv* y) {
    if (!y) return;
    if (std::shared_ptr<Clip> c = y->clip) {
        c->alive = false;   // a conversion still queued records nothing
        const VkDevice d = pass.device;
        vk::Defer([d, c] {
            if (c->framebuffer) vkDestroyFramebuffer(d, c->framebuffer, nullptr);
            if (c->pool) vkDestroyDescriptorPool(d, c->pool, nullptr);
            for (int i = 0; i < 3; ++i) {
                if (c->planeView[i]) vkDestroyImageView(d, c->planeView[i], nullptr);
                if (c->plane[i]) vkDestroyImage(d, c->plane[i], nullptr);
                if (c->planeMem[i]) vkFreeMemory(d, c->planeMem[i], nullptr);
            }
            if (--pass.users <= 0 && pass.device == d) FreePass();
        });
    }
    delete y;
}
} // namespace kaidan::gpu::video_vk

#else

namespace kaidan::gpu::video_vk {
struct Yuv {};
Yuv* Create(int, int) { return nullptr; }
unsigned Target(const Yuv*) { return 0; }
bool Convert(Yuv*, const unsigned char* const[3], const int[3], const float[3], const float[9]) { return false; }
void Destroy(Yuv*) {}
}

#endif
