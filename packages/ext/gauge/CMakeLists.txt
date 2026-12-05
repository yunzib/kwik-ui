# packages/ext/gauge/CMakeLists.txt — Gauge 仪表盘扩展（独立元素，kwik.ext.gauge）
option(KWIK_ENABLE_GAUGE "Build gauge extension" ON)
if(NOT KWIK_ENABLE_GAUGE)
    return()
endif()

add_library(kwik_ext_gauge)
target_sources(kwik_ext_gauge
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/gauge.cppm
    PRIVATE
        impl/gauge.cpp
        impl/bindings.cpp
)
target_link_libraries(kwik_ext_gauge
    PRIVATE
        kwik_core
        kwik_element
        kwik_render
        kwik_bridge
        kwik_engine
        kwik_utils   # kwik_snprintf（C printf 桥在 utils；定义库须排在使用库之后）
        qjs
)
target_compile_definitions(kwik_ext_gauge PRIVATE KWIK_EXT_GAUGE_MODULE)
# SDK 安装：零三方依赖，归档 + 模块接口即可消费
install(TARGETS kwik_ext_gauge
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/gauge
    ARCHIVE DESTINATION lib
)
