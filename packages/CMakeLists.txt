# ============================================================================
# packages/CMakeLists.txt — 第一方包注册表（目录即 target）
#
# 只负责 add_subdirectory；包的模块、依赖、安装都在各自
# packages/<name>/CMakeLists.txt 中声明。目录平级；依赖由
# target_link_libraries 表达，不用目录嵌套（ext/ 扩展专区除外——
# 可裁剪插件归类收录，见 packages/ext/CMakeLists.txt 头注释）。
#
# 顺序纪律：分层库保持 target 创建序（platform 先于 render——render 消费
# KWIK_PLATFORM_BACKEND；与 packages 化前根 CMakeLists 的 include 序一致）。
# ============================================================================

# ── 分层库 ──────────────────────────────────────────────────
add_subdirectory(utils)
add_subdirectory(core)
add_subdirectory(element)
add_subdirectory(platform)
add_subdirectory(render)
add_subdirectory(engine)
add_subdirectory(bridge)
add_subdirectory(event)
add_subdirectory(app)
add_subdirectory(ternmath)

# ── 扩展专区（各自 option 守卫，OFF 即整包跳过）──────────────
add_subdirectory(ext)
