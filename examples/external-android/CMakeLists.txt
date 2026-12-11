# ============================================================================
# KwiK UI Android 应用模板——KwikActivity 窗口壳 + JS 字节码嵌入
#
# 与 examples/external17（桌面 cxx17 模板）同源的源级集成，Android 差异：
#   - 交叉编译：configure 由消费方传 NDK 工具链（android.toolchain.cmake +
#     ANDROID_ABI + KWIK_BUILD_TYPE=Release——Release 即 JS 字节码嵌入态）
#   - JS 走 kwik_js() 字节码嵌入（Release 正式形态，单 so 零文件依赖）；
#     compile_js_bundle 用 host 构建树的产物（IMPORTED 指入，交叉树不编它）
#   - 壳 = native_app_glue（随 kwik_platform 编入）+ PlatformWindowAndroid
#   - 桌面 demo 集（test/example.cpp）不适用手机小屏——本模板 JS 独立维护
#
# 构建（见 docs/Android开发指南.md）：
#   cmake -B build-android -G Ninja `
#     -DCMAKE_MAKE_PROGRAM="C:/software/ninja-win/ninja.exe" `
#     -DCMAKE_TOOLCHAIN_FILE="C:/software/android-ndk-r27c/build/cmake/android.toolchain.cmake" `
#     -DCMAKE_ANDROID_NDK="C:/software/android-ndk-r27c" `
#     -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 `
#     -DKWIK_BUILD_STD=cxx17 -DKWIK_BUILD_TYPE=Release
#   cmake --build build-android -j
#   python build_apk.py                 # APK 打包 + 签名（本目录）
# ============================================================================
cmake_minimum_required(VERSION 4.3.2)
project(kwik-android LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "嵌入态 = Release（IS_DEV_BUILD=0）" FORCE)
endif()

# ── kwik-ui 源级集成（快照分支；NDK 参数由 configure 传入）──────
set(KWIK_BUILD_STD cxx17 CACHE STRING "锁定快照分支" FORCE)
set(KWIK_CXX17_VERIFY OFF CACHE BOOL "快照即交付物（消费侧免 Python）" FORCE)
set(KWIK_CXX17_TESTS OFF CACHE BOOL "跳过仓内测试 target" FORCE)
add_subdirectory(../.. kwik-ui-build)

# ── JS 字节码工具：host 构建树产物（交叉树不编 host 工具）──────
# 路径按本机 host 树调整；首次先在仓根 cmake --preset gcc && cmake --build build
add_executable(kwik-ui::compile_js_bundle IMPORTED GLOBAL)
set_target_properties(kwik-ui::compile_js_bundle PROPERTIES
    IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/../../build/tools/compile_js_bundle.exe")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/Bytecode.cmake")

# ── 窗口壳（KwikActivity 继承 NativeActivity；android_main 由 glue 宏驱动）──
add_library(kwik-android SHARED main.cpp)
# glue 源随**最终 so** 编入：ANativeActivity_onCreate 是系统 dlsym 入口、
# 无内部引用——静态库语义不拉取该 obj（进 .a 再链 = so 缺入口，加载即
# UnsatisfiedLinkError）。头路径经 kwik17_gen_deps 自 kwik 传递。
target_sources(kwik-android PRIVATE
    "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_link_libraries(kwik-android PRIVATE kwik log android)

# JS 字节码嵌入（Release 态生效；Debug 态 reg.cpp 编译为空壳）
kwik_js(kwik-android ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/js/main.js")
