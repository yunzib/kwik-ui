# packages/render/CMakeLists.txt — kwik_render（渲染：Graphics 2D + 文本管线 + Vulkan 后端）
#
# 后端选项：KWIK_RENDER_VULKAN（默认 ON）/ KWIK_RENDER_SOFTWARE；
# Vulkan 条件段内是 backend_factory + vulkan/* 渲染器族。Slang 着色器编译
# 在 shaders.cmake（本目录，被末尾 include——路径全部为绝对 PROJECT_SOURCE_DIR/
# BINARY_DIR，位置无关）。

# ── 渲染后端选项 ─────────────────────────────────────────────
option(KWIK_RENDER_VULKAN "Enable Vulkan rendering backend" ON)
option(KWIK_RENDER_SOFTWARE "Enable software rendering backend" OFF)

# ── 动态构建模块文件列表 ─────────────────────────────────────
set(RENDER_PUBLIC_MODULES
    graphics.cppm
    backend.cppm
    command.cppm
    render_thread.cppm
    command_queue.cppm
    command_buffer.cppm
    texture_manager.cppm
    video_stream.cppm
    text/text_types.cppm
    text/text_face.cppm
    text/text_shaper.cppm
    text/text_font_manager.cppm
    text/text_layout.cppm
    text/text_cache.cppm
    text/text_render_pipeline.cppm
)
set(RENDER_PRIVATE_SOURCES
    src/graphics.cpp
    src/render_thread.cpp
    src/command_queue.cpp
    src/command_buffer.cpp
    src/video_stream.cpp
    src/text/text_face_ft.cpp
    src/text/text_shaper.cpp
    src/text/text_font_manager.cpp
    src/text/text_layout.cpp
    src/text/text_cache.cpp
    src/text/text_render_pipeline.cpp
)

set(RENDER_COMPILE_DEFINITIONS
    KWIK_RENDER_MODULE
)

# ── 条件添加 Vulkan 后端 ─────────────────────────────────────
if(KWIK_RENDER_VULKAN)
    list(APPEND RENDER_PUBLIC_MODULES
        backend_factory.cppm
        vulkan/vulkan_context.cppm
        vulkan/pipeline_factory.cppm
        vulkan/vulkan_rect_renderer.cppm
        vulkan/vulkan_glyph_renderer.cppm
        vulkan/vulkan_image_renderer.cppm
        vulkan/vulkan_clip_manager.cppm
        vulkan/vulkan_backend.cppm
        vulkan/vulkan_triangle_renderer.cppm
        vulkan/vulkan_3d_renderer.cppm
        vulkan/vulkan_backdrop_renderer.cppm
    )
    list(APPEND RENDER_PRIVATE_SOURCES
        src/backend_factory.cpp
        src/vulkan/vulkan_context.cpp
        src/vulkan/pipeline_factory.cpp
        src/vulkan/vulkan_rect_renderer.cpp
        src/vulkan/vulkan_glyph_renderer.cpp
        src/vulkan/vulkan_image_renderer.cpp
        src/vulkan/vulkan_image_stream.cpp
        src/vulkan/vulkan_clip_manager.cpp
        src/vulkan/vulkan_backend.cpp
        src/vulkan/vulkan_triangle_renderer.cpp
        src/vulkan/vulkan_3d_renderer.cpp
        src/vulkan/vulkan_backdrop_renderer.cpp
    )

    list(APPEND RENDER_LINK_LIBRARIES Vulkan::Vulkan)
    list(APPEND RENDER_COMPILE_DEFINITIONS KWIK_RENDER_VULKAN)

    # 查找Vulkan
    find_package(Vulkan REQUIRED)
endif()

# ── target ───────────────────────────────────────────────────
add_library(kwik_render)

target_sources(kwik_render
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES ${RENDER_PUBLIC_MODULES}
    PRIVATE
        ${RENDER_PRIVATE_SOURCES}
)

target_link_libraries(kwik_render
    PRIVATE
        kwik_core
        kwik_platform
        freetype
        harfbuzz
        # msdfgen::msdfgen        # 链接 msdfgen-core + msdfgen-ext
)

if(RENDER_LINK_LIBRARIES)
    target_link_libraries(kwik_render
        PRIVATE
            ${RENDER_LINK_LIBRARIES}
    )
endif()

if(RENDER_COMPILE_DEFINITIONS)
    target_compile_definitions(kwik_render
        PRIVATE
            ${RENDER_COMPILE_DEFINITIONS}
    )
endif()

# Linux Wayland 后端：VulkanContext 在实现单元直接调用 wl_surface_get_display
# （wl_surface* → VkSurfaceKHR），需链接 wayland-client；win32 不进入该分支。
# DRM 后端：无 Wayland 依赖，Vulkan 走 surfaceless + dma-buf 呈现，
# 以 KWIK_RENDER_DRM 把 Wayland WSI 分支编译掉。
if(KWIK_PLATFORM_BACKEND STREQUAL "wayland")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT_RENDER REQUIRED IMPORTED_TARGET wayland-client)
    target_link_libraries(kwik_render PRIVATE PkgConfig::WAYLAND_CLIENT_RENDER)
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_WAYLAND=1)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "drm")
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_DRM=1)
endif()

# ── Slang 着色器编译（本目录 shaders.cmake；依赖 kwik_render 已定义）──
include(${CMAKE_CURRENT_SOURCE_DIR}/shaders.cmake)

# SDK 安装：SDK 消费者（examples/external 式独立工程）需要 render 模块接口
# 源码才能编译其模块依赖闭包
install(TARGETS kwik_render
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/render
    ARCHIVE DESTINATION lib
)
