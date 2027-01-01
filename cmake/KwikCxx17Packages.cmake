# ============================================================================
# cmake/KwikCxx17Packages.cmake — cxx17 全包构建（消费 packages_gen17 快照）
#
# 与 cxx26 主线（packages/）同构的包组织，target 命名与主线一致
# （kwik_utils/kwik_core/.../kwik_app + kwik_ext_chart/kwik_ext_gauge）：
#   - shaders.cmake 等按 target 名挂接的既有脚本原样复用，零改动
#   - 例程/单测的链接表与 test/CMakeLists.txt 镜像，双模式门禁口径统一
#
# 差异（有意为之）：
#   - 源 = packages_gen17/kwik/**.gen.cpp（快照 TU），接口头为 PRIVATE 依赖
#     经 include 路径（快照树 + include/）传递，无 FILE_SET/模块面
#   - platform 仅编当前后端的窗口实现（快照树含全部平台实现，按后端过滤）
#   - ext 首版只编 chart/gauge（纯第一方依赖）；video/g3d 的三方
#     （FFmpeg 预置链 / fastgltf C++23 门槛）按需接入，见文件尾注释
# ============================================================================

# ── 平台后端（与 packages/platform 同口径）──────────────────
# android：NDK 交叉编译（ANDROID 由 NDK 工具链文件置位）
# harmony：鸿蒙 NDK 交叉编译（OHOS 由 hmos.toolchain.cmake 置位）
if(NOT KWIK_PLATFORM_BACKEND)
    if(OHOS OR CMAKE_SYSTEM_NAME STREQUAL "OHOS")
        set(KWIK_PLATFORM_BACKEND harmony)
    elseif(ANDROID)
        set(KWIK_PLATFORM_BACKEND android)
    elseif(WIN32)
        set(KWIK_PLATFORM_BACKEND win32)
    else()
        set(KWIK_PLATFORM_BACKEND wayland)
    endif()
endif()

# ── 渲染后端选项（与主线 packages/render/CMakeLists.txt 同默认）──────────
option(KWIK_RENDER_VULKAN "Enable Vulkan rendering backend" ON)
option(KWIK_RENDER_OPENGL "Enable desktop OpenGL 3.3 Core backend" OFF)
option(KWIK_RENDER_GLES "Enable OpenGL ES 3.0 backend (embedded Linux)" OFF)
if(KWIK_RENDER_OPENGL AND KWIK_RENDER_GLES)
    message(FATAL_ERROR
        "KWIK_RENDER_OPENGL 与 KWIK_RENDER_GLES 互斥：每个构建只启用一个 GL profile")
endif()
if(KWIK_RENDER_GLES AND NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID))
    message(FATAL_ERROR
        "KWIK_RENDER_GLES 仅支持 Linux 嵌入式 EGL（当前系统: ${CMAKE_SYSTEM_NAME}）")
endif()
if(KWIK_RENDER_GLES AND NOT KWIK_PLATFORM_BACKEND STREQUAL "wayland"
   AND NOT KWIK_PLATFORM_BACKEND STREQUAL "drm"
   AND NOT KWIK_PLATFORM_BACKEND STREQUAL "fbdev")
    message(FATAL_ERROR
        "Linux GLES 3.0 profile 仅接通 Wayland EGL / DRM-GBM / fbdev-GBM（当前平台后端: ${KWIK_PLATFORM_BACKEND}）")
endif()

# ── 分层库（源 = 快照 TU；链接表镜像各包 CMakeLists）────────
file(GLOB_RECURSE G17_UTILS_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/utils/*.gen.cpp")
file(GLOB_RECURSE G17_TERNMATH_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/ternmath/*.gen.cpp")
file(GLOB_RECURSE G17_CORE_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/core/*.gen.cpp")
file(GLOB_RECURSE G17_EVENT_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/event/*.gen.cpp")
file(GLOB_RECURSE G17_PLATFORM_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/platform/*.gen.cpp")
file(GLOB_RECURSE G17_RENDER_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/render/*.gen.cpp")
# render 后端按开关过滤（快照树含全部后端实现，只编启用的后端；镜像主线条件编源）
list(FILTER G17_RENDER_SOURCES EXCLUDE REGEX "/render/src/(vulkan|gl)/")
if(KWIK_RENDER_VULKAN)
    file(GLOB_RECURSE G17_VULKAN_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/render/src/vulkan/*.gen.cpp")
    list(APPEND G17_RENDER_SOURCES ${G17_VULKAN_SOURCES})
endif()
if(KWIK_RENDER_OPENGL OR KWIK_RENDER_GLES)
    file(GLOB G17_GL_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/render/src/gl/*.gen.cpp")
    list(APPEND G17_RENDER_SOURCES ${G17_GL_SOURCES})
endif()
file(GLOB_RECURSE G17_ENGINE_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/engine/*.gen.cpp")
file(GLOB_RECURSE G17_ELEMENT_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/element/*.gen.cpp")
file(GLOB_RECURSE G17_BRIDGE_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/bridge/*.gen.cpp")
file(GLOB_RECURSE G17_APP_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/app/*.gen.cpp")

# platform：仅当前后端的窗口实现进构建（快照树含全部平台实现）
set(_G17_PLATFORM_WINDOW "window_${KWIK_PLATFORM_BACKEND}.gen.cpp")
list(FILTER G17_PLATFORM_SOURCES EXCLUDE REGEX "src/window_[a-z0-9_]+\\.gen\\.cpp$")
list(LENGTH _G17_PLATFORM_WINDOW _g17_pw_len)
if(_g17_pw_len GREATER 0)
    file(GLOB _G17_PLATFORM_WINDOW_SRC "${KWIK_GEN17}/kwik/platform/src/${_G17_PLATFORM_WINDOW}")
    list(APPEND G17_PLATFORM_SOURCES ${_G17_PLATFORM_WINDOW_SRC})
endif()

foreach(_pkg utils core event platform render engine element bridge app)
    string(TOUPPER "${_pkg}" _PKG_UP)
    set(_srcs G17_${_PKG_UP}_SOURCES)
    add_library(kwik_${_pkg} STATIC ${${_srcs}})
    target_include_directories(kwik_${_pkg} PUBLIC
        "${KWIK_GEN17}"
        "${PROJECT_SOURCE_DIR}/include"
    )
    target_compile_features(kwik_${_pkg} PUBLIC cxx_std_17)
endforeach()

# TernMath：cxx26 包 target 名即 TernMath（非 kwik_ 前缀），镜像保持一致
add_library(TernMath STATIC ${G17_TERNMATH_SOURCES})
target_include_directories(TernMath PUBLIC "${KWIK_GEN17}" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(TernMath PUBLIC cxx_std_17)

# ── 快照 TU 的三方 include 面（INTERFACE 统一下发）──────────
# cxx26 消费方经 BMI 拿声明、不需三方头；经典 TU 是真实文本 include 链
# （button.gen.cpp → text_face.h → ft2build.h 等），各分层库直链三方头路径。
# 头路径与 Dependencies vendored 布局一致；vendored 库本体仍按各包
# target_link_libraries 链接（此处只管编译期 include）。
add_library(kwik17_gen_deps INTERFACE)
# 桌面/Android 经 SDK 取 Vulkan 头；鸿蒙由 NDK sysroot 自带（不混入 host 头）；
# GL-only 构建（KWIK_RENDER_VULKAN=OFF）不需 Vulkan 头
if(KWIK_RENDER_VULKAN AND NOT OHOS AND NOT CMAKE_SYSTEM_NAME STREQUAL "OHOS")
    find_package(Vulkan)
endif()
target_include_directories(kwik17_gen_deps INTERFACE
    "${PROJECT_SOURCE_DIR}/third_party/freetype/include"
    "${PROJECT_SOURCE_DIR}/third_party/harfbuzz/src"
    "${PROJECT_SOURCE_DIR}/third_party/stb"
    "${PROJECT_SOURCE_DIR}/third_party/quickjs"
    "${PROJECT_SOURCE_DIR}/third_party/nanosvg/src"
    "${PROJECT_SOURCE_DIR}/packages/element/src"      # svg_decoder.h（包私有头）
    "${PROJECT_SOURCE_DIR}/packages/bridge/src"       # state_data.h（HostState 私有定义）
    "${PROJECT_SOURCE_DIR}/packages/platform/src"     # input_evdev.h（Wayland/DRM 共享键表）
    "${PROJECT_SOURCE_DIR}/packages/ext/g3d/impl"     # g3d_gltf.h（包私有头）
    ${Vulkan_INCLUDE_DIRS}
)
if(KWIK_PLATFORM_BACKEND STREQUAL "android")
    # glue 头（应用壳 android_main + window_android.cpp 的结构/API 面）
    target_include_directories(kwik17_gen_deps INTERFACE
        "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue")
endif()
foreach(_pkg utils core event platform render engine element bridge app)
    target_link_libraries(kwik_${_pkg} PRIVATE kwik17_gen_deps)
endforeach()

# ── 经典 TU 回补（无 module 声明，转译器正确跳过；cxx26 本就以经典 TU
#    直编，cxx17 同样原样入目标）──────────────────────────────
target_sources(kwik_utils PRIVATE
    "${PROJECT_SOURCE_DIR}/packages/utils/src/c_printf_bridge.cpp")    # kwik_snprintf
target_sources(kwik_element PRIVATE
    "${PROJECT_SOURCE_DIR}/packages/element/src/stb_image_impl.cpp"    # stb_image 实现
    "${PROJECT_SOURCE_DIR}/packages/element/src/svg_decoder.cpp")      # svgLoadFromMemory

target_link_libraries(kwik_core       PUBLIC TernMath kwik_utils)
target_link_libraries(kwik_event      PUBLIC kwik_core)
target_link_libraries(kwik_platform   PRIVATE kwik_event kwik_utils kwik_core)
target_link_libraries(kwik_engine     PRIVATE kwik_core qjs qjs-libc)
target_link_libraries(kwik_element    PRIVATE kwik_core kwik_render TernMath kwik_stb nanosvg nanosvgrast)
target_link_libraries(kwik_bridge     PRIVATE kwik_core kwik_element kwik_engine qjs)

if(KWIK_PLATFORM_BACKEND STREQUAL "win32")
    target_link_libraries(kwik_platform PRIVATE user32 gdi32 imm32)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "wayland")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(LIBDECOR REQUIRED IMPORTED_TARGET libdecor-0)
    target_link_libraries(kwik_platform PRIVATE PkgConfig::WAYLAND_CLIENT PkgConfig::LIBDECOR)
    target_include_directories(kwik_platform PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols")
    target_sources(kwik_platform PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/fractional-scale-v1-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/viewporter-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/cursor-shape-v1-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/text-input-unstable-v3-protocol.c"
        "${PROJECT_SOURCE_DIR}/third_party/wayland-protocols/tablet-unstable-v2-protocol.c")
elseif(KWIK_PLATFORM_BACKEND STREQUAL "x11")
    # X11 原生后端：Xlib 建窗/事件 + XIM 输入法 + 剪贴板/EWMH
    find_package(X11 REQUIRED)
    target_link_libraries(kwik_platform PRIVATE ${X11_LIBRARIES})
    target_include_directories(kwik_platform PRIVATE ${X11_INCLUDE_DIR})
elseif(KWIK_PLATFORM_BACKEND STREQUAL "drm")
    # KMS 直出：libdrm（connector/mode/dumb buffer/页翻转）
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBDRM REQUIRED IMPORTED_TARGET libdrm)
    target_link_libraries(kwik_platform PRIVATE PkgConfig::LIBDRM)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "android")
    # native_app_glue：include 路径经 gen_deps 下发（window_android.cpp 的
    # glue 结构/API + 应用壳的 android_main）；glue 的 .c 源**不进静态库**——
    # ANativeActivity_onCreate 是系统 dlsym 入口、无内部引用，静态库语义
    # 不会拉取该 obj（so 缺入口 → 加载即 UnsatisfiedLinkError），由最终
    # SHARED target 自行 target_sources 编入
    target_include_directories(kwik_platform PRIVATE
        "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue")
    target_link_libraries(kwik_platform PRIVATE android log)
endif()
# platform 后端宏 PUBLIC 下发：调用方（example/快照 platform.h）按
# KWIK_PLATFORM_<backend> 选择具体窗口类型
target_compile_definitions(kwik_platform PUBLIC KWIK_PLATFORM_${KWIK_PLATFORM_BACKEND})

# ── render：后端链接 + 着色器生成（shaders.cmake 按 kwik_render 挂接）──
target_link_libraries(kwik_render PRIVATE kwik_core kwik_platform freetype harfbuzz)
if(UNIX AND NOT APPLE)
    target_link_libraries(kwik_render PRIVATE ${CMAKE_DL_LIBS})
endif()
if(KWIK_RENDER_VULKAN)
    if(ANDROID)
        # 交叉编译：host 的 vulkan-1.lib 不适用——直接链 NDK 系统库
        # libvulkan.so（Android 7.0+ 自带，NDK 头 + -lvulkan）
        target_link_libraries(kwik_render PRIVATE vulkan)
    elseif(OHOS OR CMAKE_SYSTEM_NAME STREQUAL "OHOS")
        # 鸿蒙：系统 libvulkan.so（Vulkan 1.4 接口面，实际能力由 GPU 驱动决定）；
        # VK_USE_PLATFORM_OHOS 暴露 vkCreateSurfaceOHOS / VK_OHOS_surface
        target_link_libraries(kwik_render PRIVATE vulkan)
        target_compile_definitions(kwik_render PRIVATE VK_USE_PLATFORM_OHOS=1)
    else()
        find_package(Vulkan REQUIRED)
        target_link_libraries(kwik_render PRIVATE Vulkan::Vulkan)
    endif()
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_VULKAN)
endif()
if(KWIK_RENDER_OPENGL)
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_OPENGL)
endif()
if(KWIK_RENDER_GLES)
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_GLES)
endif()
if(KWIK_RENDER_OPENGL OR KWIK_RENDER_GLES)
    target_include_directories(kwik_render PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party/khronos"
        "${PROJECT_SOURCE_DIR}/packages/render/gl/generated")
endif()
if(KWIK_PLATFORM_BACKEND STREQUAL "wayland")
    # Wayland：与 cxx26 render 同口径，GL/GLES EGL 实现直接 include wayland-client.h
    # （wl_proxy_get_display），需要 wayland-client include/link 与 KWIK_RENDER_WAYLAND 宏
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT_RENDER REQUIRED IMPORTED_TARGET wayland-client)
    target_link_libraries(kwik_render PRIVATE PkgConfig::WAYLAND_CLIENT_RENDER)
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_WAYLAND=1)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "drm")
    # DRM：Wayland WSI 分支编译掉，Vulkan 走 surfaceless + dma-buf
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_DRM=1)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "fbdev")
    # fbdev：GLES 经 GBM/EGL 离屏渲染后拷入 /dev/fb0；无 Wayland/X11 依赖
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_FBDEV=1)
elseif(KWIK_PLATFORM_BACKEND STREQUAL "x11")
    # X11：Vulkan WSI 走 VK_KHR_xlib_surface，OpenGL 走 X11 EGL
    find_package(X11 REQUIRED)
    target_link_libraries(kwik_render PRIVATE ${X11_LIBRARIES})
    target_include_directories(kwik_render PRIVATE ${X11_INCLUDE_DIR})
    target_compile_definitions(kwik_render PRIVATE KWIK_RENDER_X11=1)
    # VK_USE_PLATFORM_XLIB_KHR 不全局定义（避免 vulkan.h 向全部 render TU 注入
    # X11/Xlib.h 宏污染）；vulkan_context.cpp 按需显式包含 vulkan_xlib.h
endif()
if(KWIK_RENDER_VULKAN)
    include("${PROJECT_SOURCE_DIR}/packages/render/shaders.cmake")
endif()

# ── app / 聚合 ──────────────────────────────────────────────
target_link_libraries(kwik_app PRIVATE
    kwik_utils kwik_core kwik_platform kwik_engine kwik_element kwik_render kwik_bridge kwik_event)

add_library(kwik INTERFACE)
target_link_libraries(kwik INTERFACE
    kwik_utils kwik_core TernMath kwik_platform kwik_engine kwik_element kwik_render
    kwik_bridge kwik_event kwik_app kwik17_gen_deps)

# ── 扩展（chart/gauge：纯第一方依赖；video/g3d 见文件头注释）──
file(GLOB_RECURSE G17_CHART_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/ext/chart/*.gen.cpp")
add_library(kwik_ext_chart STATIC ${G17_CHART_SOURCES})
target_include_directories(kwik_ext_chart PUBLIC "${KWIK_GEN17}" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(kwik_ext_chart PUBLIC cxx_std_17)
target_link_libraries(kwik_ext_chart PRIVATE
    kwik_core kwik_element kwik_render kwik_bridge kwik_engine kwik_utils qjs kwik17_gen_deps)
target_link_libraries(kwik INTERFACE kwik_ext_chart)

file(GLOB_RECURSE G17_GAUGE_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/ext/gauge/*.gen.cpp")
add_library(kwik_ext_gauge STATIC ${G17_GAUGE_SOURCES})
target_include_directories(kwik_ext_gauge PUBLIC "${KWIK_GEN17}" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(kwik_ext_gauge PUBLIC cxx_std_17)
target_link_libraries(kwik_ext_gauge PRIVATE
    kwik_core kwik_element kwik_render kwik_bridge kwik_engine kwik_utils qjs kwik17_gen_deps)
target_link_libraries(kwik INTERFACE kwik_ext_gauge)

file(GLOB_RECURSE G17_TREND_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/ext/trend/*.gen.cpp")
add_library(kwik_ext_trend STATIC ${G17_TREND_SOURCES})
target_include_directories(kwik_ext_trend PUBLIC "${KWIK_GEN17}" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(kwik_ext_trend PUBLIC cxx_std_17)
target_link_libraries(kwik_ext_trend PRIVATE
    kwik_core kwik_element kwik_render kwik_bridge kwik_engine kwik_utils qjs kwik17_gen_deps)
target_link_libraries(kwik INTERFACE kwik_ext_trend)

# 可选文本编辑扩展（与 cxx26 同开关名/同默认 OFF：核心/最小 SDK 不链接）
option(KWIK_ENABLE_CODEEDITOR "Build code editor extension" OFF)
if(KWIK_ENABLE_CODEEDITOR)
    file(GLOB_RECURSE G17_CODEEDITOR_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/ext/codeeditor/*.gen.cpp")
    add_library(kwik_ext_codeeditor STATIC ${G17_CODEEDITOR_SOURCES})
    target_include_directories(kwik_ext_codeeditor PUBLIC "${KWIK_GEN17}" "${PROJECT_SOURCE_DIR}/include")
    target_compile_features(kwik_ext_codeeditor PUBLIC cxx_std_17)
    target_link_libraries(kwik_ext_codeeditor PRIVATE
        kwik_core kwik_element kwik_render kwik_bridge kwik_engine kwik_event kwik_utils qjs kwik17_gen_deps)
    target_link_libraries(kwik INTERFACE kwik_ext_codeeditor)
endif()

option(KWIK_ENABLE_TEXTEDITOR "Build rich text editor extension" OFF)
if(KWIK_ENABLE_TEXTEDITOR)
    file(GLOB_RECURSE G17_TEXTEDITOR_SOURCES CONFIGURE_DEPENDS "${KWIK_GEN17}/kwik/ext/texteditor/*.gen.cpp")
    add_library(kwik_ext_texteditor STATIC ${G17_TEXTEDITOR_SOURCES})
    target_include_directories(kwik_ext_texteditor PUBLIC "${KWIK_GEN17}" "${PROJECT_SOURCE_DIR}/include")
    target_compile_features(kwik_ext_texteditor PUBLIC cxx_std_17)
    target_link_libraries(kwik_ext_texteditor PRIVATE
        kwik_core kwik_element kwik_render kwik_bridge kwik_engine kwik_event kwik_utils qjs kwik17_gen_deps)
    target_link_libraries(kwik INTERFACE kwik_ext_texteditor)
endif()

# ── SDK 安装（cxx17 交付面）────────────────────────────────────
# 与 cxx26 主线（根 CMakeLists 末尾 install）同定位：框架编一次 → install
# 出 SDK → 独立应用 find_package(kwik-ui) 只编自己的 TU，不再重编框架。
# 仅顶层工程生效：被 add_subdirectory 消费（external17/Android/鸿蒙等源级
# 集成）时不向宿主工程注入安装规则。
if(PROJECT_IS_TOP_LEVEL)
    include(CMakePackageConfigHelpers)

    # 框架 + 三方静态库（运行时链接面：quickjs / freetype / harfbuzz / nanosvg）
    install(TARGETS
        kwik_utils kwik_core TernMath kwik_event kwik_platform
        kwik_render kwik_engine kwik_element kwik_bridge kwik_app
        kwik_ext_chart kwik_ext_gauge kwik_ext_trend
        ARCHIVE DESTINATION lib)
    # qjs/qjs-libc 用 TARGET_FILE 安装：跳过三方库编译时它们是 IMPORTED target，
    # install(TARGETS) 不接受 imported target
    install(FILES
        "$<TARGET_FILE:qjs>"
        "$<TARGET_FILE:qjs-libc>"
        DESTINATION lib)
    if(NOT KWIK_THIRDPARTY_SKIPPED)
        install(TARGETS freetype harfbuzz nanosvg nanosvgrast
                ARCHIVE DESTINATION lib)
    endif()
    if(TARGET kwik_ext_codeeditor)
        install(TARGETS kwik_ext_codeeditor ARCHIVE DESTINATION lib)
    endif()
    if(TARGET kwik_ext_texteditor)
        install(TARGETS kwik_ext_texteditor ARCHIVE DESTINATION lib)
    endif()

    # 快照头（kwik/**.h，含 props 反射表）+ 公共头（std_umbrella/compat/C ABI）
    install(DIRECTORY "${KWIK_GEN17}/kwik" DESTINATION include
            FILES_MATCHING PATTERN "*.h")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/" DESTINATION include)
    # 三方头：落位与构建期 include 面一致（见 KwiKUIConfig17.cmake.in 注释）
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/freetype/include/"
            DESTINATION include)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/harfbuzz/src/"
            DESTINATION include/harfbuzz FILES_MATCHING PATTERN "*.h")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/nanosvg/src/"
            DESTINATION include/nanosvg FILES_MATCHING PATTERN "*.h")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/stb/"
            DESTINATION include/stb FILES_MATCHING PATTERN "*.h")
    install(FILES "${PROJECT_SOURCE_DIR}/third_party/quickjs/quickjs.h"
            DESTINATION include/quickjs)
    # 跳过三方库编译时补齐静态库与生成头（与 cxx26 根安装同入口）
    kwik_install_thirdparty_artifacts()

    # 包配置：cxx17 版 Config（静态库 + 经典 TU 消费面，无模块/反射）
    configure_package_config_file(
        "${PROJECT_SOURCE_DIR}/cmake/KwiKUIConfig17.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfig.cmake"
        INSTALL_DESTINATION share/cmake/kwik-ui)
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfigVersion.cmake"
        VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfigVersion.cmake"
        "${PROJECT_SOURCE_DIR}/cmake/Bytecode.cmake"
        DESTINATION share/cmake/kwik-ui)
endif()

# ── 例程 + 单测（源 = 快照 test/ 镜像——transpiler Pass 3 的消费源转译；
#    链接表镜像 test/CMakeLists.txt；ctest 双模式口径）──
# add_subdirectory 独立消费侧可置 KWIK_CXX17_TESTS=OFF 跳过（仓内门禁
# 默认 ON，ctest 双模式口径不变）。Android 跳过 example（桌面 demo 集的
# 窗口选择只覆盖 win32/wayland，手机小屏示例单独写——见 Android 开发指南），
# 五件纯逻辑单测保留（交叉编译验证面）。
option(KWIK_CXX17_TESTS "附建 example + 单测 target（仓内门禁用）" ON)
if(NOT KWIK_CXX17_TESTS)
    return()
endif()
enable_testing()

if(NOT ANDROID)
    add_executable(example "${KWIK_GEN17}/test/example.cpp")
    target_link_libraries(example PRIVATE kwik kwik17_gen_deps)
    target_compile_definitions(example PRIVATE KWIK_HAVE_CHART KWIK_HAVE_GAUGE KWIK_HAVE_TREND
        KWIK_PLATFORM_${KWIK_PLATFORM_BACKEND})
    if(TARGET kwik_ext_codeeditor)
        target_compile_definitions(example PRIVATE KWIK_HAVE_CODEEDITOR)
    endif()
    if(TARGET kwik_ext_texteditor)
        target_compile_definitions(example PRIVATE KWIK_HAVE_TEXTEDITOR)
    endif()
    # 与主线同构：example 输出到 <build>/test/——demo JS 的 ../../test/ui/
    # 相对路径以 <build>/test 为 cwd 解析（build/test → 仓库根 test/ui）
    set_target_properties(example PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test")
endif()

# golden image 回归（任务 122）：与主线同一脚本/基线，锁 cxx17 快照渲染面。
# 需 Vulkan + 桌面会话（Linux 需 wayland 合成器）；ctest -L golden 单独跑。
option(KWIK_GOLDEN_TESTS "Register golden image regression (needs Vulkan + window system)" ON)
if(KWIK_GOLDEN_TESTS AND TARGET example)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME golden_images
                 COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/test/tools/golden.py
                         --exe $<TARGET_FILE:example>)
        set_tests_properties(golden_images PROPERTIES
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/test"
            LABELS golden
            TIMEOUT 1800)
    endif()
endif()

# 性能门禁：与主线同一 perf demo / 阈值脚本，双线 ctest 覆盖。
option(KWIK_PERF_TESTS "Register 10/20/60Hz performance gate (needs Vulkan + window system)" ON)
if(KWIK_PERF_TESTS AND TARGET example)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME perf_gate
                 COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/test/tools/perf_gate.py
                         --exe $<TARGET_FILE:example>)
        set_tests_properties(perf_gate PROPERTIES
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/test"
            LABELS perf
            TIMEOUT 300)
    endif()
endif()

add_executable(kwik_unit_tests "${KWIK_GEN17}/test/unit/core_tests.cpp")
# kwik_bridge/kwik_engine：State 嵌套 Proxy 行为锁需要 QuickJSContext
# 与 register_kwikui_module（与 cxx26 test/CMakeLists 同口径）
target_link_libraries(kwik_unit_tests PRIVATE
    kwik_element kwik_core kwik_event kwik_bridge kwik_engine kwik17_gen_deps)
add_test(NAME core_tests COMMAND kwik_unit_tests)

add_executable(path_fill_probe "${KWIK_GEN17}/test/unit/path_fill_probe.cpp")
target_link_libraries(path_fill_probe PRIVATE kwik_core kwik17_gen_deps)
add_test(NAME path_fill_probe COMMAND path_fill_probe)

add_executable(sector_fill_probe "${KWIK_GEN17}/test/unit/sector_fill_probe.cpp")
target_link_libraries(sector_fill_probe PRIVATE kwik_core kwik17_gen_deps)
add_test(NAME sector_fill_probe COMMAND sector_fill_probe)

add_executable(series_probe "${KWIK_GEN17}/test/unit/series_probe.cpp")
target_link_libraries(series_probe PRIVATE kwik_core kwik17_gen_deps)
add_test(NAME series_probe COMMAND series_probe)

add_executable(chart_hit_probe "${KWIK_GEN17}/test/unit/chart_hit_probe.cpp")
target_link_libraries(chart_hit_probe PRIVATE kwik_ext_chart kwik_element kwik_core kwik_event kwik_render kwik17_gen_deps)
add_test(NAME chart_hit_probe COMMAND chart_hit_probe)

add_executable(kwik_js_tests "${KWIK_GEN17}/test/unit/js_tests.cpp")
target_link_libraries(kwik_js_tests PRIVATE
    kwik_bridge kwik_engine kwik_element kwik_core kwik_event kwik_render
    kwik_ext_chart kwik_ext_gauge kwik_ext_trend
    qjs qjs-libc kwik17_gen_deps)
target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_CHART KWIK_TEST_GAUGE KWIK_TEST_TREND)
if(TARGET kwik_ext_codeeditor)
    target_link_libraries(kwik_js_tests PRIVATE kwik_ext_codeeditor)
    target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_CODEEDITOR)
endif()
if(TARGET kwik_ext_texteditor)
    target_link_libraries(kwik_js_tests PRIVATE kwik_ext_texteditor)
    target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_TEXTEDITOR)
endif()
add_test(NAME js_tests COMMAND kwik_js_tests WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
