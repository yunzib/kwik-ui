# ============================================================================
# KwiK UI 鸿蒙应用模板——napi 薄壳（XComponent surface） + JS 字节码嵌入
#
# 与 examples/external-android（NativeActivity 壳）同源的源级集成：
#   - 交叉编译：configure 由消费方传 hmos.toolchain.cmake + OHOS_ARCH +
#     OHOS_SDK_NATIVE/HMOS_SDK_NATIVE + KWIK_BUILD_TYPE=Release（嵌入态）
#   - JS 走 kwik_js() 字节码嵌入（Release 正式形态，单 so 零文件依赖）
#   - 壳 = main.cpp（napi 模块 "entry" + XComponent 回调）+ PlatformWindowHarmony
#   - ArkTS 薄壳（Index.ets）只挂 XComponent、传密度/返回，见 hap/
#
# 构建（Windows 交叉编译，产物 arm64-ohos；见 docs/HarmonyOS开发指南.md）：
#   cmake -B build-ohos -G Ninja `
#     -DCMAKE_MAKE_PROGRAM="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native/build-tools/cmake/bin/ninja.exe" `
#     -DCMAKE_TOOLCHAIN_FILE="C:/software/Huawei/command-line-tools/sdk/default/hms/native/build/cmake/hmos.toolchain.cmake" `
#     -DOHOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native" `
#     -DHMOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/hms/native" `
#     -DOHOS_ARCH=arm64-v8a -DKWIK_BUILD_TYPE=Release
#   cmake --build build-ohos --target entry -j
#   （勿裸 --build：默认 all 会编 g3d 的 fastgltf，其 __crc32ch 内建在
#    鸿蒙 clang 15 上不可用；g3d 不在 cxx17 鸿蒙范围内）
# 产物 libentry.so 拷入 hap/entry/libs/arm64-v8a/ 后由 hvigorw 打 HAP。
# ============================================================================
cmake_minimum_required(VERSION 4.3.2)
project(kwik-harmony LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "嵌入态 = Release（IS_DEV_BUILD=0）" FORCE)
endif()

# ── kwik-ui 源级集成（快照分支；OHOS 参数由 configure 传入）──────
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

# ── napi 薄壳（XComponent 回调 → PlatformWindowHarmony）────────
# libace_napi.z.so：napi 模块注册（nm_modname="entry"）
# libace_ndk.z.so ：OH_NativeXComponent_*（回调/尺寸/触摸）
# libhilog_ndk.z.so：框架 Log 的 hilog 出口（kwik_core）
# libohinputmethod.so：系统输入法 IMEKit native C API（API 12+）
add_library(entry SHARED main.cpp)
target_link_libraries(entry PRIVATE kwik libace_napi.z.so libace_ndk.z.so libhilog_ndk.z.so ohinputmethod)

# JS 字节码嵌入（Release 态生效；Debug 态 reg.cpp 编译为空壳）
kwik_js(entry ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/js/main.js")

# ── 产物落位：libentry.so + C++ 运行时 → hap/entry/libs/arm64-v8a/ ──
# 鸿蒙应用命名空间不提供 libc++_shared.so（NDK 默认 OHOS_STL=c++_shared），
# 必须随 HAP 打包；否则加载 libentry.so 即 "Error loading shared library"。
get_filename_component(_ohos_llvm_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)   # <sdk>/native/llvm/bin
get_filename_component(_ohos_llvm "${_ohos_llvm_bin}" DIRECTORY)           # <sdk>/native/llvm
set(_ohos_libcxx "${_ohos_llvm}/lib/${OHOS_ARCH}-linux-ohos/c++/libc++_shared.so")
if(OHOS_ARCH STREQUAL "arm64-v8a")
    set(_ohos_libcxx "${_ohos_llvm}/lib/aarch64-linux-ohos/c++/libc++_shared.so")
elseif(OHOS_ARCH STREQUAL "armeabi-v7a")
    set(_ohos_libcxx "${_ohos_llvm}/lib/arm-linux-ohos/c++/libc++_shared.so")
endif()
set(_hap_libs_dir "${CMAKE_CURRENT_SOURCE_DIR}/hap/entry/libs/${OHOS_ARCH}")
add_custom_command(TARGET entry POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_hap_libs_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:entry>" "${_hap_libs_dir}/libentry.so"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_ohos_libcxx}" "${_hap_libs_dir}/libc++_shared.so"
    COMMENT "[KwiK] 拷贝 libentry.so + libc++_shared.so → hap/entry/libs/${OHOS_ARCH}"
)
