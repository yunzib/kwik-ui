# ============================================================================
# packages/ternmath/CMakeLists.txt — 3D 数学库 (TernMath)
#
# C++ 模块库, 提供 `TernMath` 模块 (import TernMath;)。
# 替代原 kwik_matx (include/matx/matx.h + src/matx/matx.cpp) — 去除命名空间。
# ============================================================================
add_library(TernMath)

target_sources(TernMath
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            ternmath.cppm
    PRIVATE
        src/ternmath.cpp
)

install(TARGETS TernMath
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ternmath
    ARCHIVE DESTINATION lib
)
