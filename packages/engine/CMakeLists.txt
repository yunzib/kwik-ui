# packages/engine/CMakeLists.txt — kwik_engine（JS 引擎桥接：QuickJS 运行时/上下文/Channel）
add_library(kwik_engine)

target_sources(kwik_engine
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            quickjs_runtime.cppm
            quickjs_context.cppm
            js_value.cppm
            state_binding.cppm
            channel.cppm
            vm_callbacks.cppm
    PRIVATE
        src/quickjs_runtime.cpp
        src/quickjs_context.cpp
        src/js_value.cpp
        src/state_binding.cpp
        src/channel.cpp
        src/vm_callbacks.cpp
)

target_link_libraries(kwik_engine
    PRIVATE
        kwik_core
        qjs
        qjs-libc
)

target_compile_definitions(kwik_engine PRIVATE KWIK_ENGINE_MODULE)

install(TARGETS kwik_engine
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/engine
    ARCHIVE DESTINATION lib
)
