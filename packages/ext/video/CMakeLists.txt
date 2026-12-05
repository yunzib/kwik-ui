# packages/ext/video/CMakeLists.txt — Video 视频扩展（kwik.ext.video）
#
# FFmpeg 联动：选项（KWIK_ENABLE_VIDEO / KWIK_VIDEO_FFMPEG）与后端探测
# （KWIK_HAVE_FFMPEG）声明在 cmake/FFmpeg.cmake（经 Dependencies.cmake 引入，
# 先于本包执行）——本包只消费 cache 变量：有 FFmpeg 则编入 player.cpp 并
# 链接五件套导入目标，否则自动降级 Null 播放器。
option(KWIK_ENABLE_VIDEO "Build video extension" ON)
if(NOT KWIK_ENABLE_VIDEO)
    return()
endif()

add_library(kwik_ext_video)
target_sources(kwik_ext_video
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/video.cppm
    PRIVATE
        impl/video.cpp
        impl/bindings.cpp
)
if(KWIK_HAVE_FFMPEG)
    # FFmpeg 播放器单实现单元（会话线程/时钟/视频帧出口/音频预留同处）
    target_sources(kwik_ext_video PRIVATE impl/ffmpeg/player.cpp)
    # GNU ld 归档单遍扫描：依赖者在前、被依赖者在后（lld-link 会重扫，
    # 旧序在 Clang 下无感；avutil 是 swscale/avcodec 的被依赖方须殿后）
    target_link_libraries(kwik_ext_video PRIVATE
        ff_avformat ff_avcodec ff_swscale ff_swresample ff_avutil)
    add_dependencies(kwik_ext_video ffmpeg_ext)
    target_compile_definitions(kwik_ext_video PRIVATE KWIK_VIDEO_FFMPEG=1)
endif()
target_link_libraries(kwik_ext_video
    PRIVATE
        kwik_core
        kwik_element
        kwik_render
        kwik_bridge
        kwik_engine
        kwik_utils   # kwik_snprintf（C printf 桥在 utils；GNU ld 归档单遍扫描要求定义库排在使用库之后）
        qjs
)
target_compile_definitions(kwik_ext_video PRIVATE KWIK_EXT_VIDEO_MODULE)
# SDK 安装：归档 + 模块接口（消费侧 kwik-ui_MODULE_FILES glob 递归，
# 落到 modules/ext/video/ 即可 import kwik.ext.video）
install(TARGETS kwik_ext_video
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/video
    ARCHIVE DESTINATION lib
)
if(KWIK_HAVE_FFMPEG)
    # FFmpeg 五件套随扩展入库（归档 ~42MB；GNU ld 按符号拉取，
    # 不用 Video 的消费者零成本）
    install(FILES
        "$<TARGET_FILE:ff_avformat>"
        "$<TARGET_FILE:ff_avcodec>"
        "$<TARGET_FILE:ff_swscale>"
        "$<TARGET_FILE:ff_swresample>"
        "$<TARGET_FILE:ff_avutil>"
        DESTINATION lib
    )
endif()
