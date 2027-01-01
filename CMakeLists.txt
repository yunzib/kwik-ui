cmake_minimum_required(VERSION 4.3.2)
# cxx17 验证工具链使用 GCC7/8（不支持 C23），三方 C 源码只需 C11；
# 主线保持 C23。
if(KWIK_BUILD_STD STREQUAL "cxx17")
    set(CMAKE_C_STANDARD 11)
else()
    set(CMAKE_C_STANDARD 23)
endif()
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
# 方言必须在 project() 前定：编译器 ABI 试探就按此标准编译——OHOS/NDK 的
# clang 不支持 C++26，若先写死 26 会在 project() 的 try_compile 直接失败。
# KWIK_BUILD_STD 由命令行 -D 传入（未传 = 主线 cxx26）
if(KWIK_BUILD_STD STREQUAL "cxx17")
    set(CMAKE_CXX_STANDARD 17)
else()
    set(CMAKE_CXX_STANDARD 26)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# 启用 C++ 模块支持（仅主线；cxx17 快照是经典 TU，无模块扫描）
if(CMAKE_CXX_STANDARD GREATER_EQUAL 26)
    set(CMAKE_CXX_MODULE_STD ON)
    set(CMAKE_CXX_SCAN_FOR_MODULES ON)
endif()
# 生成 compile_command.json
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# 启用 C++23 标准库模块导入
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD  "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")
set(CMAKE_EXPERIMENTAL_MAPPED_PACKAGE_INFO "ababa1b5-7099-495f-a9cd-e22d38f274f2")
set(CMAKE_EXPERIMENTAL_GENERATE_SBOM "ca494ed3-b261-4205-a01f-603c95e4cae0")

# 版本语义自 v0.1.0 启动（定版锚点，回滚/分界用）
project(KwiKUI VERSION 0.6.58 LANGUAGES C CXX)

# ── 安装前缀（默认 <构建树>/install：哪里构建，就安装哪里）──
# 必须在 project() 之后用 INITIALIZED_TO_DEFAULT 门控：GNUInstallDirs
# （三方 add_subdirectory 引入）会把 project 前的非 FORCE CACHE 值重写为
# 系统默认（Program Files (x86)），cmake --install 不带 --prefix 即撞权限墙。
# 用户命令行 -DCMAKE_INSTALL_PREFIX 显式传值不受影响
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Install prefix" FORCE)
endif()

# ============================================================================
# 构建类型配置
#
# 切换方式: 修改下面 KWIK_BUILD_TYPE 的值后执行 cmake -B build -G Ninja
#   "Debug"       — 完整调试符号, 无优化 (~28 MB)
#   "Release"     — O3 + LTO + gc-sections (~3-4 MB)
#   "MinSizeRel"  — Os + LTO + gc-sections (~2-3 MB)
# ============================================================================
# 兼容两套入口：显式 -DKWIK_BUILD_TYPE=... 优先；未指定时沿用显式
# -DCMAKE_BUILD_TYPE=...（不再被默认 Debug 覆盖）；两者都未给才默认 Debug。
set(KWIK_BUILD_TYPE "" CACHE STRING "Debug | Release | MinSizeRel（空 = 跟随 CMAKE_BUILD_TYPE，默认 Debug）")
set_property(CACHE KWIK_BUILD_TYPE PROPERTY STRINGS "" Debug Release MinSizeRel)
if(KWIK_BUILD_TYPE STREQUAL "")
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Debug | Release | MinSizeRel" FORCE)
    endif()
else()
    set(CMAKE_BUILD_TYPE "${KWIK_BUILD_TYPE}" CACHE STRING "" FORCE)
endif()
# ── Debug flags ──────────────────────────────────────────
set(CMAKE_CXX_FLAGS_DEBUG   "-g -Og"       CACHE STRING "")
set(CMAKE_C_FLAGS_DEBUG     "-g -Og"       CACHE STRING "")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DEBUG FALSE)
# ── Release flags ────────────────────────────────────────
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG -ffunction-sections -fdata-sections"
    CACHE STRING "")
set(CMAKE_C_FLAGS_RELEASE   "-O3 -DNDEBUG -ffunction-sections -fdata-sections"
    CACHE STRING "")
# IPO(LTO)：Clang 全档启用；GNU 16 默认暂关——根因：vendored harfbuzz 在 MinGW
# 下带 -Wa,-mbig-obj，与全局 -flto 混合时 lto1 报 "COFF object format mismatch"
# （见 scripts/toolchain_retest.py 的 IPO 探针；GCC 升级后复测，通过后可
# -DKWIK_ENABLE_GNU_IPO=ON 或改默认开启）
option(KWIK_ENABLE_GNU_IPO "GNU Release/MinSizeRel 开启 IPO/LTO（升级 GCC 后经 scripts/toolchain_retest.py 复测用）" OFF)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    if(KWIK_ENABLE_GNU_IPO)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL TRUE)
    else()
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE FALSE)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL FALSE)
    endif()
else()
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL TRUE)
endif()
# ── GCC 运行时静态链接：保持单 exe 分发 ──
# niXman GCC 默认动态链 libstdc++-6.dll/libgcc_s_seh-1.dll/libwinpthread-1.dll；
# 仅 static-libgcc/libstdc++ 不够——libwinpthread-1.dll 仍动态，运行时 PATH
# 撞上旧版（缺 clock_gettime64 入口点，0xc0000139）。-static 将三者全内嵌
# （系统 DLL kernel32 等与 Vulkan-1 为导入库不受影响）；llvm-mingw Clang
# 本就默认静态运行时，勿加此类旗标（libc++ 无此选项，加了反告警）
# Linux 必须排除：-static 会尝试静态链接 libvulkan.so/libwayland-client.so
# （系统只有动态库），链接直接失败；这两个旗标仅 MinGW 目标需要
add_link_options(
    "$<$<AND:$<CXX_COMPILER_ID:GNU>,$<PLATFORM_ID:Windows>>:-static>"
    # GCC16 模块+PE：模块接口的 inline 函数局部静态（shared_ptr __tag 等）
    # 在 BMI 消费者 obj 中重复实例化为强符号 → 多定义。同一实体语义安全，
    # 先放行保 spike（挂任务清单跟踪根因）
    "$<$<AND:$<CXX_COMPILER_ID:GNU>,$<PLATFORM_ID:Windows>>:-Wl,--allow-multiple-definition>"
)

# std::print 运行时（print.cc 的 __open_terminal 等）自 GCC15 拆入 libstdc++exp.a，
# g++ 默认不链。link_libraries 使其位于链接行对象/库区之后（GNU ld 归档按需
# 拉入依赖出现顺序——add_link_options 会排在对象之前导致永不拉入）
# 仅主线 GCC15+ 的 std::print 需要 stdc++exp；cxx17 走 compat.h 的 printf
# 回退，且 GCC7/8 没有 libstdc++exp.a，必须排除，否则链接找不到库。
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT KWIK_BUILD_STD STREQUAL "cxx17")
    link_libraries(stdc++exp)
endif()
# GCC7/8 的 std::filesystem（含 experimental）在独立库 libstdc++fs；
# GCC9+ 才并入 libstdc++。仅 cxx17 旧 GNU 需要。
if(KWIK_BUILD_STD STREQUAL "cxx17" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
   AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    link_libraries(stdc++fs)
endif()

# ── C++26 静态反射（P2996）──
# GCC16 需显式 -freflection（-std=c++26 不自动开启）；std 模块已收编 <meta>
# （stdc++.h:238）故 import std 即得 std::meta。-freflection 按目标注入
# （Bridge.cmake 起，后续随反射面扩展），不放全局——三方目标（harfbuzz
# 自设低标准）会被全局旗标打崩。Clang 主线无实现——Clang 口径已随反射
# 引入退役（见 CHANGELOG 0.1.1）

# ── 死代码裁剪（Release/MinSizeRel 配合 -ffunction-sections）──
add_link_options(
    "$<$<AND:$<CONFIG:Release>,$<CXX_COMPILER_ID:Clang,GNU>>:LINKER:--gc-sections>"
)
# ── MinSizeRel flags ─────────────────────────────────────
set(CMAKE_CXX_FLAGS_MINSIZEREL "-Os -DNDEBUG -ffunction-sections -fdata-sections"
    CACHE STRING "")
set(CMAKE_C_FLAGS_MINSIZEREL   "-Os -DNDEBUG -ffunction-sections -fdata-sections"
    CACHE STRING "")
# MINSIZEREL 的 IPO 已随上方 GNU/Clang 分支统一设置
add_link_options(
    "$<$<AND:$<CONFIG:MinSizeRel>,$<CXX_COMPILER_ID:Clang,GNU>>:LINKER:--gc-sections>"
)


# ── MinGW + libc++ C++26: operator new(size, align_val_t) 歧义 ──
# llvm-mingw 的 libc++ 在分配 vector<View*> 等类型时生成的
# __builtin_operator_new(size, align_val_t) 与 MinGW CRT 提供的
# 全局 operator new 产生重载歧义，导致编译失败。
#
# 参考: https://github.com/llvm/llvm-project/issues/58908
#
# -fno-aligned-allocation 禁止编译器生成 aligned 重载调用，
# 回退到普通 operator new(size_t)，对齐由标准库内部保证。
# 仅 llvm-mingw 的 libc++ 需要此 workaround；GCC/libstdc++ 不受
# 该 issue 影响，误开反而禁用正常对齐分配路径。
if(MINGW AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_STANDARD GREATER_EQUAL 26)
    add_compile_options(-fno-aligned-allocation)
endif()

# ── Windows API 基线：显式 Win10 ──
# llvm-mingw 头默认基线较新（此前无需显式定义）；经典 mingw-w64 头（GCC）
# 默认基线偏低，需显式声明才暴露 GetDpiForWindow / WM_DPICHANGED 等 API
if(WIN32)
    add_compile_definitions(_WIN32_WINNT=0x0A00 WINVER=0x0A00)
endif()

# ============================================================================
# 双构建开关：KWIK_BUILD_STD
#   cxx26（默认）— C++26 modules 主线，下方全部行为与历史一致
#   cxx17        — 消费 packages_gen17/ 提交快照（转译头/.gen.cpp + 代码生
#                  成表）组织经典静态库；唯一事实源仍是 .cppm，快照禁手改。
#                  configure 期校验快照新鲜度（漂移即 FATAL 指引同步）；
#                  首版只铺试点包（ternmath/utils），跳过 probes/-
#                  freflection/packages/tests/install（cxx26 专用面），
#                  见 KwikCxx17.cmake
# 切换: cmake -B build-cxx17 -DKWIK_BUILD_STD=cxx17 ...
# 同步: python scripts/kwik_sync17.py
# ============================================================================
option(KWIK_BUILD_STD "Kwik 构建标准: cxx26 | cxx17" "cxx26")
set_property(CACHE KWIK_BUILD_STD PROPERTY STRINGS cxx26 cxx17)
if(KWIK_BUILD_STD STREQUAL "cxx17")
    include(cmake/KwikCxx17.cmake)
    kwik_cxx17_enter()
    option(KWIK_CXX17_VERIFY "快照新鲜度校验（需 Python + git；独立消费侧可关）" ON)
    if(KWIK_CXX17_VERIFY)
        kwik_cxx17_verify()
    endif()
    # 三方依赖（与主线同一入口；vendored 纯 CMake，与构建标准无关）
    include(cmake/Dependencies.cmake)
    # 消费侧 JS 字节码工具（kwik_js / compile_js_bundle）——cxx17 SDK 同等交付
    include(cmake/Bytecode.cmake)
    if(PROJECT_IS_TOP_LEVEL)
        add_subdirectory(tools)
    endif()
    # 全包构建（快照 TU → 分层库 + chart/gauge 扩展 + 聚合 + 例程/单测）
    include(cmake/KwikCxx17Packages.cmake)
    message(STATUS "========================================")
    message(STATUS "KwiKUI cxx17 经典构建（packages_gen17 快照全包）")
    message(STATUS "========================================")
    return()
endif()

# ==================== 三方依赖（统一入口）====================
# 快照内嵌：全部三方源码随主仓分发，克隆即编译（提取规则见 third_party/README.md）
include(cmake/Dependencies.cmake)

# ── C++26 静态反射（P2996，GCC16）──
# 能力探针先行：反射探针失败（非 GNU / 旗标缺失）configure 即 FATAL_ERROR，
# 不再拖到首个模块编译才报错（能力矩阵见 cmake/probes.cmake 头注释）
include(cmake/probes.cmake)
# 位置纪律：必须在三方依赖 include 之后——目录 COMPILE_OPTIONS 向后继承，
# 前置会把 -freflection 泄给三方（harfbuzz 自设低标准 → "only supported
# with -std=c++26" 编译崩）。此后创建的第一方目标（含 std 模块目标
# __cmake_cxx_std_26，generate 期挂顶层目录属性）全部携带该旗标：
# <meta> 头以 __cpp_impl_reflection（核心语言宏，仅 -freflection 定义）
# 门控（meta:40）——std 模块自身也须带旗标构建，否则 std::meta 整体缺席
# std BMI。Clang 主线无实现——Clang 口径已随反射引入退役（CHANGELOG 0.1.1）
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-freflection)
endif()

# ── 构建工具（始终构建）──
# 放在 -freflection 之后：tools 若先于旗标挂载，会生成缺少该旗标的
# std 模块目标（__cmake_cxx_std_26 落在首个 C++26 目标所在目录），
# 导致 std::meta 缺失；同时需在三方依赖之后才能链接 qjs。
add_subdirectory(tools)


################################## 项目配置 ######################################
# ==================== 平台选项定义 ====================
# option(KWIK_USE_VULKAN "Enable Vulkan rendering backend" ON)
# option(KWIK_USE_SOFTWARE "Enable software rendering backend" ON)
# option(KWIK_USE_OPENGL "Enable OpenGL rendering backend" OFF)

# 跨包 C ABI / SDK 嵌入面（include/kwik/ 四头：c_bridge / kwikui_exports /
# bytecode_module / app_js）——被多包实现单元与 tools、SDK 消费者共用，
# 不归属单一包；包私有头已随包（element/src/svg_decoder.h、ext/g3d/impl/g3d_gltf.h）。
# 注意：packages_gen17/ 快照树是经典 include 链，cxx26 模块 TU 不得文本
# include（std 声明会挂进模块与 import std 冲突）——ext Props 成员表等
# 快照头只出现在源码的 cxx17 守卫段内，无需进 cxx26 include 域
include_directories(include)

# ── 第一方包（目录即 target）────────────────────────────────
# 全部 target 声明在 packages/<name>/CMakeLists.txt（模块接口在包根、实现在
# src/、安装规则随包）；此处一行挂载，创建序见 packages/CMakeLists.txt。
add_subdirectory(packages)
# 消费侧 JS 字节码函数（kwik_js）——随 SDK 安装给独立工程用（examples/external 式）
include(cmake/Bytecode.cmake)

# 构建选项：示例与测试目录解耦，可独立开关（golden/perf 另需 example 目标）
option(KWIK_BUILD_EXAMPLES "Build examples" ON)
option(KWIK_BUILD_TESTS "Build test targets (unit tests/probes/golden/perf)" ON)

option(KWIK_ENABLE_VALIDATION "Enable Vulkan validation layer" OFF)
if(KWIK_ENABLE_VALIDATION)
    target_compile_definitions(kwik_render PRIVATE KWIK_ENABLE_VALIDATION)
endif()

# 创建聚合库（可选）
add_library(kwik INTERFACE)
target_link_libraries(kwik INTERFACE
    kwik_utils
    kwik_core
    TernMath
    kwik_platform
    kwik_engine
    kwik_element
    kwik_render
    kwik_bridge
    kwik_event
    kwik_app
)
# 扩展库条件链接：KWIK_ENABLE_* 关闭或守卫未过时目标不存在则跳过（防 configure 报错）
foreach(_ext kwik_ext_video kwik_ext_chart kwik_ext_gauge kwik_ext_g3d kwik_ext_trend kwik_ext_codeeditor kwik_ext_texteditor)
    if(TARGET ${_ext})
        target_link_libraries(kwik INTERFACE ${_ext})
    endif()
endforeach()

# 示例 / 测试目录（任一项开启即进入 test/，内部再按选项分派目标）
if(KWIK_BUILD_EXAMPLES OR KWIK_BUILD_TESTS)
    # 须在顶层（或 add_subdirectory 之前）调用，ctest 才能发现子目录用例；
    # 始终调用以保证同一构建树从 TESTS=ON 切到 OFF 时刷新/清空旧 CTestTestfile
    enable_testing()
    add_subdirectory(test)
endif()


# 输出配置摘要
message(STATUS "========================================")
message(STATUS "Kwik-UI 模块化构建配置")
message(STATUS "========================================")
kwik_print_probes()
message(STATUS "核心模块: kwik_core")
message(STATUS "元素模块: kwik_element")
message(STATUS "平台模块: kwik_platform (${KWIK_PLATFORM_BACKEND})")
message(STATUS "渲染模块: kwik_render")
message(STATUS "  - Vulkan: ${KWIK_RENDER_VULKAN}")
message(STATUS "  - Desktop OpenGL 3.3: ${KWIK_RENDER_OPENGL}")
message(STATUS "  - Embedded GLES 3.0: ${KWIK_RENDER_GLES}")
message(STATUS "引擎模块: kwik_engine")
message(STATUS "聚合库: kwik")
message(STATUS "Examples: ${KWIK_BUILD_EXAMPLES}")
message(STATUS "Tests: ${KWIK_BUILD_TESTS}")
message(STATUS "========================================")

# ==================== 安装 / 导出 ====================
# ==================== 三方库头文件 ====================
install(FILES third_party/quickjs/quickjs.h DESTINATION include/quickjs)
install(DIRECTORY third_party/freetype/include/ DESTINATION include)
install(DIRECTORY third_party/harfbuzz/src/
    DESTINATION include/harfbuzz
    FILES_MATCHING PATTERN "*.h")
install(DIRECTORY third_party/nanosvg/src/
    DESTINATION include/nanosvg
    FILES_MATCHING PATTERN "*.h")
    
install(FILES
    "$<TARGET_FILE:qjs>"
    "$<TARGET_FILE:qjs-libc>"
    DESTINATION lib
)
# 跳过三方库编译时，补齐原本由上游 install 规则安装的静态库与生成头
kwik_install_thirdparty_artifacts()
# ==================== CMake Config ====================
include(CMakePackageConfigHelpers)
configure_package_config_file(
    cmake/KwiKUIConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfig.cmake
    INSTALL_DESTINATION share/cmake/kwik-ui
)
# 版本文件：find_package(kwik-ui <版>) 版本门；单一事实源 = project(VERSION)，
# 随 CHANGELOG 顶部版本演进，此处不得写死字面量
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/kwik-uiConfigVersion.cmake
    cmake/Bytecode.cmake
    DESTINATION share/cmake/kwik-ui
)
install(FILES
    include/kwik/app_js.h
    include/kwik/bytecode_module.h
    include/kwik/c_bridge.h
    include/kwik/kwikui_exports.h
    include/kwik/compat.h
    include/kwik/std_umbrella.h
    DESTINATION include/kwik
)

# ==================== 编译定义 ====================
# 如果存在 build 目录的 shaders 等需要保留，在此追加 install 规则


## 安装命令   cmake --install build --prefix build/install


