# packages/utils/CMakeLists.txt — kwik_utils（目录即 target）
add_library(kwik_utils)

target_sources(kwik_utils
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            utils.cppm
            string_utils.cppm
    PRIVATE
        src/string_utils.cpp
        # C printf 族桥（经典编译 TU）：std 模块不导出 C 函数 using 声明，
        # 模块 TU 经 kwik/c_bridge.h 的 extern "C" 声明调用（见头注释）
        src/c_printf_bridge.cpp
)

target_compile_definitions(kwik_utils PRIVATE KWIK_UTILS_MODULE)

install(TARGETS kwik_utils
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/utils
    ARCHIVE DESTINATION lib
)
