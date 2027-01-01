# 更新日志

# 0.6.59 — 2027-01-01

### 新增（fbdev + GLES 3.0）
- **fbdev 平台后端**：`PlatformWindowFBDev` 实现 `/dev/fb0` 打开/映射与 `PresentPixels` 整帧写入（按 fb RGBA 位偏移转换，XRGB8888 走逐行 memcpy）、evdev 触摸/键盘输入与 `BeginBlockingPoll`；新增 `AsFbdevWindow()` 配对桥，`LockBackBuffer` 保持不支持软件模拟。
- **GLES 3.0 fbdev 输出路径**：`GLBackend` 新增 `KWIK_RENDER_FBDEV` 分支，复用 GBM/EGL 离屏 window surface 渲染，`eglSwapBuffers` 后经 `gbm_bo_map` 把 front buffer 拷入 `/dev/fb0`（`eglSwapInterval=0`，单缓冲直扫）；`KWIK_RENDER_GLES` 平台后端限制扩展为 `wayland` / `drm` / `fbdev`；`RenderThread` 在 `KWIK_RENDER_FBDEV` 构建下发窗口对象。
- **构建与示例**：新增 cxx17 预设 `linux-aarch64-fbdev-gles`（`build-aarch64-fbdev-gles/`）与独立示例 `examples/external-linux-arm-fbdev-gles/`（含 `--fb-probe` 彩条自检、`ui.js`/`comprehensive.js` 与 README）；工具链对 `fbdev` 后端不要求 wayland/libdecor/libdrm，SDK 配置模板对 fbdev 不再链接 Wayland 依赖；`test/example` 补齐 DRM/fbdev 窗口分支。
- **文档**：新增 `docs/linux-arm/Linux ARM fbdev GLES 开发指南.md`，同步更新平台与后端支持矩阵、Linux ARM 总览、`docs/README.md`、渲染后端选择指南与 `SKILL.md`。

# 0.6.58 — 2027-01-01

### 新增（嵌入式 Linux GLES 3.0 与示例）
- **GLES 3.0 渲染后端（Wayland EGL）**：`GLBackend` 支持嵌入式 Linux OpenGL ES 3.0（ESSL 300），Wayland 路径走 `EGL_OPENGL_ES_API` + GLES 3.0 上下文，兼容 vendor libmali（RK3566 Mali-G52 / EGL 1.5）。
- **GLES 3.0 渲染后端（DRM-GBM）**：新增 DRM/KMS 裸屏直出路径——`dlopen libgbm` 创建 GBM surface，`EGL_PLATFORM_GBM_KHR` + EGL window surface 渲染，`eglSwapBuffers` 后锁定 front buffer 导出 dma-buf 交 `PlatformWindowDRM::PresentDmabuf` 完成零拷贝页翻转；不依赖 Weston/libdecor/Vulkan/PanVK。
- **GLES 构建与示例**：新增 cxx17 预设 `linux-aarch64-gles` / `linux-aarch64-drm-gles`，注册 `golden_images_gles`；新增独立示例 `examples/external-linux-arm-gles/`（Wayland + libdecor）与 `examples/external-linux-arm-drm-gles/`（DRM/KMS 裸屏，含 `--kms-probe` 自检），显式使用 `BackendType::OpenGLES`，不依赖 Vulkan SDK/slangc。
- **综合测试示例页**：两套 GLES 示例首页底部新增「进入综合测试示例」按钮，进入 `comprehensive.js`（基础控件 / 表单选择 / 视觉样式三页签，含进度环、柱状图、滑杆、开关、下拉、单选、多行文本、Spinner 与纵向滚动）；进入时自动回到顶部，顶部与底部返回按钮均可回首页；首页与综合页采用常驻 `Stack` + `visible` 切换，避免返回闪退及隐藏页布局导致首页卡片文字丢失。

### 修复
- **主线 cxx26 构建**：`KwikRuntime` 接口移除 `compat.h`、HMR 时间戳缓存改为整型 tick，避免与消费者 TU 重定义；修复 `tools` 构建顺序导致的 std 模块缺少 `-freflection` 问题。
- **渲染配置约束**：`KWIK_RENDER_GLES` 与 `KWIK_RENDER_OPENGL` 互斥，GLES 仅允许 Linux `wayland` / `drm` 平台后端；GLES-only 交叉构建不再要求 Vulkan 头/slangc。

### 构建与工具
- **三方库构建产物复用**：`cmake/Dependencies.cmake` 检测当前构建目录下的三方静态库与生成头，齐全时跳过 `add_subdirectory` 直接以 `IMPORTED` target 复用，缺失才编译；新增 `-DKWIK_FORCE_REBUILD_THIRDPARTY=ON` 清除当前目录产物强制重编（一次性自动复位）；跳过编译时补齐 SDK 安装所需的三方库与生成头。
- **文档体系重整**：新增 `docs/README.md` 文档导航与 `docs/平台与后端支持矩阵.md`；Linux ARM 按显示栈 × 后端拆分为 Weston Vulkan / Weston GLES / DRM Vulkan / DRM GLES 四篇开发指南；新增 `Linux Wayland 开发指南.md`、`Windows 开发指南.md`；`X11用户手册.md` 更名 `X11开发指南.md`；同步 README/README.en、SKILL、渲染后端选择指南与 Linux ARM 文档。

# 0.6.57 — 2027-01-01

### 新增（Linux X11 平台后端 / 用户手册）
- **X11 平台窗口后端**：新增 `PlatformWindowX11`（`packages/platform/window_x11.cppm` + `src/window_x11.cpp` + `src/input_x11.h`）——Xlib 建窗/事件泵、XIM 输入法（`XOpenIM`/`XCreateIC(XIMPreeditNothing|XIMStatusNothing)` + `Xutf8LookupString` → `RawEvent::TextInput` 逐码点 UTF-8 提交）、CLIPBOARD selection 剪贴板（`UTF8_STRING`/`text/plain` + 自定义 atom）、EWMH `_NET_WM_STATE` 最大化/全屏/最小化、`_NET_WM_MOVERESIZE` 无边框拖拽/边缘缩放、`_NET_WM_WORKAREA` 工作区、`XCreateFontCursor` 光标；`GetNativeHandle()` 交出 `X11NativeHandle{Display*, Window}`。
- **X11 Vulkan WSI**：`vulkan_context.cpp` 按 `KWIK_RENDER_X11` 选择 `VK_KHR_xlib_surface`（`vkCreateXlibSurfaceKHR`），保持 Wayland/DRM 分支互不污染。
- **X11 OpenGL 后端**：`GLBackend` Linux EGL 路径扩展 X11 平台（`EGL_PLATFORM_X11_KHR` + X11NativeHandle），与 Wayland EGL 共用 dlopen loader；cxx17 构建同步接通 `KWIK_RENDER_OPENGL` 后端源与编译定义。
- **构建与工具链兼容**：`KWIK_PLATFORM_${KWIK_PLATFORM_BACKEND}` 改为 PUBLIC 下发；cxx17 新增 `KWIK_RENDER_VULKAN`/`KWIK_RENDER_OPENGL` 选项与后端源过滤；GCC7/8 兼容层（`kwik::fs` 映射 GCC7 experimental/filesystem 并补 `weaklyCanonical`/`lexicallyNormal`、`formatShortestDouble` 替代浮点 `std::to_chars`、`<charconv>` 条件包含、日志 `source_location` 模板特化、designated initializer 兼容、`propKeyOf` cxx17 哨兵返回）；transpile/sync 脚本兼容 Python 3.6。
- **X11 Vulkan 呈现验证与格式协商修复**：Vulkan swapchain 格式改为从 surface 支持列表协商（优先 `R8G8B8A8_UNORM`，Mesa X11 仅提供 `B8G8R8A8_*` 时选 `B8G8R8A8_UNORM`），不再硬指定未列出的 RGBA8；`KWIK_CAPTURE` 回读支持 RGBA8/BGRA8。配合本地构建的 Mesa 20.3.5 lavapipe 软件 ICD 完成 Vulkan 运行呈现验证（offscreen 10 帧 errors=0，可见窗口截图与 swapchain 回读逐像素一致）。
- **X11 OpenGL 缩放/最大化修复**：`gl_backend.cpp` 保存 X11 Window XID；`resize()` 在 X11 下释放上下文绑定、按新窗口尺寸重建 EGL window surface 并用原 EGLContext 重新 `makeCurrent`（再重建 FBO），解决 Mesa 18 EGLSurface 固定初始尺寸导致的最大化右侧/底部黑边与缩放内容不跟随。
- **X11 无边框拖拽修复与健壮性**：`sendMoveResize` 在发 EWMH `_NET_WM_MOVERESIZE` 前调用 `XUngrabPointer` 释放 ButtonPress 隐式指针抓取，修复 GNOME/Mutter 下标题栏拖动、双击最大化与 6px 边缘缩放不生效；`GetScreenWorkArea` 在 Create 前调用也会先完成 `XInitThreads`/错误处理初始化并修复空输出指针解引用；`EnterNotify` 补更新悬停光标。`test/ui/frameless.js` 外层与标题栏/内容区改为 100% 宽高跟随窗口，修复最大化后自绘内容停在左上角 1280×800、其余区域空白的现象。
- **测试工具 Python 3.6 兼容**：`test/tools/smoke.py` / `golden.py` / `perf_gate.py` 去掉 Python 3.7+ 的 `subprocess.run(capture_output/text)` 参数，改用 `stdout/stderr=PIPE + universal_newlines`（`golden.py` 类型注解改字符串形式），Ubuntu 18.04 系统 Python 3.6 可直接运行。
- **文档**：新增 `docs/X11开发指南.md`（环境配置/CMake 4.3.2 安装/编译配置/运行/常见问题/验证记录/本地 lavapipe 软件 ICD 构建与补丁说明 §6.1）；README、README.en、`docs/渲染后端选择指南.md` 补 X11 支持说明。

### 新增（Linux Wayland IME / 候选窗定位）
- **Wayland 输入法协议接线**：`PlatformWindowWayland` 绑定 `zwp_text_input_manager_v3` 并为 seat 创建 `zwp_text_input_v3`；实现 `ShowKeyboard`/`HideKeyboard`/`SetImeTextCallback`。按 `TextInputTraits` 下发 enable/disable、`set_surrounding_text`（cursor=selectionEnd、anchor=selectionStart；超 4000 字节按光标裁剪并保持 UTF-8 边界）、`set_text_change_cause`、`set_content_type`（password→`hidden_text|sensitive_data` + `password`，number→`number`，multiline→`multiline`）与 `set_cursor_rectangle`（窗口逻辑坐标，候选窗跟随光标）；`done` 按协议顺序结算 `commit_string`/`delete_surrounding_text`，维护镜像文本与选区并经 `ImeTextCallback` 回送焦点编辑器；`enter/leave` 状态失效重发、`done.serial` 与已发 commit 计数对齐、同快照去重；合成器缺该扩展时回落应用内键盘。
- **Wayland 协议生成代码**：`third_party/wayland-protocols/` 增加 `text-input-unstable-v3` 客户端生成代码并接线 CMake。

### 新增（平台服务薄层：Linux 崩溃钩子 / 字体多候选 / emoji 去平台门）
- **Linux 崩溃钩子**：`install_crash_reporter` 在 Linux 安装 `sigaction(SA_SIGINFO|SA_ONSTACK|SA_RESETHAND)`（SIGSEGV/SIGABRT/SIGBUS/SIGILL/SIGFPE/SIGTRAP）与 64KB 备用信号栈，以异步信号安全方式写 `crashes/kwik_YYYYMMDD_HHMMSS.log`（信号/`si_code`/`si_addr`/pid/tid/UTC 时间/回溯地址与符号）后恢复默认动作并重发信号，保留系统 core dump；`KWIK_CRASH_TEST=1` 受控自检同 win32。
- **字体多候选**：`systemDefaultFontCandidates()` 按平台给出候选链，`loadSystemDefaultFont()`/`resolveFontPath()` 依次取首个可用（Linux opentype/truetype/noto-cjk/google-noto-cjk/文泉驿/Droid 路径 + family 兜底；Win msyh/simhei/simsun；macOS PingFang/Hiragino/STHeiti；Android Noto CJK/Droid；OHOS HarmonyOS Sans）。
- **emoji 回退去平台门**：`registerSystemFallbacks` 移除 `#if _WIN32` 限制，按平台 emoji 候选链查找（Linux NotoColorEmoji 多路径 + family 扫描、Win seguiemj、macOS Apple Color Emoji、Android/OHOS NotoColorEmoji），缺失静默跳过。

# 0.6.56 — 2026-12-31

### 新增（Linux Wayland 分数缩放与客户端光标）
- **分数缩放（wp_fractional_scale_v1 + wp_viewporter）**：`PlatformWindowWayland` 绑定两全局并为 `wl_surface` 创建 `wp_fractional_scale_v1`/`wp_viewport`；按 `preferred_scale`（1/120 单位）计算有效缩放 S（缺扩展或未收到事件时回退 `wl_output` 整数 scale）。物理像素按 `round(逻辑 × S)`（半值远离零）计算，分数路径经 `wp_viewport.set_destination(逻辑W, 逻辑H)` 映射回逻辑尺寸且 `wl_surface.set_buffer_scale` 固定 1；指针/触控坐标、`GetSize`（四舍五入还原逻辑尺寸）、`GetDpiScale`（浮点 S）、`GetPhysicalSize` 与 S₀ 同步；`preferred_scale` 运行时变化时重建物理尺寸并派发合并 `WindowResize`（运行时按新缩放更新事件变换与重建 swapchain）。
- **客户端光标（wp_cursor_shape_v1）**：`PlatformWindowWayland` 实现 `SetCursorShape`——绑定 `wp_cursor_shape_manager_v1` 并为 pointer 创建 `wp_cursor_shape_device_v1`，以最新 `wl_pointer.enter` serial 下发枚举光标（Default/Pointer/Text/Move/ResizeH/ResizeV/NotAllowed）；指针进入/移动至 6px 窗口边缘带时按方向显示 N/S/E/W/NE/NW/SE/SW resize 光标（最大化或不可缩放时回落悬停形状）；失焦后下次进入强制重发，pointer capability 移除与 `Destroy()` 逆序清理；合成器缺该扩展时回落默认箭头。
- **Wayland 协议生成代码**：新增 `third_party/wayland-protocols/`（`fractional-scale-v1`、`viewporter`、`cursor-shape-v1` 客户端生成代码及 `tablet-unstable-v2` 接口符号依赖），构建期不再依赖 wayland-protocols/wayland-scanner；`packages/platform/CMakeLists.txt` 与 `cmake/KwikCxx17Packages.cmake` Wayland 分支接线源文件与 include。

# 0.6.55 — 2026-12-31

### 新增（Linux Wayland 剪贴板）
- **Wayland 剪贴板协议接线**：`PlatformWindowWayland` 绑定 `wl_data_device_manager`（版本 ≤3）并在 seat 就绪后创建 `wl_data_device`；记录 pointer/keyboard/touch 输入事件 serial 作为 `set_selection` 凭证。`SetClipboardText`/`SetClipboardCustom` 经 `wl_data_source` 服务 `send`，`GetClipboardText`/`GetClipboardCustom` 经 `wl_data_offer.receive` + pipe 读取外部 selection；文本按 `text/plain;charset=utf-8` → `text/plain` → `UTF8_STRING` 回退；自定义格式 mime 随 selection 一并 offer；失焦释放 selection offer、被其他客户端接管时释放本进程数据源、`Destroy()` 逆序清理 offer/source/data_device。

# 0.6.54 — 2026-12-31

### 新增（OpenGL 3.3 Core 渲染后端：Linux Wayland EGL）
- **Linux Wayland EGL 上下文与呈现**：`GLBackend` 新增 Linux 分支——自建 EGL 入口表（`dlopen("libEGL.so.1")` + `eglGetProcAddress` 回退，不链 `-lEGL`），`eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR)`（EGL 1.5 核心优先、`EGL_EXT_platform_base` 回退）、校验 `EGL_KHR_create_context`、`eglBindAPI(EGL_OPENGL_API)`、RGBA8888 窗口配置与 3.3 Core 上下文；`wl_egl_window`（`dlopen("libwayland-egl.so.1")`）按窗口物理尺寸创建并随 `resize()` 同步；`present()` 走 `eglSwapBuffers`，`destroyContext()` 逆序释放并 `eglReleaseThread`；与 Vulkan WSI 同口径由 `wl_surface*` 反查 `wl_display`（`wl_proxy_get_display`），不改 `PlatformWindow` 接口。
- **Khronos 头补齐**：`third_party/khronos/EGL/eglplatform.h` 最小子集（`EGLint`/`EGLAPI*`/`EGL_CAST`/Wayland 不透明句柄类型，不引入 X11/Windows 头）与 `EGL/eglext_angle.h` 空占位（vendored `eglext.h` 末尾无条件包含）；登记 `third_party/README.md` 与 `third_party/khronos/README.md`。
- **构建约束**：`packages/render/CMakeLists.txt` 在 Linux 非 Android 下显式拦截 `KWIK_RENDER_GLES`（待板端阶段）与 `KWIK_RENDER_OPENGL` + 非 wayland 平台后端（明确 FATAL 提示）。
- **文档**：`docs/渲染后端选择指南.md` 更新 Linux 桌面 OpenGL 可用状态、Linux GL-only 构建方式、系统运行库依赖与 EGL 排查项。

# 0.6.53 — 2026-12-31

### 修复（多窗口运行时隔离与 teardown 生命周期）
- **运行时服务作用域**：新增线程本地 `RuntimeScope` / `RuntimeServices`，桥面 `BindingRegistry`、窗口、帧统计、剪贴板与数据源查询按当前运行时路由（支持嵌套作用域）；`KwikRuntime` 不再写进程全局单槽，teardown 不误清其他窗口服务。
- **上下文回调与表达式反应层隔离**：`vm_callbacks` 按 `JSContext` 注册 render/incremental/rootScope 回调，上下文释放前清理防悬垂；expr 反应层按运行时桶隔离依赖队列、版本表与根渲染读取记录，避免多树刷新串队列或根读记录互清。
- **QuickJSRuntime 独立实例**：`QuickJSContext` 各自创建独立 `QuickJSRuntime`（64MB 内存硬顶、执行看门狗、模块加载器与模块缓存按上下文隔离），释放上下文前摘除上下文回调。
- **CoreTimer 按归属清理**：`CoreTimer` 支持 owner（`setIntervalFor` / `tickFor` / `nextDelayMsFor` / `clearOwner`）；`RuntimeScope` 同步设置当前归属，组件定时器随所属运行时 tick 与 teardown，`Application` 主循环驱动进程级宿主定时器。
- **关闭窗口安全回收**：`Application` 在主循环安全点回收已请求关闭的运行时（摘回调、teardown、移除，不再继续 poll/tick）；新增运行时存活令牌，关闭后待执行的 Channel/数据源/任务队列闭包安全跳过；模态循环泵补驱动进程级定时器。
- **行为锁**：`core_tests` 新增 CoreTimer 归属隔离测试；`js_tests` 新增 RuntimeScope 服务/expr 隔离与多上下文回调/独立 JSRuntime 隔离测试。

### 修复（smoke 清单与 resolveDemo 收敛）
- `test/tools/smoke.py` 默认集 50 项注释与 `image` 口径统一；新增 `EXT_DEMOS = ["codeeditor", "texteditor"]` 与 `--ext` 显式扩展验证入口（需扩展 ON 构建）。
- `resolveDemo` 纳入 `example1.js`；删除过期/损坏/临时示例 `app.js`、`header.js`、`list_mini.js`、`tri_probe.js`。
- `scripts/check_release.py` 新增 smoke 清单 ↔ `resolveDemo` ↔ `test/ui` 顶层示例收敛检查；`docs/双模式构建与集成指南.md` 与 `docs/0. 快速上手.md` 同步扩展验证与示例数说明。

### 验证
- 主线 cxx26/Vulkan：`ctest` 8/8 通过；带窗口全量 smoke 50/50 通过；`codeeditor`/`texteditor` 扩展 smoke 2/2 通过；`dual` 多窗口带窗 smoke 通过；`check_release.py` 通过；cxx17 快照待统一收尾同步。

# 0.6.52 — 2026-12-31

### 新增（布局/文本观测与诊断/交付工具）
- **布局树 dump 工具**：`View` 新增 `dumpTreeText(rootId?)`（输出 `type#id [x/y/w/h]` 实际 frame + kPropKeys 属性值，包含 header/footer 等 detached 子树），JS `dumpTree(rootId?)` 改为复用同一输出；`KwikRuntime` 新增 `dumpTreeText(rootId?)` 与 `KWIK_DUMP_TREE` 启动/环境变量出口：`1/true/on/yes/all` 输出整树，其他非空值按组件 id 输出子树，`0/false/off/no` 关闭；首屏布局完成及 HMR/树重建布局后各输出一次。
- **树适配 GC 观测面**：`QuickJSContext::MemoryStats` 扩展 `heapLimit/memoryUsedBytes/propCount/shapeCount` 并新增 `runGC()`；`BindingRegistry::size()`、`HostStateRegistry::count(ctx)`；JS 新增 `gcStats(collect?)` 导出（QuickJS 堆/对象/属性/shape 快照 + `viewNodes/liveTargets/bindings/hostStates` 树适配计数，`collect=true` 先触发一次 GC 再采样）。
- **布局/文本引擎单测系统化**：`core_tests` 新增 `test_layout_engine_systematic_suite`（Constraints 代数/倒置界归一化/inset；`resolveEffectiveSize` px > % > 约束 + min/max；out-of-flow 定位矩阵/百分比显式尺寸/双边拉伸/x,y 偏移；百分比 padding + absolute 脱离流；Flex grow/gap 与 Grid 百分比轨道；`dumpTreeText` 实际 frame 输出）与 `test_text_engine_systematic_suite`（TextLayout NoWrap Left/Center/Right/End 对齐、baseline 与 UTF-8 clusterEnd；WordWrap 字符级软断行 + 固定 `lineHeight` half-leading；Justify 非末行纯 CJK 字间均分；`maxLines` 截断与尾随 `\n` 恰排满；italic/lineSpacing/空输入边界）。
- **GCC 工具链升级复测工具**：新增 `scripts/toolchain_retest.py`（PE 模块 inline 局部静态多定义探针 + GNU Release IPO `-flto`/`-Wa,-mbig-obj` COFF 错配探针），`CMakeLists.txt` 新增 `KWIK_ENABLE_GNU_IPO` 手动开关（默认 OFF）；GCC 16.2 实测两项均为 `present`（PE inline 仍需 `--allow-multiple-definition`，harfbuzz `-Wa,-mbig-obj` 与 `-flto` 冲突导致 GNU IPO 暂关）。
- **FFmpeg LGPL relink 材料包**：新增 `scripts/make_ffmpeg_relink_bundle.py`，按发布构建树生成含 FFmpeg 静态库、`COPYING.LGPLv2.1`、版本/`config.mak`、SDK 静态库、分发/重链接说明 `README.txt` 与 SHA-256 `manifest.json` 的材料包（支持 `--build-dir/--out/--force`）。
- **文档**：`docs/8. 运行时与生命周期.md` 补 `gcStats` 与 `dumpTree`/`KWIK_DUMP_TREE` 用法；`docs/交付与发布.md` 补工具链升级复测与 FFmpeg relink 材料包流程；`third_party/README.md` 补 relink 材料包说明。

### 验证
- 主线 cxx26/Vulkan：`ctest` 8/8 通过（`core_tests` 3738、`js_tests` 含 `test_gc_stats_observability`、golden、perf）；`check_release.py` 通过。
- `KWIK_DUMP_TREE=1` / 子树 id 实测输出正常；`scripts/toolchain_retest.py` 双探针实测完成；`scripts/make_ffmpeg_relink_bundle.py` 实测生成 5 个 FFmpeg 静态库 + 33 个 SDK 静态库材料包；cxx17 快照待统一收尾同步。

# 0.6.51 — 2026-12-30

### 新增（OpenGL 3.3 Core 渲染后端 / Windows）
- **后端选择与构建解耦**：新增 `BackendType::OpenGL` / `OpenGLES`（GLES 预留待接）；`backend_factory` 按构建期选项条件创建，支持 `KWIK_RENDER_VULKAN=OFF` + `KWIK_RENDER_OPENGL=ON` 的 GL-only 构建（不要求 Vulkan SDK，不编译 Vulkan 着色器）；`defaultBackendType()` 返回构建期确定的具体后端（单后端构建用该后端，多后端同构建默认 Vulkan），不做运行时探测/自动回退，指定未编译后端报 `unsupported backend type`。
- **Win32 WGL 上下文与呈现**：自建 GL loader（`wglGetProcAddress` + `opengl32` 导出，含 sentinel 处理）与函数指针表；dummy context 获取 `wglCreateContextAttribsARB` 并创建 OpenGL 3.3 Core 上下文，支持 `wglSwapIntervalEXT`、`SwapBuffers`、resize、`GetDC/ReleaseDC`/`wglDeleteContext` 清理；缺失函数或低于 GL 3.3 明确报错并初始化失败。
- **FBO 全帧渲染与回读**：持久 RGBA8 FBO 每帧全帧重绘 + `glBlitFramebuffer` 合到默认 framebuffer + swap；`KWIK_CAPTURE` 从 FBO `glReadPixels` 回读并按行翻转输出 PPM；`resize` 重建主 FBO 与 backdrop 离屏目标。
- **共享 GL 核心 2D**：`GLBackend`（`packages/render/gl/gl_backend.cppm` + `src/gl/gl_backend.cpp`）实现 rect/rounded/stroke/shadow/gradient/segment、image 异步纹理资源通道（创建/销毁/上传回执）、glyph R8 纹理数组与 `TextRenderPipeline` 上传队列消费/重入队、AA triangles、SDF ring、圆角裁剪（嵌套 scissor 交集 + SDF clip）、SrcOver/SrcCopy。首版降级：`drawMesh`（G3D）no-op 并单次告警，`createStreamTexture` 返回 0（Video 占位）。
- **液态玻璃 backdropBlur**：GL 路径实现画布捕获 → 1/4 降采样 capture/pingA/pingB 三目标 → 横/纵向分离高斯 → 圆角 SDF 合成 + 边缘折射/高光 + 裁剪覆盖，复用 `backdrop.slang` / `backdrop_quad.slang`。
- **着色器预生成与后处理**：新增 `scripts/gen_gl_shaders.py`，`shaders/*.slang → SPIR-V（slangc）→ GLSL 330 / ESSL 300（spirv-cross）` 生成 `packages/render/gl/generated/gl_shaders.h`（rect/glyph/image/triangle/backdrop/backdrop_quad，支持 `--check`）；后处理剥离 420pack/binding、ESSL `precision highp float`、varying 同名化与整数 `flat`、顶点 Y 翻转与片元 top-down 坐标重建、backdrop 合成 V 翻转。
- **Khronos 头文件**：`third_party/khronos/` 引入 Khronos 官方最小头子集（`GL/glcorearb.h`、`GL/glext.h`、`GL/wglext.h`、`EGL/egl.h`、`EGL/eglext.h`、`GLES3/gl3.h`、`KHR/khrplatform.h`；桌面 GL 统一用 `glcorearb.h`，不用 Windows SDK/mingw 旧 `gl.h`），仅 render 私有 include，不进入公开 SDK 接口。
- **示例与测试**：`example` 支持 `KWIK_RENDER_BACKEND=gl|gles|vulkan` 显式选择后端并透传 `RunConfig.backend`；`golden.py` 支持 `--backend gl`；新增 `golden_images_gl` 测试（`ctest -L golden`）。
- **文档**：新增 `docs/渲染后端选择指南.md`（构建/运行后端选择、能力差异、测试与排查）；`docs/依赖管理.md`、`third_party/README.md`、`third_party/khronos/README.md` 登记 Khronos 头与来源许可（本地规划文档 `docs/OpenGL-GLES后端规划.md` 更新但不入仓）。

### 验证
- GL-only 配置/编译通过；GL golden 7/7（`view/gradient/text/image/button/flex/glass`）通过现有 Vulkan 基线（`view`/`text`/`button`/`flex` 逐像素一致，`glass` maxdiff=1、超差 0 像素，`image` 0.011% 差 ≤6 在容差内）。
- Windows 带窗口 `smoke.py --frames 40`（GL 后端）50/50 通过；`dual` 双窗口带窗 40 帧 `errors=0`；`.\example.exe view` 无环境变量默认走 GL（`[render] backend = OpenGL 3.3 Core`）；显式 `KWIK_RENDER_BACKEND=vulkan` 在 GL-only 构建报 `unsupported backend type: Vulkan`。
- Vulkan 默认构建通过，`core_tests` / `js_tests` 通过；cxx17 快照同步按计划待收尾统一处理。

# 0.6.50 — 2026-12-30

### 性能（GPU 资源延迟分配）
- **Glyph 图集懒创建**：`GlyphRenderer::create()` 不再在启动时预分配 512²×16 R8（4M）图集；新增 `ensureAtlas()`，首次字形绘制/上传时才创建图集、采样器与描述符集（失败可重试，纯展示场景零占用）。
- **Triangle staging 懒分配**：`TriangleRenderer::create()` 不再在启动时分配并映射 1M host-visible staging；新增 `ensureStaging()`，首次 `drawTriangles`/`drawRing` 才创建，`resetOffset` 在缓冲存在后按帧槽定位。
- 干净口径实测（Release/Debug）：`example view` Task Manager 内存 **35.8–36.0M → 30.8–30.9M**（约 -5M），commit **61.6–62.2M → 56.7–57.4M**；`text` 首次聚焦字形时按需分配（约 37.2–37.5M），`trend` 按需加载 glyph+triangle（约 39.7–39.8M）。裸 Vulkan 地板保持 57.2M WS / 51.1M commit。

### 新增（Win32 IME 策略 / 懒挂载）
- `kwik.platform.window` 新增 `ImePolicy { Lazy, Attached, Disabled }` 与 `WindowOptions::imePolicy`（默认 `Lazy`，Win32 生效）。
- Win32 `PlatformWindowWin32`：
  - `Lazy`：`Create` 后 `ImmAssociateContext(hwnd, nullptr)` 保存原 `HIMC`；`ShowKeyboard` 首次文本焦点恢复关联（缺失时 `ImmCreateContext` 兜底）；`HideKeyboard` 先 `ImmNotifyIME(NI_COMPOSITIONSTR, CPS_CANCEL)` 取消组合再解除；`Destroy` 恢复上下文。
  - `Disabled`：线程首个顶层窗口创建前 `ImmDisableIME(0)`（线程级不可逆，首窗后调用退化为解除本窗关联并告警）。
  - `Attached`：保留旧行为。
  - 复用现有焦点会话链路（`TextInputTraits` → `ShowKeyboard/HideKeyboard`）；只读编辑器不触发；Win32 CMake / cxx17 包 / SDK 配置补 `imm32`。
- `test/example.cpp` 支持 `KWIK_DISABLE_IME=1` 验证 `Disabled`；新增 `docs/内存基线-2026-12-30.md` 记录输入法注入定位（搜狗 TSF/DirectWrite/皮肤模块 +25、private WS +~58M）与干净基线。
- 实测：之前按 `Start-Process` 前台启动会加载搜狗（96 模块、commit 117.1M）；`Lazy` 下前台窗口 **71 模块 / commit 57.4M / 无搜狗模块**，`Disabled` 为 **69 模块 / 57.3M**（另避开 `textinputframework.dll`/`oleacc.dll`）。

### 修复（内圆角裁剪随 padding 内缩）
- TextArea / Input / RichText / TextEditor / CodeEditor / Dropdown / DateTimePicker 的 `clipRoundedRect(inner, borderRadius)` 改为按 padding 修正内半径 `max(0, borderRadius - max(padding 四边))`，避免外框圆角在已缩进内容盒上二次切角；Dropdown 文本裁剪区弧度同步减 8。
- 修复串口助手发送框（`padding:[10,8], borderRadius:8`）占位符首字“输”左上角被裁；cxx26 `ctest` 8/8（含 golden_images、perf_gate）通过，串口助手 Release 重编后 60 帧带窗 smoke 退出码 0。

# 0.6.49 — 2026-12-30

### 重构（TextView → RichText 收口 / 文本展示编辑共享内核）
- **共享多 run 富文本内核 `kwik.element.text_rich`**：element 层新增 `RichTextEngine`（单实现，内部规范模型 `text + UTF-8 字节区间 spans/links`；run 布局缓存复用含 layoutEpoch/dpiKey；词回溯/CJK 禁则/共享基线/行高/对齐；命中/选区矩形/`offsetRect`/查找高亮/绘制与可选光标 overlay；paint-only 选区/高亮，不持有编辑会话）。
- **核心只读组件 `RichText`**（`kwik.element.richtext`，`RichTextProps`）：多 run 展示、`selectable` 拖选/双击选词/Ctrl+C/Ctrl+A、拖选边缘自动滚动、链接 `onLinkClick`、查找/`revealText`、外层 `ScrollView` 可见带剔除；无编辑栈/IME/撤销/光标闪烁/内部滚动，不依赖扩展。
- **`TextEditor` 复用共享内核**：`ext/texteditor`（`TextEditorProps`）保留 `TextEditSession`/`RichSidecar`/编辑、IME、runs 剪贴板、撤销与内部滚动，删除自有 `rebuild/rebuildLines/onDraw` 排版循环；`readOnly` 对齐 Rune 语义（保留焦点/光标/导航/选区/Copy，禁输入/Cut/Paste/Undo/IME/拼写；不启光标闪烁/不画光标）；实现 `revealByte` 自身滚动定位。
- **删除旧 `TextView`**：移除 `TextView` 类、`ElementType::TextView`、`TextViewProps`、bridge/event/parser 特判；`TextViewProps` 拆为公共 `RichTextProps` 与 `TextEditorProps`；产物/文档/测试/主题脚本同步。
- **查找命令泛化**：新增独立接口 `kwik.element.text_search::TextSearchTarget`（`find/findPrev/highlightAll/setActiveMatch/clearHighlight/offsetRect/revealByte`），bridge `findText/findPrev/textViewIds/highlightAll/setActiveMatch/clearHighlight/revealText` 面向能力（`dynamic_cast` 适配 `RichText`/`TextEditor`，`View` 不新增虚口；`textViewIds` 保留兼容名）。
- **扩展重命名**：`ext/richtext` → `ext/texteditor`（模块 `kwik.ext.texteditor`、target `kwik_ext_texteditor`、CMake 开关 `KWIK_ENABLE_TEXTEDITOR`，未保留旧开关别名）；SDK 导出名 `TextView` → `RichText`。
- **示例/文档/测试迁移**：`serial-assistant` 日志区改用 `RichText({ content, selectable })` + 外层 `ScrollView`/`DISPLAY_CAP`/`revealText`；docsite `richtext` 页、`test/ui/richtext{,_m0,_scroll}.js`、`docs/components/richtext.md`、组件表/主题/键码/State/运行文档与 `SKILL.md` 同步；`core_tests`/`js_tests` 迁移并补充 `RichText`/`TextEditor` 覆盖；cxx17 `js_tests` 原始字符串行首 `export default` 加空格规避转译器规则 ⑥ 误剥。

### 修复（Switch 默认配色）
- 亮色主题未选中轨道默认回填 `surfaceVariant`（`#F8FAFC` 近白）几乎融入背景 → 改为 `outline`（`#CBD5E1`）；选中态默认滑块改用 `onPrimary`（亮色白/暗色深），未选中默认滑块亮色用 `surface`（白）/暗色用 `onSurface`（浅）；显式 `thumbColor`/`@token` 仍优先。更新 `SwitchProps` 注释、主题行为锁与组件文档。

### 验证
- cxx26 Win32：全量 `ctest` 8/8（`core_tests` 3690、`js_tests` 1962、golden、perf）；带窗口全量 smoke 50/50（`richtext`/`docs`/`texteditor`/`codeeditor` 等）；Switch 调整后 cxx26 构建 + `ctest` 8/8 + 带窗口 `switch` smoke 通过。
- cxx17 快照：`kwik_sync17 --check` 通过；Win32 构建 `core_tests` 3668、`js_tests` 1919 全过。
- 主题覆盖 25 组件 / 97 Color 字段全覆盖；`check_release.py` 通过。
- `examples/serial-assistant` Release：重装 `build-release/install` SDK 后重编 `kwik-serial.exe`，带窗口 60 帧 smoke 退出码 0。

# 0.6.48 — 2026-12-27

### 新增（文本编辑统一架构：TextEditCore / TextEditSession / TextDisplay / 扩展组件）
- **element 层共享编辑内核**：新增 `kwik.element.text_edit`（`TextEditCore` / `TextEditSession` / `EditLayoutRef` / `EditSidecar` / `SidecarUndo`）——纯文本缓冲（内部封装，支持只读共享源 `setSharedText` 与写时复制脱离；`replaceRange` 原子选区替换）、选区/光标/affinity/UTF-8 边界、编辑命令、变更记录撤销（连续输入 500ms run 合并）、无文本变化的 sidecar 撤销步骤；核心不持有扩展指针、不含 marks/blocks/代码语义。
- **显示投影与 paint-only overlay**：新增 `kwik.element.text_display`（`DisplayMap` 模型↔显示字节双向映射，identity 零分配快路径，concealed/replacement，`displayToModelRight` 折叠边界右偏；`TextOverlay` span/lineFill 数据结构）。
- **`Input` / `TextArea` 迁移**：内部编辑状态改用 `TextEditSession`，保留现有 props/事件/密码数字/SpinBox 托管/IME/选区拖选/行为契约；无扩展时零 sidecar 分配；撤销从整串快照改为变更记录 + 连续输入 run 合并。
- **`ext/codeeditor`（`KWIK_ENABLE_CODEEDITOR` 默认 OFF）**：新增 `CodeEditor` 扩展元素——`TextEditSession` 组合、只读共享源（`setSource` 零拷贝）、行号 gutter（折叠后仍按模型行号，位数按模型行数）、语言关键字/字符串/数字/注释 paint-only `TextOverlay` 高亮、活动行、`setFoldSpans` → `DisplayMap` 折叠投影（不改源文本）、选择/复制/基础编辑/选区替换/撤销、`Tab`/`Shift+Tab` 缩进与反缩进、滚轮纵横向滚动 + 光标自动跟随 + 滚动条指示、IME `publishedTraits/applyImeText`、`readOnly` 替代 CodeView；JS `onChange` 裸 string（自定义 `attachHandlers`）；`test/ui/codeeditor.js` demo。
- **`ext/richtext`（`KWIK_ENABLE_RICHTEXT` 默认 OFF）**：新增 `TextEditor` 扩展元素——`TextEditSession` + `RichSidecar`（实现 `EditSidecar`，marks/links 随文本同一 `UndoStep` 原子撤销，局部 `RunUndo` token；样式切换 sidecar-only 步骤）；扩展内多 run 排版/绘制（真实字重/斜体/下划线/删除线/链接色/行高/对齐/CJK 禁则）、选择/拖选/双击选词/键盘导航、`Ctrl+B/I/U`、多格式 runs 剪贴板、查找高亮/`offsetRect`、`onLinkClick`、`onChange` JS runs 数组（自定义 `attachHandlers`）、`readOnly`/`placeholder`/`maxLength`/IME、`applyScroll` 纵向滚动与光标跟随、显式 `acceptsFocus()`（点击/Tab 焦序可达）；`TextView` 保留兼容路径；`test/ui/texteditor.js` demo。
- **事件路由 Tab / 滚轮链配套**：`EventTarget` 新增 `consumesTabKey()` 虚口（默认 false）；`EventRouter` 的 Tab 焦序拦截前先让显式声明消费的聚焦控件（编辑态 `CodeEditor`/`TextEditor`）处理，只读/普通控件仍走焦序循环。`CodeEditor`/`TextEditor` 覆写 `scrollable()`，滚轮事件可沿可滚链命中 `applyScroll`（此前 `View::scrollable()` 默认 false 导致扩展滚轮不生效）。
- **组件基础可用性修复**：`TextEditor` 显式 `acceptsFocus()`（扩展类型 id 不在 View 内置可聚焦白名单，修复图形界面无法点击聚焦/编辑）；`CodeEditor` 选区替换/删除、`onChange` 裸 string（自定义 `attachHandlers`）、`publishedTraits/applyImeText` 与焦点锚点保留；`TextEditor` 纵向滚轮/光标自动跟随。
- **构建与裁剪**：`CodeEditor` / `TextEditor` 独立 CMake 目标（默认 OFF，完整示例按需开启）；根 CMake 聚合与 cxx17 `KwikCxx17Packages.cmake` 条件接入；核心不 include 扩展。
- **文档**：新增 `docs/components/codeeditor.md`、`docs/components/texteditor.md`，更新组件总表与 `docs/扩展契约.md`。
- **验证**：cxx26 `core_tests` 3682 / `js_tests` 1723（开启两扩展）；cxx17 同源快照构建通过；带窗口 smoke `texteditor` / `codeeditor` 通过。

# 0.6.47 — 2026-12-27

### 新增（Trend 69b/69c 收口：平滑滚动 / 十字线 / 缩放平移 / 墙钟 / 历史回放）
- **平滑 60Hz 滚动（69b）**：`TrendProps.smoothScroll`（默认 false）开启后，实时跟随用 16ms `CoreTimer` 对显示右端做指数插值（τ≈75ms），取数窗口左端预取 25%（至少 250ms）余量；源停止或追平 ≤1ms 后落位并自停定时器（空闲零帧）；大幅跳变（切源/重启采集）直接落位。`disable` 时保持旧行为零定时器。
- **增量刷新与缓冲复用（69b）**：源通知不再强制重取全部系列；按槽位 `revision` + 区间覆盖（`dataStartNs`）仅重取变化源/缩放后不足区间，未变化源不重复 `snapshotRange`；历史查看期间忽略实时源通知。平滑滚动追帧不重建数据；折线复用 `RectRenderer` 共享静态 SDF 胶囊 VBO（无逐段顶点上传）。
- **十字线 / 多系列 tooltip（69c）**：`showTooltip`（默认 true）悬停绘图区绘制垂直十字线、各可见系列最近样本白环标记与深色圆角浮层（时间 + 色块/系列名/格式化值，按左右轴格式；自动避让边界）；HoverMove 不消费，HoverLeave 隐藏（固定态保留）；Tap 绘图区固定/取消固定（同位置 6px 内再点取消），消费 Tap。
- **缩放 / 平移 / 历史回放（69c）**：`enableZoomPan`（默认 true）——滚轮缩放时间窗（`deltaMode` Line/Pixel/Page 归一；跟随实时保持跟随，历史查看锚定指针时刻；clamp 0.2..3600s）；触摸双指 `PinchBegin/Move/End` 以双指中心时刻锚定缩放并进入历史查看；`PanBegin/Move/End` 横向拖动进入历史回放（`followLive_=false`，按位移平移 `viewEnd`，范围 clamp 到源环 `[oldest+window, latest]`）；`DoubleTap` 重置缩放并回实时跟随；`followLatest` prop（true→false 冻结当前视窗，false→true 恢复实时）；新增公开方法 `resetViewToLive()` / `isFollowingLive()` / `effectiveTimeWindowSec()`。
- **墙钟时间轴（69c）**：`timeMode`（`"relative"` 默认 | `"clock"`）——clock 模式将样本时间戳按 Unix epoch ns 解释，UTC 格式化 `HH:MM[:SS[.mmm]]` / `MM-DD HH:MM`（手写 civil-from-days 避开 localtime 平台差异）；tooltip 时间同源；相对模式保持 `-timeWindow … 0`。
- **四通道示波器示例应用层光标**：`test/ui/scope.js` 用框架 `View`/`Text` 绝对定位覆盖层实现双 X 垂直 + 双 Y 水平橙色测量光标（`X1/X2`、`ΔX`、`1/ΔX`、`Y1/Y2`、`ΔY` 与单位 `V`），支持拖动调整并保持 Trend 自身缩放/平移/跟随不受影响；Trend 本体的通用交互/数据/绘制能力保持不变（应用层边界见 `docs/components/trend.md`）。
- **测试与示例**：js_tests 新增 `test_trend_interactions_and_clock`（滚轮缩放有效时间窗变化、Pan 历史回放暂停跟随、DoubleTap 回实时并重置缩放、十字线悬停/固定/HoverLeave/再点取消命令数变化、clock 模式绘制与非法值拒绝、smoothScroll/followLatest/showTooltip 运行时 setProp）；`test/ui/scope.js` 与 `test/ui/trend.js` 启用 `smoothScroll/showTooltip/enableZoomPan`（scope 另加应用层双 X/Y 光标覆盖层、顶栏光标开关、悬停 tooltip `%.1f`），scope 提示光标/缩放/回放交互；cxx26/cxx17 ctest 双线 8/8、cxx26 全量 smoke 50/50、cxx17 全量 smoke 46/46、`kwik_sync17 --check` 通过。

### 修复
- 修复 Trend 多系列 `onSourceChanged` 无谓全量重取（每源 10ms 通知重拷全部系列快照）问题，改为逐槽 revision/区间覆盖增量取数。
- 修复 `test/unit/js_tests.cpp` theme_stock 原始字符串内 `export default` 行首被 cxx17 转译器规则 ⑥ 误剥导致 cxx17 js_tests SyntaxError（行首加空格规避；转译器原始字符串感知仍待后续收口）。

# 0.6.46 — 2026-12-27

### 新增（Trend 多系列 / 图例 / 多色 / 双轴）
- **多系列**：`TrendProps` 新增 `series: TrendSeries[]`（`source` / `label` / `color` / `areaColor` / `lineWidth` / `showArea` / `visible` / `axis`）；legacy `source` 单系列写法保持兼容（自动合成单系列，旧 `lineColor`/`areaColor`/`lineWidth`/`yMin`/`yMax`/`valueFormat` 语义不变）。每个系列独立绑定 `TimedSeriesSource`，按槽位缓存源对象与 revision，只有发生更新的源才重新 `snapshotRange`；公共时间窗右端取全部绑定源最新时间戳（隐藏系列参与，图例显隐切换不跳轴）。
- **图例**：`showLegend`（默认 true）/ `legendPosition`（`"top"` 默认 / `"bottom"`），按宽度自动换行；隐藏系列色块与文字 40% 透明占位，Tap 命中图例项切换显隐并消费事件（`onEvent` 经 `scrollCompensationOf` 回退 frame 域坐标，与 Chart 同口径）。
- **多色**：系列未指定颜色时由 `resolveThemeDefaults` 按主题 `chartPalette` 循环取色（为空回退内置 6 色调色板），`areaColor` 缺省取折线色 alpha 64；legacy 顶层颜色哨兵仍映射 `primary` / `divider` / `onSurfaceVariant`。
- **双轴**：新增 `y2Min` / `y2Max` / `rightValueFormat`，系列 `axis: "right"` 绑定右轴；左右轴各自自动/显式量程、nice-number 刻度与数值格式，左轴刻度绘制横向网格、右轴标签贴右缘；`setPropertyTyped`/`getProperty` 补齐 `y2Min` / `y2Max` / `showLegend` / `legendPosition` / `rightValueFormat` / `seriesCount`。
- **时间刻度对齐**：相对窗口右端（`-timeWindow … 0`）做 1/2/5 步进对齐，消除 epoch 对齐导致的 `-19.8s` 类零碎标签。
- **折线绘制收口**：Trend 折线由 `drawPolyline` 三角条带改为逐段 SDF 胶囊 `drawSegment`（与 Chart 折线 / G2D stroke 同源），修复多点折线在拐点处三角条带接缝断点，示波器/高频曲线连续平滑。
- **格式安全（Trend 侧 154）**：`valueFormat` / `rightValueFormat` 改为严格单浮点转换白名单（总长 ≤16、flags ≤4、宽/精度各 ≤3 位数字，仅 `fFeEgGaA`，拒绝 `%s`/`%n`/`*`/长度修饰/多余 `%`），非法回退 `"%g"`；`formatValue` 消除 `-0.00` 刻度。

### 变更
- Trend demo `test/ui/trend.js` + `TrendDemo` 改为双通道 50Hz（`sensorTrend` 温度左轴 / `pressureTrend` 压力右轴），预填 1000 点启动即铺满 20s 窗口，图例可点击切换显隐；`docs/components/trend.md`、`docs/9. 数据面.md` 同步。
- **新增四通道示波器界面示例**：`test/ui/scope.js` + `ScopeDemo`（`./example.exe scope`）——Trend 多系列四通道叠放（CH1 40Hz 时钟 / CH2 15Hz PWM / CH3 60Hz 突发 / CH4 25Hz 斜坡），1kHz 等效采样批量写入 4096 点定长环；侧栏通道卡片/图例显隐切换、时基 `timeWindow` 切换、Run/Stop 经 Channel 启停采集、HostState 5Hz 自动测量（Vpp / 去直流 RMS / 频率）；smoke 默认集加入 `scope`（50 个示例）。
- 行为锁：js_tests 新增 `test_trend_multi_series`（多系列/调色板/双轴解析、独立源更新计数、图例 Tap 显隐与面积带/SDF 折线命令数变化、非法格式回退、同源 reconcile 不重绑），`test_trend_extension_parse` 保持 legacy 口径通过；js_tests 1545；smoke 50/50 通过。

# 0.6.45 — 2026-12-26

### 新增（存量组件主题收口）
- **全部含 Color 的 `*Props` 接入主题覆盖**：`ButtonStateProps` / `ContainerProps` / `DateTimePickerProps` / `KeyboardProps` / `LayerProps` / `LazyListProps` / `ScrollViewProps` / `SpinBoxProps` / `TabsProps` / `TextAreaProps` / `TextViewProps` / `ViewProps` 及既有组件（Input / Checkbox / RadioButton / Slider / ProgressBar / Switch / Spinner / TextContent / TextStyle 等）的默认颜色统一改为透明哨兵，由 `resolveThemeDefaults` 按语义 token 回填（亮/暗主题与运行时换肤自动跟随）；显式字面色保留，`@token` 全字段可用。`check_theme_coverage.py` 门禁清零存量待迁（24 组件 / 94 字段全覆盖）。
- **无默认色阻塞的组件解析器**：新增 TextArea / Layer / ScrollView / LazyList / Keyboard 的 `resolveThemeDefaults`，补全 Tabs / DateTimePicker / TextView / SpinBox / Button / Text / Checkbox / RadioButton / ListLayout 的缺失色槽与 token 解析；`ScrollView` / `LazyList` / `ListLayout` / `Tabs` / `Dropdown` / `DateTimePicker` / `Layer` / `Keyboard` 等接入解析原件基线，同值 reconcile 不再被主题回填色误判为变化触发无谓标脏（LazyList 颜色变化只重绘不重建行窗）。
- **硬编码配色主题化**：统一焦点环（View/Dropdown/DateTimePicker/TreeMenu）取主题 `primary`；Checkbox / RadioButton 未选中填充取 `surface`、TreeMenu 勾选标记取 `onPrimary`；Input/TextArea/Text 选区取 `primary` 30%、TextView 选区取 `primary` 半透明；Table/Dropdown 滚动条取 `onSurfaceVariant` 半透明；Dropdown/DateTimePicker 面板描边取 `outline`；SpinBox 箭头区分隔线取 `divider`。

### 修复
- **SpinBox 主题解析破坏内部 Input 无边框**：内部 Input 启用宿主托管外观（`setChromeSuppressed` + `setFieldColors`），主题解析后仍保持 0 描边/透明底/透明聚焦框，字段文字/占位/光标色同步 SpinBox 解析结果，不再出现双框或字段色与宿主不一致。
- **组件默认色不再拦截暗色主题**：Input / TextArea / TextView / SpinBox 构造器与解析器移除白底灰边等硬编码兜底，改由主题 `surface` / `outline` / `onSurface` / `onSurfaceVariant` / `primary` 回填。
- **行为锁**：js_tests 新增 `test_theme_stock_coverage`，覆盖 24 组件默认语义映射、全字段 `@primary`、字面色保留、A→B 运行时换肤、SpinBox 内部 Input 托管外观及同值 reconcile 零动作；golden 默认场景保持通过。

# 0.6.44 — 2026-12-26

### 新增（动画控制面 JS 导出）
- **`animate()` 返回 Promise 附加控制面方法**：`pause()` / `resume()` / `seek(progress)` / `setDirection(direction)` 挂在返回的 Promise 上（闭包捕获 `startMulti` 组 ID，经根节点动画服务槽现取引擎路由 `pauseGroup` / `resumeGroup` / `seekGroup` / `setDirectionGroup`；不依赖 `this`，解构后单独调用仍作用于同一次 `animate()`；仍可直接 `await`，组完成后调用 no-op）；`seek` 要求有限数字并 clamp 到 [0,1]，`setDirection` 接受 `"forward" | "reverse" | "alternate"`，非法参数抛 `TypeError`；`AnimationEngine` 新增 `setDirectionGroup`。

### 修复（动画控制面计时语义）
- **暂停/恢复续播**：`pause()` 记录暂停时刻并冻结进度（Running 与 delay 等待期均可暂停）；`resume()` 将实际暂停时长折入时间偏移后从暂停进度继续（不再重置 `startTime` 导致从头播放），`progress()` 在暂停态按冻结时刻读数。
- **seek 跳转与推进**：`seek()` 重设时间轴锚点并立即写入目标进度对应值，后续 tick 从该位置继续（修复原 `pauseOffset` 公式使 elapsed 变负导致冻结）；暂停态跳转保持暂停；Finished 后忽略。
- **延迟与循环计时**：`update()` 的 Pending→Running 不再重置 `startTime` 重复计算 delay；`nextDelayMs` 扣除暂停偏移；循环进入下一轮不再重复等待首轮 delay。
- **行为锁**：js_tests 新增 `test_animation_control_js_export`，覆盖 Promise 控制方法面与 thenable 保持、pause 冻结属性/进度、resume 保持 `startTime` 并续播、seek 立即写值与后续 tick 推进、setDirection reverse/forward/alternate 插值端点、非法参数 TypeError、解构调用、自然完成 resolve 及组结束后控制方法 no-op。

# 0.6.43 — 2026-12-26

### 修复（G2D clip 与录制缓冲收口）
- **G2D `clip()` 空实现收口**：新增矩形路径裁剪命令 `ClipRectC`，重放期转 `Graphics::clipRoundedRect`（与画布外框裁剪、嵌套裁剪求交及 save/restore 状态栈统一）；单轮廓轴对齐矩形路径（4 角点，允许闭合重复点）生效，空路径 no-op 且不消费当前路径；非矩形/多轮廓路径忽略并显式告警一次（不静默空实现）。
- **G2D `drawList_` 上界与录制缓冲复用**：所有录制入口统一走 `pushCmd`，在录制期即封顶 `kMaxCommands = 65536`（超限忽略后续命令并告警一次，不再等重放后才增长）；`reset()` 与溢出后清理只清元素保留 vector 容量复用，移除 `shrink_to_fit` 抖动；溢出截断落在 Save 之后时重放侧补齐 restore 保证 Graphics 状态栈平衡；新增 `commandCount()` / `commandCapacity()` 观测口。
- **行为锁**：core_tests 新增 G2D 矩形 clip/嵌套 save-restore PushClip/PopClip 平衡、非矩形告警忽略、空路径 no-op 与路径保留、命令录制期封顶、reset 容量复用、溢出后容量保留及 Save 截断平衡断言。

# 0.6.42 — 2026-12-26

### 修复（文本编辑一致性）
- **TextView 跨 run 删除与选区收口**：Backspace/Delete/选区删除统一走 `erasePlainRange_` 纯文本字节区间删除——光标恰在 run 边界时 Delete 删除下一 run 首字符（不再误删前一 run 整段），多字节 UTF-8 字符跨 run 完整删除；跨 run 选区删除保留首尾未删片段各自的样式与链接身份（末 run 后缀不再被并入首 run 样式）；同一 run 内删除保持单段不拆裂，`plainText_` 与 `content_` 同步更新。
- **TextArea / TextView Home/End 行级定位收口**：Home/End 定位当前视觉行行首/行尾（硬换行、软换行、空行均按行级，Shift 保留选区锚点）；未布局/宽度未知时按显式宽度或大宽度仅切硬换行兜底，不回退到文档首尾或 1px 字符级折行；TextView 连续 `\n`/尾随换行保留空行行记录与行高，空行 `lineForByte_` 命中该行；TextArea 懒排版在 frame 宽 0 时回退 NoWrap，上下方向键补 `ensureTextLayout`。
- **行为锁**：js_tests 新增跨 run 边界 Delete/多字节删除/跨 run 选区样式保留、TextView 空行与未布局 Home/End、TextArea 未布局与硬换行行级 Home/End、软换行视觉行 Home/End 断言。

# 0.6.41 — 2026-12-26

### 新增（文本字重与字体映射）
- **真实字重渲染（9 档）**：`FontWeight` Thin…Black 映射 CSS 100–900；可变字体（如仓库 `NotoSansSC-Regular.ttf` wght 轴 100–900）按目标字重设置轴值并缓存独立字面，静态字族在配置 `fontDirs` 与系统字体目录中按字重变体文件选最接近 face（如 `msyh/msyhl/msyhbd`、`arial/arialbd`）；`TextRenderPipeline::layoutText` 自动按 `TextLayoutConfig.fontWeight` 解析实际样式 face，字形携带样式 `FontId`、结果 `fontId` 保持基字体缓存键，9 档进入字形/排版缓存键。
- **按样式选字体与真实斜体**：静态字族按 `fontStyle` 优先选择真实斜体文件（如 Arial Italic），无真实斜体时回落 FreeType 12° 剪切伪斜体；`FreeTypeTextFace` 支持 wght 可变轴设值与斜体字面识别，样式字面继承基字体系统回退链；`TextLayout` 仅在伪斜体时标记 `glyph.italic`。
- **fontFamily / fontWeight 运行时映射**：`FontManager` 支持系统字族名、字体文件名与中文别名（微软雅黑/黑体/宋体/等线等）解析，检索配置字体目录与平台系统字体目录（清单缓存、路径规范化、TTF 优先，缺失回退系统默认）；`Text` / `Button` / `Checkbox` / `RadioButton` / `Table` 的 `fontWeight` / `fontFamily` / `fontStyle` 支持 `setProp` / `getProp` 运行时读写并失效排版缓存；Table 补齐 `fontFamily` 解析与绘制消费。
- **TextView 真实字重与样式**：run 的 `fontWeight` 解析扩展至 9 档名称与 100–900 数值，事件/剪贴板/主题 weight 映射同源；移除旧 Bold 绘制期 x+1 双画伪粗体；下划线/删除线度量按 run 样式 face 解析；core_tests 新增字重/斜体/字族/运行时映射行为锁，golden 基线同步更新。

# 0.6.40 — 2026-12-26

### 新增（文本域隔离）
- **字形上传队列按窗口分域**：每个窗口运行时拥有独立文本域（`TextRenderPipeline` 作用域解析），共享只读 `FontManager`/字体 Face，按窗口拆分 `TextCache`、图集页/LRU、待上传队列、量化 DPI 键与排版 epoch；`GlyphRenderer` 显式绑定所属窗口文本域，只消费/重入队本域字形上传，新窗口按自身图集状态重建并上传，窗口/后端销毁只清理自身域。
- **DPI 缓存键与域内失效**：`GlyphKey` 与 `TextLayoutResult` 增加量化 DPI 键并参与 `matchesKey`；DPI 变化仅切换本域键并递增本域排版 epoch，不再跨窗口清页或整页失效；旧 DPI 条目由域内页 LRU 自然淘汰。
- **上传与异常条目设界**：待上传像素/任务队列（5 MiB / 4096 任务）与 `unfittable` 条目（64 条 LRU）设上限；重入队保持队头优先并受队列预算约束，超限尾部任务回投失效键由 UI 下帧重打包；图集页淘汰同步清理本页待上传任务。
- **共享字体并发安全与停机清理**：`FontManager` 容器互斥，`FreeTypeTextFace` 增加可重入 face 互斥锁覆盖 UI 塑形/度量与渲染线程栅格化共享 `FT_Face`/`hb_font` 访问；`RenderBackend` 增加文本域绑定/解绑语义入口，`RenderThread` 初始化绑定、停机解绑并销毁后端。

### 修复
- **多窗口字形上传串域与新窗口缺字**：修复进程单例字形缓存/DPI 状态导致首窗口渲染线程取走全部上传队列、新窗口命中 packed 缓存不重传的问题。
- **图集 LRU 淘汰当前条目 UAF**：`packGlyph` 页淘汰时排除当前正在重打包的缓存条目，避免持引用回写已释放节点。
- **空文本排版缓存恒 miss**：`layoutText` 在无字形时同样完整回填排版配置键，`matchesKey` 可命中复用。

# 0.6.39 — 2026-12-25

### 修复
- **Layer 初始激活、命中与位置归一化**：初始 `active:true` 图层在树服务接线后自动注册并全屏布局；自由模式 modal 遮罩参与命中阻断；`position` 锚点值对大小写/连字符/下划线归一化；离树或服务未接线的激活/失活/绘制路径做空指针防护。
- **Tabs 选中索引越界**：构造、reconcile 与 `setProp` 统一将 `selectedIndex` 夹紧到有效标签范围（空列表归 0），避免越界访问和残留空面板。
- **Expansion 显式宽度被忽略、头行带被背景覆盖**：保留显式 `width`/`widthPct` 不再被父约束宽覆写；绘制顺序改为自身背景 → 头行带底色 → 子级。
- **日期时间选择器面板越界与非当月格点击**：面板增加横向视口 clamp；前导/尾随补格解析为真实上月/下月日期不再误触取消关闭；展开期间值或 `mode` 运行期变化同步 pending、滚轮与面板尺寸。
- **Table 滚动补偿与高数据虚拟化**：行点击和滚动条命中补祖先 `scrollCompensation`；父高度无界时按根视口封顶保留内部滚动与冻结表头；reconcile 新增解析值全等门避免无变化重排。
- **Input/TextArea/TextView 尺寸测量与编辑收口**：显式宽高统一 border-box（显式值含 padding），自动宽高按内容/约束解析；TextView 占位符参与自动测量与绘制，编辑与字号/rows 变更补 `requestLayout`；Home/End 改为当前行行首/行尾；TextView 光标闪烁恢复状态更新并补周期重绘定时器；Input 换值光标夹紧到 UTF-8 边界、密码模式禁复制、粘贴校验控制符与数字白名单；TextArea/TextView 粘贴清洗控制符并遵守 `maxLength`。
- **transform/opacity 未覆盖自绘内容**：统一下沉到 `View::encodeList` 包裹完整 `onDraw`（自绘文字/图形、子级与焦点环均跟随），移除组件重复应用；父级继承绘制状态变化整子树重编，恢复默认值不残留旧矩阵或透明度。
- **List/LazyList 首尾栏生命周期与 LazyList 状态清理**：header/footer 纳入解绑、挂载/卸载通知、主题解析、整树标脏/重排清理与树服务通知；LazyList 换源先按旧源解绑在窗行并新增清源接口，reconcile 支持 `itemBuilder` 身份变化重建数据源、移除 `items`/`source` 或命名源类型失配时清空；List 首尾栏移除/非对象时同步清理；JS children 由数组变为非数组/缺失时清空旧子树并触发卸载。

# 0.6.38 — 2026-12-25

### 新增（LazyList 滚动交互）
- **触摸 Pan 拖拽与比例滚动条**：LazyList 支持内容 Pan 拖拽（与滚轮共享窗口 diff / 边界夹紧 / onScroll 通报）、主轴比例滚动条（`showScrollbar` / `scrollbarThickness` / `scrollbarColor` / `scrollbarTrackColor`，滑块 1:1 拖拽、点轨道跳转、拖拽压暗反馈）与 `scrollX` / `scrollY` 的 `getProperty` 回显。
- **LazyList 轴口径统一**：垂直模式行宽取视口交叉轴宽、header/footer 占上下；水平模式行高取视口交叉轴高、header/footer 占左右，行沿主轴排列，`contentSize` 主轴 = header/footer 主轴尺寸 + 行总长；视口统一扣 padding 与滚动条条带。

### 修复
- **View 自身 requestLayout 尺寸不变时丢失重排**：`View::layout` 将 `needsMeasure_/subtreeMeasure_` 纳入 `onLayout` 触发条件，固定尺寸容器的运行期属性修改（如 Flex justifyContent）不再被子项位置旧值吞掉。
- **ScrollView / List / LazyList 忽略 widthPct-heightPct**：视口尺寸改走 `resolveEffectiveSize` 统一解析显式 px、百分比与 min/max 宽高，border-box 口径与只读尺寸一致。
- **Tabs 忽略显式尺寸与 padding**：补齐 width/height、widthPct/heightPct、min/max 与 padding 百分比解析，标签条/内容区按 border-box 内缩，标签命中与绘制同源。
- **Table / Dropdown / DateTimePicker 忽略百分比尺寸**：测量支持 widthPct/heightPct 与 min/max 钳制，显式高度继续不叠加 padding、自动高度保持内容 + padding。
- **扩展组件忽略百分比尺寸**：Chart / Trend / Gauge / G3D / Video / G2D 补齐 widthPct/heightPct 与 min/max 尺寸钳制。
- **ListLayout 命中忽略 pointerEvents 与裁剪**：hitTest 遵循 `none` / `box-none` / `auto` 三态，仅滚动内容裁剪区（扣 padding 与首尾栏）内命中子项，首尾栏与 padding 边带不穿透。
- **disabled 滚动容器仍响应滚轮**：事件阶段②滚动链与拖拽交递跳过禁用节点，ScrollView / List / LazyList / Table 的 applyScroll 对 disabled 直接拒绝，并继续上探外层可滚祖先。
- **LazyList 行槽位与水平模式 header/footer/contentSize 轴向错误**：垂直/水平行交叉轴尺寸改取视口对应轴，水平模式 header/footer 占左右并按主轴重写测量、布局、裁剪、命中与 onScroll 视口尺寸。
- **LazyList 拖动时悬停目标悬空崩溃**：`EventRouter::updateCursor` 解析悬停指针形状前先剪除已销毁 hover 目标并逐级校验 `TargetLiveness`，虚拟行出窗销毁旧行后鼠标继续移动不再对悬空指针调用 `cursorShape()`。

# 0.6.37 — 2026-12-25

### 新增（布局能力补齐）
- **尺寸约束 min/max**：ViewProps 新增 `minWidth` / `maxWidth` / `minHeight` / `maxHeight`（px 或 `"120px"`），接入属性总线（`Layout` 标志）与运行期读写；对显式尺寸与内容自适应结果统一钳制（先 max 后 min，min 优先），View / Flex / Grid / Stack / List / ScrollView / LazyList 及 absolute 子项同口径生效。
- **Flex 增强**：`ContainerProps` 新增分轴 `columnGap` / `rowGap`（`-1` 未设哨兵，回退 `gap`，显式 `0` 有效）；子项新增 `alignSelf`（覆盖容器 `alignItems`）与 `flexBasis: "auto"`（按显式尺寸或内容自然主轴尺寸起步，再按 grow 权重分配剩余）；`alignItems: "stretch"` 不再覆盖子项显式交叉轴尺寸。
- **Grid 轨道与自动行高**：`columns` / `rows` 支持数字（等价等分 `fr`）、轨道字符串/数组：`100px` / `1fr` / `auto` / `50%` / `minmax(a,b)`；统一轨道求解器按固定/百分比/auto 先占位、fr 分剩余；有界高度下 auto 行取内容高、fr 行分剩余、fixed 行取定值，无界时保持内容包络自动行高。
- **Grid 子项对齐覆盖**：新增 `justifySelf` / `alignSelf`（`auto` 继承容器 `justifyItems` / `alignItems`，其余 start/center/end/stretch 覆盖格内对齐）。
- **百分比 margin/padding**：`EdgeInsets` 新增百分比字段与 `resolved(basisWidth)`，JS 支持单值/数组/对象边写 `"10%"`（含动画插值同步）；布局容器四边统一按父内容宽解析（CSS containing block 口径，无界回退 0）。
- **overflow 裁剪控制**：ViewProps 新增 `overflow: "visible" | "hidden"`（默认 `visible`），接入属性总线；仅 `hidden` 将子级绘制与命中裁剪到 padding 内容盒（圆角随 `borderRadius - padding` 内缩），替代旧 `borderRadius > 0` 隐式子树裁剪。
- **容器属性运行时总线**：新增 `kwik.layout.container_props_bus`；Flex / Grid / List 的容器属性（`direction` / `flexWrap` / `justifyContent` / `alignItems` / `gap` / `columnGap` / `rowGap` / `columns` / `rows` / `gridAutoFlow` / `justifyItems` / `scrollDirection` / `dividerColor` / `dividerHeight`）支持 `setProp` / `getProp` / ref 运行期修改并触发重排，非法值拒绝保持原值。
- **文档与 demo**：View / Flex / Grid / Stack / List / ScrollView / LazyList / Layer 组件文档、布局系统文档与 docsite 属性表同步 min/max、对齐覆盖、Grid 轨道语法、百分比边距与 overflow 语义；`test/ui/glass.js` 迁移为显式 `overflow: "hidden"`。

### 修复
- **`alignItems: "stretch"` 覆盖显式交叉轴尺寸**：子项显式写有交叉轴尺寸时保留原尺寸（按 start 摆放），仅未写交叉轴尺寸的子项拉伸到行区。
- **`columns` / `rows` 仅支持整数等分**：支持轨道列表语法并保留数字写法等价等分 fr 的旧行为；显式轨道不足时自动补隐性 auto 轨道。
- **有界高度下 Grid 无法表达非等高行**：行轨道支持 auto / fr / fixed 混排求解，auto 行按内容、fr 行分剩余、fixed 行取定值。
- **`borderRadius > 0` 隐式裁剪子树**：移除默认裁剪，改为显式 `overflow: "hidden"` 控制，默认 `visible` 时子级越界绘制与命中不再被圆角容器静默截断。
- **Flex 子项无法单独覆盖对齐**：补齐 `alignSelf` 与 Grid `justifySelf` 解析、属性总线与布局消费。
- **Flex 主轴/交叉轴间距不能独立设置**：`columnGap` / `rowGap` 独立生效，未设置回退 `gap`，显式 `0` 不被当成未设置。
- **`flexBasis: "auto"` 缺失**：grow 项按显式尺寸或内容自然主轴尺寸起步；属性总线与 `getProperty` 同步回显 `"auto"`。
- **百分比 margin/padding 不生效**：布局容器按父内容宽解析百分比边距，修正文档中"暂不支持"旧口径。
- **容器属性无法运行期修改**：Flex / Grid / List 容器属性接入 `setProp` / `getProp` / ref 总线，修改触发重排。

# 0.6.36 — 2026-12-25

### 新增（统一定位模型）
- **共享 out-of-flow 定位器**：新增 `kwik.layout.out_of_flow`（`solveOutOfFlow` / `solveOutOfFlowAxis`），统一 absolute 几何规则：相对直接父内容区、缺省轴 0（内容区左上角）、单边贴边、同轴双边且无显式尺寸（px/百分比）拉伸填满、显式尺寸优先、末尾叠加 x/y。
- **全布局容器接入 absolute**：View / Flex / Grid / Stack / ScrollView / Layer / List 支持 `position:"absolute"` 脱离流——不占流位、不参与父自动宽高；List absolute 子项可定位并计入滚动范围，ScrollView 内容总尺寸按实际 frame 包围盒计算，Layer 自由模式以 base 内容原点为基准、容器模式 absolute 不参与容器自动高度。
- **`x/y` 统一为最终位置偏移**：删除 `hasExplicitX/Y`；x/y 叠加在流式/绝对定位结果之上，不触发脱离流、不参与流测量；各布局容器流式子项统一消费 x/y 偏移。
- **`align` 废弃**：保留解析与属性总线兼容（旧代码不报未知属性），不再触发布局或脱离流；demo / 文档 / 单测迁移至 Stack 默认居中、Flex 对齐或 `position:"absolute"`。
- **文档与 demo**：View / Stack / Flex / Grid / ScrollView / List / LazyList / Layer 组件文档、布局系统文档与 docsite 页同步统一定位语义；View 旧 x/y 坐标用法迁移为 `position:"absolute"`。

### 修复
- **Stack absolute 缺省轴居中与拉伸误判**：缺省轴改为 0（左上角），同轴双边拉伸仅在该轴无 px/百分比显式尺寸时生效，absolute 子项不再参与 Stack 自适应宽高。
- **旧 x/y 隐式脱流导致定位二义**：移除 `hasExplicitX/Y` 隐式定位门，脱离流统一只认 `position:"absolute"`，流式与绝对定位的 x/y 统一为最终偏移。
- **List 脱离流子项被流式排布吞掉**：absolute 子项不再占用行位或计入容器自适应高度，定位后的实际 frame 并入滚动内容范围。
- **ScrollView 内容范围未反映实际摆位**：内容总尺寸改为按子项实际 frame 包围盒计算，absolute 子项相对内容区定位并计入滚动范围。
- **Layer 容器自动高度被 absolute 子项撑开**：容器模式测量排除 absolute 子项，absolute 子项改在容器内容区内按统一规则定位。

# 0.6.35 — 2026-12-24

### 新增（Grid 布局补全 / 定位与层叠）
- **自动排布与 dense**：`ContainerProps` 新增 `GridAutoFlow`（`row` / `column` / `row dense` / `column dense`），JS 容器属性 `gridAutoFlow` 解析对应值（兼容 `row-dense` / `column-dense` 连字符写法）。`ViewProps::gridRow` / `gridColumn` 默认改为 `-1` 自动哨兵（显式 `0` 仍是有效坐标，负值按 auto）；未写坐标的可见子项不再全部叠在 `(0,0)`，按声明顺序与流方向填入空位并在满行/满列时扩展隐式轨道，dense 模式每项从 `(0,0)` 回填先前空洞。
- **显式放置、span 语义与越界夹紧**：双坐标显式项优先占格，坐标夹紧到显式 `columns × rows`，span 夹紧到剩余轨道；仅写行或仅写列的项在锁定轴定位、自动轴扫首个连续空位并可按需扩展隐式轨道；span 按完整矩形占位（自动排布跳过被跨格覆盖的所有格子），隐藏子项不占格。`planGrid` 统一产出放置方案供 `onMeasure` / `onLayout` 共用。
- **格内对齐**：容器属性 `justifyItems`（水平）/ `alignItems`（垂直）映射到 `ContainerProps::gridJustifyItems` / `gridAlignItems`，支持 `start` / `center` / `end` / `stretch`（含 `flex-start` / `flex-end` 别名），默认 `stretch` 保持旧"填满格内可用区"行为；非 stretch 按子项测量尺寸在扣除 margin 的格内区域对齐。`alignItems` 一次 `getEnum` 同时写入 Flex 交叉轴与 Grid 垂直对齐字段（Flex 默认仍为 `start`）。
- **自动行高**：无显式 `height`/`heightPct` 且父高度无界时，容器高 = 各行内容高包络 + `rowGap` + padding，各行按自身内容高排列；跨行项高度不足时按跨度升序把缺口补给其末跨行（跨格矩形含内部 `rowGap`）。显式高度/百分比或有界父高时保持各行等高均分。
- **Grid 子项属性总线**：`gridRow` / `gridColumn` / `gridRowSpan` / `gridColumnSpan` 接入 ViewProps 运行时总线（手写 reader/writer，`PropFlags::Layout`），`setProp`/动画修改会触发重排。
- **Stack 定位属性接入总线**：`top` / `left` / `right` / `bottom` 映射 `abs*` 哨兵字段（`Layout | Anim`），`position` 映射 `absolute`（`Layout`；reader 回显 `absolute` / `relative`），运行期 `setProp` 可写；旧生成名 `absTop` / `absLeft` / `absRight` / `absBottom` 退役。Layer 自身 `position` / `anchor` 锚点保留专有拦截并补 `getProperty` 回显。
- **`z` 层叠通道**：`z` 接入属性总线（手写 int↔double 读写，不带 Layout/Anim 标志），运行期 `setProp`/绑定可写。
- **文档**：Grid 组件文档与文档站/demo 补充自动排布、dense、格内对齐示例与属性表，修正"无自动排布"旧描述；View / Stack 与布局系统文档同步定位属性名、`z` 绘制升序/命中降序语义。

### 修复
- **`z` 未解析与层叠顺序未统一**：解析器补齐 `z`（四舍五入取整、拒绝非有限值），`ScrollView::onDraw` 与 `ListLayout` 绘制/命中补齐 z 稳定升/降序排序，`View` / `Stack` / `ScrollView` / `List` / `Layer` 同级绘制统一升序、命中统一降序，运行期修改 `z` 触发父级引用段重建与重绘。
- **Grid 测量宽度误用 `rowSpan`**：子项测量宽度改按 `gridColumnSpan` 计算并扣除水平 margin（此前误用 `gridRowSpan` 作列跨度）；`onLayout` 共用放置规划并夹紧越界行列与 span，越界项不再溢出网格。
- **Grid 自动行高被子项无穷高撑开**：无显式尺寸且高度无界的子项测得非有限高度时按 0 计入行高包络，避免整行/整表被撑成 `INF`。

# 0.6.34 — 2026-12-20

### 修复
- **Channel 无 handler 拒绝路径回收/异常收口**：`jsCall` 无 handler 分支统一走 `rejectCall`，释放 `JS_Call` 返回值并清理 pending 异常与 `pendingCalls_` 引用，避免挂起异常污染后续 JS。
- **Channel shutdown 取消挂起 timeout 协程**：`TimeoutAwaitable` 登记可取消状态，`Channel::shutdown` 清空定时器前显式失败唤醒挂起协程，协程帧经 `ChannelShutdownCancelled` 正常析构且不回写旧 Promise；shutdown 期间阻断 `postToMain`，防止 HMR reload 后旧 ctx 响应任务执行。

# 0.6.33 — 2026-12-20

### 新增与修复
- **开发模式 JS 对象/堆趋势日志**：`KwikRuntime` 在源码/热重载模式（`enableHotReload=true`）下每 5s 输出 `[dev:js] objects=<n> (delta=<n>) heapBytes=<n> (delta=<n>) mallocCount=<n> (delta=<n>)`，复用 500ms GC 采样快照；生产字节码模式不输出，便于长跑观察对象泄漏趋势。
- **View 移动构造补齐漏搬成员**：搬移借根标记与 State 绑定四件（`binding_/bindKey_/boundPropName_/boundTypeHint_`）、焦点/保留式清单（`publishedList_/pendingList_/listDirty_`）、脏标记与上次绘制范围、增量测量缓存、树服务槽 `treeSvc_[]`、生命周期/交互态，并将源对象清为安全空壳；`fixChildrenParent` 容忍 reconcile 空槽。
- **Graphics 移动构造/赋值补齐漏搬成员**：搬移 `sinkStack_`、`dirtyRectAccum_`、`baseScale_` 并清空源对象对应状态，移动后绘制 sink、伤害累加与逻辑域缩放换算保持一致。

# 0.6.32 — 2026-12-20

### 工程与构建
- **测试目标与示例解耦**：新增 `KWIK_BUILD_TESTS`（默认 ON）独立控制单测、探针、golden/perf；`KWIK_BUILD_EXAMPLES` 仅控制 `example` 窗口示例。顶层在任一选项开启时进入 `test/`，golden/perf 另需 `example` 目标存在；`KWIK_BUILD_EXAMPLES=OFF -DKWIK_BUILD_TESTS=ON` 可独立构建并运行 6 项 headless 测试。

### 修复
- **常驻编译警告清理**：`quickjs` 引入期间临时摘除父目录 Windows 版本宏，消除其目标的 `_WIN32_WINNT redefined` 警告；`QuickJSContext::callFunction` 与 `JSValue` 默认初始化移入实现单元，消除导出模块的 `-Wexpose-global-module-tu-local` 警告。
- **健壮性补丁**：`JSStateBinding` 检查 `JS_SetPropertyStr` 返回值并记录异常（键名 + 异常文本/栈）；`Scheduler` 未初始化时使用惰性默认资源并告警一次，`Application::run` 提前完成初始化；`Graphics` 清理状态更新的无害死分支；`Utf8ToWide` 校验两次 `MultiByteToWideChar` 返回值和长度溢出。

# 0.6.31 — 2026-12-20

### 新增（统一交互态）
- **通用 hover / pressed 状态机**：`View` 基类统一维护 hovered / pressed 状态
  （HoverEnter/HoverLeave、PointerDown、PointerUp 滚差命中回收 hovered、
  PointerCancel/禁用清态），新增独立嵌套样式 `hover` / `pressed`
  （`background` / `borderColor` / `shadow` / `scale`，颜色支持 `@token`），
  由 `drawSelfContent` / `activeScale` / `effectBounds` 统一消费；普通容器与
  文本输入默认不启用 pressed 视觉。
- **Button 迁移统一交互态**：Button 状态机改用 `View` 基类状态跟踪，旧 7 键
  （`hoverBackground` 等）、`ButtonStateProps` / `buttonState()` 与
  `pressedScale` 兼容保留，视觉与默认值零回归；显式嵌套 `hover` / `pressed`
  样式优先于旧键。
- **交互控件默认反馈**：Checkbox / RadioButton 低透明主题色状态层；Switch 轨道、
  Slider 激活段与滑块描边色阶；Tabs 标签 hover/pressed 子区域态层；Dropdown /
  DateTimePicker 触发区状态层与菜单项/日历格 pressed 态；Expansion 头行带
  （`hoverBackground` 非透明时按下再压暗）、TreeMenu 行、SpinBox 箭头与滚动条
  拖拽滑块补 pressed 反馈；Keyboard 多键独立按下与文本选区保持子区域特例。
- **文档**：View / Button / Checkbox / RadioButton / Switch / Slider / Tabs /
  Dropdown / Expansion / SpinBox / ScrollView / TreeMenu / Table 组件文档与
  主题系统文档补充统一交互态契约。

### 修复
- **LazyList 命令式 scrollY 越界后整列空白**：`updateWindow` 先按夹紧后的
  滚动偏移计算可见窗口；此前直接用未夹紧的 `99999` 选窗口只建末行，随后才
  夹回合法末端，导致 `scroll_events` 自检脚本滚动后列表只剩末行（其余行空白）。
- **滚动容器橡皮筋越界期滑块探出轨道**：上托/下拉越过内容边界时显示偏移
  经阻尼可超出 `[0,max]`，`ScrollView::updateThumbs` 与 `Table::onDraw` 的
  滑块比例现夹回 `[0,1]`，滑块停在轨道两端不再探出视口/表格底部；同步补充
  `scroll_events` 左侧内容行文字（原为无字色块，滚动反馈不可见）。

# 0.6.30 — 2026-12-20

### 新增（主题系统）
- **Table / TreeMenu / ProgressRing / Line 接入主题**：四组件全部颜色属性接入
  `resolveThemeDefaults`，支持 `"@token"` 引用（优先于默认回填）；未显式设色时
  透明哨兵按语义主题色回填——Line `color`→`divider`；Table `headerColor`/
  `stripeColor`→`surfaceVariant`、`headerTextColor`/`rowTextColor`→`onSurface`、
  `borderColor`→`divider`、`sortArrowColor`→`onSurfaceVariant`；TreeMenu
  `textColor`→`onSurface`、`iconColor`/`arrowColor`→`onSurfaceVariant`、
  `checkboxColor`→`primary`、`hoverBackground`→`surfaceVariant`；ProgressRing
  `trackColor`→`outline`、`startColor`/`endColor`→`primary`（主题默认单色环）。
  显式字面色保持原值，运行时换肤随 reconcile 重解析。
- **主题字段覆盖检查**：新增 `scripts/check_theme_coverage.py` 并接入
  `scripts/check_release.py`，校验含 `Color` 成员的 `*Props` 结构体均已完成
  `resolveThemeDefaults` 逐字段覆盖（存量未接入组件显式登记待迁），防止新增
  颜色属性静默漏接主题。

# 0.6.29 — 2026-12-19

### 修复
- **鼠标点击 Switch 出现矩形焦点框**：统一焦点环改为 focus-visible 语义——
  `DispatchEvent::focusVisible` 区分聚焦来源（`FocusManager::process` 指针命中派生
  的 `FocusGained` 标记 false，键盘 Tab/程序化 `applyFocus` 保持 true）；`View` 仅
  在 `focusVisible` 时绘制焦点环，且已聚焦控件被指针按下时立即清环。
- **Switch 键盘焦点环形状**：新增 `View::focusRingRadius()` 虚钩子，Switch 覆写为
  胶囊半径（原来沿用 `borderRadius=0` 会画成矩形框）；键盘聚焦显示胶囊环，鼠标点击
  不再出现任何焦点框。更新焦点环文档并补指针聚焦/胶囊环行为锁。

# 0.6.28 — 2026-12-19

### 修复
- **State 嵌套 Proxy 强缓存泄漏导致长期运行卡死**：`state.tabs = ...` /
  `State.update({tabs})` 等顶层 key 每次替换数组或对象时，`StateData::nestedProxies`
  对新 target 缓存 Proxy（Proxy 强持原对象），旧 target 的整条子图（串口助手中的
  旧 `tabs` / tab / `logLines` 数组与日志行）永不被 GC 回收，最终打满 QuickJS
  64MB 内存上限，JS 分配失败、界面停止刷新并出现串口 `未连接` 错误。新增
  `stateDropNestedForTopKey`：State 顶层写入（`state_set_property` /
  `js_state_update`）及 HostState 回填（`materializeNativeScalar` / `applyPending`）
  替换 key 时，按 `nestedTopKeys` 归属释放该 key 下全部嵌套 Proxy 缓存，保持
  存活对象代理身份稳定的同时允许旧子图回收。新增 128 次大数组替换 + GC 后堆
  占用行为锁（修复前 >8MB，修复后约 0.24MB）。

# 0.6.27 — 2026-12-19

### 修复
- **TextView 字形水平叠画（连续 `j`/`jf`/`jl` 重叠）**：`LineGlyph` 新增
  `inkOffsetX`，记录塑形结果 `g.x` 相对段内落笔点的偏移（FreeType
  `horiBearingX` + HarfBuzz `x_offset`）；`onDraw` 绘制坐标改为
  `落笔 x + inkOffsetX`，不再丢弃 `g.x` 中的墨迹原点信息。此前 `j` 等负
  bearing 字形（Noto Sans SC 13px：bearingX=-1、ink 宽 5 > advance 4）被整体
  右移 1px 侵入下一字形，串口日志连续 `jf`/`jl` 出现压字；选区/下划线按落笔位
  收口不随 bearing 漂移。新增真字体两 run 逐字形水平坐标行为锁。

# 0.6.26 — 2026-12-19

### 新增（手势事件面 / 滚轮归一 / 指针取消收口）
- **DoubleTap 识别与手势槽位**：`GestureRecognizer` 新增双击识别（同一目标 400ms 内两次
  Tap 且位移 ≤6px；第二击顺序产出 `Tap` 后补 `DoubleTap`，触发后清锚防三连击连锁，不同目标/
  超时重置）；`View` 新增 `onDoubleTap` 槽并映射事件码 11，未消费沿祖先冒泡。
- **Pinch / Rotate 双指手势**：`GestureRecognizer` 基于双指基线识别缩放（间距变化 >6px）与
  旋转（夹角累计变化 >3°，顺时针为正），产出 `PinchBegin/Move/End`、`RotateBegin/Move/End`；
  载荷 `scale`（相对起点倍率，Begin=1）、`rotation`（累计角度°，Begin=0）、`dx/dy`（质心
  累计位移），Begin 位置为基线质心；双指期间抑制单指 Pan/Tap，任一指 Up/Cancel 先补 End 再
  `PointerCancel` 收尾；事件码 13–18 映射 `View` 的 `onPinch*` / `onRotate*` 槽并支持祖先冒泡；
  JS `PointerArgs` 载荷补 `scale` / `rotation`。
- **多指平台输入**：Android 逐指针处理 `ACTION_POINTER_DOWN/UP`、`MOVE` 下发全部活跃指针、
  `ACTION_CANCEL` 对全部指针发 Cancel，并支持 `ACTION_SCROLL` 滚轮；Wayland `wl_touch` 改为
  多触点位置表（逐 id Down/Move/Up，Cancel 逐点透传）；鸿蒙壳遍历 `touchPoints[]` 按点类型
  转发 `onTouch`（各触点 id → pointerId）。
- **滚轮归一化（deltaMode / 惯性 / 冒泡）**：新增 `ScrollDeltaMode`（Pixel=0 / Line=1 /
  Page=2，与 DOM deltaMode 同序）；`RawEvent` / `DispatchEvent` 携带 `deltaMode` 与
  `scrollInertia`；`EventTarget::applyScroll(dx, dy, mode)` 由 ScrollView/Table/LazyList/
  ListLayout/Dropdown/DateTimePicker 按单位换算（Line 保持既有步长，Pixel 直滚，Page 按视口页）；
  Win32 横向滚轮右倾取负与 Wayland 同号；Wayland 在同一 `wl_pointer.frame` 聚合 `axis` 与
  `axis_discrete`（离散优先）避免重复滚动，水平轴符号归一；Android `ACTION_SCROLL` 接入；
  `View` 新增 `onWheel` 槽（载荷 `{x,y,gx,gy,deltaX,deltaY,deltaMode,inertia}`，返回 true
  消费阻断滚动链，未消费沿祖先链上探）；`ScrollArgs` 新增 `inertia` 字段，ScrollView 惯性
  fling / 回弹物理帧标 true。
- **PointerCancel 事件面与平台收口**：`View` 新增 `onPointerCancel` 槽并加入祖先冒泡；
  Win32 在窗口失活或 `WM_CANCELMODE` 时若持左键捕获先合成 PointerCancel 再收尾；Android /
  Wayland / 鸿蒙多指取消逐指针透传；DRM 在 `SYN_DROPPED` 时合成 PointerCancel 并清按压态。
- **文档与测试**：更新 View/ScrollView 组件文档、组件总览与 Android/鸿蒙指南；新增
  DoubleTap/Pinch/Rotate 手势行为锁、deltaMode/onWheel/inertia 行为锁以及 JS 手势/滚轮载荷
  行为锁。

# 0.6.25 — 2026-12-19

### 新增（语义键码契约 / 平台翻译 / JS 键名）
- **语义键码模块 `kwik.core.keys`**：新增 `Key` 枚举（数值与 Win32 VK 对齐：Backspace/Tab/Enter、
  修饰键、导航键、小键盘、F1–F12、数字/字母、标点共 100 键）与修饰位常量
  `kKeyModCtrl/Shift/Alt/Meta`；提供 `keyValue`、`isKnownKey`、`keyFromUint32`、
  `keyFromWinVK`、`keyFromChar`、`keyName`（DOM 风格逻辑键名，US 布局 Shift 折算）、
  `keyCodeName`（DOM 风格物理键位名）、`keyToAscii`、`keyConstants`（JS `keys` 对象导出源）。
- **平台翻译**：Win32 键盘事件经 `keyFromWinVK` 规范化并补 Meta 修饰位；Wayland/DRM 的
  evdev 键盘共用 `input_evdev.h` 新翻译槽（`Translation`/`Translator`/`setTranslator`，
  输出语义键码 + 文本码点，默认 US 表，保留 xkb keymap 可选接入点）；Android 新增
  `input_android.h`（`AKEYCODE_*` + `metaState` → 语义键码/修饰位），`window_android.cpp`
  按新口径产出键盘事件并丢弃未知键；鸿蒙新增 `input_harmony.h`（XComponent KeyCode →
  语义键码）与 `PlatformWindowHarmony::onKey`（可打印键按 US 表合成 `TextInput`），
  壳示例注册 `OH_NativeXComponent_RegisterKeyEventCallback` 并下传 action/code/modifier。
- **JS 契约**：`kwikui` 模块新增冻结常量对象 `keys`（如 `keys.Enter === 13`、
  `keys.Escape === 27`），由 `keyConstants()` 与 C++ 枚举同源生成；`onKeyDown`/`onKeyUp`
  事件对象新增 DOM 风格 `key`、`code` 字符串（保留 `keyCode`/`modifiers`/布尔修饰键
  兼容字段）；`Keyboard` 的 `onKey` 事件同样补 `key`/`code`（功能键按键码命名，可打印键
  由 `value`/`charCode` 按 US 布局反推物理键位）。
- **组件键码收口**：事件路由 Esc/Tab、`View` 键盘激活、Input/TextArea/TextView/Text、
  Tabs/Slider/Dropdown/DateTimePicker/Layer/TreeMenu/Keyboard 统一改用 `Key` /
  `keyValue` / `kKeyMod*` 常量替代散落魔法数字；`RawEvent`/`DispatchEvent`/`KeyArgs`
  键码注释统一为语义键码口径。
- **文档与测试**：新增 `docs/10. 键码契约.md`（枚举表、C++ API、四平台翻译、JS 契约与
  边界），更新组件总览、快速上手、Keyboard 组件文档及 Android/鸿蒙指南；新增 C++ 键码
  映射/evdev 翻译槽/鸿蒙与 Android 映射行为锁及 JS `keys` 对象、`e.key`/`e.code`、
  虚拟键盘 `onKey` 行为锁。

# 0.6.24 — 2026-12-19

### 新增（焦点栈 / 弹层归还 / 树键盘导航）
- **FocusManager 焦点栈**：新增 `pushFocus` / `popFocus` / `focusStackDepth` / `clearFocusStack`。弹层打开时压入当前焦点快照（无焦点压空帧保持作用域配对），关闭时 LIFO 弹栈并通过 `applyFocus` 归还（完整 FocusLost/FocusGained 与焦点变化钩子）；归还目标已销毁或 disabled 时清空当前焦点而不回填悬空指针；根切换与整树 `reset` 清栈，树重建软复位保留栈。
- **弹层归还**：Dropdown / DateTimePicker 打开时压栈并锚定触发器，ESC / Tab / 选中 / 外部点击 / 关闭属性 / 节点销毁统一弹栈归还；触发器进入 Tab 焦序并支持聚焦态 Enter/Space 打开（`keyboardActivate`）。激活的模态 LayerView（Dialog 语义）作为焦点陷阱：打开时压栈并聚焦层内首个可聚焦控件（无可聚焦项则清空焦点），Tab/Shift+Tab 只在层内循环；ESC / maskClosable / `active=false` / 模态属性翻转 / 节点销毁统一弹栈归还；修复延迟注销窗口内重新激活跳过布局与焦点同步的问题。
- **Esc/Tab 契约统一**：LayerStack 作为事件根实现 `collectFocusables`（顶层模态陷阱只收集层内焦序，否则 base + 活跃图层）与 `findTabDismissConsumer`（顶→底寻找瞬态弹层，遇模态陷阱即停）；Tab 命中 Dropdown 菜单 / DateTimePicker 面板时先按 ESC 同路关闭并归还焦点，再继续焦序前/后移。
- **TreeMenu 键盘导航**：TreeMenu 进入 Tab 焦序；聚焦后高亮活动行（行内 2px `#4285F4` 描边，基类不再叠整树外框）并自动 reveal（超视口滚动定位；扩展/折叠新增行在布局帧后定位）；`↑/↓` 行间移动、`←` 折叠/回父、`→` 展开/进首子、`Home/End` 首末行、`Enter` 同点击行区（非叶开合 + `onTreeExpand`/`onTreeSelect`）、`Space` 切换级联勾选；点击行同步活动行；失焦保留活动行记忆；`getProp/setProp` 补全继承 ScrollView 的 `scrollX/scrollY/direction`。

### 修复
- `scripts/kwik_sync17.py` 在 Windows GBK 控制台输出含替换字符时同步完成后打印崩溃：输出流统一 UTF-8 降级替换。

# 0.6.23 — 2026-12-19

### 工程与交付（交付基座）
- **发布一致性门禁**：新增 `scripts/check_release.py`，校验 CMake `project(VERSION)`、
  `docs/CHANGELOG.md` 顶部版本、中英文 README 徽章（版本与 C++26 / C++17 双构建）、
  双模式指南 ctest/smoke 统计、交付必需文件与 git 跟踪文件卫生（临时副本/日志/备份）。
- **GitCode Actions 卫生流水线**：`.gitcode/workflows/hygiene.yml` 在 push/PR 到 main 时
  运行发布一致性、转译规则自测（12 样本）、cxx17 快照新鲜度校验。
- **双模式门禁增强**：`scripts/kwik_gate17.py` 增加发布卫生步骤；构建树缺失时自动
  configure（cxx17 树自动附加 `-DKWIK_BUILD_STD=cxx17`）；新增 `--only-hygiene` /
  `--skip-install-diff` 选项。
- **交付与发布文档**：新增 `docs/交付与发布.md`（门禁分层、发布流程、工具链前置、
  FFmpeg LGPL 合规）；`third_party/README.md` 补全 FFmpeg 合规与重链接说明。
- **版本与文档口径**：版本号统一为 0.6.23；`docs/双模式构建与集成指南.md` 的 ctest
  口径更新为 `8/8`、smoke 更新为 `49/49`（cxx17 侧 `45/45`）；移除 `KWIK_BUILD_TESTS`
  死选项与构建摘要中未定义的 `KWIK_RENDER_OPENGL` 输出。
- **golden 基线补齐**：按 0.6.22 字形物理像素吸附修复后的渲染结果重生成
  `test/golden/` 的 `text` / `image` / `button` / `glass` 四场景基线，双模式
  golden 门禁恢复 `7/7` 通过。
- **仓库卫生**：移除历史误入的 `debug.log` 与 `docs/image/gauge copy.png`；
  `.gitignore` 补充日志/备份/副本忽略规则。

# 0.6.22 — 2026-12-19

### 修复
- **字形在非整数物理像素位置错位/撕裂**：`glyph.slang` 顶点着色器将字形 quad 原点吸附到整数物理像素网格
  （`world += floor(glyphOrigin + 0.5) - glyphOrigin`，保持 quad 尺寸不变）。修复文本布局落在半像素
  （如 `m12 = 164.5`，quad 顶边落在像素中心）时，`NEAREST` 采样坐标落到纹素边界、舍入平局导致笔画
  切碎/错行（典型如 14px「目」字中间横笔画被撕开；图集位置变化后偶发正常、resize/重绘不修复，
  DPI 变化重打包后看似自愈）。栅格化、打包、上传与其余图元不受影响。

# 0.6.21 — 2026-12-17
### 新增（性能观测与门禁）
- **`frameStats` 扩展**：`kwikui.frameStats()` 新增 UI 各阶段耗时 EMA
  （`jsRenderMs` / `reconcileMs` / `layoutMs` / `paintMs`）、数据延迟
  `dataLatencyMs`（HostState、`setProp*` 与 Native Source 通知到画面提交，
  取最近一次且超过 500ms 丢弃）、命令队列实时/峰值深度
  `queueDepth` / `maxQueueDepth`，以及 QuickJS 堆快照 `gcHeapBytes` /
  `gcObjectCount`（约 500ms 采样）；原有 `avgMs` / `total` / `dropped` /
  `lastInputLatencyMs` 字段保持兼容。
- **性能门禁**：新增 `example perf`（`test/ui/perf.js` + `PerfDemo` 16ms
  写 HostState），按 10/20/60Hz 三阶段驱动 JS render → reconcile → layout →
  paint；`test/tools/perf_gate.py` 校验阶段完整、字段齐全及阶段耗时/帧耗时/
  数据延迟/队列/GC 阈值，注册为 `perf` 标签的 ctest 用例
  （`KWIK_PERF_TESTS`，可用 `ctest -L perf` 单独运行）。

### 修复
- **帧统计包含空闲等待**：渲染线程帧耗时起点移至命令队列 `acquire` 之后，
  `avgMs` 与 `droppedFrames` 只统计实际帧处理耗时，不再把等帧期间的阻塞
  等待计入掉帧。

# 0.6.20 — 2026-12-15
### 新增（实时趋势原生视图与定时序列数据面）
- **TimedSeries 数据面**：`TimedSeriesBuffer`（固定容量环 + ns 时间戳、容量淘汰、
  `revision`/`firstSequence`/`totalSamples`）、`TimedSeriesWriter`
  （`append`/指定时间戳 `append`/`appendBatch(double*/float*)`/`clear`，move-only，
  一次提交一次通知）、`TimedSeriesSource::snapshotTimed()` / `snapshotRange(t0, t1)`
  闭区间快照（`snapshot()` 保留 values-only 兼容）；`SourceRegistry::timedSeries` /
  `findTimedSeries` 与 `KwikRuntime::timedSeries` 接线，同名异类拒绝。
- **`series_math` 纯函数**：`downsampleMinMax`（列级 min/max/last 降采样，空桶保留）、
  `niceStep`（1/2/5×10^n 对齐）、`niceTimeTicks`（ns 域相对刻度）。
- **批量渲染原语**：`Graphics::drawPolyline` 与 `Graphics::fillTriangleList`
  各生成单条 `FillTrianglesCmd`；`fillPath`/`strokeVerts` 共享 AA 顶点换算。
- **Trend 扩展（`kwik.ext.trend`）**：JS 只下 `source` 与显示配置；C++ 写端任意线程
  写；按 `timeWindow` 取窗口、按绘图区列数降采样，自动/显式 y 量程，网格与相对时间
  标签，min/max 伤害带 + last 折线批量绘制；数据驱动 `markDirty`，空闲零帧，
  无 60Hz 定时器/常驻 VBO；主题哨兵与 `@token`、`resolveThemeDefaults` 对齐。
- **示例/测试/文档**：`test/ui/trend.js` + `TrendDemo` 50Hz 写入；`series_probe`
  单测；`js_tests` Trend 解析/刷新/双命令绘制/reconcile/换源与批量原语锁；
  `docs/components/trend.md`、数据面/组件索引/Channel 反模式/CHANGELOG 更新。
- **注意**：单系列/视图；相对时间轴锚定最新样本；无平滑滚动、无触碰交互；
  不持有常驻 VBO（批量三角形口径，后续扩展项另行排期）。

# 0.6.19 — 2026-12-15
### 新增（节点级动态表达式与 State 更新语义）
- **`expr(fn)` 属性绑定**：props 值位置声明；初始求值参与 parse，并建立属性级反应槽位
  追踪读取的 State key（含嵌套 Proxy 的顶层 key）；写入只标脏命中槽位，按帧合并
  求值 → `TypedProp` 比较（相等跳过）→ `setPropertyTyped + markDirty`，支持既有
  transition 路径；异常保留旧值并恢复依赖，版本守卫防求值期间写入漏更新。
- **`expr(fn)` children 槽位与元素级兜底**：children 数组位置支持 `expr(fn)`（返回
  null/单元素/数组/嵌套数组）；仅对槽位旧子节点做局部 reconcile（id 优先、位置+
  类型复用），静态兄弟 View 指针不变；增删节点触发解绑/`onUnmount`/`onMount` 与
  主题解析；槽位返回整元素描述符可局部重建复杂配置组件（Chart/Table 等）。
- **默认消除 State 全树重建**：State/HostState 写入不再默认重跑根渲染函数 +
  整树 reconcile；`ref` 直写绑定与 `expr` 槽位直接更新 View。新增
  `invalidateTree()` 显式整树失效；`autoRender` 选项（`true`/`false`/默认）兼容旧
  派生 UI：根渲染函数直接读取过的顶层 key 写入仍走整树重建并输出一次性告警。
  `state.update` 批量逐键通知并同帧合并求值；`dataOnly` 选项保留解析但不再是渲染
  决策位；嵌套 Proxy 写入按顶层 key 精确失效。
- **HostState 原生标量直写槽**：`setNumber/setBool/setString` 命中纯 C++ `ref` 槽位
  时直接转 `TypedProp` 写 View，值先落 shadow、JS/expr 读取时再物化回 backing data，
  跳过 QuickJS 读写往返；类型不匹配的绑定自动回退通用 JS 转换路径。
- **内存与帧门**：函数式根视图描述符解析完成后释放（`releaseExpandedRoot`），只保留
  动态节点的表达式函数/绑定；`tick` 在根重建前先刷新 expr 槽位，`needsFrame` /
  `nextWakeupMs` 计入待求值反应槽，空转零帧。
- **文档/示例**：重写 `docs/2. State.md`（expr 属性/children 槽/元素级兜底/粒度选择/
  autoRender/invalidateTree/HostState），更新 `docs/9. 数据面.md`、快速上手、PropBus、
  SKILL 与 `test/ui/dataplane.js`（HostState/页面 State 改为 `ref` 直写绑定）。

### 测试
- js_tests 新增/更新行为锁：expr 属性依赖追踪与值相等跳过、动态依赖分支、嵌套
  Proxy、state.update 合并、异常保旧值与依赖恢复、根读兼容/autoRender/invalidateTree、
  children 槽位增删与静态兄弟指针稳定、元素级 expr 兜底、HostState 原生 shadow 物化
  与类型回退；core_tests 更新嵌套 State 语义（未根读 key 不触发根 render）。

# 0.6.18 — 2026-12-14
### 文档与示例（四通道数据面）
- **四通道数据面文档重写**：`docs/9. 数据面.md` 补齐 HostState / Native Source /
  C++ setProp / Channel 的选型、JS/C++ API、成对示例、线程/生命周期与反模式；
  `docs/4. Channel.md` 校正 JS `send` 同步直投与 C++ `send` 每帧合并口径，
  补 `channel.off/handle`；`docs/0. 快速上手.md`、README / README.en、SKILL 索引与
  冒烟数 44/47→48。
- **dataplane 可运行示例**：新增 `test/ui/dataplane.js` + `test/example.cpp`
  `DataPlaneDemo`（`example.exe dataplane`），同页演示四条通道——HostState
  5 key 全 `dataOnly` 绑定、Series/Table/Value 三类 Native Source、C++ setProp
  直写文本/进度条/按钮、Channel send/call/on 与快照读取；深色卡片配色
  （含 Table 深色表头/斑马纹/行文字/边框）；加入 smoke 默认集。
- **组件文档**：Chart / Table / LazyList 补 `source` 属性说明；Chart 轴说明补充
  y 轴刻度标签带口径。

### 修复
- **Chart 左侧刻度闪烁**：`chartPlotAreaOf` 为 y 轴刻度数值自动预留左侧标签带
  （最大刻度文本宽 + 6px 间距），刻度绘在 Chart 自身 frame/padding 内，不再越出
  祖先圆角内容裁剪区或脱离 View 伤害带；修复曲线入场/数据更新时左侧刻度被裁切、闪烁。
- **View 子树引用重建丢裁剪**：`View::draw` 仅重建子树引用时保留原引用段在命令流
  中的插入位（仍在 PushClip/PopClip 之间、父级自绘命令之前），避免子级更新后
  父级内容圆角裁剪失效或 z 序改变；父级含 transform/opacity/disabled/按压缩放
  时改为完整重编（`DisplayList` 增加引用插入位覆盖与裁剪命令标记）。

# 0.6.17 — 2026-12-13
### 新增（Linux ARM：Weston 与 DRM 裸屏）
- **Buildroot/Weston 适配**：Wayland 客户端（libdecor 无边框）接入全屏、
  `wl_touch` 主触点与密度模型；aarch64 交叉构建与独立示例
  `examples/external-linux-arm`。
- **DRM/KMS 裸屏后端**：`PlatformWindowDRM` 接管 connector/mode/CRTC/DPMS，
  dumb buffer 页翻转与退出恢复；Vulkan surfaceless + 3× linear modifier
  外部 dma-buf 零拷贝扫描输出；evdev 触摸/键盘。新增示例
  `examples/external-linux-arm-drm` 与 preset `linux-aarch64-drm`。

### 注意（DRM 扫描输出格式）
- Vulkan 渲染目标用 `B8G8R8A8_UNORM`，KMS 按 `XRGB8888` 扫描：字节序一致、
  alpha 被忽略，UI 全不透明故不做 alpha 混合。后续若需透明叠加或更换扫描
  格式，需同步调整 VkFormat、KMS fourcc 与 FB 导入路径。

# 0.6.16 — 2026-12-11
### 新增（Android 窗口壳与系统 IME）
- **KwikActivity 窗口壳**：`NativeActivity` 子类在 `super.onCreate` 后
  `takeSurface(null)`，窗口 surface 交还框架（主题背景先绘），另挂全屏
  `SurfaceView`，其 Surface 经 JNI（`surfaceChanged`）转 `ANativeWindow*`
  下发渲染；surface 销毁/重建只发 `WindowSurfaceLost/Ready`，运行时保活。
  普通 `NativeActivity` 壳仍走 glue `INIT_WINDOW`（兼容）。
- **首绘门槛**：`surfaceCreated` 后阻断窗口重绘 2 帧（preDraw），系统过渡
  等 Vulkan 首帧入队再开场，修复侧滑返回后快速点图标“关掉又弹出”的闪帧。
- **任务级返回**：根 BACK 未消费改走 `moveTaskToBack(true)`（不在任务栈根
  时退化启动 HOME）；退场可被启动器反向成开场，Activity 只 stop 不 finish。
- **系统 IME**：`KwikImeBridge` 透明 EditText + TextWatcher/选区/EditorAction，
  JNI `RegisterNatives`；`ShowKeyboard/HideKeyboard/SetImeTextCallback` 接通，
  中文组合/上屏、密码/数字、多行、BACK 先收键盘。
- **insets**：`adjustNothing` + `setDecorFitsSystemWindows(false)`（并保留
  旧版 layout 标志）维持全屏视口；安全区与键盘高度经同一 JNI 桥下发，框架
  从布局视口扣键盘。

### 修复
- **IME 抖动**：键盘收起后每帧输入会话刷新按 caretRect 变化重新
  `showSoftInput`，BACK 收键盘后键盘反复弹出、无法返回；平台层加
  dismissed/hideRequested 闩锁，按输入语义（忽略 caretRect）抑制重复显示。

# 0.6.15 — 2026-12-09
### 新增（四通道数据面）
- **Native Source**：`rt.series()/table()/value()` 返回 move-only Writer，宿主
  采集线程直接写；`SourceRegistry` 按名字合并 UI 失效，View 只持 const 读面。
- **SeriesBuffer/TableBuffer/ValueBuffer**：读写分离（无 friend）；环形系列、
  列+行文本、任意 `DataValue` 树三类快速路径/通用路径。
- **ValueSource**：对象/数组/字符串/数值/布尔通用树；`DataValue` 深拷贝，
  `ValueWriter::set/update`；JS `getSourceSnapshot(name)` 返回递归冻结快照。
- **自定义源**：任意 `DataSource` 注册；`CustomSource::commit()` + `notifySource()`；
  `findAs<T>()` 只读访问；可多继承 `TableDataSource`/`LazyListSource`/`ChartDataSource`
  被内置组件直接渲染。
- **组件 source 绑定**：`Table({source})`（TableSource/自定义/ValueSource 对象行）、
  `LazyList({source,itemBuilder})`（ValueSource 根数组/自定义列表源）、
  `Chart({source})`（SeriesSource/ChartDataSource/ValueSource 数值数组）。
- **HMR 生命周期**：`clearAttachments()` 保留数据源，旧树适配器 detach，新树按
  source 名字重挂；运行时 teardown 才 `clear()`。

# 0.6.14 — 2026-12-09
### 新增（输入闭环）
- **`disabled`**：事件/焦点/键盘激活统一拦截，祖先禁用级联子树；渲染按
  0.45 透明度置灰，悬停光标为 not-allowed；可经 `getProp`/`setProp` 运行时读写。
- **Shift+方向键扩展选区**：Input / TextArea / TextView 左右上下移动保留
  选区锚点，Home/End 在 Shift 下同样扩展而非折叠。
- **Input / TextArea undo/redo**：Ctrl+Z/Ctrl+Y（及 Ctrl+Shift+Z），100 步
  栈、连续输入 500ms 合并、光标/选区随快照恢复；`setValue` 清空历史。
- **`onKeyUp` 与原始指针槽位**：新增 `onKeyUp`、`onPointerDown/Move/Up`、
  `onHoverMove` JS 回调；指针载荷补 `pointerId`/`button`，键事件载荷
  `{keyCode, modifiers, ctrlKey, shiftKey, altKey, metaKey}`。

### 事件路由
- KeyUp 生产/分发/冒泡与 KeyAction 同路径，无焦点时投根；PointerMove
  原始事件生成；HoverMove 加入冒泡观察面；KeyUp/Pointer* 经 LayerStack
  根直投转发。禁用目标在分发器与焦点管理器双重拒绝。

# 0.6.13 — 2026-12-09
### 新增（全局键盘钩子与剪贴板读取）
- **Root `onKeyDown`**：无焦点 KeyAction 投根；聚焦控件未消费的 KeyAction
  沿祖先链冒泡，Ctrl+S 等全局快捷键在编辑器聚焦时同样可达。载荷
  `{keyCode, modifiers, ctrlKey, shiftKey, altKey, metaKey}`，返回 true=消费；
  Tab 焦序与 ESC 浮层优先不变。
- **`getClipboardText()`**：与 `setClipboardText` 对称；未挂服务或无文本数据
  返回 null，成功返回 UTF-8 字符串。

### 优化（日志与清理）
- 日志默认级别 Debug→Info：逐帧/逐事件 debug 日志默认不再格式化输出；
  删除 Checkbox 每次重绘的 info 日志与 Vulkan acquire 每帧 debug 日志。
- 清理失效文档引用与空实现 API（`Graphics::drawText`、
  `G2D::fillStyle/strokeStyle`），修正 TextStyle 斜体/字重注释；
  README/SKILL 冒烟示例数 44→47。

# 0.6.12 — 2026-12-09
### 新增（指针命中选择与光标）
- **`pointerEvents`**：`auto`（默认）/ `none`（自身与子树整体放行）/
  `box-none`（仅自身放行、子节点照常命中）。点击/滚轮/悬停/焦点点击
  共用同一套 hitTest，View / ScrollView / LazyList / LayerView 全通路生效。
- **`cursor`**：桌面悬停指针形状（pointer / text / move / ew-resize /
  ns-resize / not-allowed，另收 resize-h/resize-v 与 col/row-resize 别名）。
  悬停链自最近声明向上取第一个非 default 值，形状变化才下发平台；
  Win32 经 WM_SETCURSOR 映射系统光标，移动端忽略。

# 0.6.11 — 2026-12-09
### 新增（键盘焦点闭环）
- **焦序覆盖表单控件**：`View::acceptsFocus` 从“仅编辑器”扩到 Button /
  Checkbox / RadioButton / Switch / Tabs / Slider——Tab/Shift+Tab 可在
  整张表单上循环（DFS 先序，头尾环绕）。
- **Enter/Space 激活**：`EventTarget::keyboardActivate()` + `View::onEvent`
  的 KeyAction 前置分发——Button 以中心点触发 `onClick`，Checkbox /
  Switch 翻转（绑定回写 + `onChange`），RadioButton 选中；Slider 方向键
  调值、Tabs ←→/Home/End 切页（可聚焦后按键才可达）。
- **统一焦点环**：FocusGained/Lost 维护键盘焦点态并标脏，非编辑器控件
  绘制 2px `#4285F4` 圆角描边（与 Input focusedBorderColor 同色）；
  编辑器自绘聚焦边框不叠加。焦点环随清单快照缓存，稳态零成本。
- 行为锁：焦序顺序、Space/Enter 激活（点击/翻转/选中）、Slider/Tabs
  方向键、焦点环出现与消失。

# 0.6.10 — 2026-12-09
### 新增（滚动观察面）
- **`onScroll`**：ScrollView/LazyList 偏移变化即通报，载荷
  `{x,y,contentWidth,contentHeight,viewportWidth,viewportHeight}`（逻辑像素），
  同位置去重；拖拽/惯性/回弹/滚轮/滚动条/`setProp("scrollY")`/`ensureVisible`
  全通路覆盖。
- **`onReachEnd` + `reachEndThreshold`**（默认 32px）：进入末尾阈值瞬间通报
  一次，回滚离开或内容增长后重新武装；内容不足以滚动时不触发。
- **`refreshItems(id)`**：LazyList 数据数组原地 `push/splice/clear` 后的显式
  刷新入口——按最新 count 重置尺寸缓存并重开行窗，不换数据源；滚动偏移由
  内部 clamp 收口。
- 行为锁：ScrollView 通报/去重/触底重武装/不足一屏不报；LazyList 增长后
  `refreshItems` 窗口重开与再次触底；JS 载荷字段与槽绑定。

# 0.6.9 — 2026-12-09
### 新增（鸿蒙系统输入法）
- **IMEKit native 接入**：`PlatformWindowHarmony` 经
  `OH_InputMethodController_Attach` + `TextEditorProxy` 接系统输入法，
  覆盖文本/密码/数字/多行类型、光标矩形上报（候选窗锚定）、选区通知、
  左右移光标、全选、取光标左右文本；组合串走 preview（框架只镜像最终
  串/选区），`InsertText` 提交后经事件泵回送 `applyImeText`。
- **单行回车动作**：键盘 Done/Go/Search/Send 回送 `CharInput('\n')`，
  与桌面同链路触发 `onEnter`/失焦/收键盘；BACK 先收键盘再返回页面。
- HAP 链接 `libohinputmethod.so`；行为锁覆盖快照/选区/UTF-16 偏移换算。

### 新增（移动 insets / 安全区）
- **`PlatformWindow::WindowInsets`**（`top/right/bottom/left/keyboard`，
  逻辑像素）+ `GetInsets()` / `SetInsetsCallback()`：安全区与键盘高度
  由平台壳注入，框架线程派发。
- **键盘避让不重建 surface**：运行时把布局视口高度减去键盘高度后重排，
  surface 保持全屏；鸿蒙壳监听 `keyboardHeightChange`/`avoidAreaChange`，
  换算 vp 后 `entry.setInsets(...)`，并关掉系统页面缩放避让
  （`KeyboardAvoidMode.NONE`）。
- **JS `getSafeArea()`**：返回 `{top,right,bottom,left,keyboard}`（桌面
  全零）；交互控件按安全区让位，键盘遮挡由框架自动处理。
- 行为锁：`getSafeArea` 未挂窗全零/挂窗直出两口径。

# 0.6.8 — 2026-12-08
### 新增（移动输入契约）
- **`TextInputTraits` 扩展**：新增 `inputType`（Text/Password/Number）、
  `returnKey`、`maxLength`、`text`（最终串）、`caretRect`（窗口逻辑坐标、
  已扣祖先滚动偏移）、`selectionStart/End`（UTF-8 字节偏移，锚点/活动端
  语义）。Input/TextArea 发布真实光标矩形与选区，密码模式按掩码字形宽度
  计算。
- **`PlatformWindow::ShowKeyboard(traits)` / `HideKeyboard()`**：系统 IME
  平台入口，默认 no-op（桌面端应用内 Keyboard OSK 不受影响）。KwikRuntime
  在焦点钩子即时发布、有脏变更的帧去重刷新；只读/失焦/运行时关闭自动收起。
- 行为锁：单行/多行 traits、密码优先于数字、会话快照去重/光标移动通知/退订。

# 0.6.7 — 2026-12-08
### 新增（诊断）
- **统一 JS 异常日志**：`js_exception_report` 拼接 `Error.toString()` 与
  QuickJS `.stack`；事件适配、Channel on/resolve/reject、LazyList
  itemBuilder、定时器/rAF、Chart/Video 扩展回调、模块加载/eval 全部
  改走 `js_log_pending_exception`，回调异常可直接定位到 JS 文件行。
- **属性诊断**：`PropsExtractor` 记录已消费属性，顶级组件析构时审计
  未知键并用 Damerau-Levenshtein 给拼写建议；`getEnum` 未命中输出
  “已用默认值”告警；均按文本进程内去重，重建不刷屏。补齐文档化枚举
  别名（normal/left/top/nowrap/space-between/数值字重等）避免误报。
### 修复
- **Button `pressedScale` 解析断链**：文档与示例一直声明该属性，解析行
  被注释导致自定义值无效；恢复解析（默认 0.95 仍由结构体兜底）。

# 0.6.6 — 2026-12-08
### 修复
- **Input/TextArea 粘贴绕过 maxLength**：`insertAtCursor` 按剩余码点额度
  截断，切在 UTF-8 边界；额度已满不插入、不触发 `onChange`；TextArea
  换行也计入上限。
- **State 嵌套变更不触发重建**：State 的嵌套对象/数组在读取时包装为
  缓存 Proxy，`state.user.name = x`、`state.items.push(x)`、`delete`
  转发原对象后通知重建；Proxy 按 target 缓存保证身份稳定；数组检测
  `js_value_is_array` 穿透 Proxy（LazyList/Table/theme 同步修正）。

# 0.6.5 — 2026-12-07
### 性能（纹理驻留）
- **纹理像素记账 + 预算/LRU 回收**：`TextureManager` 按 backend 域记
  `w×h×4` 字节与最近绘制时钟（`Stats` 快照可观测）；默认预算 128 MiB、
  宽限 30s，超预算时淘汰最旧、已落地且注册了淘汰回调的纹理，释放复用
  后端既有 `frameNo` 延迟队列（在飞帧安全）。`Image` 注册淘汰回调并在
  下次绘制按 `src`/`data` 重新解码、走上传回执重传；上传失败只清记账
  （`discardTexture`）不走后端释放。G3D 贴图与流纹理别名只记账不回收。
  `destroyTexture` 在域已摘除/纹理已被淘汰时静默跳过，teardown 后组件
  析构不再触碰后端。

# 0.6.4 — 2026-12-07
### 新增（嵌套滚动）
- **跨容器拖拽交递 + 惯性接力**：内层可滚容器到边界后，剩余拖拽位移
  即时沿祖先链交递（`EventTarget::dragScrollBy`），祖先逐级只吃本轴
  界内可走段；松手时按“最后消费的轴”把指针速度交给对应祖先
  （`flingScrollBy`），内层落点已到边界不再本地 fling。速度不额外
  衰减，由外层 fling 摩擦统一收敛；反向拖回内层自动收回惯性归属。
  PanEnd 仍归手势起始目标，祖先只接收速度。ScrollView/Table 支持
  惯性接力，ListLayout/LazyList 作为祖先消费位移。
- **后代手势停祖先物理**：`EventTarget::stopScrollAnimation`，内层
  PanBegin 沿父链停掉祖先 fling/回弹，避免拖拽与旧惯性同时写偏移；
  跨帧保存的交递目标过 L4 存活表校验。
### 修复
- **LazyList 滚动后内容空白**：LazyList 未覆写 `bakesChildrenDraw()`，
  子行经 `drawForced` 烘焙后，下一帧“仅重建子树引用”分支会清掉行内
  Text/子视图引用，而 `iterateChildren` 又跳过 `drawnElsewhere_` 行
  → 行背景在、内容永久消失。补覆写为 true，并让 `LazyListRow::onDraw`
  用 `markSubtreeDirtyNoBubble()` 标记子树，避免编码期把脏标记冒泡回
  列表导致逐帧全量重编。
- **docs 示例切页保留上一页滚动位置**：内容区 ScrollView 被 reconcile
  原位复用，`scrollOffset_` 不随页面内容替换归零。为内容区加
  `id: 'docs-content'`，`navTo` 换页前 `setProp(..., 'scrollY', '0')`，
  新页从顶部开始（左侧导航滚动位置不变）。

# 0.6.3 — 2026-12-07
### 新增（测试门禁）
- **render golden image 回归**：`VulkanContext` 支持 swapchain 逐帧回读
  （`KWIK_CAPTURE` 写 PPM，未开启零命令/零开销）；`KWIK_FORCE_SCALE`
  固定渲染比例，基线跨显示器可比。新增 `test/tools/golden.py`（标准库
  PNG 编解码 + 通道差/占比容差，零三方依赖）与 `test/golden/` 7 个静态
  场景基线；`ctest -L golden` 在 cxx26/cxx17 两条构建线均可跑。
### 修复
- **Vulkan 资源创建失败路径收口**：`createBuffer` 补 `vkBindBufferMemory`
  检查与失败回收；`runOneOff` 全查 begin/end/submit/wait；顶点/索引拷贝
  失败、图像上传命令/采样器失败、毛玻璃建靶 view/sampler/pool 失败、
  depth 绑定/视图/布局初始化失败均释放半成品并返回失败；`findMemoryType`
  无匹配补 warn（保留回退语义）。
- **backend 初始化/销毁顺序**：初始化失败先销毁全部渲染器再关 context
  （此前渲染器析构会拿到已销毁的 device）；`shutdown()` 补 `triangle_`/
  `mesh_` 释放并加幂等守卫。
### 性能
- **Image Buffer 内容哈希判等**：解析期计算 64-bit FNV-1a，reconcile 用
  size + hash 比较，去掉整幅像素的两遍深比较；“同内容不重解码”语义不变，
  直接构造的 props 惰性回填哈希。
- **animate 批量目标查找**：`startMulti` 同批按 viewId 缓存一次
  `findById`，同目标多属性动画不再逐条全树扫描。
- **Spinner 时间相位**：相位改 `steady_clock` 时间基准（固定 1.3s/圈），
  转速不再随实际 FPS 漂移；不可见时由绘制早退，不产生重绘。
- **G2D 命令上界**：重放后命令数超过 65536 时清空并告警一次，防忘记
  `reset()` 时随绘制调用无界增长。

# 0.6.2 — 2026-12-07
### 修复
- **prop_meta writer 类型容错**：手写行 writer 与生成行 `typed_to_member`
  均以 `std::get` 取期望变体，错型会抛 `bad_variant_access`（穿出渲染主
  循环或 JS 边界）。新增 `writePropChecked` 统一兜底——跳过 + warn 不外抛；
  `writeProperty` 改返回 `bool`，`setPropertyTyped` 错型返回 false，
  `applyAnimationFrame` 错型不再落脏标记。当前无活跃触发链，属防御性加固。
- **clearTimeout 已触发 id 边缘泄漏**：`clearTimeout` 无条件写
  `cancelledTimers_`，对已触发/不存在的 id 永不摘除 → 集合无界增长（JS
  常见“回调触发后再 clear 自己”的写法）。新增 `liveTimers_` 存活集，
  `clearTimeout` 只对仍在堆中的 id 记取消；周期定时器 live 保留到重排
  决策（任务内取消语义不变）；shutdown 一并清理。
- **pipeline_factory 外部 layout 双销毁**：传入 `externalLayout`（rect 的
  stroke/shadow、backdrop 的 blurV 复用同一份 pipeline layout）时，若
  `vkCreateGraphicsPipelines` 失败，工厂回收会销毁调用方借入的 layout，
  调用方 `destroy()` 再销毁一次 → 双重销毁，并连累引用该 layout 的已建
  管线。失败回收增加 `out.layout != d.externalLayout` 守卫，只销毁自建
  对象；`PipeDesc` / `makePipeline` 注释固化“外部对象借入、工厂绝不销毁”
  契约。

# 0.6.0 — 2026-12-07
### 新增（HarmonyOS：ArkTS 薄壳 + XComponent + VK_OHOS_surface）
- **窗口壳 `PlatformWindowHarmony`**：XComponent 回调桥（surface 创建/变化/
  销毁、触摸）翻译为框架 `RawEvent`；eventfd 事件驱动——ArkUI 线程只入队 +
  唤醒，框架主循环（独立原生线程）阻塞在 eventfd 上出队派发，无轮询开销。
  尺寸口径：`GetSize`/`GetScreenWorkArea` 返回 vp（物理 ÷ dpi/160），
  `GetPhysicalSize` 返回物理 px（swapchain 口径）；`CloseWindow` 钩子接壳端
  退出（`terminateSelf`）。
- **Vulkan 鸿蒙 WSI**：instance 扩展启用 `VK_OHOS_SURFACE_EXTENSION_NAME`，
  surface 走 `vkCreateSurfaceOHOS`（`OHNativeWindow*`），host memory import
  关闭；构建链接系统 `libvulkan.so` 并定义 `VK_USE_PLATFORM_OHOS`。
- **napi 薄壳 `main.cpp`**：模块名 `entry`（与 XComponent `libraryname`、
  ArkTS `import 'libentry.so'` 对齐）+ 四个 XComponent 回调；框架线程等
  surface/密度就绪后 `createRuntime`（`fontDirs = {"/system/fonts"}`）→
  `run()`；napi 导出 `setDensity` / `back` / `setBackUnconsumedCallback`
  （未消费返回经线程安全函数转 ArkTS `terminateSelf`）。
- **沉浸式窗口**：EntryAbility 调 `setWindowLayoutFullScreen(true)` +
  系统栏透明/深色内容色，状态栏与手势条浮在内容上；40vp/16vp 让位由 JS
  布局负责，上下无黑边。
- **系统返回链**：ArkTS `onBackPress` → `entry.back()` → `WindowBack` →
  根 `onBack`；未消费 → EventRouter 钩子 → `CloseWindow` → `terminateSelf`
  回桌面；消费/未消费与 Android 同一语义。
- **字体 / 日志鸿蒙臂**：默认字体 `/system/fonts/HarmonyOS_Sans_SC.ttf`；
  日志经 `OH_LOG_Print` 出口（tag=kwik，剥 ANSI 色码）。
- **应用模板 `examples/external-harmony/`**：CMakeLists（SHARED `entry` +
  `kwik_js` 字节码嵌入 + POST_BUILD 自动落位 `libentry.so` 与
  `libc++_shared.so`）、HAP 工程（AppScope / entry / `Index.ets` 薄壳 /
  EntryAbility / module.json5 / build-profile / d.ts）、微信风格小屏示例。
- **构建**：`KwikCxx17Packages.cmake` 增 OHOS 分支（平台只编
  `window_harmony`、render 链接系统 vulkan、跳过 host Vulkan 头查找）；
  根 CMakeLists 在 `project()` 前按 `KWIK_BUILD_STD` 选标准（鸿蒙 clang
  不支持 C++26，先写死 26 会在 ABI 试探阶段失败）。
- **文档**：新立 `docs/HarmonyOS开发指南.md`（环境安装 / SDK 编译 / HAP
  打包与签名 / 应用编写 / 调试 / 已知边界）；README 中英双版与 SKILL 增补
  鸿蒙构建部署要点；真机效果 GIF。

### 修复
- **`onBack` 返回值被吞**：事件桥 `callJs1` 恒返回 true，JS 根 `onBack`
  返回 false 也按“已消费”处理，根级返回永远走不到 `CloseWindow`（Android
  同病）——新增 `callJsBool` 按 JS 返回值真值判定，`onBack` 改用它；异常
  仍视为已消费。
- **自己消息气泡不显示**：零尺寸占位 `View({width:0})` 在无界高度容器中被
  量成无限高，行高异常——去掉占位，靠 `justifyContent "end"` 右对齐
  （Android/鸿蒙示例同步）。
- **鸿蒙 hilog 头冲突**：`<hilog/log.h>` 的全局 `typedef enum LogLevel` 与
  框架 `LogLevel` 在 cxx17 平铺 TU 中重名——改为直接声明 `OH_LOG_Print`
  ABI，不引该头。
- **cxx17 结构化绑定捕获**：clang 15 拒绝 lambda 捕获结构化绑定
  （`vulkan_image_stream` / `chart_renderers`）——改显式局部/成员。
- **每帧 acquire 日志**：`[Ctx] acquire …` 由 Info 降为 Debug，避免设备
  hilog 刷屏。

# 0.5.0 — 2026-12-06
### 新增（Android：NativeActivity 壳 + cxx17 快照线）
- **窗口壳 `PlatformWindowAndroid`**：`android_native_app_glue` 生命周期桥
  （INIT/TERM_WINDOW → surface 就绪/失效、焦点转发）、AInputQueue 触摸/按键
  翻译为框架 `RawEvent`、`ANativeWindow_setBuffersGeometry` 设全尺寸（规避
  glue 默认半分辨率导致 swapchain 减半、画面占屏 1/4）。线程口径：框架主
  线程 = glue 的 `android_main` 线程，渲染线程归框架自有，ANativeWindow
  引用计数跨线程安全。
- **逻辑像素（dp）口径**：`GetSize`/`GetScreenWorkArea` 返回物理÷density
  （411×914 @ 1080×2400、density 2.625），`GetDpiScale` = density/160，
  runtime renderScale 的 Android 臂同源——应用布局按 dp 编写，与桌面
  px=逻辑像素模型一致。
- **系统返回统一事件链**：AKEYCODE_BACK（返回键/全面屏侧滑手势合成）→
  `RawEvent::WindowBack` → 分发根 LayerStack 转发 base 树根 →
  `View::onEvent` 码 30 → `onBack` 槽（唯一落点 = Root）；未消费（JS 返回
  false）经 EventRouter 钩子调 `CloseWindow()` → `ANativeActivity_finish`，
  关 Activity 回桌面。
- **空闲主循环防 ANR**：glue 输入/命令不接入 run() 的 fd poll 集——
  `BeginBlockingPoll` 返回“无 fd + 不持读权”，无 fd 窗口平台空闲帧钳 4ms
  轮询（改前 poll 无限阻塞：MotionEvent 不 finish → ANR、渲染同步饿死，
  实测 FPS 0.4）。
- **Vulkan / 字体 / 日志 Android 臂**：surface 走 ANativeWindow + 系统
  libvulkan（无第三方 loader；Vulkan 1.1 入口经 vkGetInstanceProcAddr，
  host memory import 关闭）；系统字体 `/system/fonts`（NotoSansCJK 中文
  回退）；日志经 `__android_log_print`（tag=kwik，剥 ANSI 色码）。
- **JS 字节码嵌入 Android**：`kwik_js()` → 宿主 `compile_js_bundle` →
  注册源链入 so，Release 态单 so 零文件依赖；glue 源随 SHARED target 编入
  （`ANativeActivity_onCreate` 是系统 dlsym 入口、无内部引用，进静态库
  不被拉取会致 UnsatisfiedLinkError）。
- **应用模板 `examples/external-android/`**：NativeActivity manifest
  （hasCode=false + lib_name）、CMakeLists 源级集成、`build_apk.py`
  （aapt2 compile/link → 塞 so → zipalign → apksigner → adb install）、
  自适应启动图标（纯 XML）、微信风格小屏示例（四 tab / 会话页 / 输入发送 /
  系统返回）。
- **文档**：新立 `docs/Android开发指南.md`（环境安装 / SDK 编译 / 应用
  搭建 / 应用编写 / 调试 / 已知边界）；README 中英双版与 SKILL 增补
  Android 构建部署与调试要点。
- **构建**：`KwikCxx17Packages.cmake` 增 ANDROID 分支（glue include 经
  gen_deps 下发、platform 链接 `android`/`log`、render 链接系统 `vulkan`、
  桌面 demo 集跳过）；libc++ 无浮点 `std::from_chars`，easing 数值解析改
  `strtof`。

# 0.4.0 — 2026-12-06
### 新增（同仓双构建：cxx26 主线 + cxx17 兼容线）
- **`KWIK_BUILD_STD` 双构建开关**（cxx26 | cxx17）：一份源两种交付。cxx26
  主线（GCC16 模块 + P2996 反射 + import std）不变；cxx17 线由构建期转译
  产出经典头/TU（`scripts/kwik_transpile.py`，规则 ①-⑨ 含接口头 ODR
  投影：export 顶层函数定义投影为 `inline`、模块私有投影为 `static`，
  模块源面零改动），**快照 `packages_gen17/` 提交入仓**（130 头 + 113 TU
  + 4 codegen 表 + test 镜像，`.gitattributes -text` 锁行尾）——下游零
  转译零 Python，`python scripts/kwik_sync17.py` 一键同步，cxx17 配置期
  新鲜度校验（重生成比对，漂移即 FATAL；消费侧 `KWIK_CXX17_VERIFY=OFF`
  逃生门）。
- **compat 双词汇表**（`include/kwik/compat.h`）：`KWIK_CONSTEVAL`、
  `kwik::span/erase_if/source_location` 与 format 家族（printf 规格映射
  引擎，含嵌套精度 `{:.{}f}`）；cxx26 臂逐项别名/转发 std，调用点统一
  `kwik::` 词汇双 std 同源。
- **属性反射双实现**：4 缝隙文件（prop_meta/props_compare/props_reflect/
  element_type）ifdef 双臂——cxx26 P2996 直取，cxx17 消费 codegen 四表
  （`kwik_props_codegen.py`，39 结构体/34 属性行/36 枚举成员，含
  `--check` 门）；17 处 defaulted `==` 双臂补齐。
- **异步回调核心化**：`Scheduler::postWorker/postMain/delay` 双模式门面
  （delay=CoreTimer 一次性自清）；awaitable/`CoroTask`/co_await 工厂全量
  `#if` 隔离（cxx26 糖保留，cxx17 回调等价）；`WaitAtomic` cxx17 臂
  （atomic+mutex+cv 判谓重查）；Channel 异步 handler `(Data, respond)`
  双模式同签名。
- **cxx17 独立应用模板 `examples/external17/`**：add_subdirectory 源级
  集成（锁快照分支 + 聚合 `kwik` 链接），回调核心 API 镜像 cxx26 版
  external；仓内构建文件统一 `PROJECT_SOURCE_DIR` 定位仓内资源（独立
  工程嵌入正确性）；`KWIK_CXX17_VERIFY`/`KWIK_CXX17_TESTS` 消费侧逃生门。
- **一键门禁 `scripts/kwik_gate17.py`**：五步（快照新鲜度 / 双 std
  build+ctest / 双 smoke offscreen / install diff）。install diff 以 HEAD
  基线 worktree 校验 cxx26 SDK 面零破坏（文件清单零容忍 + 内容变化归属
  本次改动集 + 行尾归一化）。smoke 新增 `--exclude` 排除参数。
- **转译器规则表 + 样本集**：规则 ①-⑨ 声明式落地（`RULES` 表，每条独立
  函数：匹配→处置，引擎串联；补规则=加表项+加样本）；配套
  `kwik_transpile_selftest.py` 12 样本守护网（覆盖每条规则+历史踩坑
  形态，秒级回归防改 A 牵连 B）。快照同步镜像化：源侧已删除的文件快照
  同步清除（孤儿 TU 不再残留），`--check` 校验随之稳定。
- **文档**：新立 `docs/双模式构建与集成指南.md`（双 std 形态对照/仓内
  构建与门禁/快照工作流/独立应用两条集成路径/应用层 API 差异表）。
- **边界说明**：video（FFmpeg）/g3d（fastgltf C++23）三方链未入 cxx17
  构建（chart/gauge 纯第一方已双模式），smoke 白名单 4 项，接线后收口。

# 0.3.1 — 2026-12-05
### 构建（packages/ 化——目录即 target）
- **第一方包全部迁入 `packages/`**：10 个分层库 + `packages/ext/` 扩展专区
  （4 插件），每包自足 CMakeLists（模块接口在包根、实现在 `src/`、安装规则
  随包），根 CMakeLists 十余行 include 收敛为一行 `add_subdirectory(packages)`。
  element 三域（element/animation/layout）合一为单包单 FILE_SET；platform
  后端探测、render 的 Vulkan 条件与 Slang 着色器编译（shaders.cmake）随包内置；
  顶层 `modules/`、`src/`、`extensions/` 目录消亡。C++ 模块名与依赖架构零改动。
- **SDK 安装面**：`share/kwik-ui/modules/**` 与 packages 化前逐字节一致
  （install diff 门禁验证）；**唯一有意差异**：element 的 animation/layout
  模块从平铺归位到同名子目录（镜像 `kwik.animation.*`/`kwik.layout.*`
  命名空间；消费侧递归 glob 发现，功能不受影响）。
- **头文件归属**：包私有头随包（`svg_decoder.h`→element、`g3d_gltf.h`→
  ext/g3d）；`include/kwik/` 四头保留为跨包 C ABI / SDK 嵌入面。
  `Bytecode.cmake`（消费侧安装件）迁至 `cmake/`。
- **死导出集清理**：全部 `install(TARGETS ... EXPORT KwiKUITargets)` 死引用
  移除（导出集从未 install(EXPORT)，真实消费路径为 Config 手工 glob）。
### 修复
- **版本号漂移**：`project(KwiKUI VERSION 0.2.5)` → `0.3.1`，Config 版本文件
  改用 `${PROJECT_VERSION}` 派生（单一事实源，不再写死字面量）。
- **三方升级回写**：`vendor_update.ps1` 升级后自动写回 README Version 行
  （README = 唯一登记簿，脚本 = 唯一升级入口）；`Dependencies.cmake` 头注释
  新增三方库 SOP 清单。
### 文档
- 新增 `docs/扩展契约.md`（ElementSpec 四接入面 / 注册时机纪律 / 包自足
  纪律 / 新增扩展 checklist / cboot 组件契约对应表）；SKILL.md 与组件文档
  路径口径更新至 packages/。

> **路径口径注记**：0.3.0 及更早条目中的 `modules/<域>/`、`src/<域>/`、
> `cmake/modules/<X>.cmake`、`extensions/<名>/` 为当时布局，对应现址
> `packages/<域>/` 与 `packages/ext/<名>/`。

# 0.3.0 — 2026-12-05
### 新增
- **Gauge 仪表盘独立扩展元素（kwik.ext.gauge）**：自 Chart `type:"gauge"`
  迁出为独立组件（`Gauge({...})`），对标生产级仪表重做视觉——①底槽轨道
  ②立体倒角（bevel：外缘高光+内缘阴影）③阈值分段（铺轨道外带）④主次
  刻度（`minorTicks`）⑤指示弧（`indicatorColor→indicatorColor2` 固定角度
  渐变，按值比例预混、扫入时色标不漂移）或指针+hub（四造型 + 投影
  `needleShadow` + bezel 双环）⑥内置中心读数（值+单位同行）/标题（缺口区）。
- **阻尼动画**：value 更新（ref 绑定链路）视觉值按 `damping` 逐帧指数趋近
  （CoreTimer 绘制外驱动、收敛自停）——高频实时刷新不跳变、不重置扫入；
  `animate:false` 直落。替换 Chart 的 morph 插值方案（仪表值更新语义由
  数据插值改为物理趋近）。
- **扩展裁剪开关**：`KWIK_ENABLE_GAUGE=OFF` 不编译仪表子系统（同 video/
  chart/g3d 口径）；example 的 gauge demo 分支按目标存在性条件编译。
### 变更
- **Chart 收缩为纯图表**（pie/bar/line）：`GaugeProps`/`GaugeSegment`/
  `ChartProps.gauge`/`value`、`GaugeRenderer` 与注册项、JS `gauge:` 子对象
  解析、`style.indicatorColor`/`gaugeRadiusInset` 样式字段、morph 的 value
  通道（`morphValueFrom_`/`setPropertyTyped("value")`）全部移除；drawLabel/
  Axis 等共享层保留，饼/柱/折线行为零变化。
- **主题语义化**：Gauge 默认色哨兵（轨道/标签/标题/读数/指示弧）解析为
  主题 divider/onSurfaceVariant/onSurface/primary；全颜色字段支持 `"@token"`。
### 构建
- **CMakePresets 补 Linux 档**：`linux-gcc` / `linux-gcc-release`（源码安装
  GCC 16.2 + Wayland 后端，对齐 VMware 迁移手册的 configure 命令）。
- **能力探针矩阵（cmake/probes.cmake）**：configure 期探测 P2996 反射
  （真实枚举反射链 `-fsyntax-only`，失败即 FATAL——非 GNU 链早失败）、
  Vulkan/slangc/wayland-client/libdecor-0（与消费方同检测路径），摘要区
  打印能力矩阵；探针源码在 `cmake/probes/`。

# 0.2.13 — 2026-12-03
### 性能
- **空闲事件驱动主循环（Linux/Wayland）**：`TaskQueue` 新增 `WakeupEvent`
  （Linux eventfd），worker 投递任务时在锁外 `signal()`；`Application::run`
  把**全部窗口 fd + 唤醒 fd** 一起 `poll()`，超时取最近截止时间，空闲时
  `-1` 无限期阻塞；Windows 消息循环保持 PeekMessage + 4ms 轮询不变。
- **截止时间汇总**：`nextWakeupMs()` 聚合脏帧/rAF/布局/resize（0ms）、长按
  （600ms 剩余）、`CoreTimer`、`Channel` 定时器、动画（Running=0 / Pending=delay
  剩余）与 HMR 轮询（300ms）；冒烟模式封顶 4ms 保证 `KWIK_SMOKE_FRAMES`
  仍按帧退出。主循环同时改为逐窗口泵事件（此前只泵 `runtimes_.front()`，
  双窗口下第二窗口事件依赖首窗口 fd）。
- **渲染线程空闲不再 1ms 轮询**：`CommandQueue` 新增独立唤醒序号
  `wakeSeq_`，`submit()` 与 `wake()` 均递增并 notify；渲染线程改
  `acquire(true)` 阻塞等待。实测 view 空闲整进程 **0.00%** 单核（改造前
  主循环 ~5%，其中渲染线程 1ms 轮询约 3.6%）。
### 修复
- **Wayland 阻塞等待三处配套**：① `PollEvents` 末尾 `wl_display_flush`——
  dispatch 期间产生的出站请求（ack_configure / frame_commit / move /
  resize / set_maximized）随发随清。旧 4ms 轮询的周期性 flush 曾兜住此处，
  改阻塞后若不补发，**双击标题栏最大化、拖拽启动会卡到下一次输入才生效**；
  ② `PlatformWindow::BeginBlockingPoll / FinishBlockingPoll`——主循环阻塞前
  `prepare_read` 持读权（libwayland 单读者协议），渲染线程 Vulkan WSI 在读
  时让出并退回 4ms 短等待，避免 WSI 读走的主队列事件滞留到下次输入；
  ③ poll 报告 `POLLERR/HUP`（合成器断开）时记日志退出主循环，替代立即返回
  型空转。
- **`CommandQueue` 停止唤醒丢失**：旧实现以 `writeIdx_` 为等待字，`wake()`
  只置 `stopping_` 不改等待字；notify 落在“检查 stopping_”与 wait 之间时
  永久丢唤醒（Windows `WaitOnAddress` 历史问题，提交 `42917393` 曾因此
  退回非阻塞轮询）。现以 `wakeSeq_` 作等待字，停止与提交都不丢唤醒，且
  唤醒不会被误当帧。
### 构建
- `vk_smoke_linux` 目标守卫收紧为 `UNIX AND NOT APPLE AND
  KWIK_PLATFORM_BACKEND STREQUAL "wayland" AND KWIK_RENDER_VULKAN`，非
  Wayland/Vulkan 平台不再拉 libdecor/wayland-client 依赖。

# 0.2.12 — 2026-12-02
### 平台
- **原生 Wayland 窗口后端（统一无边框）**：新增 `PlatformWindowWayland`，
  `xdg_surface`/`xdg_toplevel` 与 move/resize/minimize/maximize 交给
  **libdecor-0 核心**（只链接核心库，不加载 GTK/Cairo 装饰插件），窗口一律
  无边框、标题栏由应用自绘；`SetDragRegions` 命中转 `libdecor_frame_move`
  （4px 阈值后启动合成器 move，400ms 内二次按下切最大化/还原），边缘 6px
  转 `libdecor_frame_resize`。输入/呈现沿用 evdev→Win32 VK、US 文本、
  `VK_KHR_wayland_surface`；`PlatformWindow::GetPhysicalSize` 供 swapchain
  取物理客户区（Win32/Wayland 双实现）。限制：无客户端光标、IME/剪贴板、
  分数缩放
### 修复
- **Wayland 边缘缩放跟手性**：resize 事件按批合并（一批 configure 只交付
  最新尺寸），并新增 `PlatformWindow::NeedsSyncResizeRender`（Wayland=false）：
  无模态循环的平台不再在事件回调内逐条同步重建 swapchain + 全量重绘，改由
  主循环 tick 合并渲染最新尺寸。逐条同步会让拖动缩放的事件队列积压、手感发钝；
  Win32 模态循环路径保持原同步行为
- **Wayland resize/maximize 重建尺寸**：`resize()` 在 `currentExtent`
  undefined 时必须先把目标尺寸写回 `swapchainExtent_`——否则
  `createSwapchain()` 只 clamp 旧值，surface 最大化后 buffer 仍是旧尺寸，
  内容贴在窗口左上角。最大化/还原/手动缩放现均按新尺寸重建 swapchain
- **Wayland swapchain 初始 extent**：`VkSurfaceCapabilitiesKHR.currentExtent`
  为 undefined 时不再退回 800×600——`RenderBackend::initialize` /
  `VulkanContext::initialize` 增加窗口物理尺寸入参，全屏绘制不再越界
  （验证层 renderArea > framebuffer width）
- **present 信号量按 swapchain 图像分配**：原按帧槽复用会在上一轮 present
  未完成时重新 signal（VUID-vkQueueSubmit-pSignalSemaphores-00067，
  Wayland/lavapipe MAILBOX 必现）；`renderFinishedSemaphores_` 改为一图一个、
  `currentImageIndex_` 索引，链重建同步重建
- **POSIX MemoryBlock 64KiB 对齐**：mmap 仅页对齐，改为多映射 kAlignment +
  手工上取整，析构用原始基址/总长 munmap（零拷贝视频导入对齐契约）
### 构建
- Wayland 平台接线：`Platform.cmake` 用 pkg-config 取 wayland-client /
  libdecor-0（核心）；`Render.cmake` 给 `kwik_render` 链 wayland-client
  （WSI 需要）。早期 wayland-scanner 生成 xdg-shell 的方案已随 libdecor
  接入移除，构建不再需要 wayland-protocols；`mesh_tex_shaders.h` 补 `DEPENDS`
- `-static` / `--allow-multiple-definition` 限定 Windows：修 Linux 静态链
  `libvulkan.so` 失败；`mesh_tex_shaders.h` 补 `DEPENDS` 修并行着色器竞态；
  `js_tests` 工作目录改仓库根（字体相对路径）
### 说明
- Linux 工具链要求 **GCC 16.2**（Ubuntu apt 的 16.0.1 实验快照 `std` 模块
  与文本头冲突，无法 `import std`）；运行时需
  `LD_LIBRARY_PATH=~/.local/gcc-16.2/lib64`（GLIBCXX_3.4.36）
- 门禁：普通冒烟 44/44、验证层冒烟 44/44、ctest 5/5；迁移与排障全过程见
  `docs/VMware-Ubuntu26-Wayland-lavapipe迁移.md`
- 测试：新增 `test/vk_smoke_linux`（Linux/Wayland 裸 Vulkan 内存探针，
  `/proc` RSS 分阶段）与 `docs/内存基线-2026-12-02-Wayland-lavapipe.md`
  （裸地板 73.7M、view 稳态 107.6M @Debug）

# 0.2.11 — 2026-11-29
### 性能
- **depth 附件静态声明化：非 3D 窗口不再建全屏 depth**——主 pass 拆双变体
  （`renderPassPlain_` 仅 color / `renderPass_` color+depth），SC framebuffer
  随之双态；`KwikRuntime::Config.enable3D`（→ RenderThreadConfig →
  RenderBackend::initialize → VulkanContext）启动时定死：false = 不建
  D16 附件、主 pass 走 plain、mesh 渲染器不创建、drawMesh 静默跳过（告警
  一次）；true = 与 0.2.10 完全一致。g3d 以外全部示例零 depth。实测
  （同口径 A/B + 任务管理器）：view 空载 depth 增量 **5.5M**（D16 4.4M +
  驱动深度辅助面），65.2→**59.4M**（-5.8M）
### 说明
- 渲染 pass 兼容性约束：subpass 附件引用不同即互不兼容，故管线与
  framebuffer 必须同变体创建——2D 族/backdrop composite 绑 activeRenderPass()，
  mesh 3D 恒绑 renderPass()（仅 enable3D 可用）。未采用「运行中惰性激活」
  （需 5 个渲染器管线族换绑 + 在飞帧排空），启动声明已覆盖全部真实场景

# 0.2.10 — 2026-11-29
### 性能
- **裁剪架构：stencil-then-cover 全路径删除，圆角裁剪改片元 SDF 覆盖**——
  depth 附件 D24S8→D16_UNORM 纯 depth（格式探测 D16→D32→D24S8，仅 mesh 3D
  消费），stencil 附件、掩码写入 pass、glyph/image/backdrop 裁剪变体管线、
  rect 掩码管线、stencil 动态态整体消亡（管线工厂 DS 枚举收敛
  Off/DepthWrite、动态态 5→2）。裁剪盒以物理屏幕空间圆角 SDF 下发（
  halfW<0 = 无裁剪哨兵，片元零额外开销）：rect push 常量已满额 128B，走
  set 0 小 UBO（3 帧槽 × 256B 步距 host-coherent，每绘制绑定）；glyph/
  image/yuv/backdrop 走 push 常量 +20B；片元 smoothstep 半像素覆盖率乘入
  alpha（与 WebRender/Chromium 简单裁剪的解析覆盖同型）。收益：1920×1200
  全屏附件 9.2M→4.6M 恒省（与是否使用裁剪无关）+ 裁剪 push/pop 不再录
  掩码绘制与模板态切换；嵌套裁剪 AABB 交集语义不变，圆角 SDF 取 level-0
  （旋转降级 AABB，v1 既定）
### 修复
- **增量重绘伤害带不含 AA 外扩环**：fill/gradient/stroke 的绘制 quad 恒向
  四侧外扩 1 逻辑 px（SDF AA 过渡带外半幅画在元素 bounds 外），而
  effectBounds 无阴影/描边时与本体框重合——按钮变色等重编帧外扩环不在
  伤害带内无人重画，旧色 AA 边缘残留为发丝竖线（点击后按钮右侧浅竖线）；
  effectBounds 增加 1px 基线外延（阴影/描边外延取 max 不回退）

# 0.2.9 — 2026-11-29
### 性能
- **渲染架构：删除持久离屏画布，主 pass 直渲 swapchain**——swapchain 每张
  image 维护双域（物理/逻辑）伤害历史账本，帧可画域 U = 本帧伤害 ∪ 该图
  历史脏区（首用/swapchain 重建/面积>65% 三兜底升级全量），
  renderArea=scissor=U 物理域、清单回放剔除带=U 逻辑域；render pass
  finalLayout 直达 PRESENT_SRC，canvas→SC 拷贝段整体删除。收益：每窗口省
  一份全屏 RGBA 画布显存（1920×1200 约 9.2M，4K 约 33M）+ 增量帧像素流量
  从"画+拷贝读写"约 3 份降为 1 份 + GPU 依赖链少一环；UI 线程保留式清单
  录制与回放剔除机制不变。玻璃捕获源改为当前 SC 图（中断段补
  PRESENT→TRANSFER_SRC 布局合法化 barrier），捕获/合成通路语义不变
### 修复
- **直渲初版增量重放带不含该 image 历史脏区**：scissor 已扩到 U 而回放
  剔除带仍为本帧伤害，历史脏区被框住却无人重画——swapchain 三图轮转时
  旧内容闪现/局部残留；剔除带改用 U 逻辑域（FrameToken 回传）后消除
- **present 失败重试不幂等**：伤害账本原在 beginFrame 即清当前图，重试帧
  重放范围缩水致陈旧区漏画；改为 present 成功后清零，重试范围不缩水、
  丢帧后该图下次呈现自愈

# 0.2.8 — 2026-11-27
### 构建
- **Linux 编译护栏：两处无守卫的 windows.h**（`src/app/crash_reporter.cpp`、
  `src/utils/string_utils.cpp`）：前者的 mingw 模块边界守卫 + windows.h +
  time.h 整段位于 `_WIN32` 守卫之前，后者的守卫宏 + windows.h 与
  `Utf8ToWide` 定义无守卫（接口声明本就有）——两处均移入
  `#if defined(_WIN32)`，非 Windows 平台不再文本包含 windows.h
- **测试入口按平台条件编译**（`test/example.cpp`）：
  `kwik.platform.win32_window` 的 import 与两处 `PlatformWindowWin32`
  构造改 `#if defined(_WIN32)` 包裹，非 Windows 下为空基类指针、main
  判空退出——入口不再硬依赖 win32 窗口类型，Windows 行为不变。两项改动
  仅在 Windows 上验证，Linux 构建待首次跑通
### 删除
- 三个 `.bak` 残留文件（`modules/render/opengl_backend.cppm.bak`、
  `src/render/opengl_backend.cpp.bak`、`src/render/vulkan_backend.cpp.bak`，
  共 1698 行）：均为空实现或整段注释的旧后端，不参与任何构建目标

# 0.2.7 — 2026-11-21
### 性能
- **reconcile 精准标脏（State 增量渲染路径）**：`rebuildTree` 每轮无条件
  `markAllMeasureDirty + markAllDirty`（全树重测量/全部 View 清单重编码/
  全屏伤害带）移除——改为各 props 应用路径逐字段 diff 后按节点标脏：
  - 新增 `kwik.core.props_compare`（`structPropsEqual`，与 props_reflect
    同源 C++26 反射成员枚举）供 ViewProps/各组件专有 Props 全等门使用；
    `Shadow`/`Gradient` 补默认 `operator==`，Chart 扩展补各子结构 ==
    （AxisProps 的 NaN=自动值域语义按双 NaN 相等比较）
  - `reconcileNode`：ViewProps 解析到局部比较，全等零动作（同时保留运行期
    setProp 局部值）；Button/Text/Input/Switch/Dropdown/TextArea/Image/
    Checkbox/RadioButton/Line/ProgressBar/ProgressRing/Spinner/Slider/
    RadioGroup/ScrollView/三个布局容器的 `applyXxxProps` 全部补全等短路 +
    变更标脏（含 `requestLayout`——P1b 后测量不再全量，缺此则内容增长的
    TextView/Table 高度不更新）；`reconcileChildren` 结构变化（增删/新建/
    类型切换）由父级标脏承接
  - `renderFrame` 的 structuralChange 只在真结构变化时置位（此前每轮重置
    GPU 渲染缓存 + 全屏重绘）；实测：serial-assistant 持续收发场景渲染
    录制耗时 480ms/2s → 34ms/2s（-93%）
  - 行为锁：44 示例 smoke 双模式 + ctest；Chart 全等门补样式变更标脏

# 0.2.6 — 2026-11-20
### 修复
- **TextView 大内容滚动场景内存线性增长 + FPS 随行数崩塌**（流式日志类应用的
  双杀手，examples/serial-assistant 持续收发实测 420KB/s 无界增长、1464 行时
  60fps→3）：
  - 可见带剔除失效：onDraw 行剔除判据用自身 frame.height，自适应高度组件
    （无显式 height）该值 = 全内容高，永不剔除——全部行×全部字形逐条进
    ScrollView 烘焙清单（drawTextCached 一字形一命令），叠加清单双拷贝
    （pending 草稿 + published 快照）每行常驻 ~40KB；改用最近滚动宿主的
    视口可见带（viewport 公开 + scrollCompensation，与 ScrollView::onDraw
    的 visRect 同口径），无滚动容器退化为原全量行为。清单命令数从随行数
    无界（实测 9 万+）降为恒定 ~2.7 千
  - rebuild_ 全量重排：每批内容变更对全部 run 重跑 harfbuzz 塑形（O(总字形)，
    稳态每批 4200 次调用），既拖垮帧率又以大批量分配/释放加剧堆碎片（稳态
    WS 仍缓涨）；改哈希索引旧 RunShape、matchesKey 终判（含 layoutEpoch，
    字体/DPI 变更自动失效）复用未变 run 的 layoutResult——稳态每批塑形
    4200 → ~3 次。1464 行稳态实测 FPS 3 → 30+、WS 147 秒 -3.8MB（平稳）

# 0.2.5 — 2026-11-19
### 构建
- **quickjs-ng 0.13.0 → v0.18.0 升级**：vendored 快照换源至 tag v0.18.0
  （d7215b0，2026-11-01）；interrupt handler 回调首参 JSRuntime* → JSContext*
  （QuickJSRuntime 适配）；Clang/Windows CRT 宏与 MSVC-ABI 栈旗标 0.14.0 起
  已上游化，patches/quickjs 清空；0.17 起字节码线格式变更，Release 嵌入式
  字节码随 compile_js_bundle 重生成
- **JS 内存硬顶 256MB → 64MB**：0.18 低内存路径重写后 16MB 金丝雀
  kwik_js_tests 20 连绿；表格示例的 10 万行 JS 数据单脚本峰值约 30.6MB，
  32MB 无工程侧余量，取 64MB 保留大数据页能力（不改变进程 RSS）

### 修复
- **quickjs 0.18 重复导出名校验更严**（`src/bridge/bindings.cpp`）：
  `theme` 在 `ui_exports[]` 与 `JS_AddModuleExport` 重复声明，0.13 容忍；
  0.18 在 `import { theme }` 时报 duplicate exported name，car/docs 示例
  加载失败——删除重复声明
- **外部宿主样板 GCC16 模块边界冲突**（`examples/external/main.cpp`）：
  `Windows.h` 文本包含链生成第二份 c++config 实例，与 `import std` 的模块
  收编声明冲突；补 `test/example.cpp` 同款守卫宏并统一经 std 模块导入
- **400 帧冒烟不退出**（`src/app/application.cpp`）：FPS 统计每 2s 清零
  `frameCount`，冒烟上限复用同一计数导致 >120 帧永不退出；分离单调
  `totalFrames` 作为退出判定

# 0.2.4 — 2026-11-18
### 修复
- TextView 滚动容器内拖选/点击定位错位：hitByteForPoint_ 补 scrollCompensationOf 上溯累加，滚动域坐标先回未滚动域再逐行映射（scroll=0 零变化）
- 拖选超出滚动视口边缘无自动滚动：ScrollView 新增 dragAutoScroll（40px 边缘带按带深步进、到边界返 false），TextView 用 CoreTimer 16ms 周期驱动滚动并重投命中扩展选区，拖选结束/失焦/到界/出带/析构即停
- Dropdown 暗色主题不适配：五色默认值改透明哨兵（对齐 Button/Tabs 惯例），resolveThemeDefaults 按 ThemeProvider 的 onSurface/onSurfaceVariant/surface/surfaceVariant 回填——此前默认硬编码黑字/白菜单/浅蓝悬停堵死回填路径
### 新增
- TextView selectionPadY 属性：选区高亮上下扩展像素（默认 0=贴字形墨迹带，钳制在行带内，调大趋近整行带）
- WindowOptions.iconResourceId：窗口/任务栏图标可直接取 exe 内嵌资源（>0 优先于 iconPath，资源缺失回退文件路径），发布单 exe 不再依赖外部 .ico

# 0.2.3 — 2026-11-15
### 修复
- **无边框窗口最大化盖住任务栏**：SW_MAXIMIZE 默认窗口矩形铺满整个显示器——
  客户区虽经 WM_NCCALCSIZE 夹到工作区，但客户区外的窗口区域（任务栏带）成
  为无人绘制的非客户区，视觉上一条空白带盖住任务栏（应用状态栏"消失"）。
  HandleMessage 新增 WM_GETMINMAXINFO：无边框最大化矩形 = 工作区 + 不可见
  厚边框补偿（负偏移抵消 WS_THICKFRAME 的 resize border 外扩，客户区经
  NCCALCSIZE 归零恰 = rcWork），窗口不再覆盖任务栏区域
- **文本选区服务宿主悬空段错误**：TextSelectionService::host_ 持 Selectable
  裸指针，防悬空的 alive() 为**虚调用**——宿主 Text 析构后内存释放，虚调用
  读 vtable 本身即段错误（查表机会都没等到；触发面：点击文本后列表/日志
  重建析构宿主，快捷面板列表重建实测必崩）。接口 alive() 替换为
  livenessKey()（返回 TargetLiveness 登记键 = EventTarget 首基地址），服务
  begin 时缓存键、pruneIfDead 改**非虚查表**（宿主死后表项已被析构注销
  移除，纯哈希查询不触碰已释放内存）；Text/Input/TextArea/TextView 与
  测试替身同步（"宿主死亡"用例改为模拟析构注销）
### 新增
- **Image 内联 SVG 源（`svg` 字段）**：`Image({ svg: "<svg…/>", width, height })`
  直接接受 SVG 文本，nanosvg 按显式尺寸光栅化（与 .svg 文件版共用光栅化段，
  ImageSource 新增 SvgInline）；矢量随 DPI/缩放清晰、文本随 JS 字节码进 exe
  零外部资产文件，颜色可经 JS 模板插值一份模板适配深浅/hover 多态；`svg`
  字符串变更（reconcile 判据）自动重光栅化。图标按钮配套：透明 Button +
  align center 的 Image 子级
### 构建
- **编译档 preset 化 + README 无效 `--config` 用法修正**：新增 `gcc-release`
  configure/build preset（build-release 树 + `KWIK_BUILD_TYPE=Release`），编译档
  入口统一为 preset / `KWIK_BUILD_TYPE`（`CMAKE_BUILD_TYPE` 被 FORCE 绑定直传
  无效；单配置生成器 `--build --config` 静默忽略）；README 安装节去冗余
  `--prefix`（前缀默认落构建树）、新建工程节补 find_package + kwik_js 三行
  接入（样板 examples/external）；依赖管理.md 补 SDK 消费一节；版本三处
  对齐 0.2.3（project VERSION / ConfigVersion / CHANGELOG）
### 修复
- **View/Button 显式尺寸 content-box 孤岛——与全库 border-box 口径分叉**：
  base View::onMeasure 与 Button::onMeasure 此前把显式 width/height 当
  "内容尺寸"另加 padding（实际总尺寸 = 显式值 + padding×2），而 FlexLayout/
  GridLayout/Text/Checkbox/ScrollView 等均按"含 padding 总尺寸"直读——
  同一份 JS 里 `View({height:28, padding:[4,6]})` 实际渲染 36px、子内容
  顶部锚定（标题栏会话标签文字/关闭图标整体偏上 4px 的根因）。统一为
  border-box：显式值即总尺寸（resolveEffectiveSize 返回值直读，自适应
  路径仍 = 内容 + padding 不变）
- **Text 在 alignItems:center 容器内整体偏上**：TextLayout 行盒烘焙
  baseline = -minY 把墨迹贴行盒顶、行距空白全沉行盒底（自动行高
  fontSize×1.4 下 12px 字约 3.4px 空白全在下侧），行盒被居中时文字视觉
  偏高；改 half-leading 口径（baseline = -minY + (rowH−lh)×0.5，行距
  上下对分，墨迹在行带内居中），Text.verticalAlign 默认 Top→Center
  （frame 高于内容时墨迹块居中，Button/Checkbox 等自绘居中不读此字段），
  选区高亮矩形同步改为贴合本行墨迹上下沿

# 0.2.2 — 2026-11-14
### 修复
- **SDK 安装不完整——扩展产物缺失**：Extension.cmake 此前无任何 install
  规则，install 树缺三样——扩展归档（libkwik_ext_video/g3d/chart.a）、
  扩展模块接口（modules/ext/*/interface/*.cppm，消费者 glob 不到即无法
  import kwik.ext.*）、扩展三方归档（ffmpeg 五件套 ~42MB、fastgltf+simdjson
  ~15MB，均随对应扩展条件安装，GNU ld 按符号拉取故不用扩展零成本）；
  另 libTernMath.a 归档已装但 KwiKUIConfig.cmake.in 的链接 glob 未含——
  装 Chart/G3D 后消费者链接必炸，补入 glob 并保序（fastgltf 在 simdjson 前、
  ffmpeg 五件套显式 avformat→avcodec→swscale→swresample→avutil 字母序会
  倒置）；顺手补 kwik-uiConfigVersion.cmake（find_package 版本管理）
- **外部工程（find_package 消费者）无法编译 SDK 模块**：KwiKUIConfig.cmake.in
  此前只传 cxx_std_26——SDK 模块用 std::meta 反射，消费者三缺口逐级踩坑：
  ① GNU 无 -freflection 旗标 → 按目录级 add_compile_options 注入（须让 std
  模块 BMI 也带旗标构建，否则 std::meta 整体缺席 std BMI）+ link_libraries
  (stdc++exp)；② vulkan-1.lib 挂在 SDK 静态库之前，GNU ld 单遍归档处理时
  vk* 未定义引用尚未产生、导入库成员不拉取 → SDK 静态库 glob 提前挂接保序；
  ③ 消费者重编译 .cppm.obj 与 SDK 库成员的 inline 局部静态多定义 → 补
  -static + -Wl,--allow-multiple-definition，Release 加 -Wl,--gc-sections
  （均为主构建 add_link_options 同款，同实体语义安全）

# 0.2.1 — 2026-11-14
### 新增
- **混合字体策略（Flutter/Qt 式）**：主字体优先平台系统默认——
  FontManager::loadSystemDefaultFont()（src/render/text/text_font_manager.cpp，
  平台分支沿用既有 systemDefaultFont()：Win=微软雅黑 msyh.ttc / macOS=苹方 /
  Linux=Noto CJK ttc）；KwikRuntime 启动改为系统默认优先、失败回退仓库自带
  （src/app/kwik_runtime.cpp）。观感与系统一致；系统字体可用时自带字体文件
  不进内存、发行包可裁剪；fontFamily 属性可命中系统字体名。字体资产
  OTF→TTF：NotoSansSC[wght].ttf（glyf 轮廓，FreeType 按字形按需读取）；
  loadFont 请求名去扩展化（resolveFontPath 扩展序 .ttf 优先 .otf，
  js_tests/core_tests 同步），旧 OTF 保留可回退
### 修复
- **可变字体默认实例非 Regular 时整屏文字变细**：FreeTypeTextFace 构造对
  VF 归一化（src/render/text/text_face_ft.cpp）——FT_Get_MM_Var 遍历轴取
  文件默认值、wght 轴固定 400（F2Dot14），且须在 hb_ft 建立前完成使
  HarfBuzz 度量/轮廓同源；对任何 VF 文件免疫"默认实例非 Regular"
  （GF NotoSansSC[wght].ttf fvar default=100 Thin 实测触发全屏细体）
- **AnimationEngine::groups_ 泄漏**：startMulti 插入的组条目无任何清理
  路径（notifyGroupComplete 只清回调表）——每次 startMulti 残留一个
  map 节点 + vector，隐式 transition/组合动画逐次积累；改为组完成即
  摘除，顺修回调内 startMulti 重入时 erase 迭代器 rehash 失效（UB）
  隐患——摘除提前、回调殿后。组操作对完成组本为 no-op（成员动画已
  删除），对外零行为差
- **channel.handle 同函数重复注册叠加**：jsHandle 无去重直接 push_back，
  dup 闭包随重复注册累积（捕获链钉死 JS 堆）——对齐 jsOn 惯用法按
  JS 值身份去重；跨 rebuild 新建闭包由 JS 侧约定规避（注册写在模块
  顶层，cppm 声明处文档化）

# 0.2.0 — 2026-11-14
### 新增
- **ElementType 名字表反射化**：src/element/element_type.cpp 重写——内置
  规范名（36 个）由 enumerator_of + identifier_of 编译期生成（枚举加成员
  自动进表，结构上零漂移），替代 36 行手写注册 + 静态 Init 块（顺带消灭
  一类静态初始化顺序依赖）；JS 别名（Root/Flex/Grid/Stack/List/Layer）
  为语义决策保留 constexpr 小表（目标枚举字面量编译器天然校验）。扩展
  类型（Video/G3D 等，id ≥ kFirstExtensionType）运行时动态注册原样保留。
  幂等口径行为不变：registerExtensionType 先查内置/别名表——Chart 等
  扩展名与内置枚举名重叠时复用枚举 id（js_tests Chart 幂等复用锁 +
  Layer 别名锁为回归网）。P2996 实现注记：enumerators_of 为单参签名
  （无 access_context），返回的 vector<info> 须在求值期内联消费
  （constexpr 变量持有堆结果 = 非常量错误）
- **版本语义**：0.2.0 起反射化改造收官（props 反射桥/parse 泛化/PropId
  语义表/dumpTree/ElementType 名字表，见 0.1.2）；主工具链 GCC 16.2
  （0.1.1 切换，Clang 支持止于 0.1.1）

# 0.1.2 — 2026-11-14
### 新增
- **C++26 反射桥基建（P2996）+ Slider 试点**：新增 kwik.bridge.props_reflect
  模块（纯模板）——编译期枚举 Props 结构体非静态数据成员
  （nonstatic_data_members_of/identifier_of），运行时经 index_sequence 展开 +
  [:r:] splice 逐成员转发 PropsExtractor::get（类型分派/绑定检测/@token
  拦截/NaN 拒绝全机制自动继承）。parseSliderProps 由手写 12 行 get 换为
  parseStructProps 通用路径，行为等价由 js_tests::test_slider_reflect_parse
  五锁锁定（数值/Color 串解析等价、未提供成员保留默认值、绑定元数据
  hasBinding/typeHint 正确记录、NaN 拒绝、reconcile 判型复用）。std 模块
  经 -freflection 构建（<meta> 以 __cpp_impl_reflection 门控，缺旗标时
  std::meta 整体缺席 std BMI——CMakeLists 在三方依赖 include 之后挂目录
  旗标：向后继承覆盖第一方与 std 模块目标、不泄三方）；kwik_bridge 目标
  PUBLIC 注入（import 本模块者的模板实例化同样需要）。
  PropsTraits<P>::overrides 语义例外名单机制就位（ViewProps 批 2 使用）
- **反射 parse 泛化铺开**：12 个纯机械 parse 函数（RadioButton/RadioGroup/
  Checkbox/TextArea/ProgressBar/Switch/Spinner/StackIndex/LazyList/
  DateTimePicker/ProgressRing + 试点 Slider）统一为 parseStructProps
  3 行泛化体——逐成员校验（存在性/null 拒绝/绑定检测/@token/NaN）经
  get<T> 全量继承；带语义段的 14 个 parse 保持手写（columns clamp/
  rowHeight 回退/Keyboard 规范化/optional 三件套等零改动）。顺带补全：
  RadioButton 的 textSpacing 此前手写漏 get 成死属性，泛化后生效
- **dumpTree 观测出口（F16 地基）**：JS 导出 dumpTree(rootId?)——先序
  遍历 View 树打印 type#id/frame + kPropKeys 全行属性值（readProperty
  直读，monostate 桩跳过；TypedProp 六类格式化）。反射语义表落地后的
  零额外内省成本产物；行为锁 js_tests::test_dump_tree_observability
  （全树 dump 可调用 + 子树 id 未命中安全跳过）
- **C++26 反射桥基建（P2996）+ Slider 试点**：新增 kwik.bridge.props_reflect
  模块（纯模板）——编译期枚举 Props 结构体非静态数据成员
  （nonstatic_data_members_of/identifier_of），运行时经 index_sequence 展开 +
  [:r:] splice 逐成员转发 PropsExtractor::get（类型分派/绑定检测/@token
  拦截/NaN 拒绝全机制自动继承）。parseSliderProps 由手写 12 行 get 换为
  parseStructProps 通用路径，行为等价由 js_tests::test_slider_reflect_parse
  五锁锁定（数值/Color 串解析等价、未提供成员保留默认值、绑定元数据
  hasBinding/typeHint 正确记录、NaN 拒绝、reconcile 判型复用）。std 模块
  经 -freflection 构建（<meta> 以 __cpp_impl_reflection 门控，缺旗标时
  std::meta 整体缺席 std BMI——CMakeLists 在三方依赖 include 之后挂目录
  旗标：向后继承覆盖第一方与 std 模块目标、不泄三方）；kwik_bridge 目标
  PUBLIC 注入（import 本模块者的模板实例化同样需要）。
  PropsTraits<P>::overrides 语义例外名单机制就位（ViewProps 批 2 使用）
### 修复
- **PropId 枚举退役为语义表行号**：删除手写 enum class PropId（35 值）与
  kPropMetas 的 35 组手写 reader/writer lambda（~430 行）——单一事实源改为
  ViewProps 成员（反射）+ kPropKeys 34 行纯数据语义表（unit/flags/colorType
  是语义决策，人工保留；20 行 reader/writer 反射生成、14 行手写平移：
  transform 子结构族/width·height 清 widthPct/x·y 置 hasExplicit/shadow 与
  align·borderStyle·gradient 字符串透传/textColor·fontSize 组件侧桩）。
  **漂移编译期拦截**：生成行名字必须命中 ViewProps 成员（consteval 匹配，
  拼错/漏登/成员改名 = 编译错）。PropId 类型名保留（= std::uint8_t 行号，
  动画引擎/PropBus 签名零变化），哨兵 kPropInvalid/上界 kPropCount 替代
  COUNT；PropId:: 成员直引（13 处）迁移 propKeyOf()/kPropInvalid；
  core_tests 39 处断言同步改写。prop_meta.cpp 变空壳删除（全自足 cppm）
- **get<float> 的 NaN 拒绝未保默认值**（modules/bridge/props_parser.cppm）：
  此前实现先赋值后检查——out 已被写坏为 NaN 才返回 false，注释承诺的
  "拒绝后走字段默认值"从未兑现（NaN 沿 measure/layout 传播，std::clamp
  对 NaN 直通致子树消失）。改为先验后写：非有限数值拒绝时 out 未触碰。
  反射桥试点行为锁抓出
### 变更（破坏性）
- **PropBus 属性别名退役**：删除 PropMeta aliases 字段与 matchAlias——
  bg/backgroundColor、radius、bw、bc、tx、ty、w、h、top、left、right、bottom、
  flex 共 13 个短别名不再被 getProp/setProp/State 绑定/animate 识别，一律
  使用规范属性名（≡ViewProps 成员名）。定性依据：别名仅在 PropBus 路径
  生效而组件创建（parse）从不识别，同属性两套名两套行为；反射桥
  （C++26 P2996，已验证）"名即标识"哲学下命名空间必须唯一。行为锁改造为
  "短名不识别 + 规范名命中"双向锁；仓内 demo 与 docsite 实测零别名依赖，
  smoke 44/44 双模式不受影响。LayerView "open" 为组件层别名（parse 期
  同样生效），保留

# 0.1.1 — 2026-11-14
### 新增
- **主工具链切换 GCC 16.2**（niXman x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1），
  Clang ≥18 降为兼容口径（`cmake --preset clang` 独立构建目录，全门禁复验通过）。
  CMakePresets.json 固化双工具链路径（gcc/clang 两 preset，构建档经
  `KWIK_BUILD_TYPE` 缓存变量切换，不再需要多目录）；FFmpeg configure 工具名随
  主编译器自动分派（GCC→binutils 家族 / Clang→llvm-* 家族）。`import std` /
  模块/CMake 4.3.2 全栈在 GCC 16 下可用，`-freflection`（C++26 P2996）验证通过，
  为反射桥重写铺路。**Clang 构建口径就此退役**：支持至 v0.1.1
  （llvm-mingw-20260421-ucrt-x86_64，Clang ≥ 18，全门禁最后一次复验通过）；
  反射桥（C++26 P2996，Clang 主线未实现）引入后不再提供 Clang 构建，
  clang preset 保留仅供考古/bisect
- **C printf 桥**（include/kwik/c_bridge.h + src/utils/c_printf_bridge.cpp）：
  GCC16 std 模块不导出 C 库函数 using 声明且文本 stdio.h 与模块收编声明语言
  链接冲突——printf 族经 extern "C" 桥符号提供；fprintf 一类触发 binding 合并
  校验的名字禁用于模块 TU（改经 Log）。模块边界守卫宏（C 头包装路径预包含 +
  内在函数 guard）写入 windows.h/quickjs.h/FFmpeg 消费 TU，规则注释就位

### 修复
- **G3D staging 扩容等闲与释放顺序颠倒**（src/render/vulkan/vulkan_3d_renderer.cpp）：
  11-13 引入的 growStaging 先 freeStaging 后 vkDeviceWaitIdle，在飞帧仍绑定旧
  staging 时使用中释放（验证层报 vkFreeMemory in-use，驱动层面为 UB）——按注释
  原意改为先等闲再释放。Clang 时序恰好未触发，属潜伏 bug 非迁移回归
- **Constraints::constrain 约束倒置崩溃**（modules/core/constraints.cppm）：
  flex 剩余空间为负时上游传入 maxWidth<minWidth，GCC 断言版 std::clamp 拒绝
  lo>hi 直接 abort（car/ivi 演示必现；libc++ 无检查静默放行长期掩盖）——宽高界
  归一化后 clamp，与 inset() 防御哲学对齐
- **FFmpeg 归档链接序**（cmake/modules/Extension.cmake）：GNU ld 归档单遍扫描
  要求依赖者在前——avutil 曾排在 swscale 之前（lld-link 重扫归档故 Clang 无感）；
  三个扩展库补链 kwik_utils（kwik_snprintf 定义库须排在使用库之后）
- **GCC 运行时全静态**（CMakeLists.txt）：仅 static-libgcc/libstdc++ 不够，
  libwinpthread-1.dll 动态链接时运行期 PATH 撞旧版缺 clock_gettime64 入口点
  （0xc0000139）——GNU 改 `-static` 三件全内嵌
- **生成的 shader 头缺 cstddef**（shaders/spv_to_header.cmake）：用了 std::size_t
  却只包含 cstdint，GCC 下经模块泄漏侥幸可见、Clang 下编译失败——生成头自足
- **GNU Release 暂关 IPO**：全局 LTO 使 vendored 三方归档（harfbuzz 实测）混
  COFF/LTO 对象时 lto1 报格式不匹配——Clang IPO 不受影响，挂任务清单跟踪

# 0.1.0 — 2026-11-13
### 新增
- **G3D 材质贴图最小支持**：glTF 加载器提取 TEXCOORD_0、材质
  baseColorFactor/baseColorTexture（内嵌 bufferView 与外部 uri 图片字节均
  装载，`extensions/g3d/impl/g3d_gltf.cpp`），组件侧 stb 解码后经
  TextureManager 异步上传（Image 组件同款入队/回执/重试模式，
  `extensions/g3d/impl/g3d.cpp`）；渲染层 Vertex3D 增 UV（24→32B，
  `modules/render/command.cppm`）+ 贴图管线变体（`shaders/mesh.slang`
  fragmentMainTextured 采样入口，管线经工厂 externalSetLayout 复用
  ImageRenderer 的纹理注册表 descSet/setLayout——纹理生命周期全归
  ImageRenderer，`src/render/vulkan/vulkan_3d_renderer.cpp`）。有材质节点
  逐节点着色/采样，无材质节点维持 setColor 纯色路径不变
- **G3D 相机 API + 自动取景**：距离/FOV/深度裁剪面原全部写死
  （4.0/45°/0.1/100，任意尺寸模型被远平面裁掉或缩成点）——新增
  `camDistance(d)` / `fov(deg)` / `clip(zn, zf)` / `frameModel()`（按
  loadModel 时计算的场景包围球取景，远平面自适应放宽）；顺手去重
  bindG3DMethods 中 autoRotate 的重复登记项
  （`extensions/g3d/impl/bindings.cpp`）
- **G3D 冒烟纳管 + 材质测试资产**：`test/tools/smoke.py` 默认集纳入
  g3d（43→44 项）；新增 `test/gen_cube_tex_glb.py` 生成带 UV + 内嵌 PNG
  四象限棋盘贴图的 `test/cube_tex.glb`（纯标准库手写 GLB/PNG），
  `test/ui/g3d.js` 扩为三块布局（贴图模型 + frameModel / 纯色模型 / 基本体）

### 修复
- **mesh 顶点槽超容静默丢弃网格**（`src/render/vulkan/vulkan_3d_renderer.cpp`）：
  单帧槽满即裸 return，大模型部分/整体不渲染且无任何提示——丢弃前
  Log::warn 告警（按帧节流）+ 帧首按需倍增扩容 staging（192KB 起，
  32MB 封顶，扩容前全设备等闲保证在飞帧安全）。非 3D 应用永不触发
  溢出 → 永不扩容，内存占用维持原 192KB 基线零增量

# 0.0.0 — 2026-11-12
### 新增
- **三方依赖全量快照内嵌（零 submodule、零构建网络）**：9 库
  （quickjs / freetype / harfbuzz / stb / nanosvg / msdfgen / FFmpeg /
  fastgltf + simdjson）源码以普通文件随主仓 git 分发，删除 `.gitmodules`
  与全部 gitlink——协作者 `clone` + `cmake -B build` 即编译，无需联网
  （FFmpeg 后端除外：需本机 git bash + mingw32-make 工具链，非网络下载）
- **依赖引入入口统一**：新建 `cmake/modules/Dependencies.cmake`
  （快照守卫 + 逐库 target + `kwik_stb` 接口头 + simdjson 前置于 fastgltf），
  FFmpeg 的 configure+make 构建驱动迁入独立 `cmake/modules/FFmpeg.cmake`；
  `Extension.cmake` 收敛为纯扩展插件定义，video/chart/g3d 扩展按
  `KWIK_ENABLE_*` 条件链接，根 `CMakeLists.txt` 只消费不定义
- **fastgltf 零联网改造**：本地 `third_party/simdjson`（v4.6.2）以
  `simdjson::simdjson` target 前置注册，fastgltf configure 期检测到 target
  即跳过 simdjson 下载（`patches/fastgltf/fastfltf.patch` 旧 curl workaround
  一并移除；`fastgltf/deps/` 保留为离线备份，构建不消费）
- **三方升级/补丁工具链**：`scripts/vendor_update.ps1`（逐库 tarball 下载→
  快照替换→补丁重放，全量保留模式规则表；下载失败可切 jsdelivr 镜像）+
  `scripts/apply_patches.ps1`（补丁批量重放）；我方构建补丁固化为
  `patches/quickjs/0001-llvm-mingw-msvc-compat.patch`（CRT 告警宏 +
  Clang/MSVC-ABI 8MB 栈旗标）与
  `patches/harfbuzz/0001-cmake-link-visibility.patch`
  （THIRD_PARTY_LIBS→PRIVATE、freetype→PUBLIC 修链接可见性），快照内
  已烤入同等修改，升级时重放
- **版本登记**：`third_party/README.md`（逐库 Upstream/Version/License/
  Patches/模式说明）、`docs/依赖管理.md`（结构/协作者构建/升级 SOP/
  补丁纪律/新增依赖流程）

### 修复
- **Dropdown 菜单宽度恒取触发区宽，长项文本被裁**（端口下拉显示不全）：
  菜单宽改为 max(触发区内容宽, 最宽项文本 + 左右 24px 内边距)，按当前字号
  塑形所有项并缓存（items/fontSize 变更在 applyDropdownProps 清零）；右侧
  越界时整条菜单左移贴视口（不裁文本），宽度上限 = 视口宽 − 8。行为锁
  test_dropdown_menu_width_autofit（触发宽 120 的长项菜单实测 305）。
  同批修复：触发区选中文本按整个 inner 裁剪，长串口名从右侧箭头底部穿过
  ——文本单独裁剪到箭头左侧（右缘留 26px，箭头完整绘制）
- **FFmpeg 后端 bash 解析**（`cmake/modules/FFmpeg.cmake:17-69`）：Git bash
  查找改为经 git.exe 逐级上溯反推安装根（覆盖 `Program Files` /
  `C:/software/Git` / `mingw64/bin` 布局），`NO_DEFAULT_PATH` 杜绝 PATH
  兜底撞上 `C:/Windows/System32/bash.exe`（WSL bash，不识别 `/c/` 路径，
  configure 直接 No such file or directory）；`uname -s` 终检（MINGW|MSYS
  才认，WSL=Linux 按设计降级 Null 播放器）；内部变量更名
  `KWIK_FFMPEG_BASH` 绕开旧 CMakeCache 的污染条目（find_program 见已有
  缓存即复用，换名免手工清缓存）。本机此前 ffmpeg 后端从未跑通
  configure，现已完整编译 5 个静态库并编入 video 扩展
- **裁剪变体首次可完整构建**（`test/example.cpp:19-30,354-361` +
  `test/CMakeLists.txt:69-79`）：example 的 `kwik.ext.video`/`kwik.ext.g3d`
  import 与注册调用加 `#ifdef` 守卫，test 目标按 `TARGET` 存在性注入
  `KWIK_HAVE_VIDEO`/`KWIK_HAVE_G3D`（与 chart 既有模式统一）。此前
  `KWIK_ENABLE_VIDEO/G3D=OFF` 时 example 必然编不过（历史遗留——
  旧根 CMakeLists 无条件链 video/g3d，本就不是回归）

# 0.0.0 — 2026-11-10
### 新增
- **无边框窗口 + 任务栏图标（Win32）**：`WindowOptions{decoration, resizable,
  iconPath, showInTaskbar}` + `Create(title, w, h, opts)`（其余平台走默认
  重载零改动）；无边框 = `WS_POPUP|WS_THICKFRAME` + `WM_NCCALCSIZE→0`
  （客户区铺满整窗，保留原生缩放边缘/Aero Snap/系统阴影），`WM_NCHITTEST`
  按「边缘缩放带 > JS 拖拽区(HTCAPTION) > 客户区」判定（拖拽区逻辑坐标按
  当前屏 S₀ 换算，最大化时夹到工作区），双击拖拽区走系统最大化/还原；Win11
  DWM 圆角（dwmapi 动态加载，Win10 降级直角）。JS 命令面
  `setWindowDecoration / setWindowResizable / setDragRegions /
  minimizeWindow / maximizeWindow / restoreWindow / toggleMaximizeWindow /
  closeWindow / isWindowMaximized / setWindowIcon`，根事件
  `onWindowStateChange`（{state,maximized,minimized}）；窗口查询面提前到
  JS 求值前接线（模块顶层即可 `getWindowSize()`）。窗口/任务栏/Alt-Tab 图标
  经 `WM_SETICON` + 窗口类图标（新增 `resources/icons/kwik.ico`，全部示例
  默认携带）。新验证页 `example.exe frameless`（自绘标题栏 + 拖拽条 +
  控制按钮 + 状态事件联动）。行为锁 test_frameless_hit_test（边缘优先/
  四角/拖拽区半开区间/禁用缩放带——拖拽区提到边缘前即红）
- **滚动定位能力**（对齐浏览器 Ctrl+F / Flutter ensureVisible 的"两层"语义：
  高亮在文本层、滚动在容器层）：`TextView::offsetRect(offset)` 返回字节偏移
  所在行盒（行高推进与 onDraw 同式，几何共源）；`ScrollView::ensureVisible(rect)`
  按最小位移把矩形滚进视口（带内幂等、越界 clamp 收口、打断 fling/回弹物理）；
  JS 命令面新增 `revealText(id, offset)`（`findText` 返回值直接可用，沿父链
  找最近 ScrollView，无滚动祖先安全 no-op）；查找导航补齐 上一个：
  `TextView::findPrev(needle, before)`（rfind 反向，命中起点严格左于 before，
  缺省=文本尾）与 `findText` 正向对称，JS `findPrev(id, needle[, before])`
  可达——上一处/下一处/回绕闭环齐全。新验证页 `example.exe
  textview_scroll`：固定查找栏 + 可滚文档区，输入关键词 → 高亮命中 + 自动
  滚到首个命中，上一处/下一处逐条跳转并显示 第 k/N 处（原 `textview_m0`
  保持不变）。整篇查找：`textViewIds(rootId?)` 先序枚举子树内带 id 的
  TextView（隐藏子树跳过），demo 跨 10 段聚合匹配列表 → 第 k/N 处跨组件
  计数 + 逐条翻滚（此前查找按单组件 id 作用域、只有末段可查）。行为锁
  test_scrollview_ensure_visible（最小位移/幂等/clamp——
  去掉向下分支双红）+ offsetRect 两行行盒断言并入字形墨迹锁 +
  test_textview_find_prev（双向/边界/回绕闭环，rfind 改正向即红）+
  test_collect_textview_ids（先序/仅带 id/隐藏跳过，去可见过滤即红）
- 图表交互：全类型 hitTest 命中（pie 扇区 / bar 柱矩形 / line 数据点 / gauge
  圆域→当前值）；悬停 tooltip 浮层（`showTooltip`，锚定命中元素）；悬停高亮
  （扇区外移 / 柱面提亮 / 数据点放大+十字线）；图例点击开关系列（隐藏系列
  灰显占位可再点开）；JS 点位事件 `onPointHover` / `onPointClick`
- 轴系统 nice-number 刻度：步进从 1/2/5×10ⁿ 序列选取，值域边界自动扩到步进
  整数倍——不再出现 0.333333 类等分刻度，数据不满贴边
- 轴值域覆写 `axis:{ yMin, yMax }`（line/bar）：显式侧不参与 nice 扩边；双侧
  显式 + 空数据 = 先立空坐标系（实时曲线数据未到先画网格）
- 数据更新语义 `animateOnData`（默认 true）：系列身份一致时从当前显示值插值到
  新值（morph），实时仪表刷新不再重放入场动画；false = 立即落位；系列增删/换名
  → 重放入场
- ChartRenderer 契约扩展：`hitTest` / `tooltipText` 虚函数；`chartPlotAreaOf`
  纯函数导出；`chartDrawLegend` 返回命中矩形；`chartDrawTooltip` 共享浮层
- Chart 查询接口 `displayProps()` / `isMorphing()`（morph 中间态可观测）
- gauge 中央数值读数 `gauge.detail`（opt-in，默认关闭 = 原 children 组合行为
  不变）：盘心当前值 + `detailUnit` 单位 / `detailFormat` 规格 / `detailFontSize`
  / `detailColor`（支持 "@token"）/ `detailOffsetY`；数字随动画与 morph 插值
  同步走，指针模式默认自动下沉避让 hub（显式 detailOffsetY 覆盖）
- G2D 能力补齐（Canvas 常用子集）：`fillText`（走 TextRenderPipeline 与 Text
  同管线，HarfBuzz 整形 + glyph cache）；线性/径向渐变画刷 `fillRect`；`translate`
  / `rotate` / `scale` 变换命令（save/restore 同时覆盖样式+变换）；单弧描边
  自动走 Ring SDF（像素级圆弧，详见修复节）；示例扩容 test/ui/g2d.js 12 画布
- G2D 渲染质量与性能：路径填充形心扇 → **ear clipping**（凹/凸/星形/多轮廓
  一次 fill 正确成型）；描边重写为 **SDF 胶囊管线**（与 chart 折线同源，弧线
  /斜线像素级平滑，strokeRect 走 SDF 直角描边）；录制层 std::function 闭包 →
  13 种命令变体内联存储（高频重绘零堆分配）；三角形渲染器同 push constants
  连续命令自动合批（绘制次序不变，像素零差异）
- 示波器/频谱仪性能基准页 `example.exe scope_bench`（test/ui/scope_bench.js）：
  黑底荧光屏三面板，60Hz 定时器 reset+全量重录。实测 G2D 链路每帧 JS 生成
  6256 点 + ~8500 次 FFI 重录 + GPU 重绘 = **帧均 2.44ms ≈409fps dropped 0**
  （60Hz 预算仅用 ~15%）；对照 Chart series 桥接链路同负载帧均 6.19ms 同样
  达标——示波器/频谱仪级仪器刷新性能验证通过。要点：G2D 高频重绘须模块级
  实例 + 定时器内 reset() 重录（reconcile 复用实例时渲染函数内重录不上屏）
- TextView 富文本 M1 四项（对齐主流框架富文本能力）：**斜体渲染**（FreeType
  12° 剪切矩阵，塑形/栅格化双侧同变换，GlyphKey 加 italic 位独立缓存）；
  **段落属性** `lineHeight` 倍率 × `textAlign`（left/center/right，对齐偏移
  烘进行内坐标，绘制/命中/选区/光标全链路一致）；**行内链接**（TextRun `link`
  字段，readOnly 单击 / 编辑态 Ctrl+单击触发 `onLinkClick({url})`，链接色
  强制下划线，复制粘贴保留链接身份，`linkColor` 可配）；**查找高亮**
  （`findText` / `highlightAll` / `clearHighlight` 全局命令函数按 id 定位，
  第三态琥珀高亮垫底于选区，编辑后偏移自动重扫自愈，`highlightColor` 可配）。
  行为锁 test_textview_find_highlight / test_textview_lineheight_measure 入
  core_tests；验证页 textview_m0 扩为 M0/M1 综合页
### 修复
- **任意一次 State 重建后 TextView 边框/圆角消失**（textview_scroll 查找重建
  复现；Input/SpinBox 同族）：reconcile 复用节点重置 ViewProps，把构造期
  非 token 默认（TextView/Input 的 1px 边框 + 4px 圆角、SpinBox 白底灰边 +
  圆角 + 内边距）冲成 0，而 resolveThemeDefaults 只回填主题色不补这些槽位
  ——真页探针实测重建后 bw 1→0、radius 4→0（初始路径因构造函数赋值正常、
  重建即丢）。修法：三个组件 resolveThemeDefaults 按构造函数同语义回填
  （仅槽位仍为原始默认时生效，与 Button radius 6 同一纪律）。行为锁
  test_component_reconcile_ctor_defaults（去回填即红）
- **查找导航当前命中无视觉区分**：highlightAll 全体命中同色浅琥珀，上一处/
  下一处看不出当前项——TextView 增 `setActiveMatch(start, len)`（当前命中
  区间：绘制在浅琥珀之上、文字之下的深琥珀 255,152,0,140；内容编辑
  rebuild_ 自动清除），JS 命令面 `setActiveMatch(id, offset, len)`；
  textview_scroll 导航逐条设置当前项（跨组件先清前一项）。行为锁
  test_textview_active_match（夹取/清除/内容变更自清）+ 绘制断言（深琥珀
  矩形落当前行带、清除后消失；去绘制块即红）
- **TextView 全篇文字竖直下坠 ascender 高度**（textview_m0 复现：居中示例
  第二行只剩顶部一条被裁、首行顶部 18px 大空白，页面底部看起来像被遮挡）：
  TextLayout 已把基线预烘焙进 `glyph.y`（语义 = 相对行顶），onDraw 仍按烘焙前
  语义再叠一次行内基线（`copy.y = baseY + sg.y`）——两次基线叠加，真机
  dpi1.5/NotoSansSC 实测 `baseY − drawY = ascender@15 = 18px`。修复 =
  ShapedGlyph 增 `bearingY`（墨迹顶到基线的逻辑距离，shaper 保存原值），
  TextView 逐行按"行内最大字号"带状居中定共享基线 B，字形按
  `copy.y = B − bearingY` 重锚（混合字号行 CSS 共基线，此前各组各算基线
  大小字错位）。行为锁 test_textview_draw_ink_in_box（真字体两段 `\n` 文本
  → 逐字形墨迹全在帧内 + 第二段真有字形绘制；回退旧写法 outOfBox=5 /
  inkTop−frameY=18 双红）
- **任何一次 State 重建后页面按钮全部消失**（textview demo 复现）：reconcile
  复用节点仅在带 themeTokens 时补调 resolveThemeDefaults——props 重置把
  组件主题兜底（Button primary 背景、Input surface 底等 12 组件同款纪律）
  打回透明后无人回填，无 token 组件首帧有色、重建后底色消失（白字按钮
  连字一起隐形，其余内容正常）。改为复用节点无条件补调（各实现只填仍处
  原始默认的槽位 + hasBackground 让位，显式值/运行期 setProp 值不被踩），
  与构造路径同语义；运行期写 background 经 Button::setPropertyTyped 置
  hasBackground 与 parse 路径一致。同族暴露的第二处：构造函数的
  borderRadius 6 默认同样被 reconcile 重置冲成 0（直角）——
  resolveThemeDefaults 补非 token 兜底（与构造函数同语义，显式 0 同被
  抬到 6 的既有 float 口径）。行为锁：js_tests 复现探针四相推进
  （全结构复刻 + 真实 Tap + relayoutTree 镜像 + 复合清单逐按钮同形填充
  断言，radius>0.5 同锁），无修复时 phaseD/E 双红
- Button onMeasure 字形缺席（无字体/塑形失败）时 constrain({0,0}) 把显式
  width/height 一并吞掉——按钮量成零尺寸即从页面消失；改显式尺寸兑现 +
  文本估算回退
- TextView 富文本剪贴板 wire 读端校验错位：写端每 run 记 8B 样式、读端按
  10B 校验——自写载荷末 run 校验恒败，样式保留粘贴全靠堆取整 padding 侥幸
  工作——序列化收编 clipboard_service 自由函数（serializeTextRuns/
  deserializeTextRuns）读写端同源，runs 往返行为锁入 core_tests
- 剪贴板 run 序列格式未含 link 字段：粘贴丢链接身份（与文档承诺不符）——
  格式升 kwik/text-runs-v2，每 run recordLen 定界，未知尾部字段安全跳过
- TextView reconcile 段落属性（lineHeight/textAlign/linkColor/highlightColor）
  变更只换属性不重排、content 纯样式/link 变更（text 不变）被静默忽略——
  applyTextViewProps 三路 diff：段落属性重建行 + requestLayout，content
  逐 run diff 扩至样式与 link
- TextView 富文本 M0 三项：**CJK 逐字断行 + 禁则**（纯中文段此前只在空格处
  折行、无空格溢出——现按字符断行，行首，。、！？等与行尾（「『等自动回退）；
  **样式保留剪贴板**（复制/剪切/粘贴带 run 序列自定义格式，框架内样式保留、
  外部应用回落纯文本）；**撤销/重做**（Ctrl+Z/Y 快照栈，连续输入 500ms 合并、
  100 步上限、光标随快照恢复）。顺带修复折行路径上一行残留 tail 字形的双绘
  隐患；行为锁 test_textview_undo_redo 入 core_tests；验证页 example.exe
  textview_m0
- `axis:{yMin,yMax}` 文档承诺但从未接线（死导出）——补齐全链路
- Chart::hitTestAt 坐标系错位：命中点按图表局部坐标换算，而渲染几何按 frame
  布局域计算，导致悬停命中失效/误命中——改 frame 域直用
- applyHover 空→空仍 markDirty（指针在图表内无命中区移动即重绘）——短路返回
- reconcile 无条件 applyChartProps：整页重建都让全部图表重放入场动画——数据
  未变时只更新非数据字段，动画状态延续
- 图例按可见系列过滤导致隐藏系列无法再点开——改全量生成（隐藏灰显占位）
- 填充路径/矩形放大后边缘锯齿：栅格化只对像素中心落在形内的片元求值，解析 AA
  过渡带的外侧半带没有片元可跑（有效过渡带仅约 0.5px）。修复 = 几何外扩
  1 物理像素 + shader 端减回：triangle 管线 triangulateFill 多边形级 miter
  外扩 + dist -= flag；rect 管线 fill/gradient/stroke quad 外扩 + SDF 精确
  加回（sd(p,hs+e,r+e)=sd(p,hs,r)-e 恒等式，无需额外传真实矩形）。实测边缘
  过渡带 0.38→1.27px；胶囊/圆环此前因 quad 自身外扩不受影响
- Path::moveTo 不建轮廓导致 moveTo+arc+closePath+fill 的扇形退化成月牙（弦线
  围成"内切三角形"白缝、月牙尖端外扩钳制产生弧缘毛刺）——moveTo 立即创建轮廓
  记录点（Canvas 规范），arc/ellipse 自动 moveTo 后跳过重复起点；新增
  sector_fill_probe 扇形覆盖探针入 ctest
- 单弧描边弧缘周期性凸起：stroke() 逐段 SDF 胶囊在关节处 SrcOver 覆盖率叠加
  （αA+αB−αAαB > max），AA 半覆盖等值线每段外凸约 0.2px 呈扇贝状。G2D 录制期
  识别"beginPath 后仅一次 arc"的单弧路径，重放改走 Ring SDF（gradMode=2）——
  像素级圆弧、零细分、无关节叠加，实测拱顶边缘上下各 1px 对称过渡带

# 0.0.0 — 2026-11-10
### 新增
- Chart 扩展化（extensions/chart/，kwik.ext.chart）：组件自内置迁移为可插拔
  扩展（ChartRenderer 类型注册表 + Axis/Legend 共享图层），`KWIK_ENABLE_CHART=OFF`
  可整体裁剪；类型身份经 registerExtensionType("Chart") 与内置枚举幂等复用，
  JS 用法零改动
- 饼图/环形图：`pie` 子对象——innerRatio 开 donut 环带（SDF fillRing 管线）、
  labelRadiusRatio 标签半径、startAngle 起始角
- 仪表盘刻度几何与指针比例可调：`outerRatio` / `tickInnerOffset` / `tickLength` /
  `tickLabelOffset` / `needleTailRatio` / `needleBaseRatio`（缺省 = 原硬编码，
  不传零视觉变化）
- 折线增强：`style.lineAreaOpacity` 面积填充、`style.lineCurve` Catmull-Rom
  过点平滑（细分采样仍走 SDF 胶囊管线）
- 图例位置 `legendPosition`（"top"/"bottom"，bottom 时 line/bar 绘图区自动让位）
- 数值格式化 `style.valueFormat`：printf 规格（"%.1f" 等），轴刻度/柱标签/仪表
  刻度三处生效，空 = 各处旧格式
- 主题 chartPalette 数组项支持 `[r,g,b(,a)]` 形态（此前只收字符串，静默丢弃）
### 变更
- Chart 主题 token 解析收口：style/gauge 子对象颜色字段（indicatorColor /
  needleColor / hubColor）支持 "@token"（扩展本地 extractNestedColorTokens 以
  "style.xxx"/"gauge.xxx" 键注册，reconcile 钩子重提取清旧防 stale）；
  子对象字符串值一律拒绝转换（与核心 PropsExtractor::get 同口径），
  字号字段缺省时走主题 caption 兜底
### 修复
- Chart style/gauge 子对象传 "@token" 字符串会注入 NaN（数值字段）/透明色
  （颜色字段）——根因为核心 extractThemeTokens 不递归子对象且扩展本地解析
  无守卫；现字符串拒绝 + 非有限数值拒绝 + token 正常解析
- gauge.labelEvery 历史从未被解析（props 文档声称支持），静默无效——补解析
- KWIK_ENABLE_CHART=OFF 时 example 编译失败（无条件 import 扩展模块）——
  example 侧以 KWIK_HAVE_CHART 条件编译
- 图例回退序号用可见项索引而非原系列索引（series[0] 隐藏 + series[1] 无名时
  显示 "1"，旧实现显示 "2"）
- 饼图负值计入总和而绘制跳过 ≤0 → 正值扇区按被夸大的份额绘制（缺口/重叠
  失真）——分母改只累有限正值，绘制与标签同口径
- 数据 NaN/Inf 无防线直落绘制命令（值域扫描首值即被永久污染、gauge 值
  钳制两比较对 NaN 恒 false 逃逸）——轴扫描/饼/bar/line 各消费点跳过非
  有限（line 断开处成对跳段、面积按有限连续段分段闭底缘、数据点跳过，
  NaN=无数据点且 categories 索引保持对齐）；gauge NaN 值先归 minV 再钳制

# 0.0.0 — 2026-11-10
### 新增
- Video 文件播放（FFmpeg）：`src` 指向本地媒体文件即真正解码播放——
  play/pause/seek/loop、autoplay；事件 onLoaded / onTimeUpdate / onEnd /
  onError / onBuffering / onPlaying；getProp 读 currentTime / duration /
  paused / buffering / videoWidth / videoHeight；setProp 可写 paused /
  currentTime / loop 做命令式控制
- FFmpeg 随主构建一次编译：`cmake --build build` 自动完成 configure 与
  静态库构建（llvm-mingw 同工具链，产物缓存 build/ffmpeg-build，首次约
  3 分钟），KWIK_VIDEO_FFMPEG=OFF 可回退 Null 播放器
- 解码像素直拷：YUV420P / NV12 / NV21 / YUYV / UYVY 零转换入流，其余格式
  swscale 兜底转 NV12；显示复用流模式 GPU 通路（含零拷贝）
- 示例素材与 demo：`video_media` 支持三路素材切换（sample.mp4 合成
  640×360/6s；video.mp4 1152×720/24s、video1.mp4 竖屏 720×1440/37s，
  后两者含 aac 音轨），换 src 走重开/重绑路径
### 变更
- 视频后端接口 VideoBackend（拉模型 grabFrame）替换为 MediaPlayer（解码写入
  私有流），不保留兼容层；FrameDesc 成为帧交接的唯一描述
### 修复
- 容器组件子节点丢弃：View/Flex/Grid/Stack 此前只取第 2 个实参，
  `Flex({...}, ...arr.map(...))`（展开写在实参位置）第 3 个起全部静默丢弃，
  整行 UI 消失且无告警——现与 Root 同惯例收全部实参并按元素展开数组；
  子节点中残留嵌套数组时告警点名原因（此前笼统报"无 type 的对象"）
- headless 环境媒体事件投递崩溃：主线程任务队列未初始化时解引用空指针
  （新增 Channel::hasMainThreadQueue 守卫，无队列即丢弃事件）

# 0.0.0 — 2026-11-09
### 新增
- Video 流模式零拷贝上传：设备支持 VK_EXT_external_memory_host 时，帧池
  槽内存直接导入为 GPU 拷贝源，渲染线程不再 memcpy（1080p NV12 每帧省
  约 0.3ms 与 3 份 staging 内存）；不支持或导入失败自动回退拷贝路径，
  KWIK_VK_NO_HOST_IMPORT=1 可强制禁用（对比/兜底）
- Video 流读数：getProp 可读 fps / droppedFrames / frameWidth /
  frameHeight（返回 number）；C++ 侧 VideoStream 同名接口
- 组件只读属性可声明类型（View::readOnlyPropType）：getProp 对无 JS
  写入痕迹的读数也能返回原生 number/boolean

# 0.0.0 — 2026-11-08
### 新增
- Video 流模式：`src: "stream://名字"` 显示宿主 C++ 推送的视频帧——宿主
  `createVideoStream(名字)` 后在任意线程 `acquire → 写平面 → commit`（池满
  丢帧不阻塞、最新帧优先）；页面先声明、宿主后建流也能自动接上；同一路流
  多处显示共享 GPU 资源只上传一份，不可见的显示端不上传
- 流模式像素格式：RGBA8 / BGRA8 直接显示；YUV 六格式（I420 / YV12 /
  NV12 / NV21 / YUYV / UYVY）按平面直传 GPU、着色器转色，支持 BT.601 /
  BT.709 / BT.2020 矩阵与 limited / full 范围（随每帧描述生效）
- Video `fit` 属性：contain（默认）/ cover / fill / none，语义同 Image
- 流纹理渲染通道：帧首预处理阶段（主渲染 pass 之前）录制上传，每路流
  三槽图像环 + 常驻上传缓冲，上传无需等待 GPU；分辨率/格式中途变化自动
  重建
- 演示：`example.exe video_stream`（8 格式并排对照、格式/矩阵/范围轮换与
  奇数尺寸、fit 切换、3×3 多路宫格与打乱顺序、先声明后建流）
### 修复
- Video 任意 State 变更都会重开视频（reconcile 无条件重置打开状态，接入
  真实解码后即"点任意按钮视频重头播"）：仅 src 变化才重开/重绑，
  loop / muted 原位生效
- Video 打开失败且 autoplay 时 play 与打开互相递归调用：autoplay 改为打开
  成功后直接启播
- Video 构造时即创建解码后端：改为首次使用时按需创建（流模式不创建）

# 0.0.0 — 2026-11-07
### 新增
- 主题运行时切换：ThemeProvider 的 `theme` 换成另一主题对象即换肤——
  Provider 原位复用并替换主题数据（逐字段判等，同值零动作），子树
  `@token` 按新主题重解析，节点不重建（输入内容/滚动/焦点保留）
- 容器 `@token`：任意组件的 background / borderColor / borderRadius 均可
  引用主题（View/Flex 等不覆写主题解析的容器此前不生效）；
  `"@borderRadius"` 短别名等价 `"@shape.borderRadius"`
- 文档站亮/暗主题切换：顶栏「暗色/亮色」按钮，根 ThemeProvider + 站点
  双主题（ui/app_theme.js），壳与文稿层颜色 token 化；演示卡为默认主题
  亮色样张（两态下组件演示外观一致）
### 修复
- ThemeProvider 子树每轮 reconcile 整棵重建（type() 未覆写返 View，判型
  恒不中——子树内输入/滚动/焦点等运行态随任意 State 变更丢失）：覆写返
  ThemeProvider 本型，判型命中原位复用
- reconcile 复用节点 `@token` 色回落默认（props 重置把 token 字段打回
  默认值、复用节点不重解析）：复用节点按自身 token 表重放解析
- `ThemeProvider({ theme }, [a, b])` 数组形态子元素全丢（数组被整体塞作
  单个子元素，解析期静默跳过）：工厂按 Root 同款展开数组实参
- ThemeProvider 多子节点 / 带 margin 子节点帧高不足（测量只取首个子节点
  尺寸，与纵向流布局不同口径）：测量沿用 View
- 主题文档 token 默认值与实现不符（亮/暗色值、圆角默认 0→6）、示例
  ThemeProvider 用法错误：按实现对齐并补运行时切换一节

# 0.0.0 — 2026-11-06
### 新增
- 可聚焦组件（Input/TextArea/TextView）焦点通报载荷化：onFocus/onBlur
  收 `e={mode: "text"|"number"}`（取自组件 publishedTraits()——焦点会话
  快照同源；无特征可聚焦件回退 "text"，TextView 等只读控件不误报 number）
- Enter 提交通报 onEnter（Input/TextArea）：`e={value}` 引擎处理后值——
  数字模式=min/max/step 校验后值、TextArea=换行插入后全文；仅回车触发
  （隐式失焦永不发），次序 onChange→onEnter→onBlur；多行 TextArea
  回车=换行语义不失焦，故止于 onEnter
- 虚拟键盘键表能力：text/symbol 布局首行新增降高工具行（~0.6×keyHeight，
  ←/→/↑/↓/Home/End/Del 七功能键；number 布局不设）；number 布局底行
  改 7 键 `abc #+= - . 0 ⌫ Enter`（abc/#+= 为布局切换键，补负号与
  Enter 提交键，Enter 加宽 1.25）；onKey
  载荷补 `modifiers`（bit0=Ctrl 0x1 / bit1=Shift 0x2，与 RawEvent 同
  口径）；`panelPadding` 属性开放解析（数值/数组/对象多形态）
- 虚拟键盘位置三件套（键位锚定批）：`dock`（"bottom"默认 / "floating"）
  + `widthRatio`（面板宽÷视口宽，两模式同口径）+ `offsetBottom`
  （bottom 离底缘上抬）+ `x`/`y`（floating 绝对锚定视口坐标系左上角）；
  五项全量 setProp/getProp 实时改，bottom 随 resize 重排、floating 保持
  坐标——位置由 JS 参数化全权（控制显式）
### 变更
- Input 回车统一提交语义：回车后经本树 FocusManager 统一失焦路由
  （此前组件内部 blur() 只置自身布尔——FocusManager 端残留聚焦，键盘
  会话快照不落空、OSK 失焦收起不触发、JS onBlur 也缺发）
- 虚拟键盘按键链路改 down 驱动：PointerDown 即注入并亮按下态（视觉
  反馈早一步），长按 350ms 后每 60ms 重复注入（Backspace/Del/光标键/
  数字可连发，shift/布局切换不连发）；Tap 只吞点不发键（防双发），
  命中间隙照旧穿透 base。按下态背景为 keyActiveBackground 深化 15%
  的派生色（不增 props 色位）
### 修复
- 数字模式 Input 回车提交失效（回车被数字白名单静默吞掉——min/max/step
  的"回车即校验"从未生效，只剩失焦路径）：提交分支先于白名单放行
  '\n'，与文档"提交时（回车或失焦）校验"承诺对齐
- win32 拆卸序 UAF（0xC000041D 抽发，smoke 批量运行约半数 demo 中途
  即崩）：demo 持窗跨 Application 析构，DestroyWindow 焦点 shift 同步
  回调 WndProc WM_ACTIVATE，窗口事件回调仍挂着 → 打悬空的
  rtPtr/Application（QuickJSRuntime 已随最后一个 ctx 释放，resetWatchdog
  写已释放块）。~Application 先摘窗口回调再清运行时 + win32 侧
  WM_CLOSE/WM_ACTIVATE 两个裸调点补判空（与其余调用点同口径）
- 虚拟键盘 `123` 键切出的不是数字键盘而是符号键盘（旧键表历史口径——
  当时 symbol 是唯一"数字/符号"页，但其键表无数字键）：`123` 改切
  number 布局；三布局回通经底行 abc/#+= 布局切换键达成（键面见上
  "键表能力"条），任一页均可键面直回其余两页，不依赖 setProp
- keyboard demo 三布局/宽度/上抬按钮"点击无效"（按钮只改参数不置
  visible，键盘隐着无视觉反馈——floating/bottom/显示键盘三钮带
  visible=true 故有效，与其余钮全无反馈恰好框出失效名单）：参数钮
  统一补 `visible="true"`，隐着也一键生效

# 0.0.0 — 2026-11-03
### 新增
- 虚拟键盘（OSK）会话中介基建：新增输入会话契约件 kwik.core.
  input_session（TextInputSession 每树一份，发布焦点编辑器特征快照）+
  EventTarget::publishedTraits() 虚契约——Input/TextArea 已覆写，新增
  编辑组件覆写该钩子即自动获得软键盘支持，键盘侧零改动；树服务槽
  扩容（kSvcInputSession / kSvcEventRouter 两槽）
### 变更
- 虚拟键盘失焦自动收与按键注入链路迁移：键盘 activate 期间订阅本树
  输入会话、deactivate 退订（失焦自动收由订阅回调承载——焦点离开
  文本控件快照落空即收起，转到另一文本控件保持）；按键注入改经树服务
  槽直取本树事件路由，与物理键盘同一链路。对外行为零变化（demo 一行
  未改，smoke 41/41 双模式通过）
### 修复
- 虚拟键盘多实例/多窗口缺陷：旧进程级全局焦点钩子仅首个构造实例
  订阅生效、其析构后存活实例永久失去失焦自动收起；旧全局注入器在
  多窗口下恒注入首树。现焦点钩子实例化（每树各一）、注入各回各家，
  多实例并存与多窗口下键盘行为各自正确

# 0.0.0 — 2026-11-03
### 新增
- 焦点体系三子项（Tab 遍历 / focus()/blur() 导出 / X9 失活感知）：
  ① Tab 遍历——EventTarget 增 collectFocusables 焦序契约（默认仅自查；
     View 覆写顺 z 序先序递归子级、drawnElsewhere_ 借根子树跳过，弹层
     内容不属页面焦序；遍历知识归属元素层，event 层不反向依赖 element）。
     router 于聚焦预设之前拦 KeyAction{Tab} → FocusManager::cycleFocus
     焦序一步循环：Tab 前移 / Shift+Tab（位 1）后移，头尾环绕，无焦点
     与焦点出域同口径前移取首、后移取末；遍历键由焦点管理消磁，不落
     任何组件。② focus(id)/blur(id?) 命令面全局导出——经
     FocusManager::current()（最后构造者锚，多树口径对齐原始注入器）
     统一通路 applyFocus/applyBlur：直派 FocusGained/FocusLost（基类
     引用跨 protected 覆写）使 onFocus/onBlur 槽与键盘路由同源生效，
     状态源 focused_ 同步后 KeyAction 路由门不失焦；定点失焦仅该 id
     正持有焦点才收。③ X9 失活感知——win32 WndProc 增 WM_ACTIVATE
     （WA_INACTIVE → RawEvent WindowFocusOut / 其余 WindowFocusIn），
     router Device::Window 案失活时经 findEscapeConsumer() 自顶层下探
     ESC 消费者，命中才合成 KeyAction{ESC}（复用 Dropdown 开合态 /
     DateTimePicker 日历等既有消费者管线，随失活自动收起；未注册者
     零扰动静默），WindowFocusIn 预留零动作。core_tests 焦点三路锁
     （直派语义成对+槽位+幂等 / Tab 全链含双向环绕·出域·不落组件 /
     失活合成与消费即关）；demo input 六卡编程聚焦 + docsite input 页
     第五节镜像（onFocus/onBlur 属性行 + C5 命令面卡）；docs input.md
     增「焦点面」一节

# 0.0.0 — 2026-11-02
### 新增
- Expansion 头行悬停高亮：ExpansionProps 增 hoverBackground
  （默认透明=关，配了非透明即开；存量手风琴零影响）——onEvent 加
  HoverMove 进/出带状态转换（复用带内判定滚动补偿口径），悬停态亮头
  行带底色并合成 onHoverEnter/onHoverLeave 通报（HoverEnter/Leave 只
  presetTarget 直投最深命中不可达，容器以 Move 转换模拟；带内按下/
  Tap 顺带清态成对发 leave，防指针不经 Move 逸出的残高亮）。demo ⑤
  悬停高亮卡 + docsite 五景镜像，docs 属性表与交互语义同步
- TreeMenu 事件面补齐：通用槽位 onTreeExpand（单节点开合
  翻转后通报，受控应用/换树不回发）+ onTreeSelect（单行点击，勾选框
  热区不发走 onChange 族），TreeArgs{key,expanded} key 缺省回退 title；
  受控 expanded（"a:1,b:0" 逐键覆盖）/checked（CSV 整集合覆盖）键存在
  即受控（Expansion open 同族口径，缺省键=内部自持存量零影响），
  lastParsed 门防同值重喂回灌 + 异构换树强制重应用，构造统一走
  applyTreeMenuProps 使受控键首装即应用；重喂语义改同构保留——同位
  同标识树保留运行时展开/勾选态与行对象身份（行按节点指针复用，
  title/icon 就地同步），异构才整树重建；PropBus 增 expanded 全量 map
  读出与逐键覆盖对偶。demo 三景（级联/通报流/受控镜像）+ docsite 三节
  镜像，docs 手稿补受控/事件面/PropBus 对偶/种子语义四段
### 修复
- SpinBox 数字约束三 clamp 口径余项：commitNumber step 对齐
  后二次 clamp（min=0/max=10/step=7 时 10 对齐 14 越界须回收）；
  min/max/step 运行时变更推送内部 Input 并按新约束重夹（lastParsed 门
  防每帧重推）
- DateTimePicker 日历几何共源修复：绘制 datetime 分支与
  hitCalendarCell 固定 kPad 起算不同源——提取 calOrigin() 共用日历原点
  （滚轮超高时点击 systematic 上偏消除）；todayYMD std::localtime 判空
  （UI 单线程口径注释）；open 态 valueFresh 时 pending 重同步（滚轮
  偏移重置 + 面板重布算，CalendarView::open 布算段抽 relayoutPanel()
  复用），修确认键提交旧 pending
- Text 纵向截断：View onMeasure 下发子约束前按自身显式尺寸
  收敛（父显式宽时 childConstraints.maxWidth = min(约束上限, 自身有效
  宽)，显式高同理；padding 口径按 resolveEffectiveSize 现场语义钉死），
  测/绘两套排版宽归一（测量排版 vs 绘制重排不一致随之消除）；无显式
  父不误伤自适应、上游更紧取收紧值
- Expansion 折叠态头行悬停残高亮：指针不经子树逸出（折叠出带/切窗）
  时 HoverLeave 只 presetTarget 直投最深命中、不由容器可收，HoverMove
  转换链断供——event.cpp 给未消费的 HoverLeave 加后代链 relay
  （EventTarget 新虚 catchesDescendantHoverLeave，默认 false 零波及，
  Expansion opt-in 还原进/出合成的成对 leave 语义）
- Expansion 头行悬停带内移动闪烁：带内子级↔间隙目标切换本也产生未
  消费 HoverLeave，relay 原样清态即与同批 HoverMove 重进翻成 enter/
  leave 震荡——relay 收口按 leave 载荷坐标判逸出：坐标仍在组件 frame
  内不清（入 body 由下批 HoverMove 的 inBand 转换接管），真出 frame
  才清并成对发 leave

# 0.0.0 — 2026-11-01
### 新增
- 虚拟化 Table + 滚动物理（F6 虚拟化表格止血 + F4 惯性/回弹首块）：
  ① Table 无滚动时代终结——测量改视口语义（显式 height 优先，否则
  min(固有高, 约束高)：小数据 shrink-wrap 保持旧观感、超一屏转滚动视口），
  表头冻结，主体 clip + translate 只画可视行窗口（固定 rowHeight O(1) 定位
  + 上下 overscan），任意滚动位置绘制/命中/取值开销恒为 O(可视行)，十万行
  首帧与五行同级；滚轮/拖拽平移（Pan 手势冒泡接管，自带拖拽子级消费即止）/
  可拖拽滚动条三路滚动；行点击映射随滚动偏移补偿；新增 scrollY 读写通路
  与 showScrollbar 开关、scrollToIndex 行定位。② 新增 ScrollPhysics 滚动物理
  驱动器（ScrollView/Table 共用）：惯性 fling（指数摩擦解析积分，帧率无关）
  + 越界回弹（临界阻尼弹簧）+ 拖拽期橡皮筋阻尼，CoreTimer 16ms 绘制外驱动、
  收敛即停表无残留满帧重绘；ScrollView 同批接入拖拽平移 + fling + 回弹
  （滚轮/命令式滚动随时打断动画）。行为锁：ScrollPhysics 五例（衰减收敛/
  冲界回弹/spring 收敛/橡皮筋单调有界/低阈值不启动）+ Table 视口测量与
  滚动后命中映射重锁（窗口内部分可见行真实绘制故可点——旧整行口径废弃）
- JS 层拖拽手势事件 onPanBegin/onPanMove/onPanEnd（任务 #59 W2 pan 子项）：
- JS 层拖拽手势事件 onPanBegin/onPanMove/onPanEnd（任务 #59 W2 pan 子项）：
  PanEnd 此前仅枚举存在、从未生成——GestureRecognizer Up/Cancel 双路补生成
  点，组件不再只靠 PointerUp/PointerCancel 兜底收尾；DispatchEvent 增
  panDx/panDy 载荷（相对按下点累计位移，PanBegin=0），PointerArgs/JS 事件
  对象同载 dx/dy；Pan 族事件未被目标消费时沿祖先链上溯（容器声明 onPan
  即可接住子级上发起的拖动；Slider/滚动条/文本拖选等自带拖拽组件消费即止，
  抑制祖先语义不变）；ViewEventHandlers 增三槽位并经 attachJsHandlers 暴露，
  组件既有 PanEnd 兜底分支激活逐一核对幂等

# 0.0.0 — 2026-10-31
### 修复
- G2D/G3D 内容越界盖顶栏（docsite 高级组页滚动后）：三处同根——① G2D
  onDraw 无画布矩形裁剪，clearRectArea 的 SrcCopy 清屏直接打共享主画布，
  元素滚出视口时挖空块清进顶栏等永不重画的区域（黑块常驻）；② mesh
  渲染 scissor 恒全屏，3D 内容不受滚动视口/伤害带裁剪；③ mesh 收尾硬编码
  还原全屏 scissor，紧随其后的清屏/2D 绘制逃逸裁剪栈。修复：G2D 补元素
  矩形 clip；ClipManager 增 effectiveBounds/intersectCurrent/toScissor
  收口助手，mesh scissor = viewport ∩ 当前可画域（空交集空剪不画），mesh
  后经 reapplyState 恢复回放流裁剪态与全屏视口（原仅 scissor+模板——首帧
  mesh 后 viewport 残留元素矩形，其后 2D 内容全被挤进小 NDC 区消失）；
  SrcCopy 清屏路径同样求交 + 空交跳过（兼修负坐标 VkClearRect 越界）
- TreeMenu 缺省节点画出 "undefined" 字样：parseTreeNode 对 key/title/icon
  直接 toString()，JS 缺省值 undefined 转出字面量 "undefined" 串，绕过
  绘制侧 !icon.empty() 门——未写 icon 的节点每行渲染出 "undefined"
  （docsite treemenu 页全中）。缺省（undefined/null）归空串；演示面板
  高度抬至全展开内容高（284），消除 42px 微溢出下内滚与页面滚动链的
  打架体感
- Button 松开后悬停反馈消失：PointerUp 无条件回 Idle，指针仍在按钮上时
  悬停色被吞（点击后颜色突变、移出再进才恢复）。改为补滚动补偿命中判定，
  仍在按钮上回 Hovered、移出才 Idle
- Spinner 页显示控制无效 + Switch 页翻转卡死（getProp 类型化返回残留）：
  bool 属性 getProp 早已返回原生布尔，docsite spinner 页/switch 页与
  test/ui spinner demo 仍与 "true" 字符串比较——恒不等使翻转永写 true
  （spinner 永不隐藏、switch 只能开不能关）。改与 true 比较/直接取反，
  hint4·代码卡·switch.md 手稿同步更正返回形态说明
- Switch checked 被 reconcile 打回（同 Tabs/Layer/ProgressBar 族）：
  applySwitchProps 裸覆盖无受控回写门，非受控开关翻转后任何 State 写触发
  整树 rebuild 即弹回字面量（docsite switch 页 §4 翻转后点「读取」复现）。
  补 lastParsedChecked_ 基准门控，未声明新 checked 保留命令式运行值
- ProgressBar value 被 reconcile 打回（同 Tabs selectedIndex 族）：命令式
  setProp 写 value 后任何 State 写触发整树 rebuild，applyProgressBarProps
  裸覆盖把字面量写回（docsite progressbar 页 §5/§6 按钮全无效）。补
  lastParsedValue_ 基准门控，未声明新 value 保留 setProp 运行值
- ChartSeries.visible 名义属性三方不一致：结构声明有、绘制全链按其过滤
  （pie/bar/line/图例），但 parseChartProps 漏读——JS 传 visible 无效。
  补 series 内 visible 读取（带缺省保护：未写时维持结构默认 true）
- Tabs 标签点击命中缺滚动补偿（同 Slider/SpinBox 箭头命中与 Expansion 头行
  带同族漏网）：Tap 的 global 是滚动视口域、frame 是未滚动域，ScrollView
  内滚动后命中判定整体偏差一个滚差——长页滚动后点击标签无响应（近首屏不
  滚动时无症状掩盖，docsite Tabs 页 §2 才暴露）。修复：onEvent Tap 换算补
  scrollCompensationOf（x/y 同补，嵌套滚动容器上溯累加）
- Tabs 命令式 selectedIndex 被 reconcile 打回：applyTabsProps 无受控回写门，
  rebuild 重喂 props 未声明 selectedIndex 时按解析默认 0 强制接管——点击
  切换 / onChange 回显写 State 触发 rebuild 即弹回首标签，getProp/setProp
  命令式通路失效（与 Slider/Dropdown/SpinBox/StackIndex 同族缺陷）。修复：
  对齐同款门——lastParsedIndex_ 基准，解析值与上轮相同（未声明新值）时
  保留点击/setProp 运行值；声明式实际变更才 measure+layout 接管且不发
  onChange
- Flex justifyContent 三种 space 分布加宽量只落到首个间隔：加宽量折进
  betweenGap 后于首个间隔复位，spaceBetween/spaceAround/spaceEvenly 下
  仅 1→2 间隔变宽、后续子项挤在一起且末项不贴 end（spaceEvenly 加宽量
  还写成 2s，去复位后会整行溢出内容区）。修复：加宽量改为整行常量
  extraGap 对每个间隔生效，spaceEvenly 行内间隔 2s→s；Start/Center/End
  路径零变化。补行为锁单测（四模式三子项逐位置断言）
- SpinBox 三缺陷：① 箭头/hover 命中换算缺滚动补偿（ScrollView 内滚动后
  上下半区判定错，同 Slider 漏网）；② applySpinBoxProps 无 value 门控
  ——非受控步进/输入在 onChange 写 State 触发 rebuild 后恒被打回 0，
  且 "12." 中间态被格式化值顶掉；对齐 Slider 门控（lastParsedValue_），
  未声明新值时保留运行值且不回写字段；③ syncFieldText 不标脏内部
  Input——保留式清单下父 markDirty 只重编自身图元、干净子级清单被保留，
  值文本不刷新（点箭头"不动"，滚动触发烘焙容器整体重编才显示），
  setValue 后显式 field_->markDirty()
- DateTimePicker 两缺陷：① panelRect 定位错域（同 Dropdown.menuRect 修前
  症状）——层 frame 为窗口域而 panelRect 基于未滚动 frame，滚动后弹出
  偏移/视口 clamp 钉底，翻转判定 aboveY 同用未滚动域；触发区折算窗口域
  （frame − comp）+ 翻转同域化；② applyDateTimePickerProps 无 value 门控
  ——未声明 value 的选择器确认后 onChange 写 State 触发 rebuild 被
  parseValue() 清回未选（确认完弹回占位符）；同款门控保留已提交选中与
  视图月份，实现自 cppm 下放 datepicker.cpp
- Dropdown 菜单浮层滚动容器内定位错域：menuRect 基于未滚动 frame 而层
  frame 为窗口域——ScrollView 内滚动后菜单弹出位置偏移滚动量、被视口
  底边 clamp 钉在屏幕底缘；下方翻转判定 aboveY=frame.y−mh 同用未滚动
  域，深滚时菜单被放到视口外（弹不出）。修复：触发区先折算窗口域
  （window = frame − comp，方向与 Input/Slider 事件映射的 +comp 相反），
  翻转判定同域化（aboveY 取窗口域触发区上缘）
- Dropdown 初始 value 不生效 + reconcile 选中态被打回：解析与构造均无
  value→selectedIndex 匹配（初始恒显示占位符），applyDropdownProps 整体
  覆盖使未声明选中态的组件在 onChange 写 State 触发 rebuild 后恒被打回
  -1（选完弹回占位符）。修复：构造与 reconcile 时 value 非空且未显式
  声明索引则按 items 匹配选中；选中态门控对齐 Slider（lastParsedValue_/
  lastParsedIndex_ 比对基准，均未声明新选中时保留运行选中）；实现集中
  下放 dropdown.cpp（cppm 只留声明）
- 滚轮分发忽略目标消费 → 浮层双滚脱离锚点：Scroll 阶段 fireOnTarget
  返回值被无视后无条件走祖先 applyScroll 链——下拉菜单/日期时间滚轮
  滚轮时浮层条目滚动的同时页面也滚，浮层与锚点脱离（子项多时双滚并
  发更明显）。修复：目标 onEvent 消费即止；View::onEvent 滚轮无槽位
  恒 false，普通组件/ScrollView/LazyList 链路零变化
- StackIndex 命令式 index 被 reconcile 打回：applyStackIndexProps 整体盲赋
  无门控——setProp 切换面板后 onChange/getProp 回显写 State 触发 rebuild，
  声明式字面量（index:0）随即覆盖运行值，面板瞬间弹回（docsite stackindex
  "命令式读写与 onChange" 演示点击无切换，car 设置页同构隐患）。修复：
  对齐 Dropdown index 门控（lastParsedIndex_ 比对基准，初值取构造值同
  Slider.lastParsedValue_），未声明新 index 保留命令式运行值；声明式
  index 实际变更时 measure 新面板 + 立即 layout 并接管（不发 onChange），
  实现自 cppm 下放 stack_index.cpp
- Layer 锚定浮层两缺陷：① 激活的浮层 onMeasure 返回 base 全屏尺寸——中树
  Layer（docsite 示例卡内 tooltip/toast）激活即以全窗尺寸参与父链排版，
  后续兄弟内容被顶出可视区（悬停瞬间界面空白，移出复位）；中树足迹恒
  {0,0}，全屏 frame 由 activate() 离树配置 + onLayout 父链重排再投影维持，
  绘制/合成照走 LayerStack；② 锚定定位缺滚动补偿与视口钳制——锚点在
  ScrollView 内时按未滚动 frame 摆层（滚多少偏多少，Slider/Dropdown
  定位错域一族），out-top 撞窗口顶大半浮出窗外不可见；calcAnchorRect
  反向补 scrollCompensationOf（屏幕 = 未滚动 − comp，同 View::onEvent
  口径）+ contentBounds 钳回 base 视口内
- Layer 激活态与整树 rebuild 同撞即段错误：reconcileChildren 匹配旧节点
  先 std::move 出 children（原地留 null），随后 reconcileNode 的组件属性
  同步（applyLayerProps 字面量 active 变化 → activate/deactivate →
  base->markAllDirty）同步回走整树，撞 moved-from null 子项 →
  View::markAllDirty(this=null) 崩溃（docsite "激活+State 写" 组合必现，
  X1 探针稳定复现）；View::markAllDirty / markAllMeasureDirty 全树走查
  跳过 reconcile 窗口内的移出空槽（move-out≠析构，整树语义仍成立）
- LayerView active 被声明式字面量打回：applyLayerProps 整体盲赋无门控，
  setProp 激活后任何无关 State 写触发 rebuild，字面量 active:false 随即
  接管关闭浮层（自动关闭通知随整树重渲染闪失/提早消失）。修复：对齐
  StackIndex/Slider/Dropdown/SpinBox 受控回写门（lastParsedActive_ 比对
  基准，显式构造时取构造值初始化），未声明新 active 保留命令式运行值且
  不做状态迁移；声明式实际变更才走 activate/deactivate。
  浮层的视觉摘除链（draw 关闭态 publishEmptyList + 延迟注销）此番
  下位机复刻 demo3 嵌套 setTimeout 计时关闭全链验证通过
- parseColor rgba alpha 分数全透明：nextNum() int + std::stoi 截断——
  std::stoi("0.9") 止于 '.' 读出 0，任何分数 alpha 被清 0：docsite
  tooltip 底色 rgba(60,60,67,0.9) 全透明白字刺眼，模态遮罩
  rgba(0,0,0,0.4) 遮罩同等失效；0-255 整数 alpha（rgba(0,0,0,128)）
  另有 *255 溢出回卷。修复：alpha 走 std::stof + 双值域兼容（>1 按整
  值域 /255 归一，[0,1] 分数直乘），r/g/b 维持整数语义，空标记返回
  0 防 stof 抛出（缺参 rgba 不再异常），四舍五入写回

### 新增
- docsite 组件导航分类调整——进度条 / 进度环 / 加载指示自立"进度与加载
  （progress）"分类（名即内容物），高级（adv）保留并定位为深度组件：
  TextView 归入，G2D（2D 绘制，内置件）/ G3D（3D 场景，扩展件）/ Video
  （扩展件）新增导航条目（尚无实况页，经占位页展示手稿路径；G2D 新建
  手稿，G3D/Video 对接 extensions/ 既有手稿）。NAV / 页面 meta.group /
  手稿 frontmatter 三源对齐（顺带修正 stackindex、keyboard、layer 与
  进度条/环/加载三件手稿的陈旧 group 标签）
- docsite 进度与加载三页完善重写（示例与示例代码统一，结构镜像 test/ui
  同名验证 demo）：ProgressBar 页六节（基础三档静态值 / 自定义颜色高度 /
  自定义量程 150/200 / ref 双向绑定按钮组 / getProp·setProp 直写组件属性
  （自含青条演示，读写目标收进本节）/ 两数据面对照（蓝条 State 绑定面 +
  紫条属性面一钮直写、读出行并排两侧当前值）——demo 的 console 输出面换
  State 读出行）；ProgressRing 页两节（ref 动态环：makeBtn 控制行 + 中央数值
  children
  组合；几何造型对照 270°/180°/roundCap:false 平头）；Spinner 页四节
  （默认 32px / 四色并排 / 四档尺寸 / setProp visible 显示控制）。
  三页 props 表按 props.cppm / element C++ 实况校正——ProgressBar 虚构
  onChange 行删除（只读组件无 change 回调），Spinner trackColor 撤出
  属性表（解析保留、绘制未消费，尾迹由主色低透明生成——待 C++ 决断
  消费或删）；progressbar/progressring/spinner 三手稿同步重写（写值
  两路 / 渐变沿已填弧段 / 尾迹来源与 visible 通用属性），虚构 onChange
  从手稿专有属性一并摘除
- docsite Gauge 仪表盘页（新增导航条目 data 组）：两节镜像 test/ui/gauge.js
  动态 demo——①弧式仪表（State+ref 绑定驱动指示弧与中央 children 组合文本、
  阈值分段绿/橙/红、180° 半圆与量程 8GB 变体、宽带 trackRatio/innerRatio）
  ②指针模式（pointer:true，triangle/torpedo/counterweight/blade 四造型并排、
  一 State 联动四针）。新建手稿 docs/components/gauge.md（值绑定/指针造型/
  四层语义），chart.md 关联补专页链接；test/ui/gauge.js demo 指针行 captions
  同步修正（三处复制残留的 "triangle" 改回各自造型名）
- docsite Chart 页完善为四节（示例与示例代码统一，结构与 test/ui/chart.js
  demo 同构）：饼图（单系列动画展开）、柱状图（多系列分组柱 + categories）、
  折线图（多系列折线 + 数据点）、纯视觉（关网格/标签/图例）；双语标签差异、
  页面层省去 demo 的白底 host 色
- docsite Tabs 页完善为三节（示例与示例代码统一，结构与 test/ui/tabs.js
  demo 同构）：基本用法（等宽标签 + State 联动面板 + selectedIndex 读出）、
  自定义颜色与间距（tabSpacing:8 自然宽度 / activeTabBackground 高亮 /
  三色面板——声明初值 + 点击自持，rebuild 运行值经受控回写门保留）、
  命令式读写（getProp/setProp 按钮组 PropBus 链路，读出经 State 显示）

# 0.0.0 — 2026-10-30
### 修复
- Slider 滚动容器内拖拽失准：onEvent 坐标换算（PointerDown/Move、
  Pan、Tap 四处）直接用 global − frame，而事件 global 为滚动视口域、
  frame 为未滚动域——ScrollView 祖先滚动后偏移非零，值恒被 clamp 到
  min/max（拖不动）；Input/TextArea/Text 已在早前补 scrollCompensationOf，
  Slider 漏网。修复：四处换算统一上溯滚动容器补偏移（scroll=0 恒 0，
  非滚动场景零变化）
- Slider reconcile 无 value 门控：applySliderProps 整体覆盖 sp_，未声明
  value 的滑杆在 onChange 写 State 触发 rebuild 后恒被打回默认 0
  （拖到哪弹回哪）；TextArea 的"新-5 受控回写门"同款问题。修复：
  门控对齐——本次解析值与上一轮解析值相同（rebuild 未声明新 value）时
  保留运行值，运行值与解析值共储 sp_.value 故另记 lastParsedValue_ 作
  比对基准
- Input 文本模式失焦不回写绑定 State：binding_->setString 只存在于
  commitNumber（数字模式），ref 绑定的文本框失焦不写回 → 派生 UI
  （回显 Text 等）永不更新。修复：fireChange 统一置 textDirty_
  （插入/删除/剪/贴全路径），blur 时编辑过才回写（未编辑不触发无谓
  整页重建），setValue（State notify/setProp 外部权威写入）清零标记
- parseShadow blur 软解析回归：spread 重构时 blur 改为 parseNum 失败
  静默跳过，'0 0 abc' 不再抛 → C 回调边界转 JS 异常的行为锁
  （js_tests illegal_input）失效。恢复 stof 严格解析（px 后缀剥离保留）

# 0.0.0 — 2026-10-28
### 修复
- image.slang 圆角在 cover/none 下错位：片段 SDF 用 (fragUV−0.5)×size
  重构坐标，隐含假设 UV 满幅 0..1——cover/none 的 UV 是居中裁剪子窗口
  （如 0.2..0.8），quad 左缘只到 −0.3×size 而非 −0.5×size，圆角切错
  位置；contain/fill 满幅 UV 恰好不受影响（test/ui 页全用 contain，
  一直"正常"掩盖了 bug）。修复：顶点阶段新增 fragQuad（location 4，
  quad 内 0..1 坐标）插值传入，fragCoord=(fragQuad−0.5)×fragSize，
  各 fit 精确且 contain/fill 数值不变（零回归）
- Image 页补齐透明度（p1 × opacity 四级淡出，深色底衬）与圆角裁剪
  （p2 × borderRadius 0/8/24/999 胶囊）两节实况演示 + 代码样例；
  fit 演示换 p1/p2（竖图 cover 裁切 / contain 信箱边距更真实）；
  image.md 手册同步（补 borderRadius、用法要点、docsite 状态）
- hasBackground 让位门过宽：hover/pressed 背景自动派生条件由
  「hoverBackground 透明 && 非显式背景」改为「hoverBackground 透明 &&
  props.background 透明」——动机（幽灵/描边款透明底下 darken 推导出
  透明垃圾色）不变，但显式实心背景（background:'#2563EB'）的按钮此前
  被误伤：悬停无背景反馈（旧版 darken 0.85 行为丢失）。docsite 全部
  显式背景均显式配了 hoverBackground 故未暴露，引擎层用户会踩到
- Button hoverShadow/pressedShadow 半生效（hover glow 被回放 scissor 裁成
  内圈小晕 + 全量重绘帧外环像素在离开态后留残影）：View::effectBounds
  只读 props.shadow（闲置态），而伤害带只来自重编节点的 effectBounds
  （markDirty 冒泡只置祖先 subtreeDirty_ 不重编），Button 页 hover
  '0 0 16' glow 外延 25px vs 闲置 '0 2 6' 的 10px——外圈 15px 环落在
  伤害带外，render_thread 的物理带 scissor 把它裁掉不画。修复：
  View::effectBounds 提为 protected virtual，Button 覆写把 hover/pressed
  阴影（同 1.5·blur+max(spread,0)+1 外延公式）并入三态并集——小带变
  保守带，按钮尺寸小代价可忽略
- 阴影参数文档清晰化：View 页④小节标题下新增参数说明段（note，section 扩
  可选第 6 参）——五参数逐个讲清方向约定（offset 正右/下、blur 0=硬边柔带
  ≈1.5×、spread 正扩负缩、color #RRGGBBAA 末两位 alpha）与两条配方口诀
  （单边=offsetY 拉开+负 spread 收三边、四边 glow=offset 0+大 blur）；
  示例代码卡头注释同步逐参数标注；属性表 shadow 行精简并指向小节说明；
  view.md 手册 Shadow 块改参数表 + 常用配方 + 单边要点
  （offsetY>|spread|、|spread|≈blur 量级、圆角随负 spread 收缩钳 0）
- 阴影新增 CSS 兼容 spread 第 4 数值（"offsetX offsetY blur [spread] color"，
  可选、向后兼容）：SDF 平行偏移 d -= spread 实现轮廓扩张/收缩（圆角随同
  增减，与 CSS 语义一致），经 gradientVec.y 透传 shader；扩边与
  effectBounds 外延同步 max(spread,0) 项。docsite View 页④新增两示例：
  单边阴影 '0 14 6 -7 #33415599'（负 spread 三边收缩进本体、offsetY>|spread|
  只露底边）与四边 glow '0 0 28 #7C3AED66'（offset 0 + 大 blur 均匀外发光）；
  演示壳 pad 侧46/底62 按新外延公式（1.5·blur+max(spread,0)+1）重算，
  属性表与 view.md 手册同步 spread 语法；parseShadow 行为锁补 spread
  解析（负值/px 后缀/颜色顺延/旧三值形态回归）
- 阴影三残留根因终收（高斯衰减未钳内部距离 / color.a 双乘 / 层叠伪影）：
  ① rect.slang 衰减场 exp(−d²/2σ²) 的 d 在剪影内部为负，d² 照样衰减
  → 阴影内部向中心趋于全透明（空心环）：带偏移的软阴影读作「悬浮在
  偏移轮廓下方的重影光晕」而非贴本体的影子，blur=0 硬阴影只剩发丝
  轮廓近乎不可见；② drawShadow 的 fillA 与 opacity 各乘一次 color.a
  （a²），叠加层系数 {0.20,0.14,0.08,0.03} 封顶（为旧解析扩张方案
  所调）→ #2563EB88（a≈0.53）边缘有效峰值仅 ~0.12，CSS 语义应 0.53；
  ③ 四层不同 σ 的高斯 SrcOver 叠加不是高斯（带台阶 + 4 倍 overdraw）。
  修复：单层高斯 σ=blur/2（CSS 规范 blur=2σ），衰减改
  exp(−max(d,0)²/2σ²)（内部恒 1），color.a 只由 fillA 承载、opacity
  只留 globalAlpha（clip 透明度栈）；quad 扩边 blur→1.5·blur+1（3σ，
  d=2σ 处高斯尾仍剩 13.5%，旧 pad=blur 单层下会留 quad 边界截断）；
  View::effectBounds 伤害外延同步 1.5·blur+1（伤害域小于绘制 quad
  时增量重绘会剪掉阴影边缘留残迹）。硬阴影退化为 aa 级硬边，
  overdraw 4→1
- 阴影示例「矩形脚」终收（view 页④底部直角竖直残留）：rect.slang 阶差
  修掉后仍余竖直亮边——根因在演示层：demoCard（borderRadius 8）命中
  View 圆角容器语义（view.cpp drawSelfContent：radius>0 即对子树启用
  内容区裁剪），子卡 glow 越出自身 frame 的部分被沿 frame 直边推平；
  真机探针双程实证切口钉死在卡 frame 底缘、与 demoCard padding 大小
  无关（16→48 切口纹丝不动），demoCard radius 0 则切口完全消失；隔离
  场景（无 radius 容器）glow 底部最深、两侧对称，与 CSS 观感一致——
  「两侧偏重/顶部不明显」是底部被裁空后的视错觉 + offsetY 下移的正常
  表现（顶外延 = blur−offsetY）。修复：阴影演示壳不触发圆角裁剪
  （radius 0）+ 留白 ≥ 外延（底 48 / 侧 32 ≥ blur30+offset14），glow
  全程留在白卡内、零切口直达代码块边界；demoCard/section 扩 opts
  （radius/padding 覆写，供后续特效演示复用）

# 0.0.0 — 2026-10-27
### 修复
- 指针事件载荷双载补 e.gx/e.gy（窗口/滚动视口域坐标，DOM clientX /
  Flutter globalPosition 同款）：x/y 保持组件内相对坐标主载（Qt pos /
  DOM offsetX / Android getX 口径——组件不感知摆位的稳定不变量），gx/gy
  供窗口级定位直接取用；PointerArgs 扩字段 + 全部指针回调（onClick/
  onLongPress/onHover*/onContextMenu）与 Input/TextArea 直投载荷透传，
  HoverEnter/Leave 事件补真实点位（原先 global 恒 0）
- 阴影「矩形脚」（view 页 blur 20/30 示例底边两角伸出矩形残根）：多
  层阴影每层 SDF 轮廓 radius 附加 blur_i·0.5 的解析扩张（cr→cr+blur/2
  逐层递增），四层圆角弧阶差在底边两角叠成同心阶梯带——大 blur 示例
  轮廓差最大（10→25px 四档），阶梯读作矩形脚。修复：全层共享原矩形
  圆角轮廓（radius 钳制 shadowHalf，胶囊 stadium 不破形），每层衰减
  由分段 smoothstep（0→blur 线性带边缘陡直）改高斯式距离场
  exp(−d²/2σ²)（σ=blur/2 按层递增值，层间和连续、角落零台阶，
  过渡带 ≈ blur；blur=0 退化为 aa 级软边硬阴影）
- 不换行文本拖选高亮恒空：`layoutNoWrap`（src/render/text/text_layout.cpp）
  行记录不填 clusterStart/clusterEnd（默认 0/0），而 selectionRects 按
  「行覆盖区间 [clusterStart,clusterEnd) 与选区字节区间求交」逐行成形，
  s<e 恒假 → 交集恒空 → 高亮条 0 条（Selectable 全链生效，唯视觉无反
  馈）。修复：对齐 layoutWordWrap 范式，从行首/行末字形补填
  cluster±numBytes（uint32 域，空行守卫）；文档流单行文本（docsite Text
  页 props 示例等）拖选高亮即时成形
- 多行文本滚动后拖选/跨行失效：事件 globalX/Y 是滚动视口域，组件
  frame/排版行带是未滚动域——ScrollView::hitTest 内部 `eff=点+scroll` 补
  偿只管目标命中，字节映射端拿滚动域坐标减未滚动域几何 → 越界 localY
  被行扫描钳回首行（docsite Text 页 s4 段落滚动后拖选死锁 L0）。修复：
  EventTarget::scrollCompensation() 虚接口（默认 {0,0}，scroll=0 行为零
  变化）+ scrollCompensationOf 上溯累加 helper（modules/event/event.cppm）；
  ScrollView/LazyList/ListLayout 覆写返回各自 scrollOffset；Text::hitOffset、
  TextArea/Input::tapCursorByte 映射入口统一补偿（嵌套滚动容器逐层累加）
- 视图回调点击坐标滚动后严重偏差（docsite Button 页「取坐标」按钮实测
  e.y=-1627）：事件 global 是滚动视口域、组件 frame 是未滚动域，
  View::onEvent 裸 `global - frame` 少补偿——字节映射端（Text/Input/
  TextArea）已有 scrollCompensationOf 上溯累加，一般视图回调漏同款补偿。
  修复：View::onEvent 指针事件局部坐标统一补 scrollCompensationOf（所有
  onClick/onLongPress/onHover*/onContextMenu 载荷受益）；Input/TextArea
  Tap 直投 onClick 载荷对齐同口径（was raw global）；Expansion 头行带内
  判定补同款滚差（滚动父容器内手风琴开合偏差）；复现锁
  test_tap_payload_scroll_compensated（滚轮→Tap→hitTest 全链载荷 +
  无滚动直投补偿恒零双景）

# 0.0.0 — 2026-10-25
### 修复
- 帧门蒙蔽（滚动容器内输入冻结）：markDirty 冒泡带「碰到已脏祖先即停」
  早退——祖先残留 subtreeDirty_ 而本帧未将其重编码（烘焙容器剔除/未画
  到）时，后续所有 markDirty 的冒泡在中途被吞、根不知情，
  hasDirtySubtree 帧门永久关闭：滚动容器内输入框键入与光标闪烁全部冻
  结，直到下一次全量重建（State 写/resize）才复活（docsite PropBus 页
  「首键输入不实时、点任意 State 写按钮后永久实时」三轮稳定复现）；
  冒泡改为始终走根，代价收敛为多写几个祖先字段
- 滚动容器内增量重绘内容消失：子树清单 bounds 停留内容坐标，与回放
  剔除的屏幕域伤害带错位，hover 等小伤害帧把视口内子树整棵误剔；清单
  bounds 换算屏幕逻辑域（伤害报告保持原值保守域，兼容叶子指令无带
  裁剪的回放覆盖）
- ScrollView 静默 clamp：resize 缩短内容后 clampScroll 砍掉滚动偏移但不
  标脏，滚动子树快照停留旧偏移位置——后续小伤害帧重放陈旧清单，内容
  按旧偏移溢出视口覆盖顶栏元素（缩放后 hover 顶栏按钮被内容区覆盖）；
  clamp 实际收紧时对齐 setScroll 的 markAllDirty 口径
- Vulkan 裁剪收紧：ClipManager 嵌套 clip 由「替换」改「求交」语义——新
  裁剪只能缩小当前可画区（栈存生效矩形，pop 自然回退父级约束），伤害带
  scissor 进场后不再被子树越界矩形整个顶掉；所有 scissor 生产点对渲染区
  求交收口（float 域防 uint 回卷，AA 边缘保守展开，空交集空剪）。修复
  陈旧在途快照借越界 scissor 把代码卡深色标题条画进顶栏语言按钮区
  （docsite View 页滚到顶 hover 按钮即现深色块/「收起」覆盖）
- View 百分比尺寸挂 View 流式父容器下被内容自适应覆写吞掉；覆写条件
  排除 widthPct/heightPct
- Slider（及一切 Pan 拖拽控件）绑定 State 后拖不动：每次回写 State 都在
  下一帧触发 rebuildTree，而该路径整表 EventRouter::reset() 把
  PointerTracker 与 pan 标志一并清空——按下状态与 pressTarget 在首帧后
  蒸发，后续 Move 的 ps 为 null，既不识别 Pan 也不进 Hover 分支，表现为
  「鼠标拖动只动一下，单击仍正常」（单击每次重新 Down 建条目）；新增
  EventRouter::resetForTreeRebuild() 软复位：只清悬空 hover 缓存、键盘
  半代理寄存器与焦点（由调用方按活性恢复），指针按压状态与 pan 进度跨
  重建保留，悬空 pressTarget 仍由分发期 TargetLiveness 闸门丢弃；
  rebuildTree 改走软复位（HMR/错误页仍整表 reset）
### 新增
- docsite 左导航改两级折叠菜单（Expansion 嵌套，导航条目结合 docs/
  手册目录建全量）；View 页改七个示例小节（演示紧随代码），属性表
  支持分组小节、类型列加宽 + 全列换行，padding/margin 顺序说明更正
  为 CSS 顺时针（上/右/下/左）
- docsite PropBus 实况页上线（批次 A 首页，导航接入在册 41/41）：四
  小节演示（getProp 直读 / setProp 写值 / setProp 写外观 / 双通道互
  补）+ 代码卡 + 属性表；本页排障坐实帧门蒙蔽缺陷并根除（见修复）

# 0.0.0 — 2026-10-24
### 新增
- 新增 Expansion 可展开容器组件：children[0] 即头行内容（任意元素组合，
  显式提供），其余子级为 body；受控（open/onToggle）与非受控
  （defaultOpen）双模式开合；含 demo、单测行为锁与组件册
- Input/TextArea 选区全链（此前无选区状态模型，Ctrl+C 为整值复制）：
  拖选出高亮（Input 单行贴墨迹带、TextArea 跨行逐行分段+行尾截断）、
  双击选词、Ctrl+A 全选、Ctrl+X 剪选区（onChange 触发）；Ctrl+C 升级
  为有选区复制选区、无选区保持整值旧语义；编辑/键盘导航即折叠选区；
  密码模式（Input type:"password"）不参与选区。均以 Selectable 接口
  接入全局互斥（四组件共用全树唯一选区）；焦点时序守卫——首次点击
  事件序 PointerDown→FocusGained，拖选中聚焦保持锚点不回落"光标置文末"
- TextView 鼠标交互：点击按字形边界定位光标（此前无任何鼠标交互）、
  拖选出选区（拖动消费抑制祖先滚动）、双击选词（连续 Tap 自检，
  <400ms/<6px）；以 Selectable 接口身份接入全局选区互斥——选区状态
  仍自持于组件（编辑操作零改动），他处开新选区时经 onSelectionEvicted
  驱逐钩子折叠（全树同时唯一高亮）
- 选词纯函数 wordRangeAtText 提升至 selection 模块（展示 Text 与编辑
  TextView 共享；ASCII 空白/标点为界、非 ASCII 连续段整体）
- 展示文本选区能力（Text `selectable` 属性）：拖选出高亮、双击选词、
  Ctrl+C 复制到系统剪贴板、Ctrl+A 全选本段；全树同时唯一选区。新增
  selection 模块三件套——SelectionModel 纯模型（anchor/focus 字节偏移，
  UTF-8 边界钳制）/ Selectable 组件能力接口（hitOffset 几何映射 +
  selectionRects + 取文，后续编辑组件实现同接口即并入全局选区）/
  TextSelectionService 树级服务（树服务槽 4，TargetLiveness 判死自愈，
  跨树重建选区随复用节点自然存活）。事件层零改动：拖选事件经
  pressTarget 直投、PanMove 消费即止抑制祖先拖动滚动（滚轮不受影响）、
  Ctrl+C 经焦点路由（selectable Text 可聚焦）；选区随焦点，焦点转移
  即清。docsite 代码卡正文与 selectable demo 即用例
- 双击选词（Text 组件内连续 Tap 自检：间隔 <400ms 且位移 <6px 判双击，
  三连击不连锁；单击 onClick 不受影响——事件层 DoubleTap 为预留类型
  无生成点，组件内自检替代）
- smoke 默认示例集收录 selectable 与 docs（38 → 40）

### 修复
- View 百分比尺寸挂流式父容器下失效：widthPct/heightPct 已在
  resolveEffectiveSize 解析，但 onMeasure 的"无显式 width 按内容自适应"
  覆写未排除百分比口径——带子级的百分比块被吞成内容宽（"50%"/"25%"
  视觉等宽）；覆写条件补 widthPct/heightPct 排除
- Text 选区高亮下坠：换行行带高 rowH=max(lineHeight, 墨迹高) 且字形
  烘焙后墨迹贴行带顶部，高亮按整行带绘制——lineHeight 26/墨迹 21 时
  底边比文字低约 5px；改按行内字形实算墨迹底截取
- TextView 选区高亮偏上 + 整 run 近似：原高亮为"有选区即整 run 按行
  带涂亮"（逐字形判定为空实现的近似），行带居中记账与字形烘焙 y 不
  一致产生视觉偏移；重写为 run 字节区间与选区精确交集 + 高亮带直接
  取 batch 字形实际 y 区间（与墨迹在数学上不可错位），只亮真正选中
  的字节段
- 选词文末越界读：wordRangeAt(off == text.size()) 时 isSep(text[off])
  越界（自 Text 原实现带出的隐患）；文末回退一码点参与选词，附回归锁
- 树服务槽容量硬编码上界：setTreeService/treeService 边界检查
  写死 `slot >= 4` 且 treeSvc_ 定长 4——新增槽位（选区服务槽 4）接线
  静默失效无任何告警，五处接线全部无效。kSvcSlotCount 常量化驱动数组
  与双边界检查（加槽只改一处）
- 滚动容器内子级变更不随帧显示（拖选高亮需滚轮触发才出现）双根因：
  ① drawForced 强制录制后脏标志不清——烘焙链中间层容器的
  subtreeDirty_ 永不消费，残留标志吞掉后续子级 markDirty 冒泡（冒泡
  循环遇已脏祖先即中途截止），滚动容器永不知晓后代变化；修复为录制
  后就地清脏（含不可见分支）。② ScrollView/ListLayout 子级经 drawForced
  烘焙进自身 onDraw 的 clip/translate 域，View::draw"仅子树脏→引用段
  重建"分支无这些状态（子级引用挂到未裁剪/未平移位置）；新增
  bakesChildrenDraw 虚钩子（默认 false 行为不变），烘焙容器子树脏
  强制整体重编，对齐 setScroll markAllDirty 既有口径

# 0.0.0 — 2026-10-18
### 新增
- 剪贴板 JS 出口 kwikui.setClipboardText(text)→bool：ClipboardService 树
  服务槽经运行期静态钩暴露 QuickJS（init 挂 / teardown 清 / 重根幂等
  重挂，frameStats 同模式；未接线返回 false 自兜底），docsite 代码卡
  复制钮即用例
- docsite 示例代码卡重做：复制/展开收起双钮（复制态即时翻转、收起只
  留标题条），卡片态模块级缓存跨重建复用；正文按源文本逐行 Text 渲染
  保真源格式（行数缩进严格等源、空行占位、恒定行高）
- 文档手册重构
- 窗口缩放响应式重排：客户区逻辑尺寸（设计稿 px）由平台窗口出口
  GetSize 动态跟随窗口（物理 ÷ 屏固有系数 S₀），不再取 Create 冻结的
  初始设计稿；WindowResize 根直投事件经 LayerStack 转发至 base 树根，
  直接换算为设计稿坐标——JS 侧 Root.onWindowResize 现为真实响应式契约
  （getWindowSize 查询同步回归逻辑 px 契约，物理客户区为窗口内部量）
- 横向滚轮生效：倾斜滚轮驱动横向滚动容器位移（win32 WM_MOUSEHWHEEL
  翻译接入既有祖先滚链，纵向滚轮行为不变）
- 拖动/缩放窗口期间应用存活：系统模态循环内以 16ms 定时器驱动帧
  （定时器/rAF/动画/事件通道全程不冻结，补帧兜尾）
- 帧统计 JS 出口 kwikui.frameStats()：EMA 帧毫秒/总帧数/掉帧数/键入→
  渲染提交延迟四字段；键盘 KeyDown 与字符输入到达即记时间戳，渲染
  提交方取走计算延迟（陈旧戳丢弃防误计）
- 受控键入基准 demo（example.exe bench）：输入框过滤驱动 20 行列表
  重渲染，行内即时显示帧统计，console 每 500ms 打印对照键入延迟尖峰

### 修复
- 复用重建文字陈旧修复：reconcile 原地换文（element_parser Text 分支
  裸赋 `text_`）不作废排版缓存——`ensureLayout` 命中键比对的是
  `displayedText_`（陈旧串），排版可用宽跨重建不变时（显式 width 的
  换行文本）旧字形恒命中被画，语言切换等 State 驱动换文场景受害
  （docsite index 特性卡锚定）。Text 新增 `applyTextContent`（text 变更
  才作废排版缓存 + relayout，同 `setPropertyTyped("text")` 三连纪律；
  text 未变不重置保稳态快缓存），reconcile 分支接线；行为锁
  js_tests::test_reconcile_text_flush（换文作废/未变保留两锁）
- 单 Text 多行 `\n` 硬断行修复：换行判定从"字形层 gid==0"改为按源码点
  判定（cluster 还原）——实测 NotoSansSC 将 LF/CR 映射为 gid 1 的非零空
  字形，旧门槛永不命中致 `isNewline` 整链失效、多行文本塌成软断行段落；
  `\r` 同批改为吞除，CRLF 源文件不再产生多余空字形步进
  （test/unit/shaper_probe.cpp 探针固证修复前后字形实测）
- JS 入口加载失败不再闪退/冻结窗口：启动（模块注册/evalFile/字节码
  加载/树构建）与热重载（模块注册/重载/树构建）任一失败即渲染内置
  错误页（红底标题+详情）存活进程，降级模式停 JS 面仅响应 resize；
  修补文件后热重载成功自动接管错误页恢复应用
- 图片 fit 模式生效：fill 拉伸 / contain 等比留白 / cover 居中裁剪 /
  none 原始尺寸（超框部分裁除），绘制链路新增 UV 源窗口（既有调用方
  零变化）；显式 fit:"cover" 不再被解析吞掉；SVG 设置宽高运行期变更
  自动按新尺寸重新光栅化
- 图片加载/上传失败不再静默白块：GPU 纹理资通道新增上传回执（在途/
  落地/失败），源像素保留至落地确认——失败可自动重试（超限弃传），
  行为重构后上传失败/换图残留旧内容和换图源图均不再出现；新增
  onError 事件槽（装载解码失败与上传终态失败均上报，含错误描述）
- 隐藏/摘除节点不再残留溢出子级画面：伤害并集并入发布清单子树包含盒
  （子级越界可见属明文语义，仅报自身区域会让越界段无人重画留残影）；
  节点隐藏分支与弹层关闭摘除两路径同批收口
- 字形图集上传失败不再永久缺字：staging 分配/映射/提交三失败点批次
  重入队下帧重试（提交失败不再误记图集布局语义位）；图集页 LRU 时钟
  命中路径同步更新（活跃热页不再被误判淘汰）
- Checkbox/RadioButton 点击消费语义收紧：点击后祖先容器 onClick 不再
  被连带触发（双触发根除）；RadioGroup 组选中同步改经"消费通知"链路
  接续（不再依赖子项点击冒泡，事件层新增消费通知钩子）
- G2D 绘制方法数值参数校验：非数值/缺失参数抛 JS TypeError 即时失败
  （此前 NaN 坐标直进绘制命令、转换异常被吞延迟错位冒出）
- Line 方向/粗细运行时变更触发重排（此前仅标脏不重排，留旧尺寸）；
  ProgressRing trackThickness 命令式传字符串数值生效（此前仅认数值
  形态静默拒绝），并补属性读回
- Dropdown 菜单/DateTimePicker 面板视口底边自适应：控件贴近视口底部时
  展开层翻转到控件上方（上下都放不下时贴底），不再溢出屏幕不可见
- Table 显式高度生效（此前读了仍无条件叠加数据行总高）+ 点击命中限于
  已绘制行（表格无滚动，点击装不下的行区域不再触发"幻影行" onRowClick）
  + rowHeight 非正值解析回退默认（消除命中换算除零）

# 0.0.0 — 2026-10-17
### 修复
- reconcile 新建节点主题 token 解析：State 驱动新增的子树（条件渲染出现、
  类型切换、热重载失败后整树重建）此前不做 @token 解析，颜色静默落空为
  透明——现按指针身份判定新建节点在挂接后补整子树主题解析，LazyList
  header/footer 重建一并接通；复用节点不做重解析（不覆写运行期已改写的
  token 属性）
- getProp 类型化返回与未命中反馈：bool/int/float 属性返回原生值
  （此前一律字符串，`if (getProp(...,'checked'))` 对 "false" 恒真），
  id 未命中/属性未消费改 warn 提示（此前静默）；属性元数据解析期
  无条件记录类型（绑定判定不受影响）
- 字形栅格化 FT 调用查错：设置字号/加载字形/渲染失败不再把上一个字形
  的陈旧位图打进图集（错字渲染），统一落 3×3 透明占位；字形图集初始
  layout 过渡失败不再误记 SHADER_READ_ONLY（留待首次上传路径恢复）
- 组件 onFocus/onBlur 事件：Input/TextArea/TextView 焦点变化回调 JS 可达
  （原事件止步 C++ 内部自吞），组件声明即生效
- 微任务风暴期间引擎崩溃修复：JS 内存硬顶 16MB 在分配压力下触发
  quickjs-ng 0.13.0 内存压力强制 GC 路径的内部崩溃（崩溃点随 ASLR
  漂移、纯引擎数据结构损坏），放宽至 256MB 消除触发面
- Slider 拖拽态支持 PointerCancel 复位（指针捕获被夺后不再永久保持拖拽）
- animate() 注释消歧：返回值为裸 Promise（未附加控制方法），控制面
  pause/resume/seek/setDirection 引擎已实现、JS 暂未导出
- TreeMenu 支持 ref 增量绑定（creator 补齐属性元数据记录与绑定应用）
- Root 工厂支持 props 配置对象透传与数组子节点展开，children 中无 type
  的对象节点由静默跳过改为 warn 提示
- 窗口尺寸 JS 暴露与 onResize 事件接通：kwikui 新增 getWindowSize/
  getViewport 查询（未挂宿主窗口时返回 undefined 不抛错），WM_SIZE→
  WindowResize 全链路打通至 JS——运行时挂接宿主窗口（热重载幂等重挂、
  卸载清指针），事件经根节点直投至 View，仅根组件声明 onWindowResize
  生效并收到 {width,height} 载荷；桥面模块图保持无向下依赖
  （窗钩以 void* 传递，绑定库不再依赖平台模块）
- raw 取值路径属性反绑接通：复杂形态属性（width/height 百分比双形态、
  padding/margin 多形态、transform、shadow/gradient、align/borderStyle 等）
  声明式 ref(state,"key") 此前仅初值生效、State 增量改动静默不更新——
  绑定应用入口批量补记缺失的属性元数据（类型按属性描述符假读，与字符串
  反推同源分派），增量转换新增 EdgeInsets 多形态直转与非有限值拒绝，
  转换不出的形态按未处理口径不落笔；数据面键（src/items/nodes 等非运行时
  可写属性）不参与属性增量
- 右键语义补全：RawEvent/DispatchEvent 增按钮字段全链透传，右键按下/
  抬起不再错发 onClick/长按手势（点击类手势仅左键/触摸触发）；右键
  抬起转交系统处理以产生 WM_CONTEXTMENU，框架合成 ContextMenu 事件供
  元素 onContextMenu 接收（JS 同名挂钩可用），系统默认弹出菜单吞掉；
  键盘唤起（Shift+F10）v0.1 仅吞不合成；零调用的事件转换死副本删除
- Input/TextArea 聚焦期间不再吞掉未实现的按键：仅光标/编辑/剪贴板键位
  被消费，Tab 放行交宿主处理（不做焦点遍历），F 键/其余 Ctrl 组合/ESC
  沿祖先链传播；未命中键不再误重置光标闪烁计时
- Input/TextArea/TextView 剪贴板接线：Ctrl+C 复制/Ctrl+V 粘贴全链通——
  新增 ClipboardService 树级服务（每 runtime 一份平台窗口适配器，init/
  重根/HMR 三处接线、teardown 清槽）；TextView 补上焦点事件（点击聚焦
  后键盘编辑才可达），并获得 Ctrl+C 复制选区/Ctrl+X 剪选区/Ctrl+V 粘贴
  （选区自动替换）；win32 剪贴板写入调整为先备好内容再清空（任何一步
  失败旧内容原样保留），GlobalLock 失败不再泄漏全局内存，读取空剪贴板
  不再残留调用方旧数据
- Input/TextArea 点击定位光标：原点击任意处光标一律跳文本末尾——现按点击坐标
  就近落在字形边界（多行先按行高定位行，行内按字形宽度中点规则取码点边界；
  密码模式按掩码与字符一对一换算；行尾落点按码点安全收回本行），键盘/焦点链
  聚焦仍保持"光标到文末"原语义
- 组件状态机越界/悬空五项一批清：Dropdown 选项列表缩短后选中索引不夹紧、
  绘制按旧索引直取越界（apply 夹紧 + 空表回未选中）；Tabs 标签增减后
  宽度/排版缓存向量未同步即索引越界（apply 即请求重排，绘制/命中窗口期
  按旧向量长度截断）；LayerView 模态自关闭（onClose 内移除自身）后回调
  返回路径读已释放对象（modal 值先暂存）；G2D 元素 JS 侧缓存的 C++
  指针在视图销毁后悬空、后续绘制调用即 UAF（缓存经存活登记校验，悬空
  即失效重解析；无参工厂不再对 undefined 落属性留挂起异常与失认领
  实例）；虚拟键盘构造期可见即在未挂树时注册图层空解引用（激活延迟到
  首次布局补挂）
- 三角形/3D 顶点 staging 缓冲与在飞帧 GPU 读竞争（高负载满载动画花屏）：
      原每帧从偏移 0 覆写同一 host-visible 缓冲，复用距 1 帧小于 fence 完成距
      3 帧——改按在飞帧数分槽写入（槽容量对齐 16B 满足顶点格式对齐要求，
      槽位与帧 fence 轮转同源）；扩容替换的旧缓冲延迟销毁由下一帧改为
      倒计时 3 帧（在飞近 2 帧命令缓冲仍引用它）
- Vulkan 内存映射/绑定失败即野指针写：vkMapMemory/vkBindImageMemory 返回
  值不检查共 9 处（字形图集上传与初始化、四边形顶点 staging、画布与
  模板附件、3D/三角形持久映射、图片上传、玻璃离屏靶），失败路径统一
  释放资源按对应失败收场，不再向无效指针 memcpy
- swapchain 重建失败后画面永久冻结：resize 任一步失败（createSwapchain
  半成品/画布重建失败）遗留空句柄，此后每帧对 VK_NULL_HANDLE acquire
  且无自愈路径——失败统一释放进"无 swapchain"恢复态，帧首检测缺链先
  重建（surface 不可用则跳帧重试）；extent 短路补链存在守卫

# 0.0.0 — 2026-10-11
### 修复
- 渲染帧提交失败后线程永久挂死：vkQueueSubmit 失败仅推进帧槽轮转，该槽
  fence 已重置且无提交者，轮转回时 vkWaitForFences 无限等待；且 acquire
  已 signal 的图像可用信号量无人消费、复用属未定义——失败路径补空提交
  （等掉信号量并 signal fence）恢复槽位不变量
- 动画目标悬垂 UAF：ActiveAnimation 缓存的 View 指针在节点销毁（列表行
  回收、条件渲染删节点等非重建路径）后悬空，动画 tick 仍经其写属性——
  ~View 反注册（新增 AnimationEngine::stopByTarget 指针精确匹配，不写
  期末值、完成回调照常触发防 Promise 悬挂）；配套退出路径收口——
  KwikRuntime teardown 解除根节点动画引擎接线（成员析构序引擎先于 View
  树，与层树同型）
- LayerView 析构仅走 deactivate（注销延迟到下一帧 draw 的空清单发布），
  节点销毁后 draw 永不执行 → LayerStack 残留悬空指针，后续绘制/命中
  即 UAF：析构改硬注销；配套收口退出路径同类隐患——KwikRuntime teardown
  解除根节点层树接线（成员析构序 LayerStack 先于树），Dropdown 菜单/
  DateTimePicker 面板析构注销与 Keyboard 关闭路径补判空
- Channel 通讯层五项卫生缺陷一批清：flush 遍历 handler 期间同 topic 再
  channel.on 致迭代器失效 UAF（改快照 Dup 后迭代）；channel.on 同函数
  重复注册无去重、组件工厂每轮 State 重建叠加重复触发（按 JS 值身份去重
  + 新增 channel.off 注销入口）；同帧同 topic 覆盖旧 JSValue 与帧合并
  残留未释放（覆盖前/下帧消费前 Free）；call 无 handler 路径泄漏 map 内
  resolve/reject 副本；channel.handle(JS) 注册的处理器永不被 call 消费、
  JS→JS 调用恒拒绝（jsCall 补 JS 侧处理器分支：返回值 resolve、抛错
  reject）
- reconcile 销毁子树（条件渲染删节点/类型切换/LazyList header-footer 重建）
  仅解绑根节点，后代 State 绑定条目悬空、State 变更即 UAF：
  BindingRegistry 新增 unbindSubtree 整子树解绑（销毁路径全部改用），
  View 新增 clearBinding 清反向绑定（复用重绑路径配套，防绑定移除后
  旧引用残留回写 State）

# 0.0.0 — 2026-10-07
### 修复
- 聚焦控件销毁（如 LazyList 出窗行）后键盘/焦点事件发往悬空指针：
  EventTarget 增 TargetLiveness 存活登记（构造登记/析构注销），分发前
  presetTarget 校验、悬空事件整体丢弃，FocusManager::focused() 悬空
  视同无焦点
- 无焦点键盘事件经 hitTest(0,0) 误投递左上角元素：无焦点 Key/Char
  丢弃；ESC 显式查询（acceptsEscape/findEscapeConsumer，LayerStack
  图层顶→底下探，Dropdown 菜单/DateTimePicker 面板/Keyboard/LayerView
  模态四消费方按开合态应答，优先级高于聚焦控件）
- 窗口 resize（含最大化/拖角）即失焦、IME 断：handleResize 移除
  eventRouter_.reset()（纯重排不触发，仅 rebuildTree/HMR 保留）
- pan 拖动中被夺焦点（WM_CAPTURECHANGED 合成 Cancel）后同指针再拖
  永无 PanBegin：GestureRecognizer 增 Cancel 分支，清 pan 状态并透传
  PointerCancel
- State 增量更新不再抑制全量重建（handled 门控移除：State.set 陷阱与
  State.update 两处）——派生 UI 永久陈旧根治；notify handled 判定收窄
  （仅残留条目不算已处理）
- BindingRegistry 重复注册：bind 按 (state,key,view,prop) 查重 +
  reconcile 复用重绑前先 unbind（换 key/移除绑定两型残留根治）
- Table/LazyList 每轮 reconcile 重建数据源：数据源持活引用，按 JS 数组
  对象身份 diff 决定是否重建；LazyList 参数未变不再 rebuildAll
- js_animate 数组关键帧 NaN 兜底（与单值路径同源）、loop:"3"/"infinite"
  字符串口径（原被判真变无限循环）、属性别名键面支持
- TextArea 受控回写回退用户输入、光标越界 out_of_range：value 未变不
  覆盖文档，光标夹紧至码点边界，insert 越界防御
- SpinBox reconcile 三处失效：移除对内部 Input 的 min/max/step 无效推送
  （止告警刷屏）、字段文本未变不重写保光标、中间态 "-"/"1e" 不再外发
- TextView 外部 value/content 静默丢失：真变化才回填文档并重排，编辑中
  内容不被 reconcile 回滚
- 浮层（Layer）每次 State 变更全量重建、onMount/onUnmount 循环触发：
  element_type 补 "Layer" 别名，reconcile 判型恢复复用
- List 滚动后行内容消失：applyScroll/setPropertyTyped 改 markAllDirty
  （滚动时行子树一并重编，对齐 ScrollView）
- ListLayout::onEvent 移除 Scroll 分支（消除与事件链的双重应用）
- LazyList consumed 判定移到 updateWindow clamp 之后（到边界正确交祖先）
- flex 按内容收缩行分布越界（子项摊出容器被裁）：主轴容量拆双口径——
  断行与测量同源（约束），grow/shrink/justify 分布按 frame 实际内容尺寸
- flex 无显式宽度 grow 项整行占位失效溢出：grow 项从 flexBasis 起步，
  容器主轴存在 grow 项时按可用空间填满
- flexwrap 百分比子项折行后溢出容器被裁（MixDemo 60% 项右缘超出裁剪框）：
  onLayout 子项测量约束与测量相同源，百分比解析基准两相一致
- 文本断行升级：英文按词回溯断行（行尾空格串含 U+3000 修剪）、中文禁则
  （行首闭标点/行尾开括号/连续禁则串下移）、空行保留计入总高
- 文本行尾 clusterEnd 越界切进多字节码点中间产生非法 UTF-8：字形携带
  码点字节长，行尾/文末定位码点安全；连带修复硬断行后行记录扁平索引
  越界（\n 被跳过而索引用源下标，多行文本第二行起越界读）
- maxLines+ellipsis 恰好排满仍加省略号：恰满不误截断；截断串重排行数
  超限时逐码点回退收尾
- TextView 纯 CJK 永不折行（无空格可回退时行宽无限溢出）：无空格按
  字形断行
- TextArea 多字节结尾光标不可见/上下键失效、上下键落点劈开多字节字符：
  行匹配抽公共 lineForByte（常规/空行/文末三分支），落点按码点边界对齐
- emoji 等高字形行重叠：绘制步进与光标定位改用排版行高累计
- 字体回退字形宽度错误：回退命中后用回退字体真实步进（弃主字体 notdef
  度量）

# 0.0.0 — 2026-10-06
### 修复
- visible 显隐不重排 + 隐藏子级仍占位：visible 入 Layout 标志（显隐切换
  触发 requestLayout），基类 onMeasure/onLayout 跳过隐藏子级——表单校验
  提示、分组折叠不再留永久空洞；布局标志行为锁 14→15
- 定位子级测量/布局脱流判据不镜像：align 定位与仅显式 x 的子级在
  onLayout 不占纵向流但测量计入高 → 自适应父测高偏大、底部空洞；
  测量端补同款三选一判据
- flex stretch 拉伸子级画面陈旧：分支预写 frame 使 layout 的 moved 检测
  失效、子树跳过重排——删除预写（layout 内部本就 frame=bounds）
- flex wrap 量行/排行宽度基准不同（约束 max vs frame）：onLayout 行主轴
  容量改由测量相缓存约束重算——行数与测量一致，底部不再留白/溢出
- Grid 不测子级（无界父下高度 INF、滚动范围无限）：onMeasure 测子级 →
  行高包络累加，无界父取内容高有界化；显式 px/百分比高度优先
- Tabs 切换后隐形旧面板吃点击/聚焦：非选中面板 frame 归零
  （onLayout 与 setSelectedIndex 双点）
- ListLayout 滚动后点击错位一个 scrollOffset（三个滚动容器唯一漏
  hitTest 换算者）：补 hitTest（子级内容坐标 +scrollOffset 转换）；
  scrollX/scrollY 命令式通路补齐（ListLayout/LazyList）+ LazyList::
  scrollToIndex（贴底/定位到项可达）
- 嵌套滚动到边界外层死区：applyScroll void→bool（完整消费=位移未被
  clamp 打折），事件链改为未完整消费沿可滚祖先继续
- 门禁：构建零新增警告 + ctest（core_tests 241→257）+ smoke 38/38
  双模式全绿（wrap 同源/visible 跳过改全 demo 共用布局路径，38 例全量
  回归通过为本批关键验证）

# 0.0.0 — 2026-10-05
### 修复
- HMR 从未接线（pollHotReload 全仓零调用，Debug 改 JS 永不热重载，全部
  HMR 修复不可达）：tick 按开关接线；reload 对静态 default export 双
  Free（expandedRoot 与 rootView 同引用，引用计数下溢）补别名守卫；
  重建前排空跨线程任务队列（在途 responder 持旧 ctx，销毁后 dataToJS
  悬垂解引用）
- 观测面：console 桥补全 debug/log/info/warn/error 五方法并分级进
  Log——error 计入错误计数，冒烟可捕获 JS 错误（此前直通 println 全盲）；
  未处理 Promise rejection 跟踪进错误日志（async 处理器抛错零报告）；
  微任务消费预算（条数+墙钟双上限，自 requeue Promise 链不再无限循环）；
  看门狗超时中断计数升级告警（脚本捕获中断后未退出的挂死特征可见）
- 进程级崩溃报告：SetUnhandledExceptionFilter + minidump 落盘
  （crashes/<时间戳>.dmp，LoadLibrary 动态绑定 MiniDumpWriteDump），
  Application::run 安装，KWIK_CRASH_TEST=1 受控自检验证落盘链路
- 摘除死稿 ui_demo.js（对不存在 API 所写，从未可运行，不可作验收素材）
- 门禁：构建零新增警告 + ctest（core_tests 241 + js_tests 9→16）+
  smoke 38/38 双模式全绿 + 崩溃转储受控自检通过
### 修复（前批）
- 非法属性输入导致进程终止：组件工厂与 reconcile 公共入口 parseNode、
  setProp、State.update 批量写入段三处 C++ 异常入口统一收场（错误日志；
  前两者转 JS 异常可被 JS try/catch 捕获），非法数值串沿 stof 链的抛出
  不再穿 QuickJS C 栈；channel 协程 unhandled_exception 去 std::terminate
  改日志收场
- 非有限数值（NaN/±Inf）注入收口：PropsExtractor 数值提取、width/height
  百分比/字符串/数值三路、transform 整体校验、setPropertyTyped 字符串
  strtod 后校验、动画帧 double 跳过——NaN 沿 measure/layout 传播致子树
  消失的注入面关闭（"nan"/"1e999" 串 strtod 均可解析为非有限值）
- setProp 未知名与组件未实现运行时写入的键（parse-only 键）增加 dev
  告警，替代静默 return false——state/slider 两个重度 setProp demo
  实测零误报
- 门禁：构建零新增警告 + ctest（core_tests 233→241 + js_tests 7→9）+
  smoke 38/38 双模式全绿
- State.update() 批量回写从未工作（JS_GetOwnPropertyNames 漏
  JS_GPN_STRING_MASK → 恒 0 条属性，批量写入/逐键增量/全量判定三段
  全部跳过——textview/slider/ui_demo 的 form.update 全部静默无效）：
  补组合掩码；同批完成 headless JS 行为锁基建（kwik_js_tests 测试目标：
  QuickJSContext 脱窗实例化 + register_kwikui_module + 临时模块
  evalFile），L2 锁 7 断言全命中断言
- LazyList 数据源原地增长（JS items.push 未经 reconcile）时实测缓存
  sizes_[idx] 越界写（堆腐蚀）：updateWindow 按 count 补齐（-1 = 走
  估计值，与 extentAt 语义兼容），配数据源增长行为锁
- unfittable 超大字形 miss 路径（首次出现）直落 UV 回填，首帧画
  uvRight>1 的巨型垃圾矩形（A5 只守了缓存命中路径）：回填前补零面积
  守卫，A5 锁扩展首帧断言
- js_stop / js_animate 空指针与 ToCString null 守卫：模块顶层（树未建）
  调 stop 即空指针解引用；Symbol 入参 ToCString 返回 null 构造
  std::string(nullptr) 为 UB
- 文本组件输入面归正：TextView Ctrl 快捷键读成 Shift（修饰键位
  0x02→0x01）；Input/TextArea/TextView 的 Home/End 三处语义颠倒对调；
  RadioButton 点击已选中项不再取消（radio 语义，原与 RadioGroup 回填
  打架）；三组件控制字符过滤统一（DEL/C1 区不再进文本成 notdef 豆腐）
  且被过滤字符消费语义对齐；Button 文案增量更新补 requestLayout（自适应
  宽度不再陈旧）；State set trap 热路径日志降 debug
- 门禁：构建零新增警告 + ctest（core_tests 224→233 + 新增 js_tests 7 项）
  + smoke 38/38 双模式全绿

# 0.0.0 — 2026-10-04
### 修复
- align/borderStyle/gradient 入属性总线（值类型不在 TypedProp，reader 恒
  monostate 时基类字符串转换链直接拒绝——字符串到不了 writer，B1 的
  shadow 同病）：三 parse 函数自 bridge 迁 core color_parser（与 parse 期
  同源），基类 monostate 分支改字符串原样透传给 writer 自解析
- isAnimating() 存根替换真实现：引擎 hasActiveAnimation(viewId[, prop])
  查询早已存在，仅 JS 绑定层接线（恒 return false 的 TODO 死代码段）；
  glass.js 弃状态标志绕行改用真 API
- 门禁：构建 + ctest（断言 204→224）+ smoke 38/38 双模式全绿

# 0.0.0 — 2026-10-03
### 修复
- FocusManager::process 遍历事件列表途中追加焦点事件（未定义行为）：
  vector 扩容使 range-for 进循环时捕获的迭代器悬空，首次点击 Input 的
  常规路径（容量 1→2 必扩容）即触发，靠已释放内存仍可读侥幸不崩——
  改先收集后追加，焦点事件统一在循环后入队（派发顺序语义不变）；
  行为锁 test_focus_process_append 防回归
- 属性总线写 x/y 静默无效（setProp/State 绑定/动画三条运行期通道汇入的
  writer 只写坐标、不置 hasExplicitX/Y 显式定位标志，布局定位门不开 →
  新值被流式布局丢弃且返回成功）：writer 镜像 parse 期语义补置标志，
  x/y 成为声明期与运行期行为一致的完整属性；生效范围 View 基类容器/
  StackLayout；行为锁 test_xy_writer_sets_explicit_flag（含轴独立断言）
- 多窗口任一窗口关闭即销毁其他窗口全部活跃纹理（TextureManager 域表
  destroyAll 全局语义，别窗图片静默消失）+ 域表裸指针键永不摘除（后关闭
  的树遍历悬空键域）：teardown 改 destroyBackend 只清本树域并连键摘除
  （本树渲染线程先停后销毁，无在飞帧风险）；行为锁
  test_texture_manager_domain_isolation（计数桩验证域隔离/摘键/防御）
- 带 ellipsis 的文本每帧对原始全文重排（截断后缓存键 maxLines 恒不匹配，
  重排结果又被丢弃，纯浪费每帧一遍）：首查兼试截断键（与截断分支同条件
  门控），截断文本每 pass 布局 2 次→1 次
- 超大字号（>512px）字形引发图集逐帧整页淘汰风暴且失败条目像素无界驻留：
  标记 unfittable 短路径——不建页不淘汰、命中帧跳过、像素释放仅留度量，
  超大字形以零面积渲染替代越界采样；行为锁以自带 NotoSansSC 真字体合成
  1200px 字形验证上传风暴消失
- textColor/fontSize 动画逐帧走空桩静默无效（两属性属 TextContent 不在
  ViewProps，PropMeta writer 拿 ViewProps& 写不到）：Text 覆写
  applyAnimationFrame 路由到组件分支（基类补 virtual），动画与隐式
  transition 写路径打通
- setProperty('shadow') 无效果（writer 空桩）：字符串形 "x y blur color"
  经 parseShadow 解析——自 bridge 迁 core color_parser，与 parse 期同源、
  分层合规
- 运行期 setProp("width"/"height") 被 parse 期遗留的百分比静默覆盖
  （resolveEffectiveSize 中 widthPct 无条件压过 px）：px 写入清除对应
  pct 字段；top/left/right/bottom 四个位置短名补进属性总线别名表
  （与 parse 期映射对称，双名 API 维持）
- flex 布局参数与隐式过渡时长入属性总线（flexGrow[flex 别名]/flexShrink/
  flexBasis/transitionDuration 原无 PropId 条目，运行期 setProp/绑定/动画
  查表落空）：PropId 枚举 + 表条目补齐，Layout 行为锁 10→13；
  rowGap/columnGap 在 ContainerProps 需容器路由，未入本批（记档）
- 门禁：构建 + ctest + smoke 38/38 双模式全绿（单测断言累计至 204）

# 0.0.0 — 2026-10-02
### 修复
- 拖动/缩放窗口黑屏：WM_SIZE 同步驱动完整帧（resize 并入内容帧，重建+
  回放+present 单帧完成）+ WM_SIZE 风暴节流合并（10ms 内只处理最新尺寸，
  松手补最终帧）+ WM_SIZING 放大方向限速 ~1200px/s（窗口领先画面量即
  黑边宽度，限速封顶一帧增量）；背景刷置 null + WM_ERASEBKGND 返回 1
- 鼠标捕获防粘滞：左键按下 SetCapture/松开 ReleaseCapture，被夺时
  WM_CAPTURECHANGED 合成 Cancel 终止组件拖拽；4 处指针坐标符号化提取
  （捕获期负客户坐标不再回绕）
- Image 纹理与渲染线程并发共用 VkQueue（UB）+ textures_ 数据竞争 + 销毁
  时 UI 线程全 GPU 停顿：改资源通道——UI 线程只入队（像素拷贝 + id 预
  分配，Image/Video 调用方零改动），渲染线程帧首批量上传；销毁延迟 3 帧
  释放（在飞帧引用安全）；全仓 GPU 队列提交现仅在渲染线程
- js_animate 空 values 越界读（UB）：纯数值 color / 空数组属性留下空
  条目，单段模式 values[0] 越界——空 values 属性整体跳过
- HMR/退出后绑定注册表残留悬空 View 指针（State 地址复用时 notify 直写
  已释放内存）：树销毁共用点补 bindingRegistry_.clear()
- loadFont 每文本每帧磁盘探测（resolveFontPath 试探性文件开关）：
  名字→id 记忆化，命中免探测
- 描述符池满时 reset 悬空全部存活纹理（整页图片 UB）：改扩池策略——
  分配失败先复用旧池空位，仍满新建倍增池追加，已分配 descSet 全程有效
- JS 死循环永久冻结 UI：挂 interrupt handler 看门狗，单段同步执行超
  预算（tick/事件 1s，加载解析 10s）抛异常中断并报错，UI 可恢复
- 字体回退链未激活（emoji 等缺字形字符不可见）：启动注册系统回退链
  （Segoe UI Emoji → 系统默认），码点级回退查找改链式逐级
- 图集整页淘汰引发全局字形重打包雪崩：失效粒度改每页版本号，
  单页淘汰只作废本页
- 树重建（reconcile）时约 16 个组件的专有属性静默丢失（Image src/fit、
  Dropdown options、Slider min/max/step、Checkbox label 等）：补齐全类型
  reconcile 分支整体重解析；Image 按 src/data 变更才重载解码，Input 仅
  value 变更同步文本（不打扰输入中光标），Table data 变更重建数据源
- 门禁：构建零新增警告 + ctest + smoke 38/38 双模式全绿 + 真机复验

# 0.0.0 — 2026-10-01
### 修复
- 跨屏拖动窗口光标相对位置偏移（1K↔2K 互拖，左→右偏左、右→左偏右）：
  闭环纠偏——ENTERSIZEMOVE 采样抓取比例 f，WM_MOVE 持续把窗口钉回
  "光标−f×当前尺寸"（稳态收敛，不与系统争夺摆位权）；Refit 改用 f 落位 +
  虚拟桌面并集夹紧 + 显示器翻转即时重设（尺寸匹配幂等早退）
- Windows 回车全路径失效：平台层 WM_CHAR/WM_IME_CHAR 将 '\r'→'\n'；
  软键盘 VK_ENTER 改发 TextInput '\n'（Input 回车提交/TextArea 换行恢复）
- TextCache 跨线程数据竞争（UB）：互斥锁保护上传队列（UI 线程生产/
  渲染线程消费），消费端 swap 取走；帧计数改 atomic
- WM_CHAR 代理对损坏（emoji/增补平面字符变乱码）：KeyboardHandler 增
  代理对寄存器，TextInput 状态机合并相邻(高,低)代理、悬空冲刷、孤立
  丢弃；行为锁 test_surrogate_recombine
- 门禁：构建零新增警告 + ctest + smoke 双模式全绿 + 双屏真机复验

### 功能
- 宿主定时器六 API 经 kwikui 模块导出：setTimeout/setInterval/
  clearTimeout/clearInterval/requestAnimationFrame/cancelAnimationFrame
  （后端统一 Channel，setInterval 补 repeating 支持）；rAF 队列随 JS
  上下文，tick 驱动当帧生效
- 组件生命周期钩子 onMount/onUnmount：树构建完成后前序触发（仅新建
  节点，父先于子），reconcile 拆除点析构前后序触发；HMR 整树重建不触发
- 新增 test/ui/timer.js 进 smoke（37→38）

# 0.0.0 — 2026-09-26
### 重构（渲染后端：Pipeline 工厂 + effect 契约，清单 §四）
- 14 条图形管线全量经 pipeline_factory 创建（rect 4/glyph 2/image 2/
  triangle 1/3d 1/backdrop 4），子渲染器只声明 PipeDesc 差异；工厂补
  Blend 三态（SrcOver/Write/MaskOnly——原 bool 无法表达 blur 管线
  "不混合但写颜色"形态）；backdrop blurV/composite 经 external 通道复用
  setLayout/layout
- VkPipelineCache 于 VulkanContext 创建并穿透 6 家渲染器（原 11 处创建
  全 VK_NULL_HANDLE）；一次性命令缓冲 5 处收口为
  VulkanContext::runOneOff（copyBuffer/画布初始清屏/glyph 图集过渡与上传/
  image 纹理上传）
- effect 契约语义化（轻量定案，正式 Effect 层评估后放弃）：backdropBlur
  接口注释改语义契约（按命令流顺序生效、实现手段后端自决）；structuralChange
  改经 RenderBackend::invalidateCaches 虚方法（删 dynamic_cast）；后端选择
  收口 backend_factory 模块（render_thread 只面向 RenderBackend 抽象）
### 修复
- glyph 渲染器迁移残留泄漏：旧手写 setLayout/pipelineLayout 创建后立即被
  工厂返回值覆盖，旧对象（含 shader module）泄漏
- backdrop clip 合成管线静态 stencil reference=0 语义反转：手写版
  VkStencilOpState{} 零初始化且未声明 stencil 动态态，EQUAL 测试对裁剪
  掩码取反（裁剪内玻璃不可见、裁剪外反而通过）；随工厂迁移以静态 ref=1
  修正，glass.js ⑤ 场景复验通过
- render_thread 后端 switch 配置非 Vulkan 类型时空指针解引用（backend_factory
  返回空时报错退出）
- glyph uploadPendingGlyphs 空批次早退遗留已录制未提交命令缓冲（totalSize
  检查前置修复）

# 0.0.0 — 2026-09-25
### 重构（多窗口/多呈现目标支持）
- 新增 KwikRuntime：一个窗口一棵 UI 树的全部运行状态（渲染线程/JS 上下文/
  树/层树/动画/事件路由各自独立）；Application 改为运行时集合 +
  createRuntime 创建 + 多树主循环（旧单窗构造移除，示例入口同步更新）
- 层树管理器与动画引擎去全局单例，改为每棵树一份：组件经根节点服务槽
  沿父链上行获取本树实例（LayerStack 拆独立模块；动画句柄纯 token 化，
  组操作并入引擎方法——消除句柄与引擎的相互引用）
- 纹理管理器按渲染后端分域：创建/销毁显式携带目标后端，多窗口纹理互不
  串扰；Image/Video 组件经服务槽路由本树后端
- 双窗口验证：example 新增 dual 模式（主窗 layer + 副窗 glass 并行运行，
  冒烟 60 帧零错误）；37 示例回归与 Vulkan 验证层全绿

# 0.0.0 — 2026-09-21
### 修复
- TextArea 无析构清理光标闪烁定时器：HMR/关窗树重建后回调 [this] 悬垂，
  下个 tick 触发即崩（~Input 同款兜底补齐；Input/Chart 审计确认已有）
- CoreTimer 补 stopAll：HMR 前清场兜底（正规防线为组件析构 clear）

### 重构
- 程序退出和界面热重载两处各自重复写的清理步骤（停止动画、清空定时器、
  清空弹层列表）收拢为一个公共方法，执行的先后顺序及原因集中注释在
  该方法内——此前两处各写一份，将来改一处漏一处会引入销毁顺序问题

# 0.0.0 — 2026-09-12
### 重构（渲染：保留式显示清单 + 伤害带增量重绘）
- DisplayList 唯一渲染路径：每 View 持有清单、仅视觉变化时重编码，发布为
  不可变快照（三缓冲槽位托底生命周期，槽释放即回收）；旧增量重绘协调机制
  （脏门三态/晋升/豁免/underlay/玻璃整屏重绘特例）全链删除
- 回放伤害带剔除：子树包含盒与伤害带不相交整棵跳过；伤害带与玻璃元素
  相交时扩展到整块覆盖（玻璃合成为全元素重捕获+整块写入，非带幂等）
- 帧命令流通道与 CommandBuffer 类删除，渲染线程单一回放路径
- effectBounds 特效外延（阴影/描边，玻璃不外延）；View 不可见翻转补伤害；
  markDirty 补根节点帧门缺口
- 属性元数据单表化：PropMeta 补 name/别名/unit/flags 字段，kPropNameMap、
  kLayoutProps 双源表删除并入 meta；名字解析/布局判定/getProperty 改查表；
  单测增布局属性行为锁与全表巡检（反射就绪雏形，见 当前优化任务清单 §三）
- Graphics 绘制域自平衡：drawSelfContent 退为纯装饰应用（零状态操作），
  save/restore 配对收拢到 onDraw 同函数内（"谁 save 谁 restore"一屏可见），
  iterateChildren 退为纯遍历，StackIndex 删跨函数配对 restore；endFrame
  恢复与 beginFrame 显式配对并承担平衡校验（漏配对当场断言）；删除零调用
  死 API（present/resize/getSize/参数化构造）；修 restore pushes 后缀自减
  可打负数漏弹 PopClip

### 新增（测试门禁）
- 冒烟测试 smoke.py：37 示例自动退出 + 错误扫描；Vulkan 验证层开关
  KWIK_VALIDATION；纯逻辑单测 kwik_unit_tests（45 断言）

### 修复
- glass：模糊补间范围超出与结束跳变（玻璃外延误入伤害带）；hover 面板
  内容消失与矩形痕（玻璃带扩展）；JS stop() 停在原地不再瞬移端点
- Vulkan 验证层实例笔误（ppEnabledLayerNames），连带修复 image 描述符池
  缺 FREE_DESCRIPTOR_SET_BIT、destroyTexture 不等在途帧释放
- 弹框关闭遮罩不刷新；JS 动画 x/y 与 absTop 等布局标记双源错位；car
  null 节点解析；image 退出段错误；QuickJS 退出断言
- enable_testing() 移至顶层 CMakeLists；smoke.py 超时分支崩溃

# 0.0.0 — 2026-09-10
### 新增
- 通用液态玻璃 backdrop 模糊：ViewProps 新增 backdropBlur:float（像素；0=off 零路径）。
  任意元素就地模糊其下层内容作底色，半透明白/着色由既有 background 叠加（不新增 tint 字段）。
  - 阶段0 属性：props.cppm / types.cppm PropId / prop_meta 描述符+名字 / props_parser 解析，
    支持 setProperty/动画/readProperty（double→float）
  - 阶段1 录制：command.cppm BackdropBlurCmd（元素 rect + 物理 captureBox + 半径 + 圆角 +
    折射/高光 + 矩阵）、command_buffer replay、backend 纯虚 backdropBlur、graphics.cppm
    beginBackdropBlur（外扩 ceil(3σ) 与折射 clamp 统一在此烘焙）
  - 阶段4 后端实现：vulkan_backdrop_renderer（离屏 capture/pingA/pingB + 独立 offscreen pass +
    分离高斯 blurH/blurV 全屏 quad + composite 圆角 SDF，全部复用共享 VB/IB，同 ImageRenderer 行式）；
    VulkanBackend::backdropBlur = endRenderPass → draw → beginMainRenderPass → reapplyState → composite
  - 阶段5 通用接线：View::drawBackdropStage（backdropBlur>0 即发命令，置于 transform 之后/
    background 之前）；LayerView 复用留待后续
- 液态玻璃折射：ViewProps 新增 backdropRefraction:float（边缘折射偏移 px，0=off）与
  backdropSpecular:float（边缘 rim 高光 0..1）。composite shader 内以圆角 SDF 边缘带构造
  高度场/法线：法线方向偏移采样原始捕获图（capture，binding1）实现边缘弯折，rim^3×受光
  偏置加高光；内部仍为高斯磨砂（pingB）。全链路（PropId/元信息/解析/setProperty）同 backdropBlur。

### 修复（液态玻璃 v1 实现缺陷，均已在本次落地）
- **DEVICE_LOST（玻璃首帧必崩，验证层定位四因）**：
  非 clip 合成管线 pDepthStencilState=NULL 但主 pass 子通道带 DS 附件（非法用法，垃圾模板
  状态）→ 恒提供禁用态 DS 状态；canvasStencilImage 缺 TRANSFER_DST 用途位（帧首
  vkCmdClearDepthStencilImage 非法）→ 创建时补上；合成（静态模板管线）绑定后动态模板
  ref/mask 被失效，裁剪内后续文本绘制 UB → composite 后再 reapplyState；同帧多玻璃
  尺寸不同 → ensureTargets 中途销毁+reset 描述符池使已录制 draw 失效 → target 固定
  canvas/4 尺寸（换画布才重建，帧内零重分配），blit 到同位置子区域，合成 UV 简化为
  世界坐标/视口（push 常量回落 64B，cap 字段删除）
- 合成 SDF 坐标双重缩放：顶点误将世界坐标当 0..1 再乘 size → fragPos=inPosition 对齐 rect.slang
- 合成管线未开混合：覆盖写画布 → 改 SrcOver（SRC_ALPHA/ONE_MINUS_SRC_ALPHA，同 rect/image/glyph）
- 圆角从未生效：cornerRadius 硬编码 0 → 随命令下发（props.borderRadius）
- 合成域 = 3σ 外扩 rect 造成边缘一圈磨砂光晕 → 只画元素 frame，UV 由世界坐标映射捕获盒
  （capX/Y/W/H push 常量），任意仿射变换下精确；离屏/出界元素 clamp 后捕获域与合成 UV
  严格像素对应，不再错位
- σ 语义错（radius 被当 1/4 纹理 texel σ，实际模糊量 ≈4×props 值，捕获盒反而过小致边缘拉丝）→
  σ_texel = σ_screen/downsample，屏幕模糊量 = backdropBlur×渲染缩放；σ 封顶 64px
- 主 pass 中断重开清空 stencil（遮罩/裁剪内的玻璃不可见，且殃及后续 clipped 绘制）→
  renderpass depth/stencil 改 LOAD+ATTACHMENT initialLayout，beginFrame 帧首显式
  vkCmdClearDepthStencilImage 清一次；捕获盒 ∩ scissor（currentScissor 接线）
- 正确性策略 v1 落地：Graphics::backdropUsed() 帧标志 + LayerStack::drawAll 尾部判定 →
  全层 markAllDirty，下一帧整屏重绘（玻璃的背板依赖绘制序，增量帧不重录会残影）
  （注：该策略已随 2026-09-12 清单重构退役——伤害带内全 z 序重放天然覆盖，见 09-12 条目）

已知限制（v1）：祖先真圆角(stencil) clip 的捕获以物理 AABB∩scissor 近似，圆角边缘或有轻微 halo；
LayerView 背景（lp_）自身无玻璃（stripGenericBackground 关通用背景，玻璃走 drawBackdropStage）。
≥2 玻璃未做逐层离线缓存（每帧整屏重画 + 各自捕获），帧成本随玻璃数近似线性；后续 v2 再做伤害缓存。
模糊在 gamma 域进行（与引擎 UNORM+sRGB 色彩空间全局约定一致，保文字清晰）；折射采样同为 1/4 降采样图，
极精细内容边缘或稍软。

# 0.0.0 — 2026-09-06
### 修复
- 模态弹框内容在鼠标悬停时消失：08-23 将 onDraw 拆为 drawSelfContent/iterateChildren 后，
  “透传帧抑制自身绘制”依赖首个 save 的顺序；LayerView 先自行 save 再委托 View::onDraw 时，
  通用 ViewProps.background（全屏 frame）在透传帧仍被重画，盖住未被重画的干净子内容。
  → Layer 背景收敛为唯一来源 lp_.background：新增 LayerView::stripGenericBackground()
  于创建（element_parser Layer creator）与 applyLayerProps 中禁用通用自绘背景/边框/渐变/阴影；
  容器与 transparent（tooltip/toast）均改由 lp_.background 按 contentBounds 圆角绘制
- 模态遮罩在鼠标悬停时逐帧加深：遮罩原在首个 save 之前直绘，透传帧不被抑制、
  在持久单帧画布上逐帧 SrcOver 叠加变深并盖暗面板内容。
  → 将 mask 移入 onDraw 首个 save 域内：仅本层全量重绘帧绘制，透传帧不再叠加
说明：以上两条分别对应当前暂存的 layer_view.cpp onDraw 重构（mask 入首个 save 域 +
transparent 补画 lp 背景）与 stripGenericBackground 双解析收敛（cppm 声明 + cpp 实现/接入 +
element_parser creator 调用）。

## 0.0.0 — 2026-08-29
### 新增
- 排版缓存版本失效：TextLayoutResult.layoutEpoch + 全局 currentTextLayoutEpoch
  （matchesKey 内部比对，调用方零改动）
- 通用组件插件框架：新增 kwik.bridge.element_spec（ElementSpec + ElementRegistry），
  扩展组件经 ElementParser::registerExtension 一次性注册 creator/reconcileProps/
  attachHandlers/jsFactory；makeElementHelper 与 applyBindings 公开化供插件复用；
  reconcile 类型匹配改 canonicalTypeName(typeName()) 字符串比较，扩展类型无需
  新增 ElementType 枚举值即可复用旧 View
- 视频扩展组件 extensions/video：Video 元素 + VideoBackend 抽象（可插拔后端，
  默认 Null 后端出静态帧验证全链路），JS 工厂 Video({src/autoplay/loop/muted})
  + play/pause/seek 方法（按 id 查树定位 C++ 对象），经 registerVideoElement 自注册

### 重构
- ElementType 从 kwik.element.view 抽到独立模块 kwik.element.element_type，
  to_string / elementTypeFromString 由手写 switch/if 改为注册表查询
  （registerElementType + registerElementTypeAlias 别名）；
  枚举底层加宽 uint8→uint32，扩展类型经 registerExtensionType 运行时分配 id
  （>= 0x10000），实现「枚举级整数身份 + 可动态扩展」的统一类型体系
- G3D 组件迁移为可插拔扩展 extensions/g3d（kwik.ext.g3d，与 Video 同级别）：
  ElementType::G3D 枚举从核心删除，type() 改用 registerExtensionType("G3D")
  运行时分配扩展 id；核心移除 G3D 解析/JS 绑定/Element.cmake/fastgltf，
  新增 registerG3DElement() + KWIK_ENABLE_G3D 构件开关（fastgltf add_subdirectory
  随扩展块，关闭时完全不拉取/构建）；G3D 保留 eager __g3d_ptr（loadModel/addBox
  在树建立前调用），与 Video 的按 id 查树定位机制不同
- G2D 命令式 2D 绘制组件拆分为独立桥接模块 kwik.bridge.g2d（g2d.cppm/g2d.cpp）：
  注册逻辑从共享 bindings.cpp 收敛出新增 registerG2DElement()，由
  register_kwikui_module 显式调用（内置常驻式注册，显式调用制造强引用，
  防止静态库链接器丢弃对象文件），共享 bindings.cpp 不再内联 G2D 接线

### 修复
- 跨屏拖动（2K↔1K）文字错乱、需点击才恢复：画布缩放每帧跟随所在屏而文字
  dpi 仅 WM_SIZE 链路驱动 → 脱节。加 layoutEpoch 失效 + setDpiScale 幂等化
  + dpiScale() 访问器 + syncTextDpiScale() 每帧对齐 + handleResize 补
  markAllMeasureDirty/treeStructureChanged_
- 单字纵向怪动/模糊：尺寸与坐标统一物理 1:1 网格（(packed-2)/dpiScale、
  1/dpiScale，删除 1.0833×0.956≈3.5% 二次换算）；顶部对齐曾拟用
  ShapedGlyph.topOffset=(bitmap_top−bearingY)/dpiScale 修正位图与度量
  顶部之差，实测 LIGHT hinting 下二者恒等、机制从不生效
  → topOffset/bearing 字段、shaper/cache 赋值、drawTextCached 悬空接线
  一并删除（死机制，零行为变化）
- 去除 supersample_ 死字段：恒 1.0，仅冷启动（1K 屏）默认 2.0 绕过
  setDpiScale 造成 2x 栅格化 + NEAREST 错配 → 删除字段、pixelSize/s2l
  死变量，栅格化统一 round(fontSize*dpiScale)

## 0.0.0 — 2026-08-25
### 修复
- 嵌套增量重绘缺口：透传容器内部的干净后代被兄弟底图擦除后无人补录（设置页切换分区后图标消失）
  → iterateChildren 新增"擦除冲突晋升"——自身脏子级的整带擦除区覆盖到干净可见兄弟时，
  本帧复用首帧流程：容器一次底图 + s_suppressUnderlay 抑制 + 带内子级按 z 序只画内容；
  新增 markTreeIntersecting 预标记带内最深后代，补透传容器嵌套盲区。
  零新增状态；附带修复背景渐变被 navBg 擦成平色
- 设置页导航点击命中被无事件兄弟遮蔽：navItem 重构为 Flex 包裹 Image/Text（父子冒泡命中），
  高亮条置于 Flex 前，padding 改 CSS 序 [0,0,0,16]
- 按钮/导航点击后右/下边缘残留1px旧像素线：Vulkan 后端 scissor 用截断取整
  （int32_t），drawUnderlay 用 ceil 外扩——两者语义不对齐时 erase fill 被 scissor
  裁掉1列/行，LOAD_OP_LOAD 保留旧帧像素；修复：scissor 改 floor/ceil 与
  drawUnderlay 对齐（vulkan_backend.cpp beginFrame）；drawUnderlay 内新增
  transformRectAABB 浮点辅助，原 transformRect 改为调用后取整，保持 clip/clear
  语义不变

## 0.0.0 — 2026-08-23
### 新增
- 纯逻辑像素模型：px 属性统一为逻辑像素（DIP），布局空间恒定设计尺寸，
  渲染按显示器 DPI 缩放因子放大（画布物理尺寸、文字 setDpiScale、事件
  setContentTransform 同步换算）；跨屏拖动经 WM_DPICHANGED 以新缩放自动
  重建画布并整树重排，UI 物理大小跨屏保持一致

### 修复
- 窗口 resize 后渐变/半透明面板背景被擦成黑块（拖边框/最大化/跨屏均复现，
  热重载可恢复）：resize 时所有 frame 不变 → 整带重绘机制（needsLayoutRepaint_）
  不激活，各视图走裸脏路径各自 drawUnderlay 擦除，而 underlayColor() 跳过
  渐变背景祖先、回退根部暗色 → 渐变面板被底图擦黑
  → 新增 View::markAllLayoutRepaint()（递归置 needsLayoutRepaint_），
  handleResize 在 markAllDirty 后调用，强制父级整片一次底图+自身背景重绘、
  子级只画内容，与启动首帧/HMR 行为一致
- 切换 Tab 后激活项图标/文字背后出现暗色矩形（点击跟随选中项移动）：
  路径③增量重绘中，自身 drawUnderlay 冲底后遍历脏后代，脏后代再次执行各自
  drawUnderlay，underlayColor() 跳过半透明祖先回退根部不透明暗色，
  在半透明高亮底上凿出不透明暗块
  → 路径③ onDraw 前置 s_suppressUnderlay=true（与 needsLayoutRepaint_
  整带路径一致），脏后代改走既有③'分支只画内容
- setProp 字符串颜色与声明式构建表现不一致：命令式 Color 走残废版
  parseHexColor（仅 #RRGGBB 且强制不透明、非 hex 回退纯黑），
  "#FF6B3530" 变全亮橙、"transparent" 变不透明黑
  → view.cpp 改为委托 kwik.core.color_parser::parseColor（支持 #RRGGBBAA/
  命名色/rgba()，失败兜底透明），删除 parseHexColor；text.cpp 拦截 "color"
  写入 text_.textColor（原为静默无效桩）
- 点击容器内图标/文字无响应：Tap 合成始终携带 presetTarget（按下点最深命中
  节点），分发阶段① 对预设目标单发直递不走冒泡，叶子无 onClick 即吞事件
  → 阶段① 目标未消费时对 Tap/LongPress 沿祖先链补冒泡
  （Hover/Pointer/Pan 语义不变）
- 固定尺寸 StackIndex 切换后面板内容不更新：setIndex 仅改索引+标记脏，
  而 View::layout 的 onLayout 门为 moved||子节点测量标记，固定宽高容器
  切换两者皆否 → 子面板 frame 从未交换，新面板保持空 frame
  → setIndex 内对新活动面板补 measure 并直接调用自身 onLayout 立即重排
  （兑现头注释"手动 measure+layout"的设计意图），同步清除旧面板 frame
  消除幽灵命中
- 修复(StackIndex)：启动首帧非活跃面板子树被 View::onDraw 尾部脏门迭代无裁剪绘制的泄漏——面板根 frame 为空但子树坐标仍有效（窗口原点系），幽灵内容压在 SideNav 上；拆分 onDraw 为 drawSelfContent(自身装饰,save 不配对)+iterateChildren(脏门子迭代+尾部 restore)，StackIndex 改为只画自身装饰并独立裁剪呈现活动面板；子迭代新增零面积子树跳过加固
- 修复(View)：透传帧下干净兄弟强制规则误伤全页背景层——任一后代置脏时背景因 frame 包含 subDirty 被强制重绘，其路径③整带底图把无交集的干净兄弟全部擦空且无人补画（音乐页点 Tab 左区+音量条消失、残留面板底色）；新增背景层豁免并以 !dirty_ 门禁限定于透传帧，父级自身脏的原强制自愈逻辑保持不变

## 0.0.0 — 2026-08-22
### 重构：属性写入单一入口
- `setProperty` 收敛为基类非虚模板方法（字符串包装转发 + 命令式回声）；
  `setPropertyTyped` 成为唯一虚写入入口且为**纯赋值**；24 个组件删除平行
  字符串版实现，专有属性解析统一收敛到 typed handler（数值/布尔用宽容
  helper typedToFloat/typedToBool 兼容双形态）
- State 回声归口：新增 `View::echoBoundState`（仅命令式路径触发，规范化值取
  getProperty，按 typeHint 分派 setBool/setFloat/setString）；结构性消除
  setProp↔notify 循环风险，handler 内不再出现任何 State 写回语句
- 反向绑定上提基类：binding_/bindKey_/boundPropName_/boundTypeHint_ 统一存入
  View，`setBinding` 扩为四参 (binding, stateKey, propName, typeHint)，
  删除 ~12 个组件的重复成员与样板覆写
- ViewProps 通用属性字符串形态按描述符 reader 反推期望类型转换
  （double/Color/bool/Transform），替代旧 if-chain；非法数值由抛异常改为
  返回 false；x/y/scale 等描述符属性新增字符串可写能力

### 修复
- 透传域 no-op 泄漏导致重绘内容丢失（Switch 点击后消失、仅残留边缘线条）：
  命令缓冲扁平化后透传（path ②，仅子树脏）以 Graphics 状态标志 `noop` 实现，
  祖先 `save()` 置 noop=true、`restore()` 恢复；自脏视图（path ③）的
  `beginContent()` 仅清 `passThrough_` 未清 `noop`，且 `View::onDraw` 内部
  save/restore 对返回后 noop 已恢复为透传祖先的 true → 在 `View::onDraw` 之后
  绘制的内容（Switch 轨道/滑块、Button 等自绘组件）被 draw* 的 `noop` 检查丢弃，
  脏区只剩 `drawUnderlay` 底色 → 组件消失；首帧全树自脏、无透传祖先故正常
  → 修复：`Graphics::beginContent(false)`（正常录制域 path ③/①/③'）进入时强制
  `noop=false`，透传域（`beginContent(true)`）语义不变
- 主题 token 双缺陷叠加导致深色主题下文字不可见（car demo 状态栏文字全黑）：
  ① 时序缺陷——resolveThemeDefaults 原在 parseNode 子循环内逐节点调用，彼时深层
  节点祖先 parent_ 链尚未挂接完整，View::theme() 上溯中途 parent_==nullptr 回退
  defaultTheme()（浅色），仅 ThemeProvider 直接子节点取到正确主题，更深节点全部
  解析成浅色默认主题色（@primary→蓝而非主题橙）；② 覆写缺失——Text 与基类 View
  均无 resolveThemeDefaults 覆写，color:"@token" 存入 props.themeTokens 后从不
  解析，textColor 停留默认黑 → 修复：删除 parse 期逐子调用，新增静态
  resolveThemeTree 自底向上遍历整树，ElementParser::parse 树构建完成后统一调用
  一次（父链完整，theme() 可正确上溯最近 ThemeProvider）；Text 补
  resolveThemeDefaults 覆写（仅 themeTokens 含 "color" 时经 theme().resolveToken
  覆写 textColor，无 token 不改默认值）
- 自定义主题不生效，@token 全部解析成默认浅色主题（@primary 显示为蓝色）：
  theme() 包装用普通 JS 对象（class_id=1）存指针，解包却按 class_id=0 取回，
  恒不匹配永远返回 NULL → ThemeProvider 兜底 defaultTheme
  → 改用注册 QuickJS 类承载 ThemeData 指针，finalizer 顺带修复堆泄漏

## 0.0.0 — 2026-08-18
### 修复：
- SpinBox 数字底部裁剪：内部 Input padding 参数顺序写反（`EdgeInsets{0,12,0,10}`
  应为 `{12,0,10,0}`），垂直 22px padding 吃掉输入框可用高度 → 文字底部被裁剪，
  水平 12/10 内缩随之丢失 → 修正参数顺序
- 增量更新"值推进但显示卡死"：View::draw 的 `needsLayoutRepaint_` 整带重绘路径
  提前 return 且未清 `subtreeDirty_`，残留脏标记使后续 `markDirty` 冒泡在中间节点
  提前停止、root 不脏 → `renderFrame` 不触发，表现为数值内部已推进（点其他组件才
  刷新出新值）→ 补 `subtreeDirty_=false`
- SpinBox 跟随显示 Text 更新冲突：`setProp` 命令式写入与 rebuild 模板字符串重求值
  （`→ ${form.count}`）双写 `text_` 竞态，只更新一次/闪回旧值 → 改用 ref() 绑定
  独立 display State，走增量绑定单一路径

## 0.0.0 — 2026-08-16
### 新增：
- GPU transform 统一变换：transform: "tx,ty,rot,scale"（位移/旋转/缩放，均绕中心，替换独立 scale 属性）
- Transform2D 矩阵下沉：rect/triangle/glyph/image 顶点 shader 加矩阵，push constant 扩展
- rotate 可动画（PropId::rotate）
- 背景渐变（linear/radial）：gradient 属性 "linear <角度> <色0> <色1>" / "radial <色0> <色1>"，
  rect.slang SDF 加 drawMode 4/5 渐变分支（push constant 120→128，复用 shadowOffset + gradientVec），
  仅基础 View 生效（Button 等自绘背景组件暂不适用）
- 隐式 transition：transitionDuration 属性（秒，默认 0=关闭）；ref(state,key) 增量更新
  对可补间视觉属性自动补间（double/Color/EdgeInsets），布局属性与 flip 型直接跳变，
  打断续插平滑；仅 ref 绑定触发（setProp/初始解析不触发），需 view 非空 id
- rotate/translateY 独立属性（原仅 transform 字符串），支持 ref 绑定与自动补间
- flexWrap：Flex 多行换行（"wrap"/"nowrap"，默认 nowrap）。子项主轴累计超过容器
  剩余空间自动换行，行间间距 = gap；每行独立 flexGrow/justifyContent/alignItems
  （stretch 换行时基准 = 行区，单行 = 整个 content，兼容旧行为）。demo：test/ui/flex_wrap.js
- 百分比尺寸：width/height 支持 "50%" 字符串（基准 = 父容器 content，约束有界才解析，
  父自适应回退内容自适应，CSS 同款；仅 View/Flex 自身，Grid/List/ScrollView 容器
  不受限，其子项在有界 cell/视口下自动生效）
- 文本排版：Text 自动换行与流式排版 —— wordWrap（字符级断行 + \n 硬换行）、
  maxLines（最大行数，超出截断）+ ellipsis（行尾补 "…" U+2026，layout 层 truncated 标记、
  element 层按 clusterEnd 截断重排）、lineHeight（固定行高，0=自动 fontSize*1.4）、
  verticalAlign（top/center/bottom，padding 内内容区对齐）、textAlign:"justify"
  （两端对齐：空格词间拉伸 / 纯 CJK 字间均分，末行与硬断行不拉伸）。
  demo：test/ui/text_flow.js（example.exe textflow）
- Text 支持通用 ViewProps：background/borderRadius/border/padding 渲染 + width/height
  含百分比（"100%" 满宽时 center/right 对齐可见）
- Text 背景/边框不渲染：Text::onDraw 覆写后未调用 View::onDraw，background/圆角/渐变
  从不绘制（带背景的 Text demo 全空白）→ 先调 View::onDraw 再绘制文字
- Text 增量 textColor/fontSize 失效：prop_meta writer 为空占位，Text::setPropertyTyped
  原只处理 "text" → 补 textColor/fontSize 分支（含 layoutResult_.reset + requestLayout）
- 文本排版缓存误命中：matchesKey 缺 align/fontWeight/fontStyle/lineSpacing/lineHeight/
  maxLines，改对齐/字重不重排版 → TextLayoutResult 缓存标识区补齐字段 + layout 入口填充
- Text 百分比宽/高度不生效：onMeasure 仅认 props.width（px），"100%" 走 widthPct 被忽略
  → 改用 View::resolveEffectiveSize 统一换算，textAlign center/right 才有对齐空间；
  顺带修复多行 glyph.y 行局部坐标扁平绘制会行重叠的隐患（Text 复用 TextArea 逐行
  translate 渲染模式）
- SDF 圆环管线 Graphics::fillRing（triangle.slang gradMode==2）：每环 6 顶点 1 quad，
  fragment 像素级精确圆+渐变+端帽（平头=角度软边/圆头=端帽圆盘），fwidth AA 下限 0.75px；
  FillRingCmd/backend.fillRing/TriangleRenderer::drawRing（PushConstants 128B）
- ProgressRing 圆环进度组件：双层双环 SDF、沿弧渐变、两端圆头、支持全圆/270°/180°、
  value ref 双向绑定；中央数值由子组件组合
- Chart type:"gauge" 仪表盘：轨道/阈值分段/指示弧/刻度全走 SDF 圆环；labelEvery 每刻度显示值、
  trackRatio/innerRatio 带宽可调；归零无残留、内外环同心对齐、指示弧平头端帽
- gauge 指针模式（pointer:true）：指示弧替换为指针+hub，4 造型
  （triangle/torpedo/counterweight/blade），fillPath 凸多边形+edgeMask 解析 AA，
  hub 用 drawRoundedRect 正圆；改值扫动动画、归零落 min 角
- gauge 中央数值移除内置 unit，由子组件组合（值+单位同行/附加信息）

### 修复：
- Button 点击缩放锚点错误（Graphics::scale 前置/后乘混用 → 绕屏幕原点而非按钮中心，已改为后乘 M·S）——若已实施
- clip scissor 用逻辑坐标导致底部/右侧内容被裁（改物理 AABB）
- 父组件刷新（动画/直写）时子节点文字消失：父自身重绘 drawUnderlay 擦底图后相交的干净
  子节点未跟随重绘（View::draw 入口按子节点自身脏标记早退）→ subDirty 并入父重绘区域，
  overlaps 子节点 markAllDirty 后重绘
- width/height 传百分比字符串时布局内容不显示：PropsExtractor::get 对 "50%" 返回
  true 且 toFloat()=NaN，NaN 写入 ViewProps.width 沿布局链传播（wrap 判定恒 false、
  子项尺寸全 NaN）→ parseViewProps 先 isString 拦截百分比（存 widthPct/heightPct）
  再数字解析，resolveEffectiveSize 增 isfinite 防御
- Text 排版属性增量绑定失效：setPropertyTyped 原只处理 text/textColor/fontSize，
  wordWrap/maxLines/ellipsis/lineHeight/verticalAlign/textAlign/fontWeight/fontStyle/
  fontFamily 经 ref(state) 绑定或 setProp 时静默无效（View 基类 propIdFromName 不识别）
  → 补全 9 个分支：尺寸相关属性 reset 排版缓存 + requestLayout，
  textAlign/verticalAlign 仅重排/重绘（matchesKey 已含缓存标识自动命中）
- TextArea 结构刷新（reconcile）专有属性不更新：reconcile switch 缺 TextArea 分支，
  value/placeholder/fontSize/rows/textColor 等在 JS 重渲染时保持旧值 → 新增
  applyTextAreaProps（重置 text_/排版结果 + markDirty/requestLayout）
  并接入 reconcile 分支（parseTextAreaProps）

## 0.0.0 — 2026-08-15
### 新增
- Chart 图表组件：饼图/柱状图/折线图三合一（type 切换）
  - series 数据系列（label/data/color/visible），duration 入场动画（smoothstep 缓动）
  - 饼图：扇区占比展开 + 百分比标签 + 扇区细缝；柱状图：分组柱高生长 + 柱顶数值；
    折线图：多系列折线 + 数据点 + x 轴分类
  - showGrid 水平网格线 + y 轴数值刻度；showLabels 数据/分类标签；showLegend 顶部图例
  - demo：test/ui/chart.js（example.exe chart）

### 修复
- 折线描边锯齿/错位/一节节：弃三角剖分 strokePath，改用 SDF 胶囊（点到线段距离
  + fwidth 抗锯齿 + round cap 构成 round join，对齐 EUI-NEO polygon 做法）
- 饼图扇形圆心空白：Path::moveTo 不 push 顶点 + arc 检测无 open contour 自行 moveTo，
  导致 closePath 只围出弓形；drawPie 显式 lineTo 弧起点纳入圆心
- 图例色块与文字未对齐/重叠：drawLabel 居中制下 cy 对齐色块中心 + cx 左对齐留 6px
- 图表图形在增量动画帧不显示：数据绘制位于基类 save/restore 之后，处于
  passThrough(noop) 域被 injectionMode_ 抑制；外包 save/restore 恢复录制
- triangle 管线解析覆盖率 AA：以 barycentric × 边高 h 得到精确有符号距离，
  再用 smoothstep(-0.5, 0.5, dist) 计算正确覆盖率（边上=0.5），修复饼图扇区/描边
  边缘锯齿与 fwidth 量化阶梯、内缩 0.5px 偏移

### 架构
- 渲染管线去层树扁平化：删除 LayerTreeBuilder / Layer / SceneBuilder / DrawList 四层，
  新增 CommandBuffer 扁平命令流（Graphics 唯一录制器，直接构造 DrawCommand 并 append；
  渲染线程 replay 解析执行），消除"每图元 8 处机械转发"的冗余
- 三缓冲复用对象从 Layer 树换成 CommandBuffer：currentCommandBuffer 惰性分配 +
  reset 复用命令流/顶点流内存；handleResize 置空后下次自动重分配（修复 resize 后
  点击闪退）
- clip 由 PushClip/PopClip 状态命令承载；transform/opacity 仍由 Graphics CPU 烘焙
- 命令流新增 DrawSegmentCmd（折线 SDF 胶囊），删除 pushTransform/setGlobalAlpha
  （transform/opacity 已烘焙无调用方）

## 0.0.0 — 2026-08-13
### 新增
- DateTimePicker 日期/时间/日期时间选择器组件：单组件 + mode 属性 ("date"/"time"/"datetime")
  - 三形态：date 月份翻页+6×7 日历网格；time 时分两列滚轮（5 行可见，上下横线夹选中行，
    选中行字号+4 + 主题蓝）；datetime 日历左 + 时间滚轮右并排
  - pending 暂存模型：点日期/调滚轮只改 pending，点[确认]才提交并 onChange；
    [今天]仅跳月份不改 pending；点外部/ESC = cancel 丢弃 pending + 关闭
  - value ISO 格式：date "YYYY-MM-DD" / time "HH:MM" / datetime "YYYY-MM-DD HH:MM"
  - 月份翻页 ‹› 跨年自动回绕；今日格蓝色小圆点提示；6×7 网格前导/尾随补非当月日期置灰
  - ref(state,key) 双向绑定 + getProp/setProp 命令式 API；onChange { value: string }
  - 架构对齐 Dropdown：CalendarView 浮层经 LayerStack 接管，全屏 hitTest 吞点击
  - 脏标记关键点：pending 变化必须 CalendarView::markDirty()（this）触发本层重绘
    （修复点日期不立即高亮、点今天不跳转的根因）
  - resolveThemeDefaults 默认 borderColor=outline + borderWidth=1（修复非 date 模式无边框）
  - reconcileNode 补 DateTimePicker case（applyDateTimePickerProps，优于 Dropdown 的 default-fallthrough）
  - 本地格里高利历（Zeller 公式算 1 号星期几，周一首列），不依赖 <chrono> 日历
  - demo：test/ui/datepicker.js（example.exe datepicker）

## 0.0.0 — 2026-08-13
### 新增
- Keyboard 虚拟键盘（OSK）组件：嵌入式/触屏软键盘，LayerStack 浮层 dock 底部
  - 三布局：text（全字母 + shift 粘滞大写 + space/enter）/ number / symbol，`123`/`abc` 互切
  - 输入与物理键盘同路径：按键合成 RawEvent{device=Keyboard} 经 rawEventInjector →
    feedRawEvent → KeyboardHandler → focused 控件消费，退格/光标/中文/emoji 语义全对
  - onKey 旁路回调：JS 经 e={value, charCode, keyCode} 感知每次按键（不干预自动注入）
  - 失焦自动关闭：FocusChangeHook 广播焦点变化，焦点离开文本输入框 → 键盘自动隐藏
  - FocusManager 不抢 Layer 焦点：命中浮层节点（isLayerNode）跳过焦点切换，
    修复点键盘键清空 Input 焦点导致注入无目标的 bug
  - 绘制/命中自管：hitTest 返 this + onEvent(Tap) 坐标逆算键；shiftSticky_ 内部维护
  - demo：test/ui/keyboard.js（example.exe keyboard）

### 修复
- 关闭窗口停顿：树析构时 Keyboard（Layer）deactivate() 访问 LayerStack.base() 悬空指针
  → ~Application 先 LayerStack::clear() + setBase(nullptr)，与 HMR 关闭路径对齐

## 0.0.0 — 2026-08-12
### 新增
- LazyList 虚拟化滚动列表组件（大数据集窗口 diff，固定/可变行高双模式）
  - 数据驱动：`items` + `itemBuilder(item, index)` 回调按需建行，经
    `ElementParser::parseNode` 建与主树同构的 C++ View（ref/State/事件可用）
  - 固定模式（itemHeight/itemWidth>0）→ O(1) 定位零测量；可变模式 →
    estimatedItemSize 兜底 + 实测长度缓存 + 前缀和，滚动收敛
  - 行节点 LazyListRow 借根（drawnElsewhere_）：base 循环跳过，绘制/命中由
    LazyList 自身在 clip+translate 内自管，杜绝未裁剪鬼影行
  - LazyListSource 抽象接口隔离 JS 引擎；工厂由 kwik.bridge.bindings 在
    register_kwikui_module 显式注册（替代静态初始化——后者因无引用对象文件
    被链接器丢弃）
  - header/footer 固定、divider 分割线、overscan 预构建、direction 主轴
  - reconcile：LazyList case 走 applyLazyListProps + takeHeader/takeFooter
    重建 + setDataSource；children 替换豁免（虚拟行不可被 JS children 覆盖）
  - demo：test/ui/lazylist.js（example.exe lazylist）

### 修复
- LazyList 行内子节点（Text 等）不绘制：drawForced 只保证行自身录制，内部
  子节点绘制仍走 dirty 判断；item 由 itemBuilder 在布局期创建、错过树级
  markAllDirty → LazyListRow::onDraw 内对内容子树 markAllDirty 保证恒重绘
- LazyList 无法滚动：updateWindow 用 children.insert/push_back 直插行节点
  未走 addChild，parent_ 恒 nullptr → 滚轮事件沿 Text→item→row→nullptr 找不到
  scrollable 祖先 → 改用 addChild（设置 parent_）追加 + 按 rowIndex 稳定排序
  恢复升序
- LazyList 尾循环空洞：头部补行改 addChild 追加后，原起点 windowStart_+size
  会跳索引，改为 start+size（数学上恒等正确续接点）
- LazyList 行内容主题/底色错误：parent_ 断裂导致 underlayColor()/theme()
  上溯失败（同根因修复）
- View::layout 越界：onLayout 内增删子节点（LazyList 窗口 diff）使快照旧 children
  数与现数不符，oldChildFrames[i] 越界 → 取 min 上限对比，数量变化视为位移触发
  整区重绘（数据源恢复前因 children 恒空未触发，潜伏 UB）
- LazyList 数据源工厂静态注册被链接器丢弃：kwik.bridge.js_lazy_list_source
  无人 import，其对象文件在静态库函数粒度链接下被丢弃，registerLazyListSourceFactory
  从不执行 → 改由 bindings.cpp 显式注册 + import 该模块强制链接
- 模块可见性：js_lazy_list_source.cppm / element_parser.cppm 覆写签名引用的
  View / LazyListSource 所在模块未直接 import（模块 import 不外传）→ 补显式 import
- takeHeader/takeFooter 返回 unique_ptr 误用 auto* 绑定 → auto 接住 + get() 传 unbind

### 变更
- 组件选型：List = 静态堆叠布局；LazyList = 大数据虚拟化；
  ScrollView = 通用滚动视口（已有，明确分工文档）

## 0.0.0 — 2026-08-10
### 新增
- TreeMenu 组件：展开式树面板，多选父子级联 + 半选态（indeterminate）+ 展开/折叠，
  滚动复用 ScrollView（继承裁剪视口/滚动条/滚轮）
  - 数据：nodes 嵌套数组（key/title/icon/checked/expanded/children），JSValue 递归解析
  - 可见行：DFS 扁平化 → TreeRowView 行控件（缩进 + 箭头 ▶/▼ + 勾选框 ✓/半选 + 图标 + 标签）
  - 交互：勾选框=级联勾选；行其余区域=展开/折叠；行悬停高亮
  - 属性：getProp/setProp 支持 checked（逗号集合）；onChange 回传 { checked: string[], count }

## 0.0.0 — 2026-08-09
### 新增
- G3D 组件：addBox / addSphere / addPlane 支持位置参数 tx/ty/tz（默认 0），物体可分开放置
- G3D 坐标轴：setShowAxes / showAxes（默认显示，X红 / Y绿 / Z蓝，世界原点三轴）
- G3D mesh 视口=元素矩形：3D 内容渲染在元素矩形内，不再全屏居中
- ScrollView 组件：通用滚动视口（CSS overflow:auto 等价物），不干预子节点布局，
  内容尺寸 = 子节点包围盒并集，裁剪视口 + 比例滚动条
  - 方向 vertical/horizontal/both，子节点测量约束按方向（vertical 宽有界高无界等）
  - 滚动条：比例滑块（最小 24px），拖拽 1:1 跟随 + 点轨道跳转
  - 滚轮经事件阶段② applyScroll 单次应用，不消费 onEvent(Scroll)（避免 List 双应用）

### 变更
- Dropdown 菜单 Layer 化：菜单从 inline onDraw 绘制改为独立浮层层节点 MenuView
  注册进 LayerStack（src/element/dropdown.cpp 同文件实现，模块接口不暴露）
  - 移除 z=100 提升 hack，菜单恒绘制在 View 树最上层，不被祖先裁剪
  - 修复：被覆盖兄弟重绘擦菜单、跨父级溢出、点外部无法关闭、展开推挤布局等问题
  - 点外部 / 点触发区点击被菜单层吞下并关闭（原生 select 行为）

### 修复
- Dropdown 菜单滚动过慢且方向反转：滚轮 delta（WHEEL_DELTA/120=1.0）裸加仅 1px/格，
  改为乘以 -itemHeight（一格滚动一项，对齐 ListLayout kFactor 体感），方向与原生菜单一致

## 0.0.0 — 2026-08-05
### 新增
- Layer 统一浮层组件（替代 Dialog/Tip）
- 双模式自动切换：容器模式（width>0 || height>0 || anchor 非空）在 contentBounds
容器内布局；自由模式全屏层、children x/y 自由定位
- modal 遮罩 + 阻断、transparent 全穿透、maskClosable 可配置点遮罩关闭
- 定位：视口 9 锚点 + anchor 锚定（out-top/bottom/left/right/center）
- active（别名 open）由 JS 控制，支持 setProp / ref 双向绑定 / reconcile 同步
- LayerStack 多图层架构（全局单例，同 CoreTimer 模式）
- 绘制顺序：base → 逐层底→顶；事件命中：顶→底再回退 base
- 跨层脏协调：下层脏区 ∩ 上层 bounds → forceLocalDirty 强制上层重绘
- RootView 完全不知 LayerStack 存在，rootview ↔ layer 循环依赖根除，后端零改动
- reconcile 支持 LayerView：applyLayerProps 整体覆盖 LayerProps，active 状态迁移
内部走 activate/deactivate（element_parser 复用路径）

### 删除
- Dialog / Tip 组件（类、props、JS 绑定、解析、CMake 注册全部移除）

### 修复
- 弹框激活时 base 内容不显示：activate 对 base 递归 markAllDirty，
半透明遮罩可正确"暗化"当前帧 base（三缓冲 + LOAD_OP_LOAD 下）
- 关闭后遮罩残留：deactivate 对称 base->markAllDirty，②态 passThrough 不再残留遮罩色
- 点遮罩关闭弹框后 Tap 穿透命中底层按钮：feedRawEvent 事件顺序修正
（Down 先 pointerTracker.update 缓存 pressTarget 再 gestureRecognizer.process；
Move/Up/Cancel 保持 process 先 update 后）——首次 Down 无法缓存 pressTarget、
update 强制清空导致 dispatch 走阶段③ hitTest 的根因修复
- 非模态 Layer 空区穿透 base：hitTest 仅 modal 拦截，容器空区返回 null
- Layer 测量固定全屏：onMeasure 无视挂载点父约束，保证挂任意节点结果一致
- 关闭态递归清脏：clearAllDirtySubtree（含子树）防脏标记卡死
- 子节点布局数组动态化：childHeights 定长数组 64 → std::vector，消除截断上限

## [0.0.0] — 2026-08-02

### 架构
- A1 解耦: element/layout 层与 QuickJS 完全解耦（无例外）
  - StateBinding 抽象接口下移 kwik.core.binding (L0 层),
    engine 侧仅留 JSStateBinding 实现 (JSStateBinding + createJSBinding 工厂)
  - ViewEventHandlers 去 JSValue 化, 回调槽位改为引擎中立的 std::function
    (PointerArgs / ChangeArgs / RowArgs)
  - 新增 kwik.bridge.event_adapter: JS 事件对象构造 / JS_Call / 异常处理集中一处,
    组件 fire* 只调 handlers 槽位 (JS 事件契约按 ElementType 分派)
  - 11 个组件 + RadioGroup 的 fire* 改为引擎中立调用
  - kwik_element 不再链接 kwik_engine / qjs (element 层零 JS)
  - 删除死代码 View::getJSContext()
- P4 Table 解耦: 数据源抽象
  - 新增 TableDataSource 抽象接口 (modules/element/table_data_source.cppm)
  - 新增 JsTableDataSource (src/bridge/js_table_data_source.cpp),
    原 table.cpp 全部 JS 调用收敛于此
  - onRowClick 回归 ViewEventHandlers 通用 std::function 槽位 (RowArgs),
    adapter 现场经 rowValueAt 构造 { index, row }
  - Table::setData/dataSource() 替代 setJSData; drawHeader 删除未用的 JSContext 参数;
    getProperty("rowCount") 由恒 "0" 桩改为真实行数
- 命名统一与收尾
  - 数据源模块改名消除同 basename 冲突:
    kwik.element.table_data_source (接口) / kwik.bridge.js_table_data_source (实现)
  - 清理 15 处残留 import kwik.engine.* 与 8 处 quickjs.h include
  - 补显式 #include <cstdint>/<cstddef>: 全局整型/size_t 原经 quickjs.h 传递,
    解耦后改为显式引入 (涉及 13 个 element/layout 文件)
  - progressbar 补 import kwik.core.binding (setBinding 覆写需 StateBinding)
  - 修正 5 处过时注释 (handlers.ctx / setRowClickHandler / ViewEventHandlers::bind 等)

### 修复
- Channel 帧合并 JSValue 泄漏 — merged_ 清空前释放上一帧残留 data（flush 步骤①），
  resolveCall 释放 dataToJS 生成的参数值（QuickJS JS_Call 不接管参数）
- js_state_update atom 双重释放（use-after-free）— 阶段①不再逐键 JS_FreeAtom，
  改为在 js_free(tab) 前统一释放全部 atom，消除阶段②复用已释放 atom
- Image 纹理 descriptor 池耗尽 — vkAllocateDescriptorSets 增加 OUT_OF_POOL_MEMORY
  检测（重置池后重试），destroyTexture 补 vkFreeDescriptorSets 归还 descSet
- Input / TextArea onChange 异常污染 — fireChange 检查 JS_Call 返回值 JS_IsException(ret)，
  取走并释放异常，避免上下文长期挂异常
- FlexLayout flexGrow 溢出 — totalFixed 改为计入弹性子项自然尺寸，
  弹性子项不再"自然尺寸 + 剩余份额"双份分配
- FlexLayout CrossAlign::Stretch 首帧主轴尺寸错误 — 改用 info.mainSz 替代
  陈旧的 frame.width/height（首帧为 0）
- FlexLayout CrossAlign::End 缺 crossMargin0 — 与 Start/Center 对齐补底部偏移
- View 字符串 setProperty("width"/"height") 不触发重排 — 补 requestLayout()
- ListLayout header/footer 首帧高度为 0 — onMeasure 缓存测量结果，
  headerHeight/footerHeight 与 onLayout 改用缓存值
- Vulkan scissor 负尺寸溢出 — ClipManager 先 clamp float 再转 uint32,
  负宽高不再变巨大正数 (原先转 uint32 导致 vkCmdSetScissor 溢出报错)
- 布局位移后相邻视图底图互洗 (白角/遮挡/内容消失) — 新增"父级区域重绘":
  - View::layout 检测子视图位移 → needsLayoutRepaint_ + markAllDirty
  - draw 顶部区域块: 整片区域一次底图 + s_suppressUnderlay 下子视图只画内容
  - ③态 增加 s_suppressUnderlay 分支 (区域重绘内不再各自底图)
- StackIndex 越界 index 坍缩为 0 尺寸, 不再撑爆布局

### 新增
- flexShrink 属性 — 容器主轴溢出时按 flexShrink 权重收缩子项（默认 0 不收缩）
- StackIndex 组件 — 按索引切换的面板容器
  - children 按索引对应面板, 只显示 index 指向的那一个 (参照 Tabs 内容面板模式)
  - 尺寸跟随选中面板; index 越界/负数 → 隐藏所有面板 (不占布局空间)
  - onChange 回传 { index }; getProp/setProp 读写 index (无 State 双向绑定)
  - 注册链路: props/parse/bindings/element_parser/ElementType 枚举/CMake/event_adapter
  - demo: test/ui/stackindex.js (example.exe stackindex)

## [0.0.0] — 2026-08-01

### 新增
- 增量布局系统 — 布局从整树 measure+layout 改为按脏路径增量测量/布局
- View::measure() 双槽测量缓存：内容测量相位（contentSize_/lastContentC_）与布局相位（layoutSize_/lastLayoutC_）独立缓存；内容/子树未变且约束一致 → 复用尺寸短路，不再递归下探
- View::layout() 增量门控：frame 差异检测 moved → markDirty()；直接子节点存在 needsMeasure_/subtreeMeasure_ 才调用 onLayout() 重排子树
- requestLayout() 沿父链冒泡 needsMeasure_ + subtreeMeasure_；测量标志在 layout() 末段统一清除
- Constraints 新增 operator==，支撑测量缓存命中判断
- rebuildTree / resize 兜底：markAllMeasureDirty() 强制全量重测、markAllDirty() 强制全量重录
- 主循环每帧检测 hasLayoutRequest() → relayoutTree()（内容相位 + 布局相位两遍）；动画期间 hasLayoutAnimation() 全量 relayout 兜底
### 变更
- 绘制管线改为"画布即缓存" — 移除 View 级 DrawList 缓存注入通道与 DirtyTracker 脏矩形追踪器
- View::draw 三态：① 干净 → 零操作（画布即缓存）；② 仅子树脏 → 透传（自身绘制 no-op，子内容直挂上级容器）；③ 自身脏 → 脏区底图重建（lastPaintBounds_ ∪ 本次 bounds）后重录自身 + 脏子树
- markDirty() 沿父链冒泡 subtreeDirty_，干净子树整棵跳过
- drawUnderlay() 以最近不透明祖先底色填充脏区，覆盖持久画布（LOAD_OP_LOAD）上的残留旧像素
- applyAnimationFrame() 统一增量入口：先 markDirty()，布局属性（layoutAffecting）再 requestLayout()
- Text::setPropertyTyped("text") 文字变更 → markDirty() + requestLayout()（增量路径下文字尺寸变化必须触发 relayout）
- Application 层以 dirtyRect_ 累加器替代 DirtyTracker；markDirtyDeferred() 统一改为 markDirty()
### 修复
- 多次点击按钮后 lastText 文字重复/叠影
- 根因：布局阶段在 measure() 内过早清除 needsMeasure_/subtreeMeasure_，父节点 layout() 的 childChanged 读到已清零标志 → onLayout() 被跳过 → 文字子节点 frame 停留旧宽度 → 新文字墨迹溢出陈旧 frame，底图覆盖区（旧∪新 frame）盖不住溢出的旧墨迹 → 逐次点击累积叠影
- 修复：清除测量标志从 measure() 移至 layout() 末段，childChanged 判据真实，子节点尺寸变化必触发父节点重排 → frame 更新 → 底图覆盖完整范围
### 移除
- DirtyTracker 类、View::setTracker、View 级 cachedDrawList_ 跨帧注入通道、markDirtyDeferred()

## [0.0.0] — 2026-07-27

## 变更
- 着色器代码由 GLSL 切换到 Slang
- shaders/ 下 glyph / image / rect / triangle 四个 shader 迁移为 Slang（.slang）源码
- 新增 cmake/modules/Shaders.cmake 统一编译嵌入流程，Render.cmake 精简
- 删除 compile_shaders.bat / gen_spv_header.ps1 旧编译脚本

## [0.0.0] — 2026-07-26

### 变更
- GPU 增量渲染 — canvas→swapchain 拷贝从全屏改为脏区增量拷贝
- accumulatedDirtyRects_ 按 swapchain image 累积脏区，vkCmdCopyImage 只传输脏区子区域
- 首帧或 resize 后新 swapchain image（layout UNDEFINED）强制全量拷贝；累积脏区面积超过屏幕 65% 回退全量
- swapchainImageLayouts_ 追踪每个 swapchain image 布局（present→transfer），避免 barrier 用 UNDEFINED 丢内容

### 修复
- 增量渲染后 resize 导致 VK 布局错误
- canvas 与 swapchain 屏障拆分：canvas 用同 layout 访问屏障，swapchain 布局转换单独用 TOP_OF_PIPE 满足 UNDEFINED 布局规范要求

## [0.0.0] — 2026-07-26

### 变更
- 文字渲染管线优化 — 提升 1k（96 DPI）屏幕文字清晰度
  - 图集采样器 `VK_FILTER_LINEAR` → `VK_FILTER_NEAREST`，消除 1∶1 像素映射下的双线性模糊
  - 混合模式从双源 `SRC1_COLOR` 改为标准 `SRC_ALPHA / ONE_MINUS_SRC_ALPHA`，
    片元着色器输出 `outColor = vec4(pc.color.rgb, pc.color.a * alpha)`
  - 移除 `+0.5f / -0.5f` half-texel UV 偏移，UV 直接映射内容像素边界
  - 移除 `discard` 指令，消除零覆盖像素的过早裁剪
  - 超采样固定为 1x（`setDpiScale` 中 `supersample_ = 2.0f → 1.0f`），
    NEAREST 下 1∶1 像素映射无需超采样
  - 字形位置/尺寸应用 `std::round()` 对齐整数像素网格（`graphics.cpp:drawTextCached`）
- Gamma 校正 — 修复 1k 屏幕文字边缘偏暗/阴影问题
  - Rec. 709 亮度系数计算 gamma 补偿量：`textContrast = 1.0 + luma * 1.2`
  - 片元着色器应用 `pow(alpha, 1.0 / textContrast)` 校正 FreeType 线性覆盖率

## [0.0.0] — 2026-07-25

### 新增
- 字节码编译管道
  - `Bytecode.cmake` — `kwik_js(TARGET [ENTRY path])` CMake 函数，自动编译应用 JS 为字节码
  - `tools/compile_js_bundle.cpp` — JS→bytecode 头文件编译工具，递归编译所有 import 依赖
  - `include/kwik/bytecode_module.h` — `BytecodeModule` 公共类型，库和生成代码共享
  - `include/kwik/app_js.h` — `kwik_register_app_js()` 注册 API
  - 自动生成 `js_bytecode.h`（字节码 C 数组）+ `kwik_js_reg.cpp`（静态初始化注册）
  - `IS_DEV_BUILD` 宏自动注入：Debug=1（文件系统+热重载），Release=0（嵌入式字节码）
- `examples/external` 示例工程完整字节码集成
  - `kwik_js()` 调用 + `#if IS_DEV_BUILD` 双模式切换
  - Debug 构建：文件系统加载 JS + 热重载
  - Release 构建：嵌入式字节码，单二进制部署
- SDK 安装完善
  - `include/kwik/` 头文件（`app_js.h` / `bytecode_module.h`）安装到 SDK
  - `qjs-libc` 静态库安装
  - `Bytecode.cmake` 安装到 `share/cmake/kwik-ui/`，`find_package` 后自动提供 `kwik_js()` 函数
  - `KwiKUIConfig.cmake.in` 增加 `include/kwik` 包含路径

## [0.0.0] — 2026-07-23

### 新增
- 主题 token 系统 — 通过 `@` 前缀引用主题色值
  - `ThemeProvider` 注入节点，子树共享主题
  - `theme()` 函数创建主题数据（亮/暗模式 + 12 色 token）
  - 所有颜色属性（background / color / borderColor 等）支持 `@` 引用
  - `extractThemeTokens()` 统一扫描 JS props 中的 `@` token，
    修复组件专有属性（如 Button color）引用主题不生效的问题

## [0.0.0] — 2026-07-21

### 变更
- 文字渲染管线重构 — LCD 子像素 bitmap atlas 方案存在原理性缺陷，统一为纯灰度渲染
  - 移除 `TextRenderMode` 枚举、LCD 着色器分支、gamma 校正逻辑、
    `FT_LCD_FILTER_H` 依赖、`TextCache::clear()` 方法
  - 栅格化: `FT_RENDER_MODE_NORMAL` → R8 单通道 atlas → LINEAR 采样 → 标准 alpha 混合
  - `FT_LOAD_TARGET_LIGHT` 替代默认 hinting，禁用 stem darkening，笔画比例更均匀
- 图集格式 RGBA8 → R8 单通道，4x 空间节省抵消超采的内存代价
- GPU 图集从单层 2D 纹理发为二维数组纹理 `VK_IMAGE_VIEW_TYPE_2D_ARRAY`
  - 16 层每层对应一个逻辑页，物理隔离消除跨页覆盖闪动
  - `GlyphPushConstants` 新增 `pageIndex` 字段（60→64 字节），`sampler2D→sampler2DArray`，
    `DrawGlyphCmd`/`ShapedGlyph`/`UploadJob` 全部追加 `pageIndex`
  - 上传管线 `VkBufferImageCopy::baseArrayLayer` 指向目标层
- 2x 超采样 — `FT_Set_Pixel_Sizes` 使用 `fontSize × dpiScale × supersample_` 栅格化，
  quad 尺寸除以 `supersample_` 还原为逻辑像素，`supersample_` 固定 2x（单次 LINEAR 采样的理论最优值）
- DPI 自适应 — `TextCache::setDpiScale()` DPI 变更时递增 `atlasGeneration_` 触发全量重栅格化，
  `Application::init()` 和 `handleResize()` 同步调用，跨屏拖动字形物理密度自动匹配
- 多页按需增长 — `packGlyph` 创建新页时不再递增 `atlasGeneration_`，
  旧页字形完整保留，避免无效全量重打包和僵尸 skyline 区
- padding 填充改进 — 字形周围 1px padding 填充为最近的内容像素值（替代零值），
  消除 LINEAR 在子像素偏移位置的 alpha 稀释和颜色污染
- 字体回落基线修正 — 回落字体字形 `g.y` 加入 `baselineAdjust = primaryAscender - fbAscender`，
  归一化到主字体基线坐标系，消除同行内回落字符的上下偏移

### 修复
- 空字形 `packedW/H` 从 1 改为 3，杜绝负尺寸 quad 产生的阶梯状彩色矩形伪影
- Vertex shader 移除 `+0.5` 半像素偏移，消除 NDC 映射的亚像素偏差导致的粘连感

## [0.0.0] — 2026-07-19

### 变更
- 渲染线程命令缓冲重构 — 三缓冲槽位从 CommandArena 命令流改为 FrameSubmit + 层树
  - CommandQueue：环形索引改 % 取模（修 &kMask 槽位错乱与 rootLayers 越界闪退）；
    背压前移至取槽处（waitWritable，修在途帧覆写导致的拉伸/闪退）
  - 渲染线程消费 FrameSubmit{rootLayer, dirtyRect, needsResize}；失败帧保槽重试不丢弃
- 命令树（Layer Tree）重构 — 录制目标从命令流改为跨帧保留层树
  - 新增 Layer 族：ContainerLayer / TransformLayer / ClipRRectLayer / OpacityLayer / DrawListLayer
  - 新增 DrawList（原 Picture 更名，19 种命令瘦身为 9 种纯绘制）+ DrawListRecorder
  - 主线程 LayerTreeBuilder 建树，渲染线程 SceneBuilder DFS 翻译为 backend push/pop/replay
  - Graphics 降级为适配器：公有 API 不变，21 个 View 子类零修改；
    save/restore→Group，clip→ClipRRectLayer，坐标/透明度过渡期仍主线程烘烤
- State 响应式系统泛化 — `ref(state, "key")` 绑定覆盖全部 26 种组件类型
  - `makeElement` 统一调用 `resolveAllRefProps` 批量解析 props 中的 ref 绑定标记，
    无需各 js_xxx 工厂函数手写 `resolveRefProp`
  - View 基类新增 `virtual setBinding()`，`applyBindings` 从模板 `<T>` 改为接受 `View*`，
    17 个原未注册的组件类型补全 `propMeta` 赋值 + BindingRegistry 注册
  - `View::drawForced`/`draw` 包装 `beginContent`/`endContent`，启用 DrawList 跨帧缓存
- `state.update({...})` 改为批量增量优先：逐键尝试 BindingRegistry 命中，
  全部命中跳过 `rebuildTree`；有任一未绑定键退回全量重建兜底
- LayerTreeBuilder 录制/注入模式区分 — 新增 `injectionMode_` 标志 + `flushRecorder()`
  - 结构操作（pushClip/pushTransform/pushOpacity/pop）前自动 flush Recorder，
    确保结构与绘制内容的 Layer 节点顺序正确
  - 注入模式下 `draw*` 为 no-op，消除缓存注入时的重复 DrawListLayer 创建
- 增量组件树 reconcile — rebuildTree 不再全量销毁+重建 C++ View 树
  - 新增 `elementTypeFromString`（26 种 JS 类型名 → ElementType 映射）
  - reconcileNode：类型一致 → parseViewProps 原地更新 + 组件专有属性赋值 + 递归 reconcileChildren；
    类型不一致 → 解绑 BindingRegistry → 新建 parseNode
  - reconcileChildren：id 优先 + 位置匹配，未被认领的旧节点自动解绑析构
  - BindingRegistry 新增 `unbind(View*)` 精确解绑（替代全局 clear），
    被复用 View 的绑定保持不变
  - Layout 剪枝：`needsRelayout_` 标记（setPropertyTyped 已设置），只 layout 变化节点

### 修复
- 窗口最大化/还原后黑屏（偶发拉伸、闪退）
  - 根因：resize 销毁旧 swapchain 时窗口内容立即失效，重建后仅 present 一帧，
    该帧被 DWM 窗口过渡动画吞掉或因丢帧/脏区残留而内容残缺，此后 UI 静止
    再无新帧 → 黑屏定格；burst 补帧又暴露取槽先于背压的在途帧覆写
    （resize 帧被抹掉 → 驱动拉伸上屏、层树 use-after-free → 闪退）
  - 修复：渲染线程失败帧保槽重试；重建后首帧强制全量重绘（justRecreated_）；
    resize 后连续 30 帧全量补帧覆盖 DWM 过渡期（resizeBurstFrames_）；
    CommandQueue::waitWritable() 将背压前移至取槽处；
    SUBOPTIMAL 置 suboptimalPending_ 下帧主动重建
- view.js 只显示第一个 View：backend popState 未还原裁剪（scissor 泄漏到后续兄弟节点）
  + Graphics restore 只弹一层导致栈失衡 + 透明度烘烤与 OpacityLayer 双重应用
- text.js 文字不显示：drawTextCached 漏坐标烘烤（其依赖的 GPU TransformLayer 过渡期未启用）
- C++26 模块附属实体链接错误：module purview 内 `class X` 前向声明会创建附属本模块的
  新实体（SceneBuilder/RenderBackend/FontManager 三处），改为 import 属主模块
- View::onMeasure 自动尺寸未计入显式 x/y 子节点偏移，右侧内容被圆角裁剪切除
- flex.js 只显示第一行：`Graphics::save()` 漏重置 `pushes`（子作用域继承父的 clip 计数）
  + `LayerTreeBuilder::popState` Clip 分支缺失 `disableStencilTest`
- 命令树缓存注入模式下 `draw*` 重复创建 DrawListLayer（缺少 `injectionMode_` 守卫）
- 9 个组件 `setBinding` 声明缺 `override` 关键字（基类新增 virtual 后的 -Winconsistent-missing-override）
- State 增量更新首次点击失效：`setRegisteredRegistry` 在首次 `ElementParser::parse` 之后调用，
  applyBindings 时 registry 为空 → 绑定未注册 → 首次增量降级全量重建
  - 修复：将 `setRegisteredRegistry` 移到首次 parse 之前
- ref 绑定解析失效：`resolveAllRefProps` 中 `JS_GetOwnPropertyNames` 仅传 `JS_GPN_ENUM_ONLY`
  未组合 `JS_GPN_STRING_MASK`，QuickJS 无法确定属性类型 → 返回 0 条属性 → 所有 ref 标记漏解析
- Text/Button 组件专有属性增量更新断裂：`BindingRegistry::notify → setPropertyTyped("text",...)`
  到达 View 基类的 `propIdFromName` 不识 "text" → 返回 false → 文字不更新
  - 修复：Text/Button 覆写 `setPropertyTyped`，`std::get_if<std::string>` 提取 → text_ 赋值 → markDirty
- 增量组件树 reconcile 后组件专有属性不更新：reconcileNode 只更新 ViewProps 通用字段，
  Text 的 text_ 等专有字段保留旧值
  - 修复：reconcileNode switch 加专有属性解析赋值；Text/Button 的 text_/button_ 提升为 public
- Checkbox/RadioButton 复选框和圆框不显示：`pushGroup` 嵌套时外层 `activeRecorder_` 被覆盖丢失
  - 根因：嵌套 save/restore（如 Checkbox 文字区）调用 pushGroup 时直接 `make_shared<Recorder>`
    覆盖外层已录制的绘制命令（box fill+stroke），popGroup 时内容丢失
  - 修复：`pushGroup` 首行加 `flushRecorder()`，推开新 Group 前先定稿当前 Recorder 为 DrawListLayer
- Button 增量文字更新后 layoutResult_/textResult_ 未重置，旧排版结果导致字形不更新
  - 修复：`setPropertyTyped("text")` 中同步 `layoutResult_.reset()` / `textResult_.reset()`

## [0.0.0] — 2026-07-12

### 新增
- Tabs 标签页导航组件
  - 横向标签条 + 内容面板切换（children 按索引对应 items）
  - 仅选中面板参与布局和绘制，非选中面板不占空间
  - 支持等宽 / 自然宽度 + 间距两种布局模式
  - 底部指示线高亮选中项
  - onChange 回调返回 {value, index}
  - getProp/setProp 读写 selectedIndex
  - 自定义颜色主题：文字色、标签背景色、指示线色
- Dialog 弹框/模态浮层组件
  - 模态模式：半透明遮罩覆盖全屏，阻断背景交互
  - 非模态模式：无遮罩浮层，事件穿透到背景
  - 9 个锚点定位 + offsetX/Y 微调（center/top/bottom/left/right/topLeft/topRight/bottomLeft/bottomRight）
  - maskClosable 开关（点遮罩关闭）
  - 自定义 maskColor / backgroundColor / borderRadius
  - 自动高度适应内容，支持 maxHeight = 90% 视口
  - ESC 键关闭（模态模式）
  - Portal 机制：始终绘制在最上层并优先命中事件
- RootView Portal 支持（RootView::draw / RootView::hitTest 集成 portals_ 列表）
- Tip 工具提示组件
  - 独立于目标元素，通过 `target` id 引用定位
  - 五种锚点：top / bottom / left / right / center
  - Portal 最上层绘制，事件穿透

### 变更
- 文本渲染架构重构 — 移除全局排版 ring buffer（`TextLayoutKey`/`LayoutEntry`/`TextLayoutToken`）
  - 排版结果改为 `shared_ptr<TextLayoutResult>`，由元素自己持有，无全局缓存
  - `TextRenderPipeline::layoutText()` 返回 `shared_ptr<TextLayoutResult>`
  - `TextCache` 职责缩减为字形栅格化 + 图集打包（Skyline），不再管理排版缓存
  - `TextCache::ensureGlyphs(TextLayoutResult&)` 内部完成 UV/尺寸回填
  - `TextLayoutResult` 自带 `matchesKey()` 缓存命中判断，避免每帧重排版
- 换行引擎支持 `\n` 硬换行（之前仅在 element 层用 `splitLines` 手工拆行）
  - `text_shaper.cpp` 检测 0x0A codepoint → 输出 `isNewline=true` 标记字形
  - `text_layout.cpp` `layoutWordWrap` 在 `isNewline` 处强制断行，记录 `isHardBreak`
- `TextLayoutLine` 新增 `clusterStart`/`clusterEnd`（光标从字节偏移映射到 visual line）
- `ShapedGlyph` 新增 `cluster`（UTF-8 字节偏移）/ `isNewline` 字段

### 修复
- TextArea 文字不显示（`ensureGlyphs` 未回填 UV 坐标）
- `text_shaper.cpp` `\n` 检测块放错位置（引用了未声明的 `gid`/`xAdv`）
- `text_cache.cpp` `GlyphInfo`/`PackResult`/`UploadJob` 字段与 `text_types.cppm` 新定义不匹配
- `text_cache.cpp` `ensureGlyph` 重复定义
- `text_render_pipeline.cpp` `ensureGlyphs` 被错误标记为 `const`（内部修改 cache）
- `vulkan_glyph_renderer.cpp` `UploadJob` 旧字段名（`pixelData`→`pixels`, `x/y`→`dstX/dstY`）
- `graphics.cppm` 移除已废弃的 `submitGlyphBatch`/`drawGlyph`（依赖已被删除的 `GlyphDrawData`）
- TextArea `moveCursorUp/Down` 引用已删除的 `splitLines`/`cursorLineCol`
- Tabs 切换时闪退
  - 根因：requestLayout() 设的 needsRelayout_ 标记未被主循环消费，
    renderFrame() 仅 draw 不 relayout，新选中 child 未 measure → layoutResult_ 为 null → ensureGlyphs(*null) 崩
  - 修复：setSelectedIndex 中直接 measure+layout 新 child，

### 移除
- `TextLayoutToken` / `TextLayoutKey` / `GlyphMetrics` / `GlyphDrawData` 类型
- `TextCache` 中的排版 ring buffer（`LayoutEntry`/`kMaxLayoutEntries`/`layoutKeyToIndex_`）
- `TextShaper::shapeMetrics()` 方法
- `TextArea::splitLines()` / `TextArea::cursorLineCol()` 方法
- `Graphics::submitGlyphBatch()` / `Graphics::drawGlyph(const GlyphDrawData&)`

## [0.0.0] — 2026-07-07

### 新增
- 动画引擎 (`AnimationEngine`)
  - JS API：`animate()` / `stop()` / `isAnimating()`
  - 可动画属性：opacity、scale、background、borderRadius、borderWidth、borderColor、textColor、fontSize、translateX/Y、width、height、padding、margin
  - 缓动：linear、ease、easeIn、easeOut、easeInOut、spring(stiffness,damping)、cubic-bezier
  - 关键帧、组合动画、往返循环、stagger
  - 弹性弹簧物理（二阶欠阻尼）
- View 通用属性 `scale` 缩放支持

### 修复
- scale 动画缩小时右侧/底部残留边线
  - 根因：dirty rect 边界经 `round()` 后比旧内容小 1px，SDF 抗锯齿导致边缘像素残留
  - 修复：`applyAnimationFrame` 中 visual rect 向外扩 1px safety margin

## [0.0.0] — 2026-06-25

### 新增
- Table 数据表格组件
  - columns 定义列结构（title/key/width/flex/align）
  - data 数组传入行数据，JS 持有引用
  - 表头 + 斑马纹 + grid 边框
  - 自定义颜色主题（header/stripe/border/rowText/sortArrow）
  - onRowClick 行点击回调 e={index, row}
- TextView 富文本编辑组件
  - TextRun[] 行内样式：加粗（伪粗体 x+1 重绘）、下划线、删除线、颜色、字号
  - `value` + `ref(state, key)` 双向绑定
  - `content` 预置 TextRun[] 只读内容
  - 多行软换行（space 处截断）+ `\n` 硬换行
  - 键盘编辑：Ctrl+B/I/U 快捷键、方向键、Backspace/Delete、Enter
  - Ctrl+A 全选、光标闪烁、选中高亮色
  - placeholder / readOnly / maxLength / onchange 回调

## [0.0.0] — 2026-06-23

### 新增
- Switch 切换开关组件
  - 胶囊形轨道 + 圆形滑块，点击切换 checked 状态
  - `SwitchProps`：checked / checkedColor / uncheckedColor / thumbColor / trackHeight / thumbSize
  - `setBinding` 支持 `ref(state, key)` 双向绑定
- Line 线段/分割线组件
  - 水平或垂直线段，可自定义粗细和颜色
  - `LineProps`：direction / strokeWidth / color
- Spinner 加载指示器组件
  - lvgl 风格 12 点旋转弧动画，自动持续旋转
  - `SpinnerProps`：color / size / strokeWidth / trackColor / arcLength

### 修复
- 窗口最大化后顶部内容永久消失
  - 根因：`DirtyTracker::markFull()` 未清空 `deferred_` 缓冲区，
    resize 后首帧 `consume()` 返回 resize 前 Spinner 动画残留的脏区域并集（非全窗口），
    导致 Vulkan scissor 被设为小区域，新 canvas 的 `LOAD_OP_LOAD` 使裁切区外永远保持
    刚分配时的 undefined 内存，标题/首段内容不可见且永不恢复。
  - 修复：`markFull()` 增加 `deferred_ = {}`，保证全屏重绘语义。

## [0.0.0] — 2026-06-22

### 新增
- ProgressBar 进度条组件
  - 水平圆角轨道 + 按 value 比例填充的激活段，只读展示
  - `ProgressBarProps`：value / min / max / color / trackColor / trackHeight
  - `setBinding` 支持 `ref(state, key)` 双向绑定
  - 增量更新：State 变更通过 `setPropertyTyped` 即时刷新填充比例

## [0.0.0] — 2026-06-21

### 新增
- Slider 滑动条组件
  - 水平轨道 + 圆形滑块，支持拖拽 / 键盘方向键 / Tap 跳转
  - `SliderProps`：value / min / max / step / color / trackColor / thumbSize / trackHeight
  - `onChange` 回调在拖拽中持续触发 `e={value: number}`
  - `setBinding` 支持 `ref(state, key)` 双向绑定

### 修复
- State 增量更新无法匹配绑定的 bug
  - 根因：`state_set_property` 中用 `StateData*` 作为 BindingRegistry 查找键，
    与 `element_parser` 注册时用的 `JSObject*` 类型不一致，导致 `notify` 永远查不到绑定，
    回退全量重建 → `eventProc_.reset()` 丢失指针跟踪 → 拖拽中断。
  - 修复：改用 `JS_VALUE_GET_PTR(obj)` 保持注册与查找 key 一致。
- WM_MOUSEMOVE 未设置 e.button
  - 根因：Win32 平台 MouseMove 事件未填充 `button` 字段（默认 `None`），
    pid 不匹配导致 Pan 检测永远不执行。
  - 修复：从 `wParam` 解析 `MK_LBUTTON`/`MK_RBUTTON`/`MK_MBUTTON`。
- Pan 事件缺失 targetView
  - 根因：PanBegin/PanMove/PanEnd 未设置 `targetView`，
    导致 dispatch 跳过预设目标路径，重新 hitTest 可能命中非预期 View。
  - 修复：在 `EventProcessor::process` 中设置 `targetView = pressTarget`。
- `View::setProperty("background")` 使用 `parseHexColor` 不支持 `rgb()` 格式
  - 修复：改用 `parseColor`（来自 `color_parser`），支持 `#RGB` / `#RRGGBB` / `rgb()` / `rgba()` / 颜色名称。

### 变更
- `state_set_property` exotic hook 中增量回调走通后，拖拽不再触发全量重建。
- 长按轮询移至主循环（`Application::run`），不依赖 Windows 事件触发。

## [0.0.0] — 2026-06-20 

### 新增
- SDK 安装与外部项目使用
  - `KwiKUIConfig.cmake.in` — 通过 `find_package(kwik-ui)` 发现 SDK
  - `file(GLOB libkwik_*.a)` 自动发现所有子库链接
  - `file(GLOB_RECURSE kwik-ui_MODULE_FILES)` 导出 .cppm 模块列表
  - 外部项目通过 `target_sources(FILE_SET cxx_modules)` 自行编译模块

## [0.0.0] — 2026-06-20

### 新增
- 协程基础设施
  - `kwik.core.coroutine` — `Task<T>` 通用协程返回类型（`modules/core/coroutine.cppm`）
  - `kwik.core.task_queue` — `TaskQueue` 主线程任务队列 + `MainThreadAwaitable`
    （`modules/core/task_queue.cppm`）
  - `kwik.core.thread_pool` — `ThreadPool` 线程池 + `ThreadPoolAwaitable`
    （`modules/core/thread_pool.cppm`）
  - `kwik.core.scheduler` — `Scheduler` 协程调度器单例，聚合线程池/主线程切换
    （`modules/core/scheduler.cppm` / `src/core/scheduler.cpp`）
- Channel 双向通信框架
  - `CoroTask` 协程返回类型（fire-and-forget，自动 respond + 自销毁）
  - 模板 `handle()` 三重重载：`Data(Data)` 同步 / `void(Data, Responder)` 异步 / `CoroTask(Data)` 协程
  - `Channel::thread_pool()` / `Channel::main_thread()` 转发到 `Scheduler`
  - `channel.send()` / `channel.on()` / `channel.call()` JS ↔ C++ 双向通信
  - `channel.js` 终端风格测试界面（深色主题 `#0d1117`、2×2 操作面板、传感器面板、操作日志）
  - `QuickJSContext::processMicrotasks()` 微任务队列消费

### 变更
- `Application` 集成 Scheduler + Channel 生命周期
  - `Scheduler::init(threadPool_, mainThreadTaskQueue_)` 在 `Application::init()` 中初始化
  - `Channel::init()` 签名增加 `TaskQueue*` 第三参数
  - 主循环增加 `mainThreadTaskQueue_.flush()` 消费协程恢复和 respond 回调
  - `Channel::flush()` 在每帧重建树前处理 dispatch 队列 + 通知 JS handler + 定时器
- `ViewEventHandlers::dispatch()` 后增加微任务处理（`JS_ExecutePendingJob`）

### 修复
- JS 微任务未处理导致 async `onClick` 中 `await channel.call()` 续体不执行
- 协程 handler 参数 `const Data& d` 在 `co_await thread_pool()` 后悬挂（示例中首次挂起前复制数据）
- 关闭时 `JS_FreeRuntime` 断言 `gc_obj_list` 非空（`Channel::shutdown()` 释放所有 C++ 持有的 JSValue）

## [0.0.0] — 2026-06-20
### 新增
- 增量更新系统
  - `BindingRegistry` 绑定注册表 `(statePtr, key) → [(View*, propName)]`
    （`modules/bridge/binding_registry.cppm` / `src/bridge/binding_registry.cpp`）
  - `TypedProp` 类型安全属性变体 + `setPropertyTyped` 虚方法
    （`modules/element/typed_prop.cppm`）
  - `jsValueToTypedProp()` 按类型枚举将 JSValue 转为 C++ 原生类型
    （Bool / Int / Float / String / Color）
  - Input / Checkbox / TextArea / Dropdown / RadioGroup / RadioButton
    覆写 `setPropertyTyped`，跳过 `binding_` 写回，消除增量→全量循环
  - `IncrementalCallback` 增量回调优先于 `render_callback`，
    `state_set_property` 先走增量路径，失败才回退全量重建
  - `setRegisteredRegistry` 单一全局桥接点，
    消除 Application 层对 QuickJS 类型的直接依赖

### 变更
- `state_set_property` exotic hook 中插入增量回调检查：
  先查 `BindingRegistry`，命中则调用 `setPropertyTyped` + `markDirty`，
  跳过 `render_callback` → `rebuildTree`
- `applyBindings<T>()` 注册绑定到 `BindingRegistry` 和 `JSStateBinding` 双通道
- RadioButton 模块新增 `setPropertyTyped` 覆盖声明与实现

## [0.0.0] — 2026-06-19

### 新增
- `TypedPropMap` / `PropEntry` / `PropType` 属性类型元数据系统
  （`modules/element/typed_prop.cppm`），每个 View 持有一份，
  记录绑定属性的原始 C++ 类型（Bool/Int/Float/String/Color）
- `PropsExtractor` 统一属性提取器（`modules/bridge/props_parser.cppm`）
  - `get<T>(name, out)` 模板：替代 `hasProperty + toFloat/toBool/toString` 链
  - `getEnum(name, out, mapping)`：统一 string→enum 转换
  - 内置 `__bind_{name}Key` 检测，自动写入 `TypedPropMap`
- `applyBindings<T>()` 模板函数：统一绑定注入，替代 5 个组件各自的
  `__bind_*Key` 手动检测分支

### 变更
- 重写全部 14 个 `parseXxxProps` 函数，使用 `PropsExtractor` 替代
  `JSValueRef` 直接操作，总行数从 ~340 行压缩至 ~150 行
- `element_parser.cpp` 中 Input / Checkbox / RadioGroup / TextArea / Dropdown
  的绑定注册改为 `applyBindings()` 一次性遍历 `propMeta`
- `View` 类新增 `propMeta` 公共成员，移动构造同步传递

### 修复
- llvm-mingw + libc++ C++26 下 `operator new(size, align_val_t)` 歧义
  （`-fno-aligned-allocation`）

### 移除
- Input / Checkbox / RadioGroup / TextArea / Dropdown 五处手写
  `if (pv.hasProperty("__bind_*Key"))` 重复检测

---

## [0.0.0] — 2026-06-18

### 新增
- 初始状态绑定系统
  - `resolveRefProp()` 在 JS 模块执行阶段展开 `ref(state, key)`
  - `createJSBinding()` / `JSStateBinding` 双向绑定基础设施
  - Input/Checkbox/RadioGroup/TextArea/Dropdown 五组件各自在
    `element_parser.cpp` 中手动检测 `__bind_*Key` 并注册 `StateBinding`
- 属性解析：14 个 `parseXxxProps` 函数，使用 `JSValueRef` 原始接口
  （`hasProperty + getProperty + toFloat/toBool/toString` 链）
- `state_set_property` exotic hook + `render_callback` → `rebuildTree` 全量重绘