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
export module kwik.render.vulkan_backend;
import kwik.render.backend;
import kwik.render.command;
import kwik.render.vulkan.context;
import kwik.render.vulkan.rect_renderer;
import kwik.render.vulkan.glyph_renderer;
import kwik.render.vulkan.image_renderer;
import kwik.render.vulkan.clip_manager;
import kwik.render.text.pipeline;
import kwik.render.text.types;
import kwik.render.vulkan.triangle_renderer;
import kwik.core.path;
import kwik.render.vulkan.mesh_renderer;
import kwik.core.types;
import kwik.render.vulkan.backdrop_renderer;
import kwik.render.video_stream;    // VideoStream（流纹理接口参数）

import std;

/**
 * @brief Vulkan 渲染后端聚合层
 *
 * 组合 VulkanContext + 各 Renderer + ClipManager，实现 RenderBackend 接口。
 * 自身不含渲染逻辑，纯委托（含矩阵透传）。
 */
export class VulkanBackend : public RenderBackend {
public:
    VulkanBackend() = default;
    ~VulkanBackend() override;
    bool initialize(void *nativeHandle, bool enable3D = false, int width = 0, int height = 0) override;
    void shutdown() override;
    bool resize(int width, int height) override;
    void releaseSurface() override;
    bool rebindSurface(void *nativeHandle, int width, int height) override;
    bool beginFrame(const Rect &dirtyRectPhysical, const Rect &dirtyRectLogical, Rect &outDrawablePhysical,
                    Rect &outDrawableLogical) override;
    void endFrame() override;
    bool present() override;

    void clear(const Color &color) override;
    void fillRect(const Rect &rect, const Color &color, BlendMode mode, const Transform2D &t) override;
    void fillRoundedRect(const Rect &rect, float radius, const Color &color, const Gradient &gradient,
                         const Transform2D &t) override;
    void drawSegment(const DrawSegmentCmd &cmd) override;
    void strokeRoundedRect(const Rect &rect, float radius, const Color &color, float strokeWidth,
                           const Transform2D &t) override;
    void drawShadow(const Rect &rect, float radius, const Shadow &shadow, const Transform2D &t) override;
    void drawGlyph(const DrawGlyphCmd &cmd) override;
    void drawImage(const DrawImageCmd &cmd) override;
    std::uint32_t createImageTexture(const std::uint8_t *rgba, std::uint32_t width, std::uint32_t height) override;
    void destroyImageTexture(std::uint32_t id) override;
    std::uint32_t createStreamTexture(std::shared_ptr<VideoStream> stream) override;
    void touchStreamTexture(std::uint32_t id) override;
    RenderBackend::TextureUploadStatus imageTextureResult(std::uint32_t id) override;
    void pushClipRoundedRect(const Rect &rect, float radius, const Transform2D &t, const Rect &clipRect) override;
    void popState() override;
    BackendType getType() const override { return BackendType::Vulkan; }
    int getWidth() const override { return width_; }
    int getHeight() const override { return height_; }
    void fillTriangles(const FillTrianglesCmd &cmd, const AAVertex *vertices,
                       const SweepGrad *sweep = nullptr) override;
    void fillRing(const FillRingCmd &cmd) override;

    void drawMesh(const DrawMeshCmd &cmd, const Vertex3D *vertices) override;

    void backdropBlur(const BackdropBlurCmd &cmd) override;

    /** @brief 结构变化→弃跨帧缓存（RenderBackend::invalidateCaches，§四；
     *        当前无跨帧缓存，保留接点）。原 resetFrameCache 经 dynamic_cast 调用已收口为虚方法。 */
    void invalidateCaches() override {}

    /** @brief 绑定本窗口文本域 → GlyphRenderer 显式持有（仅本域队列消费/重入队） */
    void bindTextDomain(TextRenderPipeline *pipeline) override;
    /** @brief 解绑本窗口文本域（渲染线程停机/后端销毁前调用） */
    void unbindTextDomain() override;

private:
    /** @brief 帧首预处理（经 VulkanContext::setPrePassHook 注册）：资源通道 drain
     *         + 流纹理上传录制——主 render pass 开始之前的 transfer 窗口 */
    void prePassRecord(VkCommandBuffer cb);

    VulkanContext ctx_;
    RectRenderer rect_;
    GlyphRenderer glyph_;
    ImageRenderer image_;
    ClipManager clip_;
    std::optional<FrameToken> currentToken_;
    DeviceContext deviceCtx_;
    int width_ = 0;
    int height_ = 0;
    TriangleRenderer triangle_;
    MeshRenderer mesh_;
    BackdropRenderer backdrop_;

    enum class PushKind : std::uint8_t { Clip };    // 仅剩 Clip（transform/opacity 已烘烤）
    std::vector<PushKind> pushKinds_;

    std::uint32_t drawCalls_ = 0;    ///< 临时探针：本帧绘制调用计数
    std::uint64_t resourceFrame_ = 0;    ///< 资源通道帧号（drainResources 的 retire 帧距基准）
};