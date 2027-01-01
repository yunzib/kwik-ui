# packages/render/CMakeLists.txt — kwik_render（渲染：Graphics 2D + 文本管线 + 多后端）
#
# 后端选项：KWIK_RENDER_VULKAN（默认 ON，主线）/ KWIK_RENDER_OPENGL（桌面 GL 3.3 Core）/
# KWIK_RENDER_GLES（Linux 嵌入式 GLES 3.0）。backend_factory 为公共模块，按启用后端
# 条件创建；Vulkan 条件段内是 vulkan/* 渲染器族。Slang 着色器编译在 shaders.cmake
# （仅 Vulkan 工作流启用；GL/GLES 将使用预生成 GLSL/ESSL 头文件）。

# ── 渲染后端选项 ─────────────────────────────────────────────
option(KWIK_RENDER_VULKAN "Enable Vulkan rendering backend" ON)
option(KWIK_RENDER_OPENGL "Enable desktop OpenGL 3.3 Core backend" OFF)
option(KWIK_RENDER_GLES "Enable OpenGL ES 3.0 backend (embedded Linux)" OFF)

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
    backend_factory.cppm
)
set(RENDER_PRIVATE_SOURCES
    src/backend.cpp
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
    src/backend_factory.cpp
)

set(RENDER_COMPILE_DEFINITIONS
    KWIK_RENDER_MODULE
)

# ── 条件添加 Vulkan 后端 ─────────────────────────────────────
if(KWIK_RENDER_VULKAN)
    list(APPEND RENDER_PUBLIC_MODULES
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

# ── 条件添加 GL / GLES 共享后端（共享 GL 状态机 + 预生成 GLSL/ESSL 头）──
if(KWIK_RENDER_OPENGL OR KWIK_RENDER_GLES)
    # 每个构建只启用一个 GL profile：桌面 GL 3.3 Core 与嵌入式 GLES 3.0 互斥
    if(KWIK_RENDER_OPENGL AND KWIK_RENDER_GLES)
        message(FATAL_ERROR
            "KWIK_RENDER_OPENGL 与 KWIK_RENDER_GLES 互斥：每个构建只启用一个 GL profile")
    endif()
    if(KWIK_RENDER_GLES AND NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID))
        message(FATAL_ERROR
            "KWIK_RENDER_GLES 仅支持 Linux 嵌入式 EGL（当前系统: ${CMAKE_SYSTEM_NAME}）")
    endif()
    # Linux profile 接线范围：桌面 GL = Wayland EGL / X11 EGL；嵌入式 GLES =
    # Wayland EGL / DRM-GBM / fbdev-GBM（EGLFS 待后续），避免配出“能编但跑不了”的组合。
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
        if(KWIK_RENDER_GLES AND NOT KWIK_PLATFORM_BACKEND STREQUAL "wayland"
           AND NOT KWIK_PLATFORM_BACKEND STREQUAL "drm"
           AND NOT KWIK_PLATFORM_BACKEND STREQUAL "fbdev")
            message(FATAL_ERROR
                "Linux GLES 3.0 profile 仅接通 Wayland EGL / DRM-GBM / fbdev-GBM（当前平台后端: ${KWIK_PLATFORM_BACKEND}）")
        endif()
        if(KWIK_RENDER_OPENGL AND NOT KWIK_PLATFORM_BACKEND STREQUAL "wayland"
           AND NOT KWIK_PLATFORM_BACKEND STREQUAL "x11")
            message(FATAL_ERROR
                "Linux OpenGL profile 仅接通 Wayland EGL / X11 EGL（当前平台后端: ${KWIK_PLATFORM_BACKEND}）")
        endif()
    endif()
    list(APPEND RENDER_PUBLIC_MODULES
        gl/gl_backend.cppm
    )
    list(APPEND RENDER_PRIVATE_SOURCES
        src/gl/gl_backend.cpp
    )
    if(KWIK_RENDER_OPENGL)
        list(APPEND RENDER_COMPILE_DEFINITIONS KWIK_RENDER_OPENGL)
    endif()
    if(KWIK_RENDER_GLES)
        list(APPEND RENDER_COMPILE_DEFINITIONS KWIK_RENDER_GLES)
    endif()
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

if(KWIK_RENDER_OPENGL OR KWIK_RENDER_GLES)
    # Khronos GL/EGL 头与预生成 GLSL/ESSL 头仅 render 私有 include，不进入公开 SDK 接口
    target_include_directories(kwik_render PRIVATE
        ${PROJECT_SOURCE_DIR}/third_party/khronos
        ${CMAKE_CURRENT_SOURCE_DIR}/gl/generated
    )
endif()

if(WIN32 AND KWIK_RENDER_OPENGL)
    target_link_libraries(kwik_render PRIVATE opengl32 gdi32 user32)
endif()

# Linux GL/GLES 后端运行时 dlopen libEGL/libGL/libGLESv2（Ubuntu 18 glibc 2.27 需显式 -ldl）
if(UNIX AND NOT APPLE)
    target_link_libraries(kwik_render PRIVATE ${CMAKE_DL_LIBS})
endif()

# Linux Wayland 后端：VulkanContext 在实现单元直接调用 wl_surface_get_display
# （wl_surface* → VkSurfaceKHR），需链接 wayland-client；win32 不进入该分支。
# X11 后端：Vulkan 走 VK_KHR_xlib_surface（X11NativeHandle: Display*+Window），
# OpenGL 走 X11 EGL（dlopen libEGL，仅需 X11 头/库）；需要 Xlib 头与链接。
# DRM 后端：无 Wayland/X11 依赖，Vulkan 走 surfaceless + dma-buf 呈现，
# 以 KWIK_RENDER_DRM 把 Wayland WSI 分支编译掉。
if(KWIK_PLATFORM_BACKEND STREQUAL "wayland")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT_RENDER REQUIRED IMPORTED_TARGET wayland-client)
    target_link_libraries(kwik_render PRIVATE PkgConfig::WAYLAND_CLIENT_RENDER)
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_WAYLAND=1)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "x11")
    find_package(X11 REQUIRED)
    target_link_libraries(kwik_render PRIVATE ${X11_LIBRARIES})
    target_include_directories(kwik_render PRIVATE ${X11_INCLUDE_DIR})
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_X11=1)
    # 不全局定义 VK_USE_PLATFORM_XLIB_KHR：vulkan.h 会因此把 X11/Xlib.h 拉进所有
    # render TU（Xlib 宏 None/CursorShape 污染核心头）；vulkan_context.cpp 按需
    # 显式 include <vulkan/vulkan_xlib.h>，其余 WSI 源不接触 Xlib 头。
elseif(KWIK_PLATFORM_BACKEND STREQUAL "drm")
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_DRM=1)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "fbdev")
    # fbdev 输出：GLES 后端经 GBM/EGL 离屏渲染后拷入 /dev/fb0（运行时 dlopen libgbm/libEGL）
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_FBDEV=1)
endif()

# ── Slang 着色器编译（Vulkan 路径；GL/GLES 后续使用预生成 GLSL/ESSL 头）──
if(KWIK_RENDER_VULKAN)
    include(${CMAKE_CURRENT_SOURCE_DIR}/shaders.cmake)
endif()

# SDK 安装：SDK 消费者（examples/external 式独立工程）需要 render 模块接口
# 源码才能编译其模块依赖闭包
install(TARGETS kwik_render
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/render
    ARCHIVE DESTINATION lib
)
