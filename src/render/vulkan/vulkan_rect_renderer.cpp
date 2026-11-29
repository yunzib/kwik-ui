module;
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
#define _GLIBCXX_INCLUDE_NEXT_C_HEADERS 1
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）
#define _MM_MALLOC_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#define _CPUID_H_INCLUDED
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "rect_shaders.h"

module kwik.render.vulkan.rect_renderer;
import kwik.render.vulkan.context;
import kwik.render.vulkan.pipeline_factory;    // 管线工厂（§四）
import kwik.core.types;
import std;
// ── PushConstants (128 byte, 必须与 rect.slang 对齐) ──────
namespace {
struct PushConstants {
    float topLeftX, topLeftY;
    float sizeX, sizeY;
    float fillR, fillG, fillB, fillA;
    float radius;
    float borderWidth;
    float _pad0, _pad1;
    float borderR, borderG, borderB, borderA;
    float opacity;
    std::uint32_t drawMode;
    float shadowOffsetX, shadowOffsetY;   // 渐变复用：linear=起点 / radial=中心（相对 rect 左上）
    float shadowBlur;
    float sdfOffset;                      // AA 外扩量：quad 外扩 e、size/radius 同步放大，
                                          // shader SDF 加回 e（fill/gradient/stroke = 1，
                                          // shadow/segment = 0）
    float viewportW, viewportH;
    float m00, m01, m02, m10, m11, m12;   // ← 2D 变换矩阵
    float gradientVecX, gradientVecY;     // ← 渐变：linear=终点-起点向量 / radial=(半径,0)
};
static_assert(sizeof(PushConstants) == 128, "PushConstants size mismatch");   // 128 = Vulkan maxPushConstantsSize 保证下限
}    // namespace

RectRenderer::~RectRenderer() {
    destroy();
}
void RectRenderer::destroy() {
    if (fillPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, fillPipeline_, nullptr);
    if (strokePipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, strokePipeline_, nullptr);
    if (shadowPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, shadowPipeline_, nullptr);
    if (pipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    fillPipeline_ = strokePipeline_ = shadowPipeline_ = VK_NULL_HANDLE;
    pipelineLayout_ = VK_NULL_HANDLE;
    // ── clip UBO（0.2.10 SDF 裁剪）──
    if (clipDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, clipDescPool_, nullptr);
    if (clipSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, clipSetLayout_, nullptr);
    if (clipUbo_ != VK_NULL_HANDLE) vkDestroyBuffer(device_, clipUbo_, nullptr);
    if (clipUboMemory_ != VK_NULL_HANDLE) vkFreeMemory(device_, clipUboMemory_, nullptr);
    clipDescPool_ = VK_NULL_HANDLE;
    clipSetLayout_ = VK_NULL_HANDLE;
    clipUbo_ = VK_NULL_HANDLE;
    clipUboMemory_ = VK_NULL_HANDLE;
    clipUboMapped_ = nullptr;
    frameSlot_ = 0;
}
// ================================================================
// create — 创建 fill / stroke / shadow 三条管线 + clip UBO
// ================================================================
bool RectRenderer::create(VkDevice device, VkPhysicalDevice physicalDevice, VkPipelineCache cache, VkRenderPass renderPass,
                          VkBuffer vertexBuffer, VkBuffer indexBuffer) {
    device_ = device;
    vertexBuffer_ = vertexBuffer;
    indexBuffer_ = indexBuffer;
    // ── 管线经工厂创建（清单 §四）：fill/stroke/shadow 同参三份（drawMode 在
    //    push constant 区分）。0.2.10 SDF 裁剪：stencil 掩码写入管线删除，
    //    圆角覆盖 = 片元读 clip UBO（set 0）。
    static const VkVertexInputBindingDescription vtxBind{0, 2 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX};
    static const VkVertexInputAttributeDescription vtxAttr{0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
    static const VkDescriptorSetLayoutBinding clipBinding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                                          VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    PipeDesc pd;
    pd.vertSpv = kwik::shader::kRectVert;  pd.vertSize = kwik::shader::kRectVertSize;
    pd.fragSpv = kwik::shader::kRectFrag;  pd.fragSize = kwik::shader::kRectFragSize;
    pd.bindings = {&vtxBind, 1};
    pd.attrs = {&vtxAttr, 1};
    pd.pushSize = sizeof(PushConstants);
    pd.blend = PipeDesc::Blend::SrcOver;
    pd.depthStencil = PipeDesc::DS::Off;
    pd.descBindings = {&clipBinding, 1};
    pd.renderPass = renderPass;

    auto b0 = makePipeline(device_, cache, pd);
    if (b0.pipeline == VK_NULL_HANDLE) { destroy(); return false; }
    fillPipeline_ = b0.pipeline;
    pipelineLayout_ = b0.layout;
    clipSetLayout_ = b0.setLayout;

    pd.externalLayout = pipelineLayout_;    // 后两条复用
    pd.externalSetLayout = clipSetLayout_;
    auto bs = makePipeline(device_, cache, pd);
    auto bh = makePipeline(device_, cache, pd);
    if (bs.pipeline == VK_NULL_HANDLE || bh.pipeline == VK_NULL_HANDLE) { destroy(); return false; }
    strokePipeline_ = bs.pipeline;
    shadowPipeline_ = bh.pipeline;

    // ── clip UBO：3 帧槽 × 256B 步距（minUniformBufferOffsetAlignment 上限
    //    常见 256；host-coherent 即写即对后续命令提交可见）──
    constexpr VkDeviceSize kSlotStride = 256;
    if (!VulkanContext::createBuffer(device, physicalDevice, 3 * kSlotStride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                     clipUbo_, clipUboMemory_)) {
        destroy();
        return false;
    }
    if (vkMapMemory(device_, clipUboMemory_, 0, 3 * kSlotStride, 0,
                    reinterpret_cast<void **>(&clipUboMapped_)) != VK_SUCCESS) {
        destroy();
        return false;
    }
    // 初始哨兵：halfW<0 = 无裁剪
    const SdfClip noClip{0.0f, 0.0f, -1.0f, -1.0f, 0.0f};
    for (int i = 0; i < 3; i++) {
        std::memcpy(clipUboMapped_ + i * kSlotStride, &noClip, sizeof(SdfClip));
    }

    // ── 描述符：每帧槽一份 set（offset = 槽×256B），池 3 份 ──
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 3;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(device_, &pi, nullptr, &clipDescPool_) != VK_SUCCESS) {
        destroy();
        return false;
    }
    for (int i = 0; i < 3; i++) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = clipDescPool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &clipSetLayout_;
        if (vkAllocateDescriptorSets(device_, &ai, &clipSets_[i]) != VK_SUCCESS) {
            destroy();
            return false;
        }
        VkDescriptorBufferInfo bi{clipUbo_, i * kSlotStride, sizeof(SdfClip) + sizeof(float) * 3};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = clipSets_[i];
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w.pBufferInfo = &bi;
        vkUpdateDescriptorSets(device_, 1, &w, 0, nullptr);
    }
    frameSlot_ = 0;

    return true;
}
// ================================================================
// beginFrameSlot / updateClipSdf — clip UBO 帧槽对齐与推进
// 步距 = 256B（槽基址 = 映射基址 + 槽×256B；SdfClip 20B 写入即可）
// ================================================================
void RectRenderer::beginFrameSlot(std::uint32_t frameSlot) {
    frameSlot_ = frameSlot % 3;
    constexpr VkDeviceSize kSlotStride = 256;
    SdfClip none{0.0f, 0.0f, -1.0f, -1.0f, 0.0f};    // 帧首哨兵：无裁剪
    std::memcpy(clipUboMapped_ + frameSlot_ * kSlotStride, &none, sizeof(SdfClip));
}
void RectRenderer::updateClipSdf(std::uint32_t frameSlot, const SdfClip &sdf) {
    constexpr VkDeviceSize kSlotStride = 256;
    std::memcpy(clipUboMapped_ + (frameSlot % 3) * kSlotStride, &sdf, sizeof(SdfClip));
}
// ================================================================
// 绘制方法
// ================================================================
void RectRenderer::clear(VkCommandBuffer cmd, VkExtent2D extent, const Color &color) {
    VkClearAttachment att{};
    att.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    att.clearValue.color = {{color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f}};
    VkClearRect cr{{{0, 0}, extent}, 0, 1};
    vkCmdClearAttachments(cmd, 1, &att, 1, &cr);
}


void RectRenderer::fillRect(VkCommandBuffer cmd, VkExtent2D extent, const Rect &rect, const Color &color,
                            const Transform2D &t) {
    fillRoundedRect(cmd, extent, rect, 0, color, Gradient{}, 1.0f, t);
}

void RectRenderer::fillRoundedRect(VkCommandBuffer cmd, VkExtent2D extent, const Rect &rect, float radius,
                                   const Color &color, const Gradient &gradient, float globalAlpha,
                                   const Transform2D &t) {
    // 渐变模式映射：None=0(fill) / Linear=4 / Radial=5，与 rect.slang fragment 分支对应
    std::uint32_t mode = 0;
    if (gradient.type == GradientType::Linear) mode = 4;
    else if (gradient.type == GradientType::Radial) mode = 5;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fillPipeline_);
    // clip UBO（set 0）：本绘制读取当前圆角裁剪 SDF（0.2.10 SDF 裁剪）
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &clipSets_[frameSlot_], 0,
                            nullptr);
    // AA 外扩：同 strokeRoundedRect（fill/gradient 模式共用此入口）
    constexpr float kSdfPad = 1.0f;
    PushConstants pc{};
    pc.topLeftX = rect.x - kSdfPad;
    pc.topLeftY = rect.y - kSdfPad;
    pc.sizeX    = rect.width + 2.0f * kSdfPad;
    pc.sizeY    = rect.height + 2.0f * kSdfPad;
    pc.fillR = color.r / 255.f;              // color0（Graphics 已烘焙透明度）
    pc.fillG = color.g / 255.f;
    pc.fillB = color.b / 255.f;
    pc.fillA = color.a / 255.f;
    pc.radius = radius + kSdfPad;
    pc.opacity = globalAlpha;
    pc.drawMode = mode;
    pc.sdfOffset = kSdfPad;
    // 渐变参数（相对 rect 左上，由 Graphics 换算好；quad 外扩 e → 锚点同步 +e）
    pc.shadowOffsetX = gradient.x0 + kSdfPad;
    pc.shadowOffsetY = gradient.y0 + kSdfPad;
    pc.gradientVecX  = gradient.x1;
    pc.gradientVecY  = gradient.y1;
    // 第二色复用 borderColor 通道
    pc.borderR = gradient.color1.r / 255.f;
    pc.borderG = gradient.color1.g / 255.f;
    pc.borderB = gradient.color1.b / 255.f;
    pc.borderA = gradient.color1.a / 255.f;
    pc.viewportW = static_cast<float>(extent.width);
    pc.viewportH = static_cast<float>(extent.height);
    pc.m00 = t.m00; pc.m01 = t.m01; pc.m02 = t.m02;
    pc.m10 = t.m10; pc.m11 = t.m11; pc.m12 = t.m12;
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PushConstants), &pc);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &off);
    vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
}

void RectRenderer::drawSegment(VkCommandBuffer cmd, VkExtent2D extent, float ax, float ay, float bx, float by,
                               float halfW, const Color &color, float globalAlpha, const Transform2D &t) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fillPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &clipSets_[frameSlot_], 0,
                            nullptr);    // clip UBO（SDF 裁剪）
    // 胶囊包围盒 = 两端点 ± halfW
    float x0 = std::min(ax, bx) - halfW;
    float y0 = std::min(ay, by) - halfW;
    float w = std::abs(bx - ax) + 2.0f * halfW;
    float h = std::abs(by - ay) + 2.0f * halfW;

    PushConstants pc{};
    pc.topLeftX = x0;
    pc.topLeftY = y0;
    pc.sizeX = w;
    pc.sizeY = h;
    pc.fillR = color.r / 255.f;
    pc.fillG = color.g / 255.f;
    pc.fillB = color.b / 255.f;
    pc.fillA = color.a / 255.f;
    pc.radius = halfW;    // 胶囊半径
    pc.opacity = globalAlpha;
    pc.drawMode = 3;    // segment 模式
    // 复用 borderColor 字段把线段端点（包围盒坐标）传给 shader
    pc.borderR = ax - x0;
    pc.borderG = ay - y0;    // a.xy
    pc.borderB = bx - x0;
    pc.borderA = by - y0;    // b.xy
    pc.viewportW = static_cast<float>(extent.width);
    pc.viewportH = static_cast<float>(extent.height);
    pc.m00 = t.m00;
    pc.m01 = t.m01;
    pc.m02 = t.m02;
    pc.m10 = t.m10;
    pc.m11 = t.m11;
    pc.m12 = t.m12;
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PushConstants), &pc);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &off);
    vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
}

void RectRenderer::strokeRoundedRect(VkCommandBuffer cmd, VkExtent2D extent, const Rect &rect, float radius,
                                     const Color &color, float strokeWidth, float globalAlpha, const Transform2D &t) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, strokePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &clipSets_[frameSlot_], 0,
                            nullptr);    // clip UBO（SDF 裁剪）
    PushConstants pc{};
    // AA 外扩（栅格化只覆盖像素中心在 quad 内的片元——不外扩时描边外缘过渡带
    // 被裁成仅形内半带）：quad 外扩 1 逻辑 px、size/radius 同步放大，shader 端
    // 外/内 SDF 加回 sdfOffset=1 → alpha=0.5 仍落在原始几何边上
    constexpr float kSdfPad = 1.0f;
    pc.topLeftX = rect.x - kSdfPad;
    pc.topLeftY = rect.y - kSdfPad;
    pc.sizeX = rect.width + 2.0f * kSdfPad;
    pc.sizeY = rect.height + 2.0f * kSdfPad;
    pc.radius = radius + kSdfPad;
    pc.borderWidth = strokeWidth;
    pc.borderR = color.r / 255.f;
    pc.borderG = color.g / 255.f;
    pc.borderB = color.b / 255.f;
    pc.borderA = color.a / 255.f;
    pc.opacity = globalAlpha;
    pc.drawMode = 1;
    pc.sdfOffset = kSdfPad;
    pc.viewportW = static_cast<float>(extent.width);
    pc.viewportH = static_cast<float>(extent.height);
    pc.m00 = t.m00;
    pc.m01 = t.m01;
    pc.m02 = t.m02;
    pc.m10 = t.m10;
    pc.m11 = t.m11;
    pc.m12 = t.m12;
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PushConstants), &pc);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &off);
    vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
}
void RectRenderer::drawShadow(VkCommandBuffer cmd, VkExtent2D extent, const Rect &rect, float radius,
                              const Shadow &shadow, float globalAlpha, const Transform2D &t) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &clipSets_[frameSlot_], 0,
                            nullptr);    // clip UBO（SDF 裁剪）
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &off);
    vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
    // 单层高斯（σ = blur/2，与 CSS 规范 blur = 2σ 对齐）：旧版四层叠不同 σ
    // 的 SrcOver 合成不是高斯（带台阶 + 4 倍 overdraw），层系数 {0.20,...}
    // 与 color.a 双乘（fillA 与 opacity 内各乘一次 → a²）峰值仅 ~0.12，
    // 现 color.a 只由 fillA 承载，opacity 只留 globalAlpha。
    // spread（CSS 第 4 值）经 gradientVec.y 透传：SDF 平行偏移 d-=spread，
    // 正值轮廓外扩 / 负值收缩（单边阴影三边退进本体）。
    // 扩边 pad = 1.5·blur + max(spread,0) + 1：blur 项覆盖 3σ 高斯尾（d=2σ
    // 处仍剩 13.5%，pad=blur 会留 quad 边界截断），spread 项保证外扩后的
    // 轮廓本体仍在 quad 内；offset 折入 topLeft（对称扩边下扩边中心 =
    // 原中心 + offset，shader 端无需再读 offset）；扩边量经 gradientVec.x
    // 回传，shader 把 SDF 半径缩回原矩形几何（扩边只扩 raster 不扩形状）。
    // 注意：View::effectBounds 的伤害外延须同步 ≥ 此 pad。
    const float blur = std::max(0.0f, shadow.blurRadius);
    const float pad = blur * 1.5f + std::max(shadow.spread, 0.0f) + 1.0f;
    PushConstants pc{};
    pc.topLeftX = rect.x + shadow.offsetX - pad;
    pc.topLeftY = rect.y + shadow.offsetY - pad;
    pc.sizeX = rect.width + pad * 2.0f;
    pc.sizeY = rect.height + pad * 2.0f;
    pc.fillR = shadow.color.r / 255.f;
    pc.fillG = shadow.color.g / 255.f;
    pc.fillB = shadow.color.b / 255.f;
    pc.fillA = shadow.color.a / 255.f;
    pc.radius = radius;
    pc.shadowBlur = blur;
    pc.opacity = globalAlpha;
    pc.drawMode = 2;
    pc.viewportW = static_cast<float>(extent.width);
    pc.viewportH = static_cast<float>(extent.height);
    pc.m00 = t.m00;
    pc.m01 = t.m01;
    pc.m02 = t.m02;
    pc.m10 = t.m10;
    pc.m11 = t.m11;
    pc.m12 = t.m12;
    pc.gradientVecX = pad;
    pc.gradientVecY = shadow.spread;
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PushConstants), &pc);
    vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
}
// ================================================================
// writeStencilMask / disableStencilTest — 已随 stencil 路径删除（0.2.10
// SDF 裁剪）：圆角覆盖 = 片元读 clip UBO（set 0，本渲染器 create 装配）
// ================================================================