/**
 * @file vulkan_triangle_renderer.cpp
 * @brief 三角形网格渲染器实现
 */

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
#include <vulkan/vulkan.h>
#include "triangle_shaders.h"
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

module kwik.render.vulkan.triangle_renderer;

import kwik.render.vulkan.context;
import kwik.render.vulkan.pipeline_factory;    // 管线工厂（§四）
import kwik.core.types;
import kwik.core.path;
import kwik.render.command;
import kwik.core.log;

import std;

namespace {
// PushConstants 已迁入 TriangleRenderer 类内（合批需持有 pending 快照成员）；
// 布局校验在 drawTriangles 内 static_assert

/**
 * @brief GPU 顶点布局（与 triangle.slang 对齐）
 * 位置 float2 + 重心坐标 float2 (w=1-u-v) + 对边标志 float3
 */
struct GpuVertex {
    float x, y;          // 位置
    float bu, bv;        // 重心坐标 (w = 1 - bu - bv)
    float h0, h1, h2;    // 三条边的高（flat，三个顶点相同）
    float em;            // 三角形 edgeMask（flat，三个顶点相同）
};
}    // anonymous namespace

TriangleRenderer::~TriangleRenderer() {
    destroy();
}

void TriangleRenderer::destroy() {
    if (pipeline_ != VK_NULL_HANDLE) { vkDestroyPipeline(device_, pipeline_, nullptr); }
    if (pipelineLayout_ != VK_NULL_HANDLE) { vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr); }
    pipeline_ = VK_NULL_HANDLE;
    pipelineLayout_ = VK_NULL_HANDLE;

    VkBuffer oldVB = stagingBuffer_;
    VkDeviceMemory oldMem = stagingMemory_;
    void *oldMap = mappedData_;
    stagingBuffer_ = VK_NULL_HANDLE;
    stagingMemory_ = VK_NULL_HANDLE;
    mappedData_ = nullptr;
    if (oldMap) vkUnmapMemory(device_, oldMem);
    if (oldMem) vkFreeMemory(device_, oldMem, nullptr);
    if (oldVB) vkDestroyBuffer(device_, oldVB, nullptr);
    // 清理延迟销毁队列（防泄漏；shutdown 前已 waitIdle，无在飞引用）
    for (auto &entry : pendingStaging_) {
        if (std::get<1>(entry) != VK_NULL_HANDLE) vkFreeMemory(device_, std::get<1>(entry), nullptr);
        if (std::get<0>(entry) != VK_NULL_HANDLE) vkDestroyBuffer(device_, std::get<0>(entry), nullptr);
    }
    pendingStaging_.clear();
}

bool TriangleRenderer::create(VkDevice device, VkPipelineCache cache, VkPhysicalDevice physDevice, VkRenderPass renderPass, VkBuffer vertexBuffer,
                VkBuffer indexBuffer) {
    device_ = device;
    physDevice_ = physDevice;
    vertexBuffer_ = vertexBuffer;
    indexBuffer_ = indexBuffer;

    // ── 管线经工厂创建（清单 §四）。手写版：DS 全关、2 动态态（viewport/scissor），
    //    SrcOver 混合，纯 push constant 无描述符——逐值迁移，像素不变。
    //    （0.2.10 SDF 裁剪：全框架 stencil 消亡，stencil 动态态防失效声明一并删除）
    static const VkVertexInputBindingDescription vtxBind{0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    static const VkVertexInputAttributeDescription vtxAttrs[4] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},                     // 位置
        {1, 0, VK_FORMAT_R32G32_SFLOAT, 2 * sizeof(float)},     // 重心坐标 (u,v)
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 4 * sizeof(float)},  // 三条边的高 h0/h1/h2
        {3, 0, VK_FORMAT_R32_SFLOAT, 7 * sizeof(float)},        // edgeMask
    };
    PipeDesc pd;
    pd.vertSpv = kwik::shader::kTriangleVert;  pd.vertSize = kwik::shader::kTriangleVertSize;
    pd.fragSpv = kwik::shader::kTriangleFrag;  pd.fragSize = kwik::shader::kTriangleFragSize;
    pd.bindings = {&vtxBind, 1};
    pd.attrs = {vtxAttrs, 4};
    pd.pushSize = sizeof(PushConstants);
    pd.blend = PipeDesc::Blend::SrcOver;
    pd.depthStencil = PipeDesc::DS::Off;
    pd.renderPass = renderPass;

    auto b = makePipeline(device_, cache, pd);
    if (b.pipeline == VK_NULL_HANDLE) return false;
    pipeline_ = b.pipeline;
    pipelineLayout_ = b.layout;

    // staging 延迟到首次 drawTriangles/drawRing 时再分配（ensureStaging）：
    // 纯 View 等无三角形/圆环场景不再在启动时预分配并映射 1MB 缓冲。
    bufferCapacity_ = 0;
    return true;
}

bool TriangleRenderer::ensureStaging() {
    if (stagingBuffer_ != VK_NULL_HANDLE && mappedData_ != nullptr) return true;
    if (device_ == VK_NULL_HANDLE || physDevice_ == VK_NULL_HANDLE) return false;
    const std::size_t newCap = kDefaultCapacity;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void *map = nullptr;
    if (!VulkanContext::createBuffer(device_, physDevice_, newCap, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                     buf, mem)) {
        Log::error("[triangle] lazy staging 创建缓冲失败 ({})", newCap);
        return false;
    }
    if (vkMapMemory(device_, mem, 0, newCap, 0, &map) != VK_SUCCESS) {
        vkFreeMemory(device_, mem, nullptr);
        vkDestroyBuffer(device_, buf, nullptr);
        Log::error("[triangle] lazy staging 映射内存失败 ({})", newCap);
        return false;
    }
    stagingBuffer_ = buf;
    stagingMemory_ = mem;
    mappedData_ = map;
    bufferCapacity_ = newCap;
    curSlotBase_ = slotBase(curSlot_);
    writeOffset_ = curSlotBase_;
    return true;
}

/**
 * @brief 绘制三角形列表
 *
 * 顶点数据通过 memcpy 一次性写入 host-visible staging buffer，
 * 避免在 render pass 内使用 vkCmdUpdateBuffer。
 *
 * @param vertices    Arena 顶点区的连续 float2 指针
 * @param vertexCount 顶点总数（= 三角形数 × 3，必须 ≥ 3 且为 3 的倍数）
 * @param sweep       非空时启用 Sweep 扫描渐变（push constant 传圆心/角度/终点色）；
 *                    null 时 gradMode=0，走纯色路径，与旧版完全一致
 */
void TriangleRenderer::drawTriangles(VkCommandBuffer cmd, VkExtent2D extent,
                                     const AAVertex *vertices, std::uint32_t vertexCount,
                                     const Color &color, float alpha, const Transform2D &t,
                                     const SweepGrad *sweep) {
    static_assert(sizeof(PushConstants) == 128, "PushConstants size mismatch");
    // 顶点校验：至少 1 个三角形，且数量为 3 的倍数
    if (!vertices || vertexCount < 3 || (vertexCount % 3) != 0) return;
    if (!ensureStaging()) {
        Log::warn("[triangle] staging 初始化失败，丢弃命令");
        return;
    }

    // ── Push constants：颜色 + 视口 + 透明度 + 矩阵 + Sweep 渐变 ──
    // memset 清零保证 pad 字节确定 → 合批等价比较可用 memcmp
    PushConstants pc{};
    pc.r = color.r / 255.0f;
    pc.g = color.g / 255.0f;
    pc.b = color.b / 255.0f;
    pc.a = color.a / 255.0f;
    pc.viewportW = static_cast<float>(extent.width);
    pc.viewportH = static_cast<float>(extent.height);
    pc.opacity = alpha;
    pc.m00 = t.m00; pc.m01 = t.m01; pc.m02 = t.m02;
    pc.m10 = t.m10; pc.m11 = t.m11; pc.m12 = t.m12;
    // ── Sweep 渐变参数（sweep==nullptr 时 gradMode=0 → 纯色路径，现有调用零影响）──
    pc.gradMode = (sweep != nullptr) ? 1.0f : 0.0f;
    pc.gradCx = sweep ? sweep->cx : 0.0f;
    pc.gradCy = sweep ? sweep->cy : 0.0f;
    pc.gradA0 = sweep ? sweep->a0 : 0.0f;
    pc.gradA1 = sweep ? sweep->a1 : 0.0f;
    pc.gc1r = sweep ? sweep->color1.r / 255.0f : 0.0f;
    pc.gc1g = sweep ? sweep->color1.g / 255.0f : 0.0f;
    pc.gc1b = sweep ? sweep->color1.b / 255.0f : 0.0f;
    pc.gc1a = sweep ? sweep->color1.a / 255.0f : 0.0f;

    // ── 合批判定：pending 存续且 push constants 逐字节相同 → 延长区间，
    //    否则先冲刷旧区间再开启新区间（绘制次序与逐命令绘制完全一致）──
    const bool merge = hasPending_ && pcEqual(pendingPc_, pc);
    if (!merge) flushPending(cmd);

    VkDeviceSize dataSize = vertexCount * sizeof(GpuVertex);
    // 检测本帧槽剩余空间是否足够；不足时动态扩容重建（2× 递增），不再静默丢弃
    if (writeOffset_ + dataSize > curSlotBase_ + slotCapacity()) {
        if (!growStagingBuffer(dataSize)) {
            Log::warn("[triangle] staging 不足且扩容失败，丢弃命令 (需 {}B)", dataSize);
            return;
        }
    }

     // ── 逐顶点展开：位置 + 重心坐标 + 三条边高 + edgeMask ──
    GpuVertex *dst = reinterpret_cast<GpuVertex *>(static_cast<char *>(mappedData_) + writeOffset_);
    for (std::uint32_t i = 0; i < vertexCount; ++i) {
        dst[i].x = vertices[i].pos.x;
        dst[i].y = vertices[i].pos.y;
        std::uint32_t k = i % 3;
        dst[i].bu = (k == 0) ? 1.0f : 0.0f;
        dst[i].bv = (k == 1) ? 1.0f : 0.0f;
        dst[i].h0 = vertices[i].h0;
        dst[i].h1 = vertices[i].h1;
        dst[i].h2 = vertices[i].h2;
        dst[i].em = vertices[i].edgeMask;    // 三个顶点相同，插值不变
    }

    if (merge) {
        pendingCount_ += vertexCount;    // 顶点物理连续（staging 顺序写入）→ 仅延长
    } else {
        pendingPc_ = pc;
        pendingExtent_ = extent;
        pendingOffset_ = writeOffset_;
        pendingCount_ = vertexCount;
        hasPending_ = true;
    }
    writeOffset_ += dataSize;
}

// ── flushPending — 冲刷未提交合批区间（backend 于非三角形绘制前/帧末调用）──
// bind/pushConstants/viewport 一次成型 + 单次 vkCmdDraw 覆盖整个区间，
// 命令序仍与录制序一致（区间内顶点物理连续），混合结果与逐命令绘制相同。
void TriangleRenderer::flushPending(VkCommandBuffer cmd) {
    if (!hasPending_) return;
    hasPending_ = false;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdPushConstants(cmd, pipelineLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(PushConstants), &pendingPc_);

    // ── 视口（Y 翻转：NDC Y↑ → 屏幕 Y↓）──
    VkViewport vp{0.0f, 0.0f,
                  static_cast<float>(pendingExtent_.width),
                  static_cast<float>(pendingExtent_.height),
                  0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkDeviceSize offset = pendingOffset_;
    vkCmdBindVertexBuffers(cmd, 0, 1, &stagingBuffer_, &offset);
    vkCmdDraw(cmd, pendingCount_, 1, 0, 0);
}

/**
 * @brief 绘制 SDF 圆环（UberSDF 同款）
 *
 * 每环仅生成 6 顶点 2 三角形（覆盖整圆包围盒 + AA 外扩），
 * 环带/端帽/渐变/角度裁剪全部由 fragment SDF 完成 →
 * 消除折线描边 miter join 的退化三角形（近共线时 h≈0.001px → 半透明花色接缝）。
 * 顶点 ATTR1（bary 槽）复用为本地坐标，fragment 用插值结果计算 SDF。
 */
void TriangleRenderer::drawRing(VkCommandBuffer cmd, VkExtent2D extent, const FillRingCmd &ring, float alpha) {
    if (!ensureStaging()) {
        Log::warn("[triangle] ring staging 初始化失败，丢弃");
        return;
    }
    flushPending(cmd);    // ring 走 gradMode=2 分支，先冲刷三角形合批区间
    // ── 覆盖整圆包围盒的 quad（外扩 pad 覆盖 AA 过渡带）──
    float R = ring.midR + ring.halfW + ring.pad;
    float x0 = ring.cx - R, y0 = ring.cy - R;
    float x1 = ring.cx + R, y1 = ring.cy + R;

    GpuVertex v[6] = {
        {x0, y0, x0, y0, 0.f, 0.f, 0.f, 0.f},
        {x1, y0, x1, y0, 0.f, 0.f, 0.f, 0.f},
        {x1, y1, x1, y1, 0.f, 0.f, 0.f, 0.f},
        {x0, y0, x0, y0, 0.f, 0.f, 0.f, 0.f},
        {x1, y1, x1, y1, 0.f, 0.f, 0.f, 0.f},
        {x0, y1, x0, y1, 0.f, 0.f, 0.f, 0.f},
    };
    VkDeviceSize dataSize = sizeof(v);
    // 与 drawTriangles 一致：本帧槽不足时动态扩容，不再静默丢弃
    if (writeOffset_ + dataSize > curSlotBase_ + slotCapacity()) {
        if (!growStagingBuffer(dataSize)) {
            Log::warn("[triangle] ring 命令 staging 不足且扩容失败，丢弃");
            return;
        }
    }
    memcpy(static_cast<char *>(mappedData_) + writeOffset_, v, dataSize);

    // ── Push constants：gradMode=2 走 SDF 圆环分支 ──
    PushConstants pc;
    pc.r = ring.color0.r / 255.0f;
    pc.g = ring.color0.g / 255.0f;
    pc.b = ring.color0.b / 255.0f;
    pc.a = ring.color0.a / 255.0f;
    pc.viewportW = static_cast<float>(extent.width);
    pc.viewportH = static_cast<float>(extent.height);
    pc.opacity = alpha;
    pc._pad0 = 0.0f;
    pc._pad1 = 0.0f;
    pc.m00 = ring.t.m00; pc.m01 = ring.t.m01; pc.m02 = ring.t.m02;
    pc.m10 = ring.t.m10; pc.m11 = ring.t.m11; pc.m12 = ring.t.m12;
    pc.gradMode = 2.0f;
    pc.gradCx = ring.cx; pc.gradCy = ring.cy;
    pc.gradA0 = ring.a0; pc.gradA1 = ring.a1;
    pc.gc1r = ring.color1.r / 255.0f;
    pc.gc1g = ring.color1.g / 255.0f;
    pc.gc1b = ring.color1.b / 255.0f;
    pc.gc1a = ring.color1.a / 255.0f;
    pc.ringMidR = ring.midR;
    pc.ringHalfW = ring.halfW;
    pc.ringCapMode = ring.roundCap ? 0.0f : 1.0f;
    pc._pad3 = 0.0f; pc._pad4 = 0.0f; pc._pad5 = 0.0f; pc._pad6 = 0.0f; pc._pad7 = 0.0f;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdPushConstants(cmd, pipelineLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(PushConstants), &pc);

    VkViewport vp{0.0f, 0.0f, static_cast<float>(extent.width),
                  static_cast<float>(extent.height), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkDeviceSize offset = writeOffset_;
    vkCmdBindVertexBuffers(cmd, 0, 1, &stagingBuffer_, &offset);
    vkCmdDraw(cmd, 6, 1, 0, 0);

    writeOffset_ += dataSize;
}

bool TriangleRenderer::growStagingBuffer(VkDeviceSize required) {
    // 需求按"本帧槽内用量"计：扩容后的单槽容量必须覆盖已写 + 本次需求，
    // 总容量 = 槽需求 × 分槽数（否则新槽容量不足会连续扩容）
    std::size_t usedInSlot = writeOffset_ - curSlotBase_;
    std::size_t slotNeed = usedInSlot + static_cast<std::size_t>(required);
    std::size_t newCap = std::max(bufferCapacity_ * 2, slotNeed * kFrameSlots);
    VkBuffer newBuf = VK_NULL_HANDLE;
    VkDeviceMemory newMem = VK_NULL_HANDLE;
    void *newMap = nullptr;
    // 重建 host-visible 顶点缓冲（与原创建路径一致）
    if (!VulkanContext::createBuffer(device_, physDevice_, newCap, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                     newBuf, newMem)) {
        Log::error("[triangle] staging 扩容创建缓冲失败 ({})", newCap);
        return false;
    }
    if (vkMapMemory(device_, newMem, 0, newCap, 0, &newMap) != VK_SUCCESS) {
        vkFreeMemory(device_, newMem, nullptr);
        vkDestroyBuffer(device_, newBuf, nullptr);
        Log::error("[triangle] staging 扩容映射内存失败 ({})", newCap);
        return false;
    }
    // 保留本帧槽内已写入数据（迁移到新容量同名槽位），槽内偏移保持不变
    std::size_t newBase = slotBase(curSlot_);
    if (usedInSlot > 0 && mappedData_)
        memcpy(static_cast<char *>(newMap) + newBase, static_cast<char *>(mappedData_) + curSlotBase_, usedInSlot);
    // 旧缓冲入延迟销毁队列（倒计时 kFrameSlots 帧）：在飞近 2 帧的命令缓冲
    // 仍引用它，帧首 fence 只等 3 帧前提交——须等引用者全部执行完
    if (stagingBuffer_ != VK_NULL_HANDLE) pendingStaging_.emplace_back(stagingBuffer_, stagingMemory_, kFrameSlots);
    if (mappedData_) vkUnmapMemory(device_, stagingMemory_);
    stagingBuffer_ = newBuf;
    stagingMemory_ = newMem;
    mappedData_ = newMap;
    bufferCapacity_ = newCap;
    curSlotBase_ = newBase;
    writeOffset_ = newBase + usedInSlot;
    Log::warn("[triangle] staging 动态扩容 → {}B (槽需 {}B)", newCap, slotNeed);
    return true;
}

void TriangleRenderer::flushPendingDestroy() {
    // 倒计时归零 = 扩容后第 3 帧首：引用旧缓冲的在飞帧此刻必然已被
    // 对应 fence 等待覆盖（帧 M 首等待覆盖 M-3 提交），销毁安全
    for (std::size_t i = 0; i < pendingStaging_.size();) {
        if (--std::get<2>(pendingStaging_[i]) == 0) {
            if (std::get<1>(pendingStaging_[i]) != VK_NULL_HANDLE)
                vkFreeMemory(device_, std::get<1>(pendingStaging_[i]), nullptr);
            if (std::get<0>(pendingStaging_[i]) != VK_NULL_HANDLE)
                vkDestroyBuffer(device_, std::get<0>(pendingStaging_[i]), nullptr);
            pendingStaging_.erase(pendingStaging_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

