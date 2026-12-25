# packages/core/CMakeLists.txt — kwik_core（目录即 target：模块接口在包根，实现单元在 src/）
add_library(kwik_core)

target_sources(kwik_core
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            types.cppm
            constraints.cppm
            log.cppm
            task_queue.cppm
            thread_pool.cppm
            coroutine.cppm
            scheduler.cppm
            props.cppm
            props_compare.cppm
            prop_meta.cppm
            timer.cppm
            wakeup.cppm
            path.cppm
            color_parser.cppm
            theme.cppm
            binding.cppm
            input_session.cppm
            ring_geom.cppm
            data_source.cppm
            series_math.cppm
            keys.cppm
    PRIVATE
        src/props.cpp
        src/log.cpp
        src/scheduler.cpp
        src/path.cpp
        src/color_parser.cpp
        src/theme.cpp
        src/wakeup.cpp
        src/keys.cpp
)

target_compile_definitions(kwik_core PRIVATE KWIK_CORE_MODULE)

# SDK 安装：模块接口按包名落 share/kwik-ui/modules/core（与 packages 化前逐字节一致）
install(TARGETS kwik_core
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/core
    ARCHIVE DESTINATION lib
)
