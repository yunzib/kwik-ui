# ============================================================================
# examples/external-linux-arm-gles/CMakeLists.txt
#
# KwiK UI Linux ARM 嵌入式 GLES 3.0 独立示例：消费已安装的 cxx17 GLES SDK。
#
# SDK 构建/安装（仓库根，WSL，一次）：
#   cmake --preset linux-aarch64-gles
#   cmake --build build-aarch64-gles -j"$(nproc)"
#   cmake --install build-aarch64-gles        # → build-aarch64-gles/install
#
# 示例构建（本目录，只编 main.cpp + 链接 SDK 静态库）：
#   cmake -B build-aarch64-gles -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
#   cmake --build build-aarch64-gles -j"$(nproc)"
#
# SDK 不在默认位置时：-DKWIK_SDK_PREFIX=<install 前缀> 或
# -Dkwik-ui_DIR=<前缀>/share/cmake/kwik-ui。
#
# 产物：build-aarch64-gles/kwik-demo-linux-arm-gles（aarch64 ELF）
# 部署：二进制 + ui.js + fonts/NotoSansSC-Regular.ttf 同目录（见 README）。
# ============================================================================
cmake_minimum_required(VERSION 4.3.2)
project(kwik-demo-linux-arm-gles LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug（文件系统 JS）| Release" FORCE)
endif()

# ── 定位 kwik-ui SDK（cxx17 install 树）─────────────────────────
# 优先级：-Dkwik-ui_DIR > -DKWIK_SDK_PREFIX > 环境变量 KWIK_SDK_PREFIX >
# 仓库根 build-aarch64-gles/install（GLES preset 的缺省前缀）。
if(NOT kwik-ui_DIR)
    if(DEFINED KWIK_SDK_PREFIX AND NOT KWIK_SDK_PREFIX STREQUAL "")
        set(_kwik_sdk "${KWIK_SDK_PREFIX}")
    elseif(DEFINED ENV{KWIK_SDK_PREFIX} AND NOT "$ENV{KWIK_SDK_PREFIX}" STREQUAL "")
        set(_kwik_sdk "$ENV{KWIK_SDK_PREFIX}")
    else()
        set(_kwik_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../build-aarch64-gles/install")
    endif()
    if(EXISTS "${_kwik_sdk}/share/cmake/kwik-ui/kwik-uiConfig.cmake")
        set(kwik-ui_DIR "${_kwik_sdk}/share/cmake/kwik-ui"
            CACHE PATH "kwik-ui SDK 包目录" FORCE)
    else()
        message(FATAL_ERROR
            "未找到 kwik-ui GLES SDK：${_kwik_sdk}\n"
            "先在仓库根构建并安装 GLES 版框架（一次即可）：\n"
            "  cmake --preset linux-aarch64-gles\n"
            "  cmake --build build-aarch64-gles -j\n"
            "  cmake --install build-aarch64-gles\n"
            "或用 -DKWIK_SDK_PREFIX=<install前缀> / -Dkwik-ui_DIR=<包目录> 指定")
    endif()
endif()

# SDK 在交叉 sysroot 之外；放开包查找的根路径限制（显式 kwik-ui_DIR）
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

find_package(kwik-ui REQUIRED CONFIG)

add_executable(kwik-demo-linux-arm-gles main.cpp)
target_link_libraries(kwik-demo-linux-arm-gles PRIVATE kwik-ui::kwik)

# 嵌入式首帧调试：SIGSEGV 回溯（-rdynamic 导出符号，配合 addr2line 定位）
option(KWIK_DEMO_CRASH_TRACE "安装崩溃回溯处理器（调试用）" OFF)
if(KWIK_DEMO_CRASH_TRACE)
    target_compile_definitions(kwik-demo-linux-arm-gles PRIVATE KWIK_DEMO_CRASH_TRACE)
    target_compile_options(kwik-demo-linux-arm-gles PRIVATE -fno-omit-frame-pointer)
    target_link_options(kwik-demo-linux-arm-gles PRIVATE -rdynamic)
endif()
