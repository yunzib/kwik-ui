# packages/platform/CMakeLists.txt — kwik_platform（平台窗口后端：win32 / wayland / drm / ...）
#
# 后端选择：KWIK_PLATFORM_BACKEND 缓存变量（auto = 按平台探测）；选定后端决定
# 本包唯一编入的 window_<后端> 模块/实现与链接库——单 target 单后端，
# 其余后端文件不参与编译。

# ── 平台后端选项（用户可设置）────────────────────────────────
set(KWIK_PLATFORM_BACKEND "auto" CACHE STRING "Platform window backend")
set_property(CACHE KWIK_PLATFORM_BACKEND PROPERTY STRINGS auto win32 wayland x11 drm fbdev android harmony cocoa ios)

if(KWIK_PLATFORM_BACKEND STREQUAL "auto")
    if(WIN32)
        set(KWIK_PLATFORM_BACKEND "win32")
    elseif(OHOS)
        set(KWIK_PLATFORM_BACKEND "harmony")    # OpenHarmony/HarmonyOS 工具链定义 OHOS
    elseif(ANDROID)
        set(KWIK_PLATFORM_BACKEND "android")
    elseif(APPLE)
        if(IOS)
            set(KWIK_PLATFORM_BACKEND "ios")
        else()
            set(KWIK_PLATFORM_BACKEND "cocoa")
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Linux 缺省 Wayland；X11 后端需显式 KWIK_PLATFORM_BACKEND=x11
        set(KWIK_PLATFORM_BACKEND "wayland")
    else()
        message(FATAL_ERROR "无法自动检测平台后端")
    endif()
endif()

# ── 按后端设定模块/实现/依赖 ─────────────────────────────────
set(KWIK_PLATFORM_MODULE_FILE "")
set(KWIK_PLATFORM_SOURCE_FILE "")
set(KWIK_PLATFORM_LIBS "")

if(KWIK_PLATFORM_BACKEND STREQUAL "win32")
    set(KWIK_PLATFORM_MODULE_FILE "window_win32.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_win32.cpp")
    set(KWIK_PLATFORM_LIBS user32 gdi32 imm32)

elseif(KWIK_PLATFORM_BACKEND STREQUAL "wayland")
    set(KWIK_PLATFORM_MODULE_FILE "window_wayland.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_wayland.cpp")
    # 原生 Wayland 后端：wayland-client 建面 + libdecor-0 核心管理 xdg_surface/
    # xdg_toplevel 与窗口交互（move/resize/minimize/maximize）。只接核心库，
    # 不加载 GTK/Cairo 装饰插件——窗口统一无边框，标题栏由应用自绘。
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(LIBDECOR REQUIRED IMPORTED_TARGET libdecor-0)
    set(KWIK_PLATFORM_LIBS PkgConfig::WAYLAND_CLIENT PkgConfig::LIBDECOR)
    # 分数缩放/视口/光标形状/输入法协议客户端代码（vendored 生成产物，构建不需 wayland-scanner）
    set(KWIK_PLATFORM_INCLUDE_DIRS "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols")
    set(KWIK_PLATFORM_GEN_SOURCES
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/fractional-scale-v1-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/viewporter-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/cursor-shape-v1-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/text-input-unstable-v3-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/tablet-unstable-v2-protocol.c"
    )

elseif(KWIK_PLATFORM_BACKEND STREQUAL "x11")
    set(KWIK_PLATFORM_MODULE_FILE "window_x11.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_x11.cpp")
    # 原生 X11 后端：Xlib 建窗/事件 + XIM 输入法 + 剪贴板/EWMH；呈现走
    # Vulkan VK_KHR_xlib_surface / OpenGL X11（render 侧接线）
    find_package(X11 REQUIRED)
    set(KWIK_PLATFORM_LIBS ${X11_LIBRARIES})
    set(KWIK_PLATFORM_INCLUDE_DIRS ${X11_INCLUDE_DIR})

elseif(KWIK_PLATFORM_BACKEND STREQUAL "drm")
    set(KWIK_PLATFORM_MODULE_FILE "window_drm.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_drm.cpp")
    # KMS 直出：首版只需 libdrm（connector/mode/dumb buffer/页翻转）。
    # dma-buf 由 Vulkan 侧导出，不需要 GBM/EGL。
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBDRM REQUIRED IMPORTED_TARGET libdrm)
    set(KWIK_PLATFORM_LIBS PkgConfig::LIBDRM)

elseif(KWIK_PLATFORM_BACKEND STREQUAL "fbdev")
    set(KWIK_PLATFORM_MODULE_FILE "window_fbdev.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_fbdev.cpp")
    # FBDev 不需要额外库

elseif(KWIK_PLATFORM_BACKEND STREQUAL "android")
    set(KWIK_PLATFORM_MODULE_FILE "window_android.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_android.cpp")
    set(KWIK_PLATFORM_LIBS log android EGL GLESv2)

elseif(KWIK_PLATFORM_BACKEND STREQUAL "harmony")
    set(KWIK_PLATFORM_MODULE_FILE "window_harmony.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_harmony.cpp")
    # 系统输入法走 IMEKit native C API（libohinputmethod.so，API 12+）；
    # surface/Vulkan 由壳（entry）链接
    set(KWIK_PLATFORM_LIBS ohinputmethod)

elseif(KWIK_PLATFORM_BACKEND STREQUAL "cocoa")
    # macOS 后端（需要额外处理，原函数未完整，这里补充基本框架）
    set(KWIK_PLATFORM_MODULE_FILE "window_cocoa.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_cocoa.cpp")
    find_package(OpenGL REQUIRED)  # Cocoa 通常与 OpenGL 配合
    set(KWIK_PLATFORM_LIBS ${OPENGL_LIBRARIES} "-framework Cocoa" "-framework QuartzCore")

elseif(KWIK_PLATFORM_BACKEND STREQUAL "ios")
    set(KWIK_PLATFORM_MODULE_FILE "window_ios.cppm")
    set(KWIK_PLATFORM_SOURCE_FILE "src/window_ios.cpp")
    set(KWIK_PLATFORM_LIBS "-framework UIKit" "-framework OpenGLES" "-framework QuartzCore")

else()
    message(FATAL_ERROR "不支持的平台后端: ${KWIK_PLATFORM_BACKEND}")
endif()

message(STATUS "平台后端: ${KWIK_PLATFORM_BACKEND}")

# ── target ───────────────────────────────────────────────────
add_library(kwik_platform)

# 公共模块接口（固定）+ 平台特定模块（单后端）
target_sources(kwik_platform
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            window.cppm
            platform.cppm
            ${KWIK_PLATFORM_MODULE_FILE}
    PRIVATE
        ${KWIK_PLATFORM_SOURCE_FILE}
        ${KWIK_PLATFORM_GEN_SOURCES}
)

# 生成代码（xdg-shell 协议头）仅本目标可见
if(KWIK_PLATFORM_INCLUDE_DIRS)
    target_include_directories(kwik_platform PRIVATE ${KWIK_PLATFORM_INCLUDE_DIRS})
endif()

target_link_libraries(kwik_platform
    PRIVATE
        kwik_event
        kwik_utils
        kwik_core
        ${KWIK_PLATFORM_LIBS}
)

target_compile_definitions(kwik_platform
    PUBLIC
        KWIK_PLATFORM_${KWIK_PLATFORM_BACKEND}
)

install(TARGETS kwik_platform
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/platform
    ARCHIVE DESTINATION lib
)
