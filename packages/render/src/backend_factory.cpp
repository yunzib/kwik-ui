// ============================================================================
// 实现: kwik.render.backend_factory
// 按构建期启用的后端条件创建；未编译后端返回 nullptr（不做隐式自动回退）
// ============================================================================
module kwik.render.backend_factory;

import kwik.render.backend;
#if defined(KWIK_RENDER_VULKAN)
import kwik.render.vulkan_backend;
#endif
#if defined(KWIK_RENDER_OPENGL) || defined(KWIK_RENDER_GLES)
import kwik.render.gl_backend;
#endif

import std;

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
