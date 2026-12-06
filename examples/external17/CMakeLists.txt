# ============================================================================
# KwiK UI cxx17 独立应用模板——源级集成消费 packages_gen17/ 快照
#
# 与 examples/external（cxx26 模块版）镜像的业务形态；消费管线差异：
#   - 经典 C++17 TU：#include 快照头（kwik/**.h），无 import std/模块扫描
#   - 源级集成：add_subdirectory 引仓，KWIK_BUILD_STD=cxx17 走快照分支
#     （零转译零 Python——快照已入仓，KWIK_CXX17_VERIFY=OFF 跳过新鲜度门）
#   - 链接聚合 target kwik（命名与 cxx26 主线一致）
#
# 用法：
#   cmake -B build -G Ninja
#   cmake --build build
#   ./build/kwik-demo17.exe [channel]
# ============================================================================
cmake_minimum_required(VERSION 4.3.2)
project(kwik-demo17 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug | Release" FORCE)
endif()

# ── kwik-ui 源级集成（快照分支）────────────────────────────
# KWIK_BUILD_STD=cxx17：仓根进入 packages_gen17/ 快照全包构建（target 命名
# 与 cxx26 主线一致）。注意仓根以 KWIK_BUILD_TYPE 控制构建类型（会同步
# CMAKE_BUILD_TYPE），Release 发布态在此传 -DKWIK_BUILD_TYPE=Release。
set(KWIK_BUILD_STD cxx17 CACHE STRING "锁定快照分支" FORCE)
set(KWIK_CXX17_VERIFY OFF CACHE BOOL
    "快照即交付物——独立消费侧无 Python/开发源，跳过新鲜度校验（仓内开发默认 ON）" FORCE)
set(KWIK_CXX17_TESTS OFF CACHE BOOL
    "跳过 example+单测 target（仓内门禁专用，消费侧无需）" FORCE)
add_subdirectory(../.. kwik-ui-build)

add_executable(kwik-demo17 main.cpp)
target_link_libraries(kwik-demo17 PRIVATE kwik)
