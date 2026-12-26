# packages/ext/trend/CMakeLists.txt — Trend 实时趋势扩展（独立元素，kwik.ext.trend）
option(KWIK_ENABLE_TREND "Build trend extension" ON)
if(NOT KWIK_ENABLE_TREND)
    return()
endif()

add_library(kwik_ext_trend)
target_sources(kwik_ext_trend
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/trend.cppm
    PRIVATE
        impl/trend.cpp
        impl/bindings.cpp
)
target_link_libraries(kwik_ext_trend
    PRIVATE
        kwik_core
        kwik_element
        kwik_render
        kwik_bridge
        kwik_engine
        kwik_event
        kwik_utils   # kwik_snprintf（C printf 桥在 utils；定义库须排在使用库之后）
        qjs
)
target_compile_definitions(kwik_ext_trend PRIVATE KWIK_EXT_TREND_MODULE)
# SDK 安装：零三方依赖，归档 + 模块接口即可消费
install(TARGETS kwik_ext_trend
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/trend
    ARCHIVE DESTINATION lib
)
