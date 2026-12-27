# packages/ext/richtext/CMakeLists.txt — TextEditor 富文本/文档编辑扩展（独立元素，kwik.ext.richtext）
# 默认 OFF：核心/最小 SDK 不链接；完整示例/发行版按需 -DKWIK_ENABLE_RICHTEXT=ON
option(KWIK_ENABLE_RICHTEXT "Build rich text editor extension" OFF)
if(NOT KWIK_ENABLE_RICHTEXT)
    return()
endif()

add_library(kwik_ext_richtext)
target_sources(kwik_ext_richtext
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/richtext.cppm
    PRIVATE
        impl/richtext.cpp
        impl/bindings.cpp
)
target_link_libraries(kwik_ext_richtext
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
target_compile_definitions(kwik_ext_richtext PRIVATE KWIK_EXT_RICHTEXT_MODULE)
# SDK 安装：零三方依赖，归档 + 模块接口即可消费
install(TARGETS kwik_ext_richtext
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/richtext
    ARCHIVE DESTINATION lib
)
