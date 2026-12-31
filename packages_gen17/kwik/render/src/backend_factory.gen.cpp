// ============================================================================
// 实现: kwik.render.backend_factory
// 按构建期启用的后端条件创建；未编译后端返回 nullptr（不做隐式自动回退）
// ============================================================================
#include "kwik/render/backend_factory.h"

#include "kwik/render/backend.h"
#if defined(KWIK_RENDER_VULKAN)
#include "kwik/render/vulkan/vulkan_backend.h"
#endif
#if defined(KWIK_RENDER_OPENGL) || defined(KWIK_RENDER_GLES)
#include "kwik/render/gl/gl_backend.h"
#endif

#include "kwik/std_umbrella.h"

std::unique_ptr<RenderBackend> createBackend(BackendType type) {
    switch (type) {
#if defined(KWIK_RENDER_VULKAN)
    case BackendType::Vulkan:
        return std::make_unique<VulkanBackend>();
#endif
#if defined(KWIK_RENDER_OPENGL)
    case BackendType::OpenGL:
        return std::make_unique<GLBackend>(BackendType::OpenGL);
#endif
#if defined(KWIK_RENDER_GLES)
    case BackendType::OpenGLES:
        return std::make_unique<GLBackend>(BackendType::OpenGLES);
#endif
    default:
        return nullptr;    // 未启用的后端 / Software / Metal 占位
    }
}
