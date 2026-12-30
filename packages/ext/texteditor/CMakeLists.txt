# packages/ext/texteditor/CMakeLists.txt — TextEditor 富文本/文档编辑扩展（独立元素，kwik.ext.texteditor）
# 默认 OFF：核心/最小 SDK 不链接；完整示例/发行版按需 -DKWIK_ENABLE_TEXTEDITOR=ON
option(KWIK_ENABLE_TEXTEDITOR "Build rich text editor extension" OFF)
if(NOT KWIK_ENABLE_TEXTEDITOR)
    return()
endif()

add_library(kwik_ext_texteditor)
target_sources(kwik_ext_texteditor
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/texteditor.cppm
    PRIVATE
        impl/texteditor.cpp
        impl/bindings.cpp
)
target_link_libraries(kwik_ext_texteditor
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
target_compile_definitions(kwik_ext_texteditor PRIVATE KWIK_EXT_TEXTEDITOR_MODULE)
# SDK 安装：零三方依赖，归档 + 模块接口即可消费
install(TARGETS kwik_ext_texteditor
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/texteditor
    ARCHIVE DESTINATION lib
)
