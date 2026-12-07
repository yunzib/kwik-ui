// ============================================================================
// 实现: kwik.render.vulkan.pipeline_factory
// 状态矩阵按 8 维差异枚举填值——固定值（CULL_NONE/FRONT_FACE_CLOCKWISE/
// MS 1x/TOPOLOGY_TRIANGLE_LIST）与 6 个 renderer 手写版逐值一致。
// ============================================================================

#include "vulkan/vulkan.h"

#include "kwik/render/vulkan/pipeline_factory.h"

#include "kwik/std_umbrella.h"

PipeBundle makePipeline(VkDevice device, VkPipelineCache cache, const PipeDesc &d) {
    PipeBundle out;

    // ── ① shader module（用毕即毁）──
    VkShaderModuleCreateInfo vci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    vci.codeSize = d.vertSize;
    vci.pCode = reinterpret_cast<const std::uint32_t *>(d.vertSpv);
    VkShaderModule vert = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &vci, nullptr, &vert) != VK_SUCCESS) return {};

    VkShaderModuleCreateInfo fci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    fci.codeSize = d.fragSize;
    fci.pCode = reinterpret_cast<const std::uint32_t *>(d.fragSpv);
    VkShaderModule frag = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &fci, nullptr, &frag) != VK_SUCCESS) {
        vkDestroyShaderModule(device, vert, nullptr);
        return {};
    }

    // ── ② setLayout/layout（外部 layout 传入则全部复用，跳过自建）──
    if (d.externalLayout != VK_NULL_HANDLE) {
        out.layout = d.externalLayout;
        out.setLayout = d.externalSetLayout;    // 供调用方记录（通常同源）
        // shader module 已建——直接进入管线创建（layout 阶段无工作）
        //（下方 setLayout/layout 分支以 externalSetLayout 已置而跳过）
    }
    if (d.externalLayout == VK_NULL_HANDLE && d.externalSetLayout != VK_NULL_HANDLE) {
        out.setLayout = d.externalSetLayout;
    } else if (d.externalLayout == VK_NULL_HANDLE && !d.descBindings.empty()) {
        VkDescriptorSetLayoutCreateInfo dsl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dsl.bindingCount = static_cast<std::uint32_t>(d.descBindings.size());
        dsl.pBindings = d.descBindings.data();
        if (vkCreateDescriptorSetLayout(device, &dsl, nullptr, &out.setLayout) != VK_SUCCESS) {
            vkDestroyShaderModule(device, vert, nullptr);
            vkDestroyShaderModule(device, frag, nullptr);
            return {};
        }
    }

    // ── ③ pipelineLayout ──
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, d.pushSize};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    if (out.setLayout != VK_NULL_HANDLE) {
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &out.setLayout;
    }
    if (d.pushSize > 0) {
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
    }
    if (d.externalLayout != VK_NULL_HANDLE) {
        // 复用外部 layout，不创建
    } else if (vkCreatePipelineLayout(device, &plci, nullptr, &out.layout) != VK_SUCCESS) {
        if (out.setLayout != VK_NULL_HANDLE && out.setLayout != d.externalSetLayout)
            vkDestroyDescriptorSetLayout(device, out.setLayout, nullptr);
        vkDestroyShaderModule(device, vert, nullptr);
        vkDestroyShaderModule(device, frag, nullptr);
        return {};
    }

    // ── ④ 状态矩阵（按差异枚举填值，固定值与各 renderer 手写版逐值一致）──
    VkPipelineShaderStageCreateInfo stages[2]{
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr},
    };

    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = static_cast<std::uint32_t>(d.bindings.size());
    vi.pVertexBindingDescriptions = d.bindings.data();
    vi.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(d.attrs.size());
    vi.pVertexAttributeDescriptions = d.attrs.data();

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // depth：主 pass 子通道带 D16 附件——禁用态也必须提供该结构
    //（0.2.10 SDF 裁剪后无 stencil；D16_UNORM 全屏附件，mesh 3D 专用）
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    switch (d.depthStencil) {
    case PipeDesc::DS::DepthWrite:
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        break;
    case PipeDesc::DS::Off:
    default:
        break;    // 全关
    }

    // 混合形态。Write 不混合但全通道直写（离屏 blur）
    VkPipelineColorBlendAttachmentState cba{};
    switch (d.blend) {
    case PipeDesc::Blend::SrcOver:
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.colorBlendOp = VK_BLEND_OP_ADD;
        cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;    // 6 家手写版逐值一致
        cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        break;
    case PipeDesc::Blend::Write:
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        break;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    // 动态态：viewport+scissor 两态（stencil 动态态随 stencil 路径删除）
    VkDynamicState dyn2[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn2;

    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = out.layout;
    ci.renderPass = d.renderPass;
    ci.subpass = 0;

    // ── ⑤ 创建 + 统一回收 ──
    if (vkCreateGraphicsPipelines(device, cache, 1, &ci, nullptr, &out.pipeline) != VK_SUCCESS) {
        // 只回收自建对象：externalLayout 是调用方借入的，销毁它会连累引用
        // 它的已建管线（rect 的 fill / backdrop 的 blurH），调用方 destroy()
        // 再销毁一次 → 双重销毁
        if (out.layout != VK_NULL_HANDLE && out.layout != d.externalLayout)
            vkDestroyPipelineLayout(device, out.layout, nullptr);
        if (out.setLayout != VK_NULL_HANDLE && out.setLayout != d.externalSetLayout)
            vkDestroyDescriptorSetLayout(device, out.setLayout, nullptr);
        vkDestroyShaderModule(device, vert, nullptr);
        vkDestroyShaderModule(device, frag, nullptr);
        return {};
    }

    vkDestroyShaderModule(device, vert, nullptr);
    vkDestroyShaderModule(device, frag, nullptr);
    return out;
}
