# cmake/Dependencies.cmake — 三方依赖统一引入入口
#
# 纪律：
#   1) 全部三方库为快照内嵌（源码随主仓 git 分发），目录缺失即报错
#   2) 新增三方依赖必须在本文件登记，禁止在其它文件 add_subdirectory(third_party/*)
#   3) 快照源码已含 patches/<lib>/ 全部补丁；升级走 scripts/vendor_update.ps1
#      （唯一升级入口；README 是唯一登记簿，Version 行由脚本自动写回）
#   4) FFmpeg 为 configure+make 型特殊构建，构建驱动独立于 FFmpeg.cmake，
#      由本文件统一 include（入口唯一，管理一致）
#
# ── 新增三方库 SOP（照单打勾）──────────────────────────────
#   □ third_party/<lib>/        克隆/提取上游子集（提取规则 = vendor_update.ps1 $Rules 一行）
#   □ patches/<lib>/*.patch     如需改上游（脚本升级时 --3way 重放）
#   □ scripts/vendor_update.ps1 $Rules 登记一行（URL 模板 + Keep）
#   □ third_party/README.md     登记：Upstream / Version / License / 用途
#   □ 本文件                    守卫 foreach 加名 + add_subdirectory + 必要的 option/接线
#   □ 消费侧                    需要它的 packages/*/CMakeLists.txt 自行 target_link_libraries
#   □ cmake/KwiKUIConfig.cmake.in  若 SDK 消费者需要（stub 目标 / include 路径 / 归档保序）
#
# ── 快照库守卫：目录缺失即报错（防静默残缺）──────────────────
foreach(_lib IN ITEMS quickjs freetype harfbuzz nanosvg simdjson FFmpeg fastgltf msdfgen)
    if(NOT EXISTS ${PROJECT_SOURCE_DIR}/third_party/${_lib})
        message(FATAL_ERROR
            "third_party/${_lib} 缺失：快照库随主仓克隆分发，请检查克隆完整性"
            "（git status / 重新 git clone）")
    endif()
endforeach()

# ── 当前构建目录产物检测：有产物就跳过三方库编译，没有才编 ────
# 三方源码基本不变，只按当前构建目录（不是跨构建树共享缓存）检测产物：
# 全部静态库存在即直接用 IMPORTED target 接入；缺任意一个则走原
# add_subdirectory 路径增量补齐。强制重编传 -DKWIK_FORCE_REBUILD_THIRDPARTY=ON
# （configure 时删除当前目录下的三方产物，本次生效后自动复位）。
option(KWIK_FORCE_REBUILD_THIRDPARTY
    "强制重新编译当前构建目录下的三方库（使用后自动复位）" OFF)

# 产物路径与上游输出规则对齐：quickjs/freetype/harfbuzz/nanosvg/fastgltf
# 均在构建树 third_party/<lib>/ 下；simdjson 目标定义在根 CMake，产物落在构建根。
set(_kwik_tp_prefix "${CMAKE_STATIC_LIBRARY_PREFIX}")
set(_kwik_tp_suffix "${CMAKE_STATIC_LIBRARY_SUFFIX}")
# freetype/CMakeLists.txt 会设置 CMAKE_DEBUG_POSTFIX=d（仅 Debug 档带 d）
set(_kwik_tp_ft_postfix "")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_kwik_tp_ft_postfix "d")
endif()
set(_kwik_tp_lib_qjs
    "${CMAKE_BINARY_DIR}/third_party/quickjs/${_kwik_tp_prefix}qjs${_kwik_tp_suffix}")
set(_kwik_tp_lib_qjs_libc
    "${CMAKE_BINARY_DIR}/third_party/quickjs/${_kwik_tp_prefix}qjs-libc${_kwik_tp_suffix}")
set(_kwik_tp_lib_freetype
    "${CMAKE_BINARY_DIR}/third_party/freetype/${_kwik_tp_prefix}freetype${_kwik_tp_ft_postfix}${_kwik_tp_suffix}")
set(_kwik_tp_lib_harfbuzz
    "${CMAKE_BINARY_DIR}/third_party/harfbuzz/${_kwik_tp_prefix}harfbuzz${_kwik_tp_suffix}")
set(_kwik_tp_lib_harfbuzz_raster
    "${CMAKE_BINARY_DIR}/third_party/harfbuzz/${_kwik_tp_prefix}harfbuzz-raster${_kwik_tp_suffix}")
set(_kwik_tp_lib_harfbuzz_vector
    "${CMAKE_BINARY_DIR}/third_party/harfbuzz/${_kwik_tp_prefix}harfbuzz-vector${_kwik_tp_suffix}")
set(_kwik_tp_lib_harfbuzz_gpu
    "${CMAKE_BINARY_DIR}/third_party/harfbuzz/${_kwik_tp_prefix}harfbuzz-gpu${_kwik_tp_suffix}")
set(_kwik_tp_lib_nanosvg
    "${CMAKE_BINARY_DIR}/third_party/nanosvg/${_kwik_tp_prefix}nanosvg${_kwik_tp_suffix}")
set(_kwik_tp_lib_nanosvgrast
    "${CMAKE_BINARY_DIR}/third_party/nanosvg/${_kwik_tp_prefix}nanosvgrast${_kwik_tp_suffix}")
set(_kwik_tp_lib_simdjson
    "${CMAKE_BINARY_DIR}/${_kwik_tp_prefix}simdjson${_kwik_tp_suffix}")
set(_kwik_tp_lib_fastgltf
    "${CMAKE_BINARY_DIR}/third_party/fastgltf/${_kwik_tp_prefix}fastgltf${_kwik_tp_suffix}")
# generated 头同样纳入产物门：缺失时不能直接构造 IMPORTED target
set(_kwik_tp_need_files
    "${_kwik_tp_lib_qjs}"
    "${_kwik_tp_lib_qjs_libc}"
    "${_kwik_tp_lib_freetype}"
    "${CMAKE_BINARY_DIR}/third_party/freetype/include/freetype/config/ftconfig.h"
    "${_kwik_tp_lib_harfbuzz}"
    "${_kwik_tp_lib_harfbuzz_raster}"
    "${_kwik_tp_lib_harfbuzz_vector}"
    "${_kwik_tp_lib_harfbuzz_gpu}"
    "${CMAKE_BINARY_DIR}/third_party/harfbuzz/src/hb-features.h"
    "${_kwik_tp_lib_nanosvg}"
    "${_kwik_tp_lib_nanosvgrast}"
    "${_kwik_tp_lib_simdjson}"
    "${_kwik_tp_lib_fastgltf}")

# 强制重编：清除当前构建目录下的三方产物（不碰源码/不碰其他构建目录）
set(_kwik_tp_force_rebuild "${KWIK_FORCE_REBUILD_THIRDPARTY}")
if(_kwik_tp_force_rebuild)
    message(STATUS "三方依赖：强制重新编译，清除 ${CMAKE_BINARY_DIR} 下已有产物")
    file(REMOVE_RECURSE "${CMAKE_BINARY_DIR}/third_party")
    file(REMOVE "${_kwik_tp_lib_simdjson}")
    file(REMOVE_RECURSE "${CMAKE_BINARY_DIR}/CMakeFiles/simdjson.dir")
    # 一次性开关：复位避免后续每次 configure 都重复删除/重编
    set(KWIK_FORCE_REBUILD_THIRDPARTY OFF CACHE BOOL
        "强制重新编译当前构建目录下的三方库（使用后自动复位）" FORCE)
endif()

set(_kwik_tp_have_products TRUE)
if(CMAKE_CONFIGURATION_TYPES OR _kwik_tp_force_rebuild)
    # 多配置生成器产物路径带配置子目录，保守起见直接走源码构建
    set(_kwik_tp_have_products FALSE)
endif()
if(_kwik_tp_have_products)
    foreach(_kwik_tp_file IN LISTS _kwik_tp_need_files)
        if(NOT EXISTS "${_kwik_tp_file}")
            set(_kwik_tp_have_products FALSE)
            break()
        endif()
    endforeach()
endif()

set(KWIK_THIRDPARTY_SKIPPED OFF)
if(_kwik_tp_have_products)
    # ── 有产物：跳过 add_subdirectory，构造等价的 IMPORTED targets ──
    set(KWIK_THIRDPARTY_SKIPPED ON)
    message(STATUS "三方依赖：检测到当前构建目录已有产物，跳过编译（强制重编：-DKWIK_FORCE_REBUILD_THIRDPARTY=ON）")

    # stb：头文件库（INTERFACE）
    add_library(kwik_stb INTERFACE)
    target_include_directories(kwik_stb INTERFACE ${PROJECT_SOURCE_DIR}/third_party/stb)

    # quickjs 原 CMake 的 PUBLIC 链接面（m / dl / Threads）需原样带出
    set(_kwik_qjs_public_libs "")
    if(NOT WIN32)
        list(APPEND _kwik_qjs_public_libs m)
    endif()
    list(APPEND _kwik_qjs_public_libs ${CMAKE_DL_LIBS})
    find_package(Threads)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "WASI")
        list(APPEND _kwik_qjs_public_libs ${CMAKE_THREAD_LIBS_INIT})
    endif()

    # IMPORTED target 的 include 默认按 -isystem 传递；显式关闭以保持与源码
    # target 相同的 -I 语义（避免告警可见性与头文件搜索行为差异）
    add_library(qjs STATIC IMPORTED GLOBAL)
    set_target_properties(qjs PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_qjs}"
        IMPORTED_NO_SYSTEM TRUE
        INTERFACE_INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party/quickjs"
        INTERFACE_LINK_LIBRARIES "${_kwik_qjs_public_libs}")

    add_library(qjs-libc STATIC IMPORTED GLOBAL)
    set_target_properties(qjs-libc PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_qjs_libc}"
        INTERFACE_LINK_LIBRARIES "${_kwik_qjs_public_libs};qjs")

    # freetype：include 面与原 target 一致（构建目录生成头在前，源码头在后）
    add_library(freetype STATIC IMPORTED GLOBAL)
    set_target_properties(freetype PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_freetype}"
        IMPORTED_NO_SYSTEM TRUE
        INTERFACE_INCLUDE_DIRECTORIES
            "${CMAKE_BINARY_DIR}/third_party/freetype/include;${PROJECT_SOURCE_DIR}/third_party/freetype/include"
        INTERFACE_LINK_LIBRARIES "$<LINK_ONLY:harfbuzz>")

    # harfbuzz：PUBLIC freetype（与上游 CMake 接线一致）
    add_library(harfbuzz STATIC IMPORTED GLOBAL)
    set_target_properties(harfbuzz PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_harfbuzz}"
        IMPORTED_NO_SYSTEM TRUE
        INTERFACE_INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party/harfbuzz/src"
        INTERFACE_LINK_LIBRARIES "freetype")

    # harfbuzz 附加产物目标（上游默认 HB_BUILD_RASTER/VECTOR/GPU=ON）
    add_library(harfbuzz-raster STATIC IMPORTED GLOBAL)
    set_target_properties(harfbuzz-raster PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_harfbuzz_raster}"
        INTERFACE_LINK_LIBRARIES "harfbuzz")
    add_library(harfbuzz-vector STATIC IMPORTED GLOBAL)
    set_target_properties(harfbuzz-vector PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_harfbuzz_vector}"
        INTERFACE_LINK_LIBRARIES "harfbuzz")
    add_library(harfbuzz-gpu STATIC IMPORTED GLOBAL)
    set_target_properties(harfbuzz-gpu PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_harfbuzz_gpu}"
        INTERFACE_LINK_LIBRARIES "harfbuzz")

    # nanosvg / nanosvgrast：原 target 的 include 仅 INSTALL_INTERFACE（构建期由
    # 消费方显式加源码路径），这里只保留链接面；nanosvg PUBLIC 链 libm
    find_library(_kwik_tp_math_library m)
    add_library(nanosvg STATIC IMPORTED GLOBAL)
    set_target_properties(nanosvg PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_nanosvg}")
    if(_kwik_tp_math_library)
        set_property(TARGET nanosvg APPEND PROPERTY
            INTERFACE_LINK_LIBRARIES "${_kwik_tp_math_library}")
    endif()
    add_library(nanosvgrast STATIC IMPORTED GLOBAL)
    set_target_properties(nanosvgrast PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_nanosvgrast}"
        INTERFACE_LINK_LIBRARIES "nanosvg")

    # simdjson：头路径 + 别名与原定义一致
    add_library(simdjson STATIC IMPORTED GLOBAL)
    set_target_properties(simdjson PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_simdjson}"
        IMPORTED_NO_SYSTEM TRUE
        INTERFACE_INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party/simdjson")
    add_library(simdjson::simdjson ALIAS simdjson)

    # fastgltf：PUBLIC 宏/头路径/C++17 特性与上游 target 一致；
    # simdjson 为 PRIVATE 依赖，静态库经 LINK_ONLY 传递
    add_library(fastgltf STATIC IMPORTED GLOBAL)
    set_target_properties(fastgltf PROPERTIES
        IMPORTED_LOCATION "${_kwik_tp_lib_fastgltf}"
        IMPORTED_NO_SYSTEM TRUE
        INTERFACE_INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/third_party/fastgltf/include"
        INTERFACE_LINK_LIBRARIES "$<LINK_ONLY:simdjson::simdjson>"
        INTERFACE_COMPILE_FEATURES "cxx_std_17"
        INTERFACE_COMPILE_DEFINITIONS
            "FASTGLTF_USE_CUSTOM_SMALLVECTOR=0;FASTGLTF_DISABLE_CUSTOM_MEMORY_POOL=0;FASTGLTF_USE_64BIT_FLOAT=0;FASTGLTF_ENABLE_KHR_IMPLICIT_SHAPES=0;FASTGLTF_ENABLE_KHR_PHYSICS_RIGID_BODIES=0")
    add_library(fastgltf::fastgltf ALIAS fastgltf)
else()
    # ── 无产物（或强制重编）：正常引入并编译三方库 ──
    message(STATUS "三方依赖：当前构建目录未检测到完整产物，编译三方库")

    # ── quickjs：JS 引擎（target: qjs / qjs-libc，被 App/Bridge/Engine 引用）──
    set(QJS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    # quickjs 上游 CMake 对每个 target 追加 _WIN32_WINNT=0x0601；根目录全局注入的
    # _WIN32_WINNT=0x0A00 会与它同时出现在命令行，触发每条编译命令 redefined 警告。
    # 引入前临时摘掉父目录 Windows 版本宏、子目录结束立即恢复：quickjs 维持自身
    # Win7 基线，第一方目标继续继承根目录的 Win10 基线。
    if(WIN32)
        get_directory_property(_kwik_saved_compile_defs COMPILE_DEFINITIONS)
        set(_kwik_qjs_compile_defs ${_kwik_saved_compile_defs})
        list(FILTER _kwik_qjs_compile_defs EXCLUDE REGEX "^(_WIN32_WINNT|WINVER)=")
        set_property(DIRECTORY PROPERTY COMPILE_DEFINITIONS ${_kwik_qjs_compile_defs})
    endif()
    add_subdirectory(third_party/quickjs)
    if(WIN32)
        set_property(DIRECTORY PROPERTY COMPILE_DEFINITIONS ${_kwik_saved_compile_defs})
        unset(_kwik_saved_compile_defs)
        unset(_kwik_qjs_compile_defs)
    endif()

    # ── freetype：字体光栅化（裁剪全部可选外部依赖，harfbuzz 由下方接线）──
    set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "")
    set(FT_DISABLE_ZLIB     ON CACHE BOOL "")
    set(FT_DISABLE_BZIP2    ON CACHE BOOL "")
    set(FT_DISABLE_PNG      ON CACHE BOOL "")
    set(FT_DISABLE_BROTLI   ON CACHE BOOL "")
    add_subdirectory(third_party/freetype)

    # ── harfbuzz：文本整形（关闭 utils/subset 附加产物）────────────
    set(HB_BUILD_UTILS OFF CACHE BOOL "")
    set(HB_BUILD_SUBSET OFF CACHE BOOL "")
    add_subdirectory(third_party/harfbuzz)

    # ── freetype ↔ harfbuzz 接线（原根 CMakeLists.txt:116-120 原样迁入）──
    target_link_libraries(freetype PRIVATE harfbuzz)
    target_compile_definitions(freetype PRIVATE
        FT_CONFIG_OPTION_USE_HARFBUZZ
        FT_CONFIG_OPTION_SUBPIXEL_RENDERING
    )

    # ── stb：头文件库（仅 stb_image.h），INTERFACE 目标取代全局 include_directories ──
    add_library(kwik_stb INTERFACE)
    target_include_directories(kwik_stb INTERFACE ${PROJECT_SOURCE_DIR}/third_party/stb)

    # ── simdjson：fastgltf 的 JSON 后端。
    #    必须在 add_subdirectory(fastgltf) 之前定义——
    #    fastgltf/cmake/dependencies.cmake:4 检测到 TARGET 存在即跳过下载，
    set(SIMDJSON_TARGET_VERSION "4.6.2")
    add_library(simdjson STATIC third_party/simdjson/simdjson.cpp)
    target_include_directories(simdjson PUBLIC ${PROJECT_SOURCE_DIR}/third_party/simdjson)
    add_library(simdjson::simdjson ALIAS simdjson)

    # ── nanosvg：SVG 解码（targets: nanosvg / nanosvgrast，由快照内上游 CMake 定义）──
    add_subdirectory(third_party/nanosvg)

    # ── fastgltf：glTF 加载（G3D 扩展专用；simdjson target 已就绪 → 零联网）──
    set(FASTGLTF_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/fastgltf)
endif()

# 跳过编译时上游 install 规则未注册：由根 / cxx17 安装段调用本函数补齐
# 三方静态库与生成头（存在产物时这些文件必然在构建目录内）。
function(kwik_install_thirdparty_artifacts)
    if(NOT KWIK_THIRDPARTY_SKIPPED)
        return()
    endif()
    install(FILES
        "$<TARGET_FILE:freetype>"
        "$<TARGET_FILE:harfbuzz>"
        "$<TARGET_FILE:harfbuzz-raster>"
        "$<TARGET_FILE:harfbuzz-vector>"
        "$<TARGET_FILE:harfbuzz-gpu>"
        "$<TARGET_FILE:nanosvg>"
        "$<TARGET_FILE:nanosvgrast>"
        "$<TARGET_FILE:fastgltf>"
        "$<TARGET_FILE:simdjson>"
        DESTINATION lib)
    # freetype 生成配置头 + 源码头 → include/freetype2（与上游 install 同布局）
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/freetype/include/"
            DESTINATION include/freetype2
            PATTERN "ftconfig.h" EXCLUDE
            PATTERN "ftoption.h" EXCLUDE)
    install(FILES
        "${CMAKE_BINARY_DIR}/third_party/freetype/include/freetype/config/ftconfig.h"
        "${CMAKE_BINARY_DIR}/third_party/freetype/include/freetype/config/ftoption.h"
        DESTINATION include/freetype2/freetype/config)
    # harfbuzz 生成特性头（其余头由现有 install(DIRECTORY) 规则安装）
    install(FILES "${CMAKE_BINARY_DIR}/third_party/harfbuzz/src/hb-features.h"
            DESTINATION include/harfbuzz)
endfunction()

# ── FFmpeg：configure+make 型构建（驱动逻辑独立成文件，入口仍在本文件）──
include(${CMAKE_CURRENT_LIST_DIR}/FFmpeg.cmake)