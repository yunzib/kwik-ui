# ============================================================================
# examples/external-linux-arm/CMakeLists.txt
#
# KwiK UI Linux ARM 独立应用：消费**已安装的 cxx17 SDK**（框架只编一次）。
#
# SDK 构建/安装（仓库根，WSL，一次）：
#   cmake --preset linux-aarch64
#   cmake --build build-aarch64 -j"$(nproc)"
#   cmake --install build-aarch64            # → build-aarch64/install
#
# 示例构建（本目录，只编 main.cpp + 链接 SDK 静态库）：
#   cmake -B build-aarch64 -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
#   cmake --build build-aarch64 -j"$(nproc)"
#
# SDK 不在默认位置时：-DKWIK_SDK_PREFIX=<install 前缀> 或
# -Dkwik-ui_DIR=<前缀>/share/cmake/kwik-ui。
#
# 产物：build-aarch64/kwik-demo-linux-arm（aarch64 ELF）
# 部署：二进制 + ui.js + fonts/NotoSansSC-Regular.ttf 同目录（见 README）。
# ============================================================================
cmake_minimum_required(VERSION 4.3.2)
project(kwik-demo-linux-arm LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug（文件系统 JS）| Release" FORCE)
endif()

# ── 定位 kwik-ui SDK（cxx17 install 树）─────────────────────────
# 优先级：-Dkwik-ui_DIR > -DKWIK_SDK_PREFIX > 环境变量 KWIK_SDK_PREFIX >
# 仓库根 build-aarch64/install（cmake --install 的缺省前缀）。
if(NOT kwik-ui_DIR)
    if(DEFINED KWIK_SDK_PREFIX AND NOT KWIK_SDK_PREFIX STREQUAL "")
        set(_kwik_sdk "${KWIK_SDK_PREFIX}")
    elseif(DEFINED ENV{KWIK_SDK_PREFIX} AND NOT "$ENV{KWIK_SDK_PREFIX}" STREQUAL "")
        set(_kwik_sdk "$ENV{KWIK_SDK_PREFIX}")
    else()
        set(_kwik_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../build-aarch64/install")
    endif()
    if(EXISTS "${_kwik_sdk}/share/cmake/kwik-ui/kwik-uiConfig.cmake")
        set(kwik-ui_DIR "${_kwik_sdk}/share/cmake/kwik-ui"
            CACHE PATH "kwik-ui SDK 包目录" FORCE)
    else()
        message(FATAL_ERROR
            "未找到 kwik-ui SDK：${_kwik_sdk}\n"
            "先在仓库根构建并安装框架（一次即可）：\n"
            "  cmake --preset linux-aarch64\n"
            "  cmake --build build-aarch64 -j\n"
            "  cmake --install build-aarch64\n"
            "或用 -DKWIK_SDK_PREFIX=<install前缀> / -Dkwik-ui_DIR=<包目录> 指定")
    endif()
endif()

# SDK 在交叉 sysroot 之外；放开包查找的根路径限制（显式 kwik-ui_DIR）
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

find_package(kwik-ui REQUIRED CONFIG)

add_executable(kwik-demo-linux-arm main.cpp)
target_link_libraries(kwik-demo-linux-arm PRIVATE kwik-ui::kwik)

# 嵌入式首帧调试：SIGSEGV 回溯（-rdynamic 导出符号，配合 addr2line 定位）
option(KWIK_DEMO_CRASH_TRACE "安装崩溃回溯处理器（调试用）" OFF)
if(KWIK_DEMO_CRASH_TRACE)
    target_compile_definitions(kwik-demo-linux-arm PRIVATE KWIK_DEMO_CRASH_TRACE)
    target_compile_options(kwik-demo-linux-arm PRIVATE -fno-omit-frame-pointer)
    target_link_options(kwik-demo-linux-arm PRIVATE -rdynamic)
endif()
