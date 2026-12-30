// ============================================================================
// 实现: kwik.render.backend — 构建期默认后端选择
// ============================================================================
module kwik.render.backend;

BackendType defaultBackendType() {
#if defined(KWIK_RENDER_VULKAN)
    return BackendType::Vulkan;
#elif defined(KWIK_RENDER_OPENGL)
    return BackendType::OpenGL;
#elif defined(KWIK_RENDER_GLES)
    return BackendType::OpenGLES;
#else
    return BackendType::Vulkan;
#endif
}
