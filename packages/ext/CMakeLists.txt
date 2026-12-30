# ============================================================================
# packages/ext/CMakeLists.txt — 扩展收录区（可裁剪插件，目录即 target）
#
# 纪律：每个扩展目录自足——option 守卫（OFF → return()）+ 三方存在性守卫
# （缺失 → message + return()）+ add_library + install 全在本目录 CMakeLists；
# 此处与根构建对扩展零感知（对比：分层库必须全量构建，无开关）。
# FFmpeg 联动经 cache 变量衔接 cmake/FFmpeg.cmake（先于本树执行）。
# ============================================================================
add_subdirectory(video)
add_subdirectory(chart)
add_subdirectory(gauge)
add_subdirectory(g3d)
add_subdirectory(trend)
add_subdirectory(codeeditor)
add_subdirectory(texteditor)
