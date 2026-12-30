# packages/element/CMakeLists.txt — kwik_element（组件：元素 + 布局 + 动画三域合一）
#
# 三域同 target：元素（包根）、layout/（Flex/Grid/Stack/List/RadioGroup）、
# animation/（Easing/Animator/AnimationEngine）。FILE_SET 单 BASE_DIR
# （包根），子目录相对路径保持 → SDK 安装树 modules/element/{animation,layout}/
# 与 packages 化前逐字节一致。
add_library(kwik_element)

target_sources(kwik_element
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            typed_prop.cppm
            view.cppm
            clipboard_service.cppm
            selection.cppm
            rootview.cppm
            text.cppm
            button.cppm
            image.cppm
            input.cppm
            text_edit.cppm
            text_display.cppm
            text_search.cppm
            text_rich.cppm
            richtext.cppm
            radiobutton.cppm
            checkbox.cppm
            textarea.cppm
            dropdown.cppm
            slider.cppm
            progressbar.cppm
            switch.cppm
            line.cppm
            spinner.cppm
            table.cppm
            tabs.cppm
            g2d.cppm
            expansion.cppm
            theme_provider.cppm
            table_data_source.cppm
            stack_index.cppm
            layer_stack.cppm
            layer_view.cppm
            scroll_view.cppm
            scroll_physics.cppm
            tree_menu.cppm
            lazy_list_source.cppm
            lazy_list.cppm
            keyboard.cppm
            datepicker.cppm
            progressring.cppm
            spinbox.cppm
            element_type.cppm

            layout/flex_layout.cppm
            layout/grid_layout.cppm
            layout/container_props_bus.cppm
            layout/out_of_flow.cppm
            layout/stack_layout.cppm
            layout/list_layout.cppm
            layout/radio_group.cppm

            animation/easing.cppm
            animation/animator.cppm
            animation/animation_engine.cppm
    PRIVATE
        src/view.cpp
        src/rootview.cpp
        src/text.cpp
        src/button.cpp
        src/image.cpp
        src/stb_image_impl.cpp
        src/svg_decoder.cpp
        src/input.cpp
        src/text_edit.cpp
        src/text_display.cpp
        src/text_rich.cpp
        src/text_search.cpp
        src/richtext.cpp
        src/radiobutton.cpp
        src/checkbox.cpp
        src/textarea.cpp
        src/dropdown.cpp
        src/slider.cpp
        src/progressbar.cpp
        src/switch.cpp
        src/line.cpp
        src/spinner.cpp
        src/table.cpp
        src/clipboard_service.cpp
        src/tabs.cpp
        src/g2d.cpp
        src/expansion.cpp
        src/theme_provider.cpp
        src/stack_index.cpp
        src/layer_stack.cpp
        src/layer_view.cpp
        src/scroll_view.cpp
        src/scroll_physics.cpp
        src/tree_menu.cpp
        src/lazy_list.cpp
        src/keyboard.cpp
        src/datepicker.cpp
        src/progressring.cpp
        src/spinbox.cpp
        src/element_type.cpp

        src/layout/flex_layout.cpp
        src/layout/grid_layout.cpp
        src/layout/container_props_bus.cpp
        src/layout/out_of_flow.cpp
        src/layout/stack_layout.cpp
        src/layout/list_layout.cpp
        src/layout/radio_group.cpp

        src/animation/easing.cpp
        src/animation/animator.cpp
        src/animation/animation_engine.cpp
)

target_link_libraries(kwik_element
    PRIVATE
        kwik_core
        kwik_render
        TernMath
        kwik_stb        # stb_image.h 快照（third_party/stb，INTERFACE include）
        nanosvg
        nanosvgrast
)

target_include_directories(kwik_element
    PRIVATE
        ${PROJECT_SOURCE_DIR}/third_party/nanosvg/src
        ${PROJECT_SOURCE_DIR}/include
)

target_compile_definitions(kwik_element PRIVATE KWIK_ELEMENT_MODULE)

install(TARGETS kwik_element
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/element
    ARCHIVE DESTINATION lib
)
