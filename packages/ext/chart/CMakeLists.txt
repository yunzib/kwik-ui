# packages/ext/chart/CMakeLists.txt — Chart 图表扩展（pie/line/bar，kwik.ext.chart；零第三方依赖）
option(KWIK_ENABLE_CHART "Build chart extension" ON)
if(NOT KWIK_ENABLE_CHART)
    return()
endif()

add_library(kwik_ext_chart)
target_sources(kwik_ext_chart
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/chart.cppm
    PRIVATE
        impl/chart.cpp
        impl/chart_renderers.cpp
        impl/bindings.cpp
)
target_link_libraries(kwik_ext_chart
    PRIVATE
        kwik_core
        kwik_element
        kwik_render
        kwik_bridge
        kwik_engine
        kwik_utils   # kwik_snprintf（C printf 桥在 utils；定义库须排在使用库之后）
        qjs
)
target_compile_definitions(kwik_ext_chart PRIVATE KWIK_EXT_CHART_MODULE)
# SDK 安装：零三方依赖，归档 + 模块接口即可消费
install(TARGETS kwik_ext_chart
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/chart
    ARCHIVE DESTINATION lib
)
