#ifndef KWIK_RENDER_GL_GL_BACKEND_H
#define KWIK_RENDER_GL_GL_BACKEND_H
// ============================================================================
// module: kwik.render.gl_backend
// OpenGL / OpenGL ES 渲染后端（共享核心；Win32 WGL / Linux Wayland EGL / Linux X11 EGL）
// ============================================================================


#include "kwik/render/backend.h"
#include "kwik/render/command.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/render/video_stream.h"
#include "kwik/core/types.h"
#include "kwik/core/path.h"

#include "kwik/std_umbrella.h"

/**
 * @brief OpenGL / OpenGL ES 渲染后端
 *
 * 目标 profile 由构建期选项确定（两个 GL profile 互斥）：
 *  - BackendType::OpenGL   → Desktop GL 3.3 Core（Win32 WGL / Linux Wayland EGL / Linux X11 EGL）
 *  - BackendType::OpenGLES → GLES 3.0（Linux 嵌入式 Wayland EGL / DRM-GBM）
 *
 * 实现采用 GL 状态机 + 预生成 GLSL 330 / ESSL 300 着色器，复用现有 DisplayList
 * 命令语义与文本/图像资源通道；不支持的扩展能力（backdrop/G3D/流纹理）按降级处理。
 */
class GLBackend : public RenderBackend {
public:
    explicit GLBackend(BackendType type = BackendType::OpenGL);
    ~GLBackend() override;

    bool initialize(void *nativeHandle, bool enable3D = false, int width = 0, int height = 0) override;
    void shutdown() override;
    bool resize(int width, int height) override;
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
    RenderBackend::TextureUploadStatus imageTextureResult(std::uint32_t id) override;
    void fillTriangles(const FillTrianglesCmd &cmd, const AAVertex *vertices,
                       const SweepGrad *sweep = nullptr) override;
    void fillRing(const FillRingCmd &cmd) override;
    void drawMesh(const DrawMeshCmd &cmd, const Vertex3D *vertices) override;
    void backdropBlur(const BackdropBlurCmd &cmd) override;
    void pushClipRoundedRect(const Rect &rect, float radius, const Transform2D &t, const Rect &clipRect) override;
    void popState() override;

    void invalidateCaches() override {}
    void bindTextDomain(TextRenderPipeline *pipeline) override;
    void unbindTextDomain() override;

    BackendType getType() const override { return type_; }
    int getWidth() const override { return width_; }
    int getHeight() const override { return height_; }

private:
    struct Impl;
    Impl *impl_ = nullptr;
    BackendType type_ = BackendType::OpenGL;
    int width_ = 0;
    int height_ = 0;
};
#endif // KWIK_RENDER_GL_GL_BACKEND_H
