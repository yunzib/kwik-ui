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
module kwik.render.vulkan_backend;
import kwik.render.vulkan.context;
import kwik.render.vulkan.rect_renderer;
import kwik.render.vulkan.glyph_renderer;
import kwik.render.vulkan.image_renderer;
import kwik.render.vulkan.clip_manager;
import kwik.render.command;
import kwik.core.types;
import kwik.render.text.types;
import kwik.render.text.pipeline;
import kwik.core.log;
import kwik.render.video_stream;    // VideoStream（createStreamTexture 转发）

import std;

VulkanBackend::~VulkanBackend() {
    if (ctx_.device() != VK_NULL_HANDLE) {
        VkResult idle = vkDeviceWaitIdle(ctx_.device());
        if (idle != VK_SUCCESS) Log::warn("VulkanBackend::~VulkanBackend: vkDeviceWaitIdle failed {}", static_cast<int>(idle));
    }
}

// ================================================================
// initialize — 初始化 Context + 子渲染器
// ================================================================
bool VulkanBackend::initialize(void *native, bool enable3D, int width, int height) {
    auto t0 = std::chrono::steady_clock::now();
    if (!ctx_.initialize(native, enable3D, width, height)) return false;
    Log::info("[startup] vk_context_init = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());

    // 初始化失败统一收场：先销毁渲染器（destroy 幂等，使用本对象 device 句柄），
    // 再关 context。顺序不可反——context 先关会使渲染器析构/销毁拿到悬空 device。
    auto failInit = [this]() -> bool {
        backdrop_.destroy();
        mesh_.destroy();
        triangle_.destroy();
        image_.destroy();
        glyph_.destroy();    // 内含文本域解绑（本域）
        rect_.destroy();
        ctx_.shutdown();
        return false;
    };

    deviceCtx_ = DeviceContext{
        .device = ctx_.device(),
        .physicalDevice = ctx_.physicalDevice(),
        .commandPool = ctx_.commandPool(),
        .queue = ctx_.graphicsQueue(),
        .getHostPointerProps = ctx_.hostPointerPropsFn(),       // 零拷贝能力（未启用为空 → memcpy 路径）
        .hostImportAlignment = ctx_.hostImportAlignment(),
    };
    auto t1 = std::chrono::steady_clock::now();

    // ── 2D 渲染器绑 activeRenderPass()（114 enable3D 静态声明：false 窗口
    //    为 plain 变体、无 depth 附件；true 为 depth 变体）──
    if (!rect_.create(ctx_.device(), ctx_.physicalDevice(), ctx_.pipelineCache(), ctx_.activeRenderPass(), ctx_.vertexBuffer(),
                      ctx_.indexBuffer())) {
        Log::error("RectRenderer init failed");
        return failInit();
    }
    if (!glyph_.create(ctx_.device(), ctx_.pipelineCache(), ctx_.physicalDevice(), ctx_.commandPool(), ctx_.graphicsQueue(),
                       ctx_.activeRenderPass(), ctx_.vertexBuffer(), ctx_.indexBuffer())) {
        Log::error("GlyphRenderer init failed");
        return failInit();
    }
    if (!image_.create(ctx_.device(), ctx_.pipelineCache(), ctx_.physicalDevice(), ctx_.activeRenderPass(), ctx_.vertexBuffer(),
                       ctx_.indexBuffer())) {
        Log::error("ImageRenderer init failed");
        return failInit();
    }
    if (!triangle_.create(ctx_.device(), ctx_.pipelineCache(), ctx_.physicalDevice(), ctx_.activeRenderPass(), ctx_.vertexBuffer(),
                          ctx_.indexBuffer())) {
        Log::error("TriangleRenderer init failed");
        return failInit();
    }
    // mesh 3D 恒绑 depth 变体 renderPass()；114 起仅 enable3D 窗口创建
    // （非 3D 窗口无 depth 帧缓冲，管线无处可用——不建省资源；drawMesh 侧
    // 二次守卫防误用）
    if (ctx_.depthEnabled() &&
        !mesh_.create(ctx_.device(), ctx_.pipelineCache(), ctx_.physicalDevice(), ctx_.renderPass(), ctx_.vertexBuffer(),
                      ctx_.indexBuffer(), image_.descSetLayout())) {
        Log::error("MeshRenderer init failed");
        return failInit();
    }
    if (!backdrop_.create(ctx_.device(), ctx_.pipelineCache(), ctx_.physicalDevice(), ctx_.activeRenderPass(),
                          ctx_.vertexBuffer(), ctx_.indexBuffer())) {
        Log::error("BackdropRenderer init failed");
        return failInit();
    }
    Log::info("[startup] pipeline_create = {} ms",
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t1).count());

    // 帧首预处理钩子：资源通道 drain + 流纹理上传（须在主 pass 之前录制）
    ctx_.setPrePassHook([this](VkCommandBuffer cb) { prePassRecord(cb); });
    return true;
}

void VulkanBackend::shutdown() {
    if (ctx_.device() == VK_NULL_HANDLE) return;    // 幂等：已关闭
    ctx_.setPrePassHook(nullptr);    // 先摘钩子：shutdown 后回调不允许再触碰设备
    VkResult idle = vkDeviceWaitIdle(ctx_.device());
    if (idle != VK_SUCCESS) Log::warn("VulkanBackend::shutdown: vkDeviceWaitIdle failed {}", static_cast<int>(idle));
    // 全部渲染器先于 context 销毁（destroy 幂等；漏掉的 triangle_/mesh_ 也是
    // 设备资源持有者，须在 device 关闭前显式释放）
    backdrop_.destroy();
    mesh_.destroy();
    triangle_.destroy();
    image_.destroy();
    glyph_.destroy();    // 内含文本域解绑（只清本窗口域绑定）
    rect_.destroy();
    ctx_.shutdown();
}

void VulkanBackend::bindTextDomain(TextRenderPipeline *pipeline) {
    glyph_.bindTextPipeline(pipeline);
}

void VulkanBackend::unbindTextDomain() {
    glyph_.bindTextPipeline(nullptr);
}

bool VulkanBackend::resize(int w, int h) {
    return ctx_.resize(w, h);
}

void VulkanBackend::releaseSurface() {
    ctx_.releaseSurface();
}

bool VulkanBackend::rebindSurface(void *nativeHandle, int width, int height) {
    return ctx_.rebindSurface(nativeHandle, width, height);
}

// ================================================================
// prePassRecord — 帧首预处理（VulkanContext 钩子回调：fence 已等待、
// 命令缓冲已开始、主 render pass 未开）
// ================================================================
void VulkanBackend::prePassRecord(VkCommandBuffer cb) {
    // 纹理资源通道消费：此刻 fence 等待刚完成——retire 回收的安全性前提成立
    // （在飞帧命令缓冲已结束），且本帧回放前新纹理已就绪（同帧入队同帧可用）
    image_.drainResources(deviceCtx_, ++resourceFrame_);
    // 流纹理上传：本帧被触碰且有新帧的流 → staging[帧槽] → 图像环下一槽
    // （transfer 命令只能录在 pass 外，故与 drain 同处帧首窗口）
    image_.recordStreamUploads(deviceCtx_, cb, ctx_.frameIndex(), resourceFrame_);
}

// ================================================================
// beginFrame — 获取 FrameToken + 设置裁剪初始状态
// ctx.beginFrame 内部已结转伤害账本并做全量兜底（首用/重建/65% 阈值），
// 可画域 U 双域经 FrameToken 回传：物理域 scissor（ctx 已设，此处对齐
// clip 可画域），逻辑域经出口交 render_thread 作回放剔除带——陈旧区 H_i
// 必须在剔除带内实际重放，只框不画等于没修（闪烁/残留根因）
// ================================================================
bool VulkanBackend::beginFrame(const Rect &dirtyRectPhysical, const Rect &dirtyRectLogical,
                               Rect &outDrawablePhysical, Rect &outDrawableLogical) {
    auto token = ctx_.beginFrame(dirtyRectPhysical, dirtyRectLogical);
    if (!token) return false;
    currentToken_ = std::move(token);

    // 可画域 U = FrameToken.drawable（物理像素，ctx 已取整/兜底；scissor 同值已设）
    const Rect &U = currentToken_->drawable;
    VkRect2D sc{{static_cast<std::int32_t>(U.x), static_cast<std::int32_t>(U.y)},
                {static_cast<std::uint32_t>(U.width), static_cast<std::uint32_t>(U.height)}};
    clip_.beginFrame(currentToken_->extent, sc);
    rect_.beginFrameSlot(ctx_.frameIndex());    // clip UBO 帧槽对齐 + 无裁剪哨兵（0.2.10 SDF 裁剪）
    // 以 ctx 帧槽分槽重置顶点写入（fence 等待周期与槽轮转同源，槽复用
    // 距 3 帧 = fence 距，CPU 重写不再与在飞帧 GPU 读竞争）
    const std::uint32_t frameSlot = ctx_.frameIndex();
    triangle_.resetOffset(frameSlot);
    mesh_.resetOffset(frameSlot);

    outDrawablePhysical = currentToken_->drawable;
    outDrawableLogical = currentToken_->drawableLogical;
    return true;
}

void VulkanBackend::endFrame() {
    // 帧末冲刷三角形合批区间（render pass 内最后提交，命令序不变）
    if (currentToken_) { triangle_.flushPending(currentToken_->commandBuffer); }
    drawCalls_ = 0;
    glyph_.uploadPendingGlyphs(deviceCtx_);
    ctx_.endFrame();
}

bool VulkanBackend::present() {
    bool ok = ctx_.present();
    currentToken_.reset();
    return ok;
}

// ================================================================
// 委托 — 全部通过 currentToken_ 获取 Vulkan 句柄，并透传矩阵
// ================================================================
void VulkanBackend::clear(const Color &c) {
    triangle_.flushPending(currentToken_->commandBuffer);
    rect_.clear(currentToken_->commandBuffer, currentToken_->extent, c);
}

void VulkanBackend::fillRect(const Rect &r, const Color &c, BlendMode mode, const Transform2D &t) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    if (mode == BlendMode::SrcCopy) {
        // 清除路径：r 已是物理坐标（clearRectArea 用 transformRect 烘焙），t 为单位矩阵，忽略。
        // 须与当前可画域求交再清：越出伤害带/裁剪栈的清除打进永不重画的区域
        // （G2D 挖空块常驻顶栏的机制环节）；负坐标 VkClearRect 按规范亦非法
        Rect area = clip_.intersectCurrent(r);
        if (area.width <= 0 || area.height <= 0) return;    // 空交集：无可清区域
        VkClearAttachment att{};
        att.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        att.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        att.colorAttachment = 0;
        VkClearRect cr{};
        cr.rect = {{static_cast<std::int32_t>(area.x), static_cast<std::int32_t>(area.y)},
                   {static_cast<std::uint32_t>(std::ceil(area.width)), static_cast<std::uint32_t>(std::ceil(area.height))}};
        cr.baseArrayLayer = 0;
        cr.layerCount = 1;
        vkCmdClearAttachments(currentToken_->commandBuffer, 1, &att, 1, &cr);
        return;
    }
    rect_.fillRect(currentToken_->commandBuffer, currentToken_->extent, r, c, t);
}

void VulkanBackend::fillRoundedRect(const Rect &r, float rad, const Color &c, const Gradient &gradient,
                                    const Transform2D &t) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    rect_.fillRoundedRect(currentToken_->commandBuffer, currentToken_->extent, r, rad, c, gradient, clip_.globalAlpha(),
                          t);
}

void VulkanBackend::drawSegment(const DrawSegmentCmd &cmd) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    rect_.drawSegment(currentToken_->commandBuffer, currentToken_->extent, cmd.ax, cmd.ay, cmd.bx, cmd.by, cmd.halfW,
                      cmd.color, clip_.globalAlpha(), cmd.t);
}

void VulkanBackend::strokeRoundedRect(const Rect &r, float rad, const Color &c, float sw, const Transform2D &t) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    rect_.strokeRoundedRect(currentToken_->commandBuffer, currentToken_->extent, r, rad, c, sw, clip_.globalAlpha(), t);
}

void VulkanBackend::drawShadow(const Rect &r, float rad, const Shadow &s, const Transform2D &t) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    rect_.drawShadow(currentToken_->commandBuffer, currentToken_->extent, r, rad, s, clip_.globalAlpha(), t);
}

void VulkanBackend::drawGlyph(const DrawGlyphCmd &cmd) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    // 0.2.10 SDF 裁剪：clip 为空 = 无圆角裁剪；非空 = 片元 SDF 覆盖（字形随 View 变换）
    const SdfClip *sdf = clip_.currentSdf();
    glyph_.drawGlyph(currentToken_->commandBuffer, currentToken_->extent, cmd, clip_.globalAlpha(), cmd.t, sdf);
}

void VulkanBackend::drawImage(const DrawImageCmd &cmd) {
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    const SdfClip *sdf = clip_.currentSdf();
    image_.drawImage(currentToken_->commandBuffer, currentToken_->extent, cmd, clip_.globalAlpha(), cmd.t, sdf);
}

std::uint32_t VulkanBackend::createImageTexture(const std::uint8_t *rgba, std::uint32_t w, std::uint32_t h) {
    return image_.enqueueTexture(rgba, w, h);    // 通道入队，渲染线程帧首上传
}

// 流纹理：通道入队（id 同步返回），渲染线程帧首注册并按流共享 GPU 资源
std::uint32_t VulkanBackend::createStreamTexture(std::shared_ptr<VideoStream> stream) {
    return image_.enqueueStream(std::move(stream));
}

// 本帧将绘制该流纹理：入队触碰标记，帧首据此决定是否上传新帧
void VulkanBackend::touchStreamTexture(std::uint32_t id) {
    image_.enqueueTouch(id);
}

// 17 号：异步上传回执查询（UI 线程轮询；查询即摘除该 id 回执，0=在途 1=落地 2=失败）
RenderBackend::TextureUploadStatus VulkanBackend::imageTextureResult(std::uint32_t id) {
    switch (image_.queryUploadResult(id)) {
    case 1: return RenderBackend::TextureUploadStatus::Landed;
    case 2: return RenderBackend::TextureUploadStatus::Failed;
    default: return RenderBackend::TextureUploadStatus::Pending;
    }
}

void VulkanBackend::destroyImageTexture(std::uint32_t id) {
    image_.enqueueDestroy(id);    // 通道入队，渲染线程延迟释放（不阻塞 UI 线程）
}

void VulkanBackend::pushClipRoundedRect(const Rect &r, float rad, const Transform2D &t, const Rect &clipRect) {
    triangle_.flushPending(currentToken_->commandBuffer);
    // ── 0.2.10 SDF 裁剪：level-0 圆角裁剪烘焙物理屏幕空间圆角盒（轴对齐近似；
    //    旋转矩阵退化为 AABB 圆角盒，与嵌套裁剪同级降级），写入 clip UBO 并
    //    交 clip_ 持有；嵌套裁剪（level>0）沿用现行语义 = 纯 scissor 交集，
    //    SDF 保持 level-0 值不变。stencil 掩码写入/状态切换随路径删除。
    SdfClip sdf{0.0f, 0.0f, -1.0f, -1.0f, 0.0f};    // 哨兵：无裁剪
    if (clip_.level() == 0) {
        const float scale = std::sqrt(std::abs(t.m00 * t.m11 - t.m01 * t.m10));    // |det|^0.5（等比缩放）
        sdf.cx = t.m00 * (r.x + r.width * 0.5f) + t.m01 * (r.y + r.height * 0.5f) + t.m02;
        sdf.cy = t.m10 * (r.x + r.width * 0.5f) + t.m11 * (r.y + r.height * 0.5f) + t.m12;
        sdf.halfW = std::max(r.width * 0.5f * scale, 0.5f);
        sdf.halfH = std::max(r.height * 0.5f * scale, 0.5f);
        sdf.radius = std::min(rad * scale, std::min(sdf.halfW, sdf.halfH));
        rect_.updateClipSdf(ctx_.frameIndex(), sdf);
    }
    clip_.pushClipRoundedRect(currentToken_->commandBuffer, clipRect, rad, sdf);    // ← scissor 用物理 AABB
    pushKinds_.push_back(PushKind::Clip);
}

void VulkanBackend::popState() {
    // 裁剪域变化也是动态态边界：clip 域内录制的 pending 三角形必须先按旧
    // scissor 提交，否则冲刷时拿到恢复后的 scissor 逃逸裁剪
    triangle_.flushPending(currentToken_->commandBuffer);
    if (pushKinds_.empty()) return;
    PushKind kind = pushKinds_.back();
    pushKinds_.pop_back();
    if (kind == PushKind::Clip) {
        if (currentToken_) {
            clip_.resetClip(currentToken_->commandBuffer);
            // save/restore（Graphics::restore 批量 PopClip）与逐 pop 对称：同步
            // clip UBO 至恢复后的 SDF（回到 level 0 = 无裁剪哨兵）
            if (const SdfClip *sdf = clip_.currentSdf()) { rect_.updateClipSdf(ctx_.frameIndex(), *sdf); }
            else { rect_.updateClipSdf(ctx_.frameIndex(), SdfClip{0.0f, 0.0f, -1.0f, -1.0f, 0.0f}); }
        }
    }
}

void VulkanBackend::fillTriangles(const FillTrianglesCmd &cmd, const AAVertex *vertices, const SweepGrad *sweep) {
    drawCalls_++;
    triangle_.drawTriangles(currentToken_->commandBuffer, currentToken_->extent, vertices, cmd.vertexCount, cmd.color,
                            clip_.globalAlpha(), cmd.t, sweep);
}

void VulkanBackend::fillRing(const FillRingCmd &cmd) {
    drawCalls_++;
    triangle_.drawRing(currentToken_->commandBuffer, currentToken_->extent, cmd, clip_.globalAlpha());
}

// ================================================================
// drawMesh — 3D 网格（需 enable3D 窗口；否则静默跳过并告警一次）
// ================================================================
void VulkanBackend::drawMesh(const DrawMeshCmd &cmd, const Vertex3D *vertices) {
    // 114：非 3D 窗口无 depth 附件/帧缓冲，mesh 管线未创建——静默跳过并
    // 告警一次（声明契约违约属应用配置错误，drawMesh 不该崩溃整个渲染线程）
    if (!ctx_.depthEnabled()) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            Log::warn("drawMesh: 本窗口未启用 3D（KwikRuntime::Config.enable3D=false），mesh 绘制已跳过");
        }
        return;
    }
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    // mesh 视口定位几何；scissor 收口 = viewport ∩ 当前可画域（裁剪栈/伤害带）
    // ——元素滚出滚动视口即空剪不画（原恒全屏，docsite 滚动后 3D 盖到顶栏）
    VkRect2D sc = clip_.toScissor(clip_.intersectCurrent(cmd.viewport));
    // 材质贴图：textureId → 纹理注册表 descSet（未落地/流纹理查不到 → 纯色回退）
    VkDescriptorSet texSet =
        (cmd.textureId != 0) ? image_.textureDescSet(cmd.textureId) : VK_NULL_HANDLE;
    mesh_.drawMesh(currentToken_->commandBuffer, cmd.viewport, sc, vertices, cmd.vertexCount,
                   cmd.mvp, cmd.color, cmd.lightDir, texSet);
    // mesh 改了 viewport/scissor 动态态——按回放流当前裁剪态恢复（原硬编码
    // 回全屏，紧随其后的 SrcCopy 清屏/2D 绘制会逃逸裁剪栈）
    clip_.reapplyState(currentToken_->commandBuffer);
}


// ================================================================
// backdropBlur — 液态玻璃 effect 的 Vulkan 实现（语义契约见 RenderBackend）。
// 手段：中断主 pass（canvas → TRANSFER_SRC）→ 捕获/离屏模糊 → 恢复主 pass
// （LOAD_OP_LOAD 保留画布+模板）→ 合成。软件/GL 后端可用各自手段等价实现，
// 上层只见语义命令（§四 收口）。
// ================================================================
void VulkanBackend::backdropBlur(const BackdropBlurCmd &cmd) {
    if (!currentToken_) return;
    triangle_.flushPending(currentToken_->commandBuffer);
    drawCalls_++;
    // 捕获盒 ∩ scissor ∩ 画布，取整对齐：blit 子区域与画布同构映射，
    // 离屏/出界元素不错位（composite UV = 世界坐标/视口，与 cap 解耦）。
    Rect cap = cmd.captureBox;
    if (auto sc = clip_.currentScissor()) cap = cap.intersection(*sc);
    cap = cap.intersection(
        Rect{0, 0, static_cast<float>(currentToken_->extent.width), static_cast<float>(currentToken_->extent.height)});
    cap = Rect{std::round(cap.x), std::round(cap.y), std::round(cap.width), std::round(cap.height)};
    if (cap.isEmpty()) return;
    // ① 中断主 pass（当前 SC 图 → TRANSFER_SRC，endRenderPass 内补 PRESENT→TRANSFER barrier）
    ctx_.endRenderPass();
    // ② 捕获 + 离屏模糊（capture→pingA→pingB）；捕获源=当前 SC 图（直渲
    // swapchain 无持久画布；中断段已 TRANSFER_SRC 合法化）。σ 换算到屏幕 px 并封顶。
    // 按 ctx 帧槽选择独立离屏目标，避免与其它在飞帧共用单缓冲产生跨帧 WAR。
    float sigma = std::clamp(cmd.radius * cmd.scale, 0.0f, 64.0f);
    const std::uint32_t frameSlot = ctx_.frameIndex();
    bool ok = backdrop_.draw(currentToken_->commandBuffer, currentToken_->extent, ctx_.currentRenderImage(),
                             currentToken_->extent.width, currentToken_->extent.height, ctx_.physicalDevice(),
                             cap, sigma, frameSlot);
    // ③ 恢复主 pass（LOAD_OP_LOAD 保留画布 + 深度跨中断保留）+ 复位裁剪动态状态
    ctx_.beginMainRenderPass();
    clip_.reapplyState(currentToken_->commandBuffer);
    // ④ 合成（元素框 + 圆角 + 可选折射/高光；0.2.10 SDF 裁剪 = 片元覆盖，
    //    与其它绘制同一机制）
    //    合成整块写元素矩形——伤害带若只盖住一部分，带外子级被剔除不重画
    //    （合成覆盖子内容）且带内外捕获时点不同（接缝）。带完整性由
    //    RenderThread 的 expandDamageForBackdrop 保证：带相交玻璃必扩到整块。
    if (ok)
        backdrop_.composite(currentToken_->commandBuffer, currentToken_->extent, cmd, clip_.currentSdf(), frameSlot);
    // ⑤ 复位裁剪动态状态（合成自带视口/剪改过动态态；0.2.10 起无模板态）
    clip_.reapplyState(currentToken_->commandBuffer);
}