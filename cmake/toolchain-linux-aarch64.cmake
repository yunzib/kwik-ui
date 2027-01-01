# ============================================================================
# cmake/toolchain-linux-aarch64.cmake — ARM Linux（aarch64）交叉工具链
#
# 用途：消费 Rockchip Buildroot SDK 的 sysroot/工具链，为 ARM Linux 设备交叉
# 构建本框架（cxx17 快照线是 ARM 侧唯一可用的标准档）。当前参考设备 RK3566
# 泰山派：Buildroot 2024.02 / kernel 6.1.141 / glibc 2.41 / libstdc++ 6.0.32，
# 显示栈 Weston（Wayland 客户端）；渲染后端可选 Vulkan（默认）或嵌入式 GLES 3.0
# （KWIK_RENDER_VULKAN=OFF + KWIK_RENDER_GLES=ON，Wayland EGL）。
#
# 用法（WSL/原生 Linux 均可）：
#   cmake -B build-aarch64 -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-linux-aarch64.cmake \
#     -DKWIK_BUILD_STD=cxx17 -DKWIK_PLATFORM_BACKEND=wayland \
#     -DKWIK_AARCH64_SDK="$HOME/rk3566/SDK"
#   或直接 cmake --preset linux-aarch64（SDK 默认 $ENV{HOME}/rk3566/SDK）。
#
# SDK 定位（KWIK_AARCH64_SDK，可用环境变量给）：
#   - SDK 根目录（含 buildroot/output/latest）            ← 常规传法
#   - Buildroot 输出目录本身（含 .config），视为已解析     ← 多套构建树时
#
# sysroot 必须已有（Buildroot 第 1 部分产物）：
#   - Wayland 后端：wayland-client / libdecor-0
#   - DRM 后端：libdrm（KMS/dumb buffer/页翻转），无 Wayland 依赖
# 注意：Vulkan 头/slangc 不在工具链文件里做强校验——工具链文件会被 try_compile
# 子工程重复执行且不继承 -D 选项，GLES-only 构建（-DKWIK_RENDER_VULKAN=OFF）
# 会因此误报。Vulkan 依赖由 packages/render（或 cxx17 包表）按启用后端用
# find_package(Vulkan REQUIRED) + shaders.cmake 校验；Khronos GL/EGL/GLES3 头随
# 仓库 third_party/khronos 提供，运行时 dlopen 系统/BSP 的 libEGL/libGLESv2。
#
# 宿主侧 slangc（Vulkan 着色器交叉编译，与目标架构无关；仅 Vulkan 后端使用）：
#   1) 原生 slangc 优先；
#   2) WSL 下没有原生 slangc 时，尽力回退到 Windows Vulkan SDK 的 slangc.exe
#      （WSL2 interop，经 scripts/slangc-wsl.sh 转换路径）；找不到时留空，由
#      Vulkan 构建阶段的 shaders.cmake 报错，GLES-only 构建不受影响。
# ============================================================================

# ── 1. 定位 SDK 输出目录 ─────────────────────────────────────
set(_kwik_sdk "")
if(DEFINED KWIK_AARCH64_SDK AND NOT KWIK_AARCH64_SDK STREQUAL "")
    set(_kwik_sdk "${KWIK_AARCH64_SDK}")
elseif(DEFINED ENV{KWIK_AARCH64_SDK})
    set(_kwik_sdk "$ENV{KWIK_AARCH64_SDK}")
elseif(DEFINED ENV{HOME})
    set(_kwik_sdk "$ENV{HOME}/rk3566/SDK")
endif()
if(_kwik_sdk STREQUAL "" OR NOT EXISTS "${_kwik_sdk}")
    message(FATAL_ERROR
        "找不到 ARM Linux SDK：'${_kwik_sdk}'\n"
        "  传 -DKWIK_AARCH64_SDK=<SDK根或Buildroot输出目录> 或设同名环境变量")
endif()

# 两种传法统一成 Buildroot 输出目录（.config / host / target 所在）
if(EXISTS "${_kwik_sdk}/.config")
    set(_kwik_out "${_kwik_sdk}")
elseif(EXISTS "${_kwik_sdk}/buildroot/output/latest")
    file(REAL_PATH "${_kwik_sdk}/buildroot/output/latest" _kwik_out)
else()
    message(FATAL_ERROR
        "'${_kwik_sdk}' 既不是 Buildroot 输出目录（无 .config），"
        "也不含 buildroot/output/latest")
endif()

set(_kwik_broot_toolchain "${_kwik_out}/host/share/buildroot/toolchainfile.cmake")
set(_kwik_sysroot "${_kwik_out}/host/aarch64-buildroot-linux-gnu/sysroot")
if(NOT EXISTS "${_kwik_broot_toolchain}")
    message(FATAL_ERROR "Buildroot 工具链文件缺失：${_kwik_broot_toolchain}")
endif()
if(KWIK_PLATFORM_BACKEND STREQUAL "drm")
    if(NOT EXISTS "${_kwik_sysroot}/usr/lib/pkgconfig/libdrm.pc")
        message(FATAL_ERROR "sysroot 缺 libdrm（DRM 后端需要 KMS/dumb buffer/页翻转）")
    endif()
elseif(KWIK_PLATFORM_BACKEND STREQUAL "fbdev")
    # fbdev 后端不直接链接额外库（libgbm/libEGL 由 GLES 后端运行时 dlopen）；
    # 仅确认系统 framebuffer 头存在（sysroot 内核头）
    if(NOT EXISTS "${_kwik_sysroot}/usr/include/linux/fb.h")
        message(FATAL_ERROR "sysroot 缺 linux/fb.h（fbdev 后端需要 framebuffer 接口）")
    endif()
elseif(KWIK_PLATFORM_BACKEND STREQUAL "wayland")
    if(NOT EXISTS "${_kwik_sysroot}/usr/lib/pkgconfig/wayland-client.pc")
        message(FATAL_ERROR "sysroot 缺 wayland-client：${_kwik_sysroot}")
    endif()
    if(NOT EXISTS "${_kwik_sysroot}/usr/lib/pkgconfig/libdecor-0.pc")
        message(FATAL_ERROR "sysroot 缺 libdecor-0（Buildroot 第 1 部分未完成）")
    endif()
endif()
# KWIK_PLATFORM_BACKEND 为空（独立示例只消费已安装 SDK）时不做框架依赖检查
# ── 2. 系统名固定为 Linux（重要）────────────────────────────
# Buildroot 生成的 toolchainfile 默认 CMAKE_SYSTEM_NAME=Buildroot；工程按
# Linux 平台分支（packages/platform/CMakeLists.txt 的 auto 探测），且
# $<PLATFORM_ID:Windows> 等生成器表达式需要标准平台名。先定义后 include，
# Buildroot 文件里的 if(NOT DEFINED ...) 会尊重这里的值。
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
include("${_kwik_broot_toolchain}")

# ── 3. 恢复工程自己的 Debug/Release 旗标 ────────────────────
# Buildroot 把 CMAKE_*_FLAGS_{DEBUG,RELEASE} 写进 cache（DEBUG 为空、
# RELEASE 仅 -DNDEBUG），根 CMakeLists 的 set(... CACHE) 不会覆盖已有 cache
# 值——不纠回来，Debug 档会变成“Buildroot -O2 -g0”且无调试符号。这里按工程
# 口径 FORCE 写回（与根 CMakeLists 的取值保持一致）。
set(CMAKE_CXX_FLAGS_DEBUG "-g -Og" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_DEBUG "-g -Og" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG -ffunction-sections -fdata-sections"
    CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG -ffunction-sections -fdata-sections"
    CACHE STRING "" FORCE)

# ── 4. 宿主工具：pkg-config / ninja / slangc ─────────────────
# pkg-config 用 Buildroot 的 wrapper（内置 sysroot 的 pc 搜索路径与
# PKG_CONFIG_SYSROOT_DIR），不能让 CMake 找到宿主自带的 pkg-config
if(EXISTS "${_kwik_out}/host/bin/pkg-config")
    set(PKG_CONFIG_EXECUTABLE "${_kwik_out}/host/bin/pkg-config"
        CACHE FILEPATH "Buildroot pkg-config wrapper")
endif()

# ninja 用 SDK host 自带的（版本 1.11+，比 Ubuntu 22.04 自带的新）
if(EXISTS "${_kwik_out}/host/bin/ninja")
    set(CMAKE_MAKE_PROGRAM "${_kwik_out}/host/bin/ninja" CACHE FILEPATH "")
endif()

# slangc：宿主侧着色器编译（仅 Vulkan 后端实际使用）。这里只做尽力定位并缓存
# 路径，不做 FATAL——工具链会在 try_compile 中重复执行，且 GLES-only 构建不需要。
if(NOT DEFINED SLANGC OR SLANGC STREQUAL "")
    find_program(_kwik_slangc_native slangc)
    if(_kwik_slangc_native)
        set(SLANGC "${_kwik_slangc_native}" CACHE FILEPATH "Slang 编译器")
    else()
        set(_kwik_slangc_win "$ENV{KWIK_SLANGC_WIN}")
        if(_kwik_slangc_win STREQUAL "")
            file(GLOB _kwik_slangc_win_candidates "/mnt/c/VulkanSDK/*/Bin/slangc.exe")
            if(_kwik_slangc_win_candidates)
                list(SORT _kwik_slangc_win_candidates COMPARE NATURAL ORDER DESCENDING)
                list(GET _kwik_slangc_win_candidates 0 _kwik_slangc_win)
            endif()
        endif()
        if(NOT _kwik_slangc_win STREQUAL "")
            set(SLANGC "${CMAKE_CURRENT_LIST_DIR}/../scripts/slangc-wsl.sh"
                CACHE FILEPATH "Slang 编译器（WSL → Windows Vulkan SDK）")
        endif()
    endif()
endif()

message(STATUS "ARM Linux 交叉工具链：${_kwik_out}")
message(STATUS "  sysroot: ${_kwik_sysroot}")
