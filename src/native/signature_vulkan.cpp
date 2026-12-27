// The single cards' cut-ins on native Vulkan. The picture is one of the
// renderer's own textures: its set (one sampled image) is set 0 here too, and
// set 1 holds the sampler.
#include "signature_d3d11.hpp"

#ifdef KAIDAN_NATIVE_VULKAN
#include "vulkan_internal.hpp"

namespace kaidan::gpu::signature_vk {
using signature::kNumbers;

namespace {
#include "shaders/aeternum_spv.inc"

constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

struct State {
    VkDevice device = VK_NULL_HANDLE;
    VkDescriptorSetLayout texLayout = VK_NULL_HANDLE, smpLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet smpSet = VK_NULL_HANDLE;
    VkSampler smp = VK_NULL_HANDLE;
} s;

VkShaderModule Module(const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo i{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    i.codeSize = bytes;
    i.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(s.device, &i, nullptr, &m);
    return m;
}

VkDescriptorSetLayout OneSlot(VkDescriptorType type) {
    VkDescriptorSetLayoutBinding b{};
    b.descriptorType = type;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1;
    li.pBindings = &b;
    VkDescriptorSetLayout l = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(s.device, &li, nullptr, &l);
    return l;
}

// A twin of the main window's pass to build against: the real one is replaced
// when the window is resized, which can happen while the driver is still at it.
VkRenderPass TwinPass(VkFormat format) {
    VkAttachmentDescription att{};
    att.format = format;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dep{};                     // as ImGui's own
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = 1;
    rp.pAttachments = &att;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    rp.dependencyCount = 1;
    rp.pDependencies = &dep;
    VkRenderPass pass = VK_NULL_HANDLE;
    vkCreateRenderPass(s.device, &rp, nullptr, &pass);
    return pass;
}

VkPipeline MakePipeline(VkRenderPass pass) {
    VkShaderModule v = Module(kVsAeternum, sizeof(kVsAeternum)), f = Module(kFsAeternum, sizeof(kFsAeternum));
    VkPipeline p = VK_NULL_HANDLE;
    if (v && f) {
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        st[0].module = v;
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].module = f;
        st[0].pName = st[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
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
        VkPipelineColorBlendAttachmentState att{};
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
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
        pi.layout = s.layout;
        pi.renderPass = pass;
        if (vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1, &pi, nullptr, &p) != VK_SUCCESS) p = VK_NULL_HANDLE;
    }
    if (v) vkDestroyShaderModule(s.device, v, nullptr);
    if (f) vkDestroyShaderModule(s.device, f, nullptr);
    return p;
}
}

bool Setup() {
    s = State{};
    s.device = vk::DeviceHandle();
    const VkFormat format = vk::MainFormat();
    if (!s.device || format == VK_FORMAT_UNDEFINED) return false;
    s.texLayout = OneSlot(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    s.smpLayout = OneSlot(VK_DESCRIPTOR_TYPE_SAMPLER);
    bool ok = s.texLayout && s.smpLayout;
    if (ok) {
        const VkDescriptorSetLayout sets[] = {s.texLayout, s.smpLayout};
        const VkPushConstantRange pc{kStages, 0, sizeof(float) * 4 * kNumbers};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 2;
        pl.pSetLayouts = sets;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pc;
        ok = vkCreatePipelineLayout(s.device, &pl, nullptr, &s.layout) == VK_SUCCESS;
    }
    if (ok) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ok = vkCreateSampler(s.device, &si, nullptr, &s.smp) == VK_SUCCESS;
    }
    if (ok) {
        const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_SAMPLER, 1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 1;
        pi.poolSizeCount = 1;
        pi.pPoolSizes = &ps;
        ok = vkCreateDescriptorPool(s.device, &pi, nullptr, &s.pool) == VK_SUCCESS;
    }
    if (ok) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = s.pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &s.smpLayout;
        ok = vkAllocateDescriptorSets(s.device, &ai, &s.smpSet) == VK_SUCCESS;
    }
    if (ok) {
        VkDescriptorImageInfo ii{s.smp, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = s.smpSet;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(s.device, 1, &w, 0, nullptr);
        const VkRenderPass pass = TwinPass(format);
        if (pass) {
            s.pipe = MakePipeline(pass);
            vkDestroyRenderPass(s.device, pass, nullptr);
        }
        ok = s.pipe != VK_NULL_HANDLE;
    }
    return ok;                                     // what a failure leaves is freed by Shutdown
}

void Draw(const float (&v)[kNumbers][4], ImTextureID picture, int fbw, int fbh) {
    VkCommandBuffer cmd = vk::CallbackCommandBuffer();
    if (!cmd || !s.pipe || !picture || fbw <= 0 || fbh <= 0) return;
    const VkViewport vp{0, 0, float(fbw), float(fbh), 0, 1};
    const VkRect2D sc{{0, 0}, {uint32_t(fbw), uint32_t(fbh)}};
    const VkDescriptorSet sets[] = {(VkDescriptorSet)(uint64_t)picture, s.smpSet};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 2, sets, 0, nullptr);
    vkCmdPushConstants(cmd, s.layout, kStages, 0, sizeof(v), v);
    vkCmdDraw(cmd, 6, 1, 0, 0);
}

void Shutdown() {
    if (!s.device || !vk::DeviceHandle()) { s = State{}; return; }
    vk::WaitIdle();
    if (s.pipe) vkDestroyPipeline(s.device, s.pipe, nullptr);
    if (s.pool) vkDestroyDescriptorPool(s.device, s.pool, nullptr);
    if (s.smp) vkDestroySampler(s.device, s.smp, nullptr);
    if (s.layout) vkDestroyPipelineLayout(s.device, s.layout, nullptr);
    if (s.texLayout) vkDestroyDescriptorSetLayout(s.device, s.texLayout, nullptr);
    if (s.smpLayout) vkDestroyDescriptorSetLayout(s.device, s.smpLayout, nullptr);
    s = State{};
}
}

#else

namespace kaidan::gpu::signature_vk {
bool Setup() { return false; }
void Draw(const float (&)[signature::kNumbers][4], ImTextureID, int, int) {}
void Shutdown() {}
}

#endif
