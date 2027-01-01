---
name: kwik-ui
description: KwiK UI（kwik-ui）C++26 声明式 UI 框架开发指南——构建与验证门禁、渲染后端/管线工厂纪律、组件/绑定/事件机制、扩展插件。凡在本仓库改代码、查架构、加组件或调渲染时使用。
license: MIT
compatibility: opencode
---

## 必须遵守
- **未经用户明确允许，禁止执行任何 git 操作**（含 add/commit/push/pull/merge/rebase/
  checkout/reset/stash/tag 及任何改写 git 状态或历史的命令）；只读命令
  （status/log/diff/show 查看类）不受限。用户要求 git 操作时先确认，用户明示后一次允许一次
- 给出更改方案前必须先读取当前文件，以最新状态来分析，不允许基于过时文件给出方案
- 方案必须依赖最新文件装填，标记详细行和文件名信息
- 给出更新或实施方案必须局部完整
- 实施方案中每处改动必须标注 **文件 + 大概行号**（如 `packages/bridge/src/props_parser.cpp:121-135`），
  不允许只给文件名；行号以执行前 grep/read 确认的最新文件状态为准
- 新增代码需要有注释，变更代码注释变更也要给出更新
- **主线纪律**：主线 = **C++26 模块构建线 + Vulkan 默认主线构建**（`packages/**` 是唯一事实源，
  默认 `KWIK_BUILD_STD=cxx26` / `build/`）；所有功能性与修复改动只允许先在主线开发和验证，
  主线通过（构建/单测/golden/smoke）后才允许同步到其他线（如 cxx17 的 `packages_gen17/`
  快照、GL 后端等）；禁止在其他线先行改功能后再倒灌主线

## 项目概要

- 基于 C++26 模块 + QuickJS + Vulkan 的声明式 UI 框架。
- JS 描述组件树 → 解析为 C++ View 树 → 布局 → 录制绘制命令 → GPU 渲染。
- 内置组件 + 可插拔扩展组件（packages/ext/，Video/G3D/Chart/Gauge/Trend）双轨。
- **同仓双构建**：cxx26 主线（packages/ 模块源 = 唯一事实源）+ cxx17 兼容
  线（packages_gen17/ 入仓转译快照，经典头/TU）——详见下方"双构建与
  快照纪律"。

## 代码原则
- 简单: 只实现核心功能，保持代码简洁易懂
- 高效: 充分利用现代 C++ 特性，避免不必要的开销
- 必须有注释

## 代码约定

- 注释: 接口/导出声明用 /** @brief ... @param ... @return */ 文档注释；
  实现内流程与约束说明用 //（全库惯例，如 vulkan 渲染器、kwik_runtime）
- 函数签名: 建议使用后置返回类型 (auto foo() -> int)，风格统一
- 编码: UTF-8, tab 缩进 (见 .clang-format)
- 模块文件: .cppm (C++ module interface), .cpp (implementation)
- 命名空间: 不用 namespace，通过 C++20 module 分区隔离
- 所有权: std::unique_ptr<View> 管理 View 树
- 显式尺寸一律 border-box: width/height = 含 padding 的总尺寸（自适应 = 内容 +
  padding）；自定义组件覆写 onMeasure 必须同口径（resolveEffectiveSize 显式值
  直读，勿再叠加 padding——View/Button 曾因 content-box 孤岛致容器内容整体偏上）
- 引擎解耦: element/layout 层禁止出现 JSValue/JSContext、禁止 import kwik.engine.*（无例外）
- JS 事件适配: 一律经 kwik.bridge.event_adapter (attachJsHandlers);
  组件 fire* 只调用 handlers 的 std::function 槽位 (ChangeArgs/PointerArgs)
- bridge 层内 JSValue 比较: 必须用 js_is_null(v) (来自 kwik.engine.js_value)，不能用 == JS_NULL

## 类型系统 (模块分层后)
### 组件类型标识 — kwik.element.element_type
- `ElementType : std::uint32_t`（加宽自 uint8，容纳运行时扩展 id）
- 内置枚举值 0..35（View..SpinBox，见 element_type.cppm 顶部）；
  扩展类型运行时分配 id >= `kFirstExtensionType` (=0x10000)
- 注册表：`registerElementType(t,name)` 内置规范名 / `registerElementTypeAlias(alias,t)` JS 别名
  （"Root"→RootView、"Flex"→FlexLayout 等）/ `registerExtensionType(name)` 扩展（幂等，同名同 id）
- 查询：`to_string(ElementType)`（原 to_string）/ `elementTypeFromString(string)`（原 elementTypeFromString）
- 位置：packages/element/element_type.cppm + packages/element/src/element_type.cpp（静态初始构造注册）
- **内置组件 type() 仍返回编译期常量 `ElementType::Xxx`**（零改动）；
  **扩展组件 type() 返回 `registerExtensionType("Xxx")`**

### 插件注册表 — kwik.bridge.element_spec
- `ElementSpec` 描述扩展元素四接入面：typeName / creator(TypeCreator) /
  reconcileProps(View*, PropsExtractor&) / attachHandlers(View&,const JSValueRef&) /
  jsFactoryName+jsFactoryFn+jsFactoryArgc
- `ElementRegistry`（单例）：registerElement / find(typeName) / specs()
- `TypeCreator = std::function<std::unique_ptr<View>(const JSValueRef&)>`
- 位置：packages/bridge/element_spec.cppm + packages/bridge/src/element_spec.cpp
- element_parser.cppm 经 `export import kwik.bridge.element_spec` 重导出上述类型

### 扩展注册入口 — ElementParser::registerExtension
- 内部两步：`registerType(spec.typeName, spec.creator)`（复用 creator 分发）
  + `ElementRegistry::registerElement(spec)`（全量契约供 reconcile/事件/JS 导出）
- 内置组件走 `ElementParser::registerType(name, creator)`，无需 ElementSpec

## 主循环（KwikRuntime 多树架构，2026-09-25 起）
- Application = 进程级骨架（主循环 + 帧率统计 + ThreadPool/虚拟键盘注入器）
  + KwikRuntime 集合；一个窗口一棵 UI 树一个 KwikRuntime
  （渲染线程/JS 上下文/树/层树/动画引擎各自独立，见 packages/app/src/kwik_runtime.cpp 头注释）。
- 主循环每帧逐 runtime 调 `KwikRuntime::tick()`（kwik_runtime.cpp:208），
  返回 true=本帧渲染了（调用方勿休眠）/false=静止可短休眠：
  1. Channel::flush（C++→JS dispatch + 帧合并 + 定时器）
  2. jsCtx.processMicrotasks()——rebuildTree 前必须消费
  3. CoreTimer::tick()（全局，多树共用按序触发）
  4. animations_.update()；布局动画活跃 → relayoutTree + markAllDirty
  5. isRenderNeeded → animations_.stopAll()（防 target_ 悬空）+ rebuildTree()
  6. hasLayoutRequest → relayoutTree()（requestLayout 由此消费）
  7. needsRedraw / hasDirtySubtree → renderFrame()（保留式清单路径）

## 扩展组件 (插件) 机制 — 与内置组件平级
- 目录：packages/ext/<name>/interface/*.cppm + impl/*.cpp（独立库 kwik_ext_<name>）
- 模块命名：kwik.ext.<name>（如 kwik.ext.video / kwik.ext.g3d）
- 构建开关：Extension.cmake 中 `option(KWIK_ENABLE_<NAME>)`；关闭时完全不构建/拉取第三方
  （如 G3D 的 fastgltf add_subdirectory 只在开关内）
- 注册时序：`main()` 在 Application 构造前调用 `register<Name>Element()`（见 test/example.cpp）；
  G3D 还需 `import kwik.ext.g3d` 显式 import 强制链接
- 已迁移：Video（kwik.ext.video，按 id 查树定位）、G3D（kwik.ext.g3d，eager __g3d_ptr）
- 聚合：CMakeLists 的 kwik INTERFACE target 链接 kwik_ext_<name>

### 扩展与内置组件的机制差异（警惕）
- 扩展组件**不要新增** ElementType 枚举值：type() 用 registerExtensionType 运行时分配
- reconcile 类型匹配改 canonicalTypeName(typeName()) 字符串比较，扩展无需枚举即可复用旧 View
- JS 工厂复用 `makeElementHelper(ctx, type, props, children)`（bindings.cppm 导出，
  同源 makeElement，含 ref 解析）；再 `bindVideoMethods` 之类绑定方法
- creator 中 `applyBindings(view, pv)`（element_parser.cppm 导出，公开化）支持 ref 增量绑定
- eager 例（G3D）：JS 工厂即 `new G3D()` 存 `__g3d_ptr`，creator 从 props 取回（命令在树建立前调用）；
  lazy 例（Video）：JS 工厂只建描述符，方法按 id 调 findById 定位


## 渲染后端（Vulkan，清单 §四 收口后）

- 分层：RenderBackend 抽象（packages/render/backend.cppm）→ VulkanBackend
  聚合层（纯委托）→ VulkanContext（设备/swapchain/持久画布/主 pass）
  + 6 子渲染器（rect/glyph/image/triangle/mesh/backdrop）+ ClipManager。
- 后端选择集中在 backend_factory（createBackend(BackendType)），render_thread
  只面向 RenderBackend 抽象；结构变化通知走虚方法 invalidateCaches()
  （禁止 dynamic_cast 具体后端）。
- **管线工厂纪律：禁止手写 vkCreateGraphicsPipelines**。一律
  `makePipeline(device, ctx.pipelineCache(), PipeDesc)`（pipeline_factory），
  renderer 只声明差异：shader 对/顶点输入/pushSize/Blend/DS/动态态/
  descBindings/renderPass。Blend 三态 SrcOver|Write|MaskOnly（blur 离屏 =
  不混合全通道写；MaskOnly = 不写颜色）；DS 四态 Off|StencilTestEqual|
  StencilWrite|DepthWrite；多管线共享对象用 externalSetLayout/externalLayout
  复用通道。定案：描述符池分配不收口（glyph 固定 1 / image 懒 256 /
  backdrop resize 8，各自管理）。
- **一次性命令缓冲：禁止手写 alloc→begin→end→submit→wait→free 骨架**，
  用 `VulkanContext::runOneOff(device, pool, queue, recordFn)`。
- backdropBlur 是语义 effect 契约（按命令流顺序生效，实现手段后端自决）；
  Vulkan 实现 = 中断主 pass→捕获/离屏模糊→恢复→合成（vulkan_backend.cpp），
  实现细节注释写在实现处，勿把 Vulkan 机制写进 backend.cppm 接口注释。
- 后端侧三项历史高危已收口：纹理上传改
  渲染线程串行（vulkan_image_renderer.cpp）；descPool 满后扩容新池、不再
  reset 悬空（同文件）；TextCache uploads_ 已加互斥（text_cache.cpp）。
  再改这些路径时沿用现有串行/分池/加锁边界。

## 双构建与快照纪律（0.4.0 起）

- **主线定义**：C++26 模块构建线（`packages/**`，默认 Vulkan 构建）是主线；
  **功能/修复只改主线**，先在主线完成验证，确认无问题后再同步其他线。
  其他线（cxx17 `packages_gen17/`、其他平台/后端配置）是派生/交付线，不先行改功能。
- **packages/ 是唯一事实源**；`packages_gen17/` 是入仓转译快照（cxx17 兼容
  交付物），**禁手改**。主线验证通过后再运行：`python scripts/kwik_sync17.py`
  （镜像式同步，源删则快照删）。禁止每改一处就频繁同步；统一收尾时同步。
- **转译规则表驱动**（kwik_transpile.py 的 `RULES`，规则 ①-⑨）：补规则 =
  表加一项（独立函数：匹配→处置）+ `kwik_transpile_selftest.py` 加样本
  （期望手写，防自动重生成掩盖错误）。改规则后最小验证 = selftest（秒级）
  + `kwik_sync17.py --check`（零漂移硬判据）。
- **接口头 ODR 投影（规则 ⑨）**：接口单元的顶层函数定义转译头时 export→
  `inline`、模块私有→`static`（模板/constexpr 跳过；类内缩进/块内缩进
  不命中）。**实现型大函数别放接口单元**——走 impl 单元（log.cppm/log.cpp
  模式：接口声明 + `src/x.cpp` 定义），避免每 TU 内联副本膨胀。
- **仓内构建脚本定位仓内资源一律 `PROJECT_SOURCE_DIR`**（勿
  CMAKE_SOURCE_DIR——add_subdirectory 嵌入消费时后者指向外部工程）。
- **消费侧逃生门**：`KWIK_CXX17_VERIFY`（快照新鲜度校验，独立消费 OFF）/
  `KWIK_CXX17_TESTS`（仓内测试 target，消费侧 OFF）。
- **deferred ext 边界**：video(FFmpeg)/g3d(fastgltf C++23) 三方链未入
  cxx17 构建；chart/gauge/trend 纯第一方已双模式。cxx17 smoke 白名单排除 4 demo。
- **Clang（llvm-mingw，libc++）cxx17 口径**：快照线可用（ctest 8/8 +
  smoke 45/45）；三方 simdjson 需 `<iterator>` 补丁（patches/simdjson/，
  vendor_update --3way 可重放）；cxx26 模块线等 Clang 反射支持后恢复。
  注意运行期 libc++.dll 与编译器同源（PATH 上多工具链混装会加载错版
  DLL 报"无法定位程序输入点"）。
- 一键门禁 `python scripts/kwik_gate17.py`（快照新鲜度/双 std build+ctest/
  双 smoke offscreen/install diff——HEAD 基线 worktree 校验 cxx26 SDK 面
  零破坏）；集成与 API 差异表见 docs/双模式构建与集成指南.md。

## Android（cxx17 快照线，开发指南见 docs/Android开发指南.md）

- **形态**：`com.kwik.KwikActivity`（NativeActivity 子类，Java 壳）+ glue
  （`packages/platform/window_android.cpp`：attach/onAppCmd/onInputEvent 桥）
  + 系统 Vulkan（`-lvulkan`，无第三方 loader）+ JS 字节码嵌入单个
  `libkwik-android.so`（`kwik_js()`，Release=嵌入态）。APK `hasCode=true`：
  `KwikActivity`（`takeSurface(null)` + 全屏 SurfaceView + 首绘门槛）与
  `KwikImeBridge`（系统 IME/insets/返回回调）随 `classes.dex` 打包。
- **窗口 surface**：`KwikActivity` 在 `super.onCreate` 后立刻
  `Window.takeSurface(null)`（早于窗口 attach，框架恢复绘制主题背景），
  全屏 SurfaceView 的 `Surface` 经 JNI（`ANativeWindow_fromSurface`）入队，
  `PollEvents` 派发 `WindowSurfaceReady/Lost`；glue 的 INIT/TERM 路径保留，
  普通 NativeActivity 壳仍可运行（无 Java 兜底）。
- **首绘门槛（闪帧红线）**：`GateSurfaceView` 在 `surfaceCreated` 后跳过
  2 次窗口绘制——系统按 Activity 重绘同步开窗转场（BLASTSyncEngine），
  重绘压后两帧让 Vulkan 首帧先入队；去掉会复现“侧滑快速点图标闪一下”。
- **系统返回链**：AKEYCODE_BACK UP → `RawEvent::WindowBack` → 分发根
  LayerStack 转发 base_ 树根（`LayerStack::onEvent`）→ `View::onEvent`
  码 30 → `onBack` 槽（唯一落点 = Root）。Android 13+ 由
  `OnBackInvokedCallback` 触发（不注入 BACK 键）；未消费（JS 返回 false）→
  EventRouter 的 backUnconsumed 钩子 → `CloseWindow()` → 任务级回退
  （`moveTaskToBack`，Activity 只 stop 不销毁，运行时保活）→ 点图标热恢复。
  DOWN 吞、UP 产事件，不透传键盘管线。
- **构建两棵树**：框架自检树 = 仓根 `build-android`（12 静态库 + 5 个
  arm64 测试 ELF，ctest 不适用）；应用树 = `examples/external-android/build-android`
  （产 so）。configure 一律显式传 NDK 工具链 + `KWIK_BUILD_STD=cxx17` +
  `ANDROID_ABI=arm64-v8a` + `ANDROID_PLATFORM=android-26`。
- **glue 源必须在 SHARED target**：`ANativeActivity_onCreate` 是系统
  dlsym 入口、无内部引用——进静态库不会被拉取，加载即
  UnsatisfiedLinkError。
- **dp 口径**：`GetSize`/`GetScreenWorkArea` 返回物理÷density；
  `GetDpiScale` = density/160；runtime renderScale 的 Android 臂同源
  （411×914 @ 1080×2400、density 2.625）。
- **主循环 ANR 红线**：glue 输入/命令不接入 run() 的 fd poll 集——
  `BeginBlockingPoll` 返回 -1 且 `readHeld=false`，让空闲帧走 4ms 轮询钳。
  改回阻塞会复现 MotionEvent 不 finish → ANR。
- **surface 全尺寸**：INIT_WINDOW 时 `ANativeWindow_setBuffersGeometry`
  设全尺寸（glue 默认半分辨率，swapchain 会减半成 1/4 屏）。
- **打包**：`build_apk.py` = javac(JDK 11+)/d8 → aapt2 → 塞 so+classes.dex →
  zipalign → apksigner；启动组件 `com.kwik.demo/com.kwik.KwikActivity`。
- **字体**：`createRuntime({ fontDirs: {"/system/fonts"} })`；缺省
  NotoSansCJK-Regular.ttc。
- **图标**：`res/mipmap-anydpi-v26/ic_launcher.xml` 自适应图标（纯 XML），
  `build_apk.py` 先 `aapt2 compile --dir res` 再 link。
- **JS 小屏布局红线**：Flex 交叉轴默认不拉伸（搜索条/表头显式 width）；
  ScrollView 子级是画布语义（套 column Flex + 显式宽）；无高度占位 View
  在无界高容器里会被量成无限高（把自己消息气泡推出视口）。
- **libc++**：NDK 无浮点 `std::from_chars`（用 strtof）；Vulkan 1.1 入口
  不静态导出（hostImport 在 Android 关闭）。
- **真机调试**：`adb logcat -s kwik` / `exec-out screencap` /
  `shell screenrecord`；Git Bash 传 `/sdcard/...` 需
  `MSYS_NO_PATHCONV=1`，否则被改写成 C 盘路径。

## HarmonyOS（cxx17 快照线，开发指南见 docs/HarmonyOS开发指南.md）

- **形态**：ArkTS 薄壳（`XComponent(type=SURFACE, libraryname:'entry')`，约
  40 行）→ napi 模块 `libentry.so`（`examples/external-harmony/main.cpp`：
  `nm_modname="entry"`、四个 XComponent 回调、框架运行时跑独立原生线程）→
  系统 Vulkan（`VK_OHOS_surface` / `vkCreateSurfaceOHOS`，`libvulkan.so`，
  无第三方 loader）→ JS 字节码嵌入 so（`kwik_js()`，Release=嵌入态）。
- **构建一棵树**：`examples/external-harmony/build-ohos`，configure 显式传
  `hmos.toolchain.cmake` + `OHOS_SDK_NATIVE`/`HMOS_SDK_NATIVE` +
  `OHOS_ARCH=arm64-v8a` + `KWIK_BUILD_STD=cxx17` + `KWIK_BUILD_TYPE=Release`。
  **必须 `--target entry`**：裸 `--build` 会编 g3d 的 fastgltf，其
  `__crc32ch` 内建在鸿蒙 clang 15 不支持（g3d 不在 cxx17 鸿蒙范围）。
  POST_BUILD 自动把 `libentry.so` 与 `libc++_shared.so` 拷到
  `hap/entry/libs/arm64-v8a/`。
- **`libc++_shared.so` 必须随 HAP**：鸿蒙应用命名空间不提供 C++ 运行时，
  缺失时加载 `libentry.so` 报 `Error loading shared library`。
- **vp 口径**：密度由 ArkTS `display.getDefaultDisplaySync().densityDPI`
  经 `entry.setDensity` 注入；`GetSize`/`GetScreenWorkArea` 返回 vp
  （物理 ÷ dpi/160），`GetDpiScale` = dpi/160，`GetPhysicalSize` 给 swapchain；
  `renderScale()` 的 OHOS 臂与 Android 同源（漏掉会走桌面基准屏缩放到角落）。
- **eventfd 主循环**：XComponent 回调（ArkUI 线程）只入队 + 写 eventfd；
  `BeginBlockingPoll` 返回 eventfd（无限阻塞，事件即醒），`WaitEvents` 只
  poll 不消费，出队统一在框架线程 `PollEvents`。
- **系统返回链**：`onBackPress` → `entry.back()`（恒 true 交框架）→
  `WindowBack` → 根 `onBack`；未消费 → `CloseWindow` → napi 线程安全函数 →
  ArkTS `terminateSelf` 回桌面。事件桥用 `callJsBool` 按 JS 返回值真值判定
  （`callJs1` 吞返回值，会永远“已消费”）。
- **沉浸式**：EntryAbility `setWindowLayoutFullScreen(true)` + 系统栏透明 +
  深色内容色；JS 顶部 40vp / 底部 16vp 让位。不开会出现上下黑边。
- **HAP 配置**：`build-profile.json5` 的 `compatibleSdkVersion` 用
  `26.0.0`（写 26.0.1 会报 `older sdk version`）；不配 signingConfig（出
  unsigned HAP）；`entry/libs/` 放 so；`entry/oh-package.json5` 用本地
  `file:` 依赖声明 `libentry.so` + `Index.d.ts`；`entry/src/main/cpp` 不配
  `externalNativeOptions`（native 由本框架 CMake 树产出，hvigor 只打包）。
- **签名**：`hap-sign-tool sign-app -mode localSign -signAlg SHA256withECDSA
  -keyAlias … -appCertFile <证书链> -profileFile <debug.p7b> -profileSigned 1
  -compatibleVersion <module.json 的 minAPIVersion> -pwdInputMode 1`。
  `.p7b` 绑定 bundleName 与设备 UDID，有效期一年；bundle 名改后需重生成。
- **字体 / 日志**：默认 `/system/fonts/HarmonyOS_Sans_SC.ttf`；日志经
  `OH_LOG_Print`（tag=kwik，剥 ANSI）。`<hilog/log.h>` 的全局 `LogLevel`
  与框架同名，cxx17 平铺 TU 下不可 include（已改为声明 ABI）。
- **真机调试**：`hdc install -r` / `aa start -a EntryAbility -b <bundle>` /
  `hilog -x | grep kwik`；`snapshot_display` 必须 `.jpeg` 后缀且 `-w` 只缩
  宽度（GIF 用图不要加）；`uitest uiInput click/swipe/drag/keyEvent Back`；
  Git Bash 传设备路径需 `MSYS_NO_PATHCONV=1`，`hdc file recv` 本地路径用
  相对名。
- **已知边界**：IME/软键盘未接入（输入框可聚焦无系统键盘）；多点触控取主
  指针；surface 销毁 = WindowClose（退出语义）；仅 arm64-v8a。

## Linux ARM（Buildroot：Weston / DRM 裸屏，cxx17 快照线）

- 两条显示栈共用 cxx17 快照线，构建树互不干扰：
  `cmake --preset linux-aarch64`（Weston/Wayland → `build-aarch64/`）与
  `cmake --preset linux-aarch64-drm`（KMS 直出 → `build-aarch64-drm/`）。
  sysroot 默认 `$HOME/rk3566/SDK`（`KWIK_AARCH64_SDK` 覆盖）；工具链按
  `KWIK_PLATFORM_BACKEND` 检查 libdrm 或 wayland+libdecor。
- DRM 架构：`PlatformWindow` 保持纯接口；KMS 所有权与 `PresentDmabuf` 在
  `PlatformWindowDRM`，`AsDrmWindow()` 是唯一配对桥（仅 DRM 编译分支）。
  渲染器 surfaceless：3× `B8G8R8A8_UNORM` + `DRM_FORMAT_MOD_LINEAR` 外部
  dma-buf，导出 fd/stride/offset；pass `finalLayout=COLOR_ATTACHMENT_OPTIMAL`
  （外部图不能停 `PRESENT_SRC`）；present 等 GPU fence 后由平台页翻转。
- `RenderThread` 在 `KWIK_RENDER_DRM` 构建把 `&window_` 当 nativeHandle 下发；
  主线程不得抢读 drm fd 的 flip 事件（由 Present 同步消费）。
- 输入：evdev 直读（触摸单主触点 + 键盘），键表
  `packages/platform/src/input_evdev.h` 与 Wayland 共用；所有输入 fd 进
  epoll，`BeginBlockingPoll` 返回 epoll fd 且 `readHeld=true`（否则主循环
  4ms 轮询，空闲 CPU 3%）。
- 设备坑（详见 `docs/linux-arm/Linux ARM DRM Vulkan 开发指南.md` §7）：
  PanVK 必须 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`；DRM 零拷贝需 ICD ≥24.3
  （系统 24.0.9 缺 `VK_KHR_external_memory`，用
  `VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json`）；linear 扫描输出用
  `XRGB8888` + 经典 `drmModeAddFB2`（ARGB8888 + FB_MODIFIERS 会被 VOP 拒绝）；
  modifier 能力查询 pNext 必须带 `VkPhysicalDeviceImageDrmFormatModifierInfoEXT`。
- 示例：`examples/external-linux-arm`（Weston Vulkan/PanVK）/
  `examples/external-linux-arm-gles`（Weston + vendor libmali GLES 3.0，
  preset `linux-aarch64-gles`，显式 `BackendType::OpenGLES`）/
  `examples/external-linux-arm-drm`（DRM Vulkan，`--kms-probe` 彩条自检）/
  `examples/external-linux-arm-drm-gles`（DRM/KMS + GBM/EGL GLES 3.0，
  preset `linux-aarch64-drm-gles`，显式 `BackendType::OpenGLES`）/
  `examples/external-linux-arm-fbdev-gles`（fbdev `/dev/fb0` + GBM/EGL 离屏渲染后
  整帧拷贝，preset `linux-aarch64-fbdev-gles`，含 `--fb-probe`；需内核开启
  `CONFIG_FB` + `CONFIG_DRM_FBDEV_EMULATION`）；DRM/fbdev 示例运行前
  `/etc/init.d/S49weston stop` 释放显示。

## 验证门禁（提交前必跑）

1. `cmake --build build -j`——零新增警告
2. `ctest --test-dir build`——8 项门禁（核心/逻辑单测 + golden + perf）；
   golden 为 7 个代表场景（矩形/渐变/字形/图片/控件/布局/毛玻璃）与
   `test/golden/*.png` 像素基线对比。机制：example 隐藏窗 + Vulkan
   swapchain 回读（`KWIK_CAPTURE` 写 PPM），`KWIK_FORCE_SCALE=1` 固定渲染
   比例；基线随有意视觉变更更新
   `cd build/test && python ../../test/tools/golden.py --update`。Linux CI
   需 wayland 合成器（weston headless）+ lavapipe，基线按固定驱动生成。
   性能门禁 `ctest -L perf`（`perf_gate`）跑 10/20/60Hz 三阶段并校验
   `frameStats` 各阶段耗时/数据延迟/队列/GC 阈值
3. `cd build/test && python ../../test/tools/smoke.py`——49 示例自动退出 +
   错误扫描；再跑 `--validation`（Vulkan 验证层）——两模式均须 49/49
4. **改过 packages/ 或 scripts/kwik_transpile.py 时加跑**：
   `python scripts/kwik_transpile_selftest.py`（12 样本）+
   `python scripts/kwik_sync17.py`（快照同步）+
   `cmake --build build-cxx17 -j && ctest --test-dir build-cxx17`（cxx17
   门禁 8/8（含 golden/perf）；smoke 用 `--exclude g3d,docs,video_stream,video_media`）
5. 视觉相关改动：`cd build/test && ./example.exe <demo>` 目视复验
   （glass/car/animation 等，JS 示例在 test/ui/*.js）
6. 改过 platform/render 的 Linux 分支时：WSL 下
   `cmake --build build-aarch64 -j`（Wayland）与
   `cmake --build build-aarch64-drm -j`（DRM 裸屏）均须通过。
- 文档纪律：完成任务勾选 TODO.md 对应项（含完成日期与
  定案理由），docs/CHANGELOG.md 顶部加条目。CHANGELOG 只写做了什么：
  ### 修复 下每项一行（问题：改动），按现有条目风格；不写测试/复现锁/
  门禁过程内容。CHANGELOG 与提交日志均不引用任务清单内容（T0/§/批次号
  等——任务清单是内部台账，日志只面向改动本身）

## 已知框架缺陷
### ensureGlyphs 崩溃
- `TextRenderPipeline::ensureGlyphs(TextLayoutResult&)` 接收引用，
  传入空指针的引用 (`*nullptr`) 导致非法内存访问。
- 根因通常是 child 未经 measure/layout 就被绘制（布局请求现经
  KwikRuntime::tick 的 hasLayoutRequest 路径消费，但 setSelectedIndex 等
  同步路径仍需自查 child 已排版）。
- 调试技巧：在 `Text::onDraw` 中加日志打印 `layoutResult_` 是否为空。

### JS 回调中的绑定参数
- **不要**在不需要 State 双向绑定的组件上加 `binding_`/`setBinding`/`applyBindings`。
- 只有需要 `ref(state, key)` 增量更新的组件才加。
- Tabs selectedIndex / StackIndex index 等只经 getProp/setProp，不需要 State。

## 关键文件索引
- 属性结构:   packages/core/props.cppm (所有组件 ViewProps/专有 Props 集中定义)
- 绑定接口:   packages/core/binding.cppm (StateBinding 抽象, element 层可见)
- 类型注册:   packages/element/element_type.cppm + packages/element/src/element_type.cpp
- 插件契约:   packages/bridge/element_spec.cppm + packages/bridge/src/element_spec.cpp
- 解析注册:   packages/bridge/element_parser.cppm + packages/bridge/src/element_parser.cpp
             (registerType / registerExtension / reconcile / canonicalTypeName)
- 事件适配:   packages/bridge/src/event_adapter.cpp (attachJsHandlers, JS 事件契约分派)
- JS 工厂:    packages/bridge/src/bindings.cpp + packages/bridge/bindings.cppm
             (register_kwikui_module / makeElementHelper / registerG2DElement)
- 属性解析:   packages/bridge/props_parser.cppm + packages/bridge/src/props_parser.cpp
- 扩展目录:   packages/ext/（video / g3d / chart / gauge / trend 可插拔扩展模板）
- G2D 内置桥: packages/element/g2d.cppm + packages/element/src/g2d.cpp（元素）,
             packages/bridge/g2d.cppm + packages/bridge/src/g2d.cpp（registerG2DElement）
- CMake:      packages/*/CMakeLists.txt（目录即 target：内置与扩展同构，扩展在 packages/ext/）
             cmake/KwikCxx17.cmake（快照分支入口+新鲜度门）+
             cmake/KwikCxx17Packages.cmake（cxx17 全包 target，命名与主线同构）
- SDK 消费:   安装树默认落构建树（build/install、build-release/install）；
             编译档入口 KWIK_BUILD_TYPE（preset：gcc=Debug 树 / gcc-release=
             Release 树），单配置生成器 --build 不带 --config；外部工程
             find_package(kwik-ui) + kwik_js() 即用——-freflection/stdc++exp
             注入与链接保序由包配置自动完成（入库样板 examples/external；
             examples/serial-assistant 为本地验证工程，gitignore 不入库）
             cxx17 源级集成：KWIK_BUILD_STD=cxx17 + add_subdirectory
             （入库样板 examples/external17；指南 docs/双模式构建与集成指南.md）
- 转译器:     scripts/kwik_transpile.py（规则表 RULES ①-⑨）+
             scripts/kwik_transpile_selftest.py（12 样本守护网）+
             scripts/kwik_sync17.py（快照镜像同步/--check）+
             scripts/kwik_props_codegen.py（反射四表）+
             scripts/kwik_gate17.py（双 std 一键门禁+install diff）
- 测试入口:   test/example.cpp（registerVideoElement/registerG3DElement + resolveDemo）
- 独立示例:   examples/external（cxx26 SDK 消费）；examples/external17（cxx17 快照集成）
- 数据源:     packages/element/table_data_source.cppm（抽象）+ packages/bridge/src/js_table_data_source.cpp
- 平台窗口:   packages/platform/window_*.cppm（win32 / wayland / drm / fbdev / android / harmony）+ window_factory
- 平台输入:   packages/platform/src/input_evdev.h（evdev→VK 键表，Wayland/DRM 共用）
- Linux ARM:  docs/linux-arm/（Linux ARM 开发指南总览 + Weston/DRM × Vulkan/GLES 四篇开发指南 + PanVK 分册 + 内存基线）
- 文档导航:   docs/README.md（使用者/平台/集成/贡献者分区）+ docs/平台与后端支持矩阵.md（平台×显示栈×后端×预设×示例唯一总表）
- 渲染后端:   packages/render/backend.cppm（抽象）+ backend_factory.cppm（选择工厂）
             packages/render/vulkan/（context / pipeline_factory / 6 渲染器 / clip_manager）
             packages/render/src/render_thread.cpp（回放调度）
- 运行时:     packages/app/kwik_runtime.cppm + packages/app/src/kwik_runtime.cpp（一窗一树）
- 任务清单:   TODO.md（当前待办，按功能面分组；历史台账/定案/已完成归档
             在文末附录）
             docs/CHANGELOG.md（每批次改动记录）

## 新增组件检查清单

### A. 内置组件（view.cppm 枚举 + registerType 路径）
1. 在 packages/core/props.cppm 定义专有 Props 结构体（POD，带默认值）
2. 创建 packages/element/xxx.cppm (export module kwik.element.xxx)
3. 创建 packages/element/src/xxx.cpp (实现，继承 View)；在 Element.cmake 的 PUBLIC/PRIVATE 两处登记
4. 在 packages/bridge/props_parser.cppm 声明 parseXxxProps，packages/bridge/src/props_parser.cpp 实现——
   反射桥口径：专有 Props 为 POD（成员名 ≡ JS 属性名），函数体一行
   `parseStructProps(ex, result)`（kwik.bridge.props_reflect，自动继承
   类型分派/绑定检测/@token/NaN 拒绝）；真语义成员（如百分比三路）在
   PropsTraits<P>::overrides 列名跳过反射、交手写片段
5. packages/bridge/src/bindings.cpp 添加 js_xxx 工厂 + 注册到 ui_exports[]，并在 bindings.cppm 声明
6. packages/bridge/src/element_parser.cpp 的 InitBuiltinTypes 调 registerType(name, creator)+applyBindings
7. element_type.cppm 加枚举值 + element_type.cpp registerElementType（含 to_string/别名）
8. 需要 JS 回调 → 实现 fireChange()（引擎中立），再在 event_adapter.cpp makeChangeEvent 按类型补形状
9. 需要 ref 双向绑定（State 增量）→ 覆写 setPropertyTyped（std::get_if 提取 + markDirty，
   text 类字段还需 layoutResult_/textResult_.reset()）+ 字段提 public + reconcileNode 补 switch

### B. 扩展组件（插件，推荐 Video/G3D 模板）
1. 建 packages/ext/<name>/interface/<name>.cppm（export module kwik.ext.<name>）
   + impl/<name>.cpp + impl/bindings.cpp
2. 类 type() 覆写返回 `registerExtensionType("Xxx")`
3. interface 末尾导出 `register<Name>Element()`
4. bindings.cpp：js_<name> 工厂（makeElementHelper + 方法绑定 + 事件），
   register<Name>Element() 组装 ElementSpec → ElementParser::registerExtension
5. 建 packages/ext/<name>/CMakeLists.txt：option 守卫（OFF → return()）+ kwik_ext_<name> 库 + install，
   并在 packages/ext/CMakeLists.txt 注册一行 add_subdirectory(<name>)（含第三方依赖）
6. CMakeLists kwik INTERFACE 链接 kwik_ext_<name>
7. main()（test/example.cpp）import kwik.ext.<name> + 构造前调 register<Name>Element()
8. reconcile 复用：ElementSpec.reconcileProps 重解析专有属性

## Graphics 绘制方法速查
状态:     save() / restore() / translate(x,y) / scale(sx,sy) / setOpacity(o)
裁剪:     clipRoundedRect(rect, radius) / resetClip()
矩形:     drawRect(rect, color) / drawRoundedRect(rect, radius, color)
描边:     drawRoundedRectStroke(rect, radius, color, strokeWidth)
阴影:     drawShadow(rect, radius, shadow)
文字:     drawText(fontPath, text, fontSize, x, y, color)
          drawTextCached(glyphs, color)
图片:     drawImage(textureId, rect, opacity, cornerRadius)

## State 增量绑定完整链路

### ref 解析（JS 侧）
- `ref(state, "key")` → 返回标记数组 `["__kwik_bind__", state, "key"]`
- `ref(state, "key", {dataOnly:true})` → 旧选项仍解析保留，不影响渲染决策
- `makeElement`/`makeElementHelper` → `resolveAllRefProps(ctx, props)`（抑制根读追踪）
  → 遍历 prop → `resolveRefProp` → 检测 `["__kwik_bind__", ...]` → 读当前值替换 →
  注入 `__bind_*State/Key`
- **必须**：`JS_GetOwnPropertyNames` flags 组合 `JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY`，
  单独 `JS_GPN_ENUM_ONLY` 返回 0 条属性

### expr 节点级动态表达式
- `expr(fn)` → 返回标记数组 `["__kwik_expr__", fn]`
- props 值位置：`resolveRefProp` 立即求初值替换 prop，并注入 `__expr_{prop}Fn`；
  `applyBindings` 末尾 `exprReconcilePropBindings` 建立 `PropExprSlot`（ReactiveSlot）
- children 数组位置：`parseChildrenWithSlots` 识别标记，建 `ChildSlot`/`ChildState`
  （plan 记录静态 View* 与槽位）；槽位结果支持 null/单节点/数组/嵌套数组，
  只对槽位旧子节点局部 reconcile，静态兄弟指针不变，增删触发 onUnmount/onMount
- 反应层（`packages/bridge/src/expr_runtime.cpp`）：
  - 读取追踪：State `state_get_property` / 嵌套 Proxy get 打点 →
    `(statePtr, key)`，求值前清旧 deps、成功后换新、异常恢复旧 deps；版本守卫防求值
    期间写入漏更新；嵌套 Proxy 修改按所属顶层 key 失效
  - 依赖索引 `(statePtr,key) → ReactiveSlot*`；写入标脏，每帧 `exprFlushPending`
    合并求值 → TypedProp 比较 → `applyViewPropUpdate`（transition 或
    setPropertyTyped+markDirty）
  - 根渲染作用域由 `vm_callbacks` `notify_root_scope` 包裹，记录根渲染读过的 key：
    写入这些 key 且无 ref/expr 订阅时兼容整树重建并一次性告警；`autoRender` 选项
    （true/false/默认）控制兼容重建；`invalidateTree()` 显式整树失效

### 绑定注册（C++ 侧，parse 时）
- `PropsExtractor::tryRecordBinding` → propMeta 标记 hasBinding
- `applyBindings(View*, props)` → propMeta.forEachBinding → 读 `__bind_*State/Key`
  → setBinding（反向）→ BindingRegistry::bind（正向查询表）
- **关键顺序**：`setRegisteredRegistry(&bindingRegistry_)` 必须在**首次 parse 之前**调用，
  否则首次 parse 绑定全丢

### 增量更新（State/HostState 变更时）
- `state.xxx++` → QuickJS trap / HostState `writeScalar` →
  `BindingRegistry::notify` 或原生标量 `notifyNative*`（HostState 纯 C++ 槽：
  shadow 延迟物化，跳过 JSValue 读写往返）→ setPropertyTyped → markDirty
- 默认不触发根 render；只有根渲染直接读过（未包 ref/expr）的 key 或 `autoRender:true`
  才 `renCb` → `setRenderNeeded` → `rebuildTree` 兼容旧派生 UI
- 未绑定且未被根读取的 key 只更新 State；需要显式刷新用 `invalidateTree()`
- Runtime `tick` 先 flush expr 槽位再处理根重建/布局；`needsFrame/nextWakeupMs`
  计入待求值槽位；函数式根描述符解析完成后由 `releaseExpandedRoot()` 释放

## Native Source（四通道数据面）

- 宿主数据不镜像进 JS State；`Channel` 只做命令/事件，不承载批量/二进制数据；批量/持续数据走 Source/Writer + 组件。
- `rt.series(name, cap)` / `rt.timedSeries(name, cap)` / `rt.table(name)` / `rt.value(name)`
  返回 move-only Writer；任意线程写，`SourceRegistry` 按名字合并 UI 失效。
- 注册表只暴露 const 读面：`find/findSeries/findTimedSeries/findTable/findValue/findAs<T>`
  均返回 `shared_ptr<const T>`；写方法只在 Writer 持有的 Buffer 上（无 friend）。
- `TimedSeriesWriter`：定长环 + ns 时间戳，`append`/`appendBatch`/`clear`；
  `snapshotRange(t0, t1)` 闭区间；`series_math` 提供 min/max 列降采样与 1/2/5 刻度。
  实时趋势用 `Trend({ source })`：JS 只下配置，1~2 条 `FillTrianglesCmd`，空闲零帧。
- `ValueSource` 是任意 `DataValue` 树；`getSourceSnapshot(name)` 返回深拷贝冻结快照。
- 组件 `source` prop：
  - Table：`TableDataSource` / `TableSource` / ValueSource 根数组（对象行）
  - LazyList：自定义 `LazyListSource` / ValueSource 根数组 + JS `itemBuilder`
  - Chart：`ChartDataSource` / `SeriesSource` / ValueSource 数值数组
  - Trend：`TimedSeriesSource`（`timeWindow` + `maxColumns` + 相对时间轴）
- 自定义 C++ 数据：派生 `CustomSource`（`commit()` 后调 `rt.notifySource(name)`），
  需要内置组件时多继承对应 Source 接口；`findAs<T>` 读。
- HMR：`sources_.clearAttachments()` 保留数据；运行时 teardown 才 `sources_.clear()`。
- 详见 [9. 数据面](../../../docs/9.%20数据面.md)。

## 组件模式
### Children 作为功能面板
- onMeasure 只计活跃 child；onLayout 只布局活跃 child（其余空 frame）；
  onDraw 只用 save/restore + clipRoundedRect 绘制活跃 child

### getProp / setProp 属性读写
- 实现 getProperty/setProperty/setPropertyTyped；字符串转换数值 std::to_string/std::strtof，
  bool "true"/"false"；setProperty 返回 true=已消费

### 自定义 onDraw 顺序
- 先 View::onDraw 绘制背景+边框（或复制前半段），再组件特有内容，最后活跃 children

## 增量组件树 reconcile
- 触发：rebuildTree 时 reconcile(oldTree,newJsTree)，替代整树重建
- 复用决策：① 类型一致（`canonicalTypeName(jsType) == to_string(oldView->type())` 字符串比较，
  经 elementTypeFromString + 注册表，兼容内置与扩展）→ parseViewProps + 专有属性
  （内置走 switch 补丁 / 扩展走 spec.reconcileProps 钩子）+ reconcileChildren
  ② 不一致 → unbind → 析构 → parseNode 新建
- reconcileChildren：id 优先 → 位置回退 → 类型不一致新建；未认领旧节点 unbind+析构

## 事件系统（A1 解耦后 + 扩展）
- 组件 fire* 仅调 handlers std::function 槽位（引擎中立）
- attachJsHandlers（bridge/event_adapter）在 parseNode 与 rebindHandlers 统一调用，
  包装 JS 函数为 std::function（捕获 ctx + shared_ptr<JSValueRef>，析构即 JS_FreeValue）
- 扩展组件：ElementSpec.attachHandlers 自定义（空则回退 attachJsHandlers）
- JS 事件契约（makeChangeEvent 按类型分派）：
  Input/TextArea→裸 string; Checkbox/Switch/RadioButton→{checked};
  Tabs/Dropdown→{value,index}; Slider→{value}; RadioGroup→{value};
  TextEditor→runs 数组; Dialog→无参; 指针事件→{x,y}
- Table: data 经 TableDataSource 注入，onRowClick 走通用 onRowClick 槽位 + rowValueAt

## 调试
- C++ 日志: `Log::info("var = {}", val);` (import kwik.core.log;)
- JS 日志: console.log() 输出到 stdout
- JS 异常: JS_Call 后检查 JS_IsException(ret) → JS_GetException
- 树观测: JS 侧 `dumpTree(rootId?)`（bindings.cpp 反射出口）——stdout 打印
  View 树 type#id [frame] + ViewProps 全属性值（反射逐成员 readProperty），
  传 id 只 dump 子树；布局/属性实际值排查首选
- 示例切换: example.cpp 的 resolveDemo 映射或传参