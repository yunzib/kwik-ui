# packages/bridge/CMakeLists.txt — kwik_bridge（声明式桥：JS props/元素解析/绑定/事件适配）
add_library(kwik_bridge)

target_sources(kwik_bridge
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            props_parser.cppm
            props_reflect.cppm    # C++26 反射桥（纯模板，无 .cpp；-freflection 随 GNU）
            element_parser.cppm
            prop_bus.cppm
            binding_registry.cppm
            bindings.cppm
            host_state.cppm
            host_prop.cppm
            theme_bridge.cppm
            event_adapter.cppm
            js_table_data_source.cppm
            js_lazy_list_source.cppm
            element_spec.cppm
            g2d.cppm
            expansion.cppm
            value_bridge.cppm
            host_source.cppm
            host_lazy_list_source.cppm
    PRIVATE
        src/props_parser.cpp
        src/element_parser.cpp
        src/prop_bus.cpp
        src/binding_registry.cpp
        src/expr_runtime.cpp
        src/bindings.cpp
        src/host_state.cpp
        src/host_prop.cpp
        src/theme_bridge.cpp
        src/event_adapter.cpp
        src/js_table_data_source.cpp
        src/js_lazy_list_source.cpp
        src/host_lazy_list_source.cpp
        src/element_spec.cpp
        src/g2d.cpp
        src/expansion.cpp
)

target_link_libraries(kwik_bridge
    PRIVATE
        kwik_core       # Color, Size, Rect, EdgeInsets, Shadow
        kwik_element    # View, ViewProps, BorderStyle
        kwik_engine     # JSValueRef
        qjs
)

# C++26 静态反射（P2996）仅 GCC16 支持，且需 -freflection 显式开启；
# PUBLIC——import 本模块者（模板实例化含 splice）也需要该旗标。
# 不放全局：三方目标（harfbuzz 自设低标准）会被全局旗标打崩
target_compile_options(kwik_bridge
    PUBLIC "$<$<CXX_COMPILER_ID:GNU>:-freflection>")

target_compile_definitions(kwik_bridge PRIVATE KWIK_BRIDGE_MODULE)

install(TARGETS kwik_bridge
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/bridge
    ARCHIVE DESTINATION lib
)
