# ============================================================================
# cmake/KwikCxx17.cmake — cxx17 经典构建助手（KWIK_BUILD_STD=cxx17 时启用）
#
# 双构建设计（快照模式）：
#   - 唯一事实源是 packages/ 下的 .cppm/.cpp（C++26 modules）；cxx17 侧消费
#     packages_gen17/ 快照树（转译头/.gen.cpp + 代码生成表，随仓提交、禁手
#     改）。快照由 scripts/kwik_sync17.py 一条命令同步（转译 + 代码生成表），
#     开发者自选节奏：主线可多次变更后一次同步提交。
#   - 新鲜度纪律：本助手在 configure 期把源全量重生成到临时目录并与快照比
#     对，漂移即 FATAL（提示运行同步脚本）——防"主线已改、快照未跟"的静默
#     陈旧构建。
#   - Android/NDK 消费侧直接用 packages_gen17/（无需 Python/转译器）。
#
# 位置纪律：必须在根 CMakeLists 的 project() 之后、tools/Dependencies 之前
# 调用 kwik_cxx17_enter()，随后 return() —— 跳过 probes/-freflection/
# packages/tests/install（那些是 cxx26 主线专用面）。
# ============================================================================

# ── 进入 cxx17 模式：标准降档 + 关模块面 ────────────────────
# 根文件顶部为 cxx26 主线设的全局值（CXX_STANDARD 26 / IMPORT_STD /
# SCAN_FOR_MODULES）在 target 生成期取"当前"值，此处覆写即可全树生效。
macro(kwik_cxx17_enter)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
    set(CMAKE_CXX_MODULE_STD OFF)
    set(KWIK_GEN17 "${PROJECT_SOURCE_DIR}/packages_gen17" CACHE INTERNAL "cxx17 快照树根")
    message(STATUS "KWIK_BUILD_STD=cxx17 —— 经典构建（消费 packages_gen17 快照）")
endmacro()

# ── 新鲜度校验：源 → 临时目录全量重生成，与快照比对 ─────────
# 转译（kwik_transpile.py）与代码生成表（kwik_props_codegen.py）双跑；比对
# 经 git diff --no-index（克隆即有 git）。漂移 → FATAL 指引同步。
# 独立消费侧（examples/external17 等 add_subdirectory 嵌入者）快照即交付物，
# 无 Python/开发源时经 KWIK_CXX17_VERIFY=OFF 跳过。
macro(kwik_cxx17_verify)
    set(_kt_chk "${CMAKE_BINARY_DIR}/gen17_check")
    file(REMOVE_RECURSE "${_kt_chk}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DROOT=${PROJECT_SOURCE_DIR}"
            "-DOUT=${_kt_chk}"
            "-P" "${PROJECT_SOURCE_DIR}/scripts/kwik_transpile.cmake"
        RESULT_VARIABLE _kt_rc
        OUTPUT_VARIABLE _kt_out
        ERROR_VARIABLE  _kt_out
    )
    if(NOT _kt_rc EQUAL 0)
        message(FATAL_ERROR "kwik cxx17 转译失败 (rc=${_kt_rc})\n${_kt_out}")
    endif()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    execute_process(
        COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/scripts/kwik_props_codegen.py"
            "--root" "${PROJECT_SOURCE_DIR}"
            "--out" "${_kt_chk}"
        RESULT_VARIABLE _kt_rc2
        OUTPUT_VARIABLE _kt_out2
        ERROR_VARIABLE  _kt_out2
    )
    if(NOT _kt_rc2 EQUAL 0)
        message(FATAL_ERROR "kwik cxx17 代码生成表失败 (rc=${_kt_rc2})\n${_kt_out2}")
    endif()
    execute_process(
        COMMAND git diff --no-index --quiet "${KWIK_GEN17}" "${_kt_chk}"
        RESULT_VARIABLE _kt_diff
    )
    if(NOT _kt_diff EQUAL 0)
        message(FATAL_ERROR
            "packages_gen17 快照与 packages/ 源漂移——运行: python scripts/kwik_sync17.py")
    endif()
    file(REMOVE_RECURSE "${_kt_chk}")
    message(STATUS "${_kt_out}")
endmacro()

# ── 试点包 target：ternmath / utils ─────────────────────────
# 每个 gen TU 即一个自足经典编译单元（自身接口经规则② include 进来，
# std 头经规则④走 kwik/std_umbrella.h）；include 路径 = 快照树 + 仓库
# include/（std_umbrella.h / compat.h 所在）。
macro(kwik_cxx17_pilot)
    add_library(kwik17_ternmath STATIC
        "${KWIK_GEN17}/kwik/ternmath/src/ternmath.gen.cpp"
    )
    target_include_directories(kwik17_ternmath PUBLIC
        "${KWIK_GEN17}"
        "${PROJECT_SOURCE_DIR}/include"
    )
    target_compile_features(kwik17_ternmath PUBLIC cxx_std_17)

    add_library(kwik17_utils STATIC
        "${KWIK_GEN17}/kwik/utils/src/string_utils.gen.cpp"
    )
    target_include_directories(kwik17_utils PUBLIC
        "${KWIK_GEN17}"
        "${PROJECT_SOURCE_DIR}/include"
    )
    target_compile_features(kwik17_utils PUBLIC cxx_std_17)
endmacro()
