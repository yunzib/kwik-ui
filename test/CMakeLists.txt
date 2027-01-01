# test/CMakeLists.txt — 示例与测试目标（解耦）
#
# KWIK_BUILD_EXAMPLES: 构建 example 窗口示例（依赖完整平台/渲染）
# KWIK_BUILD_TESTS:    构建单测/探针（纯逻辑目标可独立于 example 构建）；
#                      golden/perf 另需 example 目标存在（TARGET example）。
# 顶层 CMakeLists 在任一选项开启时 add_subdirectory(test)，并在 TESTS 开启时
# enable_testing()。

# ==================== 示例程序配置 ====================
if(KWIK_BUILD_EXAMPLES)
    # example — 窗口示例（test/example.cpp）
    add_executable(example ${PROJECT_SOURCE_DIR}/test/example.cpp)
    target_link_libraries(example PRIVATE kwik)
    target_compile_definitions(example PRIVATE KWIK_PLATFORM_${KWIK_PLATFORM_BACKEND})
    # 图表扩展开启时启用示例的 chart/gauge demo 分支（KWIK_ENABLE_CHART=OFF 时不编译）
    if(TARGET kwik_ext_chart)
        target_compile_definitions(example PRIVATE KWIK_HAVE_CHART)
    endif()
    # 视频/3D 扩展同口径：目标不存在时 import 与注册调用一并裁掉
    # （KWIK_ENABLE_VIDEO/G3D=OFF 裁剪变体首次可完整构建，与 chart 模式统一）
    if(TARGET kwik_ext_video)
        target_compile_definitions(example PRIVATE KWIK_HAVE_VIDEO)
    endif()
    if(TARGET kwik_ext_g3d)
        target_compile_definitions(example PRIVATE KWIK_HAVE_G3D)
    endif()
    if(TARGET kwik_ext_gauge)
        target_compile_definitions(example PRIVATE KWIK_HAVE_GAUGE)
    endif()
    if(TARGET kwik_ext_trend)
        target_compile_definitions(example PRIVATE KWIK_HAVE_TREND)
    endif()
    if(TARGET kwik_ext_codeeditor)
        target_compile_definitions(example PRIVATE KWIK_HAVE_CODEEDITOR)
    endif()
    if(TARGET kwik_ext_texteditor)
        target_compile_definitions(example PRIVATE KWIK_HAVE_TEXTEDITOR)
    endif()
endif()

# ==================== 测试目标 ====================
if(KWIK_BUILD_TESTS)
    # kwik_unit_tests — 纯逻辑单测（不依赖窗口/GPU）：Rect / PropMeta 一致性 / DisplayList / 事件代理对重组
    # enable_testing() 在顶层 CMakeLists（ctest 只发现顶层注册的用例）
    add_executable(kwik_unit_tests unit/core_tests.cpp)
    # kwik_bridge/kwik_engine：State 嵌套 Proxy 行为锁需要 QuickJSContext
    # 与 register_kwikui_module；仍不创建窗口/GPU。
    target_link_libraries(kwik_unit_tests PRIVATE kwik_element kwik_core kwik_event kwik_bridge kwik_engine qjs qjs-libc)
    if(TARGET kwik_ext_texteditor)
        target_link_libraries(kwik_unit_tests PRIVATE kwik_ext_texteditor kwik_render)
        target_compile_definitions(kwik_unit_tests PRIVATE KWIK_TEST_TEXTEDITOR)
    endif()
    # 平台键码翻译头（input_evdev.h / input_harmony.h / input_android.h）行为锁直驱
    target_include_directories(kwik_unit_tests PRIVATE ${PROJECT_SOURCE_DIR}/packages/platform/src)
    add_test(NAME core_tests COMMAND kwik_unit_tests)

    # chart_hit_probe — Chart 命中几何探针（无窗口/GPU）：renderer hitTest 的
    # frame 域坐标口径锁（D 批次悬停错位回归）。依赖为 PRIVATE 链接不下发，
    # 模块 BMI 可达性需显式补齐（同 kwik_js_tests 口径）。
    if(TARGET kwik_ext_chart)
        add_executable(chart_hit_probe unit/chart_hit_probe.cpp)
        target_link_libraries(chart_hit_probe PRIVATE kwik_ext_chart kwik_element kwik_core kwik_event kwik_render)
        add_test(NAME chart_hit_probe COMMAND chart_hit_probe)
    endif()

    # path_fill_probe — triangulateFill ear clipping 剖分探针（无窗口/GPU）：凹多边形/星形/CW 环绕/圆弧/共线点/多轮廓的面积守恒 + edgeMask 轮廓边计数锁
    add_executable(path_fill_probe unit/path_fill_probe.cpp)
    target_link_libraries(path_fill_probe PRIVATE kwik_core)
    add_test(NAME path_fill_probe COMMAND path_fill_probe)

    # sector_fill_probe — 饼图扇形覆盖缺口探针（无窗口/GPU）：示例④ moveTo圆心→arc→closePath→fill 的软件栅格化覆盖锁
    add_executable(sector_fill_probe unit/sector_fill_probe.cpp)
    target_link_libraries(sector_fill_probe PRIVATE kwik_core)
    add_test(NAME sector_fill_probe COMMAND sector_fill_probe)

    # series_probe — TimedSeriesBuffer/Writer + min/max 降采样/刻度纯逻辑探针
    add_executable(series_probe unit/series_probe.cpp)
    target_link_libraries(series_probe PRIVATE kwik_core)
    add_test(NAME series_probe COMMAND series_probe)

    # kwik_js_tests — T0-00 headless JS 桥接行为锁：QuickJSContext 脱窗实例化 +
    # 临时模块文件 evalFile，不需要窗口/根 View。bridge/engine 的依赖为
    # PRIVATE 链接不下发，测试目标需显式补齐（模块 BMI 传递可达性）。
    add_executable(kwik_js_tests unit/js_tests.cpp)
    target_link_libraries(kwik_js_tests PRIVATE
        kwik_bridge       # State / 绑定层模块
        kwik_engine       # QuickJSContext / vm_callbacks
        kwik_element kwik_core kwik_event kwik_render
        qjs qjs-libc      # quickjs.h 头与库（engine 亦为 PRIVATE 链接）
    )
    # Vulkan 同步/生命周期契约行为锁（158/161）：有 Vulkan 后端时导入 context/backdrop 模块
    if(KWIK_RENDER_VULKAN)
        find_package(Vulkan QUIET)
        if(TARGET Vulkan::Vulkan)
            target_link_libraries(kwik_js_tests PRIVATE Vulkan::Vulkan)
            target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_VULKAN)
        endif()
    endif()
    # Video 扩展开启时补链并启用其行为锁（KWIK_ENABLE_VIDEO=OFF 时跳过，不破构建）
    if(TARGET kwik_ext_video)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_video)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_VIDEO)
    endif()
    # Chart 扩展开启时补链并启用其行为锁（KWIK_ENABLE_CHART=OFF 时跳过，不破构建）
    if(TARGET kwik_ext_chart)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_chart)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_CHART)
    endif()
    # Gauge 扩展同口径（独立元素行为锁）
    if(TARGET kwik_ext_gauge)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_gauge)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_GAUGE)
    endif()
    if(TARGET kwik_ext_trend)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_trend kwik_render)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_TREND)
    endif()
    if(TARGET kwik_ext_codeeditor)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_codeeditor kwik_render)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_CODEEDITOR)
    endif()
    if(TARGET kwik_ext_g3d)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_g3d)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_G3D)
    endif()
    if(TARGET kwik_ext_texteditor)
        target_link_libraries(kwik_js_tests PRIVATE kwik_ext_texteditor kwik_render)
        target_compile_definitions(kwik_js_tests PRIVATE KWIK_TEST_TEXTEDITOR)
    endif()
    # js_tests 以仓库根为工作目录：字体目录按 "resources/fonts" 相对路径加载，
    # ctest 默认工作目录是 build/test（无该资源），从源根跑才与手工验证一致
    add_test(NAME js_tests COMMAND kwik_js_tests WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})

    # golden image 回归（任务 122）：example 隐藏窗 + Vulkan 回读 → 与
    # test/golden/*.png 基线比像素。需要桌面会话/Vulkan（Linux 需 wayland
    # 合成器，CI 用 weston headless + lavapipe）；用 ctest -L golden 单独跑。
    # 依赖 example 目标：仅 TESTS=ON/EXAMPLES=OFF 时自动跳过。
    option(KWIK_GOLDEN_TESTS "Register golden image regression (needs Vulkan/GL + window system)" ON)
    if(KWIK_GOLDEN_TESTS AND (KWIK_RENDER_VULKAN OR KWIK_RENDER_OPENGL OR KWIK_RENDER_GLES) AND TARGET example)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            if(KWIK_RENDER_VULKAN)
                add_test(NAME golden_images
                         COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/test/tools/golden.py
                                 --exe $<TARGET_FILE:example>)
                set_tests_properties(golden_images PROPERTIES
                    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
                    LABELS golden
                    TIMEOUT 1800)
            endif()
            if(KWIK_RENDER_OPENGL)
                add_test(NAME golden_images_gl
                         COMMAND ${CMAKE_COMMAND} -E env KWIK_RENDER_BACKEND=gl
                                 ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/test/tools/golden.py
                                 --exe $<TARGET_FILE:example> --backend gl)
                set_tests_properties(golden_images_gl PROPERTIES
                    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
                    LABELS golden
                    TIMEOUT 1800)
            endif()
            if(KWIK_RENDER_GLES)
                add_test(NAME golden_images_gles
                         COMMAND ${CMAKE_COMMAND} -E env KWIK_RENDER_BACKEND=gles
                                 ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/test/tools/golden.py
                                 --exe $<TARGET_FILE:example> --backend gles)
                set_tests_properties(golden_images_gles PROPERTIES
                    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
                    LABELS golden
                    TIMEOUT 1800)
            endif()
        endif()
    endif()

    # 性能门禁：10/20/60Hz 分阶段压测 + frameStats 扩展阈值。
    # 需要桌面会话/Vulkan（与 golden 同前提）+ example 目标；可用 ctest -L perf 单独跑。
    option(KWIK_PERF_TESTS "Register 10/20/60Hz performance gate (needs Vulkan + window system)" ON)
    if(KWIK_PERF_TESTS AND KWIK_RENDER_VULKAN AND TARGET example)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME perf_gate
                     COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/test/tools/perf_gate.py
                             --exe $<TARGET_FILE:example>)
            set_tests_properties(perf_gate PROPERTIES
                WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
                LABELS perf
                TIMEOUT 300)
        endif()
    endif()

    # shaper_probe — 诊断探针（不入测试集）：TextShaper 对 \n / \r\n 塑形实况
    add_executable(shaper_probe unit/shaper_probe.cpp)
    target_link_libraries(shaper_probe PRIVATE kwik_render kwik_core)

    # vk_smoke — 裸 Vulkan 内存冒烟测试（诊断工具, 不链接 kwik, 仅 Win32；
    # 仅 Vulkan 后端启用时构建，无 Vulkan 配置不要求 Vulkan SDK）
    if(WIN32 AND KWIK_RENDER_VULKAN)
        add_executable(vk_smoke ${CMAKE_CURRENT_SOURCE_DIR}/vk_smoke.cpp)
        find_package(Vulkan REQUIRED)
        target_link_libraries(vk_smoke PRIVATE Vulkan::Vulkan user32 gdi32 psapi)
    endif()

    # vk_smoke_linux — 同一诊断工具的 Linux/Wayland 版（libdecor 核心建
    # xdg_surface，不加载装饰插件）；对照 docs/内存基线 的分阶段 RSS 口径。
    # 仅 Wayland 平台 + Vulkan 后端构建（与运行前提一致，避免无关平台拉依赖）
    if(UNIX AND NOT APPLE AND KWIK_PLATFORM_BACKEND STREQUAL "wayland" AND KWIK_RENDER_VULKAN)
        add_executable(vk_smoke_linux ${CMAKE_CURRENT_SOURCE_DIR}/vk_smoke_linux.cpp)
        find_package(Vulkan REQUIRED)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(VKSMOKE_WAYLAND REQUIRED IMPORTED_TARGET wayland-client)
        pkg_check_modules(VKSMOKE_LIBDECOR REQUIRED IMPORTED_TARGET libdecor-0)
        target_link_libraries(vk_smoke_linux PRIVATE Vulkan::Vulkan
                              PkgConfig::VKSMOKE_WAYLAND PkgConfig::VKSMOKE_LIBDECOR)
    endif()
endif()
