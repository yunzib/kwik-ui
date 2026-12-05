# packages/event/CMakeLists.txt — kwik_event（目录即 target）
add_library(kwik_event)

target_sources(kwik_event
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            event.cppm
    PRIVATE
        src/event.cpp
)

target_link_libraries(kwik_event PRIVATE kwik_core)

target_compile_definitions(kwik_event PRIVATE KWIK_EVENT_MODULE)

install(TARGETS kwik_event
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/event
    ARCHIVE DESTINATION lib
)
