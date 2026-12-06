# ============================================================================
# scripts/kwik_transpile.cmake — 转译器 CMake 入口（薄封装）
#
# 用法（构建期自动调，也可手动）:
#   cmake -DROOT=<仓库根> -DOUT=<生成根> -P scripts/kwik_transpile.cmake
#
# 实现本体在 kwik_transpile.py（规则/映射/自检详见其文件头注释）。
# 经此入口调用以便构建系统集成统一（find Python 一次即可），规则演进
# 不再触碰 CMake 侧。
# ============================================================================

get_filename_component(_KT_DIR "${CMAKE_CURRENT_LIST_FILE}" DIRECTORY)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(_KT_SCRIPT "${_KT_DIR}/kwik_transpile.py")
if(NOT EXISTS "${_KT_SCRIPT}")
    message(FATAL_ERROR "kwik_transpile: 脚本缺失: ${_KT_SCRIPT}")
endif()

execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${_KT_SCRIPT}" --root "${ROOT}" --out "${OUT}"
    RESULT_VARIABLE _KT_RC
)
if(NOT _KT_RC EQUAL 0)
    message(FATAL_ERROR "kwik_transpile: 转译失败 (rc=${_KT_RC})")
endif()
