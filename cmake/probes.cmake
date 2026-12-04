# ============================================================================
# cmake/probes.cmake — 能力探针（configure 期一次探测，全局消费）
#
# 探针纪律（对标 cboot probes.cmake，kwik 口径）：
#   - 探针代码 = 框架真实要写的 API 调用链（cmake/probes/*.cpp），
#     不是"语法能不能过"；失败即视为该能力不可用
#   - 反射探针直调编译器 + -fsyntax-only（不用 check_cxx_source_compiles——
#     模块扫描模式下其对 CMAKE_REQUIRED_FLAGS 的传递有干扰，cboot 实测同坑）
#   - 库探测走 find_path/find_program（头/工具存在性），结果 0/1 注入 cache
#   - configure 末尾打印能力矩阵（根 CMakeLists include 本文件后调用
#     kwik_print_probes()）
#
# 能力 → 消费方：
#   KWIK_PROBE_REFLECTION  P2996 -freflection   → 全部 std 模块目标（硬前置，
#       失败即 FATAL_ERROR——退役 Clang 链之外的编译器无此能力）
#   KWIK_PROBE_VULKAN      vulkan/vulkan.h 头   → Render.cmake Vulkan 后端
#   KWIK_PROBE_SLANGC      slangc 着色器编译器  → Shaders.cmake（缺即 FATAL，
#       此处提前探测供矩阵展示）
#   KWIK_PROBE_WAYLAND     wayland-client 头    → Platform.cmake wayland 后端
#   KWIK_PROBE_LIBDECOR    libdecor-0 头        → Platform.cmake wayland 装饰
# ============================================================================

# ── ① P2996 反射（仅 GNU 探测；其他编译器一律 0）──
function(kwik_probe_reflection)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        execute_process(
            COMMAND ${CMAKE_CXX_COMPILER} -std=c++26 -freflection -fsyntax-only
                    "${CMAKE_CURRENT_LIST_DIR}/probes/reflection.cpp"
            RESULT_VARIABLE rc
            OUTPUT_QUIET ERROR_QUIET
        )
        if(rc EQUAL 0)
            set(KWIK_PROBE_REFLECTION 1 CACHE INTERNAL "probe P2996 reflection")
        else()
            set(KWIK_PROBE_REFLECTION 0 CACHE INTERNAL "probe P2996 reflection")
        endif()
    else()
        set(KWIK_PROBE_REFLECTION 0 CACHE INTERNAL "probe P2996 reflection")
    endif()
endfunction()

# ── ②..⑤ 库 / 工具存在性（与消费方同口径：Vulkan 走 find_package，
#     Wayland 走 pkg-config——探针路径 = Render.cmake/Platform.cmake 真实链路）──
function(kwik_probe_libs)
    find_package(Vulkan QUIET)
    if(Vulkan_FOUND)
        set(KWIK_PROBE_VULKAN 1 CACHE INTERNAL "probe Vulkan")
    else()
        set(KWIK_PROBE_VULKAN 0 CACHE INTERNAL "probe Vulkan")
    endif()

    find_program(KWIK_PROBE_SLANGC_BIN slangc)
    if(KWIK_PROBE_SLANGC_BIN)
        set(KWIK_PROBE_SLANGC 1 CACHE INTERNAL "probe slangc")
    else()
        set(KWIK_PROBE_SLANGC 0 CACHE INTERNAL "probe slangc")
    endif()

    if(UNIX AND NOT APPLE)
        find_package(PkgConfig QUIET)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(WAYLAND_PROBE QUIET wayland-client)
            pkg_check_modules(LIBDECOR_PROBE QUIET libdecor-0)
            if(WAYLAND_PROBE_FOUND)
                set(KWIK_PROBE_WAYLAND 1 CACHE INTERNAL "probe wayland-client")
            else()
                set(KWIK_PROBE_WAYLAND 0 CACHE INTERNAL "probe wayland-client")
            endif()
            if(LIBDECOR_PROBE_FOUND)
                set(KWIK_PROBE_LIBDECOR 1 CACHE INTERNAL "probe libdecor-0")
            else()
                set(KWIK_PROBE_LIBDECOR 0 CACHE INTERNAL "probe libdecor-0")
            endif()
        else()
            set(KWIK_PROBE_WAYLAND 0 CACHE INTERNAL "probe wayland-client")
            set(KWIK_PROBE_LIBDECOR 0 CACHE INTERNAL "probe libdecor-0")
        endif()
    else()
        set(KWIK_PROBE_WAYLAND 0 CACHE INTERNAL "probe wayland-client")
        set(KWIK_PROBE_LIBDECOR 0 CACHE INTERNAL "probe libdecor-0")
    endif()
endfunction()

# ── 能力矩阵打印（configure 摘要前置；根 CMakeLists 输出配置摘要前调用）──
function(kwik_print_probes)
    message(STATUS "========================================")
    message(STATUS "kwik-ui 能力探针（${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}）")
    message(STATUS "  P2996 反射(-freflection) : ${KWIK_PROBE_REFLECTION}   ← 硬前置，0 = 无法构建")
    message(STATUS "  Vulkan（find_package）   : ${KWIK_PROBE_VULKAN}")
    message(STATUS "  slangc 着色器编译器      : ${KWIK_PROBE_SLANGC}")
    message(STATUS "  wayland-client（POSIX）  : ${KWIK_PROBE_WAYLAND}")
    message(STATUS "  libdecor-0（POSIX）      : ${KWIK_PROBE_LIBDECOR}")
    message(STATUS "========================================")
    if(KWIK_PROBE_REFLECTION EQUAL 0)
        message(FATAL_ERROR
            "P2996 反射探针失败：当前编译器（${CMAKE_CXX_COMPILER_ID} "
            "${CMAKE_CXX_COMPILER_VERSION}）不支持 -freflection。\n"
            "kwik-ui 主线依赖 GCC16 反射链（见 CMakePresets.json / docs/"
            "VMware-Ubuntu26-Wayland-lavapipe迁移.md §3）")
    endif()
endfunction()

kwik_probe_reflection()
kwik_probe_libs()
