// ============================================================================
// 实现: kwik.render.backend_factory
// ============================================================================
#include "kwik/render/backend_factory.h"

#include "kwik/render/backend.h"
#include "kwik/render/vulkan/vulkan_backend.h"

#include "kwik/std_umbrella.h"

std::unique_ptr<RenderBackend> createBackend(BackendType type) {
    switch (type) {
    case BackendType::Vulkan:
        return std::make_unique<VulkanBackend>();
    default:
        return nullptr;    // Software/OpenGL/Metal：随 §十四 多呈现目标落地
    }
}
