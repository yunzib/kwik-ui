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
export module kwik.render.vulkan.glyph_renderer;
import std;
import kwik.core.types;
import kwik.render.command;
import kwik.render.vulkan.context;
import kwik.render.vulkan.clip_manager;    // SdfClip（0.2.10 SDF 裁剪）
import kwik.render.text.types;
import kwik.render.text.pipeline;


export class GlyphRenderer {
public:
    GlyphRenderer() = default;
    ~GlyphRenderer();
    bool create(VkDevice device, VkPipelineCache cache, VkPhysicalDevice physDevice,
            VkRenderPass renderPass,
            VkBuffer vertexBuffer, VkBuffer indexBuffer);
    void destroy();

    /** @brief 显式绑定所属窗口文本域（渲染线程初始化/销毁时经 VulkanBackend
     *         转发；上传队列消费/重入队/回执只走绑定域，不依赖当前线程作用域） */
    void bindTextPipeline(TextRenderPipeline *pipeline) { textPipeline_ = pipeline; }
    TextRenderPipeline *textPipeline() const { return textPipeline_; }

    void uploadPendingGlyphs(const DeviceContext &dc);
    /** @brief 单字形绘制（0.2.10 SDF 裁剪：clip 为空 = 无圆角裁剪；非空时片元
     *  按物理屏幕空间圆角盒 SDF 乘覆盖系数，取代旧 stencil 裁剪变体） */
    void drawGlyph(VkCommandBuffer cb, VkExtent2D extent, const DrawGlyphCmd &cmd, float globalAlpha,
                   const Transform2D &t, const SdfClip *clip = nullptr);

private:
    /** @brief 延迟创建 glyph 图集 + 采样器 + 描述符集（首次有字形绘制/上传时才分配
     *  4MB 512²×16 R8 图集；纯 View 等无文本场景零占用） */
    bool ensureAtlas();
    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physDevice_ = VK_NULL_HANDLE;
    VkBuffer vertexBuffer_ = VK_NULL_HANDLE;
    VkBuffer indexBuffer_ = VK_NULL_HANDLE;
    VkPipeline glyphPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout glyphPipelineLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout glyphDescSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool glyphDescPool_ = VK_NULL_HANDLE;
    VkDescriptorSet glyphDescSet_ = VK_NULL_HANDLE;
    VkImage glyphAtlasImage_ = VK_NULL_HANDLE;
    VkDeviceMemory glyphAtlasMemory_ = VK_NULL_HANDLE;
    VkImageView glyphAtlasView_ = VK_NULL_HANDLE;
    VkSampler glyphAtlasSampler_ = VK_NULL_HANDLE;
    VkImageLayout atlasLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;  // ← NEW: 跟踪图集 layout
    TextRenderPipeline *textPipeline_ = nullptr;    // 所属窗口文本域（显式绑定）
};